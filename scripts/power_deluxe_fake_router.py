"""A router on 127.0.0.1 for the tests of "Open to the Internet" (doc/power_deluxe.md), so that no test asks a real one.

It answers UPnP (the search, the description and the requests of WANIPConnection:1) and NAT-PMP, and keeps a list of
the open ports in place of opening them. power_deluxe asks it when ERHE_TEST_ROUTER has the value of get_environment().
"""

import http.server
import re
import socket
import struct
import threading

SERVICE = "urn:schemas-upnp-org:service:WANIPConnection:1"
DEVICE = "urn:schemas-upnp-org:device:InternetGatewayDevice:1"
DESCRIPTION = ("<?xml version=\"1.0\"?><root><device><serviceList><service><serviceType>" + SERVICE
               + "</serviceType><controlURL>/control</controlURL></service></serviceList></device></root>")


class Fake_router:
    """The attributes can be changed at any time with the lock of `changed`."""

    def __init__(self, address="203.0.113.7", lease_s=None):
        self.changed = threading.Condition()
        self.address = address
        self.lease_s = lease_s  # of the requests of power_deluxe; None is its own
        self.has_nat_pmp = True  # else it knows only the protocol that came after it, and says so
        self.has_upnp = True
        self.refuses = False
        self.entries = {}  # external port: (client, port, lease)
        self.requests = []
        self._ends = False
        self._http = http.server.ThreadingHTTPServer(("127.0.0.1", 0), self._make_handler())
        self._http.daemon_threads = True
        self._nat_pmp = self._make_socket()
        self._ssdp = self._make_socket()
        self._threads = [threading.Thread(target=self._http.serve_forever, daemon=True),
                         threading.Thread(target=self._run, args=(self._nat_pmp, self._answer_nat_pmp), daemon=True),
                         threading.Thread(target=self._run, args=(self._ssdp, self._answer_search), daemon=True)]
        for thread in self._threads:
            thread.start()

    @staticmethod
    def _make_socket():
        udp = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        udp.bind(("127.0.0.1", 0))
        return udp

    def get_environment(self):
        ports = f"{self._ssdp.getsockname()[1]},{self._nat_pmp.getsockname()[1]}"
        return {"ERHE_TEST_ROUTER": ports if self.lease_s is None else f"{ports},{self.lease_s}"}

    def change(self, **values):
        with self.changed:
            for name, value in values.items():
                setattr(self, name, value)

    def wait_until(self, condition, timeout_s=600):
        """Whether the condition, which gets the router, holds in time."""
        with self.changed:
            return self.changed.wait_for(lambda: condition(self), timeout_s)

    def close(self):
        self._ends = True
        for udp in (self._nat_pmp, self._ssdp):
            udp.sendto(b"", udp.getsockname())  # wakes the thread
        self._http.shutdown()
        for thread in self._threads:
            thread.join()
        self._http.server_close()
        self._nat_pmp.close()
        self._ssdp.close()

    def _run(self, udp, answer):
        while True:
            request, sender = udp.recvfrom(2048)
            if self._ends:
                return
            with self.changed:
                reply = answer(request)
                self.changed.notify_all()
            if reply:
                udp.sendto(reply, sender)

    def _answer_nat_pmp(self, request):
        self.requests.append("nat-pmp")
        if not self.has_nat_pmp:
            return struct.pack(">BBHI", 2, 128, 1, 1)  # no answer would take the time limits of power_deluxe, which stand in a test
        if len(request) == 2:
            return struct.pack(">BBHI", 0, 128, 0, 1) + socket.inet_aton(self.address)
        port, external_port, lease_s = struct.unpack(">HHI", request[4:12])
        result = 2 if self.refuses and lease_s else 0
        if not lease_s:
            self.entries = {key: entry for key, entry in self.entries.items() if entry[:2] != ("127.0.0.1", port)}
        elif not result:
            while external_port in self.entries and self.entries[external_port][0] != "127.0.0.1":
                external_port += 1
            self.entries[external_port] = ("127.0.0.1", port, lease_s)
        return struct.pack(">BBHIHHI", 0, 130, result, 1, port, external_port, lease_s)

    def _answer_search(self, request):
        self.requests.append("search")
        if not self.has_upnp or DEVICE.encode() not in request:
            return None
        return f"HTTP/1.1 200 OK\r\nST: {DEVICE}\r\nLOCATION: http://127.0.0.1:{self._http.server_port}/description.xml\r\n\r\n".encode()

    def _answer_upnp(self, action, body):
        """The error, or 0, and the values."""
        def get(name):
            match = re.search(f"<{name}>(.*?)</{name}>", body)
            return match.group(1) if match else ""
        self.requests.append(action)
        external_port = int(get("NewExternalPort") or 0)
        if action == "GetExternalIPAddress":
            return 0, {"NewExternalIPAddress": self.address}
        if action == "GetSpecificPortMappingEntry":
            entry = self.entries.get(external_port)
            return (0, {"NewInternalClient": entry[0], "NewInternalPort": entry[1]}) if entry else (714, {})
        if action == "AddPortMapping":
            if self.refuses:
                return 606, {}
            self.entries[external_port] = (get("NewInternalClient"), int(get("NewInternalPort")), int(get("NewLeaseDuration")))
            return 0, {}
        if action == "DeletePortMapping":
            return (0 if self.entries.pop(external_port, None) else 714), {}
        return 401, {}

    def _make_handler(self):
        router = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def log_message(self, *_):
                pass

            def _reply(self, status, text):
                data = text.encode()
                self.send_response(status)
                self.send_header("Content-Type", "text/xml")
                self.send_header("Content-Length", str(len(data)))
                self.end_headers()
                self.wfile.write(data)

            def do_GET(self):
                self._reply(200, DESCRIPTION)

            def do_POST(self):
                body = self.rfile.read(int(self.headers["Content-Length"])).decode()
                action = self.headers["SOAPAction"].strip('"').split("#")[-1]
                with router.changed:
                    error, values = router._answer_upnp(action, body)
                    router.changed.notify_all()
                if error:
                    self._reply(500, f"<s:Envelope><s:Body><s:Fault><detail><UPnPError><errorCode>{error}</errorCode></UPnPError></detail></s:Fault></s:Body></s:Envelope>")
                    return
                elements = "".join(f"<{name}>{value}</{name}>" for name, value in values.items())
                self._reply(200, f"<s:Envelope><s:Body><u:{action}Response xmlns:u=\"{SERVICE}\">{elements}</u:{action}Response></s:Body></s:Envelope>")

        return Handler

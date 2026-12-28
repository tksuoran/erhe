# erhe::net

Stability: experimental

TCP messages between a server and its clients, over IPv4 or IPv6 and optionally
encrypted with TLS, using BSD sockets and `poll()` on Windows, Linux, macOS and
Android. The editor's Network window
(`src/editor/experiments/network_window.cpp`) and the `net-test` executable
use it. The editor's MCP server is HTTP and uses `cpp-httplib` instead.

## Interface

- `Client` (`client.hpp`): one connection to a server.
- `Server` (`server.hpp`): listens, and sends to one client (`send()`) or to
  all of them (`broadcast()`). A `Connection_id` names a client and is never
  used again.
- `connection.hpp`: `Connection_state`, `Connection_id`, `Send_result`,
  `Disconnect_reason`, and `to_bytes()` / `to_string_view()` for text.
- `local_address.hpp`: `get_local_addresses()`, `get_ipv4_scope()`,
  `get_network_state()`.
- `port_mapping.hpp`: `Port_mapping`, which asks the router to let others
  connect from the Internet ("Port mapping"). On Android it asks nobody.
- `shared_key.hpp`: `Shared_key`, a secret that both ends have.
- `tls.hpp`: `Tls_certificate`, `Tls_client_config` and
  `make_self_signed_certificate()`.

These headers include no platform or OpenSSL header. `Socket`,
`Tls_connection`, `Poll_sockets`, `Ring_buffer` and `net_os.hpp` are the
implementation.

Call `initialize_logging()` (`net_log.hpp`) and `initialize_net()`
(`connection.hpp`, starts Winsock) once before use.

## Connection rules

- Everything runs on the calling thread, and handlers run inside `poll()`
  only. Call `poll()` regularly, in the closed state too: it delivers the
  last disconnected event. `poll(0)` suits a frame loop.
- Each client of a server gets one connected and one disconnected event. Each
  `Client::connect()` that returns true gets at most one connected event and
  then one disconnected event, whose `Disconnect_reason` is `connect_failed`
  when the connection was never made.
- A handler may send, disconnect, connect or listen. It must not call `poll()`,
  replace the handler that is running, or destroy the `Client` or `Server`.
- A message passed to a receive handler is valid until the handler returns.
- `send()` returns `queued` when the message is in the send queue. After
  `queue_full` the connection is intact: try again after a poll.
- `disconnect()` sends the queued messages first, then ends the sending
  direction (after the closing message of TLS) and drops what still arrives,
  until the peer has closed too or the connect timeout has passed. The state is
  `closing` meanwhile, and the disconnected event (`local_request`) comes at the
  end, so keep polling. The timeout runs once, from the call of `disconnect()`,
  whatever is still queued: what the peer has not taken by then is dropped, and
  a peer that reads slowly gets no more time, so nobody can hold a closing
  connection. An owner with much to send to a slow peer sets a longer timeout.
  A socket that closes while its peer still sends resets
  the connection, and on Windows the peer then loses the messages it has not
  read. A second `disconnect()`, a new `connect()` or `listen()`, or destroying
  the object closes at once and drops what is queued.
- A packet with a wrong magic or a length over the limit closes the
  connection it came from (`protocol_error`).

## Addresses

- `connect()` tries the addresses of a name one after the other, in the order
  of the system, until one connects. Each gets the connect timeout (10
  seconds, `set_connect_timeout()`).
- `listen("::")` takes IPv6 and IPv4 clients, `listen("0.0.0.0")` IPv4 clients
  only. A name with several addresses listens at the first usable one only.
- The address of an IPv4 client is reported as IPv4 (`127.0.0.1`), also by a
  server that listens at `::`.
- `get_local_addresses()` lists what another computer can give to `connect()`:
  the addresses of the interfaces that are up, without loopback and
  link-local ones, IPv4 first. It asks the system at each call, so call it when
  the list is needed and not per frame. A firewall or a router can still be in
  the way, and the addresses of virtual networks are in the list too.
- `get_ipv4_scope()` tells whether a numeric IPv4 address can be one of the
  Internet, by the same table as "Port mapping". It asks nobody; a name is
  `not_ipv4`.
- `get_network_state()` tells after a failed connection what is wrong on this
  side: no network at all, or a private IPv4 address of the host that is in no
  network of this computer. A host behind a VPN can look like the second.

## Datagrams

`Datagram_socket` is a UDP socket for IPv4 that never waits: `receive()` is
called until it returns false. It sends to one address or to those of
`get_broadcast_addresses()`, one for each network that this computer is in.
Anyone in the network can send to it, under any address, and a datagram can
be lost. The Wi-Fi of Android drops broadcasts unless the program holds a
`MulticastLock`.

## Encryption

`listen()` with a `Tls_certificate` and `connect()` with a `Tls_client_config`
make a TLS 1.3 connection (OpenSSL), and so do both with a `Shared_key`
("Shared key"). Without them the connection is plain text. Neither end falls
back from one of the three to another: ends that differ do not connect.

- The client connects only to a server whose certificate chains to
  `trusted_certificates` and names `server_name`, or the address given to
  `connect()`. There is no way to skip the check, and the certificates of the
  system are not used.
- `make_self_signed_certificate()` makes a certificate for servers without a
  certificate authority. Its `certificate` part is what clients get as
  `trusted_certificates`; `private_key` stays with the server.
- The server does not ask clients for a certificate: anyone who reaches the
  port can connect, encrypted.
- The connected event comes after the handshake, which has the connect timeout
  too. A failed handshake is `connect_failed` for the client and no event for
  the server; the log says why.
- A connection that ends without the closing message of TLS was cut on the way
  or dropped by its peer: `connection_lost` instead of `peer_closed`.

"Limits of a server" says how many unfinished handshakes there can be.

### Shared key

With a `Shared_key` at both ends there are no certificates, and only who has
the key can connect. Each end proves to the other that it has the key without
sending it.

- The key is a TLS 1.3 external pre-shared key with an ephemeral key exchange
  (`psk_dhe_ke`) and `TLS_AES_128_GCM_SHA256`: who learns the key later can
  not read what was recorded before. There are no tickets and no early data.
- A client with a key accepts no certificate at all, also a valid one, and both
  ends check after the handshake that it used the key.
- `Shared_key::make_random()` makes the 128 bits. Never make a key from
  something that a person chose: who records a handshake can try short
  passwords at leisure.
- The class has no text form and clears its memory. Give out
  `get_secret_bytes()` only to what hands the key to the other end or stores it.
- A wrong key is `connect_failed`, like a host that is not there. A client in
  plain text gets a connected event, since its TCP connection is made, and is
  disconnected as soon as it sends something or after the connect timeout.

The Network window is encrypted when its certificate files are set
(`Network_config`), and creates a self-signed pair. `net-test` takes
`--certificate`, `--private-key` and `--trusted-certificates`.

## Limits of a server

The owner of a `Server` sets `Connection_limits` with `set_connection_limits()`; they take effect with the next connection.

| Limit | Default | One more |
|---|---|---|
| `handshakes`: connections without a finished handshake | 32 | Drops the oldest of them |
| `handshakes_per_address`: of these, with one address | 16 | Drops the oldest one of that address |
| `connections`: all of them, also those that are closing | 128 | Is closed at once, without an event |
| `connections_per_address`: the same, with one address | 64 | Is closed at once, without an event |

The queue of the system for connections that `poll()` has not taken yet is as long as the system allows (`SOMAXCONN`), so
clients that connect at the same time are not refused before these limits count them.

So strangers who only hold connections open keep nobody out for long, and connected clients are not touched. In plain text there is no
handshake: every connection counts for the lower two rows only, and the owner drops who does not say what it expects.

## Port mapping

`Port_mapping::start()` asks the router to lead a TCP port of its public
address to a port of this computer, and `stop()` or the destructor takes that
back. Both calls return at once: the requests run on a thread of the object,
and `get_status()` gives the state whenever the owner draws. Only open a port
at which every connection needs a secret ("Shared key").

- It asks by NAT-PMP first, which is two datagrams to the default gateway and
  always has a lease, then by UPnP IGD. libnatpmp finds the gateway and
  miniupnpc reads the XML of UPnP; the exchanges themselves are in `nat_pmp.cpp`
  and `upnp_router.cpp` with `http_exchange.cpp`, since those of the libraries
  have no limit for the size of an answer and can not be ended early.
- The external port can differ from the local one. The entry of another
  computer, or of another port of this one, is never replaced: UPnP looks at
  the entry first and tries the next four ports, and with NAT-PMP the router
  chooses another. An entry that this computer left for the same port is used
  again.
- The lease is an hour and renewed at half of it. After a crash the port stays
  open until the lease ends, so a program that does not want a connection from
  outside must not listen at that port in this time. A router that opens ports
  for good only (UPnP error 725) is told no: `permanent_only`.
- When a renewal fails the router is asked again from the beginning, which
  finds one that was restarted, then once a minute while the state is `lost`.
  A new public address or external port is a new status.
- A public address that is private, 100.64.0.0/10 (shared by the customers of a
  provider), loopback, link-local, multicast or reserved is no public address:
  nothing is opened, and what was open is closed.
- What the router sends is not trusted. Only the address of the gateway is
  listened to and connected to, whatever host an answer names; a description
  has at most 64 KiB and another answer 16 KiB; addresses go through
  `inet_pton()`.
- A request has 3 seconds from the connect to the last byte of the answer,
  however slowly it comes. The destructor ends the one that runs within 50 ms
  and then takes at most 2 seconds for closing the port.
- The public address is in the status only, never in the log.
- `Router_access` is `test_router_only` unless the owner asks for the router of
  the network. A `Test_router`, with two UDP ports at 127.0.0.1, is asked in its
  place; without one the start fails with `no_test_router`. Automated runs and
  tests use only this, so that they never open a port.
- On Android the two libraries are not built, and `start()` ends at once in the
  state `failed` with `not_available` (`port_mapping_unavailable.cpp`).

## Protocol and queues

A packet is an 8-byte header, the magic `0x45726865` and the message length as
32-bit integers in the byte order of the host, followed by the message. An
empty message is a message.

The send and the receive queue of a connection start at 64 KiB and grow up to
4 MiB, which also limits a packet. One poll reads at most 4 MiB from a
connection, so that a fast sender does not hold the caller.

## Socket setup

Every created or accepted socket goes through `prepare_socket()`
(`net_os.hpp`): it turns off the send delay (`TCP_NODELAY`) and makes the
socket non-blocking (an accepted socket does not inherit this on Linux).
Writing to a closed connection is an error result and never `SIGPIPE`:
`send()` passes `ERHE_NET_SEND_FLAGS`, and macOS sets `SO_NOSIGPIPE` instead.
`Socket_option::ReceiveTimeout` and `SendTimeout` are in milliseconds on every
platform.

## Limits

- The name lookup blocks the caller.
- Only a shared key authenticates clients. Without one listen on `127.0.0.1`
  unless everyone on the network may connect.
- Each poll passes every socket to the kernel, which is fine for tens of
  connections. Hundreds of mostly idle ones call for `epoll` / `kqueue`
  behind `Poll_sockets`.
- Before Windows 10 version 2004 `WSAPoll()` does not report a failed connect,
  so the client waits for the connect timeout there.

## Tests

`erhe_net_tests` (`src/erhe/net/test/`) covers the socket options, the ring
buffer, the local addresses, the port mapping against a router that
`fake_router.cpp` plays at 127.0.0.1, the TLS layer in memory, and loopback connections over IPv4 and IPv6,
plain, encrypted and with a shared key: stalled readers, also while closing, peers that leave or send bad input,
handlers that disconnect, a last message to a peer that still sends, the events, the certificates, keys and peers TLS
refuses, and the limits of a server. The answers of HTTP are read from texts and from a server that never ends.

Every timeout reads an `erhe::time::Clock` (`Client::set_clock()`, `Server::set_clock()`, the constructors of `Port_mapping` and
`Request_limit`), and the tests pass a `Manual_clock`: no answer is too late on a slow computer, and no test waits for a timeout. The fake
router moves the clock when it leaves a request without the answer that the client waits for.

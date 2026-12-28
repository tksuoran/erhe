"""Shared helpers for erhe editor MCP integration test scripts.

The editor's MCP server listens on http://127.0.0.1:<port>/mcp (JSON-RPC 2.0).
Tool results arrive as a text content block whose text is a JSON document;
McpClient.call() unwraps and parses it.
"""

# The annotations below use PEP 604 unions, which Python 3.9 (the macOS
# system python3) evaluates only as postponed annotations.
from __future__ import annotations

import atexit
import http.client
import json
import math
import os
import select
import sys
import threading
import time
import urllib.error


# Matches the editor's default preferred port; both sides honor ERHE_MCP_PORT.
DEFAULT_PORT = int(os.environ.get("ERHE_MCP_PORT", "3743"))

# The modifiers of an ImGui widget's Ctrl (text input on a drag, select all, adding to a selection): on macOS ImGui
# swaps Cmd and Ctrl (io.ConfigMacOSXBehaviors). erhe's own key bindings and viewport tools take "ctrl" everywhere.
IMGUI_CTRL = ["super"] if sys.platform == "darwin" else ["ctrl"]

# How long a call may take: a tool works on the editor's main thread, and one that makes a large mesh or a terrain takes
# over 10 s in a Debug build. Only an editor that hangs reaches it; the editor's own limit in a check is 600 s.
DEFAULT_TIMEOUT_S = 720.0

# The server closes a connection idle for its keep-alive timeout (5 s, httplib's default). One idle for this long is
# opened anew before a request, so that no request meets the close; a request is never sent twice.
MAX_IDLE_S = 2.5


class Connection:
    """One kept HTTP connection to the server, of one thread. The server ends it after 100 requests, which it says in
    the reply; http.client then opens the next one."""

    def __init__(self, port: int) -> None:
        self.http = http.client.HTTPConnection("127.0.0.1", port)
        self.last_use = 0.0

    def post(self, body: bytes, headers: dict, timeout_s: float) -> bytes:
        connection = self.http
        # Readable before a request is sent: the server has closed it, as when the editor has restarted.
        if connection.sock is not None and ((time.monotonic() - self.last_use > MAX_IDLE_S) or select.select([connection.sock], [], [], 0)[0]):
            connection.close()
        connection.timeout = timeout_s
        if connection.sock is not None:
            connection.sock.settimeout(timeout_s)
        try:
            connection.request("POST", "/mcp", body, headers)
            response = connection.getresponse()
            data = response.read()
        except http.client.HTTPException as error:
            connection.close()
            if isinstance(error, OSError):
                raise
            raise ConnectionError(f"{type(error).__name__}: {error}") from error
        except BaseException:
            connection.close()  # the late reply of this request must not answer the next one
            raise
        self.last_use = time.monotonic()
        if response.status >= 400:
            raise urllib.error.HTTPError(f"http://127.0.0.1:{connection.port}/mcp", response.status, response.reason, response.headers, None)
        return data


class McpClient:
    def __init__(self, port: int = DEFAULT_PORT) -> None:
        self.port = port
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.next_id = 0
        self.connections = threading.local()  # a call in one thread does not wait for that of another
        self.headers = {"Content-Type": "application/json"}
        token_path = os.path.join(os.path.expanduser("~"), ".agents", "erhe_mcp_token")
        if os.path.isfile(token_path):
            with open(token_path, "r", encoding="utf-8") as f:
                token = f.read().strip()
            if token:
                self.headers["Authorization"] = f"Bearer {token}"

    def post(self, method: str, params: dict, timeout_s: float = DEFAULT_TIMEOUT_S) -> dict:
        """The JSON-RPC reply as it is, an error too. Raises OSError when the server is not reached."""
        self.next_id += 1
        request = {"jsonrpc": "2.0", "id": str(self.next_id), "method": method, "params": params}
        connection = getattr(self.connections, "connection", None)
        if connection is None:
            connection = self.connections.connection = Connection(self.port)
        return json.loads(connection.post(json.dumps(request).encode("utf-8"), self.headers, timeout_s).decode("utf-8"))

    def rpc(self, method: str, params: dict, timeout_s: float = DEFAULT_TIMEOUT_S) -> dict:
        reply = self.post(method, params, timeout_s)
        if "error" in reply:
            raise RuntimeError(f"JSON-RPC error from {method}: {reply['error']}")
        return reply["result"]

    def call(self, tool: str, arguments: dict | None = None, timeout_s: float = DEFAULT_TIMEOUT_S) -> dict:
        """Call a tool and return its JSON payload (parsed from the text content).
        A tool that waits for editor work (a deferred barrier) takes a longer timeout_s."""
        result = self.rpc("tools/call", {"name": tool, "arguments": arguments or {}}, timeout_s)
        text = result["content"][0]["text"]
        if result.get("isError", False):
            raise RuntimeError(f"Tool {tool} failed: {text}")
        try:
            return json.loads(text)
        except json.JSONDecodeError:
            return {"text": text}

    def save(self, tool: str, arguments: dict, timeout_s: float = 900.0) -> dict:
        """save_scene / prepare_scene: queue the save or Export and wait for its job."""
        return wait_for_save(self.call, self.call(tool, arguments), timeout_s)

    def tool_names(self) -> set[str]:
        result = self.rpc("tools/list", {})
        return {tool["name"] for tool in result.get("tools", [])}


def open_tree_rows(call, window: str, labels) -> None:
    """Opens the closed groups (tree rows) with these labels in a window, as a click on each does. call: McpClient.call."""
    for label in labels:
        items = call("get_imgui_items", {"window": window, "visible_only": False, "limit": 10000})["items"]
        row = next((item for item in items if (item.get("display_label") == label) and item["status"].get("openable")), None)
        if row is None:
            raise RuntimeError(f"the window {window} has no group '{label}'")
        if not row["status"].get("opened"):
            call("imgui_scroll_to_item", {"window": row["window"], "id": row["id"], "align": "nearest"})
            call("imgui_click", {"window": row["window"], "id": row["id"]})
            call("wait_frames", {"frames": 2})


def wait_for_save(call, job, timeout_s: float = 900.0) -> dict:
    """Poll get_save_status for the job a save_scene / prepare_scene
    call returned (the saves are asynchronous) and return the final job
    object: state "done" (saved true, path, file_bytes, ...) or "failed"
    (error). 'call(tool, arguments)' is the caller's MCP call returning the
    parsed payload. A job that is not a dict with a job_id (a mutate()
    wrapper that lost the reply) is returned as is."""
    if not isinstance(job, dict) or ("job_id" not in job):
        return job
    deadline = time.monotonic() + timeout_s
    while True:
        status = call("get_save_status", {"job_id": job["job_id"]})
        if isinstance(status, dict) and status.get("state") in ("done", "failed"):
            return status
        if time.monotonic() > deadline:
            raise RuntimeError(f"save job {job['job_id']} did not finish in {timeout_s} s: {status}")
        # get_save_status is answered off the main loop; a frame passes between readings.
        call("wait_frames", {"frames": 1})


def wait_for_scene_release(read_log, wait_frame, scene: str, timeout_s: float = 120.0) -> tuple[bool, str]:
    """(released, detail): the verdict of the scene-close watchdog (doc/editor/coding_rules.md) on a closed scene.
    read_log() returns the editor's log from before the close on; wait_frame() lets a frame pass. The watchdog reports
    60 frames after the close and waits for asynchronous operations; without its report the scene is not released."""
    def report() -> list[str]:
        return [line for line in read_log().splitlines()
                if (f"'{scene}'" in line) and (("scene-close leak" in line) or ("scene-close check: all" in line))]

    deadline = time.monotonic() + timeout_s
    while not report():
        if time.monotonic() > deadline:
            return False, f"no scene-close report on '{scene}' in {timeout_s:.0f} s"
        wait_frame()
    wait_frame()  # the lines of one report are written in one frame
    leaks = [line for line in report() if "scene-close leak" in line]
    return not leaks, "\n".join(leaks[:5])


FAILURES: list[str] = []
SKIPS: list[str] = []
check_count = 0


def skip(label: str, reason: str) -> None:
    """Checks that cannot run here. They count neither as passed nor as failed; the last line of the run names them."""
    print(f"[SKIP] {label}: {reason}", flush=True)
    SKIPS.append(label)


def print_skips() -> None:
    if SKIPS:
        print(f"Not checked, {len(SKIPS)} skipped: {'; '.join(SKIPS)}", flush=True)


atexit.register(print_skips)


def check_close(label: str, actual, expected, tolerance: float = 1.0e-4) -> None:
    global check_count
    check_count += 1
    ok = (len(actual) == len(expected)) and all(math.isclose(a, e, abs_tol=tolerance) for a, e in zip(actual, expected))
    status = "PASS" if ok else "FAIL"
    print(f"  [{status}] {label}: actual={actual} expected={expected}")
    if not ok:
        FAILURES.append(label)


def check_true(label: str, condition: bool, detail: str = "") -> None:
    global check_count
    check_count += 1
    status = "PASS" if condition else "FAIL"
    suffix = f" ({detail})" if detail else ""
    print(f"  [{status}] {label}{suffix}")
    if not condition:
        FAILURES.append(label)


def check_refused(label: str, call, reason: str) -> None:
    """call() ends in an error reply that says reason; another error (an unknown tool, bad arguments) is no refusal."""
    try:
        call()
    except RuntimeError as error:
        check_true(label, reason in str(error), str(error))
    else:
        check_true(label, False, "no error")


def report() -> int:
    """Print a summary and return the process exit code."""
    if FAILURES:
        print(f"\n{len(FAILURES)} check(s) FAILED:")
        for failure in FAILURES:
            print(f"  - {failure}")
        return 1
    if check_count == 0:
        print("\nNo check ran.")
        return 1
    print(f"\nAll {check_count} checks passed.")
    return 0


def wait_for_server(client: McpClient, timeout_s: float) -> None:
    deadline = time.monotonic() + timeout_s
    while True:
        try:
            client.rpc("initialize", {})
            return
        except (urllib.error.URLError, ConnectionError, OSError):
            if time.monotonic() >= deadline:
                raise RuntimeError(f"MCP server did not respond within {timeout_s} s")
            time.sleep(1.0)


def pick_scene(client: McpClient, scene_name: str) -> str:
    if scene_name:
        return scene_name
    scenes = client.call("list_scenes")["scenes"]
    if not scenes:
        raise RuntimeError("no scenes available")
    return scenes[0]["name"]

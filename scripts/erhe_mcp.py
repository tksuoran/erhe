"""Shared helpers for erhe editor MCP integration test scripts.

The editor's MCP server listens on http://127.0.0.1:<port>/mcp (JSON-RPC 2.0).
Tool results arrive as a text content block whose text is a JSON document;
McpClient.call() unwraps and parses it.
"""

# The annotations below use PEP 604 unions, which Python 3.9 (the macOS
# system python3) evaluates only as postponed annotations.
from __future__ import annotations

import atexit
import collections
import json
import math
import os
import sys
import time
import urllib.error
import urllib.request


# Matches the editor's default preferred port; both sides honor ERHE_MCP_PORT.
DEFAULT_PORT = int(os.environ.get("ERHE_MCP_PORT", "3743"))


# ERHE_MCP_PROFILE=1: at exit, the calls and the seconds waited per tool, on stderr (doc/testing.md "Verify scripts").
PROFILE: dict[str, list[float]] = collections.defaultdict(lambda: [0, 0.0])


def print_profile() -> None:
    total = sum(entry[1] for entry in PROFILE.values())
    print(f"MCP profile: {int(sum(entry[0] for entry in PROFILE.values()))} calls, {total:.1f} s waited", file=sys.stderr)
    for tool, (count, seconds) in sorted(PROFILE.items(), key=lambda item: -item[1][1])[:40]:
        print(f"  {seconds:8.1f} s {int(count):7d} calls {1000.0 * seconds / count:9.2f} ms  {tool}", file=sys.stderr)


if os.environ.get("ERHE_MCP_PROFILE"):
    atexit.register(print_profile)


class McpClient:
    def __init__(self, port: int = DEFAULT_PORT) -> None:
        self.url = f"http://127.0.0.1:{port}/mcp"
        self.next_id = 0
        self.headers = {"Content-Type": "application/json"}
        token_path = os.path.join(os.path.expanduser("~"), ".agents", "erhe_mcp_token")
        if os.path.isfile(token_path):
            with open(token_path, "r", encoding="utf-8") as f:
                token = f.read().strip()
            if token:
                self.headers["Authorization"] = f"Bearer {token}"

    def rpc(self, method: str, params: dict, timeout_s: float = 10.0) -> dict:
        self.next_id += 1
        request = {
            "jsonrpc": "2.0",
            "id": str(self.next_id),
            "method": method,
            "params": params,
        }
        data = json.dumps(request).encode("utf-8")
        req = urllib.request.Request(self.url, data=data, headers=self.headers)
        with urllib.request.urlopen(req, timeout=timeout_s) as response:
            reply = json.loads(response.read().decode("utf-8"))
        if "error" in reply:
            raise RuntimeError(f"JSON-RPC error from {method}: {reply['error']}")
        return reply["result"]

    def call(self, tool: str, arguments: dict | None = None, timeout_s: float = 10.0) -> dict:
        """Call a tool and return its JSON payload (parsed from the text content).
        A tool that waits for editor work (a deferred barrier) takes a longer timeout_s."""
        start = time.monotonic()
        try:
            result = self.rpc("tools/call", {"name": tool, "arguments": arguments or {}}, timeout_s)
        finally:
            entry = PROFILE[tool]
            entry[0] += 1
            entry[1] += time.monotonic() - start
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


FAILURES: list[str] = []


def check_close(label: str, actual, expected, tolerance: float = 1.0e-4) -> None:
    ok = (len(actual) == len(expected)) and all(math.isclose(a, e, abs_tol=tolerance) for a, e in zip(actual, expected))
    status = "PASS" if ok else "FAIL"
    print(f"  [{status}] {label}: actual={actual} expected={expected}")
    if not ok:
        FAILURES.append(label)


def check_true(label: str, condition: bool, detail: str = "") -> None:
    status = "PASS" if condition else "FAIL"
    suffix = f" ({detail})" if detail else ""
    print(f"  [{status}] {label}{suffix}")
    if not condition:
        FAILURES.append(label)


def report() -> int:
    """Print a summary and return the process exit code."""
    if FAILURES:
        print(f"\n{len(FAILURES)} check(s) FAILED:")
        for failure in FAILURES:
            print(f"  - {failure}")
        return 1
    print("\nAll checks passed.")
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

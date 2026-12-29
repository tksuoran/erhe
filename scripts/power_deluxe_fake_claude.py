"""A stand-in for `claude -p` for the checks of scripts/power_deluxe_agents.py (power_deluxe_verify.py --only-launcher); it costs nothing.

It reads the arguments of a session as claude does, starts the MCP server of --mcp-config in the working directory, plays by
wait and command with a skip for every unit and a product for every city that needs an order, and prints stream-json in the format of claude: an init message with the tools, one
two assistant messages with one id for each tool call (as claude does for a message of two blocks) and a result with the usage, the cost, the turns and the duration. The arguments of the
session are written to fake_claude_arguments_<n>.json, the pids of the stand-in and of its server to fake_claude_pids.txt.

Environment: FAKE_CLAUDE_MODE=hang waits for a signal after the init message; FAKE_CLAUDE_EARLY_NAME=<name> makes the first
session of that player end after two turns while the game goes on; FAKE_CLAUDE_RESIGN_NAME=<name> resigns after four turns;
FAKE_CLAUDE_DISBAND_NAME=<name> gives up a unit in the first turn.
A file "resign" in the working directory makes the stand-in resign in its next turn. One whose player is out ends its session.
"""

import json
import os
import re
import signal
import subprocess
import sys
import threading
import time

TURNS_BEFORE_EARLY_END = 2
TURNS_BEFORE_RESIGNING = 4
USAGE = {"input_tokens": 10, "output_tokens": 20, "cache_read_input_tokens": 300, "cache_creation_input_tokens": 4000}
COST_USD = 0.25
MESSAGE_USAGE = {"input_tokens": 2, "output_tokens": 3, "cache_read_input_tokens": 1000, "cache_creation_input_tokens": 500,
                 "cache_creation": {"ephemeral_5m_input_tokens": 0, "ephemeral_1h_input_tokens": 500}}
MESSAGE_MODEL = "claude-haiku-5-5"
MAX_WAITS = 4000


def read_arguments(argv):
    """The flags of a session; a flag that takes several values ends at the next flag."""
    values = {}
    flag = None
    for part in argv:
        if part.startswith("--"):
            flag = part
            values[flag] = []
        elif flag is not None:
            values[flag].append(part)
    return values


class Server:
    def __init__(self, config, directory):
        entry = config["mcpServers"]["power_deluxe"]
        environment = dict(os.environ, **entry.get("env", {}))
        self.process = subprocess.Popen([entry["command"], *entry["args"]], cwd=directory, env=environment, stdin=subprocess.PIPE, stdout=subprocess.PIPE)
        self.last_id = 0

    def request(self, method, params=None):
        self.last_id += 1
        message = {"jsonrpc": "2.0", "id": self.last_id, "method": method}
        if params is not None:
            message["params"] = params
        self.process.stdin.write(json.dumps(message).encode("utf-8") + b"\n")
        self.process.stdin.flush()
        while True:
            line = self.process.stdout.readline()
            if not line:
                raise RuntimeError("the server ended")
            answer = json.loads(line)
            if answer.get("id") == self.last_id:
                return answer

    def call(self, tool, arguments=None):
        answer = self.request("tools/call", {"name": tool, "arguments": arguments or {}})
        return "".join(part["text"] for part in answer["result"]["content"])

    def close(self):
        try:
            self.process.stdin.close()
        except OSError:
            pass
        self.process.wait(timeout=600)


def say(message):
    print(json.dumps(message), flush=True)


def say_call(statistics, tool):
    message = {"id": f"msg_{os.getpid()}_{statistics['turns']}", "model": MESSAGE_MODEL, "usage": MESSAGE_USAGE}
    for block in ({"type": "text", "text": "."}, {"type": "tool_use", "name": f"mcp__power_deluxe__{tool}"}):
        say({"type": "assistant", "message": {**message, "content": [block]}})


def make_orders(text, gives_one_up):
    """Orders for all that the status of the text lists: end_round is refused without them."""
    units = " ".join(re.findall(r"^units that need an order: ([u\d ]+)$", text, re.M)).split()
    orders = [f"disband {units.pop(0)}"] if gives_one_up and units else []
    orders += [f"skip {' '.join(units)}"] if units else []
    for ids in re.findall(r"^cities that make nothing and need produce: ([u\d ]+)$", text, re.M):
        orders += [f"produce {city} Infantry" for city in ids.split()]
    return orders


def count_lines(path):
    if not os.path.isfile(path):
        return 0
    with open(path, encoding="utf-8") as file:
        return len(file.read().split())


def play(server, name, session_number, directory, statistics):
    is_early = (os.environ.get("FAKE_CLAUDE_EARLY_NAME") == name) and (session_number == 1)
    resigns = os.environ.get("FAKE_CLAUDE_RESIGN_NAME") == name
    turns_path = os.path.join(directory, "turns.txt")
    server.request("initialize", {"protocolVersion": "2024-11-05", "capabilities": {}, "clientInfo": {"name": "fake_claude", "version": "1"}})
    server.call("get_rules")
    statistics["turns"] += 1
    for _ in range(MAX_WAITS):
        text = server.call("wait", {"timeout_s": 5})
        statistics["turns"] += 1
        say_call(statistics, "wait")
        if "GAME OVER" in text or "NO CONNECTION" in text or "you are out of the game" in text:
            server.call("note", {"text": f"{name}: the rules read well."})
            return
        if "YOUR TURN" not in text:
            continue
        turns_done = count_lines(turns_path)
        if (resigns and (turns_done >= TURNS_BEFORE_RESIGNING)) or os.path.exists(os.path.join(directory, "resign")):
            server.call("command", {"commands": ["resign"]})
            continue
        gives_one_up = (os.environ.get("FAKE_CLAUDE_DISBAND_NAME") == name) and (turns_done == 0)
        text = server.call("command", {"commands": [*make_orders(text, gives_one_up), "end_round"]})
        if "orders_missing" in text:
            raise RuntimeError(f"the orders were not enough: {text}")
        statistics["turns"] += 1
        with open(turns_path, "a", encoding="utf-8") as file:
            file.write("turn\n")
        if is_early and (turns_done + 1 >= TURNS_BEFORE_EARLY_END):
            return


def main():
    started = time.monotonic()
    arguments = read_arguments(sys.argv[1:])
    directory = os.getcwd()
    session_number = len([name for name in os.listdir(directory) if name.startswith("fake_claude_arguments_")]) + 1
    with open(os.path.join(directory, f"fake_claude_arguments_{session_number}.json"), "w", encoding="utf-8") as file:
        json.dump({"argv": sys.argv[1:], "flags": arguments, "environment": sorted(os.environ)}, file, indent=1)
    with open(arguments["--mcp-config"][0], encoding="utf-8") as file:
        config = json.load(file)
    name = config["mcpServers"]["power_deluxe"]["args"][config["mcpServers"]["power_deluxe"]["args"].index("--name") + 1]
    tools = ",".join(arguments.get("--allowedTools", [])).split(",")
    say({"type": "system", "subtype": "init", "tools": tools, "mcp_servers": [{"name": "power_deluxe", "status": "connected"}], "plugins": [], "model": arguments["--model"][0]})

    if os.environ.get("FAKE_CLAUDE_MODE") == "hang":
        with open(os.path.join(directory, "fake_claude_pids.txt"), "a", encoding="utf-8") as file:
            file.write(f"{os.getpid()}\n")
        say_call({"turns": 1}, "wait")
        threading.Event().wait()  # until a signal ends the process

    server = Server(config, directory)
    with open(os.path.join(directory, "fake_claude_pids.txt"), "a", encoding="utf-8") as file:
        file.write(f"{os.getpid()}\n{server.process.pid}\n")
    statistics = {"turns": 0}
    try:
        play(server, name, session_number, directory, statistics)
    finally:
        server.close()
    say({"type": "result", "subtype": "success", "is_error": False, "duration_ms": int((time.monotonic() - started) * 1000), "num_turns": statistics["turns"],
         "total_cost_usd": COST_USD, "usage": USAGE})
    return 0


def raise_exit(number, frame):
    raise SystemExit(143)


if __name__ == "__main__":
    signal.signal(signal.SIGTERM, raise_exit)
    sys.exit(main())

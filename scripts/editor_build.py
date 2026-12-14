"""Which editor executable a script launches, and in which mode (doc/agents/editor_runs.md "Headless runs").

default_editor() is the editor of the first build tree of this platform that has one; ERHE_EDITOR
names another. MODE_ARGUMENTS goes on the command line of every editor a verify script launches:
--headless, or nothing with ERHE_VERIFY_WINDOWED=1, for what only a window shows.
check_environment() and measurement_environment() are the environment of such an editor.
launch_editor() launches one and returns once it serves MCP calls. As a program it does that from a shell and
leaves the editor running:

    python3 scripts/editor_build.py [--editor <path>] [-- <editor arguments>]

prints {"pid": ..., "port": ..., "log": ...}; stop the editor by that pid.
"""

import argparse
import json
import os
import re
import subprocess
import sys
import time

REPO_ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

if sys.platform == "win32":
    _CANDIDATES = (
        os.path.join("build_vs2026_vulkan", "bin", "Debug", "editor.exe"),
        os.path.join("build_ninja_win_vulkan", "bin", "editor.exe"),
    )
elif sys.platform == "darwin":
    _CANDIDATES = (
        "build_xcode_metal/bin/Debug/editor",
        "build_xcode_vulkan/bin/Debug/editor",
    )
else:
    _CANDIDATES = (
        "build_ninja_linux_vulkan/bin/editor",
        "build/Ninja_Vulkan_Debug_clang/bin/editor",
        "build/Ninja_Vulkan_Debug/bin/editor",
    )

# Relative to the editor's working directory: not the logs/log.txt of an editor the user runs there. A script that
# attaches to a running editor (--port) reads that editor's log with ERHE_LOG_FILE=logs/log.txt.
LOG_FILE = os.environ.get("ERHE_LOG_FILE") or os.path.join("logs", "verify_log.txt")

MODE_ARGUMENTS = [] if os.environ.get("ERHE_VERIFY_WINDOWED") == "1" else ["--headless"]


def measurement_environment():
    """Of an editor that is timed: the wall clock, without the window state of the user's sessions or their input."""
    env = dict(os.environ, ERHE_AI_DRIVER="1", ERHE_LOG_FILE=LOG_FILE)
    # The default dock layout, not the one a windowed session left in the per-user .ini.
    env.setdefault("ERHE_DEFAULT_LAYOUT", "1")
    # Automated test mode: the user's mouse over a windowed run hovers nothing; injected input still works.
    env.setdefault("ERHE_AUTOMATED_TEST", "1")
    return env


def check_environment():
    """Of an editor a check drives (doc/testing.md "Verify scripts"); a variable the caller has set stays."""
    env = measurement_environment()
    # ImGui, animation and simulation advance a fixed step per frame, so a run times the same on every machine.
    env.setdefault("ERHE_DETERMINISTIC_CLOCK", "1")
    # A windowed editor launched in the background is unfocused: full rate, not the power save cap.
    env.setdefault("ERHE_DISABLE_POWER_SAVE", "1")
    # Every MCP call waits for a frame: frames follow each other, not the display's refresh.
    env.setdefault("ERHE_FRAME_PACING_ENFORCE", "0")
    return env


def log_path(working_directory=REPO_ROOT):
    """The log of an editor launched in that directory with one of the environments above."""
    return os.path.join(working_directory, LOG_FILE)


def default_editor():
    """Relative to the repository root, or ERHE_EDITOR as it is."""
    named = os.environ.get("ERHE_EDITOR")
    if named:
        return named
    return next((path for path in _CANDIDATES if os.path.isfile(os.path.join(REPO_ROOT, path))), _CANDIDATES[0])


def launch_editor(editor_exe, extra_arguments=(), working_directory=REPO_ROOT, environment=None, stderr_path=None, timeout_s=300.0,
                  mode_arguments=None):
    """Launches an editor (a path relative to the repository root, or absolute) and returns (process, port) once its log names
    the MCP port of this process and frame 12 is done. The environment is check_environment() and the mode MODE_ARGUMENTS unless given."""
    exe = editor_exe if os.path.isabs(editor_exe) else os.path.join(REPO_ROOT, editor_exe)
    if not os.path.isfile(exe):
        raise RuntimeError(f"no editor at {exe}")
    log = log_path(working_directory)
    os.makedirs(os.path.dirname(log), exist_ok=True)
    open(log, "w").close()
    flags = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0
    with open(stderr_path or os.devnull, "w", encoding="utf-8") as stderr_file:
        process = subprocess.Popen([exe, *(MODE_ARGUMENTS if mode_arguments is None else mode_arguments), *extra_arguments], cwd=working_directory,
                                   env=check_environment() if environment is None else environment,
                                   creationflags=flags, stdout=subprocess.DEVNULL, stderr=stderr_file)
    try:
        return process, _wait_ready(process, log, timeout_s)
    except BaseException:  # an interrupt too: nothing else knows the process yet
        process.kill()
        process.wait()
        raise


def _wait_ready(process, log, timeout_s):
    pattern = re.compile(r"MCP server: listening on 127\.0\.0\.1:(\d+) \(pid (\d+)")
    deadline = time.monotonic() + timeout_s
    while time.monotonic() < deadline:
        with open(log, "r", encoding="utf-8", errors="replace") as handle:
            text = handle.read()
        ports = [int(m.group(1)) for m in pattern.finditer(text) if int(m.group(2)) == process.pid]
        if ports and ("Main loop: completed frame 12" in text):
            return ports[0]
        # Before the MCP server answers, the log is the only report: read it again after a while, or at once when the process exits.
        try:
            code = process.wait(timeout=0.1)
        except subprocess.TimeoutExpired:
            continue
        raise RuntimeError(f"editor exited with {code} during startup; see {log}")
    raise RuntimeError(f"editor did not become ready; see {log}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=default_editor(), help="editor executable (repository-root relative or absolute)")
    parser.add_argument("arguments", nargs="*", help="arguments of the editor, after --")
    args = parser.parse_args()
    if sys.platform != "win32":
        try:
            os.setsid()  # the editor outlives the shell command that started it
        except PermissionError:
            pass  # a process group leader: an interactive shell, which leaves it running
    process, port = launch_editor(args.editor, args.arguments)
    print(json.dumps({"pid": process.pid, "port": port, "log": log_path()}))


if __name__ == "__main__":
    main()

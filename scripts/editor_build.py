"""Which editor executable a script launches, and in which mode (doc/agents/editor_runs.md "Headless runs").

default_editor() is the editor of the first build tree of this platform that has one; ERHE_EDITOR
names another. MODE_ARGUMENTS goes on the command line of every editor a verify script launches:
--headless, or nothing with ERHE_VERIFY_WINDOWED=1, for what only a window shows.
check_environment() and measurement_environment() are the environment of such an editor.
launch_editor() launches one and returns once it serves MCP calls. As a program it does that from a shell and
leaves the editor running:

    python3 scripts/editor_build.py [--editor <path>] [-- <editor arguments>]

prints {"pid": ..., "port": ..., "log": ...}; stop the editor by that pid. stop_editor() ends one of launch_editor().
"""

import argparse
import json
import os
import re
import shutil
import signal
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

# The scene that the checks work on: the editor itself starts with a light alone.
DEFAULT_SCENE_ARGUMENTS = ["--commands", "config/editor/commands_default_scene.json"]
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


def log_path(working_directory=REPO_ROOT, environment=None):
    """The editor log for the given launch environment, defaulting to the verify log."""
    relative_log = LOG_FILE if environment is None else (environment.get("ERHE_LOG_FILE") or os.path.join("logs", "log.txt"))
    return os.path.join(working_directory, relative_log)


def link(source, target):
    """Links target to source. Windows refuses a symbolic link without a privilege: then a junction, or the copy of a file."""
    try:
        os.symlink(source, target, target_is_directory=os.path.isdir(source))
    except OSError as error:
        if getattr(error, "winerror", None) != 1314:  # ERROR_PRIVILEGE_NOT_HELD
            raise
        if os.path.isdir(source):
            import _winapi  # of Windows only
            _winapi.CreateJunction(source, target)
        else:
            shutil.copy2(source, target)


def is_link(path):
    """Whether what is written below path lands elsewhere: a symbolic link or a junction."""
    return os.path.islink(path) or (sys.platform == "win32" and os.path.isjunction(path))


def default_editor():
    """Relative to the repository root, or ERHE_EDITOR as it is."""
    named = os.environ.get("ERHE_EDITOR")
    if named:
        return named
    return next((path for path in _CANDIDATES if os.path.isfile(os.path.join(REPO_ROOT, path))), _CANDIDATES[0])


def wait_for_process_condition(process, condition, timeout_s, description):
    """Read a log or other external state until it is ready, the process exits, or the timeout expires."""
    deadline = time.monotonic() + timeout_s
    while True:
        result = condition()
        if result:
            return result
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            raise RuntimeError(f"timed out waiting for {description}")
        try:
            code = process.wait(timeout=min(0.1, remaining))
        except subprocess.TimeoutExpired:
            continue
        raise RuntimeError(f"process {process.pid} exited with {code} while waiting for {description}")


def wait_for_json_file(process, path, timeout_s, description):
    """The content of a file that the process writes under another name and renames to path."""
    def read():
        try:
            with open(path, encoding="utf-8") as handle:
                return [json.load(handle)]
        except FileNotFoundError:
            return None
        except PermissionError:  # Windows refuses to open a file that is still being renamed to this path
            if sys.platform != "win32":
                raise
            return None

    return wait_for_process_condition(process, read, timeout_s, description)[0]


def wait_for_log_marker(process, log, marker, timeout_s):
    def marker_written():
        try:
            with open(log, encoding="utf-8", errors="replace") as handle:
                return marker in handle.read()
        except FileNotFoundError:
            return False

    return wait_for_process_condition(process, marker_written, timeout_s, f"{marker!r} in {log}")


def wait_for_measurement(process, seconds):
    """Let a wall-clock sample elapse without sending work to the editor."""
    try:
        code = process.wait(timeout=seconds)
    except subprocess.TimeoutExpired:
        return
    raise RuntimeError(f"process {process.pid} exited with {code} during a {seconds:g} s measurement interval")


def is_packaged(exe):
    """Whether the editor is that of a release package, as it tells itself (doc/erhe/file.md "Program directories")."""
    directory = os.path.dirname(os.path.realpath(exe))
    while True:
        resources = os.path.join(directory, "Resources") if os.path.basename(directory) == "Contents" else directory
        if os.path.isfile(os.path.join(resources, "erhe_package.txt")):
            return True
        parent = os.path.dirname(directory)
        if parent == directory:
            return False
        directory = parent


def output_path(log):
    """What the editor of that log prints on its standard streams, crash reports among it."""
    return os.path.splitext(log)[0] + "_output.txt"


class Logged_process(subprocess.Popen):
    """A program whose standard streams go to the file output_path(log). When it ends with an error, copies of its log and
    its output stay in failed/ beside the log, where no later run overwrites them, and the end of the output is printed."""

    KEPT_RUNS = 20

    def __init__(self, command, log, stderr_path=None, **arguments):
        self.log         = os.path.abspath(log)
        self.outputs     = [output_path(self.log), *([os.path.abspath(stderr_path)] if stderr_path else [])]
        self.is_reported = False
        os.makedirs(os.path.dirname(self.log), exist_ok=True)
        for path in (self.log, *self.outputs):
            open(path, "w").close()
        streams = [open(path, "a", encoding="utf-8") for path in self.outputs] # of the program: "a", so that two streams of one file do not overwrite each other
        try:
            super().__init__(command, stdout=streams[0], stderr=streams[-1], **arguments)
        finally:
            for stream in streams:
                stream.close()

    def poll(self):
        code = super().poll()
        self.report(code)
        return code

    def wait(self, timeout=None):
        code = super().wait(timeout)
        self.report(code)
        return code

    def report(self, code):
        if not code or self.is_reported:
            return
        self.is_reported = True
        directory = os.path.join(os.path.dirname(self.log), "failed")
        os.makedirs(directory, exist_ok=True)
        run = f"{time.strftime('%Y%m%d_%H%M%S')}_{self.pid}"
        for path in (self.log, *self.outputs):
            shutil.copyfile(path, os.path.join(directory, f"{run}_{os.path.basename(path)}"))
        print(f"{os.path.basename(self.args[0])} (pid {self.pid}) ended with {code}; log and output: {os.path.join(directory, run)}_*", file=sys.stderr, flush=True)
        for path in dict.fromkeys(self.outputs):
            with open(path, encoding="utf-8", errors="replace") as file:
                tail = file.read()[-4000:].strip()
            if tail:
                print(f"--- end of {os.path.basename(path)}\n{tail}\n---", file=sys.stderr, flush=True)
        runs = sorted({"_".join(name.split("_")[:3]) for name in os.listdir(directory)})
        for old in runs[:-self.KEPT_RUNS]:
            for name in os.listdir(directory):
                if name.startswith(old + "_"):
                    os.remove(os.path.join(directory, name))


def launch_editor(editor_exe, extra_arguments=(), working_directory=REPO_ROOT, environment=None, stderr_path=None, timeout_s=300.0,
                  mode_arguments=None, start_new_session=False, user_directory=None):
    """Launches an editor (a path relative to the repository root, or absolute) and returns (process, port) once its log names
    the MCP port of this process and frame 12 is done. An editor of a package gets --mcp, without which it serves no calls. The editor writes below user_directory, which is the working directory unless given. The environment is check_environment() and the mode MODE_ARGUMENTS unless given. It starts with the default scene unless extra_arguments name a start."""
    exe = editor_exe if os.path.isabs(editor_exe) else os.path.join(REPO_ROOT, editor_exe)
    if not os.path.isfile(exe):
        raise RuntimeError(f"no editor at {exe}")
    environment = check_environment() if environment is None else environment
    user_directory = os.path.abspath(user_directory or working_directory)
    log = log_path(user_directory, environment)
    # Without it an editor started in a directory that is no resource root writes into the clone of its executable.
    environment = dict(environment, ERHE_USER_DIRECTORY=user_directory)
    if is_packaged(exe) and ("--mcp" not in extra_arguments):
        extra_arguments = ["--mcp", *extra_arguments]
    if not any(argument in ("--commands", "--scene", "--no-scene") for argument in extra_arguments):
        extra_arguments = [*DEFAULT_SCENE_ARGUMENTS, *extra_arguments]
    flags = subprocess.CREATE_NO_WINDOW if sys.platform == "win32" else 0
    process = Logged_process([exe, *(MODE_ARGUMENTS if mode_arguments is None else mode_arguments), *extra_arguments], log, stderr_path,
                             cwd=working_directory, env=environment, creationflags=flags, start_new_session=start_new_session)
    try:
        return process, wait_for_editor_ready(process, log, timeout_s)
    except BaseException:  # an interrupt too: nothing else knows the process yet
        process.kill()
        process.wait()
        raise


def wait_for_editor_ready(process, log, timeout_s, *, editor_pid=None):
    """Wait for frame 12 and read the port of the editor, including one launched by a profiler."""
    pattern = re.compile(r"MCP server: listening on 127\.0\.0\.1:(\d+) \(pid (\d+)")
    pid = process.pid if editor_pid is None else editor_pid

    def ready_port():
        try:
            with open(log, "r", encoding="utf-8", errors="replace") as handle:
                text = handle.read()
        except FileNotFoundError:
            return None
        if "Main loop: completed frame 12" in text:
            return next((int(match.group(1)) for match in pattern.finditer(text) if int(match.group(2)) == pid), None)
        return None

    return wait_for_process_condition(process, ready_port, timeout_s, f"editor readiness in {log}")


def stop_editor(process, port, timeout_s=120.0):
    """Ends an editor as closing its window does, without a question about unsaved changes, and returns once it is gone.
    RuntimeError when its exit code is not 0, also that of one that had ended before, or when it had to be killed."""
    refusal = ""
    if process.poll() is None:
        if sys.platform == "win32":  # SIGTERM is TerminateProcess() there: no shutdown, and an exit code of its own
            from erhe_mcp import McpClient
            try:
                McpClient(port).call("request_exit")
            except (OSError, RuntimeError, ValueError) as error:  # an editor that crashes now tells more with its exit code
                refusal = f"; request_exit: {type(error).__name__}: {error}"
        else:
            process.send_signal(signal.SIGTERM)
        try:
            process.wait(timeout_s)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait()
            raise RuntimeError(f"the editor (pid {process.pid}) did not end in {timeout_s:g} s and was killed{refusal}") from None
    if process.returncode != 0:
        raise RuntimeError(f"the editor (pid {process.pid}) ended with exit code {process.returncode}{refusal}")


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

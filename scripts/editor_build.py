"""Which editor executable a script launches, and in which mode (doc/agents/editor_runs.md "Headless runs").

default_editor() is the editor of the first build tree of this platform that has one; ERHE_EDITOR
names another. MODE_ARGUMENTS goes on the command line of every editor a verify script launches:
--headless, or nothing with ERHE_VERIFY_WINDOWED=1, for what only a window shows.
check_environment() and measurement_environment() are the environment of such an editor.
"""

import os
import sys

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
    """Of an editor that is timed: the wall clock, without the window state of the user's sessions."""
    env = dict(os.environ, ERHE_AI_DRIVER="1", ERHE_LOG_FILE=LOG_FILE)
    # The default dock layout, not the one a windowed session left in the per-user .ini.
    env.setdefault("ERHE_DEFAULT_LAYOUT", "1")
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

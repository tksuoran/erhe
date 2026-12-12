"""Which editor executable a script launches, and in which mode (doc/agents/editor_runs.md "Headless runs").

default_editor() is the editor of the first build tree of this platform that has one; ERHE_EDITOR
names another. MODE_ARGUMENTS goes on the command line of every editor a verify script launches:
--headless, or nothing with ERHE_VERIFY_WINDOWED=1, for what only a window shows.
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

MODE_ARGUMENTS = [] if os.environ.get("ERHE_VERIFY_WINDOWED") == "1" else ["--headless"]


def default_editor():
    """Relative to the repository root, or ERHE_EDITOR as it is."""
    named = os.environ.get("ERHE_EDITOR")
    if named:
        return named
    return next((path for path in _CANDIDATES if os.path.isfile(os.path.join(REPO_ROOT, path))), _CANDIDATES[0])

#!/usr/bin/env python3
"""Check the rules of AGENTS.md that a pattern can decide, over the tracked files of the repository.

- "Text Encoding": sources and Markdown files hold ASCII only, without a byte order mark.
- "C++ Coding Style": `near`, `far` and `small` are not identifiers (macros of <windows.h>).
- "Machine-Neutral Committed Files": no path below a home directory or on a drive of one machine.
- "Logging": no printf family and no std::cout / std::cerr in the sources, except in PRINT_FILES and tests.
- Dependencies: no commit is pinned with GIT_SHALLOW, which fails once its branch has moved on.

Exit code 0 when clean, 1 otherwise. Run from anywhere; ctest runs it as `check_source_rules`:

    py -3 scripts/check_source_rules.py
"""

from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent

CPP_SUFFIXES = (".cpp", ".hpp", ".h", ".mm", ".inl")
CPP_ROOTS    = ("src/erhe/", "src/editor/", "src/hextiles/", "src/bfxr/", "src/example/", "src/hello_swap/")

# Files of other projects, kept as they came.
THIRD_PARTY = re.compile(
    r"^src/(?!erhe/|editor/|hextiles/|bfxr/|example/|hello_swap/)[^/]+/|"
    r"(^|/)(wuffs-v0\.4\.c|renderdoc_app\.h|robin_hood\.h|FastNoiseLite\.h|constexpr-xxh3\.h|ImViewGuizmo\.(h|cpp)|"
    r"(imgui_node_editor|crude_json|imgui_canvas|imgui_bezier_math|imgui_extra_math)[^/]*)$"
    r"|/mikktspace/"
)

# Where the log is not open yet, cannot be used, or the text is the output (AGENTS.md "Logging").
PRINT_FILES = (
    "src/bfxr/main.cpp",
    "src/editor/crash_handler.cpp",
    "src/editor/main.cpp",
    "src/editor/net_test.cpp",
    "src/erhe/file/erhe_file/program_directories.cpp",
    "src/erhe/geometry/erhe_geometry/geometry.cpp",
    "src/erhe/geometry/erhe_geometry/operation/remesh.cpp",
    "src/erhe/smoke/main.cpp",
    "src/erhe/verify/erhe_verify/verify.cpp",
    "src/hextiles/agent/main.cpp",
    "src/hextiles/main.cpp",
)

BANNED = re.compile(r"(?<![\w.>:])(near|far|small)\b(?!\s*::)")
PRINT  = re.compile(r"\b(?:f|v|vf)?printf\s*\(|\b(?:f?puts|putchar)\s*\(|\bstd::(?:cout|cerr|clog)\b")

HOME_PATH    = re.compile(r"/(?:Users|home)/(?!<|runner\b|user\b|me\b)[A-Za-z][\w.-]*/|[A-Za-z]:[\\/]+Users[\\/]+(?![<%])\w")
DRIVE_PATH   = re.compile(r"(?<![A-Za-z0-9_%\\])[A-Za-z]:(?:\\(?!n|t\b|\")|/(?!/))[A-Za-z_][\w.-]*")
DRIVE_PUBLIC = re.compile(r"[A-Za-z]:[\\/]+(?:Program Files|msys64|Users[\\/]+[<%])", re.IGNORECASE)
PATH_SUFFIXES = CPP_SUFFIXES + (".md", ".py", ".sh", ".bat", ".txt", ".cmake", ".yml", ".json", ".svg", ".glsl", ".vert", ".frag", ".comp")
# Files whose drive paths are examples or test values.
PATH_FILES = (
    "AGENTS.md",
    "scripts/check_source_rules.py",
    "src/erhe/codegen/generate.py",
    "doc/erhe/gltf.md",
    "src/erhe/gltf/erhe_gltf/gltf_uri.cpp",
    "src/erhe/gltf/test/test_gltf_parse.cpp",
    "src/erhe/window/erhe_window/browser.cpp",
    "src/erhe/window/test/test_browser.cpp",
)

TOKEN = re.compile(
    r'//(?:\\\n|[^\n])*'
    r'|/\*.*?\*/'
    r'|\b(?:u8|u|U|L)?R"([^\s()\\]{0,16})\(.*?\)\1"'
    r'|"(?:\\.|[^"\\\n])*"'
    r"|(?<![0-9A-Za-z_])'(?:\\.|[^'\\\n])+'",
    re.S
)


def strip_code(text: str) -> str:
    """The text without comments and literals, with the same line numbers."""
    return TOKEN.sub(lambda match: " " + ("\n" * match.group(0).count("\n")), text)


def tracked_files() -> list[str]:
    listing = subprocess.run(["git", "-C", str(REPO_ROOT), "ls-files", "-z"], check=True, capture_output=True).stdout
    return [path for path in listing.decode("utf-8").split("\0") if path]


def check_file(path: str, data: bytes) -> list[str]:
    problems = []
    is_cpp   = path.startswith(CPP_ROOTS) and path.endswith(CPP_SUFFIXES)

    if is_cpp or path.endswith(".md"):
        if data.startswith(b"\xef\xbb\xbf"):
            problems.append(f"{path}:1: byte order mark")
            data = data[3:]
        if not data.isascii():
            for number, line in enumerate(data.split(b"\n"), 1):
                if not line.isascii():
                    problems.append(f"{path}:{number}: a character that is not ASCII")

    text = data.decode("utf-8", "replace")

    if path.endswith(PATH_SUFFIXES) and (path not in PATH_FILES):
        for number, line in enumerate(text.split("\n"), 1):
            drive = DRIVE_PATH.search(line)
            if HOME_PATH.search(line) or ((drive is not None) and (DRIVE_PUBLIC.match(line, drive.start()) is None)):
                problems.append(f"{path}:{number}: path of one machine")

    if is_cpp:
        for number, line in enumerate(strip_code(text).split("\n"), 1):
            if BANNED.search(line):
                problems.append(f"{path}:{number}: near, far and small are macros on Windows")
            if PRINT.search(line) and ("/test/" not in path) and (path not in PRINT_FILES):
                problems.append(f"{path}:{number}: output without the log")
    return problems


def check_shallow_pins(text: str) -> list[str]:
    """A shallow clone has a commit only while it is the newest of its branch: pin its archive (URL, URL_HASH) instead."""
    problems = []
    for package in re.finditer(r"CPMAddPackage\s*\((.*?)\n\s*\)", text, re.DOTALL):
        if re.search(r"GIT_TAG\s+[0-9a-f]{40}\b", package[1]) and re.search(r"GIT_SHALLOW\s+(TRUE|ON)\b", package[1]):
            problems.append(f"CMakeLists.txt:{text.count(chr(10), 0, package.start()) + 1}: a commit is pinned with GIT_SHALLOW")
    return problems


def main() -> int:
    problems = check_shallow_pins((REPO_ROOT / "CMakeLists.txt").read_text(encoding="utf-8"))
    for path in tracked_files():
        file = REPO_ROOT / path
        if (THIRD_PARTY.search(path) is None) and path.endswith(PATH_SUFFIXES) and file.is_file():
            problems += check_file(path, file.read_bytes())
    for problem in problems:
        print(problem)
    print(f"check_source_rules: {len(problems)} problem(s)")
    return 1 if problems else 0


if __name__ == "__main__":
    sys.exit(main())

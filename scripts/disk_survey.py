#!/usr/bin/env python3
"""Measure what takes disk space around this repository: build trees, caches, logs, worktrees, scratch directories.

Deletes nothing. For each item: size, days since the newest file in it was written, and what speaks against removing it.
How to read the result and what may be removed: .claude/skills/erhe-disk-cleanup/SKILL.md.

Usage:
    py -3 scripts/disk_survey.py [--min-mib N] [--no-home] [--root DIR ...] [--json FILE]
"""

import argparse
import concurrent.futures
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path

REPO_ROOT = Path(__file__).resolve().parent.parent
MIB       = 1024 * 1024
EXPANDED  = {"build", "logs", ".claude"}  # listed by their children

# What a directory of this name is, and what it costs to have it again.
KINDS = [
    (r"(^|/)\.cpm_cache$",                       "cpm",      "downloaded again by the next configure (network)"),
    (r"(^|/)(build|build_[^/]*|cmake-build-[^/]*)(/[^/]+)?$", "build", "configured and built again (minutes to half an hour)"),
    (r"(^|/)android-[^/]+/(.*/)?(\.cxx|build|\.gradle)$", "build", "built again by Gradle"),
    (r"(^|/)(spirv_cache|pipeline_cache)$",      "cache",    "filled again; the next start of each program is slow"),
    (r"(^|/)(cache|__pycache__)$",               "cache",    "filled again"),
    (r"(^|/)logs(/.*)?$",                        "logs",     "not made again: look inside first"),
    (r"(^|/)(state|config|memory-bank)(/|$)",    "user",     "the user's data: keep"),
    (r"(^|/)res(/|$)",                           "assets",   "downloaded or made by hand: ask for each one"),
]


def run(arguments, cwd=None):
    result = subprocess.run(arguments, cwd=cwd, capture_output=True, text=True, encoding="utf-8", errors="replace")
    return result.stdout if result.returncode == 0 else ""


def is_junction(path):
    """A directory link of Windows, which is_symlink() does not tell; Python before 3.12 cannot either."""
    return getattr(os.path, "isjunction", lambda _: False)(path)


def is_link(path):
    return os.path.islink(path) or is_junction(path)


def measure(path):
    """(bytes on disk, time of the newest file, files that could not be read, junctions) without following links."""
    total, newest, unreadable, junctions = 0, 0.0, 0, 0
    seen = set()  # files with several links count once
    pending = [str(path)]
    try:
        if not os.path.isdir(path) or is_link(path):
            info = os.lstat(path)
            return getattr(info, "st_blocks", (info.st_size + 511) // 512) * 512, info.st_mtime, 0, 0
    except OSError:
        return 0, 0.0, 1, 0
    while pending:
        try:
            with os.scandir(pending.pop()) as entries:
                for entry in entries:
                    try:
                        info = entry.stat(follow_symlinks=False)
                    except OSError:
                        unreadable += 1
                        continue
                    if entry.is_dir(follow_symlinks=False):
                        if is_junction(entry.path):
                            junctions += 1
                            continue
                        pending.append(entry.path)
                        continue
                    if info.st_nlink > 1:
                        if (info.st_dev, info.st_ino) in seen:
                            continue
                        seen.add((info.st_dev, info.st_ino))
                    total += getattr(info, "st_blocks", (info.st_size + 511) // 512) * 512
                    newest = max(newest, info.st_mtime)
        except OSError:
            unreadable += 1
    return total, newest, unreadable, junctions


def get_worktrees(repo):
    worktrees = []
    for block in run(["git", "worktree", "list", "--porcelain"], repo).strip().split("\n\n"):
        lines = block.splitlines()
        if lines and lines[0].startswith("worktree "):
            worktrees.append({"path": Path(lines[0][9:]), "locked": any(line.startswith("locked") for line in lines)})
    return worktrees


def describe_worktree(worktree):
    """What would be lost with the worktree."""
    path = worktree["path"]
    if not path.is_dir():
        return ["directory is gone: git worktree prune"]
    changed   = len(run(["git", "status", "--porcelain"], path).splitlines())
    branch    = run(["git", "branch", "--show-current"], path).strip() or "detached"
    unmerged  = sum(1 for line in run(["git", "cherry", "origin/main", "HEAD"], path).splitlines() if line.startswith("+"))
    unpushed  = run(["git", "rev-list", "--count", "HEAD", "--not", "--remotes"], path).strip()
    notes = [f"branch {branch}"]
    if worktree["locked"]:
        notes.append("LOCKED")
    if changed:
        notes.append(f"{changed} UNCOMMITTED FILES")
    if unmerged:
        notes.append(f"{unmerged} COMMITS NOT IN origin/main ({unpushed} on no remote)")
    return notes


def get_ignored(root):
    """Ignored and untracked entries of a checkout, the whole directory where nothing in it is tracked."""
    entries = []
    for arguments in (["--ignored", "--exclude-standard"], ["--exclude-standard"]):
        for line in run(["git", "ls-files", "-z", "--others", "--directory", *arguments], root).split("\0"):
            if line:
                entries.append(root / line.rstrip("/"))
    result = []
    for entry in dict.fromkeys(entries):
        if is_link(entry) or (entry / ".git").exists() or (entry.name == "worktrees"):
            continue  # a link takes no space; a worktree is listed as one
        if (entry.name in EXPANDED) and (entry.parent == root) and entry.is_dir():
            result.extend(child for child in entry.iterdir() if not is_link(child) and child.name != "worktrees")
        else:
            result.append(entry)
    listed = set(result)
    return [entry for entry in dict.fromkeys(result) if not any(parent in listed for parent in entry.parents)]


def get_scratch():
    """Scratch directories of agent sessions in the directories for temporary files."""
    result = []
    for base in dict.fromkeys(Path(p).resolve() for p in (tempfile.gettempdir(), "/tmp", "/private/tmp") if os.path.isdir(p)):
        for top in base.glob("claude*"):
            sessions = top / "s"
            if top.is_dir() and not is_link(top):
                children = [c for c in top.iterdir() if c != sessions] + (list(sessions.iterdir()) if sessions.is_dir() else [])
                result.extend(c for c in children if not is_link(c))
    return result


def get_home_places():
    home  = Path.home()
    local = Path(os.environ.get("LOCALAPPDATA", home / "AppData/Local"))
    parents = [home / ".cache", home / "Library/Caches", home / "Library/Developer/Xcode/DerivedData"]
    single  = [
        home / ".conan2", home / ".ccache", home / ".gradle", home / ".android", home / ".nuget", home / ".npm", home / ".cargo/registry",
        home / ".local/share/Trash", home / ".Trash", home / "Downloads", home / "snap", Path("/var/lib/systemd/coredump"), Path("/var/log/journal"),
        Path("/var/cache/apt/archives"), local / "CrashDumps", local / "NuGet", local / "ccache", local / "Temp", local / "pip/Cache",
    ]
    result = [child for parent in parents if parent.is_dir() for child in parent.iterdir()]
    return [p for p in result + single if p.exists() and not is_link(p)]


def get_used_paths():
    """Paths that running processes have as program, working directory, argument or open file; None: not known here."""
    if not Path("/proc/self/fd").is_dir():
        return None
    used = set()
    for process in Path("/proc").iterdir():
        if not process.name.isdigit() or int(process.name) == os.getpid():
            continue
        try:
            name = (process / "comm").read_text().strip()
            links = [process / "exe", process / "cwd", *(process / "fd").iterdir()]
            arguments = (process / "cmdline").read_bytes().decode("utf-8", "replace").split("\0")
        except OSError:
            continue
        for link in links:
            try:
                used.add((os.readlink(link), f"{name} {process.name}"))
            except OSError:
                pass
        used.update((argument, f"{name} {process.name}") for argument in arguments if argument.startswith("/"))
    return used


def is_inside(path, directory):
    return path == directory or path.startswith(directory + os.sep)


def get_kind(path, root):
    text = path.relative_to(root).as_posix() if (root is not None and path.is_relative_to(root)) else path.as_posix()
    for pattern, kind, cost in KINDS:
        if re.search(pattern, text):
            return kind, cost
    return "other", "not known: look inside first"


def get_build_notes(path):
    cache = path / "CMakeCache.txt"
    if not cache.is_file():
        return []
    values = dict(re.findall(r"(?m)^(CMAKE_HOME_DIRECTORY|CMAKE_BUILD_TYPE|CPM_SOURCE_CACHE):\w+=(.*)$", cache.read_text(encoding="utf-8", errors="replace")))
    source = values.get("CMAKE_HOME_DIRECTORY", "")
    notes = [values["CMAKE_BUILD_TYPE"]] if values.get("CMAKE_BUILD_TYPE") else []
    if source and not Path(source).is_dir():
        notes.append(f"its source {source} is gone")
    return notes


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--min-mib", type=float, default=100.0, help="smaller items are only summed (default 100)")
    parser.add_argument("--no-home", action="store_true", help="only the repository, its worktrees and the scratch directories")
    parser.add_argument("--root", action="append", type=Path, default=[], metavar="DIR", help="also list the children of DIR")
    parser.add_argument("--json", type=Path, metavar="FILE", help="also write every item; the small ones without a check of their use")
    arguments = parser.parse_args()

    sys.stdout.reconfigure(encoding="utf-8", errors="replace")  # a redirected stdout of Windows has no place for every file name
    begin     = time.time()
    worktrees = get_worktrees(REPO_ROOT)
    main_root = worktrees[0]["path"] if worktrees else REPO_ROOT
    items     = []  # (section, path, root, notes)
    for worktree in worktrees:
        if worktree["path"].is_dir():
            items.extend(("In checkouts", entry, worktree["path"], []) for entry in get_ignored(worktree["path"]))
    checkouts = [str(worktree["path"]) for worktree in worktrees[1:]]
    items.extend(("Scratch directories", entry, None, []) for entry in get_scratch())
    if not arguments.no_home:
        items.extend(("Caches and other places in the home directory", entry, None, []) for entry in get_home_places())
    for root in arguments.root:
        items.extend((f"In {root}", entry, None, []) for entry in root.resolve().iterdir() if not is_link(entry))

    with concurrent.futures.ProcessPoolExecutor(max_workers=min(8, os.cpu_count() or 1)) as pool:
        sizes          = list(pool.map(measure, [item[1] for item in items], chunksize=1))
        worktree_sizes = list(pool.map(measure, [worktree["path"] for worktree in worktrees[1:]], chunksize=1))

    used  = get_used_paths()
    notes_text = ""
    for document in [*(main_root / "memory-bank").rglob("*.md"), *(REPO_ROOT / "doc/plans").rglob("*.md")]:
        notes_text += document.read_text(encoding="utf-8", errors="replace")
    links = []
    for worktree in worktrees:
        if worktree["path"].is_dir():
            links.extend((os.path.realpath(child), str(child)) for child in worktree["path"].iterdir() if is_link(child))

    def get_warnings(path, root):
        text     = str(path)
        warnings = []
        if used is None:
            warnings.append("use by programs not checked")
        else:
            users = sorted({user for used_path, user in used if is_inside(used_path, text)})
            if users:
                warnings.append(f"IN USE by {', '.join(users[:3])}{' ...' if len(users) > 3 else ''}")
        linked = [link for target, link in links if is_inside(target, text) and not is_inside(link, text)]
        if linked:
            warnings.append(f"LINKED from {linked[0]}")
        inner = [checkout for checkout in checkouts if is_inside(checkout, text) and checkout != text]
        if inner:
            warnings.append(f"HOLDS {len(inner)} WORKTREES")
        name = path.relative_to(root).as_posix() if (root is not None and path.is_relative_to(root)) else path.as_posix()
        if (name in notes_text) if ("/" in name) else False:
            warnings.append("NAMED IN THE NOTES")
        return warnings

    def format_line(size, newest, text, notes, unreadable, junctions):
        age = f"{max(0.0, begin - newest) / 86400.0:5.0f} d" if newest > 0 else "      -"
        if unreadable:
            notes = [*notes, f"{unreadable} entries not readable"]
        if junctions:
            notes = [*notes, f"HOLDS {junctions} JUNCTIONS"]
        return f"{size / MIB:9.0f} MiB {age}  {text}{'  | ' + '; '.join(notes) if notes else ''}"

    disk = shutil.disk_usage(main_root)
    print(f"Disk of the repository: {disk.free / MIB / 1024:.0f} GiB free of {disk.total / MIB / 1024:.0f} GiB")
    print("Size, days since the newest file was written, path | notes. Nothing is deleted.")
    records = []
    print("\nWorktrees (with everything in them)")
    for worktree, (size, newest, unreadable, junctions) in sorted(zip(worktrees[1:], worktree_sizes), key=lambda pair: -pair[1][0]):
        notes = describe_worktree(worktree) + get_warnings(worktree["path"], None)
        print(format_line(size, newest, worktree["path"], notes, unreadable, junctions))
        records.append({"section": "Worktrees", "path": str(worktree["path"]), "bytes": size, "newest": newest, "notes": notes})
    for section in dict.fromkeys(item[0] for item in items):
        print(f"\n{section}")
        rows  = [(item, size) for item, size in zip(items, sizes) if item[0] == section]
        small = 0
        for (_, path, root, _), (size, newest, unreadable, junctions) in sorted(rows, key=lambda row: -row[1][0]):
            kind, cost = get_kind(path, root)
            is_listed  = size >= arguments.min_mib * MIB
            notes      = [f"{kind}: {cost}"] if (root is not None) else []
            if is_listed:
                notes += get_build_notes(path) + get_warnings(path, root)
            if is_listed or arguments.json:
                records.append({"section": section, "path": str(path), "bytes": size, "newest": newest, "kind": kind, "notes": notes})
            if is_listed:
                print(format_line(size, newest, path, notes, unreadable, junctions))
            else:
                small += size
        print(f"{small / MIB:9.0f} MiB          in smaller items")
    if arguments.json:
        arguments.json.write_text(json.dumps(records, indent=2), encoding="utf-8")
    print(f"\nMeasured in {time.time() - begin:.0f} s.")
    return 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Tests release packages where no repository file is in reach (doc/building.md "Testing a package").

    python3 scripts/package_verify.py <archive> ... [--keep] [--no-trace]

Each archive is unpacked into a new temporary directory, which is made read-only; the programs get an empty working
directory, a user directory of their own and no ERHE_* variable of the caller. On Linux every run is traced with
strace: a file of the package that was looked for and is not there fails unless scripts/package_optional.txt names it,
and an installed file that no run opened fails unless scripts/package_unopened.txt names it.

The archives are tested side by side, and so are the runs of one archive; one editor runs at a time.

--keep      leaves the temporary directory, with the logs, the traces and the screenshots
--no-trace  tests without the trace, on Linux without strace too
"""

import argparse
import concurrent.futures
import fnmatch
import hashlib
import importlib.util
import json
import os
import re
import shutil
import signal
import stat
import subprocess
import sys
import tarfile
import tempfile
import threading
import urllib.request
import zipfile

import bfxr_verify
import editor_build
import hextiles_verify
import mcp_call

SCRIPTS        = os.path.dirname(os.path.abspath(__file__))
OPTIONAL_LIST  = os.path.join(SCRIPTS, "package_optional.txt")
UNOPENED_LIST  = os.path.join(SCRIPTS, "package_unopened.txt")
RUN_TIMEOUT_S  = 600
CALL_TIMEOUT_S = 120

# Synths of bfxr that the release wrappers leave out (doc/bfxr.md "Footsteppr")
BFXR_ABSENT_SYNTHS = ["Footsteppr"]

# Libraries a package may take from the system (doc/plans/releases.md P12, P13)
LINUX_SYSTEM_LIBRARIES = [
    "linux-vdso.so.1", "ld-linux-*.so.*", "libc.so.6", "libm.so.6", "libgcc_s.so.1", "libstdc++.so.6", "libatomic.so.1", "libz.so.1",
    "libX11.so.6", "libxcb.so.1", "libXau.so.6", "libXdmcp.so.6", "libbsd.so.0", "libmd.so.0", # the last five are libX11 and what it needs
]
MACOS_SYSTEM_PREFIXES    = ["/usr/lib/", "/System/"]
WINDOWS_SYSTEM_LIBRARIES = [
    "msvcp140.dll", "msvcp140_atomic_wait.dll", "vcruntime140.dll", "vcruntime140_1.dll", "api-ms-win-*.dll", "advapi32.dll",
    "bcrypt.dll", "cfgmgr32.dll", "comdlg32.dll", "crypt32.dll", "dbghelp.dll", "dwmapi.dll", "gdi32.dll", "imm32.dll",
    "iphlpapi.dll", "kernel32.dll", "ntdll.dll", "ole32.dll", "oleaut32.dll", "setupapi.dll", "shell32.dll", "shlwapi.dll",
    "user32.dll", "uxtheme.dll", "version.dll", "winmm.dll", "ws2_32.dll",
]


class Report:
    """The check lines of one run; they are printed together when it ends."""

    lock = threading.Lock()
    check_count = 0
    failures = []

    def __init__(self, title):
        self.title = title
        self.lines = []
        self.failed = []

    def check(self, condition, text):
        self.lines.append(f"{'ok  ' if condition else 'FAIL'} {text}")
        if not condition:
            self.failed.append(f"{self.title}: {text}")
        return condition

    def note(self, text):
        self.lines.append(f"     {text}")

    def flush(self):
        with Report.lock:
            print("\n".join([f"== {self.title}", *self.lines]), flush=True)
            Report.check_count += sum(1 for line in self.lines if not line.startswith("     "))
            Report.failures.extend(self.failed)


# ---- the list files and the trace ----

def read_list(path):
    """Lines '<program or *> <pattern of a path in the package> <reason>'."""
    entries = []
    with open(path, encoding="utf-8") as file:
        for number, line in enumerate(file, start=1):
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            fields = line.split(None, 2)
            if len(fields) != 3:
                raise SystemExit(f"{path}:{number}: <program> <pattern> <reason> expected")
            entries.append(tuple(fields))
    return entries


def is_listed(entries, program, path):
    return any(who in ("*", program) and fnmatch.fnmatchcase(path, pattern) for who, pattern, _ in entries)


def unescape(text):
    """A string of strace: C escapes, with the bytes of a UTF-8 name as octal."""
    return text.encode("latin-1", "replace").decode("unicode_escape").encode("latin-1", "replace").decode("utf-8", "replace")


QUOTED     = r'"((?:[^"\\]|\\.)*)"'
PATH_ARG   = re.compile(r'(?:(?:AT_FDCWD|\d+)<([^>]*)>, )?' + QUOTED)
WRITE_CALL = re.compile(r"mkdir|unlink|rename|rmdir|link|chmod|chown|truncate|utime|creat|mknod")


class Trace:
    """What the traced processes did below a package."""

    def __init__(self, package):
        self.package = package + os.sep
        self.opened = set()
        self.missing = set()
        self.written = set()

    def relative(self, path, directory):
        if not os.path.isabs(path):
            if not directory:
                return None
            path = os.path.join(directory, path)
        path = os.path.normpath(path)
        return path[len(self.package):].replace(os.sep, "/") if path.startswith(self.package) else None

    def read(self, trace_path):
        unfinished = {}
        with open(trace_path, encoding="latin-1") as file:
            for line in file:
                pid, _, text = line.rstrip("\n").partition(" ")
                text = text.lstrip()
                if text.endswith("<unfinished ...>"):
                    unfinished[pid] = text[:-len("<unfinished ...>")]
                    continue
                resumed = re.match(r"<\.\.\. \w+ resumed>(.*)", text)
                if resumed:
                    text = unfinished.pop(pid, "") + resumed.group(1)
                self.read_call(text)

    def read_call(self, text):
        match = re.match(r"(\w+)\((.*)\)\s+= (.*)$", text)
        if not match:
            return
        name, arguments, result = match.groups()
        paths = PATH_ARG.findall(arguments)
        if name in ("execve", "getcwd"):
            paths = paths[:1] if name == "execve" else []
        is_open = name in ("open", "openat", "openat2")
        writes = (is_open and re.search(r"O_WRONLY|O_RDWR|O_CREAT", arguments) is not None) or (WRITE_CALL.search(name) is not None and name not in ("readlink", "readlinkat"))
        failed = result.startswith("-1")
        for directory, quoted in paths:
            relative = self.relative(unescape(quoted), unescape(directory))
            if relative is None:
                continue
            if writes and ("EEXIST" not in result):
                self.written.add(relative)
            if failed:
                if ("ENOENT" in result) or ("ENOTDIR" in result):
                    self.missing.add(relative)
            elif is_open or (name == "execve"):
                self.opened.add(relative)
                resolved = re.match(r"\d+<(.*)>$", result) # through a symbolic link
                target = self.relative(unescape(resolved.group(1)), None) if resolved else None
                if target is not None:
                    self.opened.add(target)


# ---- runs ----

def end_process(process):
    """Ends a process that this script started in a session of its own, with what that process started."""
    if os.name == "posix":
        try:
            os.killpg(process.pid, signal.SIGKILL)
        except ProcessLookupError:
            pass
    elif process.poll() is None:
        process.kill()
    process.wait()


def run_process(command, directory, environment, output_path, timeout_s=RUN_TIMEOUT_S):
    """Runs a command in a process group of its own, which is ended with it; returns the exit code and the output."""
    with open(output_path, "w", encoding="utf-8") as output:
        process = subprocess.Popen(command, cwd=directory, env=environment, stdout=output, stderr=subprocess.STDOUT, start_new_session=os.name == "posix")
        try:
            code = process.wait(timeout=timeout_s)
        except subprocess.TimeoutExpired:
            code = -1
        finally:
            end_process(process)
    with open(output_path, encoding="utf-8", errors="replace") as file:
        return code, file.read()


class Package:
    def __init__(self, archive, root, is_traced):
        name = os.path.basename(archive)
        match = re.match(r"(editor|hextiles|bfxr)-(.+)-(linux|macos|windows)-[^-]+\.(tar\.gz|zip)$", name)
        if not match:
            raise SystemExit(f"{name} is not named as a package: <program>-<version>-<platform>-<processor>.tar.gz or .zip")
        self.archive = archive
        self.program, self.version, self.platform = match.group(1), match.group(2), match.group(3)
        self.is_traced = is_traced
        self.root = os.path.join(root, self.program)
        unpack_directory = os.path.join(self.root, "p\u00e4ck \u00e4ge \u65e5") # a space and characters outside ASCII
        self.working = os.path.join(self.root, "cwd")
        self.output = os.path.join(self.root, "output")
        for directory in (unpack_directory, self.working, self.output):
            os.makedirs(directory)
        unpack(archive, unpack_directory)
        entries = os.listdir(unpack_directory)
        if len(entries) != 1:
            raise SystemExit(f"{name} holds {len(entries)} entries, not one directory")
        self.directory = os.path.join(unpack_directory, entries[0])
        suffix = ".exe" if sys.platform == "win32" else ""
        self.resources, self.programs = self.directory, self.directory
        if self.platform == "macos":
            contents = os.path.join(self.directory, f"{self.program}.app", "Contents")
            self.resources, self.programs = os.path.join(contents, "Resources"), os.path.join(contents, "MacOS")
        self.executable = os.path.join(self.programs, self.program + suffix)
        self.traces = []
        set_writable(self.directory, False)
        self.files = self.list_files()

    def list_files(self):
        """Every file and link of the package with its contents."""
        files = {}
        for directory, directories, names in os.walk(self.directory):
            for name in names + [entry for entry in directories if os.path.islink(os.path.join(directory, entry))]:
                path = os.path.join(directory, name)
                relative = os.path.relpath(path, self.directory).replace(os.sep, "/")
                if os.path.islink(path):
                    files[relative] = "-> " + os.readlink(path)
                else:
                    with open(path, "rb") as file:
                        files[relative] = hashlib.sha256(file.read()).hexdigest()
        return files

    def user_directory(self, name):
        path = os.path.join(self.root, "user", name)
        os.makedirs(path, exist_ok=True)
        return path

    def environment(self, user_directory, **variables):
        environment = {key: value for key, value in os.environ.items() if not key.startswith("ERHE_")}
        environment.update(ERHE_USER_DIRECTORY=user_directory, ERHE_DETERMINISTIC_CLOCK="1", ERHE_DEFAULT_LAYOUT="1", ERHE_AUTOMATED_TEST="1", **variables)
        return environment

    def traced(self, name, command):
        """The command of a run that is part of the trace."""
        if self.is_traced:
            trace = os.path.join(self.output, f"{name}.strace")
            self.traces.append(trace)
            command = ["strace", "-f", "--seccomp-bpf", "-y", "-s", "4096", "-e", "trace=%file", "-e", "signal=none", "-o", trace, *command]
        return command

    def run(self, name, command, environment):
        return run_process(self.traced(name, command), self.working, environment, os.path.join(self.output, f"{name}.txt"))


def unpack(archive, directory):
    if archive.endswith(".zip"):
        with zipfile.ZipFile(archive) as file:
            file.extractall(directory)
            for entry in file.infolist(): # zipfile drops the permissions
                mode = entry.external_attr >> 16
                if mode and not entry.is_dir():
                    os.chmod(os.path.join(directory, entry.filename), stat.S_IMODE(mode))
    else:
        with tarfile.open(archive) as file:
            if hasattr(tarfile, "data_filter"):
                file.extractall(directory, filter="data")
            else:
                file.extractall(directory)


def set_writable(directory, is_writable):
    for root, _, names in os.walk(directory, topdown=False):
        for path in [*(os.path.join(root, name) for name in names), root]:
            if os.path.islink(path):
                continue
            mode = os.stat(path).st_mode
            os.chmod(path, (mode | stat.S_IWUSR) if is_writable else (mode & ~(stat.S_IWUSR | stat.S_IWGRP | stat.S_IWOTH)))


def is_drawn(path):
    """Whether the picture is there and not of one color."""
    from PIL import Image
    if not os.path.isfile(path):
        return False
    with Image.open(path) as image:
        return any(low != high for low, high in image.convert("RGB").getextrema())


def get_needed_libraries(path):
    """(name, where it resolves to or None) of each library that the file needs."""
    if sys.platform == "win32":
        output = subprocess.run(["dumpbin", "/nologo", "/dependents", path], check=True, capture_output=True, text=True).stdout
        return [(name, None) for name in re.findall(r"^\s+(\S+\.dll)\s*$", output, re.MULTILINE | re.IGNORECASE)]
    if sys.platform == "darwin":
        output = subprocess.run(["otool", "-L", path], check=True, capture_output=True, text=True).stdout
        return [(line.split(" (")[0].strip(), None) for line in output.splitlines()[1:]]
    output = subprocess.run(["ldd", path], check=True, capture_output=True, text=True).stdout
    libraries = []
    for line in output.splitlines():
        match = re.match(r"\s*(\S+)(?: => (.*?))?(?: \(0x[0-9a-f]+\))?$", line)
        if match:
            libraries.append((match.group(1), match.group(2)))
    return libraries


def is_allowed_library(package, name, target, packaged_names):
    if sys.platform == "win32":
        return (name in packaged_names) or any(fnmatch.fnmatch(name.lower(), pattern) for pattern in WINDOWS_SYSTEM_LIBRARIES)
    if sys.platform == "darwin":
        return any(name.startswith(prefix) for prefix in MACOS_SYSTEM_PREFIXES) or (name.startswith("@") and os.path.basename(name) in packaged_names)
    if (target is not None) and target.startswith(package.directory + os.sep):
        return True
    return (target != "not found") and any(fnmatch.fnmatch(os.path.basename(name), pattern) for pattern in LINUX_SYSTEM_LIBRARIES)


def check_files_and_start(package):
    """The rows of "Package test" that need no window: libraries, version, notices."""
    report = Report(f"{package.program}: start")
    tool = {"win32": "dumpbin", "darwin": "otool"}.get(sys.platform, "ldd")
    if shutil.which(tool) is None:
        report.check(False, f"{tool} is not installed")
    else:
        packaged_names = {os.path.basename(path) for path in package.files}
        binaries = [package.executable] + [os.path.join(package.directory, path) for path in package.files
                                           if re.search(r"\.so(\.|$)|\.dylib$|\.dll$", path) and not package.files[path].startswith("-> ")]
        foreign = sorted({f"{name} => {target}" if target else name for binary in binaries for name, target in get_needed_libraries(binary)
                          if not is_allowed_library(package, name, target, packaged_names)})
        report.check(not foreign, f"{tool}: the {len(binaries)} binaries need the package and the system only" + (f", not {', '.join(foreign)}" if foreign else ""))

    environment = package.environment(package.user_directory("start"))
    code, text = package.run("help", [package.executable, "--help"], environment)
    report.check(code == 0, f"--help exits with {code}")
    code, text = package.run("version", [package.executable, "--version"], environment)
    words = text.split()
    report.check(code == 0 and len(words) > 1 and words[0] == package.program and words[1] == package.version,
                 f"--version is that of the archive, {package.version}: {text.strip()!r}")
    marker = os.path.join(package.resources, "erhe_package.txt")
    if os.path.isfile(marker):
        with open(os.path.join(package.output, "erhe_package.txt"), "wb") as copy, open(marker, "rb") as file:
            copy.write(file.read())
        with open(os.path.join(package.output, "erhe_package.txt"), encoding="utf-8") as file:
            report.check(file.read().strip() == text.strip(), "erhe_package.txt holds that line")
    else:
        report.check(False, "erhe_package.txt is there")
    for name in ("LICENSE.txt", "THIRD_PARTY_NOTICES.txt"):
        path = os.path.join(package.resources, name)
        report.check(os.path.isfile(path) and os.path.getsize(path) > 0, f"{name} is there")
    return report


def check_drawn_frames(package):
    """hextiles and bfxr: ten frames and a screenshot."""
    report = Report(f"{package.program}: frames")
    user = package.user_directory("frames")
    screenshot = os.path.join(package.output, "frames.png")
    code, _ = package.run("frames", [package.executable, "--headless", "--frames", "10", "--screenshot", screenshot], package.environment(user))
    report.check(code == 0 and is_drawn(screenshot), f"--headless --frames 10 --screenshot draws a picture (exit code {code})")
    return report


def run_verify_script(package, report, name, script, arguments, executable_option):
    """A verify script against the packaged program; its failures and its count become lines of the report."""
    user = package.user_directory(name)
    command = [sys.executable, os.path.join(SCRIPTS, script), executable_option, package.executable, "--cwd", user, "--packaged", *arguments]
    code, text = package.run(name, command, package.environment(user))
    for line in text.splitlines():
        if line.startswith("FAIL"):
            report.check(False, f"{script}: {line[5:]}")
    summary = re.search(r"(\d+) of (\d+) checks passed", text)
    report.check(code == 0 and summary is not None, f"{script} {' '.join(arguments)}: {summary.group(0) if summary else 'did not end'} (exit code {code})")
    if summary is None:
        report.note("\n     ".join(text.splitlines()[-12:]))


def run_scenario(package, report, name, scenario, *arguments):
    """A check of this script, in a process of its own so that it is traced as the verify scripts are."""
    user = package.user_directory(name)
    command = [sys.executable, os.path.abspath(__file__), "--scenario", scenario, package.executable, user, *arguments]
    code, text = package.run(name, command, package.environment(user))
    lines = [line for line in text.splitlines() if line.startswith(("ok  ", "FAIL"))]
    for line in lines:
        report.check(line.startswith("ok"), line[5:])
    if code != 0 and not any(line.startswith("FAIL") for line in lines):
        report.check(False, f"{scenario} ends with {code}")
        report.note("\n     ".join(text.splitlines()[-12:]))


def check_bfxr_groups(package):
    report = Report("bfxr: script")
    run_verify_script(package, report, "shell", "bfxr_verify.py",
                      ["--only-shell", *(part for synth in BFXR_ABSENT_SYNTHS for part in ("--without-synth", synth))], "--bfxr")
    return report


def check_bfxr_absent_synths(package):
    report = Report("bfxr: absent synths")
    run_scenario(package, report, "absent", "bfxr-absent-synths", *BFXR_ABSENT_SYNTHS)
    return report


def check_hextiles_group(package, group):
    report = Report(f"hextiles: {group}")
    run_verify_script(package, report, group, "hextiles_verify.py", [f"--only-{group}"], "--hextiles")
    return report


def check_hextiles_lazy_files(package):
    report = Report("hextiles: sound and tile sets")
    directory = os.path.join(package.resources, "res", "hextiles", "tilesets")
    tile_sets = sorted(os.listdir(directory)) if os.path.isdir(directory) else []
    report.check(len(tile_sets) > 0, f"the package has tile sets: {', '.join(tile_sets)}")
    run_scenario(package, report, "lazy", "hextiles-lazy-files", *tile_sets)
    return report


def check_editor(package):
    report = Report("editor: headless")
    run_without_mcp(package, report)
    run_scenario(package, report, "mcp", "editor-mcp")
    return report


def get_listening_ports(pid):
    """The TCP ports on which the process listens (Linux)."""
    inodes = set()
    for entry in os.listdir(f"/proc/{pid}/fd"):
        try:
            match = re.match(r"socket:\[(\d+)\]", os.readlink(f"/proc/{pid}/fd/{entry}"))
        except OSError:
            continue
        if match:
            inodes.add(match.group(1))
    ports = []
    for name in ("tcp", "tcp6"):
        with open(f"/proc/{pid}/net/{name}", encoding="ascii") as file:
            for line in file.readlines()[1:]:
                fields = line.split()
                if fields[3] == "0A" and fields[9] in inodes:
                    ports.append(int(fields[1].rsplit(":", 1)[1], 16))
    return ports


def get_traced_pid(tracer):
    """The process that strace runs, which is its only child."""
    with open(f"/proc/{tracer}/task/{tracer}/children", encoding="ascii") as file:
        return int(file.read().split()[0])


def run_without_mcp(package, report):
    """As a user starts it, without ERHE_DEFAULT_LAYOUT; the sockets are looked at from outside."""
    user = package.user_directory("no_mcp")
    log = os.path.join(user, "logs", "log.txt")
    environment = package.environment(user)
    del environment["ERHE_DEFAULT_LAYOUT"]
    with open(os.path.join(package.output, "no_mcp.txt"), "w", encoding="utf-8") as output:
        process = subprocess.Popen(package.traced("no_mcp", [package.executable, "--headless"]), cwd=package.working, env=environment,
                                   stdout=output, stderr=subprocess.STDOUT, start_new_session=os.name == "posix")
    try:
        editor_build.wait_for_log_marker(process, log, "Main loop: completed frame 12", RUN_TIMEOUT_S)
        with open(log, encoding="utf-8", errors="replace") as file:
            report.check("MCP server: listening" not in file.read(), "without --mcp the log names no MCP server")
        if sys.platform.startswith("linux"):
            ports = get_listening_ports(get_traced_pid(process.pid) if package.is_traced else process.pid)
            report.check(not ports, f"without --mcp the editor listens on no port: {ports}")
        else:
            report.note("the ports of the process are looked at on Linux only")
    except RuntimeError as error:
        report.check(False, str(error))
    finally:
        end_process(process)


# ---- scenarios, each in a process of its own ----

def scenario_bfxr_absent_synths(executable, user, synths):
    check = bfxr_verify.check
    bfxr_verify.make_working_directory(user)
    group = bfxr_verify.Group("absent", executable, user)
    try:
        program = group.start("absent")
        saved = group.path("saved.bcol")
        program.play(bfxr_verify.IDLE, {"save_path": saved})
        with open(saved, encoding="utf-8") as file:
            collection = json.load(file)
        for synth in synths:
            sound = group.path(f"{synth}.bfxr")
            bfxr_verify.write_json(sound, {"synth_type": synth, "file_name": "A step", "params": {}})
            view = program.play({"open_path": {"path": sound, "refused": True}})
            check(f"without the synth {synth}" in view["status"], f"a {synth} sound is refused: {view['status']}")
            collection[synth] = {"files": [["Kept step", {"masterVolume": 0.25}]], "selected_file_index": 0}
        mixed, again = group.path("mixed.bcol"), group.path("again.bcol")
        bfxr_verify.write_json(mixed, collection)
        view = program.play({"open_path": mixed}, bfxr_verify.IDLE)
        check(all(f"Its {synth} sounds are not shown" in view["status"] for synth in synths), f"a collection with them opens: {view['status']}")
        program.play({"save_path": again})
        with open(again, encoding="utf-8") as file:
            written = json.load(file)
        check(all(written.get(synth) == collection[synth] for synth in synths), f"and saving it writes the {', '.join(synths)} sounds back as they were")
        check(program.quit() == 0, "bfxr ends without a failed step")
    finally:
        group.stop()


def scenario_hextiles_lazy_files(executable, user, tile_sets):
    """What the program reads at its first use: the sounds, the unit icons, the tile sets and the map of the editor."""
    check = hextiles_verify.check
    click = hextiles_verify.click
    hextiles_verify.PACKAGED = True
    hextiles_verify.make_working_directory(user)
    player = hextiles_verify.Player("lazy", executable, user, "lazy", arguments=("--sound", "silent"))
    try:
        player.play({"host": {"name": "Ann", "port": hextiles_verify.find_free_port(), "player_limit": 2, "parameters": hextiles_verify.PARAMETERS}},
                    {"wait": {"state": "lobby"}}, click("Add Bot", "Host Game"), {"wait": {"lobby_players": 2}},
                    click("Start", "Host Game"), {"wait": {"own_turn": True}})
        city = hextiles_verify.cities(player.view)[0]
        for _ in range(3): # a click on the selected unit of a hex goes to the next one
            if player.view["sounds"]["played"]:
                break
            player.play(hextiles_verify.click_hex(city["location"]))
        sounds = player.view["sounds"]
        check(sounds["device"] == "open" and len(sounds["played"]) > 0, f"a sound plays on the silent device: {len(sounds['played'])} played")
        view = hextiles_verify.toggle_marks(player, "Use SVG Icons")
        check(view["map_window"]["marker_icons"], "the unit icons are drawn")
        for tile_set in tile_sets:
            view = player.play({"tile_set": tile_set})
            check(view["tile_set"] == tile_set, f"the tile set {tile_set} is selected")
        check(player.quit() == 0, "hextiles ends without a failed step")
    finally:
        player.stop()
    editor = hextiles_verify.Player("map editor", executable, user, "map_editor")
    try:
        editor.play(click("Map Editor", "Menu"), {"wait": {"item": {"item": "Back to Menu"}}})
        check(editor.quit() == 0, "the map editor opens")
    finally:
        editor.stop()


class Editor_client:
    def __init__(self, port):
        self.port = port

    def call(self, tool, **arguments):
        """(whether the tool did it, its reply)."""
        reply = mcp_call.rpc(self.port, "tools/call", {"name": tool, "arguments": arguments}, timeout_s=CALL_TIMEOUT_S)
        result = reply.get("result", {})
        text = "".join(part.get("text", "") for part in result.get("content", []))
        try:
            value = json.loads(text)
        except json.JSONDecodeError:
            value = text
        return ("error" not in reply) and not result.get("isError", False), value

    def wait(self, tool, is_reached, description, **arguments):
        deadline = threading.Event()
        timer = threading.Timer(CALL_TIMEOUT_S, deadline.set)
        timer.start()
        try:
            while not deadline.is_set(): # each call waits for a frame of the editor
                ok, value = self.call(tool, **arguments)
                if ok and is_reached(value):
                    return value
            raise RuntimeError(f"timed out waiting for {description}")
        finally:
            timer.cancel()


def scenario_editor_mcp(executable, user):
    check = bfxr_verify.check
    working_directory = os.getcwd()
    environment = dict(os.environ, ERHE_MCP_PORT=str(hextiles_verify.find_free_port()), ERHE_LOG_FILE=os.path.join(user, "logs", "log.txt"))
    process, port = editor_build.launch_editor(executable, ["--mcp"], working_directory, environment,
                                               stderr_path=os.path.join(user, "stderr.txt"), mode_arguments=["--headless"], user_directory=user)
    try:
        client = Editor_client(port)
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/health", timeout=CALL_TIMEOUT_S) as response:
            check(response.status == 200, f"--mcp: /health answers on port {port}")
        if sys.platform.startswith("linux"):
            check(port in get_listening_ports(process.pid), "and the process listens on that port")

        def is_idle(status):
            return status["idle"]

        def screenshot(name):
            path = os.path.join(user, name)
            ok, _ = client.call("capture_screenshot", path=path)
            check(ok and is_drawn(path), f"capture_screenshot draws {name}")

        client.wait("get_async_status", is_idle, "the default scene")
        ok, scenes = client.call("list_scenes")
        scene = scenes["scenes"][0]["name"] if ok and scenes["scenes"] else None
        ok, nodes = client.call("get_scene_nodes", scene_name=scene)
        check(scene is not None and ok and len(nodes["nodes"]) > 1, f"the default scene {scene} has {len(nodes['nodes']) if ok else 0} nodes")
        screenshot("default_scene.png")

        saved = os.path.join(user, "saved", "package_test.glb")
        os.makedirs(os.path.dirname(saved), exist_ok=True)
        ok, reply = client.call("save_scene", scene_name=scene, path=saved)
        check(ok, f"save_scene: {reply}")
        if ok:
            status = client.wait("get_save_status", lambda value: value.get("state") in ("done", "failed", "cancelled"), "the save", job_id=reply["job_id"])
            check(status["state"] == "done" and os.path.isfile(saved), f"the scene is saved: {status['state']}")
            ok, reply = client.call("load_scene", path=saved)
            check(ok, f"load_scene: {reply}")
            client.wait("list_scenes", lambda value: len(value["scenes"]) == 2, "the loaded scene")
            client.wait("get_async_status", is_idle, "the loaded scene")
            check(True, "the saved scene is loaded")

        ok, reply = client.call("set_window_visibility", title="")
        titles = reply["titles"]
        refused = [title for title in titles if not client.call("set_window_visibility", title=title, visible=True, focus=True)[0]
                   or not client.call("get_imgui_windows")[0]]
        check(len(titles) > 20 and not refused, f"each of the {len(titles)} windows opens: {refused}")

        # What is read at its first use
        for tool, arguments in (
            ("level_get_kits",               {"scene_name": scene}),
            ("level_get_kit_thumbnails",     {"scene_name": scene, "request_all": True}),
            ("level_edit_kit_shape",         {"action": "new", "name": "package_test", "kit": "prop"}),
            ("texture_graph_list_node_types", {}),
        ):
            ok, reply = client.call(tool, **arguments)
            check(ok, f"{tool}" + ("" if ok else f": {reply}"))
        ok, brushes = client.call("get_scene_brushes", scene_name=scene)
        johnson = [brush for brush in brushes["brushes"] if "Johnson" in brush.get("folder_path", "")] if ok else []
        check(len(johnson) > 0, f"the scene has {len(johnson)} Johnson solids")
        if johnson:
            ok, reply = client.call("place_brush", scene_name=scene, brush_id=johnson[0]["id"], position=[0.0, 3.0, 0.0])
            check(ok, f"a Johnson solid is placed" + ("" if ok else f": {reply}"))
        client.wait("get_async_status", is_idle, "the windows")
        screenshot("all_windows.png")
        check(process.poll() is None, "the editor is running after all of it")
    finally:
        process.kill()
        process.wait()


def run_scenario_process(arguments):
    scenario, executable, user, *rest = arguments
    try:
        if scenario == "bfxr-absent-synths":
            scenario_bfxr_absent_synths(executable, user, rest)
        elif scenario == "hextiles-lazy-files":
            scenario_hextiles_lazy_files(executable, user, rest)
        elif scenario == "editor-mcp":
            scenario_editor_mcp(executable, user)
        else:
            raise SystemExit(f"no scenario {scenario}")
    except (RuntimeError, OSError, KeyError, IndexError, subprocess.TimeoutExpired) as error:
        print(f"FAIL {scenario}: {type(error).__name__}: {error}")
        return 1
    return 1 if (bfxr_verify.failures or hextiles_verify.failures) else 0


# ---- one package ----

RUNS = {
    "editor":   [check_editor],
    "hextiles": [check_drawn_frames, lambda package: check_hextiles_group(package, "game"),
                 lambda package: check_hextiles_group(package, "invitation"), check_hextiles_lazy_files],
    "bfxr":     [check_drawn_frames, check_bfxr_groups, check_bfxr_absent_synths],
}


def check_after_the_runs(package, optional, unopened):
    report = Report(f"{package.program}: package")
    files = package.list_files()
    changed = sorted(path for path in set(files) | set(package.files) if files.get(path) != package.files.get(path))
    report.check(not changed, f"the package directory is as it was unpacked: {len(files)} files" + (f"; changed: {', '.join(changed)}" if changed else ""))
    left = os.listdir(package.working)
    report.check(not left, f"nothing is written into the working directory" + (f": {', '.join(left)}" if left else ""))
    if not package.is_traced:
        report.note("not traced: the resource files are not compared with what the program opens")
        return report

    trace = Trace(package.directory)
    for path in package.traces:
        if os.path.isfile(path):
            trace.read(path)
    executable = os.path.relpath(package.executable, package.directory).replace(os.sep, "/")
    report.check(executable in trace.opened, f"the trace of {len(package.traces)} runs sees the package")
    report.check(not trace.written, "nothing tries to write into the package" + (f": {', '.join(sorted(trace.written))}" if trace.written else ""))
    missing = sorted(path for path in trace.missing - trace.opened if not is_listed(optional, package.program, path))
    report.check(not missing, f"every file that is looked for is there or in {os.path.basename(OPTIONAL_LIST)}")
    for path in missing:
        report.check(False, f"looked for and not there: {path}")
    regular = [path for path, content in package.files.items() if not content.startswith("-> ")]
    unused = sorted(path for path in regular if path not in trace.opened and not is_listed(unopened, package.program, path))
    report.check(not unused, f"every one of the {len(regular)} files is opened or in {os.path.basename(UNOPENED_LIST)}")
    for path in unused:
        report.check(False, f"installed and not opened: {path}")
    stale = [pattern for who, pattern, _ in unopened if who == package.program
             and not any(fnmatch.fnmatchcase(path, pattern) and path not in trace.opened for path in regular)]
    for pattern in stale:
        report.note(f"{os.path.basename(UNOPENED_LIST)}: '{pattern}' of {package.program} covers no unopened file")
    return report


def check_package(package, editor_lock, optional, unopened):
    def run(check):
        try:
            if package.program == "editor":
                with editor_lock: # one editor at a time: they share the graphics memory
                    report = check(package)
            else:
                report = check(package)
        except (RuntimeError, OSError, subprocess.SubprocessError) as error:
            report = Report(f"{package.program}: a check")
            report.check(False, f"{type(error).__name__}: {error}")
        report.flush()

    checks = [check_files_and_start, *RUNS[package.program]]
    with concurrent.futures.ThreadPoolExecutor(max_workers=len(checks)) as pool:
        list(pool.map(run, checks))
    report = check_after_the_runs(package, optional, unopened)
    report.flush()


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--scenario":
        return run_scenario_process(sys.argv[2:])
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("archives", nargs="+", metavar="archive")
    parser.add_argument("--keep", action="store_true", help="leave the temporary directory")
    parser.add_argument("--no-trace", action="store_true", help="test without strace")
    args = parser.parse_args()
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="replace")

    is_linux = sys.platform.startswith("linux")
    is_traced = is_linux and not args.no_trace
    if is_traced and shutil.which("strace") is None:
        raise SystemExit("strace is not installed: install it, or give --no-trace")
    if not is_traced:
        print("No trace: " + ("--no-trace" if args.no_trace else "strace is of Linux"))
    for module in ("PIL", "numpy"): # the screenshots are read with them, here and in the verify scripts
        if importlib.util.find_spec(module) is None:
            raise SystemExit(f"the Python module {module} is not installed")

    optional, unopened = read_list(OPTIONAL_LIST), read_list(UNOPENED_LIST)
    root = os.path.realpath(tempfile.mkdtemp(prefix="package_verify_"))
    started = os.times().elapsed
    try:
        packages = []
        for index, archive in enumerate(args.archives):
            if not os.path.isfile(archive):
                raise SystemExit(f"there is no {archive}")
            packages.append(Package(os.path.abspath(archive), os.path.join(root, str(index)), is_traced))
        editor_lock = threading.Lock()
        with concurrent.futures.ThreadPoolExecutor(max_workers=len(packages)) as pool:
            list(pool.map(lambda package: check_package(package, editor_lock, optional, unopened), packages))
    finally:
        set_writable(root, True) # the packages were read-only
        if args.keep:
            print(f"kept: {root}")
        else:
            shutil.rmtree(root)
    for failure in Report.failures:
        print(f"FAIL {failure}")
    print(f"{Report.check_count - len(Report.failures)} of {Report.check_count} checks passed in {os.times().elapsed - started:.0f} s")
    return 1 if Report.failures else 0


if __name__ == "__main__":
    sys.exit(main())

#!/usr/bin/env python3
"""Tests release packages where no repository file is in reach (doc/building.md "Testing a package").

    python3 scripts/package_verify.py <archive> ... [--jobs <n>] [--keep] [--no-trace] [--no-device]

Each archive is unpacked into a new temporary directory, which is made read-only; the programs get an empty working
directory, user and home directories of their own and no ERHE_* variable of the caller. On Linux every run is traced
with strace: a file of the package that was looked for and is not there fails unless scripts/package_optional.txt names
it, and an installed file that no run opened fails unless scripts/package_unopened.txt names it. The licence files are
compared with those of the repository, so the scripts have to be of the commit of the package.

--no-manual <program>  the archive was made with package.py --no-manual: it is to have no doc/manual.html
--jobs <n>  runs side by side, of all archives together (default: a quarter of the threads); one editor runs at a time
--keep      leaves the temporary directory, with the logs, the traces and the screenshots
--no-trace  tests without the trace, on Linux without strace too
--no-device leaves out the runs that draw, for a machine without a graphics driver; on Linux with --no-trace only
"""

import argparse
import collections
import concurrent.futures
import fnmatch
import functools
import hashlib
import importlib.util
import itertools
import json
import os
import plistlib
import re
import secrets
import shutil
import signal
import site
import stat
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
import urllib.request
import xml.parsers.expat
import zipfile

import bfxr_verify
import editor_build
import power_deluxe_verify
import mcp_call
import third_party_licenses

SCRIPTS        = os.path.dirname(os.path.abspath(__file__))
OPTIONAL_LIST  = os.path.join(SCRIPTS, "package_optional.txt")
UNOPENED_LIST  = os.path.join(SCRIPTS, "package_unopened.txt")
RUN_TIMEOUT_S  = 1800 # of one run on few cores with software rendering, under strace
CALL_TIMEOUT_S = 120
TRACE_END_TIMEOUT_S = 30

# The programs whose package has a manual
MANUAL_PROGRAMS = ["editor", "power_deluxe"]

# Synths of bfxr that the release wrappers leave out (doc/bfxr.md "Footsteppr")
BFXR_ABSENT_SYNTHS = ["Footsteppr"]

# Libraries a package may take from the system (doc/plans/releases.md P12, P13)
LINUX_SYSTEM_LIBRARIES = [
    "linux-vdso.so.1", "ld-linux-*.so.*", "libc.so.6", "libm.so.6", "libgcc_s.so.1", "libstdc++.so.6", "libatomic.so.1", "libz.so.1",
    "libX11.so.6", "libxcb.so.1", "libXau.so.6", "libXdmcp.so.6", "libbsd.so.0", "libmd.so.0", # the last five are libX11 and what it needs
]
MACOS_SYSTEM_PREFIXES    = ["/usr/lib/", "/System/"]
WINDOWS_SYSTEM_LIBRARIES = [
    "api-ms-win-*.dll", "advapi32.dll",
    "bcrypt.dll", "cfgmgr32.dll", "comdlg32.dll", "crypt32.dll", "dbghelp.dll", "dwmapi.dll", "gdi32.dll", "hid.dll", "imm32.dll",
    "iphlpapi.dll", "kernel32.dll", "ntdll.dll", "ole32.dll", "oleaut32.dll", "setupapi.dll", "shell32.dll", "shlwapi.dll",
    "user32.dll", "uxtheme.dll", "version.dll", "winmm.dll", "ws2_32.dll", "wtsapi32.dll",
]

# Variables of the caller that a run does not get, but for those that choose the Vulkan driver
DROPPED_VARIABLES = ["ERHE_*", "LD_*", "DYLD_*", "VK_*", "XDG_CACHE_HOME", "XDG_CONFIG_HOME", "XDG_DATA_HOME", "XDG_STATE_HOME"]
DRIVER_VARIABLES  = ["VK_DRIVER_FILES", "VK_ICD_FILENAMES", "VK_ADD_DRIVER_FILES", "VK_LOADER_DRIVERS_SELECT", "VK_LOADER_DRIVERS_DISABLE"]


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


QUOTED      = r'"((?:[^"\\]|\\.)*)"'
PATH_ARG    = re.compile(r'(?:(?:AT_FDCWD|\d+)<(.*?)>, )?' + QUOTED)
WRITE_CALL  = re.compile(r"mkdir|unlink|rename|rmdir|link|chmod|chown|truncate|utime|creat|mknod")
START_CALL  = re.compile(r"(?:clone3?|v?fork)\(")
UNFINISHED  = " <unfinished ...>"
TRACED      = "trace=%file,fchdir,clone,?clone3,?fork,?vfork"

# Failures that are answers: no link, no attribute, a directory that is there already
ANSWERS = [("readlink", "EINVAL"), ("xattr", "ENODATA"), ("xattr", "EOPNOTSUPP"), ("mkdir", "EEXIST")]


@functools.lru_cache(maxsize=None)
def is_of_development(directory):
    """Whether the directory is in a clone of erhe or in a build tree."""
    if any(os.path.isfile(os.path.join(directory, *marker)) for marker in (("CMakeCache.txt",), ("cmake", "CPM.cmake"))):
        return True
    parent = os.path.dirname(directory)
    return (parent != directory) and is_of_development(parent)


class Traced_process:
    def __init__(self, directory, is_program):
        self.directory = directory   # a list of one: threads share it
        self.is_program = is_program # it, or a process that started it, runs a file of the package


class Trace:
    """What the traced processes did below a package, and what its programs opened of a clone or a build tree."""

    def __init__(self, package, test_root):
        self.package = package + os.sep
        self.test_root = test_root + os.sep
        self.opened = set()
        self.missing = set()
        self.written = set()
        self.refused = set()
        self.foreign = set()

    def relative(self, path):
        return path[len(self.package):].replace(os.sep, "/") if path.startswith(self.package) else None

    def read(self, trace_path, directory):
        """directory is the working directory of the first process."""
        with open(trace_path, encoding="latin-1") as file:
            calls = self.join_calls(file)
        parents = collections.defaultdict(collections.deque) # a process can write lines before the call that started it returns
        for pid, text in calls:
            if START_CALL.match(text):
                child = re.search(r"\)\s+= (\d+)", text)
                if child:
                    parents[child.group(1)].append((pid, "CLONE_FS" in text))
        processes = {}

        def get_process(pid):
            if pid not in processes:
                if parents[pid]:
                    parent_pid, shares_directory = parents[pid].popleft()
                    parent = get_process(parent_pid)
                    processes[pid] = Traced_process(parent.directory if shares_directory else list(parent.directory), parent.is_program)
                else:
                    processes[pid] = Traced_process([directory], False)
            return processes[pid]

        for pid, text in calls:
            if text.startswith("+++ "):
                processes.pop(pid, None) # the number can be given again
            else:
                self.read_call(get_process(pid), text)

    @staticmethod
    def join_calls(lines):
        """(process, call) in the order in which the calls ended."""
        calls = []
        unfinished = {}
        for line in lines:
            pid, _, text = line.rstrip("\n").partition(" ")
            text = text.lstrip()
            if text.endswith(UNFINISHED):
                unfinished[pid] = text[:-len(UNFINISHED)]
                continue
            resumed = re.match(r"<\.\.\. \w+ resumed>(.*)", text)
            if resumed:
                text = unfinished.pop(pid, "") + resumed.group(1)
            calls.append((pid, text))
        return calls

    def read_call(self, process, text):
        match = re.match(r"(\w+)\((.*)\)\s+= (.*)$", text)
        if not match:
            return
        name, arguments, result = match.groups()
        failed = result.startswith("-1")
        ended = not result.startswith("?") # "?": the process was ended in the call, which may or may not have been done
        if name == "fchdir":
            target = re.match(r"\d+<(.*)>$", arguments)
            if target and ended and not failed:
                process.directory[0] = unescape(target.group(1))
            return
        paths = PATH_ARG.findall(arguments)
        if name == "getcwd":
            return
        if name in ("execve", "readlink"): # the other strings are arguments of the program, and the answer
            paths = paths[:1]
        is_open = name in ("open", "openat", "openat2")
        writes = (is_open and re.search(r"O_WRONLY|O_RDWR|O_CREAT", arguments) is not None) or (WRITE_CALL.search(name) is not None and name not in ("readlink", "readlinkat"))
        for directory, quoted in paths:
            path = os.path.normpath(os.path.join(process.directory[0], unescape(directory), unescape(quoted)))
            relative = self.relative(path)
            done = ended and not failed
            if (name == "chdir") and done:
                process.directory[0] = path
            if (name == "execve") and done and (relative is not None):
                process.is_program = True
            if (is_open or (name == "execve")) and done:
                resolved = re.match(r"\d+<(.*)>(?:\(deleted\))?$", result) # through a symbolic link
                for opened in {path, unescape(resolved.group(1)) if resolved else path}:
                    if self.relative(opened) is not None:
                        self.opened.add(self.relative(opened))
                    elif process.is_program and not opened.startswith(self.test_root) and is_of_development(os.path.dirname(opened)):
                        self.foreign.add(opened)
            if relative is None:
                continue
            if writes and ("EEXIST" not in result):
                self.written.add(relative)
            elif failed and (("ENOENT" in result) or ("ENOTDIR" in result)):
                self.missing.add(relative)
            elif failed and not any((call in name) and (error in result) for call, error in ANSWERS):
                self.refused.add(f"{name} {relative}: {result[3:]}")


# ---- runs ----

class Stopped(Exception):
    """The script was told to end."""


class Child:
    """A process in a session of its own, which is ended with every process of its group.

    Its number stays taken until end(): the exit is seen without taking the exit code from the system."""

    def __init__(self, command, directory, environment, output, is_traced):
        self.is_traced = is_traced
        self.lock = threading.Lock()
        self.is_reaped = False
        self.code = None
        self.exited = threading.Event()
        flags = subprocess.CREATE_NEW_PROCESS_GROUP if sys.platform == "win32" else 0
        self.process = subprocess.Popen(command, cwd=directory, env=environment, stdin=subprocess.DEVNULL, stdout=output, stderr=subprocess.STDOUT,
                                        start_new_session=os.name == "posix", creationflags=flags)
        self.pid = self.process.pid
        threading.Thread(target=self._watch, daemon=True).start()

    def _watch(self):
        if os.name == "posix":
            status = os.waitid(os.P_PID, self.pid, os.WEXITED | os.WNOWAIT)
            self.code = status.si_status if status.si_code == os.CLD_EXITED else -status.si_status
        else:
            self.code = self.process.wait() # the open handle keeps the number taken
        self.exited.set()

    def wait(self, timeout):
        """As that of subprocess.Popen."""
        if not self.exited.wait(timeout):
            raise subprocess.TimeoutExpired(self.process.args, timeout)
        return self.code

    def _end_traced(self):
        """Ends the group but for strace, which then writes the rest of the trace and ends."""
        deadline = time.monotonic() + TRACE_END_TIMEOUT_S
        while not self.exited.is_set() and time.monotonic() < deadline:
            for pid in get_group_members(self.pid):
                if pid == self.pid:
                    continue
                try:
                    descriptor = os.pidfd_open(pid)
                except ProcessLookupError:
                    continue
                try:
                    if os.getpgid(pid) == self.pid: # the descriptor is that of a process of the group
                        signal.pidfd_send_signal(descriptor, signal.SIGKILL)
                except ProcessLookupError:
                    pass
                finally:
                    os.close(descriptor)
            self.exited.wait(0.1)

    def kill(self):
        with self.lock:
            if self.is_reaped:
                return
            if os.name == "posix":
                try:
                    os.killpg(self.pid, signal.SIGKILL)
                except (ProcessLookupError, PermissionError): # macOS: EPERM for a group of ended processes
                    pass
            elif not self.exited.is_set():
                subprocess.run(["taskkill", "/T", "/F", "/PID", str(self.pid)], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, check=False)
                self.process.kill() # for what taskkill was refused

    def end(self):
        if self.is_traced:
            self._end_traced()
        self.kill()
        self.exited.wait()
        with self.lock:
            self.process.wait()
            self.is_reaped = True


def get_group_members(group):
    """The processes of a process group (Linux)."""
    members = []
    for entry in os.listdir("/proc"):
        if entry.isdigit():
            try:
                with open(f"/proc/{entry}/stat", encoding="latin-1") as file:
                    if int(file.read().rpartition(")")[2].split()[2]) == group:
                        members.append(int(entry))
            except (FileNotFoundError, ProcessLookupError):
                pass
    return members


class Children:
    """The processes that this script has started and not ended."""

    def __init__(self):
        self.lock = threading.Lock()
        self.running = set()
        self.is_stopping = False

    def start(self, *arguments):
        with self.lock:
            if self.is_stopping:
                raise Stopped()
            child = Child(*arguments)
            self.running.add(child)
            return child

    def end(self, child):
        child.end()
        with self.lock:
            self.running.discard(child)

    def stop(self):
        """Ends all, and lets no other start."""
        with self.lock:
            self.is_stopping = True
            running = list(self.running)
        for child in running:
            child.kill()


children = Children()


class Package:
    def __init__(self, archive, root, index, is_traced, no_manual=()):
        name = os.path.basename(archive)
        match = re.match(r"(editor|power_deluxe|bfxr)-(.+)-(linux|macos|windows)-[^-]+\.(tar\.gz|zip)$", name)
        if not match:
            raise SystemExit(f"{name} is not named as a package: <program>-<version>-<platform>-<processor>.tar.gz or .zip")
        self.archive = archive
        self.program, self.version, self.platform = match.group(1), match.group(2), match.group(3)
        self.is_traced = is_traced
        self.is_manual_left_out = self.program in no_manual
        self.test_root = root
        self.root = os.path.join(root, str(index))
        unpack_directory = os.path.join(self.root, "p\u00e4ck \u00e4ge \u65e5") # a space and characters outside ASCII
        self.working = os.path.join(self.root, "cwd")
        self.output = os.path.join(self.root, "output")
        self.home = os.path.join(self.root, "home")
        self.temporary = os.path.join(self.root, "tmp")
        for directory in (unpack_directory, self.working, self.output, self.home, self.temporary):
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

    def environment(self, user_directory):
        environment = {key: value for key, value in os.environ.items()
                       if key in DRIVER_VARIABLES or not any(fnmatch.fnmatchcase(key, pattern) for pattern in DROPPED_VARIABLES)}
        if sys.platform == "win32":
            environment.update(USERPROFILE=self.home, APPDATA=os.path.join(self.home, "Roaming"), LOCALAPPDATA=os.path.join(self.home, "Local"))
        environment.update(HOME=self.home, TMPDIR=self.temporary, TEMP=self.temporary, TMP=self.temporary,
                           PYTHONUSERBASE=site.getuserbase(), # the verify scripts import Pillow, which may be below the home of the caller
                           ERHE_USER_DIRECTORY=user_directory, ERHE_DETERMINISTIC_CLOCK="1", ERHE_DEFAULT_LAYOUT="1", ERHE_AUTOMATED_TEST="1")
        environment[power_deluxe_verify.LISTEN_ADDRESS_VARIABLE] = power_deluxe_verify.LOOPBACK  # no lobby of a package is reached by another computer
        return environment

    def start(self, name, command, environment, output):
        """Starts a run, which is part of the trace, in the working directory."""
        if self.is_traced:
            trace = os.path.join(self.output, f"{name}.strace")
            self.traces.append(trace)
            command = ["strace", "-f", "--seccomp-bpf", "-y", "-s", "4096", "-e", TRACED, "-e", "signal=none", "-o", trace, *command]
        return children.start(command, self.working, environment, output, self.is_traced)

    def run(self, name, command, environment):
        """The exit code of a run, -1 when it does not end in time, and its output."""
        output_path = os.path.join(self.output, f"{name}.txt")
        with open(output_path, "w", encoding="utf-8") as output:
            child = self.start(name, command, environment, output)
            try:
                code = child.wait(RUN_TIMEOUT_S)
            except subprocess.TimeoutExpired:
                code = -1
            finally:
                children.end(child)
        with open(output_path, encoding="utf-8", errors="replace") as file:
            return code, file.read()


def unpack(archive, directory):
    if archive.endswith(".zip"):
        links = []
        with zipfile.ZipFile(archive) as file: # it restores neither permissions nor links
            for entry in file.infolist():
                path = file.extract(entry, directory)
                mode = entry.external_attr >> 16
                if stat.S_ISLNK(mode):
                    links.append((path, file.read(entry).decode("utf-8")))
                elif mode and not entry.is_dir():
                    os.chmod(path, stat.S_IMODE(mode))
        for path, target in links: # after the files, so that none is written through a link
            os.remove(path)
            os.symlink(target, path)
        for path, target in links:
            if os.path.isabs(target) or not os.path.realpath(path).startswith(os.path.realpath(directory) + os.sep):
                raise SystemExit(f"{os.path.basename(archive)}: the link {os.path.relpath(path, directory)} leads out of the package, to {target}")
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
    """Whether the picture is there and has more than a color for the ground and one for a frame."""
    from PIL import Image
    if not os.path.isfile(path):
        return False
    with Image.open(path) as image:
        return len(image.convert("RGB").getcolors(image.width * image.height)) > 2


def run_library_tool(command, environment):
    return subprocess.run(command, env=environment, check=True, capture_output=True, text=True, timeout=CALL_TIMEOUT_S).stdout


def get_needed_libraries(path, environment):
    """(name, where it resolves to or None) of each library that the file needs."""
    if sys.platform == "win32":
        output = run_library_tool(["dumpbin", "/nologo", "/dependents", path], environment)
        return [(name, None) for name in re.findall(r"^\s+(\S+\.dll)\s*$", output, re.MULTILINE | re.IGNORECASE)]
    if sys.platform == "darwin":
        output = run_library_tool(["otool", "-L", path], environment)
        return [(line.split(" (")[0].strip(), None) for line in output.splitlines()[1:]]
    libraries = []
    for line in run_library_tool(["ldd", path], environment).splitlines():
        match = re.match(r"\s*(\S+)(?: => (.*?))?(?: \(0x[0-9a-f]+\))?$", line)
        if match:
            libraries.append((match.group(1), match.group(2)))
    return libraries


def get_run_paths(load_commands):
    """The LC_RPATH entries in the output of otool -l."""
    return re.findall(r"^\s*cmd LC_RPATH\n\s*cmdsize \d+\n\s*path (.*) \(offset \d+\)$", load_commands, re.MULTILINE)


def is_allowed_library(package, name, target, packaged_names):
    if sys.platform == "win32":
        return (name.lower() in packaged_names) or any(fnmatch.fnmatch(name.lower(), pattern) for pattern in WINDOWS_SYSTEM_LIBRARIES)
    if sys.platform == "darwin":
        return any(name.startswith(prefix) for prefix in MACOS_SYSTEM_PREFIXES) or (name.startswith("@") and os.path.basename(name) in packaged_names)
    if (target is not None) and target.startswith(package.directory + os.sep):
        return True
    return (target != "not found") and any(fnmatch.fnmatch(os.path.basename(name), pattern) for pattern in LINUX_SYSTEM_LIBRARIES)


def check_files_and_start(package):
    """The rows of "Package test" that need no window: libraries, version, notices."""
    report = Report(f"{package.program}: start")
    environment = package.environment(package.user_directory("start"))
    tool = {"win32": "dumpbin", "darwin": "otool"}.get(sys.platform, "ldd")
    if shutil.which(tool) is None:
        report.check(False, f"{tool} is not there" + (": run this in the environment of MSVC (a developer command prompt)" if tool == "dumpbin" else ""))
    else:
        packaged_names = {os.path.basename(path) for path in package.files}
        if sys.platform == "win32":
            packaged_names = {name.lower() for name in packaged_names}
        binaries = [package.executable] + [os.path.join(package.directory, path) for path in package.files
                                           if re.search(r"\.so(\.|$)|\.dylib$|\.dll$", path, re.IGNORECASE) and not package.files[path].startswith("-> ")]
        foreign = sorted({f"{name} => {target}" if target else name for binary in binaries for name, target in get_needed_libraries(binary, environment)
                          if not is_allowed_library(package, name, target, packaged_names)})
        report.check(not foreign, f"{tool}: the {len(binaries)} binaries need the package and the system only" + (f", not {', '.join(foreign)}" if foreign else ""))

        if sys.platform == "darwin":
            run_paths = {path for binary in binaries for path in get_run_paths(run_library_tool(["otool", "-l", binary], environment))}
            report.check(all(path.startswith("@") for path in run_paths), f"otool: the run paths are relative to the program: {', '.join(sorted(run_paths))}")
            check_bundle(package, report)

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
    check_readme(package, report)
    if package.program in MANUAL_PROGRAMS:
        check_manual(package, report, text.strip())
    commit = re.search(r"\((.+)\)", text)
    check_licenses(package, report, commit.group(1) if commit else "")
    return report


def check_bundle(package, report):
    """What macOS reads of a bundle before it starts the program."""
    bundle = os.path.dirname(os.path.dirname(package.programs))
    result = subprocess.run(["codesign", "--verify", "--deep", "--strict", "--verbose=2", bundle], capture_output=True, text=True, timeout=CALL_TIMEOUT_S, check=False)
    report.check(result.returncode == 0, "codesign: the signature covers the bundle as it is" + (f": {result.stderr.strip()}" if result.returncode != 0 else ""))
    try:
        with open(os.path.join(bundle, "Contents", "Info.plist"), "rb") as file:
            information = plistlib.load(file)
    except (OSError, plistlib.InvalidFileException, xml.parsers.expat.ExpatError) as error:
        report.check(False, f"Info.plist can be read: {error}")
        return
    report.check(information.get("CFBundleExecutable") == package.program and information.get("CFBundlePackageType") == "APPL" and bool(information.get("CFBundleIdentifier")),
                 f"Info.plist names the program {information.get('CFBundleExecutable')} and the bundle {information.get('CFBundleIdentifier')}")
    report.check(information.get("CFBundleShortVersionString") == package.version, f"and the version {information.get('CFBundleShortVersionString')}")


def check_readme(package, report):
    path   = third_party_licenses.Path(package.directory, "README.txt")
    source = third_party_licenses.ROOT / "src" / package.program / "README.txt"
    report.check(path.is_file() and third_party_licenses.read_text(path) == third_party_licenses.read_text(source),
                 f"README.txt is in the top directory and is src/{package.program}/README.txt of the repository")


def check_manual(package, report, version_line):
    path = os.path.join(package.resources, "doc", "manual.html")
    if package.is_manual_left_out:
        report.check(not os.path.exists(path), f"there is no doc/manual.html (--no-manual {package.program})")
        return
    if not os.path.isfile(path):
        report.check(False, "doc/manual.html is there")
        return
    with open(path, encoding="utf-8") as file:
        page = file.read()
    made_with = re.search(r'<meta name="generator" content="([^"]+)">', page)
    report.check(made_with is not None and made_with[1] == version_line, f"manual.html is that of {made_with[1] if made_with else 'no program'}")
    report.check(page.rstrip().endswith("</html>"), "and is whole")


def check_licenses(package, report, commit):
    """The licence files against the repository, and the notices against the table of the third-party licences."""
    table = json.loads(third_party_licenses.read_text(third_party_licenses.TABLE))
    assets = [row for row in table["assets"] if package.program in row["programs"]]
    sources = {"LICENSE.txt": "src/erhe/LICENSE", **{spec.split("::")[0]: spec.split("::")[0] for row in assets for spec in row["files"]}}
    wrong = []
    for path, source in sorted(sources.items()):
        packaged = third_party_licenses.Path(package.resources, path)
        if not packaged.is_file():
            wrong.append(f"{path} is not there")
        elif third_party_licenses.read_text(packaged) != third_party_licenses.read_text(third_party_licenses.ROOT / source):
            wrong.append(f"{path} is not {source} of the repository")
    report.check(not wrong, f"the {len(sources)} licence files are those of the repository" + (f": {'; '.join(wrong)}" if wrong else ""))

    prefix = os.path.relpath(package.resources, package.directory).replace(os.sep, "/") + "/"
    resources = [path.removeprefix(prefix) for path in package.files]
    unnamed = sorted(path for path in resources if path.startswith("res/") and (path not in sources)
                     and package.program not in (third_party_licenses.find_asset(table, path) or {"programs": []})["programs"])
    report.check(not unnamed, "res/NOTICES.md names every file of res/ for this program" + (f", not {', '.join(unnamed)}" if unnamed else ""))

    path = third_party_licenses.Path(package.resources, "THIRD_PARTY_NOTICES.txt")
    if not path.is_file():
        report.check(False, "THIRD_PARTY_NOTICES.txt is there")
        return
    text = third_party_licenses.read_text(path)
    wrong = third_party_licenses.check_notices(table, package.program, commit, text)
    report.check(not wrong, f"THIRD_PARTY_NOTICES.txt is that of {package.program} and holds what the table lists" + (f": {'; '.join(wrong)}" if wrong else ""))
    configured = third_party_licenses.ROOT / f"build_release_{package.platform}" / f"THIRD_PARTY_NOTICES_{package.program}.txt"
    if configured.is_file():
        expected = third_party_licenses.read_text(configured).replace(third_party_licenses.COMMIT_KEY, commit)
        report.check(text == expected, f"and is {configured.name} of {configured.parent.name}/")
    else:
        report.note(f"no {configured.parent.name}/ to compare it with: a library that only the link of the program tells is not looked for")


def note_device(report, user):
    """Which driver of the machine drew it."""
    with open(os.path.join(user, "logs", "log.txt"), encoding="utf-8", errors="replace") as file:
        text = file.read()
    names = [re.search(rf"{key} name\s+= (.*)", text) for key in ("Device", "Driver")]
    if all(names):
        report.note(f"drawn by {names[0].group(1)}, driver {names[1].group(1)}")


def check_drawn_frames(package):
    """power_deluxe and bfxr: ten frames and a screenshot."""
    report = Report(f"{package.program}: frames")
    user = package.user_directory("frames")
    screenshot = os.path.join(package.output, "frames.png")
    code, _ = package.run("frames", [package.executable, "--headless", "--frames", "10", "--screenshot", screenshot], package.environment(user))
    report.check(code == 0 and is_drawn(screenshot), f"--headless --frames 10 --screenshot draws a picture (exit code {code})")
    note_device(report, user)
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


def check_power_deluxe_group(package, group):
    report = Report(f"power_deluxe: {group}")
    run_verify_script(package, report, group, "power_deluxe_verify.py", [f"--only-{group}"], "--power_deluxe")
    return report


def check_power_deluxe_lazy_files(package):
    report = Report("power_deluxe: sound, tile sets and touch")
    directory = os.path.join(package.resources, "res", "power_deluxe", "tilesets")
    tile_sets = sorted(os.listdir(directory)) if os.path.isdir(directory) else []
    report.check(len(tile_sets) > 0, f"the package has tile sets: {', '.join(tile_sets)}")
    run_scenario(package, report, "lazy", "power_deluxe-lazy-files", *tile_sets)
    return report


def check_editor(package):
    report = Report("editor: headless")
    run_without_mcp(package, report)
    run_scenario(package, report, "mcp", "editor-mcp")
    return report


def get_listening_ports(pid):
    """The TCP ports on which the process listens (Linux and Windows)."""
    if sys.platform == "win32":
        ports = []
        for line in run_library_tool(["netstat", "-a", "-n", "-o"], None).splitlines():
            fields = line.split()
            # the name of the state is translated; a listening socket has no peer
            if len(fields) == 5 and fields[0] == "TCP" and fields[2] in ("0.0.0.0:0", "[::]:0") and fields[4] == str(pid):
                ports.append(int(fields[1].rsplit(":", 1)[1]))
        return ports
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
        child = package.start("no_mcp", [package.executable, "--headless"], environment, output)
    try:
        editor_build.wait_for_log_marker(child, log, "Main loop: completed frame 12", RUN_TIMEOUT_S)
        with open(log, encoding="utf-8", errors="replace") as file:
            report.check("MCP server: listening" not in file.read(), "without --mcp the log names no MCP server")
        if sys.platform.startswith("linux") or sys.platform == "win32":
            ports = get_listening_ports(get_traced_pid(child.pid) if package.is_traced else child.pid)
            report.check(not ports, f"without --mcp the editor listens on no port: {ports}")
        else:
            report.note("the ports of the process are looked at on Linux and Windows only")
        note_device(report, user)
    except RuntimeError as error:
        report.check(False, str(error))
    finally:
        children.end(child)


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


def scenario_power_deluxe_lazy_files(executable, user, tile_sets):
    """What the program reads at its first use: the sounds, the unit icons, the tile sets, the map of the editor and the fonts of the touch interface."""
    check = power_deluxe_verify.check
    click = power_deluxe_verify.click
    power_deluxe_verify.PACKAGED = True
    power_deluxe_verify.make_working_directory(user)
    player = power_deluxe_verify.Player("lazy", executable, user, "lazy", arguments=("--sound", "silent"))
    try:
        player.play({"host": {"name": "Ann", "port": power_deluxe_verify.find_free_port(), "player_limit": 2, "parameters": power_deluxe_verify.PARAMETERS}},
                    {"wait": {"state": "lobby"}}, click("Add Bot", "Host Game"), {"wait": {"lobby_players": 2}},
                    click("Start", "Host Game"), {"wait": {"own_turn": True}})
        city = power_deluxe_verify.cities(player.view)[0]
        for _ in range(3): # a click on the selected unit of a hex goes to the next one
            if player.view["sounds"]["played"]:
                break
            player.play(power_deluxe_verify.click_hex(city["location"]))
        sounds = player.view["sounds"]
        check(sounds["device"] == "open" and len(sounds["played"]) > 0, f"a sound plays on the silent device: {len(sounds['played'])} played")
        check(player.view["map_window"]["marker_icons"], "the unit icons are drawn")
        for tile_set in tile_sets:
            view = player.play({"tile_set": tile_set})
            check(view["tile_set"] == tile_set, f"the tile set {tile_set} is selected")
        check(player.quit() == 0, "power_deluxe ends without a failed step")
    finally:
        player.stop()
    editor = power_deluxe_verify.Player("map editor", executable, user, "map_editor")
    try:
        editor.play(click("Map Editor", "Menu"), {"wait": {"item": {"item": "Back to Menu"}}})
        check(editor.quit() == 0, "the map editor opens")
    finally:
        editor.stop()
    touch = power_deluxe_verify.Player("touch", executable, user, "touch", arguments=("--touch", "--tablet", "1280x800@1.5", "--sound", "silent"))
    try:
        view = touch.play(power_deluxe_verify.tap("Settings", window="Menu"), {"wait": {"updates": 3}})
        check(view["touch"]["page"] == "Settings", f"the touch interface starts and a tap opens a page: {view['touch']['page']}")
        check(touch.quit() == 0, "the touch interface ends without a failed step")
    finally:
        touch.stop()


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
    environment = dict(os.environ, ERHE_MCP_PORT=str(power_deluxe_verify.find_free_port()), ERHE_LOG_FILE=os.path.join(user, "logs", "log.txt"))
    process, port = editor_build.launch_editor(executable, ["--mcp"], working_directory, environment,
                                               stderr_path=os.path.join(user, "stderr.txt"), mode_arguments=["--headless"], user_directory=user)
    try:
        client = Editor_client(port)
        with urllib.request.urlopen(f"http://127.0.0.1:{port}/health", timeout=CALL_TIMEOUT_S) as response:
            check(response.status == 200, f"--mcp: /health answers on port {port}")
        if sys.platform.startswith("linux") or sys.platform == "win32":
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
        elif scenario == "power_deluxe-lazy-files":
            scenario_power_deluxe_lazy_files(executable, user, rest)
        elif scenario == "editor-mcp":
            scenario_editor_mcp(executable, user)
        else:
            raise SystemExit(f"no scenario {scenario}")
    except (RuntimeError, OSError, KeyError, IndexError, subprocess.TimeoutExpired) as error:
        print(f"FAIL {scenario}: {type(error).__name__}: {error}")
        return 1
    return 1 if (bfxr_verify.failures or power_deluxe_verify.failures) else 0


# ---- one package ----

RUNS = {
    "editor":   [check_editor],
    "power_deluxe": [check_drawn_frames, lambda package: check_power_deluxe_group(package, "game"),
                 lambda package: check_power_deluxe_group(package, "invitation"), check_power_deluxe_lazy_files],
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

    trace = Trace(package.directory, package.test_root)
    for path in package.traces:
        if os.path.isfile(path):
            trace.read(path, package.working)
    executable = os.path.relpath(package.executable, package.directory).replace(os.sep, "/")
    report.check(executable in trace.opened, f"the trace of {len(package.traces)} runs sees the package")
    report.check(not trace.written, "nothing tries to write into the package" + (f": {', '.join(sorted(trace.written))}" if trace.written else ""))
    missing = sorted(path for path in trace.missing - trace.opened if not is_listed(optional, package.program, path)
                     and not (package.is_manual_left_out and path == "doc/manual.html"))
    report.check(not missing, f"every file that is looked for is there or in {os.path.basename(OPTIONAL_LIST)}")
    for path in missing:
        report.check(False, f"looked for and not there: {path}")
    report.check(not trace.refused, "no other call on a file of the package fails" + (f": {'; '.join(sorted(trace.refused))}" if trace.refused else ""))
    report.check(not trace.foreign, "the program opens nothing of a clone or a build tree" + (f": {', '.join(sorted(trace.foreign))}" if trace.foreign else ""))
    regular = [path for path, content in package.files.items() if not content.startswith("-> ")]
    unused = sorted(path for path in regular if path not in trace.opened and not is_listed(unopened, package.program, path))
    report.check(not unused, f"every one of the {len(regular)} files is opened or in {os.path.basename(UNOPENED_LIST)}")
    for path in unused:
        report.check(False, f"installed and not opened: {path}")
    stale = [pattern for who, pattern, _ in unopened if who in ("*", package.program)
             and not (package.is_manual_left_out and pattern == "doc/manual.html")
             and not any(fnmatch.fnmatchcase(path, pattern) and path not in trace.opened for path in regular)]
    report.check(not stale, f"every line of {os.path.basename(UNOPENED_LIST)} covers a file that is not opened" + (f", not {', '.join(stale)}" if stale else ""))
    return report


def run_check(check, package):
    try:
        report = check(package)
    except Stopped:
        return
    except (RuntimeError, OSError, subprocess.SubprocessError) as error:
        report = Report(f"{package.program}: a check")
        report.check(False, f"{type(error).__name__}: {error}")
    if not children.is_stopping: # else the failures are those of runs that were ended
        report.flush()


class Stop_request:
    """SIGINT, SIGTERM and SIGHUP set it; main() looks at it, so that nothing is interrupted halfway."""

    signal_number = None

    @classmethod
    def install(cls):
        for name in ("SIGINT", "SIGTERM", "SIGHUP", "SIGBREAK"):
            if hasattr(signal, name):
                signal.signal(getattr(signal, name), cls.handle)

    @classmethod
    def handle(cls, number, _):
        cls.signal_number = number


def finish(futures, when_done=lambda future: None):
    """Waits for the futures and for those that when_done returns; Stopped when the script is told to end."""
    pending = set(futures)
    while pending:
        done, pending = concurrent.futures.wait(pending, timeout=0.5, return_when=concurrent.futures.FIRST_COMPLETED)
        if Stop_request.signal_number is not None:
            raise Stopped()
        for future in done:
            future.result()
            following = when_done(future)
            if following is not None:
                pending.add(following)


def check_editors(packages, runs, optional, unopened):
    """One after another: they share the graphics memory."""
    for package in packages:
        for check in (*runs["editor"], check_files_and_start, functools.partial(check_after_the_runs, optional=optional, unopened=unopened)):
            run_check(check, package)


def check_packages(pool, archives, root, is_traced, runs, no_manual=()):
    """Every run of every package is a task of the pool, but for the editors, which are one; runs is RUNS or a part of it."""
    optional, unopened = read_list(OPTIONAL_LIST), read_list(UNOPENED_LIST)
    unpacking = [pool.submit(Package, os.path.abspath(archive), root, index, is_traced, no_manual) for index, archive in enumerate(archives)]
    finish(unpacking)
    packages = [future.result() for future in unpacking]

    editors = [package for package in packages if package.program == "editor"]
    others = [package for package in packages if package.program != "editor"]
    futures = [pool.submit(check_editors, editors, runs, optional, unopened)] if editors else []
    owners = {}
    for checks in itertools.zip_longest(*([(check, package) for check in (*runs[package.program], check_files_and_start)] for package in others)):
        for check, package in filter(None, checks):
            future = pool.submit(run_check, check, package)
            owners[future] = package
            futures.append(future)
    open_runs = collections.Counter(owners.values())

    def check_when_complete(future):
        package = owners.get(future)
        if package is None:
            return None
        open_runs[package] -= 1
        return None if open_runs[package] > 0 else pool.submit(run_check, functools.partial(check_after_the_runs, optional=optional, unopened=unopened), package)

    finish(futures, check_when_complete)


def remove_directory(root):
    """The packages in it are read-only. What can not be removed is reported, and the results stand."""
    try:
        set_writable(root, True)
        shutil.rmtree(root)
    except OSError as error:
        print(f"{root} is not removed: {error}", file=sys.stderr)


def get_thread_count():
    return len(os.sched_getaffinity(0)) if hasattr(os, "sched_getaffinity") else (os.cpu_count() or 1)


def main():
    if len(sys.argv) > 1 and sys.argv[1] == "--scenario":
        return run_scenario_process(sys.argv[2:])
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("archives", nargs="+", metavar="archive")
    parser.add_argument("--jobs", type=int, default=max(1, get_thread_count() // 4), help="runs side by side (default: a quarter of the threads)")
    parser.add_argument("--keep", action="store_true", help="leave the temporary directory")
    parser.add_argument("--no-trace", action="store_true", help="test without strace")
    parser.add_argument("--no-device", action="store_true", help="leave out the runs that draw")
    parser.add_argument("--no-manual", action="append", default=[], choices=MANUAL_PROGRAMS,
                        help="the archive of this program was made with package.py --no-manual; once per program")
    args = parser.parse_args()
    if args.jobs < 1:
        parser.error("--jobs is 1 or more")
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="replace")

    is_linux = sys.platform.startswith("linux")
    is_traced = is_linux and not args.no_trace
    if is_traced and args.no_device:
        raise SystemExit("--no-device needs --no-trace: the trace compares the files with what the runs that draw open")
    if is_traced and shutil.which("strace") is None:
        raise SystemExit("strace is not installed: install it, or give --no-trace")
    if os.name == "posix" and not hasattr(os, "waitid"):
        raise SystemExit("Python 3.13 or newer is needed on macOS (os.waitid)")
    if not is_traced:
        print("No trace: " + ("--no-trace" if args.no_trace else "strace is of Linux"))
    if args.no_device:
        print("NOT TESTED: whether the programs draw (--no-device). Test the archives on a machine with a graphics driver.")
    for module in ("PIL", "numpy"): # the screenshots are read with them, here and in the verify scripts
        if importlib.util.find_spec(module) is None:
            raise SystemExit(f"the Python module {module} is not installed")
    for archive in args.archives:
        if not os.path.isfile(archive):
            raise SystemExit(f"there is no {archive}")
    for name in DRIVER_VARIABLES:
        if name in os.environ:
            print(f"The Vulkan driver is chosen by {name}={os.environ[name]}")

    Stop_request.install()
    started = time.monotonic()
    root = os.path.join(os.path.realpath(tempfile.gettempdir()), f"package_verify_{secrets.token_hex(6)}")
    os.mkdir(root, 0o700)
    pool = concurrent.futures.ThreadPoolExecutor(max_workers=args.jobs)
    try:
        check_packages(pool, args.archives, root, is_traced, {program: [] for program in RUNS} if args.no_device else RUNS, args.no_manual)
        for failure in Report.failures:
            print(f"FAIL {failure}")
        print(f"{Report.check_count - len(Report.failures)} of {Report.check_count} checks passed in {time.monotonic() - started:.0f} s with {args.jobs} jobs", flush=True)
    except Stopped:
        print(f"stopped by {signal.Signals(Stop_request.signal_number).name}", flush=True)
    finally:
        children.stop()
        pool.shutdown(cancel_futures=True)
        if args.keep:
            print(f"kept: {root}")
        else:
            remove_directory(root)
    if Stop_request.signal_number is not None:
        return 128 + Stop_request.signal_number
    return 1 if Report.failures else 0


if __name__ == "__main__":
    sys.exit(main())

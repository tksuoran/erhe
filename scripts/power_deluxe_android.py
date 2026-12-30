#!/usr/bin/env python3
"""Builds, installs, starts and reads the Android package of power_deluxe (doc/android.md "Power Deluxe package").

    python3 scripts/power_deluxe_android.py build [--release | --bundle] [--manual <file>]
    python3 scripts/power_deluxe_android.py install [--release]
    python3 scripts/power_deluxe_android.py run [--wait <regex>] [--timeout <s>] [--screenshot <file>] [--pull-log <file>]
        [-- <arguments of power_deluxe, which only a debug build takes>]
    python3 scripts/power_deluxe_android.py stop | log [<file>] | uninstall --yes

The commands that use a device take --device <serial> (or ANDROID_SERIAL), which is needed when there is more than one.
"""
import argparse
import collections
import os
import queue
import re
import shlex
import shutil
import subprocess
import sys
import threading
import time
from pathlib import Path

ROOT     = Path(__file__).resolve().parent.parent
PROJECT  = ROOT / "android-power_deluxe"
PACKAGE  = "com.neuresten.power_deluxe.dev" # of an APK that build makes; the store has no suffix
ACTIVITY = f"{PACKAGE}/org.erhe.power_deluxe.PowerDeluxeActivity" # the Java package is the namespace
LOG_FILE = "files/logs/log.txt" # in the internal storage

LOGCAT_LINE   = re.compile(r"^\d\d-\d\d \d\d:\d\d:\d\d\.\d+\s+(\d+)\s+\d+\s+([VDIWEF])\s+(.*?)\s*: (.*)$")
PROCESS_START = re.compile(r"Start proc (\d+):" + re.escape(PACKAGE) + r"/")
APP_TAGS      = ("erhe", "SDL", "AndroidRuntime", "libc")
REFUSED       = re.compile(r"The Vulkan device is refused, (\d+) reason\(s\)") # vulkan_device_init.cpp
REASON        = re.compile(r"\]\s+- ")
DEVICE_READY  = re.compile(r"The graphics device is ready: ") # device.cpp; comes after everything that refuses the device


class Tool_error(Exception):
    pass


def check_program_arguments(arguments):
    """ErheActivity splits the arguments at white space and knows no quoting."""
    for argument in arguments:
        if (argument == "") or (argument.split() != [argument]):
            raise Tool_error(f"an argument of power_deluxe can be neither empty nor hold white space: {argument!r}")


def make_start_command(arguments):
    """The command for the shell of the device, which adb gets as one string."""
    command = f"am start -S -n {ACTIVITY}"
    if arguments:
        command += " --es args " + shlex.quote(" ".join(arguments))
    return command


def parse_devices(text):
    """(serial, state) of each device that `adb devices` lists."""
    devices = []
    listing = False
    for line in text.splitlines():
        if line.startswith("List of devices"):
            listing = True
        elif listing and line.strip():
            serial, _, state = line.strip().replace("\t", " ").partition(" ")
            devices.append((serial, state.strip()))
    return devices


def choose_device(text, wanted):
    devices = parse_devices(text)
    serials = ", ".join(serial for serial, _ in devices)
    if not devices:
        raise Tool_error("no device: connect one with USB debugging on")
    if wanted is None:
        if len(devices) > 1:
            raise Tool_error(f"more than one device, choose with --device <serial>: {serials}")
        serial, state = devices[0]
    else:
        states = dict(devices)
        if wanted not in states:
            raise Tool_error(f"no device {wanted}, there is: {serials}")
        serial, state = wanted, states[wanted]
    if state == "unauthorized":
        raise Tool_error(f"device {serial} is unauthorized: unlock it and allow USB debugging in its dialog")
    if state != "device":
        raise Tool_error(f"device {serial} is not usable, adb says: {state}")
    return serial


class Watcher:
    """Decides from the lines of `logcat -v threadtime` how a start went. feed() returns True when it is decided."""

    def __init__(self, pattern):
        self.pattern        = re.compile(pattern) if pattern is not None else DEVICE_READY
        self.pid            = None
        self.matched        = None
        self.outcome        = None # "matched", "refused", "crashed", "ended"
        self.refusal        = []   # the header and the reasons
        self.reason_count   = 0
        self.crashed        = False
        self.last_lines     = collections.deque(maxlen=20)
        self.before_the_pid = []   # an application line can precede the line that names its process

    def feed(self, line):
        parsed = LOGCAT_LINE.match(line)
        if (parsed is None) or (self.outcome is not None):
            return self.outcome is not None
        pid, priority, tag, message = int(parsed[1]), parsed[2], parsed[3], parsed[4]
        if tag == "ActivityManager":
            self.feed_activity_manager(message)
        elif tag in APP_TAGS:
            if self.pid is None:
                self.before_the_pid.append((pid, priority, tag, message, line))
            elif pid == self.pid:
                self.feed_application(tag, message, line)
        return self.outcome is not None

    def feed_activity_manager(self, message):
        if self.pid is None:
            start = PROCESS_START.search(message)
            if start is None:
                return
            self.pid = int(start[1])
            for pid, _, tag, application_message, line in self.before_the_pid:
                if (pid == self.pid) and (self.outcome is None):
                    self.feed_application(tag, application_message, line)
            self.before_the_pid = []
        elif (f"{PACKAGE} (pid {self.pid}) has died" in message) or (f"Killing {self.pid}:" in message):
            self.finish("ended")

    def feed_application(self, tag, message, line):
        self.last_lines.append(line)
        if (tag == "libc") and message.startswith("Fatal signal"):
            self.crashed = True
        elif (tag == "AndroidRuntime") and message.startswith("FATAL EXCEPTION"):
            self.crashed = True
        elif (tag == "SDL") and (message == "Finished main function"):
            self.finish("ended")
        elif tag == "erhe":
            header = REFUSED.search(message)
            if header is not None:
                self.reason_count = int(header[1])
                self.refusal      = [line]
            elif self.refusal and (len(self.refusal) <= self.reason_count) and REASON.search(message):
                self.refusal.append(line)
            if (self.matched is None) and self.pattern.search(message):
                self.matched = line
            # A match inside a refusal waits for the whole list of reasons
            if (self.matched is not None) and ((not self.refusal) or (len(self.refusal) > self.reason_count)):
                self.outcome = "matched"

    def finish(self, outcome):
        if self.matched is not None:
            self.outcome = "matched"
        elif self.crashed:
            self.outcome = "crashed"
        elif self.refusal:
            self.outcome = "refused"
        else:
            self.outcome = outcome

    def time_out(self):
        self.finish("timed out")


def find_sdk():
    for name in ("ANDROID_HOME", "ANDROID_SDK_ROOT"):
        value = os.environ.get(name)
        if value:
            if not Path(value).is_dir():
                raise Tool_error(f"{name} is not a directory: {value}")
            return Path(value)
    if sys.platform == "win32":
        usual = Path(os.environ.get("LOCALAPPDATA", "")) / "Android" / "Sdk"
    elif sys.platform == "darwin":
        usual = Path.home() / "Library" / "Android" / "sdk"
    else:
        usual = Path.home() / "Android" / "Sdk"
    if usual.is_dir():
        return usual
    raise Tool_error("no Android SDK: set ANDROID_HOME (doc/android.md \"Toolchain\")")


def find_jdk():
    """The JDK for Gradle, or None for the java of PATH."""
    java  = "java.exe" if sys.platform == "win32" else "java"
    value = os.environ.get("JAVA_HOME")
    if value:
        if not (Path(value) / "bin" / java).is_file():
            raise Tool_error(f"JAVA_HOME holds no bin/{java}: {value}")
        return Path(value)
    if sys.platform == "win32":
        usual = [Path(os.environ.get("ProgramFiles", "")) / "Android" / "Android Studio" / "jbr"]
    elif sys.platform == "darwin":
        usual = [Path("/Applications/Android Studio.app/Contents/jbr/Contents/Home")]
    else:
        parents = [Path.home() / "Applications", Path.home(), Path("/opt"), Path("/usr/local")]
        usual   = [parent / "android-studio" / "jbr" for parent in parents]
    for jdk in usual:
        if (jdk / "bin" / java).is_file():
            return jdk
    if shutil.which("java"):
        return None
    raise Tool_error("no JDK: set JAVA_HOME (doc/android.md \"Toolchain\")")


def find_adb():
    name = "adb.exe" if sys.platform == "win32" else "adb"
    try:
        adb = find_sdk() / "platform-tools" / name
        if adb.is_file():
            return str(adb)
    except Tool_error:
        pass
    on_path = shutil.which("adb")
    if on_path:
        return on_path
    raise Tool_error("no adb: set ANDROID_HOME (doc/android.md \"Toolchain\")")


def apk_path(release):
    build_type = "release" if release else "debug"
    return PROJECT / "app" / "build" / "outputs" / "apk" / build_type / f"app-{build_type}.apk"


class Device:
    def __init__(self, wanted):
        self.adb    = find_adb()
        listing     = subprocess.run([self.adb, "devices"], check=True, capture_output=True, text=True).stdout
        self.prefix = [self.adb, "-s", choose_device(listing, wanted)]

    def run(self, *arguments):
        return subprocess.run(self.prefix + list(arguments), capture_output=True)

    def output(self, *arguments):
        result = self.run(*arguments)
        if result.returncode != 0:
            message = (result.stderr or result.stdout).decode("utf-8", "replace").strip()
            raise Tool_error(f"adb {' '.join(arguments)}: {message}")
        return result.stdout


def build(arguments):
    if arguments.bundle and not (PROJECT / "keystore.properties").is_file():
        raise Tool_error("a Play bundle requires android-power_deluxe/keystore.properties (see doc/android.md)")
    environment = dict(os.environ)
    environment["ANDROID_HOME"] = str(find_sdk())
    jdk = find_jdk()
    if jdk is not None:
        environment["JAVA_HOME"] = str(jdk)
    wrapper = ROOT / "android-project" / ("gradlew.bat" if sys.platform == "win32" else "gradlew")
    command = [str(wrapper), "-p", str(PROJECT), "--console=plain", f"-PpythonExecutable={sys.executable}",
               "bundleRelease" if arguments.bundle else "assembleRelease" if arguments.release else "assembleDebug"]
    if not arguments.bundle:
        command.append("-PpowerDeluxeLocal")
    if arguments.version_code is not None:
        command.append(f"-PpowerDeluxeVersionCode={arguments.version_code}")
    if arguments.jobs is not None:
        command.append(f"-PnativeCompileJobs={arguments.jobs}")
    if arguments.manual is not None:
        if not arguments.manual.is_file():
            raise Tool_error(f"there is no manual {arguments.manual}")
        command.append(f"-PpowerDeluxeManual={arguments.manual.resolve()}")
    if not arguments.verbose:
        command.append("-q")
    if subprocess.run(command, cwd=ROOT, env=environment).returncode != 0:
        raise Tool_error("the Gradle build failed")
    output = PROJECT / "app/build/outputs/bundle/release/app-release.aab" if arguments.bundle else apk_path(arguments.release)
    print(f"{output}: {output.stat().st_size} bytes")
    return 0


def install(arguments):
    apk = apk_path(arguments.release)
    if not apk.is_file():
        raise Tool_error(f"no APK at {apk}: build it first")
    result = Device(arguments.device).run("install", "-r", str(apk))
    text   = (result.stdout + result.stderr).decode("utf-8", "replace").strip()
    if (result.returncode != 0) or ("Success" not in text):
        raise Tool_error(f"the installation failed: {text}")
    print(f"installed {apk.name}")
    return 0


def read_lines(stream, lines):
    for line in stream:
        lines.put(line.rstrip("\r\n"))
    lines.put(None)


def start_and_wait(device, watcher, command, timeout):
    start = device.output("shell", "date +%s.%N").decode("ascii").strip()
    start = start[:start.index(".") + 4] # logcat takes milliseconds
    logcat = subprocess.Popen(
        device.prefix + ["logcat", "-v", "threadtime", "-b", "main,system,crash", "-T", start],
        stdout=subprocess.PIPE, text=True, encoding="utf-8", errors="replace"
    )
    lines  = queue.Queue()
    reader = threading.Thread(target=read_lines, args=(logcat.stdout, lines), daemon=True)
    reader.start()
    try:
        reply = device.output("shell", command).decode("utf-8", "replace")
        if "Error" in reply:
            raise Tool_error(f"the start failed: {reply.strip()}")
        deadline = time.monotonic() + timeout
        while True:
            try:
                line = lines.get(timeout=max(0.0, deadline - time.monotonic()))
            except queue.Empty:
                watcher.time_out()
                return
            if line is None:
                raise Tool_error("adb logcat ended while waiting")
            if watcher.feed(line):
                return
            if time.monotonic() >= deadline:
                watcher.time_out()
                return
    finally:
        logcat.terminate()
        logcat.wait()


def pull_log(device):
    return device.output("shell", "-T", f"run-as {PACKAGE} cat {LOG_FILE}")


def write_file(path, data):
    target = Path(path)
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_bytes(data)
    print(f"{target}: {len(data)} bytes")


def screen_note(device):
    power  = device.output("shell", "dumpsys power").decode("utf-8", "replace")
    window = device.output("shell", "dumpsys window").decode("utf-8", "replace")
    if "mWakefulness=Awake" not in power:
        return "the screen of the device is off"
    if "isKeyguardShowing=true" in window:
        return "the device is locked"
    return None


def is_debuggable(device):
    return re.search(r"^\s*(?:pkgFlags|flags)=\[[^\]]*\bDEBUGGABLE\b", device.output("shell", "dumpsys", "package", PACKAGE).decode("utf-8", "replace"), re.MULTILINE) is not None


def run(arguments):
    check_program_arguments(arguments.program_arguments)
    try:
        watcher = Watcher(arguments.wait)
    except re.error as error:
        raise Tool_error(f"--wait is no regular expression: {error}")
    device = Device(arguments.device)
    if arguments.program_arguments and not is_debuggable(device):
        raise Tool_error("the installed package is a release build, which ignores the arguments: install a debug build")
    note   = screen_note(device)
    if note:
        print(f"note: {note}")
    start_and_wait(device, watcher, make_start_command(arguments.program_arguments), arguments.timeout)

    if watcher.outcome == "matched":
        print(f"matched: {watcher.matched}")
    else:
        process = "" if watcher.pid is not None else ", no process was seen to start"
        print(f"{watcher.outcome}{process}; the last lines of the application:")
        for line in watcher.last_lines:
            print(f"  {line}")
    if watcher.refusal:
        print("the refusal:")
        for line in watcher.refusal:
            print(f"  {line}")

    if arguments.screenshot:
        picture = device.output("exec-out", "screencap", "-p")
        if not picture.startswith(b"\x89PNG"):
            raise Tool_error("screencap made no PNG")
        write_file(arguments.screenshot, picture)
    if arguments.pull_log:
        write_file(arguments.pull_log, pull_log(device))
    return 0 if watcher.outcome == "matched" else 1


def stop(arguments):
    Device(arguments.device).output("shell", f"am force-stop {PACKAGE}")
    print(f"stopped {PACKAGE}")
    return 0


def log(arguments):
    text = pull_log(Device(arguments.device))
    if arguments.file:
        write_file(arguments.file, text)
    else:
        sys.stdout.buffer.write(text)
    return 0


def uninstall(arguments):
    if not arguments.yes:
        raise Tool_error(f"uninstalling {PACKAGE} deletes its saved games; add --yes to do it")
    text = Device(arguments.device).output("uninstall", PACKAGE).decode("utf-8", "replace").strip()
    if "Success" not in text:
        raise Tool_error(f"the uninstall failed: {text}")
    print(f"uninstalled {PACKAGE} and deleted its saved games")
    return 0


def parse_arguments(argv):
    """The arguments of power_deluxe follow '--'."""
    program_arguments = []
    if "--" in argv:
        separator         = argv.index("--")
        program_arguments = argv[separator + 1:]
        argv              = argv[:separator]

    device_options = argparse.ArgumentParser(add_help=False)
    device_options.add_argument("--device", default=os.environ.get("ANDROID_SERIAL"), help="serial number of the device")
    build_type = argparse.ArgumentParser(add_help=False)
    build_type.add_argument("--release", action="store_true")

    parser   = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    commands = parser.add_subparsers(dest="command", required=True)
    command  = commands.add_parser("build")
    output = command.add_mutually_exclusive_group()
    output.add_argument("--release", action="store_true", help="build a release APK")
    output.add_argument("--bundle", action="store_true", help="build a signed release AAB for Google Play")
    command.add_argument("--version-code", type=int, help="override the Android version code")
    command.add_argument("--jobs", type=int, help="at most this many native compilers")
    command.add_argument("--manual", type=Path, metavar="FILE", help="the manual that the package has, made by power_deluxe_android_manual.py; without it the package has none")
    command.add_argument("--verbose", action="store_true", help="show all output of Gradle")
    command.set_defaults(function=build)
    commands.add_parser("install", parents=[device_options, build_type]).set_defaults(function=install)
    command = commands.add_parser("run", parents=[device_options])
    command.add_argument("--wait", help="regular expression for a line of the log; without it, the one after the graphics device is made")
    command.add_argument("--timeout", type=float, default=60.0, help="seconds to wait (default 60)")
    command.add_argument("--screenshot", help="PNG file of the screen, taken after the wait")
    command.add_argument("--pull-log", help="file for logs/log.txt, taken after the wait (debug build)")
    command.set_defaults(function=run)
    commands.add_parser("stop", parents=[device_options]).set_defaults(function=stop)
    command = commands.add_parser("log", parents=[device_options])
    command.add_argument("file", nargs="?")
    command.set_defaults(function=log)
    command = commands.add_parser("uninstall", parents=[device_options])
    command.add_argument("--yes", action="store_true")
    command.set_defaults(function=uninstall)

    arguments = parser.parse_args(argv)
    if program_arguments and (arguments.command != "run"):
        parser.error("only run takes arguments of power_deluxe")
    arguments.program_arguments = program_arguments
    return arguments


def main():
    arguments = parse_arguments(sys.argv[1:])
    try:
        return arguments.function(arguments)
    except (Tool_error, OSError, subprocess.CalledProcessError) as error:
        print(f"power_deluxe_android.py: {error}", file=sys.stderr)
        return 1


if __name__ == "__main__":
    sys.exit(main())

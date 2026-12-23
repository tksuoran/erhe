"""Plays the program bfxr through its user interface, headless and without sound.

Starts bfxr with --script (doc/bfxr.md "Script"), gives it steps and compares the views it answers with. The steps, the
views, the logs and the screenshots are in <cwd>/logs/bfxr_verify_<group>/.

    python3 scripts/bfxr_verify.py [--bfxr <path>] [--cwd <dir>] [--only-shell]

Groups; without an --only-* option all of them run:
  --only-shell   the options and exit codes, all 23 tabs by a click, the places of the panels at 100 and 200 percent with
                 a screenshot of each, open_path and save_path

The working directory is a new temporary one unless --cwd names it. It gets a copy of config/bfxr/ and a link to res/, so
no file of the user is read or written. ERHE_BFXR names another executable; without it the newest one of the build trees runs.
"""

import argparse
import glob
import json
import os
import shutil
import subprocess
import sys
import tempfile

import editor_build

REPO_ROOT = editor_build.REPO_ROOT
WAIT_FOR_DRIVER_S = 600  # how long the program waits for its next steps
ANSWER_TIMEOUT_S = 180
SEED = 1

# register_tabs() of js/index.js, with SYNTH_DISPLAY_NAMES of js/globals.js
TABS = [("Bfxr", "Bfxr"), ("Footsteppr", "Footsteppr"), ("Mixr", "Mixfxr"), ("Transfxr", "Transfxr"), ("Jinglr", "Jingles"), ("Pluckr", "Plucked"),
        ("Choirr", "Choir"), ("Crittr", "Beasts"), ("Birdr", "Bird"), ("Swarmr", "Swarms"), ("Clonkr", "Tangs"), ("Bouncr", "Bonks"),
        ("Fractr", "Cracker"), ("Boomr", "Boomer"), ("Rustlr", "Rustler"), ("Squishr", "Squishy"), ("Machinr", "Motors"), ("Breathr", "Breath"),
        ("Whooshr", "Whoosh"), ("Signlr", "Sonar"), ("Riftr", "Sci-fi"), ("Zappr", "Zapper"), ("Glitchr", "Glitches")]

# Panels that every tab has, from left to right and from top to bottom
PANEL_COLUMNS = [["Templates", "Sounds"], ["Parameters"], ["Waveform", "Volume", "Commands"]]

IDLE = {"wait": {"rendering": False}}  # before a wait on "playing" or a look at the samples

failures = []
check_count = 0


def check(condition, text):
    global check_count
    check_count += 1
    print(f"{'ok  ' if condition else 'FAIL'} {text}", flush=True)
    if not condition:
        failures.append(text)


def default_bfxr():
    named = os.environ.get("ERHE_BFXR")
    if named:
        return named
    name = "bfxr.exe" if sys.platform == "win32" else "bfxr"
    patterns = [os.path.join(REPO_ROOT, tree, "bin", configuration, name) for tree in ("build*", os.path.join("build", "*")) for configuration in ("", "*")]
    paths = [path for pattern in patterns for path in glob.glob(pattern) if os.path.isfile(path)]
    return max(paths, key=os.path.getmtime, default=os.path.join(REPO_ROOT, "build", "bin", name))


def make_working_directory(path):
    os.makedirs(os.path.join(path, "logs"), exist_ok=True)
    shutil.copytree(os.path.join(REPO_ROOT, "config", "bfxr"), os.path.join(path, "config", "bfxr"), dirs_exist_ok=True)
    if not os.path.exists(os.path.join(path, "res")):
        os.symlink(os.path.join(REPO_ROOT, "res"), os.path.join(path, "res"), target_is_directory=True)


class Group:
    """What a group gets: starts the program in the directory of the group."""

    def __init__(self, name, executable, working_directory):
        self.executable = executable
        self.working_directory = working_directory
        self.directory = os.path.join(working_directory, "logs", f"bfxr_verify_{name}")
        self.programs = []
        shutil.rmtree(self.directory, ignore_errors=True)
        os.makedirs(self.directory)

    def path(self, name):
        return os.path.join(self.directory, name)

    def environment(self, name):
        return dict(os.environ, ERHE_LOG_FILE=self.path(f"{name}_log.txt"), ERHE_DETERMINISTIC_CLOCK="1", ERHE_DEFAULT_LAYOUT="1", ERHE_AUTOMATED_TEST="1")

    def start(self, name, *arguments, sound="silent", seed=SEED):
        """A program that waits for steps. The name is that of its files."""
        program = Program(self, name, ["--sound", sound, "--seed", str(seed), *arguments])
        self.programs.append(program)
        return program

    def run(self, name, *arguments):
        """Runs the program to its end; returns the exit code and what it wrote, with its log."""
        with open(self.path(f"{name}_output.txt"), "w", encoding="utf-8") as output:
            code = subprocess.run([self.executable, "--headless", *arguments], cwd=self.working_directory, env=self.environment(name), stdout=output,
                                  stderr=subprocess.STDOUT, timeout=ANSWER_TIMEOUT_S, check=False).returncode
        text = ""
        for path in (self.path(f"{name}_output.txt"), self.path(f"{name}_log.txt")):
            if os.path.isfile(path):
                with open(path, encoding="utf-8", errors="replace") as file:
                    text += file.read()
        return code, text

    def write_script(self, name, steps):
        """The path of a JSON list of steps; the program never sees half of it."""
        path = self.path(name)
        with open(path + ".partial", "w", encoding="utf-8") as file:
            json.dump(steps, file, indent=1)
        os.replace(path + ".partial", path)
        return path

    def stop(self):
        for program in self.programs:
            program.stop()


class Program:
    """One process of bfxr that plays the steps it is given."""

    def __init__(self, group, name, arguments):
        self.group = group
        self.name = name
        self.request_count = 0
        script = group.write_script(f"{name}_steps_0.json", [self._next_steps(1)])
        with open(group.path(f"{name}_output.txt"), "w", encoding="utf-8") as output:
            self.process = subprocess.Popen([group.executable, "--headless", *arguments, "--script", script], cwd=group.working_directory,
                                            env=group.environment(name), stdout=output, stderr=subprocess.STDOUT)

    def _next_steps(self, index):
        return {"run": self.group.path(f"{self.name}_steps_{index}.json"), "timeout_s": WAIT_FOR_DRIVER_S}

    def play(self, *steps):
        """Plays the steps and returns the view after them; RuntimeError when one fails, which ends the program."""
        self.request_count += 1
        n = self.request_count
        path = self.group.path(f"{self.name}_view_{n}.json")
        self.group.write_script(f"{self.name}_steps_{n}.json", [*steps, {"view": path}, self._next_steps(n + 1)])
        try:
            editor_build.wait_for_process_condition(self.process, lambda: os.path.isfile(path), ANSWER_TIMEOUT_S, f"the steps {n} of {self.name}")
        except RuntimeError:
            log = self.group.path(f"{self.name}_log.txt")
            print(f"--- end of {log}")
            with open(log, encoding="utf-8", errors="replace") as file:
                print("".join(file.readlines()[-12:]))
            raise
        with open(path, encoding="utf-8") as file:
            return json.load(file)

    def screenshot(self, name):
        path = self.group.path(name + ".png")
        self.play({"screenshot": path})
        print(f"     {path}", flush=True)
        return path

    def quit(self):
        """The exit code."""
        self.request_count += 1
        self.group.write_script(f"{self.name}_steps_{self.request_count}.json", [{"quit": True}])
        return self.process.wait(timeout=60)

    def stop(self):
        """Only the process that this object started."""
        if self.process.poll() is None:
            self.process.kill()
            self.process.wait()


def click(item, window=None, index=0, across=0.5):
    arguments = {"item": item, "index": index, "across": across}
    if window is not None:
        arguments["window"] = window
    return {"click": arguments}


def click_tab(display_name):
    return click(display_name, "Bfxr/Tabs")


def get_tab(view, name=None):
    """The tab of a synth, or the active one."""
    return next(tab for tab in view["tabs"] if tab["name"] == (name or view["active_tab"]))


def get_items(view, panel):
    """The labelled items of a panel, for example "Parameters"."""
    return [item for item in view["items"] if item["window"] == f"Bfxr/{panel}"]


def get_panels(view):
    """The rectangle of each panel that is shown."""
    return {panel["name"].removeprefix("Bfxr/"): panel["rect"] for panel in view["panels"]}


def is_inside(inner, outer):
    return inner[0] >= outer[0] and inner[1] >= outer[1] and inner[2] <= outer[2] and inner[3] <= outer[3]


def overlaps(a, b):
    return a[0] < b[2] and b[0] < a[2] and a[1] < b[3] and b[1] < a[3]


def without_items(view):
    """What does not depend on how far the frames are."""
    return {key: value for key, value in view.items() if key not in ("items", "is_playing", "device")}


def check_layout(view, text):
    window = [0, 0, *view["window_size"]]
    panels = get_panels(view)
    names = [name for column in PANEL_COLUMNS for name in column]
    check(all(name in panels for name in names), f"{text}: every panel is shown: {', '.join(panels)}")
    if not all(name in panels for name in names):
        return
    check(all(is_inside(rect, window) for rect in panels.values()), f"{text}: every panel is inside the window")
    rects = list(panels.values())
    check(not any(overlaps(a, b) for i, a in enumerate(rects) for b in rects[i + 1:]), f"{text}: no panel covers another")
    check(all(panels[a[0]][2] <= panels[b[0]][0] for a, b in zip(PANEL_COLUMNS, PANEL_COLUMNS[1:])), f"{text}: the columns are in order")
    check(all(panels[a][3] <= panels[b][1] for column in PANEL_COLUMNS for a, b in zip(column, column[1:])), f"{text}: the panels of a column are in order")
    tabs = get_items(view, "Tabs")
    line_height = min((tab["rect"][3] - tab["rect"][1] for tab in tabs), default=0)
    check(all(rect[3] - rect[1] >= line_height for rect in rects), f"{text}: every panel is at least a line high")
    check([tab["label"] for tab in tabs] == [label for _, label in TABS], f"{text}: the tab bar has the {len(TABS)} tabs in order")
    check(all(tab["is_visible"] and is_inside(tab["rect"], panels["Tabs"]) for tab in tabs), f"{text}: every tab is in view")
    check(not any(overlaps(a["rect"], b["rect"]) for i, a in enumerate(tabs) for b in tabs[i + 1:]), f"{text}: no tab covers another")


def check_tabs(program):
    view = program.play(IDLE)
    check([(tab["name"], tab["display_name"]) for tab in view["tabs"]] == TABS, "the model has the tabs of the page")
    check(all(len(tab["sounds"]) == 1 and tab["selected_index"] == 0 and not tab["sounds"][0]["is_modified"] for tab in view["tabs"]),
          "every tab starts with one sound, which is selected")
    check(view["active_tab"] == "Bfxr" and view["play_count"] == 0 and view["device"] == "closed", "Bfxr is active and nothing has played")
    check(get_tab(view)["sample_count"] > 0 and all(tab["sample_count"] == 0 for tab in view["tabs"][1:]), "only the visible tab is rendered")
    reached = []
    for count, (name, label) in enumerate([*TABS[1:], TABS[0]], start=1):
        view = program.play(click_tab(label), {"wait": {"tab": name}}, IDLE, {"wait": {"min_play_count": count}})
        if view["active_tab"] == name and view["play_count"] == count and get_tab(view)["sample_count"] > 0:
            reached.append(name)
    check(len(reached) == len(TABS), f"a click on each tab opens it and plays its sound once: {len(reached)} of {len(TABS)}")
    check(view["device"] == "open", "the silent device is open")
    count = view["play_count"]
    view = program.play(click_tab("Bfxr"), IDLE)
    check(view["play_count"] == count, "a click on the active tab plays nothing")
    program.play({"wait": {"playing": False}})
    return view


def check_files(group, program):
    bfxr, bcol = group.path("sound.bfxr"), group.path("collection.bcol")
    name = get_tab(program.play())["sounds"][0]["name"]
    view = program.play({"wait": {"sound_count": 1, "selected_sound": name, "modified": False}}, {"save_path": bfxr}, {"save_path": bcol},
                        {"wait": {"status": "Saved collection.bcol"}})
    with open(bfxr, encoding="utf-8") as file:
        sound = json.load(file)
    check((sound["synth_type"], sound["file_name"], sound["params"]) == ("Bfxr", name, get_tab(view)["params"]), "save_path writes the selected sound")
    check(any(item["label"] == "Saved collection.bcol" for item in view["items"]), "the status line tells it")
    view = program.play({"open_path": bfxr}, IDLE, {"wait": {"sound_count": 2, "status": "Opened sound.bfxr"}})
    check(get_tab(view)["selected_index"] == 1 and get_tab(view)["params"] == sound["params"], "open_path adds a .bfxr")
    view = program.play({"open_path": bcol}, IDLE, {"wait": {"sound_count": 1}})
    check([len(tab["sounds"]) for tab in view["tabs"]] == [1] * len(TABS), "open_path replaces the sounds by those of a .bcol")
    before = without_items(view)
    broken = group.path("broken.bfxr")
    with open(broken, "w", encoding="utf-8") as file:
        file.write("no JSON")
    for step, path in (("open_path", broken), ("open_path", group.path("missing.bfxr")), ("open_path", group.path("shell_log.txt")), ("save_path", group.path("sound.wav"))):
        view = program.play({step: {"path": path, "refused": True}})
        check({**without_items(view), "status": ""} == {**before, "status": ""} and os.path.basename(path) in view["status"], f"{step} is refused: {view['status']}")
    check(not os.path.exists(group.path("sound.wav")), "a refused save writes nothing")
    return bfxr, bcol


def check_exit_codes(group, bfxr, bcol):
    quit_script = group.write_script("quit.json", [{"quit": True}])
    screenshot = group.path("frames.png")
    code, _ = group.run("frames", "--frames", "3", "--screenshot", screenshot)
    check(code == 0 and os.path.isfile(screenshot), "--frames and --screenshot")
    code, _ = group.run("open", "--open", bcol, "--open", bfxr, "--script", group.write_script("open.json", [{"wait": {"tab": "Bfxr", "sound_count": 2}, "timeout_s": 5}]))
    check(code == 0, "--open opens two files")
    code, _ = group.run("missing_device", "--sound", "missing", "--script", group.write_script("missing.json", [click_tab("Bird"), {"wait": {"min_play_count": 1}}]))
    check(code == 0, "--sound missing goes on without sound")
    cases = [
        ("a step that does not exist", "no such step", ["--script", group.write_script("no_step.json", [{"dance": 1}])]),
        ("a condition that does not exist", "no condition", ["--script", group.write_script("no_condition.json", [{"wait": {"weather": "fine"}}])]),
        ("a wait that is over", "waiting for tab", ["--script", group.write_script("late.json", [{"wait": {"tab": "Birdr"}, "timeout_s": 0.1}])]),
        ("a file that is refused", "sound.wav", ["--script", group.write_script("refused.json", [{"save_path": group.path("sound.wav")}])]),
        ("a refusal that does not come", "not refused", ["--script", group.write_script("not_refused.json", [{"open_path": {"path": bfxr, "refused": True}}])]),
        ("a script that --frames cuts short", "", ["--frames", "2", "--script", group.write_script("cut.json", [{"wait": {"tab": "Birdr"}}])]),
        ("no script file", "not a JSON list", ["--script", group.path("none.json")]),
        ("--open without a file", "none.bfxr", ["--open", group.path("none.bfxr"), "--script", quit_script]),
        ("--sound without such a value", "--sound", ["--sound", "loud"]),
        ("--seed with a text", "one", ["--seed", "one"]),
        ("--scale out of range", "--scale", ["--scale", "9"]),
        ("a word that is no option", "stray", ["stray"]),
    ]
    for index, (text, reason, arguments) in enumerate(cases):
        code, output = group.run(f"failure_{index}", *arguments)
        check(code != 0 and reason in output, f"the exit code is not 0: {text}")


def check_shell(group):
    program = group.start("shell")
    check_layout(program.play(IDLE), "100 percent")
    print(f"     {program.group.directory}", flush=True)
    program.screenshot("shell_100")
    view = check_tabs(program)
    bfxr, bcol = check_files(group, program)
    check(program.quit() == 0, "the exit code is 0 after quit")

    large = group.start("large", "--scale", "2")
    check_layout(large.play(IDLE), "200 percent")
    large.screenshot("shell_200")
    for name, label in (("Jinglr", "Jingles"), ("Glitchr", "Glitches")):
        check_layout(large.play(click_tab(label), {"wait": {"tab": name}}, IDLE), f"200 percent, {label}")
    large.screenshot("shell_200_last_tab")
    check(large.quit() == 0, "the exit code is 0 after quit")

    again = group.start("again")
    check(without_items(check_tabs_again(again)) == without_items(view), "the same seed and actions give the same sounds")
    other = group.start("other", seed=SEED + 1)
    check([tab["params"] for tab in other.play(IDLE)["tabs"]] != [tab["params"] for tab in view["tabs"]], "another seed gives others")
    check(again.quit() == 0 and other.quit() == 0, "the exit code is 0 after quit")

    check_exit_codes(group, bfxr, bcol)
    names = sorted(os.listdir(os.path.join(group.working_directory, "config", "bfxr")))
    check(names == sorted(os.listdir(os.path.join(REPO_ROOT, "config", "bfxr"))), "no configuration file is written")


def check_tabs_again(program):
    for name, label in [*TABS[1:], TABS[0]]:
        program.play(click_tab(label), {"wait": {"tab": name}}, IDLE)
    return program.play(click_tab("Bfxr"), IDLE)


GROUPS = {
    "shell": check_shell,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bfxr", default=default_bfxr(), help="executable (repository-root relative or absolute)")
    parser.add_argument("--cwd", help="working directory of the program (default: a new temporary one)")
    for name in GROUPS:
        parser.add_argument(f"--only-{name}", action="append_const", dest="only", const=name, help="run this group")
    args = parser.parse_args()
    executable = args.bfxr if os.path.isabs(args.bfxr) else os.path.join(REPO_ROOT, args.bfxr)
    if not os.path.isfile(executable):
        raise SystemExit(f"no bfxr at {executable}")
    working_directory = os.path.abspath(args.cwd) if args.cwd else tempfile.mkdtemp(prefix="bfxr_verify_")
    make_working_directory(working_directory)
    print(f"{executable} in {working_directory}")
    for name in args.only or GROUPS:
        print(f"== {name}", flush=True)
        group = Group(name, executable, working_directory)
        try:
            GROUPS[name](group)
        except (RuntimeError, subprocess.TimeoutExpired) as error:
            check(False, str(error))
        finally:
            group.stop()
    print(f"{check_count - len(failures)} of {check_count} checks passed")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())

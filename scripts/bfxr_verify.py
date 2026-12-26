"""Plays the program bfxr through its user interface, headless and without sound.

Starts bfxr with --script (doc/bfxr.md "Script"), gives it steps and compares the views it answers with. The steps, the
views, the logs and the screenshots are in <cwd>/logs/bfxr_verify_<group>/.

    python3 scripts/bfxr_verify.py [--bfxr <path>] [--cwd <dir>] [--only-shell] [--only-inputs] [--only-files]
                                    [--only-waveform] [--only-transition] [--only-commands] [--only-editors]
                                    [--packaged] [--without-synth <name>]

Groups; without an --only-* option all of them run:
  --only-shell   the options and exit codes, all 23 tabs by a click, the places of the panels at 100 and 200 percent with
                 a screenshot of each, open_path and save_path
  --only-inputs  every input of every synth, from the definition files: a name with its tooltip, a lock and a control for each
                 parameter, a button for each preset and template; every slider at both ends, every choice, lock and button,
                 the options, and the keys L, R and M; the marked default tick of the sliders, from a screenshot (needs
                 Pillow), the columns of the choices, a disabled slider, and a drag whose slider is hidden
  --only-files   the sound list: rename, duplicate, delete, modified mark, apply, revert, clear all, a long list, names
                 with any text; screenshots at 100 and 200 percent
  --only-waveform  the drawn waveform of a short and a long sound against the silhouette, from screenshots (needs
                 Pillow)
  --only-transition  the transition graphs and the morph target of Transfxr: each handle and the middle, the keys, every
                 curve and target, the values of the page, the readouts and the sounds; the drawn curves from
                 screenshots (needs Pillow); screenshots at 100 and 200 percent
  --only-commands  play, stop, copy, paste, mix, save and open by button, menu item and key, with the answers of the file
                 dialog; what a key does in a text field, a dialog, a menu and on a focused item; drops; About; Exit;
                 screenshots at 100 and 200 percent
  --only-editors the phrase editor of Jinglr and the mix editor of Mixr: what each control does to the parameters, the
                 text that is refused, the disabled states, that another sound and Randomize are followed, one sound per
                 edit; screenshots at 100 and 200 percent

The working directory is a new temporary one unless --cwd names it. It gets a copy of config/bfxr/ and a link to res/, so
no file of the user is read or written. ERHE_BFXR names another executable; without it the newest one of the build trees runs.
For the program of a release package: --packaged leaves the working directory without config/ and res/, so the program
reads those of its package, and --without-synth names a synth that the program was built without.
"""

import argparse
import concurrent.futures
import glob
import json
import math
import os
import re
import shutil
import subprocess
import sys
import tempfile

import editor_build

REPO_ROOT = editor_build.REPO_ROOT
WAIT_FOR_DRIVER_S = 600  # how long the program waits for its next steps
ANSWER_TIMEOUT_S = 180
SEED = 1
PACKAGED = False  # --packaged: the program brings its own config/ and res/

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
    if PACKAGED:
        return
    shutil.copytree(os.path.join(REPO_ROOT, "config", "bfxr"), os.path.join(path, "config", "bfxr"), dirs_exist_ok=True)
    if not os.path.exists(os.path.join(path, "res")):
        editor_build.link(os.path.join(REPO_ROOT, "res"), os.path.join(path, "res"))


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
        return dict(os.environ, ERHE_LOG_FILE=self.path(f"{name}_log.txt"), ERHE_USER_DIRECTORY=self.working_directory, ERHE_DETERMINISTIC_CLOCK="1", ERHE_DEFAULT_LAYOUT="1", ERHE_AUTOMATED_TEST="1")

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
            return editor_build.wait_for_json_file(self.process, path, ANSWER_TIMEOUT_S, f"the steps {n} of {self.name}")
        except RuntimeError:
            log = self.group.path(f"{self.name}_log.txt")
            print(f"--- end of {log}")
            with open(log, encoding="utf-8", errors="replace") as file:
                print("".join(file.readlines()[-12:]))
            raise

    def screenshot(self, name):
        path = self.group.path(name + ".png")
        self.play({"screenshot": path})
        print(f"     {path}", flush=True)
        return path

    def quit(self):
        """The exit code."""
        self.request_count += 1
        self.group.write_script(f"{self.name}_steps_{self.request_count}.json", [{"quit": True}])
        return self.process.wait(timeout=ANSWER_TIMEOUT_S)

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


def hover(item, window):
    return {"hover": {"item": item, "window": window}}


def scroll_to(item, window):
    return {"scroll_to": {"item": item, "window": window}}


def hold_mouse(is_held):
    return {"hold_mouse": is_held}


def point_graph(graph, window, point):
    """Moves the pointer to a place in a transition graph, in the units of the page."""
    return {"hover": {"item": graph, "window": window, "at": [point[0] / GRAPH_WIDTH, point[1] / GRAPH_HEIGHT]}}


def drag_graph(graph, window, start, *points):
    return [point_graph(graph, window, start), hold_mouse(True), *[point_graph(graph, window, point) for point in points], hold_mouse(False)]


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


def check_file_commands(group, program):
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
    bfxr, bcol = check_file_commands(group, program)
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
    check(names == ([] if PACKAGED else sorted(os.listdir(os.path.join(REPO_ROOT, "config", "bfxr")))), "no configuration file is written")


def check_tabs_again(program):
    for name, label in [*TABS[1:], TABS[0]]:
        program.play(click_tab(label), {"wait": {"tab": name}}, IDLE)
    return program.play(click_tab("Bfxr"), IDLE)


DEFINITIONS = os.path.join(REPO_ROOT, "src", "erhe", "bfxr", "data", "definitions")
LOCK_TOOLTIP = "Lock/unlock parameter. This prevents it from being changed when you hit Randomize/Mutate. Press L to toggle lock on *all* parameters."
VOLUME_TOOLTIP = "Adjust the volume of the currently selected sound."
GRAPH_TOOLTIP = ("Drag A or B to set its level. Drag the middle to move both. Arrow keys adjust a focused handle; "
                 "Shift makes fine adjustments.")
SLIDER_STEP = 0.01
GRAPH_WIDTH, GRAPH_HEIGHT = 320, 42  # the units of TransitionEditor.js, for a graph of any size
GRAPH_LEFT, GRAPH_RIGHT = 8, 312

# Inputs that only the UI code of the page has: the synth, the panel and the names of the items
HAND_LISTED = {
    "transition editor": lambda definitions: [
        ("Transfxr", "Header" if parameter["name"] == "morph" else "Parameters", [f"{parameter['name']}.{part}" for part in ("start", "end", "both", *parameter["curves"])])
        for parameter in definitions["Transfxr"]["parameters"] if parameter["type"] == "KNOB_TRANSITION"],
    "morph editor": lambda definitions: [("Transfxr", "Header", ["Morph to", "waveTo.choice"])],
    "phrase editor": lambda definitions: [
        ("Jinglr", "Header", ["Seed", "Reseed melody", *[choice["name"] for choice in get_parameter(definitions["Jinglr"], "instrument")["values"]]])],
    "mix editor": lambda definitions: [("Mixr", "Header", ["Synth A", "Synth B", "Regen A", "Regen B", "Regen Both"])],
}


def load_definitions():
    result = {}
    for name, _ in TABS:
        with open(os.path.join(DEFINITIONS, f"{name}.json"), encoding="utf-8") as file:
            result[name] = json.load(file)
    return result


def get_parameter(definition, name):
    return next(parameter for parameter in definition["parameters"] if parameter["name"] == name)


def get_control_names(parameter):
    """The items of the control, as doc/bfxr.md "Script" names them."""
    if parameter["type"] == "RANGE":
        return [f"{parameter['name']}.slider"]
    if parameter["type"] == "BUTTONSELECT":
        return [f"{parameter['name']}.{choice['name']}" for choice in parameter["values"]]
    return []  # HAND_LISTED


class Synth_inputs:
    """The inputs of one synth in a program of its own. The results are kept, since several synths run at the same time."""

    def __init__(self, group, definition, display_name, definitions):
        self.definition = definition
        self.definitions = definitions
        self.name = definition["name"]
        self.shown = [parameter for parameter in definition["parameters"] if parameter["name"] not in definition["hide_params"]]
        self.has_morph = definition["name"] == "Transfxr"
        self.program = group.start(self.name)
        self.results = []
        self.view = self.program.play(click_tab(display_name), {"wait": {"tab": self.name}}, IDLE)

    def check(self, condition, text):
        self.results.append((bool(condition), f"{self.name}: {text}"))

    def check_none(self, problems, text):
        self.check(not problems, text + (f"; not so: {', '.join(problems[:8])}" if problems else ""))

    def params(self):
        return get_tab(self.view)["params"]

    def play(self, *steps):
        self.view = self.program.play(*steps)
        return self.view

    def play_each(self, step_lists):
        """Plays the lists one after the other; returns the view after each."""
        paths = [self.program.group.path(f"{self.name}_view_{self.program.request_count}_{i}.json") for i in range(len(step_lists))]
        if step_lists:
            self.play(*[step for steps, path in zip(step_lists, paths) for step in (*steps, {"view": path})])
        views = []
        for path in paths:
            with open(path, encoding="utf-8") as file:
                views.append(json.load(file))
        return views

    def is_morph_curve(self, parameter):
        return self.has_morph and parameter["name"] == "morph"

    def panel(self, parameter):
        return "Header" if parameter.get("header") or self.is_morph_curve(parameter) else "Parameters"

    def is_there(self, parameter):
        """A slider can hide, and the morph curve is there while a target is chosen."""
        if self.is_morph_curve(parameter):
            return self.params()["waveTo"] != -1
        return parameter["type"] != "RANGE" or parameter["name"] not in get_tab(self.view)["hidden"]

    def click_control(self, parameter, item, across=0.5):
        window = f"Bfxr/{self.panel(parameter)}"
        return [scroll_to(item, window), click(item, window, across=across)]

    def is_enabled(self, parameter):
        """Shown, and not disabled by the synth."""
        tab = get_tab(self.view)
        return parameter["type"] != "RANGE" or parameter["name"] not in tab["hidden"] + tab["disabled"]

    # ---- What there is

    def check_presence(self):
        """The rows of both panels against the definition, for the values the synth has now."""
        tab = get_tab(self.view)
        problems = []
        for panel in ("Header", "Parameters"):
            items = get_items(self.view, panel)
            labels = [item["label"] for item in items]
            here = [parameter for parameter in self.shown if self.panel(parameter) == panel and self.is_there(parameter)]
            tops = []
            for parameter in here:
                name, title = parameter["name"], parameter["display_name"]
                wanted = [f"{name}.lock", *get_control_names(parameter), *([title] if title else [])]
                problems += [f"no {label} in {panel}" for label in wanted if labels.count(label) != 1]
                lock = next((item for item in items if item["label"] == f"{name}.lock"), None)
                if lock is not None:
                    tops.append(lock["rect"][1])
                    if lock["is_disabled"]:
                        problems.append(f"{name}.lock is disabled")
                slider = next((item for item in items if item["label"] == f"{name}.slider"), None)
                if slider is not None and slider["is_disabled"] != (name in tab["disabled"]):
                    problems.append(f"{name}.slider is_disabled")
            if tops != sorted(tops):
                problems.append(f"the order in {panel}")
            known = {label for parameter in here for label in [f"{parameter['name']}.lock", *get_control_names(parameter)]}
            hand_listed = {item for entry in HAND_LISTED.values() for synth, _, names in entry(self.definitions) if synth == self.name for item in names}
            problems += [f"{label} is one too many" for label in labels if re.search(r"\w\.(lock|slider)$", label) and label not in known | hand_listed]
        return problems

    def check_all_there(self):
        self.check_none(self.check_presence(), f"a lock, a name and a control for each of the {len(self.shown)} parameters, in order")
        labels = [item["label"] for item in get_items(self.view, "Templates")]
        self.check(labels == [template["name"] for template in self.definition["templates"]], f"the {len(labels)} buttons for presets and templates")
        volume = [item["label"] for item in get_items(self.view, "Volume")]
        self.check(volume == ["Play on change", "Sound Volume", "masterVolume.slider"], "Play on change and Sound Volume")
        self.check_columns()
        for name, entry in HAND_LISTED.items():
            for synth, panel, wanted in entry(self.definitions):
                if synth != self.name:
                    continue
                items = [item["label"] for item in get_items(self.view, panel)]
                missing = [label for label in wanted if label not in items]
                self.check_none(missing, f"{name}: {', '.join(wanted)}")

    def check_columns(self):
        """The buttons of each choice stand in rows, in order, with the columns of the definition."""
        problems = []
        choices = [parameter for parameter in self.shown if parameter["type"] == "BUTTONSELECT"]
        for parameter in choices:
            items = {item["label"]: item["rect"] for item in get_items(self.view, self.panel(parameter))}
            rects = [items[label] for label in get_control_names(parameter)]
            tops = sorted({rect[1] for rect in rects})
            rows = [[rect for rect in rects if rect[1] == top] for top in tops]
            columns = parameter["columns"]
            counts = [min(columns, len(rects) - first) for first in range(0, len(rects), columns)]
            in_order = [rect for row in rows for rect in sorted(row)] == rects
            if [len(row) for row in rows] != counts or not in_order:
                problems.append(f"{parameter['name']} has rows of {[len(row) for row in rows]} and not {counts}")
        if choices:
            self.check_none(problems, f"the columns of {', '.join(parameter['name'] for parameter in choices)}")

    def check_tooltips(self):
        # A name is a text, which ImGui does not scroll to; its lock is beside it
        texts = [("Templates", template["name"], template["tooltip"], template["name"]) for template in self.definition["templates"]]
        first = next((parameter for parameter in self.shown if self.is_enabled(parameter)), None)
        for parameter in self.shown:
            if not self.is_there(parameter):
                continue
            texts.append((self.panel(parameter), parameter["display_name"], parameter["tooltip"], f"{parameter['name']}.lock"))
            if parameter["type"] == "BUTTONSELECT":
                texts += [(self.panel(parameter), f"{parameter['name']}.{choice['name']}", choice["tooltip"], f"{parameter['name']}.{choice['name']}") for choice in parameter["values"]]
            if parameter["type"] == "KNOB_TRANSITION":
                texts += [(self.panel(parameter), f"{parameter['name']}.{part}", text, f"{parameter['name']}.{part}")
                          for part, text in (("both", GRAPH_TOOLTIP), *((curve, curve) for curve in parameter["curves"]))]
        slider = next((parameter for parameter in self.shown if parameter["type"] == "RANGE" and self.is_enabled(parameter)), None)
        if slider:
            texts.append((self.panel(slider), f"{slider['name']}.slider", slider["tooltip"], f"{slider['name']}.slider"))
        if first:
            texts.append((self.panel(first), f"{first['name']}.lock", LOCK_TOOLTIP, f"{first['name']}.lock"))
        texts += [("Volume", "Sound Volume", VOLUME_TOOLTIP, "masterVolume.slider"),
                  ("Volume", "Play on change", "Whether the sound should play whenever a parameter is changed.", "Play on change")]
        texts = [entry for entry in texts if entry[1] and entry[2]]
        for panel, item, text, neighbour in texts:
            window = f"Bfxr/{panel}"
            self.play(scroll_to(neighbour, window), hover(item, window), {"wait": {"item": text}, "timeout_s": 5})
        if self.has_morph:
            self.play(click("waveTo.choice", "Bfxr/Header"))
            for choice in get_parameter(self.definition, "waveTo")["values"]:
                self.play({"hover": {"item": f"waveTo.{choice['name']}"}}, {"wait": {"item": choice["tooltip"]}, "timeout_s": 5})
                texts.append(choice)
            self.play({"key": "escape"})
        self.check(True, f"{len(texts)} tooltips")

    # ---- What it does

    def check_options(self):
        """Turns both options off and leaves them so."""
        self.check(get_tab(self.view)["create_new_sound"] and get_tab(self.view)["play_on_change"], "the options are on at the start")
        self.play(click("Create new sound", "Bfxr"), click("Play on change", "Bfxr/Volume"))
        boxes = {item["label"]: item.get("is_checked") for item in self.view["items"] if item["label"] in ("Create new sound", "Play on change")}
        tab = get_tab(self.view)
        self.check(not tab["create_new_sound"] and not tab["play_on_change"] and boxes == {"Create new sound": False, "Play on change": False}, "a click turns each off")

    def drive_choices(self):
        """Each choice of each selector; the sliders that a choice shows or enables are used while it is on."""
        volume = get_parameter(self.definition, "masterVolume")
        driven = set()
        problems = self.drive_slider(volume, "Bfxr/Volume")
        self.drive_sliders(driven, problems)
        for parameter in self.shown:
            if parameter["type"] != "BUTTONSELECT":
                continue
            names = [choice["name"] for choice in parameter["values"]]
            for choice in [*parameter["values"][1:], *parameter["values"]]:
                self.play(*self.click_control(parameter, f"{parameter['name']}.{choice['name']}"))
                items = {item["label"]: item for item in get_items(self.view, self.panel(parameter))}
                checked = [name for name in names if items[f"{parameter['name']}.{name}"].get("is_checked")]
                if self.params()[parameter["name"]] != choice["value"] or checked != [choice["name"]]:
                    problems.append(f"{parameter['name']}.{choice['name']} gives {self.params()[parameter['name']]}")
                problems += self.check_presence()
                self.drive_sliders(driven, problems)
        ranges = [parameter["name"] for parameter in self.shown if parameter["type"] == "RANGE"]
        problems += [f"{name} was never enabled" for name in ranges if name not in driven]
        self.check_none(problems, f"every choice, and {len(driven) + 1} sliders at the maximum, a middle value and the minimum")

    def drive_sliders(self, driven, problems):
        while True:
            parameter = next((entry for entry in self.shown if entry["type"] == "RANGE" and entry["name"] not in driven and self.is_enabled(entry)), None)
            if parameter is None:
                return
            driven.add(parameter["name"])
            problems += self.drive_slider(parameter, f"Bfxr/{self.panel(parameter)}")

    def drive_slider(self, parameter, window):
        name, low, high = parameter["name"], parameter["min"], parameter["max"]
        item = f"{name}.slider"
        views = self.play_each([[scroll_to(item, window), click(item, window, across=across)] for across in (0.999, 0.37, 0.001)])
        values = [get_tab(view)["params"][name] for view in views]
        problems = []
        if values[0] != high or values[2] != low:
            problems.append(f"{name} goes from {values[2]} to {values[0]}")
        # A step of the page: two decimals, or a tick that is closer than half a step
        ticks = [low + (high - low) * i / 10 for i in range(11)]
        is_whole = values[1] == round(values[1])  # some synths round
        is_step = abs(values[1] * 100 - round(values[1] * 100)) < 1e-9 or any(abs(values[1] - tick) < 1e-12 for tick in ticks)
        rect = next(entry["rect"] for entry in views[1]["items"] if entry["label"] == item)
        width = rect[2] - rect[0]
        reach = max(1.5 * (high - low) / width, SLIDER_STEP) + (0.5 if is_whole else 0)
        if not is_step or abs(values[1] - (low + (high - low) * (0.37 * width - 2.5) / (width - 5))) > reach:
            problems.append(f"{name} at 0.37 of its width gives {values[1]}")
        return problems

    def choose_target(self, name):
        """The morph target of Transfxr."""
        self.play(click("waveTo.choice", "Bfxr/Header"), click(f"waveTo.{name}"))

    def drive_morph(self):
        """Every morph target; leaves one on, so that the curve is there."""
        choices = get_parameter(self.definition, "waveTo")["values"]
        problems = []
        for choice in [*choices, choices[1]]:
            if self.params()["waveTo"] != choice["value"]:
                self.choose_target(choice["name"])
            if self.params()["waveTo"] != choice["value"]:
                problems.append(f"{choice['name']} gives {self.params()['waveTo']}")
            problems += self.check_presence()
            problems += [item["label"] for item in self.view["items"] if choice["value"] == -1 and item["label"].startswith("morph.")]
        self.check_none(problems, f"every one of the {len(choices)} morph targets, and the curve only with one")

    def drive_transitions(self):
        """Each handle, the middle and each curve of each transition; the group transition has the exact values."""
        transitions = [parameter for parameter in self.shown if parameter["type"] == "KNOB_TRANSITION"]
        problems = []
        for parameter in transitions:
            name, window = parameter["name"], f"Bfxr/{self.panel(parameter)}"
            graph = f"{name}.both"
            for curve in [*parameter["curves"][1:], parameter["curves"][0]]:
                self.play(*self.click_control(parameter, f"{name}.{curve}"))
                if self.params()[name]["curve"] != curve:
                    problems.append(f"{name}.{curve} gives {self.params()[name]['curve']}")
            for x, side, other in ((GRAPH_LEFT, "start", "end"), (GRAPH_RIGHT, "end", "start")):
                before = self.params()[name][other]
                self.play(scroll_to(graph, window), *drag_graph(graph, window, (x, 21), (x, 13)))
                if abs(self.params()[name][side] - 23 / 30) > 0.05 or self.params()[name][other] != before:
                    problems.append(f"{name}.{side} gives {self.params()[name]}")
            before = self.params()[name]
            self.play(*drag_graph(graph, window, (160, 21), (160, 30)))
            after = self.params()[name]
            if any(abs(after[side] - before[side] + 0.3) > 0.05 for side in ("start", "end")):
                problems.append(f"{name}.both gives {after}")
        if transitions:
            self.check_none(problems, f"both handles, the middle and every curve of {len(transitions)} transitions")

    def check_locks(self):
        names = [parameter["name"] for parameter in self.shown if self.is_there(parameter)]
        locks = [self.click_control(get_parameter(self.definition, name), f"{name}.lock") for name in names]
        permanent = set(self.definition["permalocked"])
        everything = {parameter["name"] for parameter in self.definition["parameters"]}
        self.check(set(get_tab(self.view)["locked"]) == permanent, "only the permanent locks are on at the start")
        self.play(*[step for steps in locks for step in steps])
        checked = {item["label"].removesuffix(".lock") for item in self.view["items"] if item["label"].endswith(".lock") and item["is_visible"] and item.get("is_checked")}
        visible = {item["label"].removesuffix(".lock") for item in self.view["items"] if item["label"].endswith(".lock") and item["is_visible"]}
        self.check(set(get_tab(self.view)["locked"]) == permanent | set(names) and checked == visible, "a click on each lock turns it on")
        self.play({"key": "l"})
        self.check(set(get_tab(self.view)["locked"]) == permanent, "the key L turns all off, except the permanent ones")
        self.play({"key": "l"})
        self.check(set(get_tab(self.view)["locked"]) == everything, "the key L turns all on, those without a button too")
        before = self.params()
        self.play({"key": "r"}, IDLE)
        # Jinglr makes a new phrase, instrument and seeds all the same, as on the page
        self.check(all(self.params()[parameter["name"]] == before[parameter["name"]] for parameter in self.shown), "Randomize leaves what is locked")
        self.play(*[step for steps in locks for step in steps])
        self.play({"key": "l"}, {"key": "l"})
        self.check(set(get_tab(self.view)["locked"]) == permanent, "a click on each lock turns it off")
        self.play({"key": "r"}, IDLE)
        changed = {name for name, value in self.params().items() if value != before[name]}
        self.check(changed and not changed & permanent, f"the key R changes {len(changed)} parameters")
        before = self.params()
        self.play({"key": "m"}, IDLE)
        self.check(self.params() != before, "the key M changes the sound")

    def check_templates(self):
        templates = self.definition["templates"]
        names = [template["name"] for template in templates]
        self.check(len(get_tab(self.view)["sounds"]) == 1, "without Create new sound the selected sound changes")
        first = get_tab(self.view)["sounds"][0]["name"]
        self.play(click("Create new sound", "Bfxr"))
        views = self.play_each([[scroll_to(name, "Bfxr/Templates"), click(name, "Bfxr/Templates")] for name in names])
        problems = []
        previous = first
        for template, view, count in zip(templates, views, range(2, len(templates) + 2)):
            tab = get_tab(view)
            wanted = previous if template["generator"] == "mutate_params" else template["file_name"]
            name = tab["sounds"][-1]["name"]
            is_named = name.rstrip("0123456789") == re.sub(r"[^a-zA-Z0-9_-]", "", wanted).rstrip("0123456789")
            if len(tab["sounds"]) != count or tab["selected_index"] != count - 1 or not is_named:
                problems.append(f"{template['name']} gives {name}")
            previous = name
        self.check_none(problems, f"each of the {len(names)} buttons makes a sound")
        self.view = views[-1]

    def drive_editor(self):
        """Every item of an editor of HAND_LISTED that this synth has; check_editors() looks at them closely."""
        if self.name == "Jinglr":
            instruments = get_parameter(self.definition, "instrument")["values"]
            problems = []
            for choice in [*instruments[1:], *instruments]:
                before = self.params()
                self.play(*editor_click(choice["name"]), IDLE)
                if self.params()["instrument"] != choice["value"] or self.params()["instrumentSeed"] == before["instrumentSeed"]:
                    problems.append(choice["name"])
            self.check_none(problems, f"each of the {len(instruments)} instrument buttons")
            before = self.params()
            self.play(*editor_click("Reseed melody"), IDLE)
            self.check(self.params()["seed"] != before["seed"], "Reseed melody")
            self.play(*type_code(self.program.group, "0123456789"), IDLE)
            self.check((round(self.params()["seed"] * 99999), self.params()["instrumentSeed"]) == (1234, 56789), "the field Seed")
        if self.name == "Mixr":
            problems = []
            for slot, letter in enumerate("AB"):
                for name in MIX_SYNTHS:
                    self.play(*choose(letter, name), IDLE)
                    if get_sources(self.view)[slot]["synth"] != name:
                        problems.append(f"Synth {letter}.{name}")
            self.check_none(problems, f"each of the {len(MIX_SYNTHS)} synths in Synth A and Synth B")
            for item, changed in (("Regen A", [True, False]), ("Regen B", [False, True]), ("Regen Both", [True, True])):
                before = get_sources(self.view)
                self.play(*editor_click(item), IDLE)
                after = get_sources(self.view)
                self.check([a != b for a, b in zip(before, after)] == changed, item)

    def run(self):
        try:
            if self.has_morph and self.params()["waveTo"] == -1:
                self.choose_target("Triangle")
            self.check_all_there()
            self.check_tooltips()
            self.check_options()
            self.drive_choices()
            if self.has_morph:
                self.drive_morph()
            self.drive_transitions()
            self.check_locks()
            self.check_templates()
            self.drive_editor()
            self.check(self.program.quit() == 0, "the exit code is 0 after quit")
        except (RuntimeError, KeyError, StopIteration, subprocess.TimeoutExpired) as error:
            self.check(False, f"{type(error).__name__}: {error}")
        return self.results


def check_default_ticks(program):
    """The marked tick of each enabled slider, from a screenshot: the one closest to the default."""
    from PIL import Image
    view = program.play({"hover": {"item": "Bfxr", "window": "Bfxr/Tabs"}}, IDLE)
    image = Image.open(program.screenshot("default_ticks")).convert("RGB")
    items = {item["label"]: item for item in view["items"] if item["is_visible"] and not item["is_disabled"]}
    problems, places = [], set()
    for parameter in load_definitions()["Bfxr"]["parameters"]:
        item = items.get(f"{parameter['name']}.slider")
        if item is None:
            continue
        left, top, right, bottom = item["rect"]
        panel = get_panels(view)[item["window"].removeprefix("Bfxr/")]
        if not is_inside(item["rect"], panel):
            continue
        # The lowest row of the slider: the handle does not reach it, and only the marked tick is yellow
        colors = [(x, image.getpixel((x, math.ceil(bottom) - 1))) for x in range(math.ceil(left), math.floor(right))]
        marked = [x for x, (red, green, blue) in colors if red > blue + 60 and green > blue + 40]
        low, high = parameter["min"], parameter["max"]
        place = min(range(11), key=lambda i: abs(low + (high - low) * i / 10 - parameter["default"]))
        wanted = left + 2.5 + place / 10 * (right - left - 5)
        places.add(place)
        if not marked or marked[-1] - marked[0] != len(marked) - 1 or len(marked) > 4 or abs((marked[0] + marked[-1]) / 2 - wanted) > 1.5:
            problems.append(f"{parameter['name']} has {marked}, not {wanted:.1f}")
    check(len(places) >= 4 and not problems, f"the tick closest to the default is marked, at the places {sorted(places)}{'; not so: ' if problems else ''}{'; '.join(problems)}")


def check_disabled_slider(program):
    """A press on a slider that the synth disables; the pointer gets there from the lock beside it, which is enabled."""
    window, lock, slider = "Bfxr/Parameters", "squareDuty.lock", "squareDuty.slider"

    def press_slider(choice):
        view = program.play(click(f"waveType.{choice}", "Bfxr/Header"), scroll_to(slider, window), IDLE)
        rects = {item["label"]: item["rect"] for item in get_items(view, "Parameters")}
        beside, rect = rects[lock], rects[slider]
        at = [(rect[0] + 0.7 * (rect[2] - rect[0]) - beside[0]) / (beside[2] - beside[0]), (0.5 * (rect[1] + rect[3]) - beside[1]) / (beside[3] - beside[1])]
        after = program.play({"hover": {"item": lock, "window": window, "at": at}}, hold_mouse(True), hold_mouse(False), IDLE)
        return view, after

    before, after = press_slider("Triangle")
    check("squareDuty" in get_tab(before)["disabled"] and get_tab(after) == get_tab(before) and after["play_count"] == before["play_count"], "a click on a disabled slider does nothing")
    before, after = press_slider("Square")
    check(get_tab(after)["params"]["squareDuty"] > 0.6 and after["play_count"] == before["play_count"] + 1, "the same click on it when it is enabled sets the value")


def check_slider_gestures(group):
    """What a slider does with the mouse and the keyboard, and when it makes a sound."""
    program = group.start("gestures")
    name, item, window = "sustainTime", "sustainTime.slider", "Bfxr/Parameters"
    count = 0

    def play(*steps, sounds):
        nonlocal count
        count += sounds
        view = program.play(*steps, IDLE)
        check(view["play_count"] == count, f"{sounds} sound(s) of {json.dumps(steps[-1])}")
        return get_tab(view)["params"][name], view

    value, view = play(IDLE, click(item, window, across=0.5), sounds=1)
    check(value == 0.5 and get_tab(view)["sounds"][0]["is_modified"], f"a click on the track sets the value: {value}")
    value, _ = play({"drag_item": {"item": item, "window": window, "by": 150}}, sounds=1)
    check(0.7 < value < 0.8, f"a drag sets the value and makes one sound at its end: {value}")
    before = value
    value, _ = play({"key": "right"}, sounds=1)
    check(abs(value - before - SLIDER_STEP) < 1e-9, f"the right arrow key adds a step: {value}")
    value, _ = play({"key": "up"}, IDLE, {"key": "left"}, IDLE, {"key": "down"}, IDLE, {"key": "down"}, sounds=4)
    check(abs(value - before + SLIDER_STEP) < 1e-9, f"up adds, left and down subtract: {value}")
    _, view = play(click(item, window, across=0.5), sounds=1)
    before = get_tab(view)["params"]
    # After a click the first Tab only shows where the focus is
    _, view = play({"key": "tab"}, {"key": "tab"}, {"key": "tab"}, {"key": "right"}, sounds=1)
    after = get_tab(view)["params"]
    changed = [other for other in after if after[other] != before[other]]
    check(changed == ["sustainPunch"], f"Tab goes on to the lock and the slider of the next row, which then takes the arrow keys: {changed}")
    value, _ = play({"enter": {"item": item, "window": window, "text": "0.25"}}, sounds=1)
    check(value == 0.25, f"a click with Ctrl takes a typed value: {value}")
    value, _ = play({"enter": {"item": item, "window": window, "text": "7"}}, sounds=1)
    check(value == 1, f"a typed value stays in the range: {value}")
    view = program.play(*[{"key": "l"}, click("Play on change", "Bfxr/Volume"), click(item, window, across=0.3)], IDLE)
    check(view["play_count"] == count and get_tab(view)["is_sound_current"] and get_tab(view)["params"][name] != 1,
          "without Play on change an edit makes the sound and does not play it, and a lock does not stop an edit")
    # The ticks of a range from 0 to 0.99 are no whole steps. Only a square wave has a duty.
    slider = "squareDuty.slider"
    view = program.play(click("waveType.Square", "Bfxr/Header"), scroll_to(slider, window), click(slider, window, across=0.1), IDLE)
    value = get_tab(view)["params"]["squareDuty"]
    check(abs(value - 0.099) < 1e-12, f"a tick catches a value near it: {value}")
    before = get_tab(view)
    view = start_typing(program, group, selected_name(view) + "*", "typed")
    check(sounds_item(view, "Name") is not None, "the name of the sound is being typed")
    view = program.play({"key": "l"}, {"key": "r"}, {"key": "m"}, IDLE)
    after = get_tab(view)
    check((after["locked"], after["params"], len(after["sounds"])) == (before["locked"], before["params"], len(before["sounds"])), "the keys L, R and M do nothing there")
    check(program.quit() == 0, "the exit code is 0 after quit")
    rounded = group.start("rounded")
    slider = "syllables.slider"
    view = rounded.play(click_tab("Bird"), IDLE, click(slider, window, across=0.4), IDLE)
    before = get_tab(view)["params"]["syllables"]
    view = rounded.play({"key": "right"}, IDLE)
    check(get_tab(view)["params"]["syllables"] == before + 1, "an arrow key gives the next whole number where the synth rounds")
    check(rounded.quit() == 0, "the exit code is 0 after quit")
    looks = group.start("slider_looks")
    check_default_ticks(looks)
    check_disabled_slider(looks)
    check(looks.quit() == 0, "the exit code is 0 after quit")


def check_inputs(group):
    definitions = load_definitions()
    check_slider_gestures(group)
    check_hidden_slider_drag(group)
    with concurrent.futures.ThreadPoolExecutor(max_workers=max(2, min(6, (os.cpu_count() or 2) // 3))) as executor:
        for results in executor.map(lambda tab: Synth_inputs(group, definitions[tab[0]], tab[1], definitions).run(), TABS):
            for condition, text in results:
                check(condition, text)


def sounds_click(label, index=0):
    return click(label, "Bfxr/Sounds", index)


def sound_names(view):
    return [sound["name"] for sound in get_tab(view)["sounds"]]


def selected_name(view):
    tab = get_tab(view)
    return tab["sounds"][tab["selected_index"]]["name"] if tab["selected_index"] >= 0 else None


def sounds_item(view, label):
    return next((item for item in get_items(view, "Sounds") if item["label"] == label), None)


def write_json(path, value):
    with open(path, "w", encoding="utf-8") as file:
        json.dump(value, file)
    return path


def read_json(path):
    with open(path, encoding="utf-8") as file:
        return json.load(file)


def make_collection(group, program, name, sounds, selected_index):
    """A .bcol whose Bfxr sounds are (name, is_modified) pairs; the other tabs are as they are."""
    path = group.path(name)
    if not sound_names(program.play(IDLE)):
        program.play(sounds_click("Duplicate Sfx"))
    program.play({"save_path": path})
    collection = read_json(path)
    record = collection["Bfxr"]
    params = json.loads(record["files"][0][1])
    changed = dict(params, sustainTime=0.25 if params["sustainTime"] != 0.25 else 0.5)
    record["files"] = [[sound, json.dumps(changed if is_modified else params), json.dumps(params)] for sound, is_modified in sounds]
    record["selected_file_index"] = selected_index
    return write_json(path, collection)


def start_typing(program, group, name, text):
    """Opens the name of the selected sound and replaces it, without ending the edit."""
    clipboard = group.path("clipboard.txt")
    with open(clipboard, "w", encoding="utf-8") as file:
        file.write(text)
    return program.play(sounds_click(name), {"load_clipboard": clipboard}, {"paste": {"item": "Name", "window": "Bfxr/Sounds"}})


def enter_name(program, name, text):
    return program.play(sounds_click(name), {"enter": {"item": "Name", "window": "Bfxr/Sounds", "text": text}}, IDLE)


def check_buttons(view, is_modified, text):
    disabled = {label: sounds_item(view, label)["is_disabled"] for label in ("Apply Sfx", "Revert Sfx", "Duplicate Sfx", "Clear All")}
    check(disabled == {"Apply Sfx": not is_modified, "Revert Sfx": not is_modified, "Duplicate Sfx": False, "Clear All": False},
          f"{text}: Apply and Revert are {'enabled' if is_modified else 'disabled'}")


def check_duplicate_and_rename(group, program):
    view = program.play(IDLE)
    first = selected_name(view)
    count = view["play_count"]
    check_buttons(view, False, "a new sound")
    view = program.play(sounds_click("Duplicate Sfx"), IDLE)
    second = selected_name(view)
    check(len(sound_names(view)) == 2 and get_tab(view)["selected_index"] == 1 and second != first and view["play_count"] == count,
          f"Duplicate adds {second} after {first}, selects it and plays nothing")
    view = program.play(sounds_click(second))
    check(sounds_item(view, "Name") is not None, "a click on the selected sound opens its name")
    program.play({"key": "escape"})
    view = enter_name(program, second, "my new sound!")
    check(sound_names(view) == [first, "mynewsound"] and sounds_item(view, "Name") is None, "Enter gives the name, without what a name can not have")
    view = enter_name(program, "mynewsound", first.upper())
    check(sound_names(view)[1] == first.upper(), "a name that differs in case is free")
    view = enter_name(program, first.upper(), first)
    taken = sound_names(view)[1]
    check(taken != first and taken.startswith(first.rstrip("0123456789")), f"a taken name gets a number: {taken}")
    start_typing(program, group, taken, "dropped")
    view = program.play({"key": "escape"})
    check(sound_names(view) == [first, taken] and sounds_item(view, "Name") is None, "Escape keeps the old name")
    start_typing(program, group, taken, "above")
    view = program.play(sounds_click(first), IDLE)
    check(sound_names(view) == [first, "above"] and selected_name(view) == first, "a click on a sound above gives the name and selects")
    start_typing(program, group, first, "below")
    view = program.play(sounds_click("above"), IDLE)
    check(sound_names(view) == ["below", "above"] and selected_name(view) == "above", "a click on a sound below gives the name and selects")
    start_typing(program, group, "above", "leaving")
    view = program.play(click_tab("Bird"), {"wait": {"tab": "Birdr"}}, IDLE, click_tab("Bfxr"), {"wait": {"tab": "Bfxr"}}, IDLE)
    check(sound_names(view) == ["below", "leaving"] and sounds_item(view, "Name") is None, "a click on a tab gives the name")
    start_typing(program, group, "leaving", "gone")
    view = program.play(sounds_click("Delete", 0), IDLE)
    check(sound_names(view) == ["gone"], "a click on a delete button gives the name and deletes")


def check_apply_revert(group, program):
    path = make_collection(group, program, "modified.bcol", [("plain", False), ("changed", True), ("other", False)], 0)
    saved = json.loads(read_json(path)["Bfxr"]["files"][1][2])
    view = program.play({"open_path": path}, IDLE)
    check([sound["is_modified"] for sound in get_tab(view)["sounds"]] == [False, True, False], "a file with a changed sound marks it")
    check(sounds_item(view, "changed*") is not None and sounds_item(view, "plain") is not None, "the mark is after the name")
    check_buttons(view, False, "an unchanged sound")
    count = view["play_count"]
    view = program.play(sounds_click("changed*"), IDLE, {"wait": {"min_play_count": count + 1, "modified": True}})
    check_buttons(view, True, "a changed sound")
    params = get_tab(view)["params"]
    view = program.play(sounds_click("Apply Sfx"), IDLE, {"wait": {"modified": False}})
    check(get_tab(view)["params"] == params and sounds_item(view, "changed") is not None, "Apply keeps the sound and drops the mark")
    check_buttons(view, False, "after Apply")
    view = program.play({"open_path": path}, IDLE, sounds_click("changed*"), IDLE)
    count = view["play_count"]
    view = program.play(sounds_click("Revert Sfx"), IDLE, {"wait": {"modified": False, "min_play_count": count + 1}})
    check(abs(get_tab(view)["params"]["sustainTime"] - saved["sustainTime"]) < 1e-9, "Revert gives the saved sound and plays it")
    check_buttons(view, False, "after Revert")


def check_delete_and_clear(group, program):
    path = make_collection(group, program, "delete.bcol", [("a", False), ("b", False), ("c", False), ("d", False)], 2)
    view = program.play({"open_path": path}, IDLE)
    count = view["play_count"]
    view = program.play(sounds_click("Delete", 0), IDLE)
    check(sound_names(view) == ["b", "c", "d"] and selected_name(view) == "c" and view["play_count"] == count, "deleting above keeps the selected sound")
    view = program.play(sounds_click("Delete", 2), IDLE)
    check(sound_names(view) == ["b", "c"] and selected_name(view) == "c", "deleting below keeps it too")
    view = program.play(sounds_click("Delete", 1), IDLE, {"wait": {"min_play_count": count + 1}})
    check(sound_names(view) == ["b"] and selected_name(view) == "b", "deleting the selected sound selects and plays the one before it")
    view = program.play(sounds_click("Delete", 0), IDLE, {"wait": {"sound_count": 0, "selected_sound": None}})
    check_buttons(view, False, "no sound")
    view = program.play(sounds_click("Duplicate Sfx"), sounds_click("Duplicate Sfx"), sounds_click("Duplicate Sfx"), IDLE)
    names = sound_names(view)
    check(len(names) == 3 and names[0] == "Sfx" and len(set(names)) == 3, f"Duplicate without a sound makes one: {', '.join(names)}")
    for text, answer in (("Cancel", click("Cancel", "Clear All")), ("Escape", {"key": "escape"})):
        view = program.play(sounds_click("Clear All"))
        check(any(item["label"] == "OK" for item in view["items"]) and len(sound_names(view)) == 3, "Clear All asks first")
        view = program.play(answer)
        check(sound_names(view) == names and not any(item["label"] == "OK" for item in view["items"]), f"{text} keeps the sounds")
    program.play(sounds_click("Clear All"))
    program.screenshot("clear_all")
    for text, answer in (("OK", click("OK", "Clear All")), ("Enter", {"key": "enter"})):
        view = program.play(answer, IDLE)
        check(sound_names(view) == [] and get_tab(view)["selected_index"] == -1, f"{text} deletes the sounds of the tab")
        if text == "OK":
            program.play(sounds_click("Duplicate Sfx"), sounds_click("Clear All"))
    check(all(len(tab["sounds"]) == 1 for tab in view["tabs"][1:]), "the other tabs keep theirs")


def check_rows_in_view(view, text):
    panel = get_panels(view)["Sounds"]
    deletes = [item for item in get_items(view, "Sounds") if item["label"] == "Delete" and item["is_visible"]]
    check(len(deletes) > 0 and all(panel[0] <= item["rect"][0] and item["rect"][2] <= panel[2] for item in deletes), f"{text}: the delete buttons are in the panel")


def check_selected_in_view(view, name, text):
    item = sounds_item(view, name)
    check(item is not None and item["is_visible"] and is_inside(item["rect"], get_panels(view)["Sounds"]), f"{text}: the list shows {name}")


def show_list(group, program, text):
    sounds = [("first", False), ("Changed_sound", True), ("100%s ## done", False), ("a_very_long_name_which_does_not_fit_into_the_narrow_column", True), ("last", False)]
    path = make_collection(group, program, f"list_{text}.bcol", sounds, 0)
    view = program.play({"open_path": path}, IDLE)
    check(sound_names(view) == [name for name, _ in sounds], f"{text}: any text is a name")
    check_rows_in_view(view, text)
    program.screenshot(f"list_{text}")
    view = program.play(sounds_click("first"))
    check(sounds_item(view, "Name") is not None, f"{text}: the name is open")
    program.screenshot(f"rename_{text}")
    program.play({"key": "escape"})


def check_long_list(group, program, text):
    sounds = [(f"sound{i:02}", False) for i in range(60)]
    path = make_collection(group, program, f"long_{text}.bcol", sounds, 45)
    view = program.play({"open_path": path}, IDLE)
    check_selected_in_view(view, "sound45", f"{text}, after opening")
    view = program.play(click_tab("Bird"), {"wait": {"tab": "Birdr"}}, IDLE, click_tab("Bfxr"), {"wait": {"tab": "Bfxr"}}, IDLE)
    check_selected_in_view(view, "sound45", f"{text}, after a change of tab")
    before = sounds_item(view, "sound45")["rect"]
    view = program.play(sounds_click("Delete", 0), IDLE)
    check_selected_in_view(view, "sound45", f"{text}, after a delete")
    check(abs(sounds_item(view, "sound45")["rect"][1] - before[1]) <= before[3] - before[1] + 8, f"{text}: a delete keeps the scroll position")
    view = program.play(sounds_click("Duplicate Sfx"), IDLE)
    check_selected_in_view(view, selected_name(view), f"{text}, after Duplicate")
    program.screenshot(f"long_list_{text}")


def check_files(group):
    program = group.start("files")
    check_duplicate_and_rename(group, program)
    check_apply_revert(group, program)
    check_delete_and_clear(group, program)
    show_list(group, program, "100")
    check_long_list(group, program, "100")
    check(program.quit() == 0, "the exit code is 0 after quit")
    large = group.start("files_large", "--scale", "2")
    show_list(group, large, "200")
    check_long_list(group, large, "200")
    check(large.quit() == 0, "the exit code is 0 after quit")


BAR_COUNT = 200


def compare_waveform(path, view, scale):
    """How far the drawn pixels are from the silhouette: what a bar misses of its width, and what a row has beyond the
    bars around it (the line runs from each bar to the next). Both in pixels, and the number of bars."""
    from PIL import Image
    image = Image.open(path).convert("RGB")
    panel = [round(value) for value in get_panels(view)["Waveform"]]
    padding = round(0.4 * 16 * scale)
    left, top, right, bottom = panel[0] + padding, panel[1] + padding, panel[2] - padding, panel[3] - padding
    background = image.getpixel((panel[0] + 2, panel[1] + 2))
    silhouette = view["silhouette"]
    bar_height = (bottom - top) / BAR_COUNT
    center, half_width = (left + right) / 2, (right - left) / 2
    bars = [(center + silhouette[2 * bar + 1] * half_width, center + silhouette[2 * bar] * half_width, bottom - (bar + 0.5) * bar_height)
            for bar in range(min(len(silhouette) // 2, BAR_COUNT))]
    rows = {y: [x for x in range(left, right) if sum(abs(a - b) for a, b in zip(image.getpixel((x, y)), background)) > 24] for y in range(top, bottom)}
    missing, beyond = 0, 0
    for x0, x1, y in bars:
        drawn = rows.get(int(y), [])
        missing = max(missing, right - left if not drawn else max(drawn[0] - max(x0, left), min(x1, right) - (drawn[-1] + 1), 0))
    reach = max(1.0, bar_height) + bar_height + 1
    for y, drawn in rows.items():
        near = [bar for bar in bars if abs(bar[2] - (y + 0.5)) <= reach]
        if drawn and near:
            beyond = max(beyond, min(bar[0] for bar in near) - drawn[0], drawn[-1] + 1 - max(bar[1] for bar in near))
        elif drawn:
            beyond = right - left
    return missing, beyond, len(bars)


def check_waveform(group):
    for scale in (1, 2):
        program = group.start(f"waveform_{scale}", "--scale", str(scale))
        source = group.path(f"source_{scale}.bfxr")
        program.play(IDLE, {"save_path": source})
        sound = read_json(source)
        counts = {}
        for name, times in (("short", (0.0, 0.05, 0.1)), ("long", (0.5, 0.9, 1.0))):
            params = dict(sound["params"], **dict(zip(("attackTime", "sustainTime", "decayTime"), times)))
            path = write_json(group.path(f"{name}_{scale}.bfxr"), dict(sound, file_name=name, params=params))
            view = program.play({"open_path": path})
            if view["is_rendering"]:
                sign = any(item["label"] == "Rendering..." for item in get_items(view, "Waveform"))
                print(f"     {name}: seen while rendering, the sign is {'shown' if sign else 'not shown'}")
            view = program.play(IDLE)
            check(not any(item["label"] == "Rendering..." for item in get_items(view, "Waveform")), f"{name}: no sign after the render")
            screenshot = program.screenshot(f"waveform_{name}_{100 * scale}")
            missing, beyond, bar_count = compare_waveform(screenshot, view, scale)
            counts[name] = get_tab(view)["sample_count"]
            check(bar_count > 0 and missing <= 2 and beyond <= 2,
                  f"{name}, {100 * scale} percent: the {bar_count} bars of the silhouette are drawn, {missing:.1f} pixels missing, {beyond:.1f} beyond")
        check(counts["long"] > 5 * counts["short"], f"the sounds are short and long: {counts['short']} and {counts['long']} samples")
        check(program.quit() == 0, "the exit code is 0 after quit")


# Transfxr_DSP.curves
CURVES = {
    "Linear": lambda t: t,
    "Ease In": lambda t: t * t,
    "Ease Out": lambda t: 1 - (1 - t) * (1 - t),
    "Smooth": lambda t: t * t * (3 - 2 * t),
    "Triangle": lambda t: 1 - abs(2 * t - 1),
    "Pulse": lambda t: (1 - math.cos(2 * math.pi * t)) / 2,
    "Bounce": lambda t: (7.5625 * t * t if t < 1 / 2.75 else 7.5625 * (t - 1.5 / 2.75) ** 2 + 0.75 if t < 2 / 2.75 else
                         7.5625 * (t - 2.25 / 2.75) ** 2 + 0.9375 if t < 2.5 / 2.75 else 7.5625 * (t - 2.625 / 2.75) ** 2 + 0.984375),
    "Steps": lambda t: min(1, math.floor(t * 5) / 4),
}


def js_round(x):
    return math.floor(x + 0.5)


def format_transition_value(name, value):
    """That of js/synths/Transfxr.js."""
    if name == "pitch":
        return f"{js_round(40 * 2 ** (value * 7))} Hz"
    if name == "tone":
        hz = 100 * 160 ** value
        return f"{js_round(hz)} Hz" if hz < 1000 else f"{hz / 1000:.1f} kHz"
    return f"{js_round(value * 100)}%"


def is_close(value, wanted):
    """Equal but for the last bits."""
    return abs(value - wanted) < 1e-12


class Transition_gestures:
    """One transition of Transfxr, and what js/TransitionEditor.js makes of a place of the mouse."""

    def __init__(self, program, name, panel):
        self.program = program
        self.name = name
        self.panel = panel
        self.window = f"Bfxr/{panel}"
        self.graph = f"{name}.both"
        self.view = program.play(IDLE, scroll_to(self.graph, self.window))
        self.play_count = self.view["play_count"]

    def value(self):
        return get_tab(self.view)["params"][self.name]

    def item(self, part):
        return next(item for item in get_items(self.view, self.panel) if item["label"] == f"{self.name}.{part}")

    def play(self, *steps):
        self.view = self.program.play(*steps, IDLE)
        return self.value()

    def take_sounds(self):
        count = self.view["play_count"] - self.play_count
        self.play_count += count
        return count

    def pointer(self, point):
        """The place in the units of the page: the pointer has whole pixels."""
        left, top, right, bottom = self.item("both")["rect"]
        x, y = math.floor(left + point[0] / GRAPH_WIDTH * (right - left)), math.floor(top + point[1] / GRAPH_HEIGHT * (bottom - top))
        return (x - left) / (right - left) * GRAPH_WIDTH, (y - top) / (bottom - top) * GRAPH_HEIGHT

    def level(self, point):
        return max(0, min(1, (36 - self.pointer(point)[1]) / 30))

    def point(self, point):
        return point_graph(self.graph, self.window, point)

    def read_texts(self):
        """What the line over the graph says."""
        left, top = self.item("both")["rect"][:2]
        line = [item for item in get_items(self.view, self.panel) if item["rect"][0] >= left and top - 1.5 * (item["rect"][3] - item["rect"][1]) < item["rect"][1] < top
                and "." not in item["label"].replace(".", "", 1 if "kHz" in item["label"] else 0)]
        return [item["label"] for item in sorted(line, key=lambda item: item["rect"][0])]

    def has_readouts(self):
        value = self.value()
        return self.read_texts() == ["A", format_transition_value(self.name, value["start"]), "B", format_transition_value(self.name, value["end"])]

    def has_handles(self):
        """Each handle is at its value, B at the time at which the curve reaches it."""
        value = self.value()
        left, top, right, bottom = self.item("both")["rect"]
        end_x = 160 if value["curve"] in ("Triangle", "Pulse") else GRAPH_RIGHT
        for part, x, level in (("start", GRAPH_LEFT, value["start"]), ("end", end_x, value["end"])):
            rect = self.item(part)["rect"]
            center = (left + x / GRAPH_WIDTH * (right - left), top + (36 - 30 * level) / GRAPH_HEIGHT * (bottom - top))
            if abs((rect[0] + rect[2]) / 2 - center[0]) > 0.01 or abs((rect[1] + rect[3]) / 2 - center[1]) > 0.01:
                return False
        return True


def open_transition(group, program, name, value, **params):
    """Opens a sound in which the transition has this value (start, end, curve)."""
    path = group.path(f"{name}.bfxr")
    program.play(IDLE, {"save_path": path})
    sound = read_json(path)
    sound["params"].update({name: dict(zip(("start", "end", "curve"), value))}, **params)
    program.play({"open_path": write_json(path, sound)}, IDLE)


def check_transition_drags(gestures, text):
    """Each handle and the middle: live values and readouts, one sound at the release."""
    for part, other, x in (("start", "end", GRAPH_LEFT), ("end", "start", GRAPH_RIGHT)):
        kept = gestures.value()[other]
        gestures.take_sounds()
        points = [(x, 30.5), (160, 14.5), (x, -30), (x, 80), (x, 24.5)]  # it stays the handle wherever the pointer goes, and in the range
        steps = [[gestures.point(points[0]), hold_mouse(True)], *[[gestures.point(point)] for point in points[1:]]]
        problems = []
        for point, step in zip(points, steps):
            value = gestures.play(*step)
            if not is_close(value[part], gestures.level(point)) or value[other] != kept or not gestures.has_readouts() or not gestures.has_handles():
                problems.append(f"{point} gives {value} {gestures.read_texts()}")
        check(not problems, f"{text}: {part} follows the pointer, with its readout, before the release{'; not so: ' if problems else ''}{'; '.join(problems)}")
        check(gestures.take_sounds() == 0 and not get_tab(gestures.view)["is_sound_current"], f"{text}: {part} makes no sound while it is held")
        before = gestures.value()
        value = gestures.play(hold_mouse(False))
        check(value == before and gestures.take_sounds() == 1 and get_tab(gestures.view)["is_sound_current"], f"{text}: {part} makes one sound at the release")
        gestures.play(gestures.point((x, 6)))
        check(gestures.value() == before and gestures.take_sounds() == 0, f"{text}: {part} does not follow after it")

    # The middle keeps the interval and stops when one end is at a limit
    before = gestures.value()
    start = (170, 20.5)
    gestures.play(gestures.point(start), hold_mouse(True))
    problems = [] if gestures.value() == before else ["the press"]
    for point in ((170, 17.5), (8, 25.5), (170, -40), (170, 90), (170, 18.5)):
        value = gestures.play(gestures.point(point))
        amount = (gestures.pointer(start)[1] - gestures.pointer(point)[1]) / 30
        low, high = min(before["start"], before["end"]), max(before["start"], before["end"])
        delta = max(-low, min(1 - high, amount))
        if not is_close(value["start"], before["start"] + delta) or not is_close(value["end"], before["end"] + delta) or not gestures.has_readouts() or not gestures.has_handles():
            problems.append(f"{point} gives {value}")
    check(not problems, f"{text}: the middle moves both, as far as both can go{'; not so: ' if problems else ''}{'; '.join(problems)}")
    check(gestures.take_sounds() == 0, f"{text}: the middle makes no sound while it is held")
    gestures.play(hold_mouse(False))
    check(gestures.take_sounds() == 1, f"{text}: the middle makes one sound at the release")


def check_transition_places(group, program):
    """Which part a press takes, and a press that changes nothing."""
    problems = []
    for curve, cases in (("Smooth", (((79, 21), "start"), ((81, 21), "both"), ((239, 21), "both"), ((241, 21), "end"), ((16, 18), "start"), ((160, 12), "both"))),
                         ("Triangle", (((160, 12), "end"), ((172, 12), "end"), ((160, 28), "both"), ((178, 12), "both"), ((300, 21), "end"), ((60, 12), "start")))):
        open_transition(group, program, "pitch", (0.2, 0.8, curve))
        gestures = Transition_gestures(program, "pitch", "Parameters")
        for point, part in cases:
            before = gestures.play()
            value = gestures.play(gestures.point(point), hold_mouse(True))
            wanted = dict(before) if part == "both" else {**before, part: gestures.level(point)}
            moved = gestures.play(gestures.point((point[0], point[1] - 3)))
            is_both = moved["start"] != before["start"] and moved["end"] != before["end"]
            program.play(hold_mouse(False), IDLE)
            open_transition(group, program, "pitch", (0.2, 0.8, curve))
            if any(not is_close(value[side], wanted[side]) for side in ("start", "end")) or is_both != (part == "both"):
                problems.append(f"{curve} {point} takes not {part}: {value}")
    check(not problems, f"a press takes the close handle, or the part of the graph{'; not so: ' if problems else ''}{'; '.join(problems)}")

    gestures = Transition_gestures(program, "pitch", "Parameters")
    before = gestures.value()
    gestures.play(gestures.point((120, 21)), hold_mouse(True), hold_mouse(False), hold_mouse(True), hold_mouse(False))
    check(gestures.value() == before and gestures.take_sounds() == 0, "a click and a double click in the middle do nothing")
    gestures.play(*drag_graph(gestures.graph, gestures.window, (120, 21), (120, 15), (120, 21)))
    check(gestures.value() == before and gestures.take_sounds() == 1, "a drag that comes back makes a sound")

    gestures.play(gestures.point((8, 21)), hold_mouse(True), {"key": "escape"}, {"key": "up"})
    held = gestures.value()
    check(is_close(held["start"], gestures.level((8, 21))) and held["end"] == before["end"], "Escape undoes nothing during a drag")
    value = gestures.play(gestures.point((8, 12)))
    check(is_close(value["start"], gestures.level((8, 12))) and gestures.take_sounds() == 0, "the drag goes on after Escape")
    gestures.play(hold_mouse(False))
    check(gestures.value() == value and gestures.take_sounds() == 1, "its release makes the sound")
    gestures.play({"key": "escape"})
    check(gestures.value() == value and gestures.take_sounds() == 0, "Escape undoes nothing after a drag")


def check_transition_keys(group, program):
    open_transition(group, program, "pitch", (0.2, 0.8, "Smooth"))
    gestures = Transition_gestures(program, "pitch", "Parameters")

    def press_all(part):
        gestures.take_sounds()
        problems = []
        for key, amount in (("up", 0.01), ("down", -0.01), ("shift+up", 0.001), ("shift+down", -0.001), ("shift+down", -0.001), ("home", -1), ("down", -0.01), ("end", 1), ("up", 0.01), ("down", -0.01)):
            before = gestures.value()
            value = gestures.play({"key": key})
            if part == "both":
                delta = max(-min(before["start"], before["end"]), min(1 - max(before["start"], before["end"]), amount))
                wanted = {"start": before["start"] + delta, "end": before["end"] + delta, "curve": before["curve"]}
            else:
                wanted = {**before, part: max(0, min(1, before[part] + amount))}
            sounds = gestures.take_sounds()
            if value != wanted or sounds != 1 or not gestures.has_readouts():
                problems.append(f"{key} gives {value} and {sounds} sounds")
        check(not problems, f"the keys on {part}: up, down, with Shift, Home and End, each with a sound{'; not so: ' if problems else ''}{'; '.join(problems)}")

    gestures.play(gestures.point((120, 21)), hold_mouse(True), hold_mouse(False))
    press_all("both")
    gestures.play(*drag_graph(gestures.graph, gestures.window, (8, 21)))
    press_all("start")
    gestures.play(*drag_graph(gestures.graph, gestures.window, (312, 21)))
    press_all("end")
    # Tab goes from the graph to A and to B. After a click the first Tab only shows where the focus is.
    open_transition(group, program, "pitch", (0.2, 0.8, "Smooth"))
    gestures.play(gestures.point((120, 21)), hold_mouse(True), hold_mouse(False), {"key": "tab"}, {"key": "tab"}, {"key": "up"})
    value = gestures.play({"key": "tab"}, {"key": "up"}, IDLE, {"key": "up"})
    check(value == {"start": 0.2 + 0.01, "end": 0.8 + 0.01 + 0.01, "curve": "Smooth"}, f"Tab goes from the graph to A and to B: {value}")


def compare_curve(path, gestures, scale):
    """How far the drawn line is from the curve, in pixels."""
    from PIL import Image
    image = Image.open(path).convert("L")
    left, top, right, bottom = gestures.item("both")["rect"]
    value, curve = gestures.value(), CURVES[gestures.value()["curve"]]
    distance = 0
    # Not at a jump of Steps, which the page draws as a slope between two of its 160 samples
    for unit in (20, 40, 60, 75, 95, 115, 125, 145, 175, 183, 205, 220, 245, 265, 280, 300):
        x = round(left + unit / GRAPH_WIDTH * (right - left))
        column = [image.getpixel((x, y)) for y in range(math.ceil(top) + 1, math.floor(bottom) - 1)]
        brightest = max(column)
        rows = [math.ceil(top) + 1 + i + 0.5 for i, level in enumerate(column) if level > 0.8 * brightest]
        ys = []
        for step in range(-10, 11):  # a steep curve passes many rows in the width of a line
            t = ((x + 0.5 + step * 0.2 * scale - left) / (right - left) * GRAPH_WIDTH - GRAPH_LEFT) / (GRAPH_RIGHT - GRAPH_LEFT)
            ys.append(top + (36 - 30 * (value["start"] + (value["end"] - value["start"]) * curve(max(0, min(1, t))))) / GRAPH_HEIGHT * (bottom - top))
        distance = max(distance, min(ys) - min(rows), max(rows) - max(ys))
    return distance


def check_transition_curves(group, program, curves, scale):
    open_transition(group, program, "pitch", (0.1, 0.9, curves[0]))
    gestures = Transition_gestures(program, "pitch", "Parameters")
    for curve in [*curves[1:], curves[0], curves[0]]:
        value = gestures.play(click(f"pitch.{curve}", gestures.window), {"hover": {"item": "Transfxr", "window": "Bfxr/Tabs"}})
        chosen = [name for name in curves if gestures.item(name)["is_checked"]]
        check(value == {"start": 0.1, "end": 0.9, "curve": curve} and chosen == [curve] and gestures.take_sounds() == 1 and gestures.has_handles(),
              f"{curve}: a click chooses it, with one sound, also when it is chosen")
        distance = compare_curve(program.screenshot(f"curve_{curve.replace(' ', '_')}_{100 * scale}"), gestures, scale)
        check(distance <= 2 * scale, f"{curve}, {100 * scale} percent: the line is that of the curve, {distance:.1f} pixels off")


def check_morph(group, program, definition):
    choices = get_parameter(definition, "waveTo")["values"]
    open_transition(group, program, "morph", (0.2, 0.8, "Smooth"), waveTo=-1)
    view = program.play(IDLE)
    count = view["play_count"]
    check(not any(item["label"].startswith("morph.") for item in view["items"]), "without a target there is no morph curve")
    problems = []
    for choice in [*choices[1:], choices[0], choices[2]]:
        view = program.play(click("waveTo.choice", "Bfxr/Header"), click(f"waveTo.{choice['name']}"), IDLE)
        count += 1
        has_curve = any(item["label"] == "morph.both" for item in get_items(view, "Header"))
        if get_tab(view)["params"]["waveTo"] != choice["value"] or view["play_count"] != count or has_curve != (choice["value"] != -1):
            problems.append(f"{choice['name']} gives {get_tab(view)['params']['waveTo']} and {view['play_count'] - count + 1} sounds")
            count = view["play_count"]
    check(not problems, f"each morph target is set with one sound, and shows the curve{'; not so: ' if problems else ''}{'; '.join(problems)}")
    before = get_tab(view)["params"]
    view = program.play(click("waveTo.choice", "Bfxr/Header"), click(f"waveTo.{choices[2]['name']}"), IDLE)
    check(get_tab(view)["params"] == before and view["play_count"] == count, "the target that is chosen does nothing")
    view = program.play(click("waveTo.choice", "Bfxr/Header"), {"key": "escape"}, IDLE)
    check(get_tab(view)["params"] == before and view["play_count"] == count, "Escape closes the list and changes nothing")
    check_transition_drags(Transition_gestures(program, "morph", "Header"), "morph")
    view = program.play(click("morph.lock", "Bfxr/Header"))
    check("morph" in get_tab(view)["locked"], "the lock of the morph curve")


def check_hidden_drag(group, program):
    """A sound of another synth is pasted while the mouse holds a handle."""
    program.play(click_tab("Bird"), {"wait": {"tab": "Birdr"}}, IDLE, {"key": "ctrl+c"}, click_tab("Transfxr"), {"wait": {"tab": "Transfxr"}})
    open_transition(group, program, "pitch", (0.2, 0.8, "Smooth"))
    gestures = Transition_gestures(program, "pitch", "Parameters")
    level = gestures.level((8, 12))
    view = program.play(gestures.point((8, 21)), hold_mouse(True), gestures.point((8, 12)), {"key": "ctrl+v"}, {"wait": {"tab": "Birdr"}}, IDLE)
    tab = get_tab(view, "Transfxr")
    check(is_close(tab["params"]["pitch"]["start"], level) and tab["sounds"][tab["selected_index"]]["is_modified"], "a drag whose tab is left keeps its value in the sound")
    before = tab["params"]
    program.play(hold_mouse(False), IDLE)
    view = program.play(click_tab("Transfxr"), {"wait": {"tab": "Transfxr"}}, IDLE)
    count = view["play_count"]
    view = program.play(gestures.point((8, 30)), IDLE)
    check(get_tab(view)["params"] == before and view["play_count"] == count, "it is over when the tab comes back")


def check_hidden_slider_drag(group):
    """The same for a slider: its tab is left by a paste and by a drop, and the key R hides its row."""
    program = group.start("hidden_slider")
    bird = group.path("bird.bfxr")
    program.play(click_tab("Bird"), {"wait": {"tab": "Birdr"}}, IDLE, {"key": "ctrl+c"}, {"save_path": bird}, click_tab("Bfxr"), {"wait": {"tab": "Bfxr"}}, IDLE)

    def point(item, window, across):
        return {"hover": {"item": item, "window": window, "at": [across, 0.3]}}

    def is_stored(view, name):
        """The selected sound of the tab has the parameters of its synth, as a .bcol gets them."""
        path = group.path("hidden.bcol")
        program.play({"save_path": path})
        tab = get_tab(view, name)
        return json.loads(read_json(path)[name]["files"][tab["selected_index"]][1]) == tab["params"]

    for item, panel, text, leave in (("sustainTime.slider", "Parameters", "a paste", {"key": "ctrl+v"}), ("masterVolume.slider", "Volume", "a drop", {"drop_files": [bird]})):
        name, window = item.removesuffix(".slider"), f"Bfxr/{panel}"
        before = get_tab(program.play(scroll_to(item, window), click(item, window, across=0.2), IDLE))["params"][name]
        view = program.play(sounds_click("Apply Sfx"), point(item, window, 0.3), hold_mouse(True), point(item, window, 0.8), leave, {"wait": {"tab": "Birdr"}}, IDLE)
        tab = get_tab(view, "Bfxr")
        check(tab["params"][name] > before + 0.3 and tab["sounds"][tab["selected_index"]]["is_modified"] and is_stored(view, "Bfxr"),
              f"a drag of {item} whose tab is left by {text} keeps its value in the sound: {tab['params'][name]}")
        program.play(hold_mouse(False), IDLE)
        view = program.play(click_tab("Bfxr"), {"wait": {"tab": "Bfxr"}}, IDLE)
        count = view["play_count"]
        view = program.play(point(item, window, 0.5), IDLE)
        check(get_tab(view)["params"] == tab["params"] and view["play_count"] == count, "it is over when the tab comes back")

    program.play(click_tab("Breath"), {"wait": {"tab": "Breathr"}}, IDLE)

    def randomize_until(is_hidden):
        for _ in range(50):
            view = program.play({"key": "r"}, IDLE)
            if ("direction" in get_tab(view)["hidden"]) == is_hidden:
                return view
        raise RuntimeError("the key R does not change the row direction")

    item, window = "direction.slider", "Bfxr/Parameters"
    randomize_until(False)
    program.play(scroll_to(item, window), point(item, window, 0.3), hold_mouse(True), point(item, window, 0.8))
    # How many sounds are heard depends on how long a render takes: that of the key can be overtaken by that of the drag
    view = randomize_until(True)
    check(is_stored(view, "Breathr"), "a drag whose row the key R hides leaves the sound with the values that are shown")
    program.play(hold_mouse(False), IDLE)
    view = randomize_until(False)
    count, params = view["play_count"], get_tab(view)["params"]
    view = program.play(scroll_to(item, window), point(item, window, 0.5), IDLE)
    check(get_tab(view)["params"] == params and view["play_count"] == count and is_stored(view, "Breathr"), "it is over when the row comes back")
    check(program.quit() == 0, "the exit code is 0 after quit")


def show_transitions(group, program, text):
    """The rows are inside their panels; a screenshot with and one without a morph target."""
    for name, target in (("no_target", -1), ("target", 8)):
        open_transition(group, program, "morph", (0.1, 0.9, "Smooth"), waveTo=target)
        view = program.play({"hover": {"item": "Transfxr", "window": "Bfxr/Tabs"}}, IDLE)
        panels = get_panels(view)
        parts = [item for item in view["items"] if re.match(r"(pitch|tone|vibrato|level|morph)\.", item["label"])]
        outside = [item["label"] for item in parts if item["rect"][0] < panels[item["window"].removeprefix("Bfxr/")][0] or item["rect"][2] > panels[item["window"].removeprefix("Bfxr/")][2]]
        check(parts and not outside, f"{text} percent, {name}: the {len(parts)} parts of the transitions fit into the width {outside or ''}")
        program.screenshot(f"transfxr_{name}_{text}")


def check_transition(group):
    definition = load_definitions()["Transfxr"]
    curves = get_parameter(definition, "pitch")["curves"]
    check(list(CURVES) == curves, "the curves are those of the definition")
    program = group.start("transition")
    view = program.play(click_tab("Transfxr"), {"wait": {"tab": "Transfxr"}}, IDLE)
    hint = "Drag A / B to set the endpoints. Drag the middle to move both. Triangle and Pulse return to A."
    check([item["label"] for item in get_items(view, "Parameters")][-1] == hint, "the hint is under the parameters")
    for name in ("pitch", "tone", "vibrato", "level"):
        open_transition(group, program, name, (0.2, 0.8, "Smooth"))
        check_transition_drags(Transition_gestures(program, name, "Parameters"), name)
    check_transition_places(group, program)
    check_transition_keys(group, program)
    check_transition_curves(group, program, curves, 1)
    check_morph(group, program, definition)

    open_transition(group, program, "pitch", (0.2, 0.8, "Smooth"))
    gestures = Transition_gestures(program, "pitch", "Parameters")
    gestures.play(click("pitch.lock", gestures.window), click("Play on change", "Bfxr/Volume"), *drag_graph(gestures.graph, gestures.window, (8, 21), (8, 12)))
    check(is_close(gestures.value()["start"], gestures.level((8, 12))) and gestures.take_sounds() == 0 and get_tab(gestures.view)["is_sound_current"],
          "a lock does not stop a drag, and without Play on change it makes the sound and does not play it")
    gestures.play(sounds_click("Clear All"), click("OK", "Clear All"))
    gestures.play(*drag_graph(gestures.graph, gestures.window, (312, 21), (312, 12)))
    check(sound_names(gestures.view) == ["Sfx"] and is_close(gestures.value()["end"], gestures.level((312, 12))), "without a sound a drag makes one")
    check_hidden_drag(group, program)
    show_transitions(group, program, "100")
    check(program.quit() == 0, "the exit code is 0 after quit")

    large = group.start("transition_large", "--scale", "2")
    large.play(click_tab("Transfxr"), {"wait": {"tab": "Transfxr"}}, IDLE)
    open_transition(group, large, "pitch", (0.2, 0.8, "Smooth"))
    check_transition_drags(Transition_gestures(large, "pitch", "Parameters"), "200 percent, pitch")
    check_transition_curves(group, large, curves, 2)
    show_transitions(group, large, "200")
    check(large.quit() == 0, "the exit code is 0 after quit")


COMMAND_BUTTONS = ["Play", "Stop", "Save .bfxr", "Save .bcol", "Open Data", "Copy", "Paste", "Mix this sound"]


def command_click(label):
    return click(label, "Bfxr/Commands")


def menu_click(menu, label):
    return [click(menu), click(label, menu)]


def press(name):
    return {"key": name}


def get_buttons(view):
    """The buttons of the panel and whether each is enabled."""
    return {item["label"]: not item["is_disabled"] for item in get_items(view, "Commands")}


def read_clipboard(group, program):
    path = group.path("saved_clipboard.txt")
    program.play({"save_clipboard": path})
    return read_json(path)


def write_clipboard(group, program, text):
    path = group.path("clipboard.txt")
    with open(path, "w", encoding="utf-8") as file:
        file.write(text)
    program.play({"load_clipboard": path})


def write_sound(group, program, file_name, sound_name):
    """A .bfxr of the selected sound with another name in it."""
    path = group.path(file_name)
    program.play({"save_path": path})
    return write_json(path, dict(read_json(path), file_name=sound_name))


def check_play_and_stop(group, program):
    view = program.play(IDLE)
    check(get_buttons(view) == {label: label != "Stop" for label in COMMAND_BUTTONS}, f"the buttons: {', '.join(get_buttons(view))}; Stop is disabled in silence")
    for text, steps in (("the button Play", [command_click("Play")]), ("the menu item Play", menu_click("Sound", "Play")),
                        ("space", [press("space")]), ("enter", [press("enter")]), ("keypad enter", [press("keypad enter")])):
        count = view["play_count"]
        view = program.play(*steps, IDLE, {"wait": {"min_play_count": count + 1}})
        check(view["play_count"] == count + 1, f"{text} plays once")
    # The page looks at Ctrl alone; Alt is for the menus of the system
    for name, is_play in (("shift+space", True), ("shift+enter", True), ("ctrl+space", False), ("ctrl+shift+space", False), ("alt+enter", False), ("alt+shift+space", False)):
        count = view["play_count"]
        view = program.play(press(name), IDLE)
        check(view["play_count"] == count + is_play, f"{name} {'plays' if is_play else 'does not play'}")
    locked = get_tab(view)["locked"]
    view = program.play(press("shift+l"))
    check(len(get_tab(view)["locked"]) > len(locked), "shift+l locks all")
    view = program.play(press("alt+l"), press("shift+l"))
    check(get_tab(view)["locked"] == locked, "alt+l does nothing and shift+l unlocks all")
    # No synth has a loop now, which would have the button Play loop
    path = write_sound(group, program, "long.bfxr", "long")
    sound = read_json(path)
    write_json(path, dict(sound, params=dict(sound["params"], attackTime=0.5, sustainTime=1.0, decayTime=1.0)))
    view = program.play({"open_path": path}, IDLE, {"wait": {"playing": True}})
    check(get_buttons(view)["Stop"], "Stop is enabled while a sound plays")
    view = program.play(command_click("Stop"), {"wait": {"playing": False}})
    check(not get_buttons(view)["Stop"], "it ends the sound and is disabled then")
    collection = group.path("only_bird.bcol")
    program.play({"save_path": collection})
    saved = read_json(collection)
    write_json(collection, {"Birdr": saved["Birdr"], "active_tab_name": "Birdr"})
    view = program.play(press("space"), IDLE, {"wait": {"playing": True}}, {"open_path": collection}, {"wait": {"tab": "Birdr"}}, IDLE)
    check(view["is_playing"] and get_buttons(view)["Stop"], "the sound goes on on another tab")
    program.play(command_click("Stop"), {"wait": {"playing": False}})
    program.play(click_tab("Bfxr"), {"wait": {"tab": "Bfxr"}}, IDLE, sounds_click("Delete", 1), IDLE)


def check_copy_and_paste(group, program):
    view = program.play(IDLE)
    params = get_tab(view)["params"]
    for text, copy, paste in (("keys", [press("ctrl+c")], [press("ctrl+v")]), ("keys with Shift", [press("ctrl+shift+c")], [press("ctrl+shift+v")]), ("buttons", [command_click("Copy")], [command_click("Paste")]),
                              ("menu items", menu_click("Edit", "Copy sound"), menu_click("Edit", "Paste sound"))):
        write_clipboard(group, program, "something else")
        view = program.play(*copy)
        sound = read_clipboard(group, program)
        check((sound["synth_type"], sound["file_name"], sound["params"]) == ("Bfxr", selected_name(view), params), f"{text}: Copy gives the selected sound")
        names = sound_names(view)
        view = program.play(*paste, IDLE)
        check(len(sound_names(view)) == len(names) + 1 and get_tab(view)["params"] == params and view["status"] == f"Pasted {selected_name(view)}",
              f"{text}: Paste adds it once: {view['status']}")
    for text in ("", "no sound", '{"synth_type": "Nope", "version": "1", "file_name": "x", "params": {}}'):
        write_clipboard(group, program, text)
        before = without_items(program.play())
        view = program.play(press("ctrl+v"), IDLE)
        check("clipboard" in view["status"] and {**without_items(view), "status": ""} == {**before, "status": ""}, f"Paste is refused: {view['status']}")


def ask(program, steps, dialog):
    view = program.play(*steps, {"wait": {"dialog": dialog}})
    return view["dialog"]["file_name"]


def answer(program, path):
    return program.play({"answer_dialog": path}, {"wait": {"dialog": None}}, IDLE)


def check_save_and_open(group, program):
    ways = (("the key", [press("ctrl+s")], [press("ctrl+o")]), ("the button", [command_click("Save .bfxr")], [command_click("Open Data")]),
            ("the menu item", menu_click("File", "Save sound..."), menu_click("File", "Open...")))
    for index, (text, save, load) in enumerate(ways):
        name = selected_name(program.play(IDLE))
        check(ask(program, save, "save_sound") == f"{name}.bfxr", f"{text} asks where to save and proposes {name}.bfxr")
        path = group.path(f"chosen_{index}")
        view = answer(program, path)
        sound = read_json(path + ".bfxr") if os.path.isfile(path + ".bfxr") else {}
        check(sound.get("params") == get_tab(view)["params"] and sound.get("file_name") == name and view["status"] == f"Saved chosen_{index}.bfxr",
              f"a path without the extension gets it: {view['status']}")
        count = len(sound_names(view))
        check(ask(program, load, "open") == "", f"{text} asks what to open")
        view = answer(program, path + ".bfxr")
        check(len(sound_names(view)) == count + 1 and get_tab(view)["params"] == sound.get("params"), "the opened sound is the saved one")

    path = group.path("chosen_0.bfxr")
    with open(path, "w", encoding="utf-8") as file:
        file.write("precious")
    ask(program, [press("ctrl+s")], "save_sound")
    view = answer(program, path.removesuffix(".bfxr"))
    with open(path, encoding="utf-8") as file:
        check(file.read() == "precious" and "chosen_0.bfxr" in view["status"], f"no file is replaced that the dialog did not ask about: {view['status']}")
    ask(program, [press("ctrl+s")], "save_sound")
    answer(program, path)
    check(read_json(path)["synth_type"] == "Bfxr", "its full name replaces it")

    # Upper and lower case are the same in an extension
    name = selected_name(program.play())
    path = group.path("LOUD.BFXR")
    ask(program, [press("ctrl+s")], "save_sound")
    view = answer(program, path)
    check(view["status"] == "Saved LOUD.BFXR" and read_json(path)["file_name"] == name and not os.path.exists(path + ".bfxr"), f"LOUD.BFXR is saved with that name: {view['status']}")
    ask(program, [press("ctrl+o")], "open")
    count = len(sound_names(view))
    view = answer(program, path)
    check(len(sound_names(view)) == count + 1 and view["status"] == "Opened LOUD.BFXR", f"it can be opened: {view['status']}")
    view = program.play({"save_path": path}, {"save_path": group.path("LOUD.Bcol")}, {"open_path": path}, IDLE)
    check(len(sound_names(view)) == count + 2, "save_path and open_path take such names")
    ask(program, [press("ctrl+o")], "open")
    view = answer(program, group.path("LOUD.Bcol"))
    check(len(sound_names(view)) == count + 1 and view["status"] == "Opened LOUD.Bcol", f"so is a collection: {view['status']}")

    before = without_items(program.play())
    ask(program, [press("ctrl+s")], "save_sound")
    view = program.play(press("ctrl+o"), press("ctrl+s"))
    check(view["dialog"]["type"] == "save_sound" and "already" in view["status"], f"one dialog at a time: {view['status']}")
    view = answer(program, None)
    check({**without_items(view), "status": ""} == {**before, "status": ""}, "a cancelled dialog changes nothing")
    ask(program, [press("ctrl+o")], "open")
    view = answer(program, {"error": "no portal"})
    check("no portal" in view["status"], f"a dialog that fails is told: {view['status']}")
    ask(program, [press("ctrl+s")], "save_sound")
    view = answer(program, group.path(os.path.join("no_such_folder", "sound.bfxr")))
    check("can not be written" in view["status"], f"a save that fails is told: {view['status']}")
    for name, content in (("empty.bfxr", ""), ("text.bfxr", "hello"), ("list.bcol", "[]"), ("picture.png", "hello")):
        with open(group.path(name), "w", encoding="utf-8") as file:
            file.write(content)
        ask(program, [press("ctrl+o")], "open")
        before = without_items(program.play())
        view = answer(program, group.path(name))
        check(view["tabs"] == before["tabs"] and name in view["status"], f"an open that fails is told: {view['status']}")

    # Only a collection can have such names
    names = [("../../a/b", "_.._a_b"), ('q?"<>|*:', "q_______"), ("", "sound"), ("....", "sound"), ("x" * 300, "x" * 100), ("\u00e4" * 80, "\u00e4" * 50)]
    for name, proposed in names:
        program.play({"open_path": make_collection(group, program, "named.bcol", [(name, False)], 0)}, IDLE)
        file_name = ask(program, [press("ctrl+s")], "save_sound")
        answer(program, None)
        check(file_name == f"{proposed}.bfxr", f"a sound named {name[:20]!r} is proposed as {file_name[:30]!r}")


def check_collection(group, program):
    program.play(sounds_click("Clear All"), click("OK", "Clear All"), click_tab("Bird"), {"wait": {"tab": "Birdr"}}, IDLE, sounds_click("Duplicate Sfx"))
    saved = program.play(IDLE)
    check(ask(program, [command_click("Save .bcol")], "save_collection") == "collection.bcol", "Save .bcol proposes collection.bcol")
    # What is saved is what there was when the user asked
    program.play(sounds_click("Duplicate Sfx"), IDLE)
    path = group.path("all")
    view = answer(program, path)
    check(os.path.isfile(path + ".bcol") and view["status"] == "Saved all.bcol", "it is saved with the extension")
    program.play(sounds_click("Clear All"), click("OK", "Clear All"), click_tab("Sonar"), {"wait": {"tab": "Signlr"}}, IDLE)
    ask(program, [press("ctrl+o")], "open")
    view = answer(program, path + ".bcol")
    state = [(tab["name"], tab["sounds"], tab["selected_index"], tab["locked"]) for tab in view["tabs"]]
    check(state == [(tab["name"], tab["sounds"], tab["selected_index"], tab["locked"]) for tab in saved["tabs"]] and view["active_tab"] == "Birdr"
          and get_tab(view)["params"] == get_tab(saved)["params"], "opening it gives back the sounds of all tabs, the selections and the active tab")
    check(ask(program, menu_click("File", "Save collection..."), "save_collection") == "collection.bcol", "so does the menu item")
    answer(program, None)

    view = program.play(click_tab("Bfxr"), {"wait": {"tab": "Bfxr", "sound_count": 0}})
    buttons = get_buttons(view)
    check([label for label in COMMAND_BUTTONS if not buttons[label] and label != "Stop"] == ["Save .bfxr", "Copy"], "without a sound Save .bfxr and Copy are disabled")
    write_clipboard(group, program, '"kept"')
    view = program.play(press("ctrl+c"), press("ctrl+s"))
    check(read_clipboard(group, program) == "kept" and view["dialog"] is None, "their keys do nothing")
    view = program.play(click("Edit"))
    disabled = {item["label"] for item in view["items"] if item["is_disabled"] and item["window"] == "Edit"}
    check(disabled == {"Copy sound", "Revert changes"}, f"so are menu items: {', '.join(sorted(disabled))}")
    program.play(press("escape"), press("escape"))
    program.play(sounds_click("Duplicate Sfx"), IDLE)


def check_keys_elsewhere(group, program):
    """Where a key belongs to something else it is no command."""
    write_clipboard(group, program, json.dumps(read_json(write_sound(group, program, "pasted.bfxr", "pasted"))))
    program.play(sounds_click("Clear All"), click("OK", "Clear All"), sounds_click("Duplicate Sfx"), IDLE)
    keys = [press(name) for name in ("space", "ctrl+v", "ctrl+s", "ctrl+o", "ctrl+c", "f1")]

    def is_untouched(view, before):
        return (view["play_count"], sound_names(view), view["dialog"]) == (before["play_count"], sound_names(before), None) \
            and not any(item["label"] == "Licence" for item in view["items"])

    before = program.play(sounds_click("Sfx"))
    view = program.play(*keys, IDLE)
    check(sounds_item(view, "Name") is not None and is_untouched(view, before), "in a text field no key is a command")
    program.play({"key": "escape"})
    program.play(sounds_click("Sfx"))
    view = program.play(press("enter"), IDLE)
    check(sounds_item(view, "Name") is None and view["play_count"] == before["play_count"], "the Enter that ends a text does not play")
    before = program.play(sounds_click("Clear All"))
    view = program.play(*keys[1:], IDLE)
    check(any(item["label"] == "OK" for item in view["items"]) and is_untouched(view, before), "in a dialog no key is a command")
    view = program.play(press("escape"), IDLE)
    before = program.play(click("Help"))
    view = program.play(*keys[1:], IDLE)
    check(is_untouched(view, before), "in an open menu no key is a command")
    program.play(press("escape"), press("escape"))

    # A click takes the keyboard cursor away and an arrow key shows it
    view = program.play(command_click("Copy"), IDLE)
    check(view["focused_item"] is None, "a click leaves no item for Space")
    count, names = view["play_count"], sound_names(view)
    view = program.play(press("right"))
    check(view["focused_item"] == "Copy", "the first arrow key shows where it is")
    view = program.play(press("down"))
    check(view["focused_item"] == "Mix this sound", f"the next goes on: {view['focused_item']}")
    view = program.play(press("left"))
    check(view["focused_item"] == "Paste", f"an arrow key goes to an item: {view['focused_item']}")
    # The clipboard has the sound of Copy, so Paste adds one and plays it, and a Play beside it would count too
    for name in ("space", "enter"):
        view = program.play(press(name), IDLE, {"wait": {"min_play_count": count + 1}})
        check(len(sound_names(view)) == len(names) + 1 and view["play_count"] == count + 1, f"{name} on Paste pastes, and does nothing else")
        count, names = view["play_count"], sound_names(view)
    view = program.play(press("up"), press("right"))
    check(view["focused_item"] == "Copy", "back on Copy")
    view = program.play(press("space"), IDLE)
    check(view["play_count"] == count and view["status"].startswith("Copied"), "Space on Copy copies and does not play")
    view = program.play(command_click("Copy"), press("space"), IDLE, {"wait": {"min_play_count": count + 1}})
    check(view["play_count"] == count + 1, "after a click Space plays again")


def check_drops(group, program):
    program.play(sounds_click("Clear All"), click("OK", "Clear All"), sounds_click("Duplicate Sfx"), IDLE)
    paths = [write_sound(group, program, f"{name}.bfxr", name) for name in ("one", "two", "three")]
    collection = make_collection(group, program, "dropped.bcol", [("a", False), ("b", False)], 1)
    text = group.path("notes.txt")
    with open(text, "w", encoding="utf-8") as file:
        file.write("notes")
    view = program.play({"drop_files": paths[:1]}, {"wait": {"sound_count": 2, "status": "Opened one.bfxr"}}, IDLE)
    check(sound_names(view)[1:] == ["one"], "a drop of one .bfxr adds it")
    view = program.play({"drop_files": paths[1:]}, {"wait": {"sound_count": 4, "status": "Opened 2 files"}}, IDLE)
    check(sound_names(view)[1:] == ["one", "two", "three"] and selected_name(view) == "three", "a drop of two adds both in order")
    loud, loud_collection = shutil.copy(paths[0], group.path("DROP.BFXR")), shutil.copy(collection, group.path("DROP.BCOL"))
    view = program.play({"drop_files": [loud, loud_collection]}, {"wait": {"sound_count": 5}}, IDLE)
    check(view["status"].startswith("Opened 1 of 2 files. DROP.BCOL: Drop a collection alone"), f"a drop of DROP.BFXR and DROP.BCOL: {view['status']}")
    view = program.play({"drop_files": [text, paths[0], collection]}, {"wait": {"sound_count": 6}}, IDLE)
    check(view["status"].startswith("Opened 1 of 3 files") and "notes.txt" in view["status"], f"what is refused is told: {view['status']}")
    view = program.play({"drop_files": [collection]}, {"wait": {"sound_count": 2, "selected_sound": "b"}}, IDLE)
    check(view["status"] == "Opened dropped.bcol", "a drop of one .bcol replaces the sounds")
    for paths in ([text], [group.directory], [collection, collection]):
        before = view
        view = program.play({"drop_files": paths}, IDLE)
        check(view["tabs"] == before["tabs"] and view["status"] != before["status"], f"a drop is refused: {view['status']}")


def check_mix(program):
    program.play(click_tab("Bird"), {"wait": {"tab": "Birdr"}}, IDLE)
    mixed = program.play()
    counts = []
    view = None
    for name, label in (("Birdr", "Bird"), ("Clonkr", "Tangs"), ("Boomr", "Boomer")):
        count = program.play(click_tab(label), {"wait": {"tab": name}}, IDLE)["play_count"]
        view = program.play(command_click("Mix this sound"), {"wait": {"tab": "Mixr"}}, IDLE, {"wait": {"min_play_count": count + 1}})
        counts.append(len(sound_names(view)))
        check(view["play_count"] == count + 1, f"Mix this sound goes to Mixfxr with a sound of {label} and plays it once")
    check(get_tab(view)["params"] != get_tab(mixed, "Mixr")["params"], "the mix has changed")
    check(counts[-1] > len(get_tab(mixed, "Mixr")["sounds"]), f"a mix that is full makes a new one: {counts}")
    check("Mix this sound" not in get_buttons(view), "Mixfxr has no such button")
    return view


def check_other_menu_items(program):
    program.play(click_tab("Bfxr"), {"wait": {"tab": "Bfxr"}}, IDLE)
    view = program.play()
    for item, is_added in (("Randomize", True), ("Mutate", True)):
        before = view
        view = program.play(*menu_click("Sound", item), IDLE)
        check((len(sound_names(view)) > len(sound_names(before))) == is_added and get_tab(view)["params"] != get_tab(before)["params"], f"the menu item {item}")
    before = view
    view = program.play(*menu_click("Sound", "Lock / unlock parameters"))
    check(len(get_tab(view)["locked"]) > len(get_tab(before)["locked"]), "the menu item Lock / unlock parameters")
    view = program.play(*menu_click("Sound", "Lock / unlock parameters"))
    names = sound_names(view)
    view = program.play(*menu_click("Edit", "Duplicate sound"))
    check(len(sound_names(view)) == len(names) + 1, "the menu item Duplicate sound")


def check_revert_menu_item(group, program):
    path = make_collection(group, program, "revert.bcol", [("changed", True)], 0)
    program.play({"open_path": path}, IDLE, {"wait": {"modified": True}})
    view = program.play(*menu_click("Edit", "Revert changes"), IDLE)
    check(not get_tab(view)["sounds"][0]["is_modified"], "the menu item Revert changes")


def check_about(program, text):
    view = program.play(*menu_click("Help", "About Bfxr / Shortcuts"))
    check(any("sfxr" in item["label"] for item in view["items"]), f"{text}: the menu item opens About")
    program.screenshot(f"about_{text}")
    texts = {}
    for page, needed in (("Shortcuts", ["Play currently selected sound", "Mutate current sound", "Ctrl+S" if sys.platform != "darwin" else "Cmd+S"]),
                         ("Credits", ["DrPetter", "Tom Vian", "pink", "obiwannabe", "Adventure Kid", "Brad Roy", "BSD 3-clause"]),
                         ("Licence", ["MIT License", "Copyright (c) 2021 Stephen Lavelle", "OTHER DEALINGS IN THE\nSOFTWARE.", "Copyright 2010 Thomas Vian", "Apache License"])):
        view = program.play(click(page))
        texts[page] = "\n".join(item["label"] for item in view["items"])
        check(all(part in texts[page] for part in needed), f"{text}: the page {page}")
        program.screenshot(f"{page.lower()}_{text}")
    window = [0, 0, *view["window_size"]]
    close = next(item for item in view["items"] if item["label"] == "Close")
    check(close["is_visible"] and is_inside(close["rect"], window), f"{text}: Close is in the window")
    view = program.play(click("Close"))
    check(not any(item["label"] == "Close" for item in view["items"]), f"{text}: Close closes it")
    count = view["play_count"]
    program.play(press("f1"), {"wait": {"item": "Close"}})
    for name in ("escape", "enter", "space"):
        view = program.play(press(name), IDLE)
        check(not any(item["label"] == "Close" for item in view["items"]) and view["play_count"] == count, f"{text}: {name} closes it and does not play")
        view = program.play(scroll_to("Copy", "Bfxr/Commands"), command_click("Copy"), press("f1"), {"wait": {"item": "Close"}})
    program.play(press("escape"))


def show_commands(program, text):
    view = program.play(IDLE)
    panel = get_panels(view)["Commands"]
    check(all(panel[0] <= item["rect"][0] and item["rect"][2] <= panel[2] for item in get_items(view, "Commands")), f"{text}: the buttons are as wide as the panel")
    program.screenshot(f"commands_{text}")
    for menu in ("File", "Edit", "Sound"):
        program.play(click(menu))
        program.screenshot(f"menu_{menu.lower()}_{text}")
        program.play(press("escape"), press("escape"))


def check_exit(group, program):
    """The program ends before the script does, so its exit code is that of a script which was cut short."""
    program.group.write_script(f"{program.name}_steps_{program.request_count + 1}.json", [*menu_click("File", "Exit"), {"wait": {"tab": "none"}}])
    program.process.wait(timeout=60)
    with open(group.path(f"{program.name}_log.txt"), encoding="utf-8", errors="replace") as file:
        text = file.read()
    check("Exit" in text and "failed:" not in text, "the menu item Exit ends the program")


def check_commands(group):
    program = group.start("commands")
    show_commands(program, "100")
    check_play_and_stop(group, program)
    check_copy_and_paste(group, program)
    check_save_and_open(group, program)
    check_collection(group, program)
    check_keys_elsewhere(group, program)
    check_drops(group, program)
    check_mix(program)
    check_other_menu_items(program)
    check_revert_menu_item(group, program)
    check_about(program, "100")
    check_exit(group, program)
    large = group.start("commands_large", "--scale", "2")
    show_commands(large, "200")
    check_about(large, "200")
    # A dialog that is still open
    ask(large, [press("ctrl+o")], "open")
    check(large.quit() == 0, "the exit code is 0 after quit with an open file dialog")


# Mixr.generators(): the synths a slot offers, by name
MIX_SYNTHS = ["Bfxr", "Footsteppr", "Transfxr", "Clonkr", "Machinr", "Jinglr", "Squishr", "Crittr", "Birdr", "Signlr", "Fractr",
              "Riftr", "Swarmr", "Rustlr", "Boomr", "Zappr", "Whooshr", "Bouncr", "Breathr", "Choirr", "Pluckr", "Glitchr"]
CODE_TOOLTIP = "Melody / instrument"
NO_SYNTH = "empty"


def editor_click(item):
    return [scroll_to(item, "Bfxr/Header"), click(item, "Bfxr/Header")]


def type_code(group, text, *, end="enter"):
    """Replaces the text of the seed field; "end" is the key that follows, or None."""
    path = group.path("code.txt")
    with open(path, "w", encoding="utf-8") as file:
        file.write(text)
    steps = [{"load_clipboard": path}, {"paste": {"item": "Seed", "window": "Bfxr/Header"}}]
    return [*steps, {"key": end}] if end else steps


def copy_field(path):
    """Puts the text of the field, which has the keyboard, into a file."""
    return [{"key": "ctrl+a"}, {"key": "ctrl+c"}, {"save_clipboard": path}]


def read_text(path):
    with open(path, encoding="utf-8") as file:
        return file.read()


def read_field(group, program):
    """What the field shows; the keyboard is left alone after it."""
    path = group.path("field.txt")
    program.play(click("Seed", "Bfxr/Header"), *copy_field(path), {"key": "escape"})
    return read_text(path)


def code_of(params):
    return f"{round(params['seed'] * 99999):05d}{round(params['instrumentSeed']):05d}"


def get_sources(view):
    """The two slots of Mixr, None for an empty one."""
    sources = json.loads(get_tab(view, "Mixr")["params"]["sources"])
    return [sources[slot] if slot < len(sources) else None for slot in range(2)]


def choose(letter, synth_name):
    """Opens a list of Mixr and clicks an entry."""
    item = f"Synth {letter}.{synth_name}"
    return [click(f"Synth {letter}", "Bfxr/Header"), scroll_to(item, ""), click(item)]


def read_choice(program, letter):
    """The entry that is marked in the list of a slot."""
    view = program.play(click(f"Synth {letter}", "Bfxr/Header"))
    prefix = f"Synth {letter}."
    checked = [item["label"].removeprefix(prefix) for item in view["items"] if item["label"].startswith(prefix) and item.get("is_checked")]
    program.play({"key": "escape"})
    return checked[0] if len(checked) == 1 else checked


def select_sound(view, index):
    """A click on a sound of the list; the label of a modified one ends in "*"."""
    sound = get_tab(view)["sounds"][index]
    label = sound["name"] + ("*" if sound["is_modified"] else "")
    return [scroll_to(label, "Bfxr/Sounds"), sounds_click(label)]


class Edits:
    """Plays edits and counts the sounds they make."""

    def __init__(self, program):
        self.program = program
        self.view = program.play(IDLE)

    def params(self):
        return get_tab(self.view)["params"]

    def look(self, *steps):
        """Steps that are no edit; a sound they make would show in the count of the next edit."""
        self.view = self.program.play(*steps, IDLE)
        return self.view

    def edit(self, *steps, sounds=1, text):
        count = self.view["play_count"]
        self.look(*steps)
        check(self.view["play_count"] == count + sounds, f"{text}: {sounds} sound(s), {self.view['play_count'] - count} played")
        return self.params()


def is_disabled(view, label):
    return next(item for item in get_items(view, "Header") if item["label"] == label)["is_disabled"]


def check_seed_field(group, program, edits):
    check(read_field(group, program) == code_of(edits.params()), "the field shows the melody and the instrument seed")
    program.play(hover("Seed", "Bfxr/Header"), {"wait": {"item": CODE_TOOLTIP}, "timeout_s": 5})
    check(True, "the tooltip of the field")
    before = edits.params()
    after = edits.edit(*type_code(group, "1234500077"), text="a code with another melody and instrument")
    check((code_of(after), after["phrase"] != before["phrase"]) == ("1234500077", True), "it sets both seeds and composes a phrase")
    check(read_field(group, program) == "1234500077", "the field shows it")
    before = after
    after = edits.edit(*type_code(group, "1234500078"), text="another instrument seed")
    check(code_of(after) == "1234500078" and after["phrase"] == before["phrase"], "the phrase stays")
    check(all(after[name] == before[name] for name in ("instrument", "seed")), "the instrument and the melody stay")
    before = after
    after = edits.edit(*type_code(group, "5432100078"), text="another melody seed")
    check(code_of(after) == "5432100078" and after["phrase"] != before["phrase"], "the phrase is new")

    before = after
    for text in ("", "123", "123456789", "12345a6789", "12345 6789", " 1234567890", "-123456789", "1.23456789"):
        after = edits.edit(*type_code(group, text), sounds=0, text=f"the text '{text}'")
        check(after == before and read_field(group, program) == code_of(before), f"'{text}' is refused and the field shows the code again")
    after = edits.edit(*type_code(group, "222223333344444"), text="a text of fifteen digits")
    check(code_of(after) == "2222233333", "only ten characters fit")
    after = edits.edit(*type_code(group, "2222233333"), sounds=0, text="the code that is there already")
    after = edits.edit(*type_code(group, "0000100002", end="escape"), sounds=0, text="Escape")
    check(code_of(after) == "2222233333" and read_field(group, program) == "2222233333", "Escape keeps the code")
    after = edits.edit(*type_code(group, "0000300004", end=None), sounds=0, text="typed and not ended")
    check(code_of(after) == "2222233333", "nothing changes while the text is typed")
    after = edits.edit(click_tab("Jingles"), text="a click elsewhere")
    check(code_of(after) == "0000300004", "it takes the text")
    after = edits.edit(*type_code(group, "0000500006", end="keypad enter"), text="the keypad Enter")
    after = edits.edit({"key": "space"}, text="space after Enter")

    # Keys in the field
    before = edits.view
    typed = group.path("keys.txt")
    after = edits.edit(*type_code(group, "99", end=None), {"key": "r"}, {"key": "m"}, {"key": "l"}, {"key": "space"}, sounds=0,
                       text="the keys R, M, L and space in the field")
    tab, old = get_tab(edits.view), get_tab(before)
    check((tab["params"], tab["locked"], len(tab["sounds"])) == (old["params"], old["locked"], len(old["sounds"])), "they do nothing there")
    edits.edit(*copy_field(typed), {"key": "escape"}, sounds=0, text="Escape after them")

    # Ctrl+Enter plays what the synth has and leaves the text as typed
    before = edits.params()
    after = edits.edit(*type_code(group, "7777788888", end="ctrl+enter"), text="Ctrl+Enter in the field")
    check(after == before, "it plays the sound as it is")
    after = edits.edit({"key": "ctrl+keypad enter"}, text="Ctrl+keypad Enter")
    edits.look(*copy_field(typed))
    check(read_text(typed) == "7777788888", "the text stays in the field")
    after = edits.edit({"key": "enter"}, text="Enter after it")
    check(code_of(after) == "7777788888", "which takes it")


def check_reseed(program, edits):
    before = edits.params()
    after = edits.edit(*editor_click("Reseed melody"), text="Reseed melody")
    check(after["seed"] != before["seed"] and after["phrase"] != before["phrase"], "another melody")
    check(all(after[name] == before[name] for name in ("instrument", "instrumentSeed")), "the instrument stays")

    definition = load_definitions()["Jinglr"]
    instruments = get_parameter(definition, "instrument")["values"]
    for choice in [instruments[3], instruments[3], instruments[6]]:
        before = edits.params()
        after = edits.edit(*editor_click(choice["name"]), text=f"the button {choice['name']}")
        check(after["instrument"] == choice["value"] and after["instrumentSeed"] != before["instrumentSeed"], "that instrument with another character")
        check(all(after[name] == before[name] for name in ("seed", "phrase")), "the melody stays")
        chosen = [item["label"] for item in get_items(edits.view, "Header") if item.get("is_checked")]
        check(chosen == [choice["name"]], f"only it is marked: {chosen}")
    for choice in instruments:
        program.play(hover(choice["name"], "Bfxr/Header"), {"wait": {"item": choice["tooltip"]}, "timeout_s": 5})
    check(True, f"the {len(instruments)} tooltips of the instruments")


def check_seed_follows(group, program, edits):
    first = edits.params()
    edits.edit(scroll_to("Victory", "Bfxr/Templates"), click("Victory", "Bfxr/Templates"), text="a preset")
    check(read_field(group, program) == code_of(edits.params()) != code_of(first), "the field follows a preset")
    before = edits.params()
    edits.edit({"key": "r"}, text="the key R")
    check(read_field(group, program) == code_of(edits.params()) != code_of(before), "the field follows Randomize")
    edits.edit(*select_sound(edits.view, 0), text="another sound of the list")
    check(read_field(group, program) == code_of(first), "the field follows the selection")
    # Another sound while a text is typed: the text is typed for the one before
    edits.look(*type_code(group, "1111122222", end=None))
    after = edits.edit(*select_sound(edits.view, 1), text="a click on another sound ends the edit")
    check(read_field(group, program) == code_of(after), "the field shows the other sound")
    edits.look(*select_sound(edits.view, 0))
    check(code_of(edits.params()) == "1111122222", "the text went to the sound it was typed for")


def check_locked_seeds(group, edits):
    locked = set(get_tab(edits.view)["locked"])
    edits.look({"key": "l"})
    every = set(get_tab(edits.view)["locked"])
    check({"phrase", "seed", "instrument", "instrumentSeed"} <= every, "the key L locks what the editor changes too")
    before = edits.params()
    after = edits.edit(*editor_click("Reseed melody"), text="Reseed melody, all locked")
    check(after["seed"] != before["seed"] and after["phrase"] != before["phrase"], "an edit passes the locks")
    before = after
    after = edits.edit(*editor_click("Bell"), text="an instrument, all locked")
    check(after["instrument"] == 1 and after["instrumentSeed"] != before["instrumentSeed"], "an edit passes the locks")
    after = edits.edit(*type_code(group, "2468013579"), text="a code, all locked")
    check(code_of(after) == "2468013579", "an edit passes the locks")
    check(set(get_tab(edits.view)["locked"]) == every, "the locks are as before the edits")
    edits.look({"key": "l"})
    check(set(get_tab(edits.view)["locked"]) == locked, "the key L turns them off")


def check_mix_editor(group, program, edits):
    edits.edit(scroll_to("Clockwork Aviary", "Bfxr/Templates"), click("Clockwork Aviary", "Bfxr/Templates"), text="a recipe")
    check([source["synth"] for source in get_sources(edits.view)] == ["Machinr", "Birdr"], "it fills both slots")
    check([read_choice(program, letter) for letter in "AB"] == ["Machinr", "Birdr"], "the lists show them")
    check(not any(is_disabled(edits.view, label) for label in ("Regen A", "Regen B", "Regen Both")), "every Regen is enabled")
    view = program.play(click("Synth A", "Bfxr/Header"))
    labels = [item["label"].removeprefix("Synth A.") for item in view["items"] if item["label"].startswith("Synth A.")]
    check(labels == [NO_SYNTH, *MIX_SYNTHS], f"a list has no synth and the {len(MIX_SYNTHS)} synths")
    program.play({"key": "escape"})
    source = get_sources(edits.view)[0]
    name = dict(TABS)[source["synth"]]
    program.play(hover("Synth A", "Bfxr/Header"), {"wait": {"item": f"{name} - {source['name']}"}, "timeout_s": 5})
    check(True, "the tooltip of a list names the sound")

    before = get_sources(edits.view)
    edits.edit(*choose("A", "Boomr"), text="another synth for A")
    after = get_sources(edits.view)
    check((after[0]["synth"], after[0]["generator"], after[1]) == ("Boomr", "*", before[1]), "A has a sound of it and B stays")
    edits.edit(*choose("A", "Boomr"), sounds=0, text="the synth that is chosen")
    program.play({"key": "escape"})
    check(get_sources(edits.look()) == after, "nothing changes")

    for item, changed in (("Regen A", [True, False]), ("Regen B", [False, True]), ("Regen Both", [True, True])):
        before = get_sources(edits.view)
        edits.edit(*editor_click(item), text=item)
        after = get_sources(edits.view)
        check([a != b for a, b in zip(before, after)] == changed, f"{item} makes {changed} anew")
        check([a["synth"] for a in before] == [b["synth"] for b in after], f"{item} keeps the synths")

    edits.edit(*choose("A", NO_SYNTH), text="no synth for A")
    check(get_sources(edits.view)[0] is None and get_sources(edits.view)[1] is not None, "A is empty")
    check(read_choice(program, "A") == NO_SYNTH, "its list says so")
    disabled = [is_disabled(edits.view, label) for label in ("Regen A", "Regen B", "Regen Both")]
    check(disabled == [True, False, False], f"only Regen A is disabled: {disabled}")
    before = get_sources(edits.view)
    edits.edit(*editor_click("Regen Both"), text="Regen Both with an empty slot")
    check(get_sources(edits.view)[0] is None and get_sources(edits.view)[1] != before[1], "it makes B anew")
    edits.edit(*choose("B", NO_SYNTH), text="no synth for B")
    disabled = [is_disabled(edits.view, label) for label in ("Regen A", "Regen B", "Regen Both")]
    check(disabled == [True, True, True], "both empty: every Regen is disabled")

    edits.edit(*choose("A", "Birdr"), text="a synth for A")
    edits.edit(*choose("B", "Clonkr"), text="a synth for B")
    edits.look({"key": "l"})
    disabled = [is_disabled(edits.view, label) for label in ("Regen A", "Regen B", "Regen Both")]
    check("sources" in get_tab(edits.view)["locked"] and disabled == [True, True, True], "locked sources: every Regen is disabled")
    edits.edit(*choose("A", "Zappr"), text="another synth for A, locked")
    check(get_sources(edits.view)[0]["synth"] == "Zappr", "the list passes the lock")
    edits.look({"key": "l"})
    check(not any(is_disabled(edits.view, label) for label in ("Regen A", "Regen B", "Regen Both")), "unlocked: every Regen is enabled")


def check_mix_follows(group, program, edits):
    mixed = get_sources(edits.view)
    edits.edit({"key": "r"}, text="the key R")
    check(get_sources(edits.view) != mixed, "Randomize makes another mix")
    check([read_choice(program, letter) for letter in "AB"] == [source["synth"] for source in get_sources(edits.view)], "the lists follow it")
    edits.edit(*select_sound(edits.view, 0), text="another sound of the list")
    check([read_choice(program, letter) for letter in "AB"] == [source["synth"] for source in get_sources(edits.view)], "the lists follow the selection")

    # A sound of another tab has no generator
    edits.look(*choose("A", NO_SYNTH))
    edits.look(click_tab("Cracker"), {"wait": {"tab": "Fractr"}})
    sound = selected_name(edits.view)
    edits.edit(command_click("Mix this sound"), {"wait": {"tab": "Mixr"}}, text="Mix this sound")
    source = get_sources(edits.view)[0]
    check((source["synth"], source["name"], "generator" in source) == ("Fractr", sound, False), "the sound is in slot A")
    check(read_choice(program, "A") == "Fractr", "its list shows the synth")
    program.play(hover("Synth A", "Bfxr/Header"), {"wait": {"item": f"Cracker - {sound}"}, "timeout_s": 5})
    disabled = [is_disabled(edits.view, label) for label in ("Regen A", "Regen B", "Regen Both")]
    check(disabled == [True, False, False], f"there is no Regen for it: {disabled}")
    before = get_sources(edits.view)
    edits.edit(*editor_click("Regen Both"), text="Regen Both with it")
    after = get_sources(edits.view)
    check(after[0] == before[0] and after[1] != before[1], "it stays and B is new")


def check_editors(group):
    program = group.start("editors")
    edits = Edits(program)
    edits.look(click_tab("Jingles"), {"wait": {"tab": "Jinglr"}})
    program.play(hover("echo.lock", "Bfxr/Parameters"))
    program.screenshot("jinglr_100")
    check_seed_field(group, program, edits)
    check_reseed(program, edits)
    check_seed_follows(group, program, edits)
    check_locked_seeds(group, edits)
    edits.look(click_tab("Mixfxr"), {"wait": {"tab": "Mixr"}})
    check_mix_editor(group, program, edits)
    program.screenshot("mixr_100")
    check_mix_follows(group, program, edits)
    program.screenshot("mixr_mixed_100")
    check(program.quit() == 0, "the exit code is 0 after quit")

    large = group.start("editors_large", "--scale", "2")
    large.play(click_tab("Jingles"), {"wait": {"tab": "Jinglr"}}, IDLE)
    large.play(hover("Play on change", "Bfxr/Volume"))
    large.screenshot("jinglr_200")
    view = large.play()
    panel = get_panels(view)["Header"]
    check(all(panel[0] <= item["rect"][0] and item["rect"][2] <= panel[2] for item in get_items(view, "Header")), "200 percent: the phrase editor fits the width")
    large.play(click_tab("Mixfxr"), {"wait": {"tab": "Mixr"}}, IDLE)
    large.screenshot("mixr_200")
    view = large.play()
    panel = get_panels(view)["Header"]
    check(all(panel[0] <= item["rect"][0] and item["rect"][2] <= panel[2] for item in get_items(view, "Header")), "200 percent: the mix editor fits the width")
    large.play(click("Synth A", "Bfxr/Header"))
    large.screenshot("mixr_list_200")
    large.play({"key": "escape"}, *choose("B", "Glitchr"), IDLE)
    check(get_sources(large.play())[1]["synth"] == "Glitchr", "200 percent: the last synth of a list can be chosen")
    check(large.quit() == 0, "the exit code is 0 after quit")


GROUPS = {
    "shell": check_shell,
    "inputs": check_inputs,
    "files": check_files,
    "waveform": check_waveform,
    "transition": check_transition,
    "commands": check_commands,
    "editors": check_editors,
}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--bfxr", default=default_bfxr(), help="executable (repository-root relative or absolute)")
    parser.add_argument("--cwd", help="working directory of the program (default: a new temporary one)")
    for name in GROUPS:
        parser.add_argument(f"--only-{name}", action="append_const", dest="only", const=name, help="run this group")
    parser.add_argument("--packaged", action="store_true", help="the executable is that of a release package")
    parser.add_argument("--without-synth", action="append", default=[], help="a synth that the program was built without")
    args = parser.parse_args()
    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(errors="replace") # a path may hold what the encoding of a pipe does not
    global PACKAGED
    PACKAGED = args.packaged
    TABS[:] = [tab for tab in TABS if tab[0] not in args.without_synth]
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

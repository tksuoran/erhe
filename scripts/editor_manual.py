#!/usr/bin/env python3
"""Builds the manual of the editor, one HTML file with its pictures inside, from doc/editor_manual.md.

    python3 scripts/editor_manual.py [--editor <path>] [--output <file>] [--work <dir>]

Plays what the text tells with the mouse and the keys of a headless editor and takes the pictures there, so it needs an
editor that is built from the same commit, pandoc and Pillow, but no display. It fails when a step does not do what the
text says, and when the text names a window, a button or a key that the editor has not shown.
"""
import argparse
import concurrent.futures
import io
import json
import math
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import threading
import time
from pathlib import Path

from PIL import Image, ImageChops, ImageDraw, ImageFont

import editor_build
from erhe_mcp import McpClient
from manual_common import Manual_error, check_pandoc, encode_rendered_picture, write_manual

ROOT           = Path(__file__).resolve().parent.parent
SOURCE         = ROOT / "doc" / "editor_manual.md"
DEFAULT_OUTPUT = ROOT / "build" / "editor_manual" / "manual.html"
MAX_PAGE_SIZE  = 8 * 1024 * 1024

# What a package has, so that the Asset Browser lists no file of the clone (RESOURCES of src/editor/CMakeLists.txt)
RESOURCES = ["editor/kit_shape_templates", "editor/kit_shapes", "editor/polyhedra", "editor/shaders", "editor/texture_graph", "fonts", "shaders"]

WINDOW_SIZE   = [1840, 1040] # a picture of the whole window fits 1:1 into a browser on a screen of 1920 pixels
FONT_SIZE     = 25 # as a UI Font Size of 20 on a display with a scale of 125 %, which a headless editor does not have
DISPLAY_SCALE = 1.25
UI_SCALE      = FONT_SIZE / 16
UI_SETTINGS   = {
    "imgui": {"font_size": FONT_SIZE, "material_design_font_size": FONT_SIZE, "icon_font_size": FONT_SIZE},
    "icons": {"small_icon_size": 20, "large_icon_size": 40}
}
WAIT_S        = 120
WINDOW_CTRL   = "super" if sys.platform == "darwin" else "ctrl" # of a click or key in an ImGui window: Command on a Mac, where Control and a click are a right click
CALL_S        = 900 # of one call, which waits for up to 150 frames: a runner that draws in software makes a few in a second
PLAY_LAYOUT   = {"Physics": 0.085} # shares of the window: Play is in view
WIDE_LAYOUT   = dict(PLAY_LAYOUT, **{"Scene Hierarchy [1]": 0.165, "Operations": 0.158, "Properties": 0.25}) # the text of the side windows fits, for pictures that have them
IMPORTED_FILE = "SM_Deccer_Cubes_Textured.glb"
SAVED_NAME    = "First Scene" # as the text tells

HIERARCHY = "Scene Hierarchy [1]"
MENU_BAR  = "##MainMenuBar"
DEFAULT_SCENE_ITEMS = ["tetrahedron", "octahedron", "icosahedron", "dodecahedron", "cuboctahedron", "cube", "floor"]


# ------------------------------------------------------------------------------------------------------------------------
# The program
# ------------------------------------------------------------------------------------------------------------------------

class Seen:
    """What the running editors have shown: the names that the text may use."""

    def __init__(self):
        self.lock     = threading.Lock()
        self.names    = set()
        self.keys     = {} # by command
        self.pictures = {} # name: (file as bytes, size)

    def add_label(self, label):
        """A label as the screen has it, and without what the editor adds to it."""
        name = re.sub(r"^\* ", "", label) # a property with a value of its own
        self.names.add(re.sub(r" \[\d+\]$", "", name)) # Scene Hierarchy [1]
        self.names.add(name)
        self.names.add(re.sub(r"\.\w+$", "", name))    # one of several widgets of a property
        self.names.add(re.sub(r" ['\"].*$", "", name)) # Load scene '<path>', Delete "cube"


class Editor:
    """One editor without a window. Whatever it shows after a step adds to what was seen."""

    def __init__(self, seen, executable, directory, name):
        self.seen = seen
        self.name = name
        self.step = "start"
        run       = directory / "run"
        self.user = directory / "user"
        make_resource_root(run, WIDE_LAYOUT if name == "first session" else PLAY_LAYOUT)
        self.user.mkdir(parents=True)
        environment = dict(editor_build.check_environment(), ERHE_AUTOMATED_TEST="0") # its banner would be in the pictures; --headless has no input anyway
        self.log    = Path(editor_build.log_path(str(self.user), environment))
        self.process, port = editor_build.launch_editor(
            str(executable), ["--commands", "config/editor/commands.json"], str(run), environment, str(directory / "stderr.txt"),
            mode_arguments=["--headless"], user_directory=str(self.user)
        )
        self.client = McpClient(port)
        self.shot   = directory / "screenshot.png"

    def stop(self):
        try:
            editor_build.stop_editor(self.process, self.client.port)
        except RuntimeError as error:
            raise Manual_error(f"'{self.name}', after the step '{self.step}': {error}") from None

    def fail(self, reason):
        try:
            self.client.call("capture_screenshot", {"path": str(self.shot.with_name("failure.png"))}) # stays with --work
        except (RuntimeError, OSError):
            pass # the editor is gone, which the reason tells
        raise Manual_error(f"in the editor '{self.name}' the step '{self.step}' failed: {reason}")

    def call(self, tool, **arguments):
        deadline = time.monotonic() + WAIT_S
        while True:
            try:
                return self.client.call(tool, arguments, CALL_S)
            except (RuntimeError, OSError) as error:
                if "a scene save is in progress" not in str(error) or time.monotonic() > deadline:
                    self.fail(error)
            self.client.call("wait_frames", {"frames": 1}) # until the save is done, which takes the other calls again

    def check(self, condition, reason):
        if not condition:
            self.fail(reason)

    def frames(self, count=5):
        self.call("wait_frames", frames=count)

    def wait(self, condition, what):
        """The first true value of condition(), which is asked once in some frames."""
        deadline = time.monotonic() + WAIT_S
        while True:
            value = condition()
            if value:
                return value
            if time.monotonic() > deadline:
                self.fail(f"{what} did not happen in {WAIT_S} s")
            self.frames(2)

    def settle(self):
        """Until the work of the last step is done and shown."""
        self.wait(lambda: self.call("get_async_status")["idle"], "the end of the background work")
        self.frames(10)
        self.look()

    # What is on the screen

    def windows(self):
        return [window for window in self.call("get_imgui_windows")["windows"] if window["active"]]

    def items(self, window=None, visible_only=False):
        arguments = {"window": window} if window else {}
        return [
            dict(item, name=item.get("display_label") or item.get("label") or "")
            for item in self.call("get_imgui_items", visible_only=visible_only, limit=10000, **arguments)["items"]
        ]

    def look(self):
        """Adds everything that is shown to what was seen."""
        items, windows = self.items(), self.windows()
        with self.seen.lock:
            for window in windows:
                if not window["child"] or window["docked"]:
                    self.seen.add_label(window["display_name"])
            for item in items:
                self.seen.add_label(item["name"])

    def has_window(self, name):
        return any(name in (window["name"], window["display_name"]) and not window["hidden"] for window in self.windows())

    def place(self, *windows):
        """The rectangle around these windows."""
        shown = {window["name"]: window for window in self.windows()}
        for name in windows:
            self.check(name in shown, f"the window {name} is not shown")
        rects = [shown[name] for name in windows]
        return (round(min(r["x"] for r in rects)), round(min(r["y"] for r in rects)),
                round(max(r["x"] + r["width"] for r in rects)), round(max(r["y"] + r["height"] for r in rects)))

    def viewport(self, index=0):
        return [viewport for viewport in self.call("get_viewports")["viewports"] if viewport["kind"] == "window"][index]

    def viewport_place(self):
        """The drawn part of the first viewport."""
        v = self.viewport()
        return v["x"], v["y"], v["x"] + v["width"], v["y"] + v["height"]

    def around(self, point, half_width, half_height=None):
        """A place around a point, moved into the viewport."""
        x0, y0, x1, y1 = self.viewport_place()
        half_height    = half_height or half_width
        x = min(max(point[0], math.ceil(x0) + half_width), math.floor(x1) - half_width)
        y = min(max(point[1], math.ceil(y0) + half_height), math.floor(y1) - half_height)
        return x - half_width, y - half_height, x + half_width, y + half_height

    # The mouse and the keys

    def click(self, name, window=None, prefix=False, **arguments):
        """Clicks an item by the name it shows, scrolled into view."""
        def find():
            found = [item for item in self.items(window) if (item["name"].startswith(name) if prefix else item["name"] == name)]
            return found[arguments.get("index", 0)] if len(found) > arguments.get("index", 0) else None
        item     = self.wait(find, f"the item '{name}'")
        with self.seen.lock:
            self.seen.add_label(item["name"]) # a menu that has just opened was not there at the last look
        selector = {"window": item["window"], "id": item["id"]}
        if not item["status"]["visible"]:
            self.call("imgui_scroll_to_item", align="center", **selector)
        self.call("imgui_click", **selector, **{key: value for key, value in arguments.items() if key != "index"})
        self.frames()
        self.look()

    def menu(self, *path):
        """Clicks through the menu bar, as Commands > File > Load Scene, and closes what is left open."""
        self.click(path[0], MENU_BAR)
        for depth, name in enumerate(path[1:]):
            self.click(name, f"{path[depth]}###Menu_{depth:02}")
        self.close_menus()

    def is_menu_open(self):
        return any("###Menu_" in window["name"] or window["name"].startswith(("##Popup", "##Combo")) for window in self.windows())

    def close_menus(self):
        if self.is_menu_open():
            self.leave() # an entry under the pointer would open its submenu again
        for _ in range(8):
            if not self.is_menu_open():
                return
            self.key("escape")
        self.fail("a menu stays open")

    def key(self, key, *modifiers, frames=1):
        self.call("key_press", key=key, modifiers=list(modifiers), hold_frames=frames)
        self.frames()

    def press(self, point, button="left", *modifiers, double=False):
        self.call("mouse_click", x=point[0], y=point[1], button=button, modifiers=list(modifiers), double=double)
        self.frames()
        self.look()

    def drag(self, start, end, button="left", *modifiers, hold=False):
        self.call("mouse_drag", **{"from": list(start), "to": list(end), "button": button, "modifiers": list(modifiers), "frames": 40, "hold": hold})
        self.frames(10)

    def hover(self, point):
        """A wheel turn of nothing moves the pointer."""
        self.call("mouse_wheel", x=point[0], y=point[1], dy=0.00001)
        self.frames(10)

    def leave(self):
        """The pointer to the empty end of the menu bar: no tooltip, no hotbar, nothing lit up."""
        self.hover((WINDOW_SIZE[0] - 300, 8))

    def rest(self):
        """The pointer into the corner of the viewport, where the hotbar is shown and what is under the pointer is not seen."""
        x0, y0, x1, y1 = self.viewport_place()
        self.hover((x1 - 4, y0 + 4))

    def enter_text(self, text):
        self.key("a", WINDOW_CTRL)
        self.call("type_text", text=text)
        self.frames()
        self.key("enter")

    # The scene

    def row(self, name, window=HIERARCHY):
        """A row of a tree: a point on its name. The wheel looks for one that the window does not show, first down and then up."""
        def find():
            return next((item for item in reversed(self.items(window, visible_only=True)) if item["name"] == name), None)
        x0, y0, x1, y1 = self.place(window)
        for turn in [-3] * 10 + [3] * 20:
            if find():
                break
            self.call("mouse_wheel", x=(x0 + x1) // 2, y=(y0 + y1) // 2, dy=turn)
            self.frames(10)
        item = self.wait(find, f"the row '{name}' in {window}")
        return round(item["x"] + min(70 * UI_SCALE, item["width"] / 2)), round(item["center_y"])

    def open_row(self, name, window=HIERARCHY):
        x, y = self.row(name, window)
        item = next(item for item in reversed(self.items(window, visible_only=True)) if item["name"] == name)
        self.press((round(item["x"] + 10), y))

    def nodes(self):
        return [node for node in self.call("get_scene_nodes", scene_name=self.viewport()["scene"])["nodes"] if node["show_in_ui"] and "position" in node]

    def node(self, name):
        node = next((node for node in self.nodes() if node["name"] == name and node["type"] == "Mesh"), None)
        self.check(node, f"the scene has no '{name}'")
        return node

    def mesh(self, name):
        return self.call("get_node_details", scene_name=self.viewport()["scene"], node_name=name)["mesh"]

    def position(self, name):
        return self.node(name)["position"]

    def node_names(self):
        return [node["name"] for node in self.nodes() if node["type"] == "Mesh"]

    def selected(self):
        return [item["name"] for item in self.call("get_selection")["items"]]

    def camera(self):
        return self.viewport()["camera_world_from_camera"]

    def project(self, position):
        """The point of the window where the first viewport shows a place of the scene."""
        v      = self.viewport()
        m      = v["camera_world_from_camera"]
        offset = [position[i] - m[12 + i] for i in range(3)]
        x, y, z = (sum(offset[i] * m[4 * column + i] for i in range(3)) for column in range(3))
        self.check(z < 0, "the place is behind the camera")
        scale  = v["height"] / 2 / math.tan(v["camera_fov_y"] / 2)
        return round(v["x"] + v["width"] / 2 + scale * x / -z), round(v["y"] + v["height"] / 2 - scale * y / -z)

    def select(self, name, *modifiers):
        self.press(self.project(self.position(name)), "left", *modifiers)
        self.check(name in self.selected(), f"the click has selected {self.selected()}, not {name}")

    def select_row(self, name):
        if self.selected():
            self.clear_selection() # a click on a selected row would do that and no more
        self.press(self.row(name))
        self.check(self.selected() == [name], f"the click on the row has selected {self.selected()}, not {name}")

    def clear_selection(self):
        self.rest()
        self.key("escape")
        self.check(not self.selected(), "Escape does not clear the selection")

    def handle(self, name):
        handles = {handle["handle"]: (round(handle["x"]), round(handle["y"])) for handle in self.call("get_transform_handles")["handles"]}
        self.check(name in handles, f"there is no handle {name}; there are {', '.join(handles)}")
        return handles[name]

    def active_tool(self):
        return self.call("get_input_state")["active_tool"]

    def tool(self, key, name):
        self.rest()
        self.key(key)
        self.check(self.active_tool() == name, f"the key {key} chooses the tool {self.active_tool()}, not {name}")

    def moved(self, name, before):
        return math.dist(self.position(name), before)

    # Pictures

    def take(self, area=None):
        self.look()
        self.call("capture_screenshot", path=str(self.shot))
        with Image.open(self.shot) as image:
            image = image.convert("RGB")
        self.shot.unlink()
        return image.crop(area) if area else image

    def picture(self, name, image=None):
        """Keeps an image, or the whole window as it is."""
        self.check(not self.is_menu_open(), f"a menu is open in the picture {name}")
        data = encode_rendered_picture(image or self.take())
        with self.seen.lock:
            if name in self.seen.pictures:
                raise Manual_error(f"two pictures are named {name}")
            self.seen.pictures[name] = data


def make_resource_root(directory, shares):
    """A directory that the editor takes for its package: the shipped resources and a configuration of its own."""
    (directory / "res" / "editor").mkdir(parents=True)
    for path in RESOURCES:
        editor_build.link(str(ROOT / "res" / path), str(directory / "res" / path))
    # The committed files: those of the clone may have settings of the user
    archive = subprocess.run(["git", "-C", str(ROOT), "archive", "--format=tar", "HEAD", "--", "config/editor"], stdout=subprocess.PIPE, check=True)
    with tarfile.open(fileobj=io.BytesIO(archive.stdout)) as tar:
        tar.extractall(directory)
    path   = directory / "config" / "editor" / "window.json"
    window = json.loads(path.read_text(encoding="utf-8"))
    path.write_text(json.dumps(dict(window, size=WINDOW_SIZE)), encoding="utf-8")
    path   = directory / "config" / "editor" / "default_layout.json"
    layout = json.loads(path.read_text(encoding="utf-8"))
    for placement in layout["placements"]:
        if placement["window"] in shares:
            placement["fraction"] = shares[placement["window"]]
    path.write_text(json.dumps(layout), encoding="utf-8")
    path = directory / "config" / "editor" / "text_renderer.json" # the text in the scene
    text = json.loads(path.read_text(encoding="utf-8"))
    path.write_text(json.dumps(dict(text, font_size=round(text["font_size"] * DISPLAY_SCALE))), encoding="utf-8")
    path     = directory / "config" / "editor" / "editor_settings.json"
    settings = json.loads(path.read_text(encoding="utf-8"))
    for group, values in UI_SETTINGS.items():
        settings[group].update(values)
    path.write_text(json.dumps(settings), encoding="utf-8")


def make_strip(images, labels=None, columns=None, gap=6):
    """Images of one size side by side, each with its label in the corner."""
    columns       = columns or len(images)
    width, height = images[0].size
    strip         = Image.new("RGB", (columns * (width + gap) - gap, math.ceil(len(images) / columns) * (height + gap) - gap), (251, 250, 247))
    font          = ImageFont.truetype(str(ROOT / "res" / "fonts" / "SourceSansPro-Regular.otf"), 22)
    for index, image in enumerate(images):
        x, y = (index % columns) * (width + gap), (index // columns) * (height + gap)
        strip.paste(image, (x, y))
        if labels:
            draw = ImageDraw.Draw(strip)
            box  = draw.textbbox((x + 10, y + 6), labels[index], font=font)
            draw.rectangle((x, y, box[2] + 10, box[3] + 8), fill=(20, 22, 24))
            draw.text((x + 10, y + 6), labels[index], font=font, fill=(235, 235, 235))
    return strip


# ------------------------------------------------------------------------------------------------------------------------
# The pictures, in groups that run side by side
# ------------------------------------------------------------------------------------------------------------------------

def add_default_scene(e):
    e.click("Add Default Scene", "Operations")
    e.settle()
    e.check(set(DEFAULT_SCENE_ITEMS) <= set(e.node_names()), f"Add Default Scene gives {', '.join(e.node_names())}")
    e.leave()


def drop_brush(e, name, point):
    e.drag(e.row(name), point)
    e.settle()
    e.check(name in e.node_names(), f"the brush {name} is not placed")


def pictures_of_first_session(new_editor):
    """The steps of the chapter "A first session", in its order."""
    e = new_editor("first session")

    e.step = "1 start"
    keys   = e.call("list_input_bindings")["commands"]
    e.seen.keys.update({command["command"]: [re.sub(r" \(.*\)$", "", label) for label in command["default_labels"]] for command in keys})
    e.leave()
    e.picture("start")

    e.step = "2 default scene"
    add_default_scene(e)
    e.picture("default-scene")

    e.step = "3 look around"
    x0, y0, x1, y1 = e.viewport_place()
    middle         = ((x0 + x1) // 2, (y0 + y1) // 2)
    aside          = (x0 + 300, y0 + 200)
    seen_from      = e.camera()

    def moves(what):
        nonlocal seen_from
        e.frames(60)
        now = e.camera()
        e.check(math.dist(now, seen_from) > 0.05, f"{what} does not move the camera")
        seen_from = now
    e.drag(aside, (aside[0] + 120, aside[1] - 30), "right")
    moves("a drag with the right button")
    for key in "asdwqe":
        e.key(key, frames=40 if key == "a" else 20)
        moves(f"the key {key}")
    e.call("mouse_wheel", x=middle[0], y=middle[1], dy=1)
    moves("the wheel")

    e.step = "4 select"
    e.select("octahedron")
    e.hover(aside)
    e.key("f")
    moves("F")
    e.call("mouse_wheel", x=middle[0], y=middle[1], dy=-16)
    moves("the wheel")
    e.rest()
    e.check(e.active_tool() == "physics", f"the tool at the start is {e.active_tool()}")
    e.picture("selected")

    e.step = "5 move"
    e.tool("1", "move")
    before = e.position("octahedron")
    grip   = e.handle("Translate Y")
    e.drag(grip, (grip[0], grip[1] - 110))
    lifted = e.position("octahedron")
    e.check(lifted[1] - before[1] > 0.1 and abs(lifted[0] - before[0]) < 0.001, "the green arrow does not lift the octahedron")
    e.rest()
    e.picture("moved", e.take(e.place("Properties", "Transform", e.viewport()["title"])))

    e.step = "6 undo and redo"
    images = []
    for key, wanted in (("z", before), ("y", lifted)):
        e.key(key, "ctrl")
        e.settle()
        e.check(e.moved("octahedron", wanted) < 0.001, f"Ctrl+{key.upper()} gives another place")
        images.append(e.take(e.around(((x0 + x1) // 2, (y0 + y1) // 2), 380, 330)))
    e.picture("undo-redo", make_strip(images, ["After Ctrl+Z", "After Ctrl+Y"]))

    e.step = "7 subdivide"
    corners = e.mesh("octahedron")["vertex_count"]
    e.click("Catmull-Clark", "Operations")
    e.settle()
    e.check(e.mesh("octahedron")["vertex_count"] > corners, "Catmull-Clark changes nothing")
    e.rest()
    e.picture("subdivided", e.take(e.place("Operations", "Properties", e.viewport()["title"])))

    e.step = "8 place a brush"
    e.clear_selection()
    e.open_row("Brushes")
    floor = e.project([-0.35, 0.0, 1.1])
    e.drag(e.row("torus"), floor, hold=True)
    e.picture("brush-drag")
    e.call("mouse_release", button="left")
    e.settle()
    e.check("torus" in e.node_names(), "the brush torus is not placed")
    e.open_row("Brushes")
    e.open_row("Materials")
    ring = e.position("torus")
    e.press(e.project([ring[0] - 0.25, ring[1], ring[2]])) # on the ring, to know the point for the material
    e.check(e.selected() == ["torus"], f"the click on the ring has selected {e.selected()}")
    e.clear_selection()
    e.drag(e.row("Gold"), e.project([ring[0] - 0.25, ring[1], ring[2]]))
    e.settle()
    e.check("Gold" in e.mesh("torus")["materials"], "the torus is not of gold")
    e.leave()
    e.picture("gold")
    e.open_row("Materials")

    e.step = "9 physics"
    places = {name: e.position(name) for name in ("octahedron", "torus")}
    image  = e.take(e.viewport_place())
    e.click("Play", "Physics")
    e.frames(150)
    e.check(e.moved("octahedron", places["octahedron"]) > 0.1, "the octahedron does not fall")
    e.check(e.moved("torus", places["torus"]) > 0.1, "the torus does not fall over")
    e.leave()
    e.picture("physics", make_strip([image.resize((800, 800), Image.LANCZOS), e.take(e.viewport_place()).resize((800, 800), Image.LANCZOS)], ["Before Play", "After a few seconds"]))
    e.click("Revert", "Physics")
    e.settle()
    e.check(all(e.moved(name, place) < 0.001 for name, place in places.items()), "Revert does not give the places back")

    e.step = "10 save"
    e.press(e.row("Default Scene"), "right")
    e.click("Rename")
    e.enter_text(SAVED_NAME)
    e.wait(lambda: e.viewport()["scene"] == SAVED_NAME, "the new name of the scene")
    e.menu("Commands", "File", "Save glTF (erhe)")
    e.open_row("editor", "Asset Browser")
    e.open_row("scenes", "Asset Browser")
    file_name = f"{SAVED_NAME}.glb"
    e.row(file_name, "Asset Browser")
    e.settle()
    e.check((e.user / "res" / "editor" / "scenes" / file_name).is_file(), "the saved file is not in the user's directory")
    e.leave()
    e.picture("saved", e.take(e.place("Asset Browser", HIERARCHY)))

    e.step = "10 open"
    items = set(e.node_names())
    e.press(e.row(SAVED_NAME), "right")
    e.click("Close")
    e.wait(lambda: not e.call("list_scenes")["scenes"], "the end of the scene")
    e.settle()
    e.check(not e.viewport()["scene"], "the viewport is not empty without its scene")
    e.press(e.row(file_name, "Asset Browser"), "right")
    e.click("Load scene", prefix=True)
    e.wait(lambda: e.call("list_scenes")["scenes"], "the scene of the file")
    e.settle()
    e.frames(60)
    e.check(set(e.node_names()) == items, f"the opened scene has {', '.join(e.node_names())}")
    e.select_row("octahedron")
    seen_from = e.camera()
    e.rest()
    e.key("f")
    moves("F in the opened scene")
    e.picture("opened")
    records = {path.suffix for path in (e.user / "res" / "editor" / "scenes").iterdir()}
    e.check({".glb", ".erhe_editor"} <= records, f"the files beside the scene are {', '.join(records)}")

    e.step = "save under a name that is there"
    e.menu("Commands", "Create", "Scene")
    e.wait(lambda: len(e.call("list_scenes")["scenes"]) == 2, "the new scene")
    e.settle()
    window = next(w["name"] for w in e.windows() if w["name"].startswith("Scene Hierarchy") and any(i["name"] == "Scene 1" for i in e.items(w["name"])))
    e.press(e.row("Scene 1", window), "right")
    e.click("Rename")
    e.enter_text(SAVED_NAME)
    e.menu("Commands", "File", "Save glTF (erhe)")
    e.click("Cancel", next(i["window"] for i in e.wait(lambda: [i for i in e.items() if i["name"] == "Overwrite"], "the question about the file")))


def pictures_of_the_screen(new_editor):
    e = new_editor("screen")

    e.step = "four views"
    add_default_scene(e)
    e.menu("Window", "Open Four View")
    e.settle()
    e.frames(60)
    titles = [v["title"] for v in e.call("get_viewports")["viewports"] if v["kind"] == "window"]
    e.check(len(titles) == 4, f"there are {len(titles)} viewports")
    e.leave()
    e.picture("four-view", e.take(e.place(*titles)))
    for camera in ("Top", "Front", "Right"): # below the rows that the window shows
        e.row(camera)
        e.look()
    own, *others = [v for v in e.call("get_viewports")["viewports"] if v["kind"] == "window"]
    e.check(all(own["x"] >= v["x"] and own["y"] >= v["y"] for v in others), "the view from before is not at the bottom right")
    for viewport in others:
        x0, y0, x1, y1 = e.place(viewport["title"])
        e.press((x1 - round(12 * UI_SCALE), y0 + round(9 * UI_SCALE))) # the cross at the end of the tabs
    e.settle()
    e.check(e.viewport()["width"] > own["width"] * 1.5, "the view from before does not get the place back")

    e = new_editor("chapters")
    add_default_scene(e)
    x0, y0, x1, y1 = e.viewport_place()
    middle         = ((x0 + x1) // 2, (y0 + y1) // 2)
    bar            = e.viewport()["title"]

    e.step = "hotbar"
    e.rest()
    place = (x0 + 235, y1 - 48, x1 - 235, y1)
    shown = e.take(place)
    e.picture("hotbar", shown)
    e.leave()
    gone = e.take(place)

    def is_hidden(): # the picture has noise of a step or two
        return max(high for _, high in ImageChops.difference(e.take(place), gone).getextrema()) < 16
    e.check(max(high for _, high in ImageChops.difference(shown, gone).getextrema()) > 64, "the hotbar stays when the pointer leaves the viewport")
    e.rest()
    e.key("space")
    e.check(is_hidden(), "Space does not hide the hotbar")
    e.leave()
    e.rest()
    e.check(is_hidden(), "the hidden hotbar comes back with the pointer")
    e.key("space")
    e.check(not is_hidden(), "Space does not show the hotbar again")

    e.step = "physics drag"
    e.check(e.active_tool() == "physics", "the physics tool is not the one of the start")
    before = e.position("dodecahedron")
    e.click("Play", "Physics")
    grip = e.project(before)
    e.drag(grip, (grip[0] - 150, grip[1] - 180), "right", hold=True)
    e.frames(20)
    e.check(e.position("dodecahedron")[1] - before[1] > 0.1, "a drag with the right button does not lift the dodecahedron")
    e.call("mouse_release", button="right")
    e.frames(60)
    e.click("Stop", "Physics")
    e.settle()
    e.check(e.moved("dodecahedron", before) > 0.1, "Stop does not keep the result")
    e.rest()
    e.key("z", "ctrl")
    e.settle()
    e.check(e.moved("dodecahedron", before) < 0.001, "undo does not take the play back")

    e.step = "camera"
    for what, action in (
        ("Alt and the right button",  lambda: e.drag(middle, (middle[0] + 60, middle[1]), "right", "menu")),
        ("Alt and the middle button", lambda: e.drag(middle, (middle[0] - 60, middle[1]), "middle", "menu")),
    ):
        before = e.camera()
        action()
        e.check(math.dist(e.camera(), before) > 0.01, f"{what} do not move the camera")
        e.key("escape")
    e.press((x1 - 80, y0 + 80)) # the axes of the navigation gizmo are no items
    e.frames(60)
    for icon, window in (("ViewportSceneAndCamera", "Scene and Camera"), ("ViewportVisualStyle", "Visual Style")):
        item = next(item for item in e.items(bar) if (item.get("label") or "").endswith("##" + icon))
        e.press((round(item["center_x"]), round(item["center_y"])))
        e.check(e.has_window(window), f"the window {window} does not open")
        e.leave()
        e.key("escape")
    e.key("f1")
    e.settle()
    e.check(len([v for v in e.call("get_viewports")["viewports"] if v["kind"] == "window"]) == 2, "F1 opens no viewport")

    e = new_editor("objects")
    add_default_scene(e)
    x0, y0, x1, y1 = e.viewport_place()
    middle         = ((x0 + x1) // 2, (y0 + y1) // 2)

    e.step = "selection"
    e.select("tetrahedron")
    e.select("dodecahedron", "ctrl")
    e.check(len(e.selected()) == 2, "Ctrl and a click do not add to the selection")
    e.clear_selection()
    e.key("escape", "shift")
    e.check(len(e.selected()) == 2, "Shift+Escape does not give the selection back")
    e.clear_selection()

    e.step = "handles"
    e.select("dodecahedron")
    for key, tool in (("1", "move"), ("2", "rotate"), ("3", "scale")):
        e.tool(key, tool) # all handles show at the start, and those of a tool go away when another one is chosen after it
    images = []
    for key, tool, group in (("1", "move", "Translate"), ("2", "rotate", "Rotate"), ("3", "scale", "Scale")):
        e.tool(key, tool)
        shown = {handle["handle"].split()[0] for handle in e.call("get_transform_handles")["handles"]}
        e.check(shown == {group}, f"the tool {tool} shows the handles {', '.join(shown)}")
        images.append(e.take(e.around(e.project(e.position("dodecahedron")), 196, 215)))
    e.picture("handles", make_strip(images, ["Move", "Rotate", "Scale"]))

    e.step = "transform values"
    e.tool("1", "move")
    before = e.position("dodecahedron")
    e.click("Translation.x", "Transform", double=True)
    e.enter_text("1.2")
    e.settle()
    e.check(abs(e.position("dodecahedron")[0] - 1.2) < 0.001, "the typed number is not the place")
    e.rest()
    e.key("z", "ctrl")
    e.settle()
    e.check(e.moved("dodecahedron", before) < 0.001, "undo does not take the number back")
    def snapped_move(step, how, *modifiers):
        grip = e.handle("Translate X")
        e.drag(grip, (grip[0] - 77, grip[1]), "left", *modifiers)
        x = e.position("dodecahedron")[0]
        e.check(abs(x / step - round(x / step)) < 0.001 and abs(x - before[0]) > 0.05, f"with {how} the place is {x}")
        e.key("z", "ctrl")
        e.settle()
    snapped_move(0.1, "Ctrl", "ctrl")
    e.click("Move Snap")
    snapped_move(0.1, "Move Snap")
    e.click("Move Snap Value")
    e.click("0.25 m")
    snapped_move(0.25, "Move Snap Value 0.25 m")
    e.click("Move Snap Value")
    e.click("0.1 m")
    e.click("Move Snap")
    e.tool("2", "rotate")
    e.click("Rotate Snap")
    grip = e.handle("Rotate Y")
    e.drag(grip, (grip[0] - 77, grip[1]))
    w = e.call("get_transform_rotation")["quaternion_xyzw"][3]
    turn = math.degrees(2.0 * math.acos(min(abs(w), 1.0)))
    e.check(abs(turn / 15.0 - round(turn / 15.0)) < 0.01 and turn > 1.0, f"with Rotate Snap the turn is {turn}")
    e.key("z", "ctrl")
    e.settle()
    e.click("Rotate Snap")
    e.tool("1", "move")

    e.step = "copies"
    e.rest()
    e.key("d", "ctrl")
    e.settle()
    e.check("dodecahedron Copy" in e.node_names(), "Ctrl+D makes no copy")
    e.key("z", "ctrl")
    e.settle()
    e.check(e.selected() == ["dodecahedron"], "the original is not selected after Ctrl+D")
    e.key("c", "ctrl")
    e.clear_selection()
    e.press(e.project([0.2, 0.0, 1.5]), "right")
    e.click("Paste", prefix=True)
    e.settle()
    e.check(e.node("dodecahedron Copy")["parent"] == "floor", "the pasted copy is no child of the floor")
    e.key("z", "ctrl")
    e.settle()
    e.select("dodecahedron")
    e.key("delete")
    e.settle()
    e.check("dodecahedron" not in e.node_names(), "Delete does not delete")
    e.key("z", "ctrl")
    e.settle()

    e.step = "brush tool"
    e.clear_selection()
    e.open_row("Brushes")
    e.press(e.row("cone"))
    e.tool("4", "brush")
    e.press(e.project([0.2, 0.0, 1.3]), "right")
    e.settle()
    e.check("cone" in e.node_names(), "the brush tool places nothing")
    e.rest()
    e.key("z", "ctrl")
    e.settle()
    e.open_row("Brushes")
    e.tool("1", "move")
    e.clear_selection()

    e.step = "change the hotbar"
    e.menu("Window", "Inventory")
    e.settle()

    def place_of(slot):
        item = e.wait(lambda: next((item for item in e.items("Inventory") if item["name"] == f"Inventory hotbar slot {slot}"), None), f"the hotbar slot {slot}")
        return round(item["x"]) + 8, round(item["center_y"]) # the window is narrow at first: the next place covers the rest

    def in_hotbar():
        return [(slot["kind"], slot["tool"]) for slot in e.call("get_inventory_slots")["hotbar"]]
    first = in_hotbar()
    e.drag(place_of(1), place_of(2))
    e.settle()
    e.check(in_hotbar()[:2] == [first[1], first[0]], "a drag from one place to another does not exchange them")
    e.drag(place_of(1), place_of(2))
    e.settle()
    e.check(in_hotbar() == first, "a second drag does not bring the first order back")
    last = len(first)
    e.press(place_of(last), "right")
    e.settle()
    e.check(in_hotbar()[-1][0] == "empty", "a right-click does not empty a place")
    e.open_row("Brushes")
    e.drag(e.row("torus"), place_of(last))
    e.settle()
    e.check(in_hotbar()[-1][0] == "brush", "a brush cannot be dragged to the hotbar")
    e.open_row("Brushes")
    e.menu("Window", "Inventory")
    e.clear_selection()

    e.step = "create window"
    e.menu("Window", "Create")
    left, top, _, _ = e.place("Create")
    e.drag((left + 20, top + 9), (x0 + 30, y0 + 30)) # floats over the viewport
    _, _, right, bottom = e.place("Create")
    e.drag((right - 5, bottom - 5), (x0 + 415, y0 + 720))
    e.clear_selection()
    e.click("Torus", "Create")
    last = next(item for item in e.items("Create") if item["name"] == "Minor Steps")
    e.call("imgui_scroll_to_item", window=last["window"], id=last["id"], align="nearest")
    e.frames()
    for size, value in (("Major Radius", "0.25"), ("Minor Radius", "0.08")):
        item = next(item for item in e.items("Create") if item["name"] == size)
        e.press((round(item["x"] + 40), round(item["center_y"])), "left", WINDOW_CTRL)
        e.enter_text(value)
    e.leave()
    e.picture("create", e.take(e.place(e.viewport()["title"])))
    e.click("Create Instance", "Create")
    e.settle()
    e.check("Torus" in e.node_names(), "Create Instance makes nothing")
    e.menu("Window", "Create")


def pictures_of_operations(new_editor):
    e = new_editor("operations")

    e.step = "a cube to work on"
    e.open_row("Brushes")
    e.open_row("Platonic Solids")
    drop_brush(e, "cube", e.project([0.0, 0.0, 0.7]))
    e.open_row("Brushes") # closes it: its rows have the names of the items
    e.select("cube")
    e.rest()
    e.key("f")
    e.frames(80)
    middle = e.project(e.position("cube"))
    e.drag(middle, (middle[0] - 180, middle[1] + 60), "right", "menu") # around the point under the pointer
    e.call("mouse_wheel", x=middle[0], y=middle[1], dy=-16)
    e.frames(60)
    item = next(item for item in e.items(e.viewport()["title"]) if (item.get("label") or "").endswith("##ViewportVisualStyle"))
    e.press((round(item["center_x"]), round(item["center_y"])))
    e.click("Edge Lines", "Visual Style")
    e.leave()
    e.picture("visual-style", e.take(e.place("Visual Style")))
    e.rest()
    e.key("escape")

    e.step = "operations of one mesh"
    images = []
    labels = ["Cube", "Catmull-Clark", "Sqrt3", "Kis", "Dual", "Ambo", "Truncate", "Chamfer"]
    for name in labels:
        e.select_row("cube")
        if name != "Cube":
            e.click(name, "Operations")
            e.settle()
        e.clear_selection()
        e.leave()
        images.append(e.take(e.around(e.project([0.0, 0.125, 0.7]), 230)))
        if name != "Cube":
            e.check(images[-1].tobytes() != images[0].tobytes(), f"{name} changes nothing")
            e.rest()
            e.key("z", "ctrl")
            e.settle()
    e.picture("operations", make_strip([image.resize((300, 300), Image.LANCZOS) for image in images], labels, columns=4))

    e.step = "Booleans"
    e.open_row("Brushes")
    drop_brush(e, "octahedron", e.project([0.0, 0.25, 0.7])) # on the top of the cube
    e.open_row("Brushes")
    e.select_row("octahedron")
    e.tool("1", "move")
    e.click("Translation.y", "Transform", double=True)
    e.enter_text("0.28")
    e.settle()
    images = []
    labels = ["Two shapes", "Union", "Difference", "Intersection"]
    for name in labels:
        e.select_row("octahedron")
        e.press(e.row("cube"), "left", WINDOW_CTRL)
        e.check(e.selected() == ["octahedron", "cube"], f"selected are {e.selected()}")
        if name != "Two shapes":
            e.menu("Commands", "Geometry", "CSG", name)
            e.settle()
            e.check(e.node_names().count("cube") == 1 and "octahedron" not in e.node_names(), f"{name} leaves {', '.join(e.node_names())}")
        e.clear_selection()
        e.leave()
        images.append(e.take(e.around(e.project([0.0, 0.2, 0.7]), 295)))
        if name != "Two shapes":
            e.rest()
            e.key("z", "ctrl")
            e.settle()
    e.picture("booleans", make_strip([image.resize((300, 300), Image.LANCZOS) for image in images], labels))

    e.step = "settings"
    e.menu("Window", "Settings")
    e.click("User Interface", "Settings")
    e.leave()
    x0, y0, x1, y1 = e.place("Settings")
    e.drag((x1 - 5, y1 - 5), (x1 + 80, min(y1 + 250, WINDOW_SIZE[1] - 40)))
    e.leave()
    x0, y0, x1, y1 = e.place("Settings")
    e.picture("settings", e.take((x0, y0, x1, round(max(item["y"] + item["height"] for item in e.items("Settings") if item["name"] == "Editor Settings")) + 8)))
    width = e.place("Operations")[2] - e.place("Operations")[0]
    for size, factor in ((str(FONT_SIZE + 5), (FONT_SIZE + 5) / FONT_SIZE), (str(FONT_SIZE), 1.0)):
        e.click("UI Font Size", "Settings", double=True)
        e.enter_text(size)
        e.frames(60)
        x0, _, x1, _ = e.place("Operations")
        e.check(abs((x1 - x0) / width - factor) < 0.05, f"with the UI Font Size {size} the windows are {(x1 - x0) / width:.2f} times as wide")
    e.click("User Interface", "Settings")
    e.click("Graphics", "Settings")
    e.click("Edit", "Settings")
    e.look()
    e.click("High")
    e.click("Edit", "Settings")
    e.click("Medium")
    e.click("Graphics", "Settings")
    e.menu("Window", "Settings")
    e.menu("Help", "Input Bindings")
    x0, y0, x1, y1 = e.place("Input Bindings")
    e.drag((x1 - 5, y1 - 5), (x1 + 290, y1 - 5)) # wide enough for the names
    e.leave()
    e.picture("input-bindings", e.take(e.place("Input Bindings")))
    e.click("+", "Input Bindings", index=2)
    e.key("f9")
    e.check(any(item["name"] == "OK" for item in e.items("Edit Binding")), "the window for a new key does not open")
    e.click("OK", "Edit Binding")
    changed = [command for command in e.call("list_input_bindings")["commands"] if command["modified"]]
    e.check(len(changed) == 1 and "F9" in changed[0]["binding_labels"], "the new key is not taken")
    e.click("Reset All", "Input Bindings")
    e.menu("Window", "Input Bindings")

    e.step = "what else is in the editor"
    e.rest()
    for window in ("Level Kit", "Geometry Graph", "Texture Graph", "Material Maker Import", "Timeline", "Animation"):
        e.menu("Window", window)
        e.rest() if window == "Level Kit" else e.frames(20)
        e.settle()
        e.check(e.has_window(window), f"the window {window} does not open")
        if window == "Level Kit":
            e.leave()
            e.picture("level-kit", e.take(e.place("Level Kit")))
        e.menu("Window", window)
    e.menu("Window", "Create")
    e.click("Terrain", "Create")
    e.click("Face", e.viewport()["title"])
    e.click("Object", e.viewport()["title"])
    e.menu("Window", "Create")
    e.press(e.row("Default Scene"), "right")
    e.click("Create")
    e.click("Graph Mesh")
    e.settle()
    e.press(e.row("Graph Mesh"), "right")
    e.click("Open Editor")
    e.settle()
    e.check(e.has_window("Geometry Graph [2]") or e.has_window("Geometry Graph"), "the editor of the graph does not open")
    e.click("File", MENU_BAR)
    e.close_menus()

    e.step = "import a file of another program"
    assets = e.user / "res" / "editor" / "assets"
    assets.mkdir(parents=True, exist_ok=True)
    shutil.copy(ROOT / "res" / "editor" / "assets" / IMPORTED_FILE, assets)
    e.click("Scan", "Asset Browser")
    e.open_row("editor", "Asset Browser")
    e.open_row("assets", "Asset Browser")
    e.press(e.row(IMPORTED_FILE, "Asset Browser"), "right")
    e.click("Import", prefix=True)
    e.settle()
    e.row(IMPORTED_FILE)


GROUPS = [pictures_of_first_session, pictures_of_the_screen, pictures_of_operations]


def take_pictures(executable, work):
    """Everything that the editors show, from all groups."""
    seen = Seen()

    def run(group):
        editors = []

        def new_editor(name):
            for editor in editors: # one at a time in a group: two groups run side by side
                editor.stop()
            editor = Editor(seen, executable, work / name.replace(" ", "_"), name)
            editors.append(editor)
            return editor
        try:
            group(new_editor)
        except Manual_error:
            raise
        except Exception as error:
            step = f"the step '{editors[-1].step}' of '{editors[-1].name}'" if editors else group.__name__
            raise Manual_error(f"{step}: {type(error).__name__}: {error}") from error
        finally:
            for editor in editors:
                editor.stop()

    with concurrent.futures.ThreadPoolExecutor(2) as executor: # two editors fit into the memory of a small GPU
        futures = [executor.submit(run, group) for group in GROUPS]
        try:
            for future in concurrent.futures.as_completed(futures):
                future.result()
        except BaseException:
            executor.shutdown(wait=False, cancel_futures=True) # those that have not begun
            raise
    return seen


# ------------------------------------------------------------------------------------------------------------------------
# The text
# ------------------------------------------------------------------------------------------------------------------------

MODIFIERS = {"Alt", "Ctrl", "Shift"}

# Those that the chapters use; the table of the text has a row for each. The Input Bindings window has them all.
LISTED_COMMANDS = {
    "Fly_camera.turn_camera", "Fly_camera.move_forward", "Fly_camera.move_backward", "Fly_camera.move_left", "Fly_camera.move_right",
    "Fly_camera.move_up", "Fly_camera.move_down", "Fly_camera.tumble", "Fly_camera.track", "Fly_camera.zoom_camera", "Fly_camera.frame",
    "Selection.viewport_select", "Selection.clear", "Selection.restore", "Selection.cut", "Selection.copy", "Selection.duplicate", "Selection.delete",
    "Clipboard.paste", "Viewport.context_menu", "undo", "redo", "Hotbar.toggle_visibility", *(f"Hotbar.activate_slot_{slot}" for slot in range(1, 11)),
    "Brush_tool.insert", "Physics_tool.drag", "Physics.toggle_play", "Physics.revert", "Scene_views.open_new_viewport_scene_view",
}


def build(arguments, work):
    executable = (ROOT / arguments.editor).resolve()
    if not executable.is_file():
        raise Manual_error(f"there is no {executable}: build the editor, or name it with --editor")
    check_pandoc()
    version = subprocess.run([str(executable), "--version"], capture_output=True, text=True, check=True).stdout.strip()
    text    = SOURCE.read_text(encoding="utf-8")
    seen    = take_pictures(executable, work)
    keys    = {command: names for command, names in seen.keys.items() if names}
    write_manual(text, SOURCE, arguments.output, version, seen.pictures, {}, seen.names, keys, work, MODIFIERS, set(keys) - LISTED_COMMANDS, MAX_PAGE_SIZE,
                 wiki=arguments.wiki and ("Editor-Manual", arguments.wiki, None))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", type=Path, default=Path(editor_build.default_editor()), help="the program (default: ERHE_EDITOR, or that of a build tree)")
    parser.add_argument("--output", type=Path, default=DEFAULT_OUTPUT, help="the HTML file (default: build/editor_manual/manual.html)")
    parser.add_argument("--work", type=Path, help="directory for the runs, which stays with their logs (default: a temporary one that is removed)")
    parser.add_argument("--wiki", type=Path, metavar="CLONE", help="also write the manual as a page of the GitHub wiki into this clone of it")
    arguments = parser.parse_args()
    try:
        if arguments.work:
            shutil.rmtree(arguments.work / "runs", ignore_errors=True)
            (arguments.work / "runs").mkdir(parents=True)
            build(arguments, (arguments.work / "runs").resolve())
        else:
            with tempfile.TemporaryDirectory(prefix="editor_manual_") as directory:
                build(arguments, Path(directory).resolve())
    except Manual_error as error:
        print(f"editor_manual.py: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())

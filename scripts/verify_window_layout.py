"""The dock layout of the editor window while a verify script runs (doc/testing.md "Verify scripts")."""

import json
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from erhe_mcp import DEFAULT_TIMEOUT_S  # noqa: E402


class Window_layout:
    """The editor window's dock layout during the run: the primary viewport and, in columns of two at its left, the
    windows the running group needs. No window floats, and a window no group needs is closed, so the viewport is
    as large as the group allows (set_window_layout)."""

    COLUMN_FRACTION = 0.2
    HIERARCHY = "Scene Hierarchy"

    def __init__(self, editor):
        self.editor = editor
        self.raw_call = editor.call
        self.windows = None  # the shown windows' titles beside the viewport; None before the first apply
        self.hidden = False  # a check hid a window of the layout since the last apply
        self.hierarchies = False
        self.column_fraction = self.COLUMN_FRACTION
        self.undeclared = []
        try:
            self.raw_call("set_window_layout", {"placements": [{"window": "(no such window)"}]})
            titles = []
        except RuntimeError as error:
            titles = json.loads(str(error).split("failed: ", 1)[1])["titles"]
        # Tool windows by the name the checks use: the title before its "###" id. Viewport windows are not laid out here.
        self.titles = {title.split("###")[0]: title for title in titles if "###Viewport_window" not in title}
        editor.window_layout = self
        editor.call = self.call
        wait_scene = editor.wait_scene

        def wait_scene_and_close_floating(name, timeout=600.0):
            wait_scene(name, timeout)
            self.close_floating()
        editor.wait_scene = wait_scene_and_close_floating

    def apply(self):
        """At most two columns left of the viewport (it keeps 60 % of the width), the windows stacked in them."""
        placements = [{"window": "$primary_viewport"}]
        count = len(self.windows)
        columns = [self.windows[:(count + 1) // 2], self.windows[(count + 1) // 2:]] if count > 2 else [self.windows]
        for column in columns:
            for row, name in enumerate(column):
                if row == 0:
                    placements.append({"window": self.titles[name], "target": "$primary_viewport", "direction": "left", "fraction": self.column_fraction})
                else:
                    placements.append({"window": self.titles[name], "target": self.titles[column[row - 1]], "direction": "down",
                                       "fraction": (len(column) - row) / len(column)})
        self.raw_call("set_window_layout", {"placements": placements})
        self.hidden = False
        self.raw_call("wait_frames", {"frames": 2})

    def set(self, names, column_fraction=COLUMN_FRACTION):
        if column_fraction != self.column_fraction:
            self.column_fraction = column_fraction
            self.windows = None
        # "Scene Hierarchy" in a group's list: the hierarchy window of each scene the group creates is docked.
        self.hierarchies = self.HIERARCHY in names
        names = [name for name in names if name != self.HIERARCHY]
        if (names != self.windows) or self.hidden:
            self.windows = names
            self.apply()
        self.undeclared = []

    def ensure(self, name, declared=False):
        if (name in self.titles) and (name not in self.windows):
            self.windows.append(name)
            if not declared:
                self.undeclared.append(self.HIERARCHY if name.startswith(self.HIERARCHY) else name)
            self.apply()

    def close_floating(self):
        """Hides the shown windows the layout does not hold: a new scene's hierarchy window opens floating over the
        viewport, or as a tab where ImGui remembers one of its name. A check that addresses one by name gets it docked."""
        scenes = set(self.editor.scene_names())
        for window in self.raw_call("get_imgui_windows").get("windows", []):
            name = window.get("display_name", "")
            if ((not window.get("active")) or (not name) or ("/" in name) or ("##" in window.get("name", ""))
                    or name.startswith("erhe root window") or (name in scenes) or (name == "Viewport") or (name in self.windows)):
                continue
            self.titles.setdefault(name, name)
            if name.startswith(self.HIERARCHY) and self.hierarchies:
                self.ensure(name, declared=True)
            else:
                self.raw_call("set_window_visibility", {"title": self.titles[name], "visible": False})

    def call(self, tool, arguments=None, timeout_s=DEFAULT_TIMEOUT_S):
        """Editor.call: a window a call shows, or addresses by name, is docked first; a hide undocks it."""
        arguments = arguments or {}
        if tool == "set_window_visibility":
            # A window of the layout is hidden and shown in its dock place; another one is docked when it is shown.
            if arguments.get("visible", True):
                self.ensure(arguments.get("title", ""))
            elif arguments.get("title", "").split("###")[0] in self.windows:
                self.hidden = True
        elif isinstance(arguments.get("window"), str) and ("##" not in arguments["window"]):
            self.ensure(arguments["window"])  # a menu or popup is named with its "###" id, a window by its title
        return self.raw_call(tool, arguments, timeout_s)

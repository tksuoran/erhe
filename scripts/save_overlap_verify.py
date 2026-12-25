#!/usr/bin/env python3
"""A scene save holds every node while the editor changes its own nodes in the scene.

The hotbar quad and the Brush tool preview are children of the scene root that the
main thread moves while the save's worker writes the file (doc/editor/scene_serialization.md
"Saving in the background"). For a glTF scene and, when the editor is built with
USD, a USD scene, with groups:

  leave  a camera drag holds the save back until its button is released; in the next
         frame the pointer is outside the viewport, and the hotbar quad leaves the
         scene root's children
  brush  the pointer moves over the scene and out of the view until the save ends,
         with a brush active: its preview is taken out of the children and added again
  paint  the Paint tool drags over a box while the save runs: the drag is refused and no
         vertex changes; the same drag paints once the save has ended

What one save meets depends on timing, so each group saves --rounds times. A round counts only
when a pointer move, or the paint drag, came between two readings of the save as "running".

Every file of these groups must hold every node the script made, and the same other nodes as a
file saved with the pointer at rest.

  unreadable  in an editor of its own with a mesh memory budget of 1 MiB, the triangle data of an imported mesh is
              released and its file moved away: the save fails, names the mesh and leaves the old file as it was; a Merge leaves both nodes

    py -3 scripts/save_overlap_verify.py [--editor <path> | --port N] [--rounds 4] [--nodes 2000] [--only-gltf | --only-usd] [--only-overlap | --only-unreadable]

Launches a headless editor, or drives the one on --port. One PASS/FAIL line per check, the count of
incomplete files, exit code 1 when any check fails.
"""

import argparse
import itertools
import json
import os
import re
import struct
import sys
import tempfile

from erhe_mcp import check_true, report, wait_for_save
from prepared_asset_verify import Editor, add_editor_arguments, editor_client, make_workdir

BRUSH = "Overlap Brush"
BATCH_SIZE = 200
PAINT_SETTING_KEYS = ("paint_mode", "paints", "radius", "strength", "target", "blend", "channel")

USD_SCENE = """#usda 1.0
(
    defaultPrim = "World"
    metersPerUnit = 1
    upAxis = "Y"
)

def Xform "World"
{
}

def Material "Paint"
{
    token outputs:surface.connect = </Paint/Surface.outputs:surface>

    def Shader "Surface"
    {
        uniform token info:id = "UsdPreviewSurface"
        color3f inputs:diffuseColor = (0.5, 0.5, 0.5)
        token outputs:surface
    }
}
"""


def names_in(path):
    """The node names of a .glb, the prim names of a .usda."""
    with open(path, "rb") as handle:
        data = handle.read()
    if data[:4] == b"glTF":
        length = struct.unpack("<I", data[12:16])[0]
        return [node.get("name", "") for node in json.loads(data[20:20 + length])["nodes"]]
    return re.findall(r'^\s*(?:def|over|class)\s+(?:\w+\s+)?"([^"]+)"', data.decode("utf-8"), re.MULTILINE)


def write_grid(path, size=100):
    """A .glb of one mesh "grid" of size * size * 2 triangles, more than the budget of the unreadable group holds."""
    row = size + 1
    positions = b"".join(struct.pack("<3f", x / size, 0.0, y / size) for y in range(row) for x in range(row))
    normals = struct.pack("<3f", 0.0, 1.0, 0.0) * (row * row)
    corners = [(y * row + x) for y in range(size) for x in range(size)]
    indices = b"".join(struct.pack("<6I", c, c + row, c + 1, c + 1, c + row, c + row + 1) for c in corners)
    document = {
        "asset": {"version": "2.0"}, "scene": 0, "scenes": [{"nodes": [0]}], "nodes": [{"name": "grid", "mesh": 0}],
        "meshes": [{"name": "grid", "primitives": [{"attributes": {"POSITION": 0, "NORMAL": 1}, "indices": 2}]}],
        "accessors": [
            {"bufferView": 0, "componentType": 5126, "count": row * row, "type": "VEC3", "min": [0, 0, 0], "max": [1, 0, 1]},
            {"bufferView": 1, "componentType": 5126, "count": row * row, "type": "VEC3"},
            {"bufferView": 2, "componentType": 5125, "count": size * size * 6, "type": "SCALAR"}
        ],
        "bufferViews": [
            {"buffer": 0, "byteOffset": 0, "byteLength": len(positions)},
            {"buffer": 0, "byteOffset": len(positions), "byteLength": len(normals)},
            {"buffer": 0, "byteOffset": len(positions) + len(normals), "byteLength": len(indices)}
        ],
        "buffers": [{"byteLength": len(positions) + len(normals) + len(indices)}]
    }
    text = json.dumps(document).encode()
    text += b" " * (-len(text) % 4)
    data = positions + normals + indices
    with open(path, "wb") as handle:
        handle.write(struct.pack("<4sII", b"glTF", 2, 12 + 8 + len(text) + 8 + len(data)))
        handle.write(struct.pack("<I4s", len(text), b"JSON") + text)
        handle.write(struct.pack("<I4s", len(data), b"BIN\0") + data)


def read_file(path):
    with open(path, "rb") as handle:
        return handle.read()


def drag_button(pressed):
    return {"type": "mouse_button", "button": "middle", "pressed": pressed, "modifiers": ["menu"] if pressed else []}


class Session:
    def __init__(self, client, directory, args, editor=None):
        self.client = client
        self.editor = editor # the one this script launched for the unreadable group
        self.directory = directory
        self.args = args
        self.incomplete = 0

    def call(self, tool, arguments=None):
        return self.client.call(tool, arguments or {}, 600.0)

    def frames(self, count=10):
        self.call("wait_frames", {"frames": count})

    def settle(self):
        """Returns once get_async_status reads idle in three consecutive frames."""
        count = 0
        for _ in range(6000):
            status = self.call("get_async_status")
            idle = status.get("idle", False) and all(status.get(field, 0) == 0 for field in ("pending_scene_commits", "queued_operations", "asset_loads"))
            count = (count + 1) if idle else 0
            if count >= 3:
                return
            self.frames(1)
        raise RuntimeError("the editor does not become idle")

    def has_usd(self):
        path = os.path.join(self.directory, "probe.usda")
        with open(path, "w", encoding="utf-8") as handle:
            handle.write(USD_SCENE)
        try:
            answer = self.call("describe_usd_file", {"path": path})
        except RuntimeError as error:
            return "USD support not built" not in str(error)
        return "USD support not built" not in str(answer)

    def scene_names(self):
        return {scene["name"] for scene in self.call("list_scenes")["scenes"]}

    def open_scene(self, file_format):
        before = self.scene_names()
        if file_format == "glb":
            self.call("create_scene")
        else:
            path = os.path.join(self.directory, "overlap_source.usda")
            with open(path, "w", encoding="utf-8") as handle:
                handle.write(USD_SCENE)
            self.call("load_scene", {"path": path})
        for _ in range(600):
            self.frames(1)
            new = self.scene_names() - before
            if new:
                self.frames()
                return new.pop()
        raise RuntimeError(f"no new {file_format} scene appeared")

    def viewport(self, scene):
        return next(v for v in self.call("get_viewports")["viewports"] if v.get("scene") == scene)

    def save_state(self, job):
        return self.call("get_save_status", {"job_id": job["job_id"]}).get("state")

    def undo_depth(self):
        return len(self.call("get_undo_redo_stack")["undo"])

    def during_save(self, job, act):
        """Calls act() until the save has ended; how many of the calls lay between two readings of it as running."""
        count = 0
        state = self.save_state(job)
        while state not in ("done", "failed"):
            act()
            before, state = state, self.save_state(job)
            count += 1 if (before == "running") and (state == "running") else 0
        return count

    @staticmethod
    def moves(points, first_frame=0):
        """One pointer position per frame."""
        return [{"type": "mouse_move", "x": x, "y": y, "frame": first_frame + index} for index, (x, y) in enumerate(points)]

    def move(self, points):
        self.call("inject_input_events", {"events": self.moves(points)})

    def run(self, file_format):
        print(f"\n== {file_format} ==")
        others = self.run_group(file_format, "rest", 0, None)
        for group in ("leave", "brush", "paint"):
            for index in range(self.args.rounds):
                self.run_group(file_format, group, index, others)

    def run_group(self, file_format, group, index, others):
        """One save of a new scene, so that the editor's node starts in front of the nodes the script makes. Returns the
        other names in the file."""
        scene = self.open_scene(file_format)
        self.call("set_window_visibility", {"title": self.viewport(scene)["title"], "visible": True, "focus": True})
        self.frames()
        self.call("create_shape", {"scene_name": scene, "shape": "box", "size": [1.0, 1.0, 1.0], "name": BRUSH, "add_brush": True,
                                   "position": [0.0, 0.5, 0.0], "motion_mode": "none"})
        self.frames()
        viewport = self.viewport(scene)

        def at(x, y):
            return (viewport["x"] + x * viewport["width"], viewport["y"] + y * viewport["height"])

        outside = (2.0, 2.0)
        sweep   = [outside] + [at(0.3 + 0.05 * i, 0.55 + 0.02 * i) for i in range(4)] + [outside]
        tool    = self.call("get_input_state")["active_tool"]
        paint_settings = self.call("get_paint_brush_settings")
        paint_drag     = [{"type": "mouse_move", "x": at(0.5, 0.5)[0], "y": at(0.5, 0.5)[1], "frame": 0},
                          {"type": "mouse_button", "button": "left", "pressed": True, "frame": 2}]
        paint_drag    += self.moves([at(0.5 + 0.005 * i, 0.5) for i in range(1, 5)], 3)
        paint_drag    += [{"type": "mouse_button", "button": "left", "pressed": False, "frame": 8}]
        if group == "brush":
            self.call("set_tool_asset", {"tool": "brush", "scene_name": scene, "name": BRUSH})
            self.call("set_active_tool", {"tool": "brush"})
        if group == "paint":
            self.call("set_paint_brush_settings", {"paint_mode": "brush", "paints": "weight", "radius": 2.0, "strength": 1.0, "target": 0.25,
                                                   "blend": "mix", "channel": "r"})
            self.call("set_active_tool", {"tool": "paint"})
        self.move([at(0.45, 0.6), at(0.5, 0.4), at(0.45, 0.6)])
        self.frames()
        made = [f"made_{number:05}" for number in range(self.args.nodes)]
        for first in range(0, len(made), BATCH_SIZE):
            self.call("batch", {"calls": [
                {"tool": "create_node", "arguments": {"scene_name": scene, "name": name}} for name in made[first:first + BATCH_SIZE]
            ]})
        # A save of the nodes alone can end within a few frames.
        grid = os.path.join(self.directory, "long_grid.glb")
        if not os.path.isfile(grid):
            write_grid(grid, 400)
        self.call("import_gltf", {"scene_name": scene, "path": grid})
        self.settle()
        path = os.path.join(self.directory, f"{group}_{index}.{file_format}")
        label = f"{file_format} {group} {index}"
        moves = 0
        if group == "rest":
            job = self.client.save("save_scene", {"scene_name": scene, "path": path})
        elif group == "paint":
            depth  = self.undo_depth()
            job    = self.call("save_scene", {"scene_name": scene, "path": path})
            moves  = self.during_save(job, lambda: self.call("inject_input_events", {"events": paint_drag}))
            job    = wait_for_save(self.call, job)
            self.settle()
            # The last drag can be pressed after the save has ended, and paints then.
            painted = self.undo_depth() - depth
            check_true(f"{label}: the paint drags during the save add no undo entry", (moves >= 2) and (painted <= 1), f"{moves} drags, {painted} entries")
            depth  = self.undo_depth()
            self.call("inject_input_events", {"events": paint_drag})
            self.frames(20)
            self.settle()
            after  = self.call("get_paint_brush_settings").get("last_stroke") or {}
            check_true(f"{label}: the same drag paints after the save", bool(after.get("recorded")) and (self.undo_depth() == depth + 1), json.dumps(after))
        else:
            points = [outside] if (group == "leave") else sweep
            # A held camera drag keeps the save back; it starts as the button is released, and the next frame finds the
            # pointer outside the viewport.
            self.call("inject_input_events", {"events": [drag_button(True)] + self.moves([at(0.45 + 0.002 * i, 0.6) for i in range(6)], 1)})
            self.frames()
            check_true(f"{label}: a camera drag is held", bool(self.call("get_input_state")["active_mouse_command"]))
            job = self.call("save_scene", {"scene_name": scene, "path": path})
            self.frames()
            check_true(f"{label}: the save waits for the drag", self.save_state(job) not in ("running", "done", "failed"), str(self.save_state(job)))
            self.call("inject_input_events", {"events": [drag_button(False)] + self.moves(points, 1)})
            cycle = itertools.cycle(points)
            moves = self.during_save(job, lambda: self.move([next(cycle)])) # one frame each, so that some lie within a short save
            job = wait_for_save(self.call, job)
        if group != "rest":
            check_true(f"{label}: the pointer moved while the save ran", moves > 0, f"{moves} times")
        if group in ("brush", "paint"):
            self.call("set_active_tool", {"tool": tool})
        if group == "paint":
            self.call("set_paint_brush_settings", {key: paint_settings[key] for key in PAINT_SETTING_KEYS})
        check_true(f"{label}: the save reports success", (job.get("state") == "done") and bool(job.get("saved")), str(job.get("error", "")))
        found = names_in(path) if os.path.isfile(path) else []
        found_set = set(found)
        missing = [name for name in made if name not in found_set]
        self.incomplete += 1 if missing else 0
        check_true(f"{label}: the file holds every node", not missing, f"{len(missing)} missing {missing[:4]}")
        check_true(f"{label}: no node is written twice", len([name for name in found if name.startswith("made_")]) == len(made) - len(missing))
        other = sorted(name for name in found if not name.startswith("made_"))
        check_true(f"{label}: no editor node is in the file", (others is None) or (other == others), f"{other[:8]}")
        self.call("close_scene", {"scene_name": scene})
        self.frames()
        return other

    def check_merge(self, scene):
        """A Merge that cannot read a source's triangle data leaves both nodes in the scene."""
        self.call("create_shape", {"scene_name": scene, "shape": "box", "size": [1.0, 1.0, 1.0], "name": "Box", "motion_mode": "none"})
        self.settle()
        ids = {node["name"]: node["id"] for node in self.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
        self.call("select_items", {"scene_name": scene, "ids": [ids["Box"], ids["grid"]]})
        reply = self.call("Geometry.Merge")
        check_true("the Merge command ran", "executed successfully" in json.dumps(reply), json.dumps(reply))
        self.settle()
        refusal = "Merge refused: the triangle data of mesh 'grid' cannot be read"
        check_true("the Merge is refused for the mesh whose file is away", refusal in self.editor.read_log(), refusal)
        names = {node["name"] for node in self.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
        check_true("merge without the source file leaves both nodes in the scene", {"Box", "grid"} <= names, str(sorted(names & {"Box", "grid"})))

    def run_unreadable(self, file_format):
        print(f"\n== {file_format}, unreadable triangle data ==")
        scene = self.open_scene(file_format)
        source = os.path.join(self.directory, f"grid_{file_format}.glb")
        path = os.path.join(self.directory, f"unreadable.{file_format}")
        write_grid(source)
        self.call("import_gltf", {"scene_name": scene, "path": source})
        self.settle()
        first = self.client.save("save_scene", {"scene_name": scene, "path": path})
        check_true(f"{file_format}: a save with the source file in place reports success", bool(first.get("saved")), str(first.get("error", "")))
        before = read_file(path)
        check_true(f"{file_format}: the file holds the mesh", "grid" in names_in(path))
        os.rename(source, source + ".moved")
        second = wait_for_save(self.call, self.call("save_scene", {"scene_name": scene, "path": path}))
        error = str(second.get("error", ""))
        check_true(f"{file_format}: a save without the source file fails", (second.get("state") == "failed") and not second.get("saved"), str(second.get("state")))
        check_true(f"{file_format}: the error names the mesh and its file", ("'grid" in error) and (os.path.basename(source) in error), error)
        log_line = next((line for line in self.editor.read_log().splitlines() if error and (error.splitlines()[0] in line) and ("] [E] [" in line)), "")
        check_true(f"{file_format}: the log has the error at level error", log_line != "")
        check_true(f"{file_format}: the old file is as it was", read_file(path) == before)
        if file_format == "glb":
            self.check_merge(scene)
        os.rename(source + ".moved", source)
        third = self.client.save("save_scene", {"scene_name": scene, "path": path})
        check_true(f"{file_format}: a save with the source file back reports success", bool(third.get("saved")), str(third.get("error", "")))


def run_formats(args, session, run):
    if args.only_usd:
        print("[SKIP] glb: --only-usd", flush=True)
    else:
        run("glb")
    if args.only_gltf:
        print("[SKIP] usda: --only-gltf", flush=True)
    else:
        if session.has_usd():
            run("usda")
        else:
            print("[SKIP] usda: this editor is built without USD (ERHE_USD_LIBRARY=none)", flush=True)


def run_unreadable_group(args, directory):
    workdir = make_workdir(directory, "unreadable")
    path = os.path.join(workdir, "config", "editor", "editor_settings.json")
    with open(path, encoding="utf-8") as handle:
        settings = json.load(handle)
    settings.setdefault("load", {})["mesh_memory_budget_mib"] = 1
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(settings, handle, indent=4)
    editor = Editor(args.editor, workdir)
    try:
        session = Session(editor.client, directory, args, editor)
        run_formats(args, session, session.run_unreadable)
    finally:
        editor.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    add_editor_arguments(parser)
    parser.add_argument("--rounds", type=int, default=4, help="saves of each group for each format")
    parser.add_argument("--nodes", type=int, default=2000, help="nodes made before each save")
    parser.add_argument("--only-gltf", action="store_true")
    parser.add_argument("--only-usd", action="store_true")
    parser.add_argument("--only-overlap", action="store_true")
    parser.add_argument("--only-unreadable", action="store_true", help="launches its own editor, so not with --port")
    args = parser.parse_args()
    incomplete = 0
    with tempfile.TemporaryDirectory(prefix="erhe_save_overlap_") as directory:
        if not args.only_unreadable:
            with editor_client(args) as client:
                session = Session(client, directory, args)
                run_formats(args, session, session.run)
                incomplete = session.incomplete
        else:
            print("[SKIP] rest, leave, brush, paint: --only-unreadable", flush=True)
        if args.only_overlap:
            print("[SKIP] unreadable: --only-overlap", flush=True)
        elif args.port != 0:
            print("[SKIP] unreadable: it launches its own editor, so not with --port", flush=True)
        else:
            run_unreadable_group(args, directory)
    print(f"\n{incomplete} incomplete files")
    return report()


if __name__ == "__main__":
    sys.exit(main())

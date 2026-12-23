#!/usr/bin/env python3
"""Verification of editing kit shapes as geometry graphs (doc/plans/level_kit_graph_shapes.md D6) over MCP.

Each headless editor runs in a working directory with its own copy of the files of res/editor/kit_shapes.

  edit  Edit Shape in the Level Kit window and Save in the Geometry Graph window: the placed pieces of every open scene, the
        thumbnail and the holders of values follow; undo; files that give no shape or do not fit the placed pieces; a
        directory that cannot be written; the edits a scene close and an exit leave; the prepared assets of a later session

Usage: python3 scripts/kit_shape_graph_verify.py [--only-edit] [--editor PATH] [--cwd DIR] [--screenshot PATH]
A passed run removes its working directory; a failed one keeps it and prints its path. Exit code 0 = pass.
"""

import argparse
import json
import os
import shutil
import stat
import statistics
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
import kit_shape_files_verify as files  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402
from prepared_asset_verify import check  # noqa: E402
from schematic_verify import Schematic, add_value, slot_of  # noqa: E402

REPO_ROOT = pav.REPO_ROOT
SHAPE = "basic.block"
CODE_SHAPE = "basic.floor_slab"
KIT_WINDOW = "Level Kit"
GRAPH_WINDOW = "Geometry Graph"
PIECES = [
    {"shape": SHAPE, "name": "plain", "position": [0.0, 0.0, 0.0]},
    {"shape": SHAPE, "name": "wide", "position": [4.0, 0.0, 0.0], "parameters": {"width": 2.0, "seed": 7}},
    {"shape": SHAPE, "name": "same", "position": [8.0, 0.0, 0.0]},
    {"shape": "architecture.wall", "name": "wall", "position": [0.0, 0.0, 6.0]},
]
BLOCK_COUNT = 500


def make_workdir(work, name):
    workdir, kit_shapes = files.make_workdir(work, name)
    source = os.path.join(REPO_ROOT, "res", "editor", "kit_shapes")
    for file_name in os.listdir(source):
        shutil.copyfile(os.path.join(source, file_name), os.path.join(kit_shapes, file_name))
    return workdir, kit_shapes


def read_json(path):
    with open(path, encoding="utf-8") as file:
        return json.load(file)


class Shape_session:
    """The shape's graph as the Geometry Graph window shows it."""

    def __init__(self, editor):
        self.editor = editor

    def graph(self):
        return self.editor.call("get_geometry_graph")

    def level(self):
        return self.graph()["level"]

    def nodes(self, type_name):
        return [node for node in self.graph()["nodes"] if node["type"] == type_name]

    def output(self):
        return self.nodes("shape_output")[0]

    def input(self, name):
        return next(node for node in self.nodes("group_input") if node["parameters"]["name"] == name)

    def set(self, node, **parameters):
        self.editor.call("geometry_graph_set_parameter", {"node_id": node["id"], "parameters": parameters})

    def width_factors(self):
        """The two math nodes the width goes through."""
        width = self.input("width")["id"]
        sinks = {link["sink_node_id"] for link in self.graph()["links"] if link["source_node_id"] == width}
        return sorted((node for node in self.nodes("math") if node["id"] in sinks), key=lambda node: node["parameters"]["b"])

    def set_width_factor(self, factor):
        """The block is factor times as wide as its width says: two edits."""
        low, high = self.width_factors()
        self.set(low, b=-0.5 * factor)
        self.set(high, b=0.5 * factor)

    def save(self):
        reply = self.editor.call("geometry_graph_group", {"action": "save"})
        self.editor.wait_idle()
        return reply


def width_of(piece):
    return piece["world_aabb"]["max"][0] - piece["world_aabb"]["min"][0]


def widths(editor, scene, names):
    pieces = files.pieces_of(editor, scene)
    return {name: round(width_of(pieces[name]), 4) for name in names}


def items(editor, window):
    return editor.call("get_imgui_items", {"window": window, "limit": 3000, "visible_only": False})["items"]


def find_items(editor, window, label):
    return [item for item in items(editor, window) if item.get("display_label") == label]


def click(editor, window, label):
    item = find_items(editor, window, label)[0]
    editor.call("imgui_scroll_to_item", {"window": window, "id": item["id"]})
    editor.call("imgui_click", {"window": window, "id": item["id"]})
    editor.wait_frames(3)
    editor.wait_idle()


def problems(editor, scene):
    return {entry["id"]: entry["message"] for entry in editor.call("level_get_kits", {"scene_name": scene, "shapes": []})["file_problems"]}


def thumbnail(editor):
    reply = files.wait_thumbnails(editor)
    return reply["render_count"], next(entry for entry in reply["shapes"] if entry["id"] == SHAPE)


def make_scene(editor, pieces):
    editor.call("create_scene")
    editor.wait_idle()
    scene = editor.scene_names()[-1]
    editor.call("level_place_pieces", {"scene_name": scene, "pieces": pieces})
    editor.wait_idle()
    return scene


def make_saved_scene(editor, pieces, path):
    """The scene as its file gives it, which an export needs."""
    scene = make_scene(editor, pieces)
    editor.save(scene, path)
    editor.close(scene)
    return editor.load(path)


def open_from_window(editor, scene):
    labels = files.window_labels(editor, scene)
    check("the Level Kit window lists the block", "Block" in labels, "")
    click(editor, KIT_WINDOW, "Floor slab")
    button = find_items(editor, KIT_WINDOW, "Edit Shape")
    check("Edit Shape is disabled for a shape made by code", len(button) == 1 and button[0]["status"]["disabled"], json.dumps(button)[:300])
    error = files.call_error(editor, "level_edit_kit_shape", {"shape": CODE_SHAPE})
    check("and the call names the reason", "made by code" in error, error)
    click(editor, KIT_WINDOW, "Block")
    button = find_items(editor, KIT_WINDOW, "Edit Shape")
    check("it is enabled for the block", len(button) == 1 and not button[0]["status"]["disabled"], json.dumps(button)[:300])
    click(editor, KIT_WINDOW, "Edit Shape")


def run_edit(exe, work, screenshot):
    workdir, kit_shapes = make_workdir(work, "edit")
    file_path = os.path.join(kit_shapes, f"{SHAPE}.json")
    shipped = read_json(file_path)
    scene_path = os.path.join(work, "edited.gltf")
    fresh_path = os.path.join(work, "fresh.gltf")
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    first = make_saved_scene(editor, PIECES, scene_path)
    second = make_scene(editor, [{"shape": SHAPE, "name": "other", "position": [0.0, 0.0, 0.0]}])
    names = ("plain", "wide", "same")
    before = files.pieces_of(editor, first)
    editor.export(first)
    status = editor.status(first)
    check("the scene is prepared before the edit", status["matches"], json.dumps(status)[:300])
    editor.call("level_get_kit_thumbnails", {"request_all": True, "scene_name": first})
    render_count, image = thumbnail(editor)

    open_from_window(editor, first)
    level = session.level()
    check("Edit Shape opens the Geometry Graph window in the shape's group",
          len(level) == 1 and level[0]["path"] == f"res/editor/kit_shapes/{SHAPE}.json" and not level[0]["unsaved_edits"], json.dumps(level))
    check("the graph is no Graph Mesh of a scene", all(not editor.call("get_graph_meshes", {"scene_name": scene})["graph_meshes"] for scene in (first, second)), "")
    check("nothing asks for a layout", not session.graph()["layout_pending"], "")

    # An edit and its save.
    session.set_width_factor(1.2)
    editor.wait_idle()
    check("an edit leaves the placed pieces until the save", widths(editor, first, names) == {"plain": 1.0, "wide": 2.0, "same": 1.0} and session.level()[0]["unsaved_edits"], "")
    editor.wait_frames(3)
    steps = len(editor.call("get_undo_redo_stack")["undo"])
    click(editor, GRAPH_WINDOW, "Save")
    after = files.pieces_of(editor, first)
    check("Save gives the pieces of the shape the new mesh in the open scenes",
          widths(editor, first, names) == {"plain": 1.2, "wide": 2.4, "same": 1.2} and widths(editor, second, ["other"]) == {"other": 1.2} and not session.level()[0]["unsaved_edits"],
          json.dumps([widths(editor, first, names), widths(editor, second, ["other"])]))
    check("they follow the kit at the same record, and equal ones share a brush",
          all(after[name]["follows_kit"] and after[name]["parameters_text"] == before[name]["parameters_text"] for name in names) and after["plain"]["mesh_key"] == after["same"]["mesh_key"],
          json.dumps([after[name]["problem"] for name in names]))
    check("a mesh key tells the new mesh of the same values", after["plain"]["mesh_key"] != before["plain"]["mesh_key"] and after["wall"]["mesh_key"] == before["wall"]["mesh_key"], after["plain"]["mesh_key"])
    count, new_image = thumbnail(editor)
    check("the thumbnail of the shape alone is rendered again", count == render_count + 1 and new_image["mesh_key"] != image["mesh_key"], json.dumps([render_count, count, new_image]))
    check("a save is no undo entry", len(editor.call("get_undo_redo_stack")["undo"]) == steps, "")
    saved = read_json(file_path)
    places = [(node["type"], node["x"], node["y"]) for node in shipped["nodes"]]
    # A field added since the file was made is saved at its default.
    changed = [(a, b) for a, b in zip(shipped["nodes"], saved["nodes"]) if any(b["parameters"].get(key) != value for key, value in a["parameters"].items())]
    check("the file has the edit alone, every node in its place",
          places == [(node["type"], node["x"], node["y"]) for node in saved["nodes"]] and len(changed) == 2 and saved["links"] == shipped["links"], json.dumps(changed)[:600])
    if screenshot:
        view = next(view for view in editor.call("get_viewports")["viewports"] if view["scene"] == first)
        editor.call("set_window_layout", {"placements": [
            {"window": view["title"]}, {"window": KIT_WINDOW, "target": view["title"], "direction": "left", "fraction": 0.3},
            {"window": GRAPH_WINDOW, "target": view["title"], "direction": "down", "fraction": 0.6}]})
        editor.wait_frames(5)
        editor.call("geometry_graph_set_view", {"zoom": 0.45})
        editor.wait_frames(5)
        editor.wait_idle()
        editor.call("capture_screenshot", {"path": os.path.abspath(screenshot)})
    editor.save(first, scene_path)
    status = editor.status(first)
    check("the prepared asset of the scene no longer matches", not status["matches"], json.dumps(status.get("mismatch")))

    # A structural edit keeps the layout.
    added = editor.call("geometry_graph_add_node", {"type": "math"})
    check("a structural edit asks for no layout", not session.graph()["layout_pending"], "")
    editor.call("geometry_graph_set_node_layout", {"node_id": added["id"], "position": [320.0, 1300.0]})
    session.save()
    saved = read_json(file_path)
    check("and moves no node", places == [(node["type"], node["x"], node["y"]) for node in saved["nodes"]][:len(places)] and len(saved["nodes"]) == len(places) + 1, str(len(saved["nodes"])))
    editor.call("undo")  # the place
    editor.call("undo")  # the node
    editor.wait_idle()
    session.save()
    check("an undo and a save take it out of the file", len(read_json(file_path)["nodes"]) == len(places), "")

    # One operation stack: steps of the graph and of the scene in the order they were made.
    plain_id = files.pieces_of(editor, first)["plain"]["id"]
    editor.call("level_set_piece_parameters", {"scene_name": first, "node_id": plain_id, "parameters": {"width": 3.0}})
    editor.call("delete_nodes", {"scene_name": first, "names": ["same"]})
    editor.wait_idle()
    session.set_width_factor(1.5)
    session.save()
    check("a second save changes them again", widths(editor, first, ("plain", "wide")) == {"plain": 4.5, "wide": 3.0}, json.dumps(widths(editor, first, ("plain", "wide"))))
    for _ in range(2):
        editor.call("undo")
    editor.wait_idle()
    check("undo takes the steps of the graph back first, without a save", widths(editor, first, ("plain", "wide")) == {"plain": 4.5, "wide": 3.0} and session.level()[0]["unsaved_edits"], "")
    for _ in range(2):
        editor.call("undo")
    editor.wait_idle()
    pieces = files.pieces_of(editor, first)
    check("then those of the scene: what comes back has the shape of now, not the mesh it had",
          widths(editor, first, names) == {"plain": 1.5, "wide": 3.0, "same": 1.5} and all(pieces[name]["follows_kit"] for name in names),
          json.dumps([widths(editor, first, names), [pieces[name]["problem"] for name in names]]))
    session.save()
    check("the save after the undo gives them the shape before", widths(editor, first, names) == {"plain": 1.2, "wide": 2.4, "same": 1.2}, json.dumps(widths(editor, first, names)))

    # A file that gives no shape is written, and the shape in use stays.
    output = session.output()
    session.set(output, id="basic.renamed")
    reply = session.save()
    check("a save of a graph that gives no shape is written, and told",
          "basic.renamed" in reply.get("kit_shape_problem", "") and "basic.renamed" in problems(editor, first).get(SHAPE, "") and
          next(node for node in read_json(file_path)["nodes"] if node["type"] == "shape_output")["parameters"]["id"] == "basic.renamed", json.dumps(reply))
    check("the pieces keep the shape in use", widths(editor, first, names) == {"plain": 1.2, "wide": 2.4, "same": 1.2} and files.pieces_of(editor, first)["plain"]["follows_kit"], "")
    editor.wait_frames(3)
    check("the Level Kit window lists it with the failed shapes", bool(find_items(editor, KIT_WINDOW, "Failed Shapes")) and bool(find_items(editor, KIT_WINDOW, "Read File Again")), "")
    session.set(output, id=SHAPE)
    reply = session.save()
    check("the next save that gives one clears it", "kit_shape_problem" not in reply and not problems(editor, first), json.dumps(reply))

    # A change the placed pieces do not fit.
    number = make_holders(editor, second)
    session.set(session.input("seed"), max=5)
    reply = session.save()
    check("a range that leaves a placed piece out keeps the shape in use, naming the piece",
          "1 placed pieces" in reply.get("kit_shape_problem", "") and "'wide'" in reply["kit_shape_problem"], json.dumps(reply))
    check("which keeps its record and mesh", files.pieces_of(editor, first)["wide"]["follows_kit"], "")
    editor.call("delete_nodes", {"scene_name": first, "names": ["wide"]})
    editor.wait_idle()
    click(editor, KIT_WINDOW, "Read File Again")
    shape = editor.call("level_get_kits", {"scene_name": first, "shapes": [SHAPE]})["shapes"][0]
    limit = next(parameter for parameter in shape["parameters"] if parameter["name"] == "seed")["max"]
    check("without it the file is taken into use", not problems(editor, first) and limit == 5, json.dumps([problems(editor, first), limit]))
    check_holders(editor, second, number, "another range", 1.2)
    for _ in range(2):
        editor.call("undo")  # the numbers
    editor.wait_idle()
    pieces = files.pieces_of(editor, first)
    check("the other pieces follow the new declaration", pieces["plain"]["follows_kit"] and pieces["same"]["follows_kit"], pieces["plain"]["problem"])
    editor.wait_frames(3)
    labels = {item.get("display_label") for item in items(editor, KIT_WINDOW)}
    check("the Level Kit window shows the shape", "Block" in labels and "Edit Shape" in labels, "")
    editor.call("undo")  # the piece
    editor.wait_idle()
    wide = files.pieces_of(editor, first)["wide"]
    check("a piece that comes back out of range keeps its record and mesh, and says why", not wide["follows_kit"] and "seed" in wide["problem"] and round(width_of(wide), 4) == 2.4, json.dumps(wide["problem"]))
    editor.call("undo")  # the range
    editor.wait_idle()
    session.save()
    check("the range back in the file, it follows again", files.pieces_of(editor, first)["wide"]["follows_kit"], files.pieces_of(editor, first)["wide"]["problem"])

    # A new parameter: the placed pieces' records lack it.
    seed = session.input("seed")
    session.set(seed, order=4)
    extra = editor.call("geometry_graph_add_node", {"type": "group_input"})
    session.set(extra, name="extra", type="float", order=3, unit="m", min=0.0, max=1.0)
    reply = session.save()
    check("a new parameter keeps the shape in use too", "4 placed pieces" in reply.get("kit_shape_problem", "") and "extra" in reply["kit_shape_problem"], json.dumps(reply))
    editor.call("geometry_graph_remove_node", {"node_id": extra["id"]})
    session.set(seed, order=3)
    reply = session.save()
    check("without it the file is in use", "kit_shape_problem" not in reply, json.dumps(reply))

    # A directory that cannot be written.
    mode = os.stat(kit_shapes).st_mode
    text = open(file_path, encoding="utf-8").read()
    os.chmod(kit_shapes, mode & ~(stat.S_IWUSR | stat.S_IWGRP | stat.S_IWOTH))
    try:
        session.set_width_factor(1.1)
        error = files.call_error(editor, "geometry_graph_group", {"action": "save"})
        check("a save to a directory that is not writable is refused and keeps the edits",
              "cannot write" in error and session.level()[0]["unsaved_edits"] and open(file_path, encoding="utf-8").read() == text, error)
    finally:
        os.chmod(kit_shapes, mode)
    session.save()
    check("and works once it is", widths(editor, first, ("plain",)) == {"plain": 1.1}, "")

    # A group that is left: an undo step writes the file, as in any group file.
    session.set_width_factor(1.4)
    editor.call("geometry_graph_group", {"action": "leave"})
    editor.wait_idle()
    left = widths(editor, first, ("plain",))
    for _ in range(2):
        editor.call("undo")
    editor.wait_idle()
    check("a leave saves, and an undo after it gives the pieces the shape before", left == {"plain": 1.4} and widths(editor, first, ("plain",)) == {"plain": 1.1} and not session.level(), json.dumps(left))
    editor.call("level_edit_kit_shape", {"shape": SHAPE})
    editor.wait_idle()
    check("Edit Shape enters it again at the content of now", len(session.level()) == 1 and round(session.width_factors()[1]["parameters"]["b"], 4) == 0.55, "")

    # What a close leaves, and the times.
    editor.save(first, scene_path)
    editor.close(first)
    check("the graph outlives the close of a scene", len(session.level()) == 1 and len(session.graph()["nodes"]) == len(places), "")
    # With no piece placed a new parameter reaches what holds values of the shape.
    editor.call("delete_nodes", {"scene_name": second, "names": ["other"]})
    editor.wait_idle()
    session.set(session.input("seed"), order=4)
    extra = editor.call("geometry_graph_add_node", {"type": "group_input"})
    session.set(extra, name="extra", type="float", order=3, unit="m", min=0.0, max=1.0, default=0.25)
    reply = session.save()
    editor.wait_frames(3)
    slot = editor.call("get_inventory_slots", {})["hotbar"][0]["kit_item"]
    preview = editor.call("level_get_placement_preview", {})
    labels = files.window_labels(editor, second)
    check("a new parameter is in the slots, the Brush tool and the Level Kit window at its default, beside their values",
          "kit_shape_problem" not in reply and slot["parameters"].get("extra") == 0.25 and slot["parameters"]["height"] == 2.0 and preview["parameters"].get("extra") == 0.25 and "extra" in labels,
          json.dumps([reply.get("kit_shape_problem"), slot, preview.get("parameters")])[:500])
    editor.call("activate_inventory_slot", {"section": "hotbar", "slot_index": 0})
    editor.wait_idle()
    check("the slot gives its item to the Brush tool", editor.call("level_get_placement_preview", {})["parameters"]["height"] == 2.0, "")
    # The layout above closed the Geometry Graph window, which leaves its group.
    editor.call("level_edit_kit_shape", {"shape": SHAPE})
    editor.wait_idle()
    editor.call("geometry_graph_remove_node", {"node_id": session.input("extra")["id"]})
    session.set(session.input("seed"), order=3)
    session.save()
    many = make_scene(editor, [{"shape": SHAPE, "name": f"b{i}", "position": [2.0 * (i % 25), 0.0, 2.0 * (i // 25)]} for i in range(BLOCK_COUNT)])
    measure(editor, session, many, "of one size")
    editor.close(many)
    many = make_scene(editor, [{"shape": SHAPE, "name": f"b{i}", "position": [2.0 * (i % 25), 0.0, 2.0 * (i // 25)], "parameters": {"width": 0.5 + 0.002 * i}} for i in range(BLOCK_COUNT)])
    measure(editor, session, many, "of different sizes")
    editor.close(many)
    session.set_width_factor(1.3)
    editor.stop()
    check("the editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))
    factors = sorted(node["parameters"]["b"] for node in read_json(file_path)["nodes"] if node["type"] == "math")
    check("an exit writes the edits that were not saved", any(abs(factor - 0.65) < 1e-5 for factor in factors), str(factors))

    # A later session: the scene was saved with the shape of 1.1.
    editor = pav.Editor(exe, workdir)
    loaded = editor.load(scene_path)
    pieces = files.pieces_of(editor, loaded)
    check("a later session gives the saved pieces the shape of the file", round(width_of(pieces["plain"]), 4) == 1.3 and all(pieces[name]["follows_kit"] for name in names), json.dumps(widths(editor, loaded, names)))
    check("their mesh keys are those of a session without an edit", pieces["plain"]["mesh_key"] == before["plain"]["mesh_key"], pieces["plain"]["mesh_key"])
    status = editor.status(loaded)
    check("the prepared asset made before the edit does not match", not status["matches"], json.dumps(status.get("mismatch")))
    exported = editor.export(loaded)
    fresh = make_saved_scene(editor, PIECES, fresh_path)
    fresh_export = editor.export(fresh)
    keys = [set(pav.mesh_items(report["prepared_asset"])) for report in (editor.status(loaded), editor.status(fresh))]
    check("prepared again it has the items of a scene made fresh", exported.get("state") == fresh_export.get("state") == "done" and keys[0] == keys[1] and len(keys[0]) >= 3, str([len(key) for key in keys]))
    editor.stop()


def make_holders(editor, scene):
    """Slots of the block, and a number that drives the width of the piece "other"."""
    for section in ("grid", "hotbar"):
        editor.call("set_inventory_slot", {"section": section, "slot_index": 0, "kit_item": {"shape": SHAPE, "parameters": {"height": 2.0}}, "scene_name": scene})
    number = add_value(editor, scene, "float", {"value": 2.0}, [-600.0, 0.0])
    node = Schematic(editor, scene).node("other")
    editor.call("schematic_connect", {"scene_name": scene, "source_node_id": number, "sink_node_id": node["id"], "sink_slot": slot_of(node, "width")})
    editor.wait_idle()
    return number


def check_holders(editor, scene, number, label, factor):
    """After the shape has another definition: what kept values of it has values of the new one, and works."""
    slots = editor.call("get_inventory_slots", {})
    items_of = [slots[section][0]["kit_item"] for section in ("grid", "hotbar")]
    check(f"{label}: the inventory slots hold the shape at their values", all(item["shape"] == SHAPE and item["parameters"]["height"] == 2.0 for item in items_of), json.dumps(items_of)[:300])
    preview = editor.call("level_get_placement_preview", {})
    check(f"{label}: the Brush tool places it", preview.get("shape") == SHAPE, json.dumps(preview)[:400])
    for value in (3.0, 2.0):
        editor.call("schematic_set_parameter", {"scene_name": scene, "node_id": number, "parameters": {"value": value}})
        editor.wait_idle()
        shown = widths(editor, scene, ["other"])["other"]
        check(f"{label}: a schematic link drives the piece to {value}", shown == round(value * factor, 4) and Schematic(editor, scene).values("other")["width"] == value, str(shown))
    return items_of


def measure(editor, session, scene, label):
    registrations, refreshes = [], []
    for run in range(5):
        session.set_width_factor(1.0 + 0.05 * (run + 1))
        editor.wait_idle()
        start = len(editor.read_log())
        begin = time.monotonic()
        session.save()
        refreshes.append(1000.0 * (time.monotonic() - begin))
        line = next(line for line in editor.read_log()[start:].splitlines() if "is in use after" in line)
        registrations.append(float(line.split("is in use after ")[1].split(" ms")[0]))
    pieces = files.pieces_of(editor, scene)
    check(f"{BLOCK_COUNT} blocks {label} follow", len(pieces) == BLOCK_COUNT and all(piece["follows_kit"] for piece in pieces.values()), "")
    print(f"MEASURE {BLOCK_COUNT} blocks {label}: registration {statistics.median(registrations):.1f} ms, save to the last piece {statistics.median(refreshes):.0f} ms (medians of {len(refreshes)})", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--cwd", help="the directory the working directory is made in; default: a temporary one")
    parser.add_argument("--screenshot", help="write an image of the windows after the first save")
    parser.add_argument("--only-edit", action="store_true", help="run the group edit alone")
    args = parser.parse_args()
    exe = args.editor if os.path.isabs(args.editor) else os.path.join(REPO_ROOT, args.editor)
    if args.cwd:
        os.makedirs(args.cwd, exist_ok=True)
    work = os.path.realpath(tempfile.mkdtemp(prefix="kit_shape_graph_verify_", dir=args.cwd))
    start = time.monotonic()
    try:
        run_edit(exe, work, args.screenshot)
    except Exception as error:  # noqa: BLE001 - a failed step is a failed check
        check("run completed without an error", False, f"{type(error).__name__}: {error}")
    finally:
        for launched in pav.LAUNCHED:
            launched.stop()
    failed = [label for label, ok in pav.RESULTS if not ok]
    if failed:
        print(f"the working directory is kept: {work}")
    else:
        shutil.rmtree(work, ignore_errors=True)
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed, {len(failed)} failed in {time.monotonic() - start:.0f} s")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

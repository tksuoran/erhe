#!/usr/bin/env python3
"""Verification of editing kit shapes as geometry graphs (doc/plans/level_kit_graph_shapes.md D6) over MCP.

Each headless editor runs in a working directory with its own copy of the files of res/editor/kit_shapes.

  edit  Edit Shape in the Level Kit window and Save in the Geometry Graph window: the placed pieces of every open scene, the
        thumbnail and the holders of values follow; undo; files that give no shape; a
        directory that cannot be written; the edits a scene close and an exit leave; the prepared assets of a later session
  live  the pieces, what is joined to them and rests on them, the connectors, the handles and the thumbnail at each recorded
        edit and mid-drag, before a save; the release, Escape and what else ends a drag; a value that gives no shape; undo and
        redo of a run of edits of the graph and the scenes; a play; a scene closed mid-drag; the times of a drag
  interface  edits of the declaration: the pieces, layouts, connections, switches, slots and schematic links are carried, by name
        and by a rename; undo and redo of a run of them; a drive before the last piece has its mesh; plays, drags and closes
  nested  a group in a shape that runs for each index (the teeth of machine.gear): entered, its edits and a drag reach the
        placed pieces; undo; a run that gives no part names its index and node; save, copy and paste, a later session
  late  a drag with more pieces than a step has time for: a pile stands on the meshes that show in the end
  geometry  a shape made by geometry nodes (architecture.opening_wall): placed, saved, prepared and loaded; the opening moved in the
        graph; a geometry that is no part keeps the last good shape and names its node; the times of a drag
  region  a shape made of a 2D region that is to be closed (architecture.window_row): placed at values within its ranges and at
        the corners of them that leave wall over the windows; as many windows as the length has room for; saved, prepared and loaded;
        an open end in the graph gives no shape, names its node and leaves the pieces the last good one
  selection  shapes whose meshes a selection changes (prop.cog_wheel, prop.bracket: region solids with bevelled edges, the bracket with
        holes cut by a boolean): placed at values within their ranges and at every corner of them; saved, prepared and loaded; a
        misspelt tag in the graph gives no shape, names its node and leaves the pieces the last good one
  modifier  shapes made with the modifiers (architecture.gutter: a swept region shelled to a sheet, with brackets as instances;
        prop.crate_open: a box opened by a selection, shelled, its sides inset, with mirrored posts): placed at values within their
        ranges and at every corner of them; the stop ends of the gutter; saved, prepared and loaded; a shell that opens no face
        gives no shape and leaves the pieces the last good one
  safe  what is not lost: the file of a deleted shape once the undo history is gone; the declaration a saved scene's records are of,
        when the editor ends without an exit; what holds a deleted or renamed shape
  preview  the inputs of an open graph have the defaults a piece gets at the lengths of the scene of the Level Kit window: after
        an edit of a default that is not saved, of the lengths, and of the scene
  home  the user's own shapes: New Shape, a copy, a kit of its own, taken ids, Save As, the next start, Delete and its undo; a scene
        without the files of its shapes; shipped files that are read-only and a directory that cannot be made

Usage: python3 scripts/kit_shape_graph_verify.py [--only-edit] [--only-live] [--only-interface] [--only-nested] [--only-late] [--only-geometry] [--only-region] [--only-selection] [--only-modifier] [--only-safe] [--only-preview] [--only-home] [--editor PATH] [--cwd DIR] [--screenshot PATH]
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
from erhe_mcp import IMGUI_CTRL, skip  # noqa: E402
import kit_shape_files_verify as files  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402
from prepared_asset_verify import check  # noqa: E402
from schematic_verify import Schematic, add_value, difference, drag, item_center, release, shown_state, slot_of, step, undo_depth, wait_until  # noqa: E402

REPO_ROOT = pav.REPO_ROOT
SHAPE = "basic.block"
CODE_SHAPE, CODE_LABEL = "nature.rock", "Rock"  # made by code here: make_workdir() leaves its file out
OPENING_WALL = "architecture.opening_wall"
WINDOW_ROW = "architecture.window_row"
COG_WHEEL, BRACKET = "prop.cog_wheel", "prop.bracket"
GUTTER, CRATE_OPEN = "architecture.gutter", "prop.crate_open"
GEAR = "machine.gear"
MEMBER_TYPES = ("handle", "map_property", "detail_count")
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
        if file_name != f"{CODE_SHAPE}.json":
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

    def links(self, sink, pin):
        """The links to an input of a node, as the connect and disconnect tools take them."""
        slot = next(entry["slot"] for entry in sink["inputs"] if entry["name"] == pin)
        return [link for link in self.graph()["links"] if (link["sink_node_id"], link["sink_slot"]) == (sink["id"], slot)]

    def unlink(self, link):
        self.editor.call("geometry_graph_disconnect", link)

    def value_sinks(self, node):
        """(node id, slot) of the links that take the node's value: not those of members, which take the parameter itself."""
        members = {member["id"] for type_name in MEMBER_TYPES for member in self.nodes(type_name)}
        return [(link["sink_node_id"], link["sink_slot"]) for link in self.graph()["links"] if link["source_node_id"] == node["id"] and link["sink_node_id"] not in members]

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
    click(editor, KIT_WINDOW, CODE_LABEL)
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
    editor.wait_frames(3)
    live = files.pieces_of(editor, first)
    check("the edits are not saved", session.level()[0]["unsaved_edits"] and read_json(file_path) == shipped, "")
    steps = len(editor.call("get_undo_redo_stack")["undo"])
    click(editor, GRAPH_WINDOW, "Save")
    after = files.pieces_of(editor, first)
    check("the pieces of the shape have the new mesh in the open scenes, before the save and after it",
          widths(editor, first, names) == {"plain": 1.2, "wide": 2.4, "same": 1.2} and widths(editor, second, ["other"]) == {"other": 1.2} and not session.level()[0]["unsaved_edits"] and
          {name: piece["mesh_key"] for name, piece in live.items()} == {name: piece["mesh_key"] for name, piece in after.items()},
          json.dumps([widths(editor, first, names), widths(editor, second, ["other"])]))
    check("they follow the kit at the same record, and equal ones share a brush",
          all(after[name]["follows_kit"] and after[name]["parameters_text"] == before[name]["parameters_text"] for name in names) and after["plain"]["mesh_key"] == after["same"]["mesh_key"],
          json.dumps([after[name]["problem"] for name in names]))
    check("a mesh key tells the new mesh of the same values", after["plain"]["mesh_key"] != before["plain"]["mesh_key"] and after["wall"]["mesh_key"] == before["wall"]["mesh_key"], after["plain"]["mesh_key"])
    count, new_image = thumbnail(editor)
    check("the thumbnail of the shape alone is rendered again", render_count < count <= render_count + 2 and new_image["mesh_key"] != image["mesh_key"], json.dumps([render_count, count, new_image]))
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
    check("undo takes the steps of the graph back first, without a save", widths(editor, first, ("plain", "wide")) == {"plain": 3.6, "wide": 2.4} and session.level()[0]["unsaved_edits"], "")
    for _ in range(2):
        editor.call("undo")
    editor.wait_idle()
    pieces = files.pieces_of(editor, first)
    check("then those of the scene",
          widths(editor, first, names) == {"plain": 1.2, "wide": 2.4, "same": 1.2} and all(pieces[name]["follows_kit"] for name in names),
          json.dumps([widths(editor, first, names), [pieces[name]["problem"] for name in names]]))
    session.save()
    check("the save after the undo changes nothing", widths(editor, first, names) == {"plain": 1.2, "wide": 2.4, "same": 1.2}, json.dumps(widths(editor, first, names)))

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

    # A change of the declaration, which the placed pieces are carried to.
    number = make_holders(editor, second)
    session.set(session.input("seed"), max=5)
    reply = session.save()
    shape = editor.call("level_get_kits", {"scene_name": first, "shapes": [SHAPE]})["shapes"][0]
    limit = next(parameter for parameter in shape["parameters"] if parameter["name"] == "seed")["max"]
    wide = files.pieces_of(editor, first)["wide"]
    check("a range that leaves a placed piece out is in use, and the piece has the nearest value",
          "kit_shape_problem" not in reply and limit == 5 and wide["parameters"]["seed"] == 5 and wide["follows_kit"], json.dumps([reply, limit, wide["parameters"]]))
    check_holders(editor, second, number, "another range", 1.2)
    for _ in range(2):
        editor.call("undo")  # the numbers
    editor.wait_idle()
    pieces = files.pieces_of(editor, first)
    check("the other pieces follow the new declaration", pieces["plain"]["follows_kit"] and pieces["same"]["follows_kit"], pieces["plain"]["problem"])
    editor.wait_frames(3)
    labels = {item.get("display_label") for item in items(editor, KIT_WINDOW)}
    check("the Level Kit window shows the shape", "Block" in labels and "Edit Shape" in labels, "")
    editor.call("undo")  # the range
    editor.wait_idle()
    session.save()
    wide = files.pieces_of(editor, first)["wide"]
    check("the undo gives the range and the value back", wide["parameters"]["seed"] == 7 and wide["follows_kit"], json.dumps(wide["parameters"]))

    # A directory that cannot be written.
    mode = os.stat(kit_shapes).st_mode
    text = open(file_path, encoding="utf-8").read()
    os.chmod(kit_shapes, mode & ~(stat.S_IWUSR | stat.S_IWGRP | stat.S_IWOTH))
    try:
        session.set_width_factor(1.1)
        error = files.call_error(editor, "geometry_graph_group", {"action": "save"})
        check("a save to a directory that is not writable is refused and keeps the edits",
              "cannot write" in error and session.level()[0]["unsaved_edits"] and open(file_path, encoding="utf-8").read() == text, error)
        editor.call("level_edit_kit_shape", {"shape": "architecture.wall"})  # the refused edits stay in a graph no window shows
        editor.wait_idle()
    finally:
        os.chmod(kit_shapes, mode)
    error = files.call_error(editor, "geometry_graph_group", {"action": "save_as", "path": file_path})
    check("another group is not saved over them", "holds unsaved edits" in error and open(file_path, encoding="utf-8").read() == text, error)
    editor.call("level_edit_kit_shape", {"shape": SHAPE})
    editor.wait_idle()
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


class Everything:
    """What an undo gives back: the pieces with what is read of them, the thumbnail's mesh key and the graph."""

    def __init__(self, editor, session, scenes, with_graph=True):
        self.scenes = {}
        for scene in scenes:
            state = shown_state(editor, scene)
            state["graph"] = Schematic(editor, scene).present()  # an undone placement leaves a dormant node
            state["connectors"] = editor.call("level_get_connectors", {"scene_name": scene, "node_ids": [piece["id"] for piece in files.pieces_of(editor, scene).values()]})
            state["handles"] = [editor.call("level_get_piece_handles", {"scene_name": scene, "node_id": piece["id"]})["handles"] for piece in files.pieces_of(editor, scene).values() if piece["shape"] == SHAPE]
            self.scenes[scene] = state
        self.thumbnail = thumbnail(editor)[1]["mesh_key"]
        graph = session.graph()
        self.graph = ([(node["type"], node["parameters"], node.get("position")) for node in graph["nodes"]], len(graph["links"])) if with_graph else None

    def without(self, *keys):
        """Without what an edited piece has only after a release: its body."""
        for state in self.scenes.values():
            for piece in state["pieces"]:
                for key in keys:
                    piece.pop(key, None)
        return self

    def difference(self, other):
        parts = [difference(state, other.scenes[scene]) for scene, state in self.scenes.items() if state != other.scenes[scene]]
        if self.thumbnail != other.thumbnail:
            parts.append(f"thumbnail {self.thumbnail} -> {other.thumbnail}")
        if self.graph != other.graph:
            parts.append(f"graph {str(self.graph)[:200]} -> {str(other.graph)[:200]}")
        return "; ".join(parts)[:1500]

    def __eq__(self, other):
        return (self.scenes, self.thumbnail, self.graph) == (other.scenes, other.thumbnail, other.graph)


def heights(editor, scene, names):
    pieces = files.pieces_of(editor, scene)
    return {name: round(pieces[name]["world_aabb"]["max"][1] - pieces[name]["world_aabb"]["min"][1], 4) for name in names}


def base_of(editor, scene, name):
    return round(files.pieces_of(editor, scene)[name]["world_aabb"]["min"][1], 4)


def show_graph(editor, scene, shape=SHAPE, zoom=0.6):
    """The Geometry Graph window beside the scene's view, all of its nodes in it."""
    title = next(view for view in editor.call("get_viewports")["viewports"] if view["scene"] == scene)["title"]
    editor.call("set_window_layout", {"placements": [{"window": title}, {"window": GRAPH_WINDOW, "target": title, "direction": "left", "fraction": 0.7}]})
    editor.call("level_edit_kit_shape", {"shape": shape})
    editor.wait_idle()
    editor.wait_frames(5)
    editor.call("geometry_graph_set_view", {"zoom": zoom})
    editor.wait_frames(5)


def move_mouse(editor, x, y):
    editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y}]})
    editor.wait_idle()


def run_live(exe, work, screenshot):
    workdir, kit_shapes = make_workdir(work, "live")
    file_path = os.path.join(kit_shapes, f"{SHAPE}.json")
    shipped = open(file_path, encoding="utf-8").read()
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    first = make_scene(editor, PIECES + [{"shape": SHAPE, "name": "top", "position": [0.0, 1.0, 0.0]}, {"shape": SHAPE, "name": "rider", "position": [4.0, 1.5, 0.3]}])
    second = make_scene(editor, [{"shape": SHAPE, "name": "other", "position": [0.0, 0.0, 0.0]}])
    ids = {name: piece["id"] for name, piece in files.pieces_of(editor, first).items()}
    step(editor, "level_connect_pieces", {"scene_name": first, "node_id": ids["top"], "connector": "base", "to_piece_id": ids["plain"], "to_connector": "top"})
    step(editor, "level_snap_to_surface", {"scene_name": first, "node_ids": [ids["rider"]], "attach": True})
    scenes = (first, second)
    show_graph(editor, first)
    editor.call("level_get_kit_thumbnails", {"request_all": True, "scene_name": first})
    everything = lambda **arguments: Everything(editor, session, scenes, **arguments)
    start = everything()
    check("a piece is joined on top of one, and one rests on another", base_of(editor, first, "top") == 1.0 and base_of(editor, first, "rider") == 1.0, "")

    # Structural edits: the height goes through a factor of 1 and changes nothing; then the factor.
    height = session.input("height")["id"]
    sinks = session.value_sinks({"id": height})
    factor = editor.call("geometry_graph_add_node", {"type": "math"})["id"]
    editor.call("geometry_graph_set_node_layout", {"node_id": factor, "position": [320.0, -480.0]})
    session.set({"id": factor}, operation=2, b=1.0)
    editor.call("geometry_graph_connect", {"source_node_id": height, "source_slot": 0, "sink_node_id": factor, "sink_slot": 0})
    editor.wait_idle()
    unconnected = everything(with_graph=False)
    start_shape = Everything(editor, session, scenes, with_graph=False)
    check("nodes the shape does not depend on change nothing", unconnected == start_shape and unconnected.thumbnail == start.thumbnail, unconnected.thumbnail)
    for node, slot in sinks:
        editor.call("geometry_graph_disconnect", {"source_node_id": height, "source_slot": 0, "sink_node_id": node, "sink_slot": slot})
        editor.call("geometry_graph_connect", {"source_node_id": factor, "source_slot": 0, "sink_node_id": node, "sink_slot": slot})
    editor.wait_idle()
    names = ("plain", "wide", "same", "top", "rider")
    check("a structural edit reaches the pieces without a save", heights(editor, first, names) == dict.fromkeys(names, 1.0) and everything().thumbnail != start.thumbnail, "")
    steps = undo_depth(editor)
    session.set({"id": factor}, b=1.5)
    editor.wait_idle()
    check("so does a value, in every open scene, in one undo entry",
          heights(editor, first, names) == dict.fromkeys(names, 1.5) and heights(editor, second, ("other",)) == {"other": 1.5} and undo_depth(editor) == steps + 1, json.dumps(heights(editor, first, names)))
    check("the piece joined to one follows its connector, and the one that rests on it its top", base_of(editor, first, "top") == 1.5 and base_of(editor, first, "rider") == 1.5, f"{base_of(editor, first, 'top')}, {base_of(editor, first, 'rider')}")
    check("the file is not written", open(file_path, encoding="utf-8").read() == shipped and session.level()[0]["unsaved_edits"], "")
    step(editor, "undo")
    check("the undo takes them back", heights(editor, first, names) == dict.fromkeys(names, 1.0) and base_of(editor, first, "top") == 1.0 and base_of(editor, first, "rider") == 1.0, "")

    # A drag of the factor on the canvas: 0.01 a pixel.
    index = [node["id"] for node in session.nodes("math")].index(factor)
    place = lambda: item_center(editor, "B", index, GRAPH_WINDOW)
    in_step = lambda: (lambda shown: len(set(shown.values())) == 1 and base_of(editor, first, "top") == base_of(editor, first, "rider") == heights(editor, second, ("other",))["other"] == shown["plain"])(heights(editor, first, names))
    before = everything()
    editor.call("clear_undo_history")
    x, y = place()
    seen = []
    drag(editor, "B", 60.0, index, GRAPH_WINDOW)
    for to in (None, 90.0, 35.0):
        if to is not None:
            move_mouse(editor, x + to, y)
        seen.append((heights(editor, first, ("plain",))["plain"], in_step()))
    held = everything().without("physics")
    depth = undo_depth(editor)
    if screenshot:
        editor.call("capture_screenshot", {"path": os.path.abspath(screenshot)})
    play, saved = files.call_error(editor, "physics_play", {"scene_name": first}), files.call_error(editor, "level_drag_piece_handle", {"scene_name": first, "node_id": ids["wide"], "index": 0, "offset": 0.5, "release": False})
    check("a play and a handle drag are refused while the button is held", bool(play) and "drag of" in saved, f"{play}; {saved}")
    release(editor)
    released = everything()
    check("a drag shows its effect at every step on every piece, with what is joined to them and rests on them", all(ok for _, ok in seen) and len({value for value, _ in seen}) == 3 and seen[0][0] != 1.0, str(seen))
    check("the release changes nothing that shows, in one entry", held == everything().without("physics") and (depth, undo_depth(editor)) == (0, 1), f"{depth}, {undo_depth(editor)}: {held.difference(everything().without('physics'))}")
    check("the pieces then follow the kit", all(piece["follows_kit"] for piece in files.pieces_of(editor, first).values()), "")
    step(editor, "undo")
    check("its undo gives the start back", everything() == before, before.difference(everything()))
    step(editor, "redo")
    check("its redo the release", everything() == released, released.difference(everything()))
    step(editor, "undo")

    def ended(label, end, expected=before, entries=0):
        count = undo_depth(editor)
        drag(editor, "B", 80.0, index, GRAPH_WINDOW)
        moved = heights(editor, first, ("plain",)) != {"plain": 1.0}
        end()
        editor.wait_idle()
        shown = everything()
        release(editor)
        shown_after = everything()
        check(f"{label} mid-drag gives the start back and records nothing of the drag",
              moved and shown == expected and shown_after == expected and undo_depth(editor) == count + entries, f"moved {moved}, {undo_depth(editor) - count}: {expected.difference(shown)} / {expected.difference(shown_after)}")

    ended("Escape", lambda: editor.call("key_press", {"key": "escape"}))
    step(editor, "set_item_property", {"item_id": ids["wall"], "property": "Schematic.shown", "value": False})
    ended("an undo", lambda: editor.call("undo"), everything_after_undo(editor, everything), -1)

    # A value that gives no shape: a material slot the shape has not.
    drag(editor, "##slot", 200.0, 0, GRAPH_WINDOW)
    good = heights(editor, first, names)
    message = session.editor.call("level_get_kits", {"scene_name": first, "shapes": []})["file_problems"]
    marked = [node["type"] for node in session.graph()["nodes"] if any("a part has slot" in warning for warning in node.get("warnings", []))]
    check("a step that gives no shape keeps the last one that did, and a node says why", heights(editor, first, names) == good and len(message) == 1 and len(marked) == 1, json.dumps([heights(editor, first, names), message, marked]))
    if screenshot:
        editor.call("capture_screenshot", {"path": os.path.abspath(screenshot).replace(".png", "_refused.png")})
    release(editor)
    check("so does the release, which is recorded", heights(editor, first, names) == good and undo_depth(editor) == 1 and bool(problems(editor, first)), f"{undo_depth(editor)}, {heights(editor, first, names)}")
    step(editor, "undo")
    check("the undo gives the start back, without the message", everything() == before and not problems(editor, first), before.difference(everything()))
    step(editor, "redo")
    check("the redo that shape again", heights(editor, first, names) == good and bool(problems(editor, first)), "")
    step(editor, "undo")

    # A connector's own numbers.
    connector = next(i for i, node in enumerate(session.nodes("connector")) if node["parameters"]["name"] == "top")
    drag(editor, "x", 40.0, connector + 1, GRAPH_WINDOW)  # the first is the button that clears the target
    moved = files.pieces_of(editor, first)["top"]["position"][0]
    editor.call("key_press", {"key": "escape"})
    editor.wait_idle()
    check("a drag of a connector's place moves the piece joined there", round(moved, 4) == 0.4 and everything() == before, f"{moved}, {before.difference(everything())}")
    release(editor)

    # A run of edits of the graph and of the scenes, taken back and made again.
    states = [everything()]
    edits = [
        lambda: session.set({"id": factor}, b=1.25),
        lambda: editor.call("level_set_piece_parameters", {"scene_name": first, "node_id": ids["wide"], "parameters": {"height": 2.0}}),
        lambda: editor.call("geometry_graph_disconnect", {"source_node_id": factor, "source_slot": 0, "sink_node_id": sinks[-1][0], "sink_slot": sinks[-1][1]}),
        lambda: editor.call("delete_nodes", {"scene_name": first, "names": ["same"]}),
        lambda: editor.call("geometry_graph_connect", {"source_node_id": height, "source_slot": 0, "sink_node_id": sinks[-1][0], "sink_slot": sinks[-1][1]}),
        lambda: session.set({"id": factor}, b=0.75),
        lambda: editor.call("level_place_pieces", {"scene_name": second, "pieces": [{"shape": SHAPE, "name": "late", "position": [3.0, 0.0, 0.0], "parameters": {"width": 3.0}}]}),
        lambda: editor.call("geometry_graph_remove_node", {"node_id": factor}),
    ]
    check_run(editor, everything, edits, states, "a run of edits of the graph and the scenes")

    factor = next(node["id"] for node in session.nodes("math") if any(link["source_node_id"] == session.input("height")["id"] and link["sink_node_id"] == node["id"] for link in session.graph()["links"]))
    index = [node["id"] for node in session.nodes("math")].index(factor)

    # A play: the graph's edits are refused, and the shape stays.
    step(editor, "physics_play", {"scene_name": first})
    drag(editor, "B", 60.0, index, GRAPH_WINDOW)
    playing = heights(editor, second, ("other",))
    release(editor)
    refused = files.call_error(editor, "geometry_graph_set_parameter", {"node_id": factor, "parameters": {"b": 3.0}})
    step(editor, "physics_stop", {"scene_name": first, "result": "revert"})
    check("while a scene plays a drag and an edit change no piece", playing == {"other": 1.0} and bool(refused) and everything() == states[0], f"{playing}, {refused}, {states[0].difference(everything())}")

    # A scene closed in the middle.
    drag(editor, "B", 60.0, index, GRAPH_WINDOW)
    moved = heights(editor, second, ("other",))
    editor.close(second)
    scenes = (first,)
    states[0].scenes.pop(second)
    check("a scene that is closed mid-drag ends it, and the other scene has the start back", moved != {"other": 1.0} and everything() == states[0], states[0].difference(everything()))
    release(editor)
    check("and the release does nothing", everything() == states[0], states[0].difference(everything()))
    session.set({"id": factor}, b=1.75)
    editor.wait_idle()
    check("the shape is edited on", heights(editor, first, names) == dict.fromkeys(names, 1.75), json.dumps(heights(editor, first, names)))
    step(editor, "undo")
    editor.close(first)
    for count, sizes, riders in ((1, "one size", False), (50, "one size", False), (50, "all different", False), (500, "one size", False), (500, "all different", False), (250, "all different", True)):
        measure_drag(editor, session, factor, count, sizes, riders)
    editor.stop()
    check("the editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))


def run_interface(exe, work, _screenshot):
    workdir, kit_shapes = make_workdir(work, "interface")
    file_path = os.path.join(kit_shapes, f"{SHAPE}.json")
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    first = make_scene(editor, PIECES + [
        {"shape": SHAPE, "name": "top", "position": [0.0, 1.0, 0.0]}, {"shape": SHAPE, "name": "side", "position": [9.0, 0.0, 0.0], "parameters": {"width": 1.5}},
        {"shape": SHAPE, "name": "row", "position": [0.0, 0.0, 12.0], "parameters": {"width": 2.5}}])
    second = make_scene(editor, [{"shape": SHAPE, "name": "other", "position": [0.0, 0.0, 0.0]}, {"shape": SHAPE, "name": "driven", "position": [3.0, 0.0, 0.0]}])
    scenes = (first, second)
    ids = {name: piece["id"] for name, piece in files.pieces_of(editor, first).items()}
    step(editor, "level_connect_pieces", {"scene_name": first, "node_id": ids["top"], "connector": "base", "to_piece_id": ids["plain"], "to_connector": "top"})
    step(editor, "level_connect_pieces", {"scene_name": first, "node_id": ids["side"], "connector": "left", "to_piece_id": ids["same"], "to_connector": "right"})
    step(editor, "level_set_piece_connectors", {"scene_name": first, "node_id": ids["wide"], "connectors": {"top": False, "back": False}})
    step(editor, "level_create_layout", {"scene_name": first, "from_piece_id": ids["row"], "pattern": {"kind": "line", "count": 3, "step": 3.0}})
    number = make_holders(editor, second)
    schematic = Schematic(editor, second)
    editor.call("schematic_connect", {"scene_name": second, "source_node_id": schematic.node("other")["id"], "source_slot": slot_of(schematic.node("other"), "width"),
                                      "sink_node_id": schematic.node("driven")["id"], "sink_slot": slot_of(schematic.node("driven"), "width")})
    editor.wait_idle()
    editor.call("level_get_kit_thumbnails", {"request_all": True, "scene_name": first})
    editor.call("level_edit_kit_shape", {"shape": SHAPE})
    editor.wait_idle()

    class State(Everything):
        def __init__(self):
            super().__init__(editor, session, scenes)
            for scene in scenes:
                self.scenes[scene]["schematic"] = editor.call("get_schematic", {"scene_name": scene})["connections"]
                self.scenes[scene]["layouts"] = editor.call("level_get_layouts", {"scene_name": scene})

    values = lambda scene, name: files.pieces_of(editor, scene)[name]["parameters"]
    start = State()
    follows = lambda: all(piece["follows_kit"] for scene in scenes for piece in files.pieces_of(editor, scene).values())
    width, height, seed = session.input("width"), session.input("height"), session.input("seed")
    output = session.output()
    connectors = {node["parameters"]["name"]: node for node in session.nodes("connector")}
    handles = [node for node in session.nodes("handle") if session.links(node, "parameter")[0]["source_node_id"] == width["id"]]
    handle_parameters = lambda: [entry["parameter"] for entry in editor.call("level_get_piece_handles", {"scene_name": first, "node_id": ids["wide"]})["handles"]]
    warnings_of = lambda node: next(entry for entry in session.graph()["nodes"] if entry["id"] == node["id"]).get("warnings", [])

    # What a member or an input refers to is a link: without it the last good shape stays, and the message names the node.
    for label, node, pin, message in (("a handle without its parameter", handles[0], "parameter", "the pin 'parameter' has no link"),
                                      ("an input with a derive rule without its seed", width, "seed", "the input 'width' can take its value from the seed")):
        session.unlink(session.links(node, pin)[0])
        editor.wait_idle()
        shown = problems(editor, first).get(SHAPE, "")
        check(f"{label} leaves the shape in use, and says so", message in shown and bool(warnings_of(node)) and State().scenes == start.scenes, f"{shown}; {warnings_of(node)}; {start.difference(State())}")
        step(editor, "undo")
        check("which the undo takes back", State() == start and not problems(editor, first), start.difference(State()))
    link = next(link for link in session.links(output, "handles") if link["source_node_id"] == handles[0]["id"])
    before = handle_parameters()
    session.unlink(link)
    editor.wait_idle()
    check("a handle without its link to the Shape Output is not of the shape, and says so",
          len(handle_parameters()) == len(before) - 1 and any("Not of the shape" in warning for warning in warnings_of(handles[0])) and follows() and not problems(editor, first), f"{handle_parameters()}, {warnings_of(handles[0])}")
    step(editor, "undo")
    check("the undo gives it back", handle_parameters() == before and State() == start, start.difference(State()))

    # A rename is one edit: what is linked to the input has the new name with it.
    count = undo_depth(editor)
    session.set(width, name="breadth")
    editor.wait_idle()
    wide = values(first, "wide")
    check("after a rename each piece has its value under the new name", wide.get("breadth") == 2.0 and "width" not in wide and values(second, "driven")["breadth"] == 2.0 and follows() and not problems(editor, first) and undo_depth(editor) == count + 1, json.dumps([wide, problems(editor, first)]))
    check("and its handles are of the new name", handle_parameters() == ["breadth" if name == "width" else name for name in before] and before.count("width") == 2, str(handle_parameters()))
    links = [(link["source_pin"], link["sink_pin"]) if "source_pin" in link else link for link in Schematic(editor, second).links]
    editor.call("schematic_set_parameter", {"scene_name": second, "node_id": number, "parameters": {"value": 3.0}})
    editor.wait_idle()
    check("the schematic's links drive it", values(second, "other")["breadth"] == values(second, "driven")["breadth"] == 3.0, f"{values(second, 'driven')}, {links}")
    slot = editor.call("get_inventory_slots", {})["hotbar"][0]["kit_item"]
    layout = editor.call("level_get_layouts", {"scene_name": first})["layouts"][0]
    check("the slots and the layout's item have it", "breadth" in slot["parameters"] and layout["items"][0]["parameters"].get("breadth") == 2.5 and not layout.get("problem"), json.dumps([slot, layout["items"]])[:500])
    for _ in range(2):  # the number and the name
        step(editor, "undo")
    check("the undo gives the name, the values, the links and the slots back", State() == start and "width" in editor.call("get_inventory_slots", {})["hotbar"][0]["kit_item"]["parameters"], start.difference(State()))

    connections = lambda name: sorted((c["connector"], c["other_name"], c["other_connector"], c["joined"]) for c in editor.call("level_get_connections", {"scene_name": first, "node_id": ids[name]})["connections"])
    switched_off = lambda: sorted(editor.call("level_get_connectors", {"scene_name": first, "node_ids": [ids["wide"]]})["pieces"][0]["disabled_connectors"])
    session.set(connectors["top"], name="crown")
    editor.wait_idle()
    in_schematic = {entry["owner_name"]: (entry["connector"], entry["target_connector"], entry["state"], entry["drawn"]) for entry in editor.call("get_schematic", {"scene_name": first})["connections"]}
    check("the schematic shows its connection by the new name", in_schematic["top"] == ("base", "crown", "active", "link"), str(in_schematic))
    check("a renamed connector keeps the connections and the switches", connections("top") == [("base", "plain", "crown", True)] and switched_off() == ["back", "crown"] and follows(), json.dumps([connections("top"), switched_off()]))
    step(editor, "undo")
    check("its undo too", State() == start, start.difference(State()))
    editor.call("geometry_graph_remove_node", {"node_id": connectors["right"]["id"]})
    editor.wait_idle()
    check("a connector that is gone drops its connection", connections("side") == [] and connections("top") != [], json.dumps(connections("side")))
    step(editor, "undo")
    check("which the undo gives back", State() == start, start.difference(State()))

    # A run of every kind of edit with edits of the scenes between them, through both definitions of each.
    extra = {}

    def add_extra():
        extra["id"] = editor.call("geometry_graph_add_node", {"type": "group_input"})["id"]

    seed = session.input("seed")
    edits = [
        lambda: session.set(seed, max=5),
        lambda: editor.call("level_set_piece_parameters", {"scene_name": first, "node_id": ids["plain"], "parameters": {"width": 1.25, "seed": 4}}),
        lambda: session.set(session.input("height"), default=0.5, max=0.75),
        lambda: session.set(seed, order=4),
        add_extra,
        lambda: session.set(extra, name="extra", type="float", order=3, unit="m", min=0.0, max=1.0, default=0.25),
        lambda: editor.call("level_set_piece_parameters", {"scene_name": second, "node_id": files.pieces_of(editor, second)["other"]["id"], "parameters": {"extra": 0.5}}),
        lambda: session.set(extra, name="more"),
        lambda: editor.call("delete_nodes", {"scene_name": first, "names": ["same"]}),
        lambda: session.set(session.input("width"), name="breadth"),
        lambda: session.unlink(link),
        lambda: editor.call("geometry_graph_connect", link),
        lambda: editor.call("level_place_pieces", {"scene_name": second, "pieces": [{"shape": SHAPE, "name": "late", "position": [6.0, 0.0, 0.0], "parameters": {"breadth": 3.0, "more": 0.75}}]}),
        lambda: session.set(next(node for node in session.nodes("connector") if node["parameters"]["name"] == "right"), name="east"),
        lambda: session.set(output, collision="none"),
        lambda: session.set(output, material_slots=["wood"]),
        lambda: session.set(output, material_slots=["wood", "stone"]),
        lambda: session.set(session.nodes("math")[0], b=-0.75),
    ]
    states = [State()]
    check_run(editor, State, edits, states, "a run of edits of the declaration")
    check("in which each edit but those of the names changed the pieces", len({state.thumbnail for state in states}) >= 8, str([state.thumbnail for state in states])[:900])

    # A connector that only some values have: its connection and its switch wait for it, also while the declaration changes.
    count = undo_depth(editor)
    is_low = editor.call("geometry_graph_add_node", {"type": "compare"})["id"]
    editor.call("geometry_graph_set_parameter", {"node_id": is_low, "parameters": {"operation": 1, "b": 1.5}})
    only_if = next(entry["slot"] for entry in connectors["top"]["inputs"] if entry["name"] == "only if")
    editor.call("geometry_graph_connect", {"source_node_id": session.input("height")["id"], "source_slot": 0, "sink_node_id": is_low, "sink_slot": 0})
    editor.call("geometry_graph_connect", {"source_node_id": is_low, "source_slot": 0, "sink_node_id": connectors["top"]["id"], "sink_slot": only_if})
    editor.wait_idle()
    has_top = lambda name: any(entry["name"] in ("top", "crown") for entry in editor.call("level_get_connectors", {"scene_name": first, "node_ids": [ids[name]]})["pieces"][0]["connectors"])
    check("a condition on a connector changes no piece that has it", has_top("plain") and connections("top") == [("base", "plain", "top", True)] and follows() and not problems(editor, first), json.dumps(connections("top")))
    old = {name: values(first, name)["height"] for name in ("plain", "wide")}
    for name in old:
        step(editor, "level_set_piece_parameters", {"scene_name": first, "node_id": ids[name], "parameters": {"height": 2.0}})
    check("a piece without the connector keeps the record of its connection and its switch", not has_top("plain") and not has_top("wide") and connections("top") == [("base", "plain", "top", False)] and switched_off() == ["back", "top"], json.dumps([connections("top"), switched_off()]))
    session.set(output, description="Another text")
    editor.wait_idle()
    check("also when the declaration changes", connections("top") == [("base", "plain", "top", False)] and switched_off() == ["back", "top"], json.dumps([connections("top"), switched_off()]))
    session.set(connectors["top"], name="crown")
    editor.wait_idle()
    check("and with a new name", connections("top") == [("base", "plain", "crown", False)] and switched_off() == ["back", "crown"], json.dumps([connections("top"), switched_off()]))
    for name, height in old.items():
        step(editor, "level_set_piece_parameters", {"scene_name": first, "node_id": ids[name], "parameters": {"height": height}})
    check("which work again once the values have it", has_top("plain") and connections("top") == [("base", "plain", "crown", True)] and switched_off() == ["back", "crown"] and follows(), json.dumps([connections("top"), switched_off()]))
    while undo_depth(editor) > count:
        step(editor, "undo")
    check("and the undo gives all of it back", State() == start, start.difference(State()))

    # A drive at once after the declaration changed, before every piece has its new mesh.
    many = make_scene(editor, [{"shape": SHAPE, "name": f"b{i}", "position": [2.0 * (i % 25), 0.0, 2.0 * (i // 25)], "parameters": {"width": 0.5 + 0.002 * i}} for i in range(600)])
    last = add_value(editor, many, "float", {"value": 2.0}, [-600.0, 0.0])
    node = Schematic(editor, many).node("b599")
    editor.call("schematic_connect", {"scene_name": many, "source_node_id": last, "sink_node_id": node["id"], "sink_slot": slot_of(node, "width")})
    editor.wait_idle()
    session.set(session.input("seed"), max=7)
    editor.call("schematic_set_parameter", {"scene_name": many, "node_id": last, "parameters": {"value": 3.0}})
    refusal = files.call_error(editor, "physics_play", {"scene_name": many})
    editor.wait_idle()
    refusals = [link.get("refusal", "") for link in Schematic(editor, many).links]
    check("a link drives a piece whose mesh is still to come", files.pieces_of(editor, many)["b599"]["parameters"]["width"] == 3.0 and not any(refusals), str(refusals))
    check("a play waits for the last piece", "not finished" in refusal, refusal)
    for _ in range(2):
        editor.call("undo")
    editor.wait_idle()
    before = files.pieces_of(editor, many)
    seed = session.input("seed")
    editor.call("save_scene", {"scene_name": many, "path": os.path.join(work, "many.gltf")})
    errors = [files.call_error(editor, "geometry_graph_set_parameter", {"node_id": seed["id"], "parameters": {"max": 8}}),
              files.call_error(editor, "level_edit_kit_shape", {"shape": SHAPE, "action": "read_file"})]
    wait_until(editor, "the save ends", lambda: not files.call_error(editor, "get_geometry_graph", {}))
    editor.wait_idle()
    check("while a save runs neither an edit nor a file changes the shape", all("save is in progress" in error for error in errors) and files.pieces_of(editor, many) == before, str(errors))
    editor.close(many)

    # What holds the scenes as they are.
    scenes = (first, second)
    editor.call("level_edit_kit_shape", {"shape": SHAPE})
    editor.wait_idle()
    before = State()
    session.save()
    step(editor, "physics_play", {"scene_name": second})
    text = open(file_path, encoding="utf-8").read()
    with open(file_path, "w", encoding="utf-8") as file:
        file.write(text)
    error = files.call_error(editor, "level_edit_kit_shape", {"shape": SHAPE, "action": "read_file"})
    step(editor, "physics_stop", {"scene_name": second, "result": "revert"})
    check("while a scene plays no file is taken into use", "play" in error and State() == before, f"{error}, {before.difference(State())}")
    handle = next(entry["index"] for entry in editor.call("level_get_piece_handles", {"scene_name": first, "node_id": ids["wide"]})["handles"] if entry["parameter"] == "height")
    count = undo_depth(editor)
    editor.call("level_drag_piece_handle", {"scene_name": first, "node_id": ids["wide"], "index": handle, "offset": 0.5, "release": False})
    session.set(session.input("seed"), max=6)
    editor.wait_idle()
    check("an edit ends the drag of a piece's handle", values(first, "wide")["height"] == 1.0 and values(first, "wide")["seed"] == 6 and undo_depth(editor) == count + 1, json.dumps(values(first, "wide")))
    step(editor, "undo")
    check("and its undo gives the state before both", State() == before, before.difference(State()))
    # A scene that was closed and opened again, and the undo steps of before.
    path = os.path.join(work, "again.gltf")
    session.set(session.input("height"), default=0.5, max=0.5)
    editor.wait_idle()
    editor.save(first, path)
    editor.close(first)
    loaded = editor.load(path)
    editor.call("undo")
    editor.wait_idle()
    pieces = files.pieces_of(editor, loaded)
    check("after a scene was closed and opened again its pieces have the shape in use", all(piece["follows_kit"] for piece in pieces.values()) and heights(editor, loaded, ("wide",)) == {"wide": 0.5}, json.dumps([piece["problem"] for piece in pieces.values()]))
    editor.stop()
    check("the editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))


LATE_COUNT = 300  # each of a size of its own: more brushes than the time of one step makes


def run_preview(exe, work, screenshot):
    shapes = {"architecture.door_wall": ("length", "height"), "prop.crate": ("width", "height")}  # by the wall height; from the seed
    workdir, _ = make_workdir(work, "preview")
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scenes = [make_scene(editor, [{"shape": shape, "name": shape, "position": [0.0, 0.0, 0.0]} for shape in shapes]) for _ in range(2)]

    def set_lengths(scene, module, wall_height):
        editor.call("set_scene_settings", {"scene_name": scene, "merge": True, "settings": {"_version": 4, "level": {"_version": 1, "module": module, "wall_height": wall_height}}})
        editor.wait_idle()

    def compare(label, scene, shape):
        placed = editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": shape, "position": [0.0, 0.0, 0.0]}]})["pieces"][0]["id"]
        editor.wait_idle()
        piece = next(piece for piece in editor.call("level_get_pieces", {"scene_name": scene})["pieces"] if piece["id"] == placed)["parameters"]
        shown, expected = {}, {}
        for node in session.nodes("group_input"):
            name, labels = node["parameters"]["name"], node["parameters"].get("labels")
            shown[name]    = node["output_payloads"][0]["value"]
            expected[name] = labels.index(piece[name]) if labels else piece[name]
        check(f"{label}: the inputs of {shape} have the values of a new piece", len(shown) > 3 and not files.first_difference(shown, expected), json.dumps([shown, expected]))
        return tuple(shown[name] for name in shapes[shape])

    files.window_labels(editor, scenes[0])
    values = []
    for shape in shapes:
        editor.call("level_edit_kit_shape", {"shape": shape})
        values.append(compare("opened", scenes[0], shape))
        if screenshot:
            editor.call("geometry_graph_set_view", {"zoom": 0.5})
            editor.wait_frames(5)
            editor.call("capture_screenshot", {"path": os.path.abspath(screenshot.replace(".png", f"_{shape}.png"))})
    set_lengths(scenes[0], 2.0, 4.0)
    values.append(compare("after an edit of the lengths", scenes[0], shape))
    set_lengths(scenes[1], 1.5, 3.5)
    editor.wait_idle()
    values.append(compare("after an edit of the lengths of the other scene", scenes[0], shape))
    files.window_labels(editor, scenes[1])
    editor.call("level_edit_kit_shape", {"shape": shape})  # shown again; it stayed open
    values.append(compare("after the window goes to the other scene", scenes[1], shape))
    check("the lengths change the values", values[0][1] == 3.0 and values[2] == values[3] and len({values[1], values[2], values[4]}) == 3, str(values))
    editor.call("level_edit_kit_shape", {"shape": "architecture.door_wall"})
    session.set(session.input("height"), default=2.0)
    check("an edit of a default that is not saved shows", compare("after an edit of a default", scenes[1], "architecture.door_wall")[1] == 7.0 and session.level()[0]["unsaved_edits"], "")
    editor.stop()


def add_height_factor(editor, session):
    """A math node the height goes through, times 1. Returns its id and its index among the math nodes."""
    height = session.input("height")["id"]
    sinks = session.value_sinks({"id": height})
    factor = editor.call("geometry_graph_add_node", {"type": "math"})["id"]
    editor.call("geometry_graph_set_node_layout", {"node_id": factor, "position": [320.0, -480.0]})
    session.set({"id": factor}, operation=2, b=1.0)
    editor.call("geometry_graph_connect", {"source_node_id": height, "source_slot": 0, "sink_node_id": factor, "sink_slot": 0})
    for node, slot in sinks:
        editor.call("geometry_graph_disconnect", {"source_node_id": height, "source_slot": 0, "sink_node_id": node, "sink_slot": slot})
        editor.call("geometry_graph_connect", {"source_node_id": factor, "source_slot": 0, "sink_node_id": node, "sink_slot": slot})
    editor.wait_idle()
    return factor, [node["id"] for node in session.nodes("math")].index(factor)


def run_nested(exe, work, screenshot):
    """machine.gear: its teeth are a nested group that runs for each index."""
    workdir, kit_shapes = make_workdir(work, "nested")
    file_path = os.path.join(kit_shapes, f"{GEAR}.json")
    shipped = open(file_path, encoding="utf-8").read()
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    first = make_scene(editor, [{"shape": GEAR, "name": "web", "position": [0.0, 0.0, 0.0]}, {"shape": GEAR, "name": "spoked", "position": [2.0, 0.0, 0.0], "parameters": {"body": "spokes", "teeth": 30}}])
    second = make_scene(editor, [{"shape": GEAR, "name": "other", "position": [0.0, 0.0, 0.0]}])
    names = ("web", "spoked")
    show_graph(editor, first, GEAR, 0.4)
    everything = lambda: Everything(editor, session, (first, second), with_graph=False)

    def shown():
        """What is seen of the pieces: a mesh key tells the graphs of a shape apart, also those of equal meshes."""
        state = everything().without("mesh_key")
        state.thumbnail = None
        return state

    graph_of = lambda: Everything(editor, session, ()).graph
    start = everything()
    thickness = heights(editor, first, names)
    check("the hub is the highest of the gears", thickness == dict.fromkeys(names, 0.1), json.dumps(thickness))

    def group_of(label):
        return next(node for node in session.graph()["nodes"] if (node.get("group") or {}).get("label") == label)

    def enter(label):
        editor.call("geometry_graph_group", {"action": "enter", "node_id": group_of(label)["id"]})
        editor.wait_idle()
        editor.wait_frames(5)

    check("the groups of the gear run for each index", all(group_of(label)["group"]["for_each"] for label in ("Teeth", "Spokes")), "")
    enter("Teeth")
    check("the group is entered in the shape, and entering it changes nothing", len(session.level()) == 2 and start == everything(), json.dumps(session.level())[:300])

    # The thickness of a tooth goes through a factor.
    extrusion = session.nodes("extrusion")[0]
    front = session.links(extrusion, "front")[0]
    factor = editor.call("geometry_graph_add_node", {"type": "math"})["id"]
    editor.call("geometry_graph_set_node_layout", {"node_id": factor, "position": [600.0, -300.0]})
    session.set({"id": factor}, operation=2, b=1.0)
    editor.call("geometry_graph_connect", {"source_node_id": front["source_node_id"], "source_slot": 0, "sink_node_id": factor, "sink_slot": 0})
    session.unlink(front)
    editor.call("geometry_graph_connect", dict(front, source_node_id=factor, source_slot=0))
    editor.wait_idle()
    check("a factor of 1 gives the same bounds", heights(editor, first, names) == thickness, json.dumps(heights(editor, first, names)))
    before = everything()
    depth = undo_depth(editor)
    session.set({"id": factor}, b=2.0)
    editor.wait_idle()
    thick = dict.fromkeys(names, 0.16)
    check("an edit in the group reaches the pieces of every scene without a save, in one undo entry",
          heights(editor, first, names) == thick and heights(editor, second, ("other",)) == {"other": 0.16} and undo_depth(editor) == depth + 1 and open(file_path, encoding="utf-8").read() == shipped,
          json.dumps([heights(editor, first, names), heights(editor, second, ("other",)), undo_depth(editor) - depth]))
    changed, thick_looks = everything(), shown()
    step(editor, "undo")
    check("its undo gives the shape back", everything() == before, before.difference(everything()))
    step(editor, "redo")
    check("its redo the edit", everything() == changed, changed.difference(everything()))
    step(editor, "undo")

    # A drag on the canvas of the group.
    index = [node["id"] for node in session.nodes("math")].index(factor)
    x, y = item_center(editor, "B", index, GRAPH_WINDOW)
    seen = []
    drag(editor, "B", 60.0, index, GRAPH_WINDOW)
    for to in (None, 90.0, 120.0):
        if to is not None:
            move_mouse(editor, x + to, y)
        seen.append((heights(editor, first, names), heights(editor, second, ("other",))["other"]))
    if screenshot:
        editor.call("capture_screenshot", {"path": os.path.abspath(screenshot)})
    release(editor)
    check("each step of a drag reaches every piece", len({other for _, other in seen}) == 3 and all(shown == dict.fromkeys(names, other) for shown, other in seen) and heights(editor, first, names) == seen[-1][0], json.dumps(seen))
    step(editor, "undo")
    check("the drag is one undo entry", everything() == before, before.difference(everything()))

    # The rows of the formulas: a rename keeps the links.
    formulas = session.nodes("formulas")[0]
    looks = shown()
    links = len(session.graph()["links"])
    graph = graph_of()
    session.set(formulas, rows=[row.replace("out =", "outward =") for row in formulas["parameters"]["rows"]])
    editor.wait_idle()
    outputs = [pin["name"] for pin in session.nodes("formulas")[0]["outputs"]]
    check("a renamed row keeps its links and the pieces", "outward" in outputs and "out" not in outputs and len(session.graph()["links"]) == links and shown() == looks, str(outputs))
    error = files.call_error(editor, "geometry_graph_set_parameter", {"node_id": formulas["id"], "parameters": {"rows": ["turn = 2 *", *formulas["parameters"]["rows"][1:]]}})
    check("a formula that does not read is refused by its row, and the shape stays", "turn" in error and shown() == looks, error)
    step(editor, "undo")
    check("the rename is one undo entry", graph_of() == graph, "")

    depth = undo_depth(editor)
    x, y = item_center(editor, "z", window=GRAPH_WINDOW)
    editor.call("mouse_click", {"x": x, "y": y})
    editor.call("key_press", {"key": "a", "modifiers": IMGUI_CTRL})
    editor.call("type_text", {"text": "across = -sin(turn)"})
    editor.call("key_press", {"key": "enter"})
    editor.wait_frames(3)
    editor.wait_idle()
    rows = session.nodes("formulas")[0]["parameters"]["rows"]
    check("a row renamed in its field is renamed in the rows that read it, in one undo entry",
          rows[2] == "across = -sin(turn)" and "across" in rows[3] and "across" in rows[4] and undo_depth(editor) == depth + 1 and shown() == looks and len(session.graph()["links"]) == links, str(rows))
    step(editor, "undo")
    check("its undo gives all the rows back", graph_of() == graph, "")

    # A run without a part: the message names the index and the node.
    session.set({"id": factor}, b=0.0)
    editor.wait_idle()
    message = problems(editor, first).get(GEAR, "")
    check("teeth without a depth give no shape: the message names the index and the pieces keep the last good one",
          "at index 0" in message and "no depth" in message and everything() == before, f"{message}; {before.difference(everything())}")
    step(editor, "undo")
    check("its undo clears the message", GEAR not in problems(editor, first) and everything() == before, before.difference(everything()))

    # Save in the group, leave it, a copy of its node.
    session.set({"id": factor}, b=2.0)
    session.save()
    entries = {entry["asset"]["label"]: entry["asset"] for entry in read_json(file_path)["groups"]}
    check("Save in the group writes it into the file of the shape", any(node["type"] == "math" and node["parameters"]["b"] == 2.0 for node in entries["Teeth"]["nodes"]) and set(entries) == {"Teeth", "Spokes"}, str(set(entries)))
    editor.call("geometry_graph_group", {"action": "leave"})
    editor.wait_idle()
    check("the shape's own graph is entered again, and the pieces stay", len(session.level()) == 1 and shown() == thick_looks, thick_looks.difference(shown()))
    teeth = group_of("Teeth")
    editor.call("geometry_graph_clipboard", {"action": "copy", "node_ids": [teeth["id"]]})
    pasted = editor.call("geometry_graph_clipboard", {"action": "paste", "position": [1600.0, -700.0]})["node_ids"][0]
    editor.wait_idle()
    copy = next(node for node in session.graph()["nodes"] if node["id"] == pasted)
    check("a pasted group runs for each index too, of the same group", copy["group"]["for_each"] and copy["group"]["entry"] == teeth["group"]["entry"] and shown() == thick_looks, json.dumps(copy["group"])[:300])
    step(editor, "undo")
    editor.stop()
    check("the editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))

    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = make_scene(editor, [{"shape": GEAR, "name": "web", "position": [0.0, 0.0, 0.0]}])
    check("a later session reads the group of the file", heights(editor, scene, ("web",)) == {"web": 0.16} and not problems(editor, scene), json.dumps(problems(editor, scene)))
    editor.stop()


def run_late(exe, work, _screenshot):
    """A drag with more pieces than a step has time for, the last of them a pile: what rests on a piece follows the mesh it shows in the end."""
    workdir, _ = make_workdir(work, "late")
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    x = 2000.0  # out of the view: these take their meshes last
    pile = [("below", 0.0, 3.5), ("support", 1.0, 3.0), ("rider", 2.5, 2.0), ("upper", 3.5, 1.5)]  # a joined one, one on it, one on that
    pieces = [{"shape": SHAPE, "name": f"b{i}", "position": [2.0 * (i % 25), 0.0, 2.0 * (i // 25)], "parameters": {"width": 0.5 + 0.002 * i}} for i in range(LATE_COUNT)]
    pieces += [{"shape": SHAPE, "name": name, "position": [x, y, 0.0], "parameters": {"width": width, "depth": width}} for name, y, width in pile]
    scene = make_scene(editor, pieces)
    ids = {name: piece["id"] for name, piece in files.pieces_of(editor, scene).items()}
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": ids["support"], "connector": "base", "to_piece_id": ids["below"], "to_connector": "top"})
    for name in ("rider", "upper"):
        step(editor, "level_snap_to_surface", {"scene_name": scene, "node_ids": [ids[name]], "attach": True})
    show_graph(editor, scene)
    _, index = add_height_factor(editor, session)
    names = [name for name, _, _ in pile]

    def shown():
        placed = files.pieces_of(editor, scene)
        return [round(value, 3) for name in names for value in (placed[name]["world_aabb"]["min"][1], placed[name]["world_aabb"]["max"][1])]

    def piled(height):
        return [round(value * height, 3) for value in (0, 1, 1, 2, 2, 3, 3, 4)]

    start = shown()
    check("a pile of four stands", start == piled(1.0), str(start))
    editor.call("clear_undo_history")
    editor.call("set_log_levels", {"loggers": {"editor.scene": "trace"}})
    log_start = len(editor.read_log())
    x, y = item_center(editor, "B", index, GRAPH_WINDOW)
    drag(editor, "B", 60.0, index, GRAPH_WINDOW)
    seen = []
    for to in (None, 90.0, 35.0, 120.0):
        if to is not None:
            move_mouse(editor, x + to, y)
        height = heights(editor, scene, ("support",))["support"]
        seen.append((height, shown()))
    log = editor.read_log()[log_start:]
    editor.call("set_log_levels", {"loggers": {"editor.scene": "info"}})
    counts = [int(line.split("the last ")[1].split(" pieces")[0]) for line in log.splitlines() if "pieces show the step" in line]
    check("the steps have no time for every piece", bool(counts) and max(counts) < len(pieces), str(counts))
    check("at rest after each step the pile stands on what shows", all(state == piled(height) for height, state in seen) and len({height for height, _ in seen}) == len(seen), json.dumps(seen))
    release(editor)
    check("the release leaves it so", shown() == seen[-1][1], json.dumps([shown(), seen[-1]]))
    step(editor, "undo")
    check("its undo gives the start back", shown() == start, str(shown()))
    step(editor, "redo")
    check("its redo the release", shown() == seen[-1][1], str(shown()))
    step(editor, "undo")
    drag(editor, "B", 80.0, index, GRAPH_WINDOW)
    moved = shown() != start
    editor.call("key_press", {"key": "escape"})
    editor.wait_idle()
    check("Escape gives the start back", moved and shown() == start, str(shown()))
    release(editor)
    session.set({"id": session.nodes("math")[index]["id"]}, b=1.5)
    editor.wait_idle()
    check("an edit without a drag moves the pile too", shown() == piled(1.5), str(shown()))
    editor.stop()
    check("the editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))


USER_FILES = "config/editor/kit_shapes"
TOWER = "user.round_tower"
GATE = "user.town_gate"


def run_geometry(exe, work, screenshot):
    """architecture.opening_wall: a wall that geometry nodes cut an opening into."""
    workdir, _ = make_workdir(work, "geometry")
    scene_path = os.path.join(work, "openings.gltf")
    openings = {"window": {}, "left": {"opening_x": -1.2, "opening_width": 0.6}, "door": {"opening_x": 0.3, "sill_height": 0.0, "opening_height": 2.2}, "wide": {"length": 6.0, "opening_width": 5.0, "opening_height": 0.8, "sill_height": 1.8}}
    pieces = [{"shape": OPENING_WALL, "name": name, "position": [5.0 * (i % 2) - 2.5, 0.0, -4.0 * (i // 2)], "parameters": values} for i, (name, values) in enumerate(openings.items())]
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = make_saved_scene(editor, pieces, scene_path)
    placed = files.pieces_of(editor, scene)
    names = tuple(openings)
    check("the walls stand at their sizes", widths(editor, scene, names) == {"window": 4.0, "left": 4.0, "door": 4.0, "wide": 6.0} and heights(editor, scene, names) == dict.fromkeys(names, 3.0), json.dumps(widths(editor, scene, names)))
    at = lambda name: next(entry["position"] for entry in editor.call("level_get_connectors", {"scene_name": scene, "node_ids": [placed[name]["id"]]})["pieces"][0]["connectors"] if entry["name"] == "opening_front")
    check("the opening's connector is at its foot", [round(value, 4) for value in at("left")] == [round(value, 4) for value in (-2.5 + 5.0 - 1.2, 0.9, 0.125)], str(at("left")))
    exported = editor.export(scene)
    check("the scene is prepared", exported.get("state") == "done" and editor.status(scene)["matches"], json.dumps(exported)[:300])
    keys = set(pav.mesh_items(editor.status(scene)["prepared_asset"]))
    if screenshot:
        editor.call("capture_screenshot", {"path": os.path.abspath(screenshot)})
    editor.stop()
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = editor.load(scene_path)
    status = editor.status(scene)
    check("a later session makes the same meshes: the prepared scene matches", status["matches"] and set(pav.mesh_items(status["prepared_asset"])) == keys and len(keys) >= 4, json.dumps(status.get("mismatch")))

    show_graph(editor, scene, OPENING_WALL)
    log_start = len(editor.read_log())
    # A geometry that is no part: the disc is open.
    part = session.nodes("geometry_part")[0]["id"]
    disc = editor.call("geometry_graph_add_node", {"type": "mesh_disc"})["id"]
    good = Everything(editor, session, (scene,), with_graph=False)
    editor.call("geometry_graph_connect", {"source_node_id": disc, "source_slot": 0, "sink_node_id": part, "sink_slot": 0})
    editor.wait_idle()
    message = problems(editor, scene).get(OPENING_WALL, "")
    marked = [node["type"] for node in session.graph()["nodes"] if any("open at" in warning for warning in node.get("warnings", []))]
    check("an open geometry gives no shape: the message names the node, and the pieces keep the last good one",
          "the node 'Geometry Part': the geometry is open at 32 edges" in message and "geometry_part" in marked and good == Everything(editor, session, (scene,), with_graph=False), f"{message}; {marked}; {good.difference(Everything(editor, session, (scene,), with_graph=False))}")
    step(editor, "undo")
    check("its undo gives the shape back", OPENING_WALL not in problems(editor, scene) and good == Everything(editor, session, (scene,), with_graph=False), good.difference(Everything(editor, session, (scene,), with_graph=False)))
    check("geogram throws nothing", "cannot be cut" not in editor.read_log()[log_start:], "")

    factor, _ = add_height_factor(editor, session)
    editor.close(scene)
    for count, sizes in ((1, "one size"), (500, "one size"), (500, "all different")):
        measure_drag(editor, session, factor, count, sizes, shape=OPENING_WALL, vary=("length", 2.5), step_x=6.0, zoom=0.35)
    editor.stop()
    check("the editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))


def triangles_of(piece):
    """The triangles of the body of a piece with a triangle mesh."""
    return int(piece["physics"]["collision_shape"].split("triangles = ")[1].split(")")[0])


def run_region(exe, work, screenshot):
    """architecture.window_row: the face of a wall minus its windows, a 2D region, extruded; its shape_output asks for a closed mesh."""
    workdir, _ = make_workdir(work, "region")
    scene_path = os.path.join(work, "windows.gltf")
    rows = {"three": {}, "round": {"length": 3.0, "windows": 2, "window_width": 0.9, "arch_radius": 0.45, "sill_depth": 0.04}, "flat": {"length": 6.0, "windows": 6, "window_width": 0.6, "arch_radius": 0.0},
            "crowded": {"length": 2.0, "windows": 8}, "four": {"length": 2.0, "windows": 4}, "fewer": {"length": 2.0, "windows": 3}}
    pieces = [{"shape": WINDOW_ROW, "name": name, "position": [8.0 * (i % 2) - 4.0, 0.0, -4.0 * (i // 2)], "parameters": values} for i, (name, values) in enumerate(rows.items())]
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = make_saved_scene(editor, pieces, scene_path)
    placed = files.pieces_of(editor, scene)
    names = tuple(rows)
    check("the walls stand at their sizes", widths(editor, scene, names) == {"three": 4.0, "round": 3.0, "flat": 6.0, "crowded": 2.0, "four": 2.0, "fewer": 2.0} and heights(editor, scene, names) == dict.fromkeys(names, 3.0),
          json.dumps(widths(editor, scene, names)))
    depth = {name: round(placed[name]["world_aabb"]["max"][2] - placed[name]["world_aabb"]["min"][2], 4) for name in ("three", "round")}
    check("a wall is as deep as its thickness, and sill boards stand out of its faces", depth == {"three": 0.25, "round": 0.33}, json.dumps(depth))
    counts = {name: triangles_of(placed[name]) for name in names}
    check("a wall has as many windows as its length has room for: eight asked for are four", counts["crowded"] == counts["four"] and counts["four"] > counts["fewer"] and counts["flat"] > 0, json.dumps(counts))
    check("every piece has a body that keeps the windows open", all(placed[name]["collision"] == "triangle_mesh" and placed[name]["problem"] == "" for name in names), "")
    exported = editor.export(scene)
    check("the scene is prepared", exported.get("state") == "done" and editor.status(scene)["matches"], json.dumps(exported)[:300])
    keys = set(pav.mesh_items(editor.status(scene)["prepared_asset"]))
    if screenshot:
        editor.call("capture_screenshot", {"path": os.path.abspath(screenshot)})
    editor.stop()
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = editor.load(scene_path)
    status = editor.status(scene)
    check("a later session makes the same meshes: the prepared scene matches", status["matches"] and set(pav.mesh_items(status["prepared_asset"])) == keys and len(keys) >= 6, json.dumps(status.get("mismatch")))

    # At every corner of its ranges, but for the detail: a piece where the wall is 0.15 m or more higher than the crown, which the
    # handles of the sill and of the height of a window stop at; the check refuses the others.
    shape = shape_of(editor, scene, WINDOW_ROW)
    ranges = [(parameter["name"], parameter["min"], parameter["max"]) for parameter in shape["parameters"] if "min" in parameter and parameter["name"] not in ("seed", "detail")]
    corners = [{name: (high if (corner >> bit) & 1 else low) for bit, (name, low, high) in enumerate(ranges)} for corner in range(2 ** len(ranges))]
    fitting = [values for values in corners if values["height"] - values["sill_height"] - values["window_height"] >= 0.15]
    editor.call("create_scene")
    editor.wait_idle()
    sweep = editor.scene_names()[-1]
    error = files.call_error(editor, "level_place_pieces", {"scene_name": sweep, "pieces": [
        {"shape": WINDOW_ROW, "name": f"corner {i}", "position": [70.0 * (i % 16), 0.0, 40.0 * (i // 16)], "parameters": values} for i, values in enumerate(fitting)]})
    editor.wait_idle()
    swept = files.pieces_of(editor, sweep)
    refused = [piece["parameters_text"] for piece in swept.values() if piece["problem"] != "" or triangles_of(piece) == 0]
    check(f"the {len(fitting)} corners of its ranges with wall over the windows are pieces",
          error == "" and len(ranges) == 9 and len(fitting) == 320 and len(swept) == len(fitting) and not refused, f"{error}; {len(fitting)} of {len(corners)}; {len(swept)} pieces; {refused[:3]}")
    most = max(triangles_of(piece) for piece in swept.values())
    check("none of them has more triangles than the kit's ceiling", most <= 2000, str(most))
    error = files.call_error(editor, "level_place_pieces", {"scene_name": sweep, "pieces": [{"shape": WINDOW_ROW, "name": "too high", "position": [0.0, 0.0, -50.0], "parameters": {"sill_height": 1.5}}]})
    check("a sill that leaves no wall over the windows is refused with the lengths", "the windows leave 0.100 m of wall over them, less than 0.150 m" in error and len(files.pieces_of(editor, sweep)) == len(fitting), error)
    editor.close(sweep)

    show_graph(editor, scene, WINDOW_ROW, zoom=0.4)
    check("the shape asks for a closed mesh", session.output()["parameters"]["require_closed"] is True, "")
    good = Everything(editor, session, (scene,), with_graph=False)
    solid = session.nodes("extrude_region")[0]
    session.set(solid, front_end="open")
    editor.wait_idle()
    message = problems(editor, scene).get(WINDOW_ROW, "")
    marked = [node["type"] for node in session.graph()["nodes"] if any("not closed" in warning for warning in node.get("warnings", []))]
    check("a wall without its front gives no shape: the message names the node and the open edges, and the pieces keep the last good one",
          "not closed" in message and "boundary edges" in message and "shape_output" in marked and good == Everything(editor, session, (scene,), with_graph=False),
          f"{message}; {marked}; {good.difference(Everything(editor, session, (scene,), with_graph=False))}")
    step(editor, "undo")
    check("its undo gives the shape back", WINDOW_ROW not in problems(editor, scene) and good == Everything(editor, session, (scene,), with_graph=False), good.difference(Everything(editor, session, (scene,), with_graph=False)))
    editor.stop()
    check("the editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))


def sizes_of(piece):
    """The size of the bounds of a piece along x, y and z."""
    return [round(high - low, 4) for low, high in zip(piece["world_aabb"]["min"], piece["world_aabb"]["max"])]


def run_selection(exe, work, screenshot):
    """prop.cog_wheel and prop.bracket: solids of 2D regions whose edges a selection takes for a bevel; the holes of the bracket are cut
    by a boolean. Both ask for a closed mesh."""
    workdir, _ = make_workdir(work, "selection")
    scene_path = os.path.join(work, "selection.gltf")
    rows = {"wheel": (COG_WHEEL, {}), "few": (COG_WHEEL, {"diameter": 0.4, "teeth": 9, "spokes": 3}),
            "many": (COG_WHEEL, {"diameter": 2.0, "teeth": 24, "spokes": 6, "thickness": 0.2}),
            "bracket": (BRACKET, {}), "wide": (BRACKET, {"width": 0.6, "holes": 3}),
            "heavy": (BRACKET, {"height": 0.6, "depth": 0.4, "thickness": 0.06, "holes": 1, "bolt": 0.05})}
    pieces = [{"shape": shape, "name": name, "position": [4.0 * (i % 3) - 4.0, 0.0, -4.0 * (i // 3)], "parameters": values} for i, (name, (shape, values)) in enumerate(rows.items())]
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = make_saved_scene(editor, pieces, scene_path)
    placed = files.pieces_of(editor, scene)
    names = tuple(rows)
    sizes = {name: sizes_of(placed[name]) for name in names}
    # A wheel with an even count of teeth has a tooth on +x and one on -x, whose tops are a diameter apart.
    check("the wheels are as wide as their diameter and as high as their thickness", sizes["wheel"][:2] == [0.8, 0.08] and sizes["many"][:2] == [2.0, 0.2] and sizes["few"][1] == 0.08,
          json.dumps(sizes))
    check("the brackets have their width, height and depth", sizes["bracket"] == [0.2, 0.25, 0.25] and sizes["wide"] == [0.6, 0.25, 0.25] and sizes["heavy"] == [0.2, 0.6, 0.4], json.dumps(sizes))
    counts = {name: triangles_of(placed[name]) for name in names}
    check("more teeth and spokes, and more holes, are more triangles", counts["many"] > counts["wheel"] > counts["few"] > 0 and counts["wide"] > counts["bracket"] > counts["heavy"] > 0,
          json.dumps(counts))
    check("every piece has a body that keeps the windows and the holes open", all(placed[name]["collision"] == "triangle_mesh" and placed[name]["problem"] == "" for name in names), "")
    exported = editor.export(scene)
    check("the scene is prepared", exported.get("state") == "done" and editor.status(scene)["matches"], json.dumps(exported)[:300])
    keys = set(pav.mesh_items(editor.status(scene)["prepared_asset"]))
    if screenshot:
        editor.call("capture_screenshot", {"path": os.path.abspath(screenshot)})
    editor.stop()
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = editor.load(scene_path)
    status = editor.status(scene)
    check("a later session makes the same meshes: the prepared scene matches", status["matches"] and set(pav.mesh_items(status["prepared_asset"])) == keys and len(keys) >= 6, json.dumps(status.get("mismatch")))

    # At every corner of their ranges, but for the detail: every size that has no handle is a share of those that have one, so
    # no value is refused.
    for shape_id, parameter_count in ((COG_WHEEL, 6), (BRACKET, 7)):
        shape = shape_of(editor, scene, shape_id)
        ranges = [(parameter["name"], parameter["min"], parameter["max"]) for parameter in shape["parameters"] if "min" in parameter and parameter["name"] not in ("seed", "detail")]
        corners = [{name: (high if (corner >> bit) & 1 else low) for bit, (name, low, high) in enumerate(ranges)} for corner in range(2 ** len(ranges))]
        editor.call("create_scene")
        editor.wait_idle()
        sweep = editor.scene_names()[-1]
        error = files.call_error(editor, "level_place_pieces", {"scene_name": sweep, "pieces": [
            {"shape": shape_id, "name": f"corner {i}", "position": [10.0 * (i % 16), 0.0, 10.0 * (i // 16)], "parameters": values} for i, values in enumerate(corners)]})
        editor.wait_idle()
        swept = files.pieces_of(editor, sweep)
        refused = [piece["parameters_text"] for piece in swept.values() if piece["problem"] != "" or triangles_of(piece) == 0]
        check(f"{shape_id}: the {len(corners)} corners of its ranges are pieces", error == "" and len(ranges) == parameter_count and len(swept) == len(corners) and not refused,
              f"{error}; {len(ranges)} ranges; {len(swept)} pieces; {refused[:3]}")
        most = max(triangles_of(piece) for piece in swept.values())
        check(f"{shape_id}: none of them has more triangles than the kit's ceiling", most <= 2000, str(most))
        editor.close(sweep)

    show_graph(editor, scene, COG_WHEEL, zoom=0.4)
    check("the shape asks for a closed mesh", session.output()["parameters"]["require_closed"] is True, "")
    good = Everything(editor, session, (scene,), with_graph=False)
    rims = session.nodes("select_tag")[0]
    session.set(rims, tag="tpo")
    editor.wait_idle()
    message = problems(editor, scene).get(COG_WHEEL, "")
    warned = [node["type"] for node in session.graph()["nodes"] if any("tpo" in warning for warning in node.get("warnings", []))]
    check("a misspelt tag gives no shape: the nodes that read the selection name the tag, and the pieces keep the last good shape",
          message != "" and "bevel_edges" in warned and good == Everything(editor, session, (scene,), with_graph=False),
          f"{message}; {warned}; {good.difference(Everything(editor, session, (scene,), with_graph=False))}")
    step(editor, "undo")
    check("its undo gives the shape back", COG_WHEEL not in problems(editor, scene) and good == Everything(editor, session, (scene,), with_graph=False), good.difference(Everything(editor, session, (scene,), with_graph=False)))
    editor.stop()
    check("the editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))


def run_modifier(exe, work, screenshot):
    """architecture.gutter and prop.crate_open: meshes that shell, mirror, delete_faces, inset_faces and instances make. Both ask for a closed
    mesh."""
    workdir, _ = make_workdir(work, "modifier")
    scene_path = os.path.join(work, "modifier.gltf")
    rows = {"gutter": (GUTTER, {}), "stops": (GUTTER, {"ends": "both", "brackets": 3, "width": 0.3, "wall": 0.02}),
            "run": (GUTTER, {"length": 6.0, "brackets": 6, "ends": "start"}),
            "crate": (CRATE_OPEN, {}), "long": (CRATE_OPEN, {"width": 2.0, "height": 0.4, "depth": 0.5, "frame": 0.1}),
            "tall": (CRATE_OPEN, {"width": 0.5, "height": 1.2, "depth": 0.5, "wall": 0.06, "frame": 0.3})}
    pieces = [{"shape": shape, "name": name, "position": [8.0 * (i % 3) - 8.0, 0.0, -4.0 * (i // 3)], "parameters": values} for i, (name, (shape, values)) in enumerate(rows.items())]
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = make_saved_scene(editor, pieces, scene_path)
    placed = files.pieces_of(editor, scene)
    names = tuple(rows)
    sizes = {name: sizes_of(placed[name]) for name in names}
    # A gutter is as long as stated; across it reaches from the plates, 1.15 of the radius behind the axis, to the straps, 1.1 before it.
    check("the gutters have their length, and their width with the plates and the straps", sizes["gutter"][::2] == [2.0, 0.1687] and sizes["stops"][::2] == [2.0, 0.3375] and sizes["run"][0] == 6.0,
          json.dumps(sizes))
    check("the crates have their width, height and depth over the posts", sizes["crate"] == [0.8, 0.5, 0.6] and sizes["long"] == [2.0, 0.4, 0.5] and sizes["tall"] == [0.5, 1.2, 0.5], json.dumps(sizes))
    counts = {name: triangles_of(placed[name]) for name in names}
    check("more brackets are more triangles, a stop end adds its wall, and every crate has the same count",
          counts["run"] > counts["stops"] > counts["gutter"] > 0 and counts["crate"] == counts["long"] == counts["tall"] > 0, json.dumps(counts))
    check("every piece has a body that keeps the channel and the inside open", all(placed[name]["collision"] == "triangle_mesh" and placed[name]["problem"] == "" for name in names), "")
    connectors = editor.call("level_get_connectors", {"scene_name": scene, "node_ids": [placed[name]["id"] for name in names[:3]]})["pieces"]
    ends = {name: sorted(connector["name"] for connector in piece["connectors"]) for name, piece in zip(names, connectors)}
    check("an open end of a gutter has its connector, and a stop end has none", ends == {"gutter": ["back", "base", "end", "start"], "stops": ["back", "base"], "run": ["back", "base", "end"]},
          json.dumps(ends))
    exported = editor.export(scene)
    check("the scene is prepared", exported.get("state") == "done" and editor.status(scene)["matches"], json.dumps(exported)[:300])
    keys = set(pav.mesh_items(editor.status(scene)["prepared_asset"]))
    if screenshot:
        editor.call("capture_screenshot", {"path": os.path.abspath(screenshot)})
    editor.stop()
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = editor.load(scene_path)
    status = editor.status(scene)
    check("a later session makes the same meshes: the prepared scene matches", status["matches"] and set(pav.mesh_items(status["prepared_asset"])) == keys and len(keys) >= 6, json.dumps(status.get("mismatch")))

    # At every corner of their ranges, but for the detail, and for the gutter with each of its ends: every size that has no handle
    # is a share of those that have one, so no value is refused.
    for shape_id, parameter_count, forms in ((GUTTER, 4, [{"ends": label} for label in ("open", "start", "end", "both")]), (CRATE_OPEN, 5, [{}])):
        shape = shape_of(editor, scene, shape_id)
        ranges = [(parameter["name"], parameter["min"], parameter["max"]) for parameter in shape["parameters"] if "min" in parameter and parameter["name"] not in ("seed", "detail")]
        corners = [{**form, **{name: (high if (corner >> bit) & 1 else low) for bit, (name, low, high) in enumerate(ranges)}} for corner in range(2 ** len(ranges)) for form in forms]
        editor.call("create_scene")
        editor.wait_idle()
        sweep = editor.scene_names()[-1]
        error = files.call_error(editor, "level_place_pieces", {"scene_name": sweep, "pieces": [
            {"shape": shape_id, "name": f"corner {i}", "position": [20.0 * (i % 8), 0.0, 10.0 * (i // 8)], "parameters": values} for i, values in enumerate(corners)]})
        editor.wait_idle()
        swept = files.pieces_of(editor, sweep)
        refused = [piece["parameters_text"] for piece in swept.values() if piece["problem"] != "" or triangles_of(piece) == 0]
        check(f"{shape_id}: the {len(corners)} corners of its ranges are pieces", error == "" and len(ranges) == parameter_count and len(swept) == len(corners) and not refused,
              f"{error}; {len(ranges)} ranges; {len(swept)} pieces; {refused[:3]}")
        most = max(triangles_of(piece) for piece in swept.values())
        check(f"{shape_id}: none of them has more triangles than the kit's ceiling", most <= 2000, str(most))
        editor.close(sweep)

    show_graph(editor, scene, CRATE_OPEN, zoom=0.4)
    check("the shape asks for a closed mesh", session.output()["parameters"]["require_closed"] is True, "")
    good = Everything(editor, session, (scene,), with_graph=False)
    # Without the faces that delete_faces takes the box stays whole, and its shell is a hollow with the walls inside: no crate.
    top = next(node for node in session.nodes("select_tag") if node["parameters"]["tag"] == "top")
    session.set(top, tag="tpo")
    editor.wait_idle()
    message = problems(editor, scene).get(CRATE_OPEN, "")
    warned = [node["type"] for node in session.graph()["nodes"] if any("tpo" in warning for warning in node.get("warnings", []))]
    check("a misspelt tag gives no shape: the node that reads the selection names the tag, and the pieces keep the last good shape",
          message != "" and "delete_faces" in warned and good == Everything(editor, session, (scene,), with_graph=False),
          f"{message}; {warned}; {good.difference(Everything(editor, session, (scene,), with_graph=False))}")
    step(editor, "undo")
    check("its undo gives the shape back", CRATE_OPEN not in problems(editor, scene) and good == Everything(editor, session, (scene,), with_graph=False), good.difference(Everything(editor, session, (scene,), with_graph=False)))
    editor.stop()
    check("the editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))


def catalog(editor, scene):
    return editor.call("level_get_kits", {"scene_name": scene, "shapes": []})


def shape_of(editor, scene, shape_id):
    return editor.call("level_get_kits", {"scene_name": scene, "shapes": [shape_id]})["shapes"][0]


def type_into(editor, window, label, text):
    item = find_items(editor, window, label)[0]
    editor.call("imgui_scroll_to_item", {"window": window, "id": item["id"]})
    editor.call("imgui_click", {"window": window, "id": item["id"]})
    editor.call("key_press", {"key": "a", "modifiers": IMGUI_CTRL})
    editor.call("type_text", {"text": text})
    editor.call("key_press", {"key": "enter"})
    editor.wait_frames(3)


def is_disabled(editor, label):
    return find_items(editor, KIT_WINDOW, label)[0]["status"]["disabled"]


def new_error(editor, **arguments):
    return files.call_error(editor, "level_edit_kit_shape", dict(arguments, action="new"))


def run_home(exe, work, screenshot):
    """The user's own shapes: made, saved, there at the next start, deleted, and missing where their files are not."""
    workdir, kit_shapes = make_workdir(work, "home")
    user_shapes = os.path.join(workdir, *USER_FILES.split("/"))
    scene_path = os.path.join(work, "home.gltf")
    make_user_shapes(exe, workdir, kit_shapes, user_shapes, scene_path, screenshot)
    placed = keep_user_shapes(exe, workdir, kit_shapes, user_shapes, scene_path)
    miss_user_shapes(exe, work, user_shapes, scene_path, placed, screenshot)


def make_user_shapes(exe, workdir, kit_shapes, user_shapes, scene_path, screenshot):
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = make_scene(editor, [{"shape": SHAPE, "name": "shipped", "position": [-3.0, 0.0, 0.0]}])
    check("a start makes no directory of user shapes", not os.path.exists(user_shapes) and catalog(editor, scene)["user_shape_directory"] == USER_FILES, "")
    files.window_labels(editor, scene)
    click(editor, KIT_WINDOW, "New Shape")
    type_into(editor, KIT_WINDOW, "Name", "Round Tower")
    click(editor, KIT_WINDOW, "Create Shape")
    tower_path = os.path.join(user_shapes, f"{TOWER}.json")
    level = session.level()
    check("New Shape writes the file and opens the graph", os.path.isfile(tower_path) and len(level) == 1 and level[0]["path"] == f"{USER_FILES}/{TOWER}.json" and not level[0]["unsaved_edits"], json.dumps(level))
    shape = shape_of(editor, scene, TOWER)
    check("the shape is a box with a width, a height and a depth, a connector at its base and one at its top",
          [entry["name"] for entry in shape["parameters"]] == ["width", "height", "depth", "seed", "shading", "detail"] and [entry["name"] for entry in shape["connectors"]] == ["base", "top"] and
          (shape["name"], shape["kit"], shape["file"]) == ("Round Tower", "basic", f"{USER_FILES}/{TOWER}.json"), json.dumps([[entry["name"] for entry in shape["parameters"]], [shape[key] for key in ("name", "kit", "file")]]))
    editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": TOWER, "name": "tower", "position": [0.0, 0.0, 0.0]}, {"shape": TOWER, "name": "wide", "position": [3.0, 0.0, 0.0], "parameters": {"width": 2.0}}]})
    editor.wait_idle()
    piece = files.pieces_of(editor, scene)["tower"]
    handles = editor.call("level_get_piece_handles", {"scene_name": scene, "node_id": piece["id"]})["handles"]
    check("a piece of it is placed at once, with handles", piece["follows_kit"] and len(handles) == 5, json.dumps(piece)[:300])
    session.set_width_factor(1.5)
    editor.wait_idle()
    check("an edit shows on the pieces", widths(editor, scene, ("tower", "wide")) == {"tower": 1.5, "wide": 3.0}, "")
    unsaved = new_error(editor, name="Copy", copy_of=TOWER)
    check("a shape with unsaved edits is not copied", "not saved" in unsaved, unsaved)
    click(editor, GRAPH_WINDOW, "Save")

    # The id is taken.
    files.window_labels(editor, scene)
    check("the window refuses the name again and has the button of a free one", is_disabled(editor, "Create Shape") and len(find_items(editor, KIT_WINDOW, "Use The Free Id")) == 1, "")
    if screenshot:
        editor.call("capture_screenshot", {"path": os.path.abspath(screenshot)})
    click(editor, KIT_WINDOW, "Use The Free Id")
    check("which it takes", not is_disabled(editor, "Create Shape") and not find_items(editor, KIT_WINDOW, "Use The Free Id"), "")
    before = open(tower_path, encoding="utf-8").read()
    error = new_error(editor, name="Round tower!")
    check("a call with the name is refused with a free id", f"'{TOWER}_2' is free" in error and open(tower_path, encoding="utf-8").read() == before, error)
    for arguments, reason in (({"shape": SHAPE, "name": "Block"}, "starts with 'user.'"), ({"name": "42"}, "needs a name"), ({"name": "x", "kit": "Bad Kit"}, "is not a name of lower case"), ({"name": "x", "copy_of": CODE_SHAPE}, "made by code")):
        error = new_error(editor, **arguments)
        check(f"New with {arguments} is refused", reason in error, error)
    check("none of them wrote a file", os.listdir(user_shapes) == [f"{TOWER}.json"], str(os.listdir(user_shapes)))

    # A copy, in a kit of its own.
    editor.call("level_edit_kit_shape", {"action": "new", "name": "Town Gate", "kit": "town_houses", "copy_of": "architecture.wall"})
    editor.wait_idle()
    kits = {kit["name"]: kit for kit in catalog(editor, scene)["kits"]}
    check("a copy of a shipped shape makes a kit", kits["town_houses"]["display_name"] == "Town Houses" and kits["town_houses"]["shapes"] == [GATE], json.dumps(kits.get("town_houses")))
    editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": GATE, "name": "gate", "position": [0.0, 0.0, 5.0]}, {"shape": "architecture.wall", "name": "wall", "position": [0.0, 0.0, 9.0]}]})
    editor.wait_idle()
    pieces = files.pieces_of(editor, scene)
    check("a piece of the copy is the shipped one's", heights(editor, scene, ("gate", "wall"))["gate"] == heights(editor, scene, ("wall",))["wall"] and width_of(pieces["gate"]) == width_of(pieces["wall"]), "")
    editor.call("set_inventory_slot", {"section": "hotbar", "slot_index": 0, "kit_item": {"shape": GATE}, "scene_name": scene})
    editor.call("level_get_kit_thumbnails", {"request_all": True, "scene_name": scene})
    images = {entry["id"]: entry["has_image"] for entry in files.wait_thumbnails(editor)["shapes"]}
    labels = files.window_labels(editor, scene)
    check("the window, the hotbar and the thumbnails have it", {"Town Houses", "Town Gate", "Round Tower"} <= labels and images[GATE] and images[TOWER], "")

    # Save As: no file of a shape is replaced.
    editor.call("level_edit_kit_shape", {"shape": GATE})
    editor.wait_idle()
    shipped = open(os.path.join(kit_shapes, f"{SHAPE}.json"), encoding="utf-8").read()
    for path, reason in ((f"res/editor/kit_shapes/{SHAPE}.json", "is the id of the shape of"), (os.path.join(kit_shapes, f"{CODE_SHAPE}.json"), "made by code"), (f"{USER_FILES}/{TOWER}.json", f"'{TOWER}_2' is free"),
                         (f"{USER_FILES}/{SHAPE}.json", "'user.block' is free"), ("res/editor/kit_shapes/user.block.json", "whose file is not in")):
        error = files.call_error(editor, "geometry_graph_group", {"action": "save_as", "path": path})
        check(f"Save As {os.path.basename(path)} in {os.path.basename(os.path.dirname(os.path.dirname(path)))} is refused", reason in error, error)
    check("and changes no file", open(os.path.join(kit_shapes, f"{SHAPE}.json"), encoding="utf-8").read() == shipped and open(tower_path, encoding="utf-8").read() == before and
          sorted(os.listdir(user_shapes)) == [f"{TOWER}.json", f"{GATE}.json"], str(os.listdir(user_shapes)))
    editor.save(scene, scene_path)
    editor.stop()
    check("the first editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))


def keep_user_shapes(exe, workdir, kit_shapes, user_shapes, scene_path):
    """The next start. Returns the pieces of the scene."""
    shutil.copyfile(os.path.join(kit_shapes, f"{SHAPE}.json"), os.path.join(user_shapes, f"{SHAPE}.json"))
    editor = pav.Editor(exe, workdir)
    scene = editor.load(scene_path)
    placed = files.pieces_of(editor, scene)
    check("at the next start the shapes are there and the pieces follow them",
          all(piece["follows_kit"] for piece in placed.values()) and widths(editor, scene, ("tower", "wide")) == {"tower": 1.5, "wide": 3.0}, json.dumps({name: piece["problem"] for name, piece in placed.items()}))
    lists = catalog(editor, scene)
    refused = lists["refused_files"]
    check("a user file with a shipped id is named with both files, and the shipped shape stays",
          len(refused) == 1 and refused[0]["file"] == f"{USER_FILES}/{SHAPE}.json" and f"'res/editor/kit_shapes/{SHAPE}.json'" in refused[0]["failure"] and not lists["failed_shapes"] and
          shape_of(editor, scene, SHAPE)["file"] == f"res/editor/kit_shapes/{SHAPE}.json", json.dumps(refused))
    check("the kit is there and nothing is missing", any(kit["name"] == "town_houses" for kit in lists["kits"]) and not lists["missing_shapes"], "")

    files.window_labels(editor, scene)
    click(editor, KIT_WINDOW, "Town Gate")
    click(editor, KIT_WINDOW, "Delete Shape")
    check("a shape with pieces is not deleted", not find_items(editor, "Delete Shape?", "Delete") and os.path.exists(os.path.join(user_shapes, f"{GATE}.json")), "")
    editor.call("delete_nodes", {"scene_name": scene, "names": ["gate"]})
    editor.wait_idle()
    steps = undo_depth(editor)
    click(editor, KIT_WINDOW, "Delete Shape")
    asked = find_items(editor, "Delete Shape?", "Delete")
    click(editor, "Delete Shape?", "Cancel")
    check("without pieces the window asks, and Cancel deletes nothing", len(asked) == 1 and os.path.exists(os.path.join(user_shapes, f"{GATE}.json")) and undo_depth(editor) == steps, "")
    text = open(os.path.join(user_shapes, f"{GATE}.json"), encoding="utf-8").read()
    editor.call("level_edit_kit_shape", {"shape": GATE})
    editor.wait_idle()
    files.window_labels(editor, scene)
    click(editor, KIT_WINDOW, "Town Gate")

    def state():
        lists = catalog(editor, scene)
        return os.path.exists(os.path.join(user_shapes, f"{GATE}.json")), any(kit["name"] == "town_houses" for kit in lists["kits"]), "Town Gate" in {item.get("display_label") for item in items(editor, KIT_WINDOW)}

    click(editor, KIT_WINDOW, "Delete Shape")
    click(editor, "Delete Shape?", "Delete")
    check("Delete takes the file, the shape and its kit away, and closes its graph", state() == (False, False, False) and undo_depth(editor) == steps + 1 and not session_level(editor), f"{state()}, {undo_depth(editor) - steps}")
    error = new_error(editor, name="Town Gate")
    check("its id is not given again while Undo can bring it back", "Undo brings back" in error and f"'{GATE}_2' is free" in error, error)
    step(editor, "undo")
    check("the undo gives them back", state() == (True, True, True) and open(os.path.join(user_shapes, f"{GATE}.json"), encoding="utf-8").read() == text, str(state()))
    step(editor, "undo")
    check("and the one before it the piece", files.pieces_of(editor, scene)["gate"]["follows_kit"], "")
    step(editor, "redo")
    step(editor, "redo")
    check("the redo deletes again", state() == (False, False, False), str(state()))
    step(editor, "undo")
    check("the undo gives them back again", state() == (True, True, True), str(state()))
    gate_path = os.path.join(user_shapes, f"{GATE}.json")
    deleted_path = os.path.join(user_shapes, "deleted", f"{GATE}.json")

    def delete_gate():
        files.window_labels(editor, scene)
        click(editor, KIT_WINDOW, "Town Gate")
        click(editor, KIT_WINDOW, "Delete Shape")
        click(editor, "Delete Shape?", "Delete")

    steps = undo_depth(editor)
    os.chmod(gate_path, 0)
    delete_gate()
    check("a shape whose file cannot be read is deleted, its file moved", state() == (False, False, False) and undo_depth(editor) == steps + 1 and os.path.exists(deleted_path), str(state()))
    step(editor, "undo")
    check("and moved back by the undo", os.path.exists(gate_path) and not os.path.exists(deleted_path), str(state()))
    os.chmod(gate_path, stat.S_IRUSR | stat.S_IWUSR)
    check("its file is as it was", open(gate_path, encoding="utf-8").read() == text, "")
    editor.call("level_edit_kit_shape", {"action": "read_file", "shape": GATE})
    editor.wait_idle()
    steps = undo_depth(editor)
    os.unlink(gate_path)
    delete_gate()
    check("a shape whose file is gone is deleted", state() == (False, False, False) and undo_depth(editor) == steps + 1, str(state()))
    step(editor, "undo")
    check("its undo gives the shape back and makes no file", state() == (False, True, True) and not catalog(editor, scene)["file_problems"], str(state()))
    with open(gate_path, "w", encoding="utf-8") as file:
        file.write(text)
    editor.stop()
    check("the second editor ended without an error, and the file is there", editor.process.returncode == 0 and open(os.path.join(user_shapes, f"{GATE}.json"), encoding="utf-8").read() == text, str(editor.process.returncode))
    os.unlink(os.path.join(user_shapes, f"{SHAPE}.json"))
    return placed


def run_safe(exe, work, screenshot):
    """What a delete, a save and an exit may not lose."""
    for extension in (".gltf", ".usda"):
        save_with_unsaved_graph(exe, work, extension)
    delete_and_return(exe, work)
    keep_what_names_it(exe, work)
    refuse_graph_writes(exe, work)


def delete_and_return(exe, work):
    workdir, _ = make_workdir(work, "deleted")
    user_shapes = os.path.join(workdir, *USER_FILES.split("/"))
    path = os.path.join(user_shapes, f"{GATE}.json")
    deleted = lambda: sorted(os.listdir(os.path.join(user_shapes, "deleted"))) if os.path.isdir(os.path.join(user_shapes, "deleted")) else []
    read = lambda name: open(os.path.join(user_shapes, "deleted", name), encoding="utf-8").read()
    editor = pav.Editor(exe, workdir)
    scene = make_scene(editor, [{"shape": SHAPE, "name": "plain", "position": [0.0, 0.0, 0.0]}])

    def make_gate():
        editor.call("level_edit_kit_shape", {"action": "new", "name": "Town Gate"})
        editor.wait_idle()
        return open(path, encoding="utf-8").read()

    def delete_gate():
        files.window_labels(editor, scene)
        click(editor, KIT_WINDOW, "Town Gate")
        click(editor, KIT_WINDOW, "Delete Shape")
        click(editor, "Delete Shape?", "Delete")

    in_use = lambda: any(GATE in kit["shapes"] for kit in catalog(editor, scene)["kits"])
    text = make_gate()
    delete_gate()
    check("Delete moves the file into the directory of deleted shapes", not os.path.exists(path) and deleted() == [f"{GATE}.json"] and read(f"{GATE}.json") == text, str(deleted()))
    step(editor, "undo")
    check("its undo moves it back", os.path.exists(path) and open(path, encoding="utf-8").read() == text and deleted() == [], str(deleted()))
    step(editor, "redo")
    step(editor, "undo")
    step(editor, "redo")
    check("redo, undo and redo as well", not os.path.exists(path) and deleted() == [f"{GATE}.json"], str(deleted()))
    error = new_error(editor, name="Town Gate")
    check("while Undo can bring it back its id is taken", "Undo brings back" in error, error)
    editor.close(make_scene(editor, [{"shape": SHAPE, "name": "other", "position": [0.0, 0.0, 0.0]}]))  # clears the history
    check("a scene that closes leaves the deleted file", deleted() == [f"{GATE}.json"] and read(f"{GATE}.json") == text, str(deleted()))
    again = make_gate()
    check("and the name can be given again", os.path.exists(path) and in_use(), "")
    session = Shape_session(editor)
    session.set_width_factor(2.0)
    editor.wait_idle()
    session.save()
    second = open(path, encoding="utf-8").read()
    delete_gate()
    check("the file of the second one does not replace the first", deleted() == [f"{GATE}.json", f"{GATE}_2.json"] and read(f"{GATE}.json") == text and read(f"{GATE}_2.json") == second != again, str(deleted()))
    step(editor, "undo")
    check("its undo takes its own back", deleted() == [f"{GATE}.json"] and open(path, encoding="utf-8").read() == second and in_use(), str(deleted()))

    # A graph that is open would write the file above the delete.
    in_file = lambda: open(path, encoding="utf-8").read()
    editor.call("level_edit_kit_shape", {"shape": GATE})
    editor.wait_idle()
    refusal = files.call_error(editor, "redo", {})
    editor.wait_idle()
    check("a redo of the delete is refused while the shape's graph is open", os.path.exists(path) and in_use() and len(session.level()) == 1, refusal)
    editor.call("create_graph_mesh", {"name": "user of the gate", "scene_name": scene})
    editor.wait_idle()
    title = next(view for view in editor.call("get_viewports")["viewports"] if view["scene"] == scene)["title"]
    editor.call("set_window_layout", {"placements": [{"window": title}, {"window": KIT_WINDOW, "target": title, "direction": "left", "fraction": 0.4}, {"window": GRAPH_WINDOW, "target": title, "direction": "right", "fraction": 0.5}]})
    editor.wait_frames(3)
    group = editor.call("geometry_graph_add_node", {"type": "group"})["id"]
    editor.call("geometry_graph_set_parameter", {"node_id": group, "parameters": {"path": path}})
    editor.wait_idle()
    instance = next(node for node in editor.call("get_geometry_graph")["nodes"] if node["id"] == group)
    check("an instance of the shape in another graph has its mesh as the one output", [pin["name"] for pin in instance["outputs"]] == ["mesh"] and not instance.get("warnings"), json.dumps(instance)[:600])
    editor.call("geometry_graph_group", {"action": "enter", "node_id": group})
    editor.wait_idle()
    click(editor, KIT_WINDOW, "Town Gate")
    click(editor, KIT_WINDOW, "Delete Shape")
    click(editor, "Delete Shape?", "Delete")
    check("a delete is refused while another graph has it entered", len(session.level()) == 1 and os.path.exists(path) and in_use() and in_file() == second, str(session.level()))
    editor.call("geometry_graph_group", {"action": "leave"})
    editor.wait_idle()
    delete_gate()
    check("and not once it is left", not os.path.exists(path) and not in_use(), "")
    step(editor, "undo")
    editor.stop()
    editor = pav.Editor(exe, workdir)
    scene = make_scene(editor, [{"shape": SHAPE, "name": "other", "position": [0.0, 0.0, 0.0]}])
    ids = [kit_id for kit in catalog(editor, scene)["kits"] for kit_id in kit["shapes"]]
    check("the next start reads no deleted file", ids.count(GATE) == 1 and not catalog(editor, scene)["refused_files"] and not catalog(editor, scene)["failed_shapes"], str(ids.count(GATE)))
    editor.stop()


def keep_what_names_it(exe, work):
    """A slot, a palette entry and a layout's item of a deleted shape; a handle node on a renamed parameter."""
    workdir, _ = make_workdir(work, "names")
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    scene = make_scene(editor, [{"shape": SHAPE, "name": "row", "position": [0.0, 0.0, 0.0]}])
    make = lambda: (editor.call("level_edit_kit_shape", {"action": "new", "name": "Town Gate"}), editor.wait_idle())
    make()
    step(editor, "level_create_layout", {"scene_name": scene, "from_piece_id": files.pieces_of(editor, scene)["row"]["id"], "pattern": {"kind": "line", "count": 1, "step": 3.0}})
    layout = lambda: editor.call("level_get_layouts", {"scene_name": scene})["layouts"][0]
    item = {"shape": layout()["items"][0]["shape"], "parameters": layout()["items"][0]["parameters"], "weight": 1}
    step(editor, "level_set_layout", {"scene_name": scene, "layout_id": layout()["id"], "items": [item, {"shape": GATE, "weight": 0}]})
    editor.call("set_inventory_slot", {"section": "hotbar", "slot_index": 0, "kit_item": {"shape": GATE, "parameters": {"height": 2.0}}, "scene_name": scene})
    editor.call("level_set_foliage_paint_settings", {"palette": [{"shape": GATE, "radius": 1.0, "variants": 1}]})
    before = layout()

    def delete_gate():
        editor.call("level_edit_kit_shape", {"shape": SHAPE})  # leaves the graph of the gate
        editor.wait_idle()
        files.window_labels(editor, scene)
        click(editor, KIT_WINDOW, "Town Gate")
        click(editor, KIT_WINDOW, "Delete Shape")
        click(editor, "Delete Shape?", "Delete")

    delete_gate()
    after = layout()
    count = len(files.pieces_of(editor, scene))
    check("a layout that names a deleted shape keeps its pieces and says what is missing", count == 1 and after["items"][1]["shape"] == GATE and GATE in json.dumps(after.get("problem") or after["items"][1]), json.dumps(after)[:600])
    palette = editor.call("level_get_foliage_paint_settings")
    check("the foliage palette keeps the entry, and a stroke says why it does not start", palette["palette"][0]["shape"] == GATE and GATE in (palette["paint_refusal"] or ""), json.dumps(palette)[:400])
    editor.call("activate_inventory_slot", {"section": "hotbar", "slot_index": 0})
    editor.wait_idle()
    slot = lambda: editor.call("get_inventory_slots", {})["hotbar"][0]["kit_item"]
    placing = lambda: editor.call("level_get_placement_preview", {}).get("shape")
    check("a slot of it stays and chooses nothing", slot()["shape"] == GATE and placing() != GATE, f"{slot()}, {placing()}")
    step(editor, "undo")
    check("the undo of the delete gives each its shape", layout() == before and not editor.call("level_get_foliage_paint_settings")["paint_refusal"] and slot()["parameters"]["height"] == 2.0, json.dumps(layout())[:400])
    step(editor, "redo")
    editor.close(make_scene(editor, [{"shape": SHAPE, "name": "other", "position": [0.0, 0.0, 0.0]}]))
    make()
    session.set_width_factor(2.0)
    editor.wait_idle()
    editor.call("activate_inventory_slot", {"section": "hotbar", "slot_index": 0})
    editor.wait_idle()
    check("a new shape of the id is the slot's, at its values", placing() == GATE and slot()["parameters"]["height"] == 2.0, f"{slot()}, {placing()}")
    editor.close(scene)

    # A handle node on the width of a piece.
    scene = make_scene(editor, [{"shape": SHAPE, "name": "driven", "position": [0.0, 0.0, 0.0]}, {"shape": SHAPE, "name": "free", "position": [6.0, 0.0, 0.0]}])
    handle = add_value(editor, scene, "handle_distance", {"value": 2.0, "axis": [1.0, 0.0, 0.0]}, [-600.0, 0.0])
    node = Schematic(editor, scene).node("driven")
    editor.call("schematic_connect", {"scene_name": scene, "source_node_id": handle, "sink_node_id": node["id"], "sink_slot": slot_of(node, "width")})
    editor.wait_idle()
    show_graph(editor, scene)
    shown = lambda: widths(editor, scene, ("driven", "free"))
    check("the handle drives the piece", shown() == {"driven": 2.0, "free": 1.0}, str(shown()))
    session.set(session.input("width"), name="breadth")
    editor.wait_idle()
    editor.call("schematic_set_parameter", {"scene_name": scene, "node_id": handle, "parameters": {"value": 3.0}})
    editor.wait_idle()
    check("after a rename in the shape's graph as well", shown() == {"driven": 3.0, "free": 1.0} and Schematic(editor, scene).values("driven")["breadth"] == 3.0, str(shown()))

    # A drag of the shape while the handle drives a piece of it.
    factor = next(node["id"] for node in session.nodes("math") if node["parameters"]["b"] == 0.5 and node["id"] in {link["sink_node_id"] for link in session.graph()["links"] if link["source_node_id"] == session.input("breadth")["id"]})
    index = [node["id"] for node in session.nodes("math")].index(factor)
    before = shown()
    drag(editor, "B", 25.0, index, GRAPH_WINDOW)
    held = shown()
    release(editor)
    released = shown()
    ratio = round(held["free"] / before["free"], 4)
    check("a drag of the shape shows on the piece the handle drives, at the handle's width", ratio != 1.0 and held == released and held["driven"] == round(before["driven"] * ratio, 4), f"{before}, {held}, {released}")
    step(editor, "undo")
    check("and the undo gives it back", shown() == before, str(shown()))
    editor.stop()
    check("that editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))


def refuse_graph_writes(exe, work):
    """The user directory cannot be written: a save of a scene says so, and the exit goes on."""
    workdir, _ = make_workdir(work, "refused")
    user_shapes = os.path.join(workdir, *USER_FILES.split("/"))
    path = os.path.join(user_shapes, f"{GATE}.json")
    scene_path = os.path.join(work, "refused.gltf")
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    editor.call("level_edit_kit_shape", {"action": "new", "name": "Town Gate"})
    editor.wait_idle()
    scene = make_saved_scene(editor, [{"shape": GATE, "name": "gate", "position": [0.0, 0.0, 0.0]}], scene_path)
    editor.call("level_edit_kit_shape", {"shape": GATE})
    session.set_width_factor(2.0)
    editor.wait_idle()
    text = open(path, encoding="utf-8").read()
    os.chmod(user_shapes, stat.S_IRUSR | stat.S_IXUSR)
    if os.access(user_shapes, os.W_OK):
        skip("a directory that cannot be written", "the permission bits do not hold for this user")
        os.chmod(user_shapes, stat.S_IRWXU)
        editor.stop()
        return
    try:
        job = editor.client.save("save_scene", {"scene_name": scene, "path": scene_path})
        warning = job.get("warning", "")
        check("a scene is saved when the graph of its shape cannot be, with a warning that names the shape", job.get("state") == "done" and GATE in warning, json.dumps(job)[:500])
        editor.wait_frames(3)
        status_bar = next(entry["name"] for entry in editor.call("get_imgui_windows")["windows"] if "StatusBar" in str(entry.get("name", "")))
        check("the status line shows it", any(GATE in json.dumps(item) for item in items(editor, status_bar)), "")
        check("the graph keeps its edits", session.level()[0]["unsaved_edits"], "")
        editor.stop()
        check("an exit that cannot write a graph ends without an error and says so", editor.process.returncode == 0 and "are not saved" in editor.read_log() and open(path, encoding="utf-8").read() == text, str(editor.process.returncode))
    finally:
        os.chmod(user_shapes, stat.S_IRWXU)


def save_with_unsaved_graph(exe, work, extension):
    """The scene's records name what its shapes' files have, also when the editor ends without an exit."""
    workdir, kit_shapes = make_workdir(work, f"unsaved{extension[1:]}")
    file_path = os.path.join(kit_shapes, f"{SHAPE}.json")
    scene_path = os.path.join(work, f"unsaved{extension}")
    editor = pav.Editor(exe, workdir)
    session = Shape_session(editor)
    piece = {"shape": SHAPE, "name": "wide", "position": [0.0, 0.0, 0.0], "parameters": {"width": 2.5}}
    if extension == ".usda":
        source = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src", "erhe", "usd", "test", "data", "cube.usda")
        if "USD support not built" in (editor.refusal("describe_usd_file", {"path": source}) or ""):
            editor.stop()
            skip(".usda", "this editor is built without USD (ERHE_USD_LIBRARY=none)")
            return
        scene = editor.load(source)
        editor.call("level_place_pieces", {"scene_name": scene, "pieces": [piece]})
        editor.wait_idle()
    else:
        scene = make_scene(editor, [piece])
    editor.save(scene, scene_path)
    editor.close(scene)
    scene = editor.load(scene_path)
    editor.wait_idle()
    piece = files.pieces_of(editor, scene)["wide"]
    check(f"{extension}: the piece of the opened scene follows its kit", piece["follows_kit"], json.dumps(piece))
    show_graph(editor, scene)
    session.set(session.input("width"), name="breadth")
    editor.wait_idle()
    check(f"{extension}: a rename in the open graph reaches the record, not the file", "breadth" in files.pieces_of(editor, scene)["wide"]["parameters"] and '"breadth"' not in open(file_path, encoding="utf-8").read(), "")
    editor.save(scene, scene_path)
    editor.wait_idle()
    check(f"{extension}: the save wrote the graph", '"breadth"' in open(file_path, encoding="utf-8").read() and not session.level()[0]["unsaved_edits"], "")
    editor.kill()
    editor = pav.Editor(exe, workdir)
    scene = editor.load(scene_path)
    editor.wait_idle()
    piece = files.pieces_of(editor, scene)["wide"]
    check(f"{extension}: after a save of the scene alone and a kill the piece is of the shape of the file", piece["follows_kit"] and piece.get("parameters", {}).get("breadth") == 2.5 and width_of(piece) == 2.5, json.dumps(piece))
    if extension == ".gltf":
        save_other_graphs(editor, scene, scene_path, file_path)
    editor.stop()


def save_other_graphs(editor, scene, scene_path, file_path):
    """An export writes the graph too; a graph that gives no shape is not written, since its file would fail at the next start."""
    session = Shape_session(editor)
    read = lambda: open(file_path, encoding="utf-8").read()
    before = read()
    show_graph(editor, scene)
    breadth = session.input("breadth")
    low = next(node for node in session.nodes("math") if node["id"] in {link["sink_node_id"] for link in session.graph()["links"] if link["source_node_id"] == breadth["id"]})
    session.set(low, b=2.0 * low["parameters"]["b"])
    editor.wait_idle()
    status = editor.export(scene)
    exported = read()
    check("an export writes the graph as well", status.get("state") == "done" and exported != before and not session.level()[0]["unsaved_edits"], str(status.get("error")))
    seed_link = session.links(breadth, "seed")[0]  # which its derive rule needs
    session.unlink(seed_link)
    editor.wait_idle()
    save = lambda: editor.client.save("save_scene", {"scene_name": scene, "path": scene_path})
    job = save()
    check("a graph that gives no shape stays unwritten; the pieces are of the file, so nothing is said", read() == exported and session.level()[0]["unsaved_edits"] and job["state"] == "done" and "warning" not in job, str(job.get("warning")))
    step(editor, "undo")
    session.set(low, b=low["parameters"]["b"])
    session.unlink(seed_link)
    editor.wait_idle()
    job = save()
    check("with a good edit before it the warning says why", read() == exported and SHAPE in job.get("warning", ""), str(job.get("warning")))
    for _ in range(2):
        step(editor, "undo")


def session_level(editor):
    return editor.call("get_geometry_graph").get("level") or []


def miss_user_shapes(exe, work, user_shapes, scene_path, placed, screenshot):
    """Another editor, whose user directory is another one, and whose shipped files cannot be written."""
    workdir, kit_shapes = make_workdir(work, "elsewhere")
    other_shapes = os.path.join(work, "my shapes", "kits")
    settings_path = os.path.join(workdir, "config", "editor", "editor_settings.json")
    settings = read_json(settings_path)
    settings["level_kit"].update({"user_shape_directory": other_shapes, "_version": 11})
    with open(settings_path, "w", encoding="utf-8") as file:
        json.dump(settings, file)
    for name in os.listdir(kit_shapes):
        os.chmod(os.path.join(kit_shapes, name), stat.S_IRUSR)
    editor = pav.Editor(exe, workdir)
    scene = editor.load(scene_path)
    missing = {entry["id"]: entry["piece_count"] for entry in catalog(editor, scene)["missing_shapes"]}
    check("the missing shapes are listed with the count of their pieces", missing == {TOWER: 2, GATE: 1}, json.dumps(missing))
    pieces = files.pieces_of(editor, scene)
    box = lambda piece: [round(value, 4) for side in ("min", "max") for value in piece["world_aabb"][side]]
    check("their pieces keep their meshes", all(box(pieces[name]) == box(placed[name]) for name in placed), "")
    records = files.saved_records(scene_path)
    again = os.path.join(work, "again.gltf")
    editor.save(scene, again)
    check("and their records, through a save", files.saved_records(again) == records, "")
    labels = files.window_labels(editor, scene)
    check("the window has them", "Missing Shapes" in labels and "Read File" in labels, "")
    if screenshot:
        click(editor, KIT_WINDOW, "Read File")
        editor.call("capture_screenshot", {"path": os.path.abspath(screenshot).replace(".png", "_missing.png")})
    error = files.call_error(editor, "level_edit_kit_shape", {"shape": TOWER, "action": "read_file"})
    check("Read File without the file says so", "there is no file" in error, error)
    error = new_error(editor, name="Round Tower")
    check("a new shape does not take the id of a missing one", f"'{TOWER}_2' is free" in error and not os.path.exists(other_shapes), error)

    # Shipped files that are read-only, and a user directory that cannot be made.
    error = files.call_error(editor, "level_edit_kit_shape", {"shape": SHAPE})
    check("a shipped shape that cannot be written is not edited in place", "cannot be written here" in error, error)
    os.makedirs(os.path.dirname(other_shapes))
    os.chmod(os.path.dirname(other_shapes), stat.S_IRUSR | stat.S_IXUSR)
    click(editor, KIT_WINDOW, "Block")
    click(editor, KIT_WINDOW, "Edit a Copy")
    type_into(editor, KIT_WINDOW, "Name", "My Block")
    click(editor, KIT_WINDOW, "Create Shape")
    check("a user directory that cannot be made refuses", not os.path.exists(other_shapes) and "cannot be made" in new_error(editor, name="My Block", copy_of=SHAPE), "")
    os.chmod(os.path.dirname(other_shapes), stat.S_IRWXU)
    click(editor, KIT_WINDOW, "Create Shape")
    level = session_level(editor)
    check("Edit a Copy makes one of the user's own", len(level) == 1 and level[0]["path"] == f"{other_shapes}/user.my_block.json" and len(shape_of(editor, scene, "user.my_block")["connectors"]) == 6, json.dumps(level))

    # The files come.
    for name in (TOWER, GATE):
        shutil.copyfile(os.path.join(user_shapes, f"{name}.json"), os.path.join(other_shapes, f"{name}.json"))
    files.window_labels(editor, scene)
    click(editor, KIT_WINDOW, "Read File")
    check("Read File takes the one of its row", len(catalog(editor, scene)["missing_shapes"]) == 1, json.dumps(catalog(editor, scene)["missing_shapes"]))
    click(editor, KIT_WINDOW, "Read File")
    pieces = files.pieces_of(editor, scene)
    check("the pieces work again", not catalog(editor, scene)["missing_shapes"] and all(piece["follows_kit"] for piece in pieces.values()) and all(box(pieces[name]) == box(placed[name]) for name in placed) and
          "Missing Shapes" not in {item.get("display_label") for item in items(editor, KIT_WINDOW)}, json.dumps({name: piece["problem"] for name, piece in pieces.items()}))
    editor.call("level_set_piece_parameters", {"scene_name": scene, "node_id": pieces["tower"]["id"], "parameters": {"height": 2.0}})
    editor.wait_idle()
    check("and take values", heights(editor, scene, ("tower",)) == {"tower": 2.0}, "")
    editor.stop()
    check("the third editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))
    for name in os.listdir(kit_shapes):
        os.chmod(os.path.join(kit_shapes, name), stat.S_IRUSR | stat.S_IWUSR)


def everything_after_undo(editor, everything):
    """The state one undo step back, found by making it."""
    step(editor, "undo")
    state = everything()
    step(editor, "redo")
    return state


def check_run(editor, everything, edits, states, label):
    """Every state of a run of edits comes back in the undo and in the redo."""
    count = undo_depth(editor)
    for edit in edits:
        edit()
        editor.wait_idle()
        states.append(everything())
    entries = undo_depth(editor) - count
    wrong = []
    for expected in reversed(states[:-1]):
        step(editor, "undo")
        if everything() != expected:
            wrong.append(f"undo to {states.index(expected)}: {expected.difference(everything())}")
    for expected in states[1:]:
        step(editor, "redo")
        if everything() != expected:
            wrong.append(f"redo to {states.index(expected)}: {expected.difference(everything())}")
    check(f"{label}: one entry each, and every state comes back in the undo and the redo", entries == len(edits) and not wrong, f"{entries}: {' | '.join(wrong)}"[:2500])
    for _ in edits:
        editor.call("undo")
    editor.wait_idle()
    check(f"{label}: undone as a whole it leaves the start", everything() == states[0], states[0].difference(everything()))


def measure_drag(editor, session, factor, count, sizes, riders=False, shape=SHAPE, vary=("width", 0.5), step_x=2.0, zoom=0.6):
    pieces = [{"shape": shape, "name": f"b{i}", "position": [step_x * (i % 25), 0.0, 2.0 * (i // 25)], "parameters": {vary[0]: vary[1] + 0.002 * i} if sizes != "one size" else {}} for i in range(count)]
    if riders:  # one more on each
        pieces += [dict(piece, name=f"r{i}", position=[piece["position"][0], 1.5, piece["position"][2]]) for i, piece in enumerate(pieces)]
    scene = make_scene(editor, pieces)
    if riders:
        placed = files.pieces_of(editor, scene)
        editor.call("level_snap_to_surface", {"scene_name": scene, "node_ids": [placed[f"r{i}"]["id"] for i in range(count)], "attach": True})
        editor.wait_idle()
    show_graph(editor, scene, shape, zoom)
    editor.call("set_log_levels", {"loggers": {"editor.scene": "trace"}})
    start_heights = set(heights(editor, scene, [piece["name"] for piece in pieces]).values())
    index = [node["id"] for node in session.graph()["nodes"] if node["type"] in ("math", "compare")].index(factor)  # those with a "B"
    x, y = item_center(editor, "B", index, GRAPH_WINDOW)
    drag(editor, "B", 40.0, index, GRAPH_WINDOW)
    start = len(editor.read_log())
    # A path in one call: the steps come frame by frame, as from a hand.
    editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x + 40.0 + 2.0 * (i % 20), "y": y} for i in range(1)]})
    for i in range(20):
        editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x + 42.0 + 2.0 * i, "y": y}]})
        editor.wait_frames(2)
    lines = editor.read_log()[start:].splitlines()
    steps = [float(line.split("': ")[1].split(" ms")[0]) for line in lines if "Value drag step of" in line]
    begin = time.monotonic()
    editor.wait_idle()
    rest = 1000.0 * (time.monotonic() - begin)
    begin = time.monotonic()
    release(editor)
    settled = 1000.0 * (time.monotonic() - begin)
    editor.call("set_log_levels", {"loggers": {"editor.scene": "info"}})
    shown = set(heights(editor, scene, [piece["name"] for piece in pieces]).values())
    check(f"{count} of {shape}, {sizes}: the release reaches every piece", len(shown) == 1 and shown != start_heights, str(sorted(shown))[:200])
    sizes += ", a rider on each" if riders else ""
    print(f"MEASURE a drag with {count} of {shape}, {sizes}: a step {statistics.median(steps):.1f} ms, the slowest {max(steps):.1f} ms ({len(steps)} steps); the button at rest to every piece {rest:.0f} ms, the release to every piece {settled:.0f} ms", flush=True)
    step(editor, "undo")
    editor.close(scene)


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
        session.set(session.width_factors()[1], b=0.51 + 0.025 * (run + 1))
        editor.wait_idle()
        refreshes.append(1000.0 * (time.monotonic() - begin))
        line = next(line for line in editor.read_log()[start:].splitlines() if "is in use after" in line)
        registrations.append(float(line.split("is in use after ")[1].split(" ms")[0]))
    pieces = files.pieces_of(editor, scene)
    check(f"{BLOCK_COUNT} blocks {label} follow", len(pieces) == BLOCK_COUNT and all(piece["follows_kit"] for piece in pieces.values()), "")
    print(f"MEASURE {BLOCK_COUNT} blocks {label}: registration {statistics.median(registrations):.1f} ms, an edit to the last piece {statistics.median(refreshes):.0f} ms (medians of {len(refreshes)})", flush=True)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--cwd", help="the directory the working directory is made in; default: a temporary one")
    parser.add_argument("--screenshot", help="write an image of the windows after the first save")
    groups = {"edit": run_edit, "live": run_live, "interface": run_interface, "nested": run_nested, "late": run_late, "geometry": run_geometry, "region": run_region, "selection": run_selection, "modifier": run_modifier, "safe": run_safe, "preview": run_preview, "home": run_home}
    for name in groups:
        parser.add_argument(f"--only-{name}", action="store_true", help=f"run the group {name} alone")
    args = parser.parse_args()
    exe = args.editor if os.path.isabs(args.editor) else os.path.join(REPO_ROOT, args.editor)
    if args.cwd:
        os.makedirs(args.cwd, exist_ok=True)
    work = os.path.realpath(tempfile.mkdtemp(prefix="kit_shape_graph_verify_", dir=args.cwd))
    start = time.monotonic()
    chosen = [name for name in groups if getattr(args, f"only_{name}")] or list(groups)
    for name in chosen:
        screenshot = args.screenshot and args.screenshot.replace(".png", f"_{name}.png")
        try:
            groups[name](exe, work, screenshot)
        except Exception as error:  # noqa: BLE001 - a failed step is a failed check
            check(f"the group {name} completed without an error", False, f"{type(error).__name__}: {error}")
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

#!/usr/bin/env python3
"""Verification of the schematic of a scene (doc/editor/schematic_view.md) over MCP.

Launches its headless editor through prepared_asset_verify.Editor (doc/testing.md "Verify scripts"). Groups:

  nodes      which scene nodes show (pieces, foliage, layout children, an authored Schematic.shown, a cube), their pins and
             values, and what a parameter change, a replace, a removal, a reparent, a changed layout and their undo do
  edits      value nodes, links, parameters and layout through the schematic_* tools, their refusals, undo and redo
  inline-edit  the Schematic window: a row drag read mid-drag, selection both ways, Delete, the clipboard, layout, hidden
             pieces, a play, several scenes; writes logs/schematic_window.png and logs/schematic_mid_drag.png
  links      a value node drives parameters: the undo entry, refusals, other writers, hiding, a Replace, followers, save and load
  live       drags of value nodes read with the button held, after the release and after everything that ends one
  roundtrip  save and load of the graph, and what a save leaves out
  usd        save and load as USD, Schematic.shown included (skipped by an editor built without USD)
  scale      not in the full run: the times of a scene of --pieces pieces, with and without a schematic that follows it
  canvas     not in the full run: the frame times of the Schematic window over --pieces pieces

Usage: python3 scripts/schematic_verify.py [--editor PATH] [--only-<group>] [--jobs N] [--cwd DIR]
Exit code 0 = pass.
"""

import argparse
import os
import re
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402
import verify_jobs  # noqa: E402
from prepared_asset_verify import check  # noqa: E402

SHOWN = "Schematic.shown"


def create_scene(editor):
    before = set(editor.scene_names())
    editor.call("create_scene")
    deadline = time.monotonic() + 60.0
    while time.monotonic() < deadline:
        added = sorted(set(editor.scene_names()) - before)
        if added:
            editor.wait_idle()
            return added[0]
        editor.wait_frames()
    raise RuntimeError("create_scene made no scene")


def step(editor, tool, arguments=None):
    """An edit, done when this returns."""
    result = editor.call(tool, arguments or {}, 600.0)
    editor.wait_idle()
    return result


def place(editor, scene, *pieces):
    """(shape, name, position, parameters) each; the node ids."""
    result = step(editor, "level_place_pieces", {"scene_name": scene, "pieces": [
        {"shape": shape, "name": name, "position": position, "parameters": parameters} for shape, name, position, parameters in pieces]})
    return [piece["id"] for piece in result["pieces"]]


class Schematic:
    """One get_schematic reply."""

    def __init__(self, editor, scene):
        self.reply = editor.call("get_schematic", {"scene_name": scene})
        self.nodes = self.reply["nodes"]
        self.links = self.reply["links"]

    def names(self, state="active"):
        return sorted(node["name"] for node in self.nodes if node.get("state") == state)

    def node(self, name):
        found = [node for node in self.nodes if node["name"] == name]
        return found[0] if len(found) == 1 else None

    def values(self, name):
        node = self.node(name)
        return {pin["name"]: payload.get("value") for pin, payload in zip(node["outputs"], node["output_payloads"])}

    def graph(self):
        """What a save keeps, without the ids of the session."""
        index = {node["id"]: i for i, node in enumerate(self.nodes)}
        key = [(node["type"], node["name"], str(node.get("position"))) for node in self.nodes]
        return {
            "nodes": sorted((k, str(node["parameters"]), str(node["output_payloads"])) for k, node in zip(key, self.nodes)),
            "links": sorted((key[index[link["source_node_id"]]], link["source_slot"], key[index[link["sink_node_id"]]], link["sink_slot"]) for link in self.links),
        }


def check_names(editor, scene, label, expected, state="active"):
    names = Schematic(editor, scene).names(state)
    check(label, names == sorted(expected), f"{names}, expected {sorted(expected)}")


def check_undo_redo(editor, scene, label, before, after, state="active"):
    step(editor, "undo")
    check_names(editor, scene, f"undo of {label}", before, state)
    step(editor, "redo")
    check_names(editor, scene, f"redo of {label}", after, state)
    step(editor, "undo")


def check_nodes(editor, _work):
    scene = create_scene(editor)
    check_names(editor, scene, "an empty scene has an empty schematic", [])
    wall, block = place(editor, scene,
                        ("architecture.wall", "wall", [0.0, 0.0, 0.0], {}), ("basic.block", "block", [3.0, 0.0, 2.0], {"width": 1.25}))
    schematic = Schematic(editor, scene)
    check("placed pieces show", schematic.names() == ["block", "wall"], str(schematic.names()))
    node = schematic.node("block")
    parameters = next(shape for shape in editor.call("level_get_kits", {"scene_name": scene, "shapes": ["basic.block"]})["shapes"])["parameters"]
    names = [parameter["name"] for parameter in parameters]
    check("a piece has an input and an output pin per parameter", [p["name"] for p in node["inputs"]] == names and [p["name"] for p in node["outputs"]] == names,
          f"{[p['name'] for p in node['inputs']]}, parameters {names}")
    keys = {parameter["name"]: 2 if parameter["type"] == "float" else 3 for parameter in parameters}
    check("float parameters have float pins, the others int pins", all(pin["key"] == keys[pin["name"]] for pin in node["inputs"] + node["outputs"]))
    check("an output has the parameter's value", schematic.values("block")["width"] == 1.25, str(schematic.values("block")))
    check("the canvas starts as a plan of the level", node["position"][0] > schematic.node("wall")["position"][0] and node["position"][1] > schematic.node("wall")["position"][1])
    check("a place the schematic chose is no layout edit", not node["layout_edited"])

    # The parameter writes: an edit, its undo and the steps of a held handle drag.
    step(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": block, "parameters": {"width": 2.5}})
    check("a parameter change reaches the output", Schematic(editor, scene).values("block")["width"] == 2.5)
    step(editor, "undo")
    check("its undo reaches the output", Schematic(editor, scene).values("block")["width"] == 1.25)
    handles = editor.call("level_get_piece_handles", {"scene_name": scene, "node_id": block})["handles"]
    index = next(i for i, handle in enumerate(handles) if handle["parameter"] == "width")
    step(editor, "level_drag_piece_handle", {"scene_name": scene, "node_id": block, "index": index, "offset": 0.5, "release": False})
    held = Schematic(editor, scene).values("block")["width"]
    step(editor, "level_drag_piece_handle", {"scene_name": scene, "node_id": block, "action": "cancel"})
    cancelled = Schematic(editor, scene).values("block")["width"]
    check("the output has the value a held drag shows, and the old one after the cancel", held > 1.3 and cancelled == 1.25, f"held {held}, cancelled {cancelled}")

    # A replace: other pins, the same node.
    step(editor, "level_replace_pieces", {"scene_name": scene, "node_ids": [block], "shape": "basic.cylinder"})
    replaced = Schematic(editor, scene).node("block")
    check("a replaced piece keeps its graph node with the pins of the new shape",
          replaced["id"] == node["id"] and replaced["shape"] == "basic.cylinder" and "radius" in [p["name"] for p in replaced["inputs"]], str([p["name"] for p in replaced["inputs"]]))
    step(editor, "undo")
    check("its undo gives the pins and values back", Schematic(editor, scene).values("block") == schematic.values("block"))

    # A removal.
    step(editor, "delete_nodes", {"scene_name": scene, "ids": [block]})
    check_names(editor, scene, "a removed piece is dormant", ["block"], "absent")
    step(editor, "undo")
    check("the undo of a removal brings the same graph node back", (Schematic(editor, scene).node("block") or {}).get("id") == node["id"])
    check_names(editor, scene, "and nothing is dormant", [], "absent")

    # What does not show by default: foliage, layout children, layouts and other nodes.
    flags = {"scene_name": scene, "ids": [block], "flags": ["foliage"]}
    step(editor, "set_item_flags", {**flags, "enabled": True})
    check_names(editor, scene, "a foliage item does not show", ["wall"])
    step(editor, "set_item_flags", {**flags, "enabled": False})
    check_names(editor, scene, "without the flag it does", ["block", "wall"])
    layout = step(editor, "level_create_layout", {"scene_name": scene, "name": "layout", "position": [10.0, 0.0, 0.0],
                                                  "items": [{"shape": "basic.block"}], "pattern": {"kind": "line", "count": 3}})
    layout_id = layout.get("id", layout.get("layout_id"))
    check_names(editor, scene, "the children of a kit layout do not show", ["block", "wall"])

    # The checks A1 left open: a piece under and out of a layout, and a changed pattern.
    step(editor, "level_set_layout_lock", {"scene_name": scene, "layout_id": layout_id, "locked": False})
    step(editor, "reparent_item", {"scene_name": scene, "item_id": wall, "parent_id": layout_id})
    check_names(editor, scene, "a piece moved under a kit layout does not show", ["block"])
    check_undo_redo(editor, scene, "the move under the layout", ["block", "wall"], ["block"])
    step(editor, "reparent_item", {"scene_name": scene, "item_id": wall, "parent_id": layout_id})
    step(editor, "reparent_item", {"scene_name": scene, "item_id": wall, "parent_id": 0})
    check_names(editor, scene, "a piece moved out of a kit layout shows", ["block", "wall"])
    step(editor, "level_set_layout_lock", {"scene_name": scene, "layout_id": layout_id, "locked": True})
    step(editor, "level_set_layout", {"scene_name": scene, "layout_id": layout_id, "pattern": {"count": 5}})
    children = [p for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"] if p["id"] not in (wall, block)]
    check("a changed pattern makes its children", len(children) == 5, str(len(children)))
    check_names(editor, scene, "which do not show", ["block", "wall"])
    check_undo_redo(editor, scene, "the changed pattern", ["block", "wall"], ["block", "wall"])
    # An authored value, on a piece and on a cube.
    step(editor, "set_item_property", {"item_id": block, "property": SHOWN, "value": False})
    check_names(editor, scene, "an authored false hides a piece", ["wall"])
    check_undo_redo(editor, scene, "the authored false", ["block", "wall"], ["wall"])
    check("it is the same graph node again", Schematic(editor, scene).node("block")["id"] == node["id"])
    step(editor, "create_shape", {"scene_name": scene, "shape": "box", "name": "cube", "position": [0.0, 5.0, 0.0]})
    check_names(editor, scene, "a cube does not show", ["block", "wall"])
    cube = next(n["id"] for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if n["name"] == "cube")
    step(editor, "set_item_property", {"item_id": cube, "property": SHOWN, "value": True})
    shown_cube = Schematic(editor, scene).node("cube")
    check("a cube set to show does, without pins", shown_cube is not None and not shown_cube["inputs"] and not shown_cube["outputs"] and shown_cube["scene_type"] == "Mesh", str(shown_cube))
    editor.close(scene)


def refused(editor, tool, arguments):
    try:
        editor.call(tool, arguments)
    except RuntimeError as error:
        return str(error)
    return ""


def add_value(editor, scene, type_name, parameters, position):
    node_id = step(editor, "schematic_add_node", {"scene_name": scene, "type": type_name})["id"]
    if parameters:
        step(editor, "schematic_set_parameter", {"scene_name": scene, "node_id": node_id, "parameters": parameters})
    step(editor, "schematic_set_node_layout", {"scene_name": scene, "node_id": node_id, "position": position})
    return node_id


def connect(editor, scene, source, sink, sink_slot=0, tool="schematic_connect"):
    return step(editor, tool, {"scene_name": scene, "source_node_id": source, "source_slot": 0, "sink_node_id": sink, "sink_slot": sink_slot})


def check_edits(editor, _work):
    scene = create_scene(editor)
    piece, = place(editor, scene, ("architecture.wall", "wall", [0.0, 0.0, 0.0], {}))
    number = add_value(editor, scene, "float", {"value": 2.0}, [-600.0, 0.0])
    math_node = add_value(editor, scene, "math", {}, [-300.0, 0.0])
    connect(editor, scene, number, math_node)
    result = Schematic(editor, scene)
    check("a value feeds a math node", next(n for n in result.nodes if n["id"] == math_node)["output_payloads"][0]["value"] == 2.0)
    linked = result.graph()
    step(editor, "schematic_set_parameter", {"scene_name": scene, "node_id": number, "parameters": {"value": 5.0}})
    check("a changed value reaches the math node", next(n for n in Schematic(editor, scene).nodes if n["id"] == math_node)["output_payloads"][0]["value"] == 5.0)
    step(editor, "undo")
    check("undo of the value", Schematic(editor, scene).graph() == linked)

    connect(editor, scene, number, math_node, tool="schematic_disconnect")
    check("a link goes", not Schematic(editor, scene).links)
    step(editor, "undo")
    check("its undo brings it back", Schematic(editor, scene).graph() == linked)
    step(editor, "schematic_remove_node", {"scene_name": scene, "node_id": number})
    check("a removed node takes its link along", not Schematic(editor, scene).links)
    step(editor, "undo")
    check("undo of the removal brings node, place and link back", Schematic(editor, scene).graph() == linked)

    # A link into a piece survives its removal and a time out of the schematic.
    wall = Schematic(editor, scene).node("wall")
    check("a value links to a piece's parameter", connect(editor, scene, math_node, wall["id"]).get("connected") is True)
    with_piece = Schematic(editor, scene).graph()
    step(editor, "delete_nodes", {"scene_name": scene, "ids": [piece]})
    step(editor, "undo")
    check("the link is there after the undo of the piece's removal", Schematic(editor, scene).graph() == with_piece)
    step(editor, "set_item_property", {"item_id": piece, "property": SHOWN, "value": False})
    hidden = Schematic(editor, scene)
    check("a hidden piece keeps its link", hidden.graph() == with_piece and hidden.node("wall")["hidden"], str(hidden.node("wall")))
    step(editor, "undo")
    check("the undo of the hiding shows it", Schematic(editor, scene).graph() == with_piece and not Schematic(editor, scene).node("wall")["hidden"])

    # Refusals leave no entry.
    depth = len(editor.call("get_undo_redo_stack").get("undo", []))
    texts = {
        "a mesh node": (refused(editor, "schematic_add_node", {"scene_name": scene, "type": "mesh_box"}), "takes no 'mesh_box' node"),
        "a piece node": (refused(editor, "schematic_add_node", {"scene_name": scene, "type": "schematic_piece"}), "takes no 'schematic_piece' node"),
        "the removal of a piece node": (refused(editor, "schematic_remove_node", {"scene_name": scene, "node_id": wall["id"]}), "Schematic.shown"),
        "a parameter of a piece node": (refused(editor, "schematic_set_parameter", {"scene_name": scene, "node_id": wall["id"], "parameters": {"node": "x"}}), "values of its scene node"),
        "a cycle": (refused(editor, "schematic_connect", {"scene_name": scene, "source_node_id": wall["id"], "sink_node_id": math_node, "sink_slot": 1}), "cycle"),
        "a piece node in a Graph Mesh": (refused_in_graph_mesh(editor, scene), "geometry graph node type"),
    }
    for label, (text, expected) in texts.items():
        check(f"{label} is refused", expected in text, text)
    check("no refusal made an undo entry", len(editor.call("get_undo_redo_stack").get("undo", [])) == depth + 1)  # + 1: create_graph_mesh
    editor.close(scene)


def refused_in_graph_mesh(editor, scene):
    step(editor, "create_graph_mesh", {"scene_name": scene, "name": "schematic verify"})
    return refused(editor, "geometry_graph_add_node", {"type": "schematic_piece"})


def load(editor, path):
    before = set(editor.scene_names())
    editor.load(path)
    return next(iter(set(editor.scene_names()) - before))


def slot_of(node, pin):
    return next(i for i, p in enumerate(node["inputs"]) if p["name"] == pin)


def drive(editor, scene, source, piece, pin, tool="schematic_connect"):
    node = Schematic(editor, scene).node(piece)
    return connect(editor, scene, source, node["id"], slot_of(node, pin), tool)


def level_state(editor, scene):
    """The pieces with their values and bounds, the graph and the refusals: what an undo and a load give back."""
    schematic = Schematic(editor, scene)
    pieces = {p["name"]: (p["shape"], p["parameters"], p["world_aabb"]) for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"]}
    return pieces, schematic.graph(), sorted(link.get("refusal", "") for link in schematic.links)


def entry(editor, scene, label, tool, arguments):
    """One edit that is one undo entry, whose undo and redo give the states before and after; returns the state after."""
    before, depth = level_state(editor, scene), undo_depth(editor)
    step(editor, tool, arguments)
    after = level_state(editor, scene)
    check(f"{label} is one undo entry", undo_depth(editor) == depth + 1, f"{undo_depth(editor) - depth}")
    step(editor, "undo")
    check(f"its undo gives everything back", level_state(editor, scene) == before)
    step(editor, "redo")
    check(f"its redo gives everything again", level_state(editor, scene) == after)
    return after


def check_links(editor, work):
    scene = create_scene(editor)
    walls = [("architecture.wall", name, [0.0, 0.0, 3.0 * i], {}) for i, name in enumerate(("a", "b", "c"))]
    ids = place(editor, scene, *walls, ("basic.block", "top", [0.0, 3.0, 0.0], {}), ("basic.block", "source", [20.0, 0.0, 0.0], {"height": 2.0}))
    height = lambda name: level_state(editor, scene)[0][name][1]["height"]
    top_base = lambda: level_state(editor, scene)[0]["top"][2]["min"][1]
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": ids[3], "connector": "base", "to_piece_id": ids[0], "to_connector": "top"})
    number = add_value(editor, scene, "float", {"value": 2.0}, [-600.0, 0.0])
    twice = add_value(editor, scene, "math", {"operation": 2, "b": 2.0}, [-300.0, 0.0])
    connect(editor, scene, number, twice)

    # SV3: one constant through a math node sets the height of three walls; the piece on a wall follows.
    node = Schematic(editor, scene).node("a")
    entry(editor, scene, "a link into a wall's height", "schematic_connect", {"scene_name": scene, "source_node_id": twice, "sink_node_id": node["id"], "sink_slot": slot_of(node, "height")})
    check("the wall takes the value at once, and the piece on it follows", height("a") == 4.0 and abs(top_base() - 4.0) < 1e-3, f"{height('a')}, {top_base()}")
    drive(editor, scene, twice, "b", "height")
    drive(editor, scene, twice, "c", "height")
    entry(editor, scene, "a change of the constant", "schematic_set_parameter", {"scene_name": scene, "node_id": number, "parameters": {"value": 2.5}})
    check("the three walls have it", [height(n) for n in "abc"] == [5.0, 5.0, 5.0] and abs(top_base() - 5.0) < 1e-3, str([height(n) for n in "abc"]))
    changes = editor.call("get_schematic", {"scene_name": scene, "include_nodes": False})
    check("and the schematic's outputs", all(Schematic(editor, scene).values(n)["height"] == 5.0 for n in "abc"), str(changes["last_update"]))

    # Other writers.
    depth, before = undo_depth(editor), level_state(editor, scene)
    text = refused(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": ids[1], "parameters": {"height": 7.0}})
    check("a set of a driven parameter is refused and names the driver", "driven by Math.out" in text and undo_depth(editor) == depth and level_state(editor, scene) == before, text)
    entry(editor, scene, "a set of another parameter of the wall", "level_set_piece_parameters", {"scene_name": scene, "node_id": ids[1], "parameters": {"length": 6.0}})
    record = next(p for p in editor.call("get_item_properties", {"item_id": ids[1]})["properties"] if p["name"].endswith("Kit_piece.parameters"))["value"]
    entry(editor, scene, "a write of the raw record", "set_item_property", {"item_id": ids[1], "property": "Kit_piece.parameters", "value": record.replace("0x1.4p+2", "0x1p+3")})
    check("the link's value came back in it", height("b") == 5.0 and height("a") == 5.0, str(height("b")))
    text = refused(editor, "set_item_property", {"item_id": number, "property": "value", "expression": "{../a/world_translation.x}"})
    check("an expression on a node of the schematic is refused", "no expressions" in text, text)

    handles = editor.call("level_get_piece_handles", {"scene_name": scene, "node_id": ids[1]})["handles"]
    index = next((i for i, handle in enumerate(handles) if handle["parameter"] == "height"), None)
    if check("the wall has a height handle", index is not None, str(handles)[:300]):
        depth, before = undo_depth(editor), level_state(editor, scene)
        text = refused(editor, "level_drag_piece_handle", {"scene_name": scene, "node_id": ids[1], "index": index, "offset": 0.5})
        editor.wait_idle()
        check("a drag of a driven parameter's handle changes nothing and names the driver", "driven by Math.out" in text and undo_depth(editor) == depth and level_state(editor, scene) == before, text)
    batch = [{"tool": "schematic_set_parameter", "arguments": {"scene_name": scene, "node_id": number, "parameters": {"value": v}}} for v in (1.5, 2.0)]
    entry(editor, scene, "a batch of two changes", "batch", {"calls": batch})
    check("the walls have the last value of the batch", height("a") == 4.0, str(height("a")))
    step(editor, "undo")

    # A value the piece cannot have.
    entry(editor, scene, "a constant of a refused height", "schematic_set_parameter", {"scene_name": scene, "node_id": number, "parameters": {"value": -1.0}})
    schematic = Schematic(editor, scene)
    refusals = [link.get("refusal") for link in schematic.links if link["source_node_id"] == twice]
    check("the walls keep their last height and the links say why", height("a") == 5.0 and len(refusals) == 3 and all("height" in (r or "") for r in refusals), str(refusals))
    step(editor, "undo")

    # A Replace by a shape without the parameter: the link waits; two undos with nothing read between them.
    before = level_state(editor, scene)
    drive(editor, scene, number, "b", "thickness")
    step(editor, "level_replace_pieces", {"scene_name": scene, "node_ids": [ids[1]], "shape": "basic.block"})
    replaced = Schematic(editor, scene)
    check("a replaced piece has the link's height, and the link to a parameter it has not got waits", height("b") == 5.0 and len(replaced.links) == 4, str(len(replaced.links)))
    step(editor, "undo", {"count": 2})
    check("the two undos take the link away", level_state(editor, scene) == before)
    step(editor, "redo", {"count": 2})
    check("the two redos bring the replaced piece back", len(Schematic(editor, scene).links) == 4 and level_state(editor, scene)[0]["b"][0] == "basic.block")
    step(editor, "undo", {"count": 2})
    check("and the undos again", level_state(editor, scene) == before)

    # A hidden piece is driven; a disconnected one keeps its value.
    entry(editor, scene, "the hiding of a driven wall", "set_item_property", {"item_id": ids[2], "property": SHOWN, "value": False})
    step(editor, "schematic_set_parameter", {"scene_name": scene, "node_id": number, "parameters": {"value": 3.0}})
    check("the hidden wall follows its link", height("c") == 6.0 and Schematic(editor, scene).node("c")["hidden"])
    step(editor, "undo", {"count": 2})
    check("two undos give value and view back", level_state(editor, scene) == before)
    step(editor, "redo", {"count": 2})
    drive(editor, scene, twice, "b", "height", "schematic_disconnect")
    check("a wall without its link keeps the height", height("b") == 6.0)
    step(editor, "schematic_set_parameter", {"scene_name": scene, "node_id": number, "parameters": {"value": 1.0}})
    check("and takes no more", [height(n) for n in "abc"] == [2.0, 6.0, 2.0], str([height(n) for n in "abc"]))

    # A piece drives another at the entry's end; its removal and return.
    source = Schematic(editor, scene).node("source")
    sink = Schematic(editor, scene).node("b")
    step(editor, "schematic_connect", {"scene_name": scene, "source_node_id": source["id"], "source_slot": slot_of(source, "height"), "sink_node_id": sink["id"], "sink_slot": slot_of(sink, "height")})
    entry(editor, scene, "an edit of a driving piece", "level_set_piece_parameters", {"scene_name": scene, "node_id": ids[4], "parameters": {"height": 3.5}})
    check("its driven piece follows", height("b") == 3.5)
    entry(editor, scene, "the removal of the driving piece", "delete_nodes", {"scene_name": scene, "ids": [ids[4]]})
    check("the driven piece keeps its height", height("b") == 3.5)
    step(editor, "undo")

    # Save and load, the hidden driven wall included. The place of a node that was never moved is no part of a save.
    step(editor, "schematic_set_node_layout", {"scene_name": scene, "node_id": Schematic(editor, scene).node("top")["id"], "position": [77.0, 88.0]})
    saved = level_state(editor, scene)
    path = os.path.join(work, "links.glb")
    editor.save(scene, path)
    editor.close(scene)
    loaded = load(editor, path)
    after = level_state(editor, loaded)
    differs = [(a, b) for old, new in zip((*saved[:1], *saved[1].values(), saved[2]), (*after[:1], *after[1].values(), after[2])) if old != new
               for a, b in zip(old.items() if isinstance(old, dict) else old, new.items() if isinstance(new, dict) else new) if a != b]
    check("a load gives pieces, graph and refusals back", not differs and len(after[1]["links"]) == len(saved[1]["links"]), str(differs))
    check("the hidden wall found its node", Schematic(editor, loaded).node("c")["hidden"] and Schematic(editor, loaded).node("c")["state"] == "active")
    number = next(n["id"] for n in Schematic(editor, loaded).nodes if n["name"] == "Float")
    step(editor, "schematic_set_parameter", {"scene_name": loaded, "node_id": number, "parameters": {"value": 4.0}})
    heights = {n: level_state(editor, loaded)[0][n][1]["height"] for n in "abc"}
    check("the loaded links drive", heights == {"a": 8.0, "b": 3.5, "c": 8.0}, str(heights))
    editor.close(loaded)

    # The canvas Delete of a driven piece: its link goes, the piece hides, one entry.
    open_window(editor, editor.scene_names()[0])
    scene = create_scene(editor)  # its viewport may take the tab in front of the schematic: open_window() brings it back
    place(editor, scene, ("architecture.wall", "wall", [0.0, 0.0, 0.0], {}))
    number = add_value(editor, scene, "float", {"value": 2.0}, [-300.0, 0.0])
    drive(editor, scene, number, "wall", "height")
    open_window(editor, scene)
    wall = Schematic(editor, scene).node("wall")["id"]
    editor.call("schematic_select_nodes", {"scene_name": scene, "node_ids": [wall]})
    editor.wait_frames(2)
    after = entry(editor, scene, "the canvas Delete of a driven piece", "schematic_delete_selected", {"scene_name": scene})
    check("its link is gone and the piece hidden with its height", not after[1]["links"] and len(after[1]["nodes"]) == 1 and after[0]["wall"][1]["height"] == 2.0, str(after[1]))
    editor.close(scene)

    # A value widget on the canvas: the entry forms while the windows are drawn, the driven change joins it.
    # The window is hidden meanwhile, so that it frames the whole graph.
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)
    place(editor, scene, ("architecture.wall", "wall", [0.0, 0.0, 0.0], {}))
    number = add_value(editor, scene, "float", {"value": 2.0}, [-300.0, 0.0])
    drive(editor, scene, number, "wall", "height")
    open_window(editor, scene)
    depth = undo_depth(editor)
    x, y = item_center(editor, "##value")
    editor.call("mouse_drag", {"from": [x, y], "to": [x + 100.0, y], "frames": 5, "hold": True})
    editor.wait_idle()
    held = level_state(editor, scene)[0]["wall"][1]["height"]
    editor.call("mouse_release", {})
    editor.wait_idle()
    value = Schematic(editor, scene)
    constant = next(n["output_payloads"][0]["value"] for n in value.nodes if n["id"] == number)
    released = level_state(editor, scene)[0]["wall"][1]["height"]
    check("the wall follows a dragged constant, and the release is one entry", held > 2.0 and constant > 2.0 and released == constant and undo_depth(editor) == depth + 1,
          f"held {held}, constant {constant}, released {released}, undo {undo_depth(editor) - depth}")
    step(editor, "undo")
    check("one undo gives both back", level_state(editor, scene)[0]["wall"][1]["height"] == 2.0)
    step(editor, "schematic_set_parameter", {"scene_name": scene, "node_id": number, "parameters": {"value": -1.0}})
    editor.wait_frames(3)
    editor.call("capture_screenshot", {"path": os.path.join(pav.REPO_ROOT, "logs", "schematic_refusal.png")})
    editor.close(scene)


def shown_state(editor, scene):
    """level_state() with what follows from it: poses, meshes, connections, lights and the undo stack's depth apart."""
    pieces = editor.call("level_get_pieces", {"scene_name": scene})["pieces"]
    keys = ("name", "shape", "parameters_text", "mesh_key", "position", "rotation_xyzw", "world_aabb", "materials", "stairs", "physics")
    lights = [(light["name"], light.get("position"), light.get("world_position")) for light in editor.call("get_scene_lights", {"scene_name": scene})["lights"]]
    light_nodes = [(n["name"], editor.call("get_node_details", {"scene_name": scene, "node_id": n["id"]}).get("world_position"))
                   for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if "ight" in n["name"]]
    geometry = [{k: v for k, v in editor.call("get_mesh_geometry_info", {"scene_name": scene, "node_id": p["id"]}).items() if "count" in k} for p in pieces]
    connections = [[(c["connector"], c["other_name"], c["other_connector"], c["joined"]) for c in
                    editor.call("level_get_connections", {"scene_name": scene, "node_id": p["id"]})["connections"]] for p in pieces]
    schematic = Schematic(editor, scene)
    return {"pieces": [{k: p.get(k) for k in keys} for p in pieces], "lights": lights, "light_nodes": light_nodes, "geometry": geometry,
            "connections": connections, "graph": schematic.graph(), "refusals": [link.get("refusal", "") for link in schematic.links]}


def difference(a, b):
    return str({key: (a[key], b[key]) for key in a if a[key] != b[key]})[:1200]


def drag(editor, label, dx, index=0, window="Schematic"):
    """Holds a drag of a widget."""
    x, y = item_center(editor, label, index, window)
    editor.call("mouse_drag", {"from": [x, y], "to": [x + dx, y], "frames": 8, "hold": True})
    editor.wait_idle()


def release(editor):
    editor.call("mouse_release", {})
    editor.wait_idle()


def window_items(editor, window):
    return [{**item, "shown": item.get("display_label", item.get("label", ""))} for item in editor.call("get_imgui_items", {"window": window, "visible_only": True})["items"]]


def check_live(editor, _work):
    images = os.path.join(pav.REPO_ROOT, "logs")
    first_scene = editor.scene_names()[0]
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)
    title = next(v for v in editor.call("get_viewports")["viewports"] if v["scene"] == scene)["title"]
    ids = place(editor, scene, ("architecture.wall", "a", [0.0, 0.0, 0.0], {}), ("architecture.wall", "b", [0.0, 0.0, 3.0], {}),
                ("basic.block", "top", [0.0, 3.0, 0.0], {}), ("basic.stairs", "stairs", [6.0, 0.0, 0.0], {}),
                ("architecture.stone_lantern", "lantern", [-5.0, 0.0, 0.0], {}))
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": ids[2], "connector": "base", "to_piece_id": ids[0], "to_connector": "top"})
    number = add_value(editor, scene, "float", {"value": 2.0}, [-600.0, -350.0])
    twice = add_value(editor, scene, "math", {"operation": 2, "b": 1.5}, [-300.0, -350.0])
    connect(editor, scene, number, twice)
    for name in ("a", "b", "stairs", "lantern"):
        drive(editor, scene, twice, name, "rise" if name == "stairs" else "height")
    editor.call("set_window_layout", {"placements": [
        {"window": title}, {"window": "Schematic", "target": title, "direction": "left", "fraction": 0.6},
        {"window": "Node Properties", "target": title, "direction": "down", "fraction": 0.5}]})
    open_window(editor, scene)
    camera = editor.call("get_scene_cameras", {"scene_name": scene})["cameras"][0]
    step(editor, "set_node_transform", {"scene_name": scene, "node_id": camera.get("node_id", camera.get("id")), "translation": [1.0, 10.0, 16.0]})
    height = lambda state, name: next(p for p in state["pieces"] if p["name"] == name)["world_aabb"]["max"][1]
    editor.call("clear_undo_history")

    # The drag, mid way and released (SV5).
    start = shown_state(editor, scene)
    drag(editor, "##value", 120.0)
    held = shown_state(editor, scene)
    depth = undo_depth(editor)
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_value_drag.png")})
    release(editor)
    released = shown_state(editor, scene)
    check("a held drag shows walls, stairs, lantern and the piece on a wall at the new value", all(height(held, n) > height(start, n) + 0.1 for n in ("a", "b", "stairs", "lantern", "top")),
          str({n: (height(start, n), height(held, n)) for n in ("a", "b", "stairs", "lantern", "top")}))
    check("the lantern's light and the stair count are the release's too", held["lights"] == released["lights"] and held["light_nodes"] == released["light_nodes"]
          and (held["light_nodes"] != start["light_nodes"] or held["lights"] != start["lights"]) and held["pieces"][3]["stairs"] != start["pieces"][3]["stairs"], str(held["light_nodes"]))
    check("no undo entry before the release, one after", depth == 0 and undo_depth(editor) == 1, f"{depth}, {undo_depth(editor)}")
    check("the release changes nothing that shows", held == released, difference(held, released))
    step(editor, "undo")
    check("the undo gives the start back", shown_state(editor, scene) == start, difference(start, shown_state(editor, scene)))
    step(editor, "redo")
    check("the redo gives the release again", shown_state(editor, scene) == released, difference(released, shown_state(editor, scene)))
    step(editor, "undo")

    # Everything that ends a drag without its entry.
    def ended(label, end, expected=start, entries=0, hold_after=True):
        depth = undo_depth(editor)
        drag(editor, "##value", 120.0)
        moved = shown_state(editor, scene) != expected
        end()
        editor.wait_idle()
        editor.wait_frames(3)
        state = shown_state(editor, scene)
        check(f"{label} mid-drag gives the state before the drag back", moved and state == expected, f"moved {moved}: {difference(expected, state)}")
        if hold_after:
            x, y = 400.0, 300.0
            editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y}, {"type": "mouse_move", "x": x + 40.0, "y": y}]})
            editor.wait_idle()
            check("and the button held on does nothing more", shown_state(editor, scene) == state, difference(state, shown_state(editor, scene)))
        release(editor)
        check(f"no entry is made of the drag that {label} ended", undo_depth(editor) == depth + entries and shown_state(editor, scene) == expected,
              f"{undo_depth(editor) - depth}: {difference(expected, shown_state(editor, scene))}")

    editor.call("clear_undo_history")
    ended("Escape", lambda: editor.call("key_press", {"key": "escape"}))
    # An edit from outside, then the undo of it and its redo.
    colored = lambda: editor.call("set_item_property", {"item_id": ids[0], "property": SHOWN, "value": True})
    ended("an MCP edit", colored, entries=1)
    ended("an undo", lambda: editor.call("undo"), entries=-1)
    ended("a redo", lambda: editor.call("redo"), entries=1)
    ended("a hidden window", lambda: editor.call("set_window_visibility", {"title": "Schematic", "visible": False}), hold_after=False)
    open_window(editor, scene)

    # Lost focus ends the widget's edit as a release does.
    depth = undo_depth(editor)
    drag(editor, "##value", 120.0)
    held = shown_state(editor, scene)
    editor.call("inject_input_events", {"events": [{"type": "window_focus", "focused": False}]})
    editor.wait_idle()
    editor.wait_frames(3)
    check("a lost focus records what shows", shown_state(editor, scene) == held and undo_depth(editor) == depth + 1, f"{undo_depth(editor) - depth}: {difference(held, shown_state(editor, scene))}")
    editor.call("inject_input_events", {"events": [{"type": "window_focus", "focused": True}]})
    release(editor)
    step(editor, "undo")

    # What does not start while a drag is held.
    drag(editor, "##value", 120.0)
    held = shown_state(editor, scene)
    handle = refused(editor, "level_drag_piece_handle", {"scene_name": scene, "node_id": ids[2], "index": 0, "offset": 0.5, "release": False})
    play = refused(editor, "physics_play", {"scene_name": scene})
    editor.wait_idle()
    check("a piece handle drag and a play are refused mid-drag, and the drag stays", "drag of 'Float' runs" in handle and "being edited" in play and shown_state(editor, scene) == held, f"{handle}; {play}")
    editor.call("key_press", {"key": "escape"})
    release(editor)

    # A drag that ends where it began, and one of a value the pieces cannot have.
    depth = undo_depth(editor)
    x, y = item_center(editor, "##value")
    drag(editor, "##value", 120.0)
    editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y}]})
    editor.wait_idle()
    back = shown_state(editor, scene)
    release(editor)
    check("a drag that ends where it began makes no entry", back == start and shown_state(editor, scene) == start and undo_depth(editor) == depth,
          f"{undo_depth(editor) - depth}: {difference(start, back)}")
    editor.call("set_window_visibility", {"title": "Schematic", "visible": True})
    drag(editor, "##value", 60.0)
    accepted = shown_state(editor, scene)
    editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x - 400.0, "y": y}]})
    editor.wait_idle()
    refused_state = shown_state(editor, scene)
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_value_drag_refused.png")})
    check("a refused value keeps the pieces at the last accepted one and says why", refused_state["pieces"] == accepted["pieces"] and sum(bool(r) for r in refused_state["refusals"]) == 4,
          f"{refused_state['refusals']} {difference(accepted, refused_state)}")
    release(editor)
    check("its release keeps what shows, in one entry", shown_state(editor, scene) == refused_state and undo_depth(editor) == depth + 1, difference(refused_state, shown_state(editor, scene)))
    step(editor, "undo")
    check("whose undo gives the start back", shown_state(editor, scene) == start, difference(start, shown_state(editor, scene)))
    drag(editor, "##value", -500.0)
    editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x + 80.0, "y": y}]})
    editor.wait_idle()
    check("a drag goes on after a refused value", height(shown_state(editor, scene), "a") > height(start, "a") and not any(shown_state(editor, scene)["refusals"]))
    editor.call("key_press", {"key": "escape"})
    release(editor)

    # Other widgets: the row of Node Properties, a math node, a checkbox and a vector.
    editor.call("schematic_select_nodes", {"scene_name": scene, "node_ids": [number]})
    editor.wait_frames(3)
    depth = undo_depth(editor)
    editor.call("imgui_click", {"window": "Node Properties", "label": "Parameters"})
    editor.wait_frames(3)
    labels = window_items(editor, "Node Properties")
    row = next((i["shown"] for i in labels if "value" in i["shown"].lower()), None)
    if check("Node Properties has the row of the value", row is not None, str([i["shown"] for i in labels])):
        drag(editor, row, 60.0, window="Node Properties")
        held = shown_state(editor, scene)
        before_release = undo_depth(editor)
        release(editor)
        check("a drag of the Node Properties row shows and records the same", height(held, "a") > height(start, "a") + 0.05 and held == shown_state(editor, scene)
              and (before_release, undo_depth(editor)) == (depth, depth + 1), f"{before_release - depth}, {undo_depth(editor) - depth}: {difference(held, shown_state(editor, scene))}")
        step(editor, "undo")
        check("and one undo takes it back", shown_state(editor, scene) == start, difference(start, shown_state(editor, scene)))
        drag(editor, row, 60.0, window="Node Properties")
        colored()
        editor.wait_idle()
        check("an MCP edit takes the row's drag back", shown_state(editor, scene) == start, difference(start, shown_state(editor, scene)))
        release(editor)
        check("and its release makes no entry", shown_state(editor, scene) == start and undo_depth(editor) <= depth + 1, str(undo_depth(editor) - depth))
    # A driven piece is deleted, and the scene closed, mid-drag.
    depth = undo_depth(editor)
    drag(editor, "##value", 120.0)
    step(editor, "delete_nodes", {"scene_name": scene, "ids": [ids[1]]})
    release(editor)
    check("deleting a driven piece ends the drag; the delete is the one entry", undo_depth(editor) == depth + 1)
    step(editor, "undo")
    check("and its undo gives the start back", shown_state(editor, scene) == start, difference(start, shown_state(editor, scene)))
    drag(editor, "##value", 120.0)
    step(editor, "schematic_remove_node", {"scene_name": scene, "node_id": number})
    release(editor)
    step(editor, "undo")
    check("deleting the dragged node mid-drag, undone, gives the start back", shown_state(editor, scene) == start, difference(start, shown_state(editor, scene)))
    path = os.path.join(_work, "live.glb")
    drag(editor, "##value", 120.0)
    text = refused(editor, "save_scene", {"scene_name": scene, "path": path})
    wrote_mid_drag = os.path.exists(path)
    released = shown_state(editor, scene)
    release(editor)
    wait_until(editor, "the save is done", lambda: not refused(editor, "clear_undo_history", {}))
    check("a save asked for mid-drag waits for the release", not text and not wrote_mid_drag and os.path.exists(path), text)
    second = load(editor, path)
    check("and holds what the drag showed", [p["parameters_text"] for p in shown_state(editor, second)["pieces"]] == [p["parameters_text"] for p in released["pieces"]])
    editor.close(second)
    open_window(editor, scene)
    drag(editor, "##value", 120.0)
    editor.close(scene)
    release(editor)
    check("a scene closes mid-drag", scene not in editor.scene_names())

    # A checkbox through a switch, and a node that drives nothing.
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)
    place(editor, scene, ("architecture.wall", "wall", [0.0, 0.0, 0.0], {}))
    flag = add_value(editor, scene, "bool", {"value": False}, [-600.0, 0.0])
    choice = add_value(editor, scene, "switch_float", {}, [-300.0, 0.0])
    low, high = add_value(editor, scene, "float", {"value": 2.0}, [-600.0, 150.0]), add_value(editor, scene, "float", {"value": 5.0}, [-600.0, 300.0])
    add_value(editor, scene, "vector", {}, [-600.0, 450.0])
    inputs = next(n for n in Schematic(editor, scene).nodes if n["id"] == choice)["inputs"]
    for source, slot in zip((flag, low, high), range(len(inputs))):
        connect(editor, scene, source, choice, slot)
    drive(editor, scene, choice, "wall", "height")
    editor.call("set_window_layout", {"placements": [{"window": "Schematic"}]})  # nothing floats over it
    open_window(editor, scene)
    state = lambda: level_state(editor, scene)[0]["wall"][1]["height"]
    items = window_items(editor, "Schematic")
    box = min((i for i in items if i["status"]["checkable"] and not i["status"]["disabled"]), key=lambda i: i["center_x"], default=None)  # left of the wall's
    before, depth = state(), undo_depth(editor)
    if check("the bool node has its checkbox", box is not None, str([(i["shown"], i["status"]["checkable"]) for i in items])):
        editor.call("mouse_click", {"x": box["center_x"], "y": box["center_y"]})
        editor.wait_idle()
        check("a checkbox through a switch changes the wall in one entry", {before, state()} == {2.0, 5.0} and undo_depth(editor) == depth + 1, f"{before}, {state()}, {undo_depth(editor) - depth}")
        step(editor, "undo")
        check("and one undo changes it back", state() == before)
    depth = undo_depth(editor)
    fields = [i for i in items if i["status"]["inputable"] and not i["status"]["disabled"]]
    x, y = max((i["center_y"], i["center_x"]) for i in fields)[::-1]  # the vector is the lowest node
    editor.call("mouse_drag", {"from": [x, y], "to": [x + 60.0, y], "frames": 8, "hold": True})
    editor.wait_idle()
    release(editor)
    check("a drag of a component of a vector is one entry", undo_depth(editor) == depth + 1, f"{undo_depth(editor) - depth} {[(i['shown'], i['center_y']) for i in fields]}")
    editor.close(scene)
    open_window(editor, first_scene)


def check_roundtrip(editor, work):
    scene = create_scene(editor)
    place(editor, scene, ("architecture.wall", "linked", [0.0, 0.0, 0.0], {}), ("basic.block", "moved", [3.0, 0.0, 0.0], {}),
          ("basic.block", "untouched", [6.0, 0.0, 0.0], {}))
    plain_path = os.path.join(work, "schematic_plain.glb")
    Schematic(editor, scene)
    editor.save(scene, plain_path)
    saved = pav.glb_document(plain_path)["extensions"].get("ERHE_node_graphs", {})
    check("a schematic without value nodes, links and layout edits is not written", "schematic" not in saved, str(saved.get("schematic")))

    number = add_value(editor, scene, "integer", {"value": 3}, [-600.0, 0.0])
    math_node = add_value(editor, scene, "math", {}, [-300.0, 40.0])
    connect(editor, scene, number, math_node)
    connect(editor, scene, math_node, Schematic(editor, scene).node("linked")["id"])
    step(editor, "schematic_set_node_layout", {"scene_name": scene, "node_id": Schematic(editor, scene).node("moved")["id"], "position": [111.0, 222.0], "width": 300})
    before = Schematic(editor, scene)
    path = os.path.join(work, "schematic_full.glb")
    editor.save(scene, path)
    saved = pav.glb_document(path)["extensions"]["ERHE_node_graphs"]["schematic"]
    check("the file has the value nodes, the linked and the moved piece", [n["type"] for n in saved["nodes"]].count("schematic_piece") == 2 and len(saved["nodes"]) == 4,
          str([n["type"] for n in saved["nodes"]]))
    editor.close(scene)
    loaded = load(editor, path)
    after = Schematic(editor, loaded)
    check("the loaded schematic is the saved one", after.graph() == before.graph(), f"{after.graph()}\nsaved {before.graph()}")
    check("every piece found its scene node", after.names() == ["linked", "moved", "untouched"], str(after.names()))
    second_path = os.path.join(work, "schematic_second.glb")
    editor.save(loaded, second_path)
    check("a second save writes the same schematic", pav.glb_document(second_path)["extensions"]["ERHE_node_graphs"]["schematic"] == saved)

    # A dormant node and its links stay out of the file.
    piece = next(p["id"] for p in editor.call("level_get_pieces", {"scene_name": loaded})["pieces"] if p["name"] == "linked")
    step(editor, "delete_nodes", {"scene_name": loaded, "ids": [piece]})
    editor.save(loaded, second_path)
    saved = pav.glb_document(second_path)["extensions"]["ERHE_node_graphs"]["schematic"]
    check("a save leaves a dormant node and its link out", [n["type"] for n in saved["nodes"]].count("schematic_piece") == 1 and len(saved["links"]) == 1, str(saved))
    step(editor, "undo")
    check("the dormant node was kept in the session", Schematic(editor, loaded).graph() == before.graph())
    editor.close(loaded)


def check_usd(editor, work):
    source = os.path.join(os.path.dirname(os.path.dirname(os.path.abspath(__file__))), "src", "erhe", "usd", "test", "data", "cube.usda")
    refusal = editor.refusal("describe_usd_file", {"path": source})
    if refusal is not None and "USD support not built" in refusal:
        print("[SKIP] usd: this editor is built without USD (ERHE_USD_LIBRARY=none)")
        return
    scene = load(editor, source)
    place(editor, scene, ("architecture.wall", "linked", [0.0, 0.0, 0.0], {}), ("basic.block", "moved", [3.0, 0.0, 0.0], {}),
          ("basic.block", "hidden", [6.0, 0.0, 0.0], {}), ("basic.block", "untouched", [9.0, 0.0, 0.0], {}))
    hidden = Schematic(editor, scene).node("hidden")["scene_node_id"]
    step(editor, "set_item_property", {"item_id": hidden, "property": SHOWN, "value": False})
    whole = add_value(editor, scene, "integer", {"value": 3}, [-600.0, 0.0])
    connect(editor, scene, whole, Schematic(editor, scene).node("linked")["id"])  # an int output into a float input
    step(editor, "schematic_set_node_layout", {"scene_name": scene, "node_id": Schematic(editor, scene).node("moved")["id"], "position": [111.0, 222.0]})

    def state(name):
        """The graph with its pieces by name: a USD file holds no uids, so a load gives new ones."""
        schematic = Schematic(editor, name)
        for node in schematic.nodes:
            node["parameters"].pop("node", None)
        return schematic.graph()

    before = state(scene)
    path = os.path.join(work, "schematic.usda")
    editor.save(scene, path)
    with open(path, encoding="utf-8") as file:
        text = file.read()
    check("the USD file has the schematic", "erhe_schematic" in text)
    named = sorted(re.findall(r'string inputs:node = "([^"]*)"', text))
    check("it holds the linked and the moved piece by their prim paths and no other", [n.rsplit("/", 1)[-1] for n in named] == ["linked", "moved"] and all("/" in n for n in named), str(named))
    editor.close(scene)
    loaded = load(editor, path)
    after = state(loaded)
    check("the schematic loaded from USD is the saved one", after == before, f"{after}\nsaved {before}")
    check_names(editor, loaded, "Schematic.shown false loads from USD", ["linked", "moved", "untouched"])
    check("no piece node is without its scene node", all(n.get("state", "active") == "active" for n in Schematic(editor, loaded).nodes))
    editor.close(loaded)


def timed(function):
    begin = time.monotonic()
    result = function()
    return result, 1000.0 * (time.monotonic() - begin)


def check_scale(editor, work, count):
    scene = create_scene(editor)

    def counts():
        return editor.call("get_schematic", {"scene_name": scene, "include_nodes": False})

    side = int(count ** 0.5) + 1
    pieces = [("basic.block", f"piece {i}", [3.0 * (i % side), 0.0, 3.0 * (i // side)], {}) for i in range(count)]
    for first in range(0, count, 500):
        place(editor, scene, *pieces[first:first + 500])

    def layout_ms(z):
        """Milliseconds of making a layout of 500 children and of regenerating them."""
        layout, made = timed(lambda: step(editor, "level_create_layout", {"scene_name": scene, "name": "grid", "position": [0.0, 0.0, z], "items": [{"shape": "basic.block"}],
                                                                          "pattern": {"kind": "grid", "count_x": 25, "count_z": 20}}))
        layout_id = layout.get("id", layout.get("layout_id"))
        _, changed = timed(lambda: step(editor, "level_set_layout", {"scene_name": scene, "layout_id": layout_id, "items": [{"shape": "basic.block", "parameters": {"width": 1.5}}]}))
        return f"{made:.0f} / {changed:.0f}"

    layout_ms(-500.0)  # makes the brushes
    before = [layout_ms(-600.0), layout_ms(-700.0)]
    first, first_ms = timed(counts)
    check(f"the schematic has the {count} pieces", first["piece_count"] == count, str(first["piece_count"]))
    print(f"MEASURE: first get_schematic of {count} pieces: {first_ms:.0f} ms with the reply; {first['last_update']}")
    _, idle_ms = timed(counts)
    print(f"MEASURE: get_schematic with nothing changed: {idle_ms:.0f} ms with the reply")
    after = [layout_ms(-800.0), layout_ms(-900.0)]
    layout_update = counts()["last_update"]
    check("the children of the layouts made no graph node", counts()["piece_count"] == count)
    print(f"MEASURE: a kit layout of 500 children, ms made / regenerated, in a scene that grows by one each time: {before} without a "
          f"schematic, {after} with one that follows; its update then: {layout_update}")
    piece = editor.call("level_get_pieces", {"scene_name": scene})["pieces"][0]["id"]
    step(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": piece, "parameters": {"width": 2.25}})
    print(f"MEASURE: one changed piece: {counts()['last_update']}")

    path = os.path.join(work, "schematic_scale.glb")
    editor.save(scene, path)
    add_value(editor, scene, "float", {"value": 1.0}, [-500.0, 0.0])
    with_schematic = os.path.join(work, "schematic_scale_with.glb")
    editor.save(scene, with_schematic)
    editor.close(scene)
    for label, file_path in (("warm-up", path), ("without a schematic", path), ("with a saved schematic", with_schematic)):
        scene, load_ms = timed(lambda: load(editor, file_path))
        if label != "warm-up":
            reply, first_ms = timed(counts)
            check(f"the scene loaded {label} has the {count} pieces", reply["piece_count"] == count and reply["dormant_count"] == 0, str(reply["piece_count"]))
            print(f"MEASURE: load of the scene {label}: {load_ms:.0f} ms, then the first get_schematic {first_ms:.0f} ms; {reply['last_update']}")
        editor.close(scene)


def wait_until(editor, what, condition, frames=600):
    """Lets frames pass until the condition holds; a failed check when it does not."""
    for _ in range(frames):
        if condition():
            return True
        editor.wait_frames()
    return check(what, False, "not within " + str(frames) + " frames")


def undo_depth(editor):
    return len(editor.call("get_undo_redo_stack").get("undo", []))


def item_center(editor, label, index=0, window="Schematic"):
    rect = editor.call("get_imgui_item_rect", {"window": window, "label": label, "index": index})
    return rect["center_x"], rect["center_y"]


def open_window(editor, scene, **arguments):
    editor.call("open_schematic_window", {"scene_name": scene, **arguments})
    wait_until(editor, "the Schematic window shows the scene", lambda: "window" in editor.call("get_schematic", {"scene_name": scene, "include_nodes": False}))
    editor.wait_frames(5)  # the framing of the content


def selected_names(editor, scene):
    """(names selected on the canvas, names selected in the scene)"""
    editor.wait_frames(2)
    schematic = Schematic(editor, scene)
    ids = schematic.reply["window"]["selected_node_ids"]
    return sorted(node["name"] for node in schematic.nodes if node["id"] in ids), sorted(item["name"] for item in editor.call("get_selection")["items"])


def parameter(editor, scene, node_id, name):
    return next(p for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"] if p["id"] == node_id)["parameters"][name]


def check_inline_edit(editor, _work):
    images = os.path.join(pav.REPO_ROOT, "logs")
    first_scene = editor.scene_names()[0]
    scene = create_scene(editor)
    view = next(v for v in editor.call("get_viewports")["viewports"] if v["scene"] == scene)
    title = view["title"]
    editor.call("set_window_layout", {"placements": [
        {"window": title}, {"window": "Schematic", "target": title, "direction": "left", "fraction": 0.6},
        {"window": "Properties", "target": title, "direction": "down", "fraction": 0.6}]})
    wall, block = place(editor, scene, ("architecture.wall", "wall", [0.0, 0.0, 0.0], {}), ("basic.block", "block", [3.0, 0.0, 0.0], {}))
    starts = {node["name"]: node["position"] for node in Schematic(editor, scene).nodes}
    number = add_value(editor, scene, "float", {"value": 2.0}, [-300.0, 0.0])
    connect(editor, scene, number, Schematic(editor, scene).node("block")["id"])
    linked = Schematic(editor, scene).graph()
    open_window(editor, scene)
    editor.call("select_items", {"scene_name": scene, "ids": [block]})
    editor.wait_frames(3)
    editor.call("imgui_click", {"window": "Properties", "label": "Kit Piece"})
    editor.wait_frames(3)
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_window.png")})
    check("opening the window moves no node", {n["name"]: n["position"] for n in Schematic(editor, scene).nodes if n["name"] in starts} == starts)

    # The rows: a drag of the block's height, read while it is held. Rows are drawn in the order of the nodes: wall, block.
    editor.call("clear_undo_history")
    before = Schematic(editor, scene).values("block")["height"]
    x, y = item_center(editor, "height", 1)
    editor.call("mouse_drag", {"from": [x, y], "to": [x + 60.0, y], "frames": 10, "hold": True})
    editor.wait_idle()
    held = Schematic(editor, scene).values("block")["height"]
    bounds = next(p for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"] if p["id"] == block)["world_aabb"]
    shown = bounds["max"][1] - bounds["min"][1]
    check("mid-drag the piece, its mesh and its output have the dragged height, the record and the undo stack not",
          held > before + 0.05 and abs(shown - held) < 1e-3 and parameter(editor, scene, block, "height") == before and undo_depth(editor) == 0,
          f"start {before}, output {held}, mesh {shown}, record {parameter(editor, scene, block, 'height')}, undo {undo_depth(editor)}")
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_mid_drag.png")})
    editor.call("mouse_release", {})
    editor.wait_idle()
    check("the release records one undo entry with the last step's height", undo_depth(editor) == 1 and abs(parameter(editor, scene, block, "height") - held) < 1e-6,
          f"undo {undo_depth(editor)}, record {parameter(editor, scene, block, 'height')}, held {held}")
    step(editor, "undo")
    check("one undo gives the height back", parameter(editor, scene, block, "height") == before and Schematic(editor, scene).values("block")["height"] == before)
    depth = undo_depth(editor)
    x, y = item_center(editor, "height", 1)
    editor.call("mouse_click", {"x": x, "y": y, "modifiers": ["ctrl"]})
    editor.call("key_press", {"key": "a", "modifiers": ["ctrl"]})
    editor.call("type_text", {"text": "5"})
    editor.call("key_press", {"key": "escape"})
    editor.wait_idle()
    check("Escape in a typed height changes nothing", undo_depth(editor) == depth and Schematic(editor, scene).values("block")["height"] == before)
    x, y = item_center(editor, "height", 1, "Schematic")
    properties = item_center(editor, "height", 0, "Properties")
    editor.call("mouse_drag", {"from": list(properties), "to": [properties[0] + 40.0, properties[1]], "frames": 5, "hold": True})
    editor.wait_idle()
    check("a drag of the Properties row shows in the schematic", Schematic(editor, scene).values("block")["height"] != before)
    editor.call("mouse_release", {})
    editor.wait_idle()
    step(editor, "undo")

    # Selection, both ways.
    editor.call("select_items", {"scene_name": scene, "ids": [wall]})
    canvas, selected = selected_names(editor, scene)
    check("a scene selection selects its piece node", canvas == ["wall"] and selected == ["wall"], f"canvas {canvas}, scene {selected}")
    x, y = item_center(editor, "height", 1)
    editor.call("mouse_click", {"x": x, "y": y - 80.0})  # above the first row: the shape line or the title
    canvas, selected = selected_names(editor, scene)
    check("a click on a piece node selects its scene node alone", canvas == ["block"] and selected == ["block"], f"canvas {canvas}, scene {selected}")
    nodes = {node["name"]: node["id"] for node in Schematic(editor, scene).nodes}
    editor.call("schematic_select_nodes", {"scene_name": scene, "node_ids": [number]})
    canvas, selected = selected_names(editor, scene)
    check("a value node is selected on the canvas alone", canvas == ["Float"] and selected == [], f"canvas {canvas}, scene {selected}")
    changes = undo_depth(editor)

    # Delete: the key, with the canvas in focus.
    editor.call("schematic_select_nodes", {"scene_name": scene, "node_ids": [number, nodes["wall"], nodes["block"]]})
    editor.wait_frames(2)
    editor.call("key_press", {"key": "delete"})
    editor.wait_idle()
    after = Schematic(editor, scene)
    pieces = sorted(p["name"] for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"])
    check("Delete removes the value node and hides the pieces, as one entry", not after.nodes and pieces == ["block", "wall"] and undo_depth(editor) == changes + 1,
          f"nodes {len(after.nodes)}, pieces {pieces}, undo {undo_depth(editor) - changes}")
    step(editor, "undo")
    check("its undo brings nodes, places and links back", Schematic(editor, scene).graph() == linked)
    step(editor, "redo")
    check("the redo hides them again", not Schematic(editor, scene).nodes)
    editor.call("imgui_click", {"window": "Schematic", "label": "Show All Kit Pieces"})
    editor.wait_idle()
    check_names(editor, scene, "Show All Kit Pieces shows both", ["block", "wall"])
    step(editor, "undo", {"count": 2})
    check("and is one undo entry", Schematic(editor, scene).graph() == linked)

    # The clipboard takes value nodes and the links among them.
    math_node = add_value(editor, scene, "math", {}, [-300.0, 200.0])
    connect(editor, scene, number, math_node)
    wait_until(editor, "the new node is on the canvas", lambda: Schematic(editor, scene).reply["window"] is not None)
    editor.wait_frames(2)
    base = Schematic(editor, scene).graph()
    depth = undo_depth(editor)
    everything = {"scene_name": scene, "node_ids": [number, math_node, nodes["wall"], nodes["block"]]}
    editor.call("schematic_select_nodes", everything)
    step(editor, "schematic_clipboard", {"scene_name": scene, "action": "duplicate"})
    duplicated = Schematic(editor, scene)
    check("duplicate takes the two value nodes and their link", len(duplicated.nodes) == 6 and len(duplicated.links) == 3 and undo_depth(editor) == depth + 1,
          f"{len(duplicated.nodes)} nodes, {len(duplicated.links)} links")
    step(editor, "undo")
    editor.call("schematic_select_nodes", everything)
    step(editor, "schematic_clipboard", {"scene_name": scene, "action": "cut"})
    cut = Schematic(editor, scene)
    check("cut takes the value nodes and leaves the pieces shown", cut.names() == ["block", "wall"] and len(cut.nodes) == 2)
    canvas, selected = selected_names(editor, scene)
    check("and selected", canvas == ["block", "wall"] and selected == ["block", "wall"], f"canvas {canvas}, scene {selected}")
    step(editor, "schematic_clipboard", {"scene_name": scene, "action": "paste", "position": [0.0, 500.0]})
    pasted = Schematic(editor, scene)
    check("paste makes both and the link among them", len(pasted.nodes) == 4 and len(pasted.links) == 1)
    step(editor, "undo", {"count": 2})
    check("the undo of paste and cut", Schematic(editor, scene).graph() == base)

    # The automatic layout is the user's command and one entry.
    depth = undo_depth(editor)
    editor.call("imgui_click", {"window": "Schematic", "label": "Automatic Layout"})
    wait_until(editor, "the layout is applied", lambda: not Schematic(editor, scene).reply["window"]["layout_pending"])
    editor.wait_idle()
    check("Automatic Layout moves the nodes as one entry", Schematic(editor, scene).graph() != base and undo_depth(editor) == depth + 1, f"undo {undo_depth(editor) - depth}")
    step(editor, "undo")
    check("its undo gives the places back", Schematic(editor, scene).graph() == base)

    # A dormant node draws; Show in Schematic shows and selects a cube.
    step(editor, "delete_nodes", {"scene_name": scene, "ids": [wall]})
    editor.wait_frames(3)
    check_names(editor, scene, "a removed piece draws dormant", ["wall"], "absent")
    step(editor, "undo")
    step(editor, "create_shape", {"scene_name": scene, "shape": "box", "name": "cube", "position": [50.0, 5.0, 50.0]})
    cube = next(n["id"] for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if n["name"] == "cube")
    depth = undo_depth(editor)
    open_window(editor, scene, scene_node_id=cube)
    canvas, selected = selected_names(editor, scene)
    check("Show in Schematic shows the cube, selected, as one entry", canvas == ["cube"] and selected == ["cube"] and undo_depth(editor) == depth + 1, f"canvas {canvas}, scene {selected}")
    labels = [item.get("display_label") for item in editor.call("get_imgui_items", {"window": "Schematic", "limit": 1000})["items"]]
    check("the view went to it: the rows of the pieces are out of view", "height" not in labels, str(labels[:40]))
    step(editor, "undo")
    open_window(editor, scene, scene_node_id=block)

    # A play.
    step(editor, "physics_play", {"scene_name": scene})
    editor.wait_frames(2)
    playing = Schematic(editor, scene).graph()
    x, y = item_center(editor, "height", 1)
    editor.call("mouse_drag", {"from": [x, y], "to": [x + 60.0, y], "frames": 5})
    editor.call("key_press", {"key": "delete"})
    editor.wait_frames(5)
    check("while a scene plays neither a row drag nor Delete changes anything", Schematic(editor, scene).graph() == playing)
    text = refused(editor, "schematic_delete_selected", {"scene_name": scene})
    check("and the tool is refused", "play" in text.lower(), text)
    step(editor, "physics_stop", {"scene_name": scene, "result": "revert"})

    # The window follows the active scene.
    open_window(editor, first_scene)
    check("the window shows the scene made active", "window" not in editor.call("get_schematic", {"scene_name": scene, "include_nodes": False}))
    open_window(editor, scene)
    editor.close(scene)
    editor.wait_frames(3)
    check("a closed scene leaves the window to another", "window" in editor.call("get_schematic", {"scene_name": editor.scene_names()[0], "include_nodes": False}))


def check_canvas(editor, _work, count):
    """Frame times of the window over count pieces: the main loop's ticks, headless and without vsync."""
    scene = create_scene(editor)
    side = int(count ** 0.5) + 1
    pieces = [("basic.block", f"piece {i}", [3.0 * (i % side), 0.0, 3.0 * (i // side)], {}) for i in range(count)]
    for first in range(0, count, 500):
        place(editor, scene, *pieces[first:first + 500])

    def frame_ms(label):
        editor.wait_frames(10)
        latest = editor.call("get_frame_ticks", {"max_count": 1})["latest_tick"]
        editor.wait_frames(120)
        ticks = sorted(tick[2] for tick in editor.call("get_frame_ticks", {"after_tick": latest})["ticks"])
        print(f"MEASURE: {count} pieces, {label}: median frame {ticks[len(ticks) // 2]:.2f} ms", flush=True)

    layout = [{"window": "$primary_viewport"}]
    editor.call("set_window_layout", {"placements": layout})
    frame_ms("no Schematic window")
    editor.call("set_window_layout", {"placements": layout + [{"window": "Schematic", "target": "$primary_viewport", "direction": "left", "fraction": 0.7}]})
    latest = editor.call("get_frame_ticks", {"max_count": 1})["latest_tick"]
    open_window(editor, scene)
    ticks = [tick[2] for tick in editor.call("get_frame_ticks", {"after_tick": latest})["ticks"]]
    print(f"MEASURE: {count} pieces, the longest frame of the opening: {max(ticks):.0f} ms")
    frame_ms("the whole graph in view")
    first_piece = editor.call("level_get_pieces", {"scene_name": scene})["pieces"][0]["id"]
    open_window(editor, scene, scene_node_id=first_piece)
    editor.call("schematic_set_view", {"scene_name": scene, "zoom": 1.0})
    frame_ms("at zoom 1, nearly all out of view")
    items = [i for i in editor.call("get_imgui_items", {"window": "Schematic", "limit": 1000})["items"] if i.get("display_label") == "height"]
    check("few nodes are in view", 0 < len(items) < 60, str(len(items)))
    editor.close(scene)


GROUPS = {"nodes": check_nodes, "edits": check_edits, "inline-edit": check_inline_edit, "links": check_links, "live": check_live, "roundtrip": check_roundtrip, "usd": check_usd}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--pieces", type=int, default=3000, help="the pieces of the scale and canvas groups")
    for name in (*GROUPS, "scale", "canvas"):
        parser.add_argument(f"--only-{name}", action="store_true", help=f"run the {name} group alone")
    verify_jobs.add_arguments(parser)
    args = parser.parse_args()
    if verify_jobs.is_parent(args):
        return verify_jobs.run_jobs(args, "schematic")
    verify_jobs.enter_working_directory(args, pav)

    work = tempfile.mkdtemp(prefix="schematic_verify_")
    chosen = [name for name in GROUPS if getattr(args, "only_" + name.replace("-", "_"))]
    groups = [(name, GROUPS[name], work) for name in (chosen or ([] if (args.only_scale or args.only_canvas) else GROUPS))]
    if args.only_scale:
        groups.append(("scale", check_scale, work, args.pieces))
    if args.only_canvas:
        groups.append(("canvas", check_canvas, work, args.pieces))
    start = time.monotonic()
    try:
        editor = pav.Editor(args.editor)

        def run_group(name, function, *arguments):
            print(f"group {name}", flush=True)
            function(editor, *arguments)

        verify_jobs.run_groups("schematic", verify_jobs.select_groups(args, groups), run_group, pav.REPO_ROOT)
    except Exception as error:  # noqa: BLE001 - a failed step is a failed check
        check("run completed without an error", False, f"{type(error).__name__}: {error}")
    finally:
        for launched in pav.LAUNCHED:
            launched.stop()
        shutil.rmtree(work, ignore_errors=True)
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed, {len(failed)} failed in {time.monotonic() - start:.0f} s")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

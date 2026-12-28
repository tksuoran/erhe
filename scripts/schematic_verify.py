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
  piece-links  links from piece to piece: chains, cycles, drags of the driving piece
  priority   everything that writes a driven parameter: tools, rows, seed, flow, wall fit, Paste, Replace, copies, layouts,
             a load; the driven row in three windows; writes logs/schematic_driven_row.png
  unread     the driving checks with the window closed and nothing that reads the schematic between the steps
  connections  connector joins and surface attachments as links: undo, cycles, dormant ones, stubs, a drag held, nodes out
             of view, a load; writes logs/schematic_connections.png, _unfolded.png and logs/schematic_twenty_walls.png
  connect-edit  connections made by a drag between connector pins and removed by the pin menu and Delete: which piece moves,
             refusals at the drag, one entry each; writes logs/schematic_connect_drag.png and others
  cut        one mouse stroke through several links in the schematic, geometry graph and texture graph windows: one entry each
  pin-kinds  the pin kinds the canvas hides, with their links and nodes: schematic_set_view, and the Pins... popup by mouse in the
             windows of the schematic, geometry graph, texture graph and render graph
  handles    the handle nodes: palette, anchor, link, a pointer drag that the wall follows, what ends and refuses one, frames,
             copies, save and load; writes logs/schematic_handle_hover.png, _drag.png and _views.png
  handle-angle  the angle handle: turns, limits, the wrap, snap, edge on, mirrored; writes logs/schematic_handle_angle_drag.png
  handle-point  the point handle: planes, arms, snap, its components on a wall; writes logs/schematic_handle_point_drag.png
  roundtrip  save and load of the graph, and what a save leaves out
  usd        save and load as USD, Schematic.shown included (skipped by an editor built without USD)
  scale      not in the full run: the times of a scene of --pieces pieces, with and without a schematic that follows it
  connection-scale  not in the full run: --pieces connected walls: load, one change, frame times
  handle-scale  not in the full run: the frame times of a view with --pieces handles
  canvas     not in the full run: the frame times of the Schematic window over --pieces pieces

Usage: python3 scripts/schematic_verify.py [--editor PATH] [--only-<group>] [--jobs N] [--cwd DIR]
Exit code 0 = pass.
"""

import argparse
import json
import math
import os
import re
import shutil
import sys
import tempfile
import time
import traceback

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
from erhe_mcp import IMGUI_CTRL, skip  # noqa: E402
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
        named = [node for node in self.nodes if node["name"] == name]
        found = [node for node in named if node.get("state") != "absent"] or named  # an undone copy stays dormant beside the next one
        return found[0] if len(found) == 1 else None

    def values(self, name):
        node = self.node(name)
        return {pin["name"]: payload.get("value") for pin, payload in zip(node["outputs"], node["output_payloads"])}

    def graph(self, nodes=None):
        """What a save keeps, without the ids of the session."""
        nodes = self.nodes if nodes is None else nodes
        index = {node["id"]: i for i, node in enumerate(nodes)}
        key = [(node["type"], node["name"], str(node.get("position"))) for node in nodes]
        return {
            "nodes": sorted((k, str(node["parameters"]), str(node["output_payloads"])) for k, node in zip(key, nodes)),
            "links": sorted((key[index[link["source_node_id"]]], link["source_slot"], key[index[link["sink_node_id"]]], link["sink_slot"]) for link in self.links
                            if (link["source_node_id"] in index) and (link["sink_node_id"] in index)),
        }

    def present(self):
        """The graph without the dormant nodes: the undo of a new piece leaves its node dormant."""
        return self.graph([node for node in self.nodes if node.get("state") != "absent"])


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
    return pieces, schematic.present(), sorted(link.get("refusal", "") for link in schematic.links)


def state_difference(before, after):
    pieces = [f"{name}: {before[0].get(name)} -> {after[0].get(name)}" for name in sorted(before[0].keys() | after[0].keys()) if before[0].get(name) != after[0].get(name)]
    return "; ".join(pieces + [f"{b} -> {a}" for b, a in zip(before[1:], after[1:]) if a != b])


def entry(editor, scene, label, tool, arguments):
    """One edit that is one undo entry, whose undo and redo give the states before and after; returns the state after."""
    before, depth = level_state(editor, scene), undo_depth(editor)
    step(editor, tool, arguments)
    after = level_state(editor, scene)
    check(f"{label} is one undo entry", undo_depth(editor) == depth + 1, f"{undo_depth(editor) - depth}")
    step(editor, "undo")
    undone = level_state(editor, scene)
    check(f"its undo gives everything back", undone == before, state_difference(before, undone))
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
        skip("usd", "this editor is built without USD (ERHE_USD_LIBRARY=none)")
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
            node["parameters"].pop("anchor", None)
        return schematic.graph()

    uids = {p["name"]: p["uid"] for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"]}
    add_value(editor, scene, "handle_distance", {"anchor": uids["untouched"], "value": 1.5, "axis": [1.0, 0.0, 0.0]}, [-600.0, 300.0])
    add_value(editor, scene, "handle_distance", {"value": 0.5}, [-600.0, 600.0])
    add_value(editor, scene, "handle_angle", {"anchor": uids["moved"], "value": 45.0, "max": 720.0}, [-600.0, 900.0])
    add_value(editor, scene, "handle_point", {"anchor": uids["moved"], "value": [1.0, 2.0, 3.0], "plane": "xy", "snap_to": "module"}, [-600.0, 1200.0])
    placed = lambda name: sorted((h["type"], str(h["value"]), h["anchor_name"], h["position"], h["problem"]) for h in editor.call("schematic_get_handles", {"scene_name": name})["handles"])
    placed_before = placed(scene)
    before = state(scene)
    path = os.path.join(work, "schematic.usda")
    editor.save(scene, path)
    with open(path, encoding="utf-8") as file:
        text = file.read()
    check("the USD file has the schematic", "erhe_schematic" in text)
    named = sorted(re.findall(r'string inputs:node = "([^"]*)"', text))
    check("it holds the linked and the moved piece by their prim paths and no other", [n.rsplit("/", 1)[-1] for n in named] == ["linked", "moved"] and all("/" in n for n in named), str(named))
    anchors = re.findall(r'string inputs:anchor = "([^"]*)"', text)
    check("it holds the anchor of a handle node by its prim path", sorted(a.rsplit("/", 1)[-1] for a in anchors if a) == ["moved", "moved", "untouched"] and uids["untouched"] not in text, str(anchors))
    step(editor, "delete_nodes", {"scene_name": scene, "ids": [Schematic(editor, scene).node("untouched")["scene_node_id"]]})
    lost_path = os.path.join(work, "schematic_lost.usda")
    editor.save(scene, lost_path)
    editor.close(scene)
    lost = load(editor, lost_path)
    found = [h for h in editor.call("schematic_get_handles", {"scene_name": lost})["handles"] if h["value"] == 1.5]
    check("a handle saved without its anchor loads as one whose anchor is not in the scene", len(found) == 1 and "not in the scene" in (found[0]["problem"] or ""), str(found))
    editor.close(lost)
    loaded = load(editor, path)
    check("the handles loaded from USD are at their anchors", placed(loaded) == placed_before and sorted(str(p[2]) for p in placed_before) == ["None", "moved", "moved", "untouched"], f"{placed(loaded)}, {placed_before}")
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
    editor.call("mouse_click", {"x": x, "y": y, "modifiers": IMGUI_CTRL})
    editor.call("key_press", {"key": "a", "modifiers": IMGUI_CTRL})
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
    x, y = item_center(editor, "width")
    editor.call("mouse_click", {"x": x, "y": y - 40.0})  # above the first row: the shape line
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

    # A link into each piece: the first piece of a row drives the others of it.
    nodes = [node for node in Schematic(editor, scene).nodes if node["type"] == "schematic_piece"]
    nodes.sort(key=lambda node: (node["position"][1], node["position"][0]))
    slot = slot_of(nodes[0], "height")
    calls = [{"tool": "schematic_connect", "arguments": {"scene_name": scene, "source_node_id": nodes[i - i % side]["id"], "source_slot": slot, "sink_node_id": node["id"], "sink_slot": slot}}
             for i, node in enumerate(nodes) if i % side != 0]
    for first in range(0, len(calls), 500):
        step(editor, "batch", {"calls": calls[first:first + 500]})
    link_count = len(Schematic(editor, scene).links)
    check("nearly every piece has a link", link_count == len(calls), f"{link_count} of {len(calls)}")
    frame_ms(f"{link_count} links, at zoom 1, nearly all out of view")
    editor.call("schematic_set_view", {"scene_name": scene, "zoom": 0.05})
    frame_ms(f"{link_count} links, zoomed out")
    editor.close(scene)


def frame_median(editor, frames=240):
    """The median main loop tick over the frames, in ms."""
    editor.wait_frames(10)
    latest = editor.call("get_frame_ticks", {"max_count": 1})["latest_tick"]
    editor.wait_frames(frames)
    ticks = sorted(tick[2] for tick in editor.call("get_frame_ticks", {"after_tick": latest})["ticks"])
    return ticks[len(ticks) // 2]


def check_handle_scale(editor, _work, count):
    """Frame times of a view that shows count handles, for each kind of handle."""
    import curve_verify as cv  # noqa: E402 - frames the camera from the viewport's real size
    side = 10
    place_of = lambda i: [0.5 * (i % side) - 2.25, 0.0, 0.5 * (i // side) - 2.25]
    kinds = {
        "handle_distance": lambda i: {"origin": place_of(i)},
        "handle_angle":    lambda i: {"origin": place_of(i), "value": 90.0},
        "handle_angle, three turns": lambda i: {"origin": place_of(i), "value": 1080.0, "max": 1080.0},
        "handle_point":    lambda i: {"value": place_of(i)},
    }
    for kind, parameters in kinds.items():
        scene = create_scene(editor)
        place(editor, scene, ("architecture.wall", "wall", [0.0, 0.0, 0.0], {}))
        uid = editor.call("level_get_pieces", {"scene_name": scene})["pieces"][0]["uid"]
        step(editor, "batch", {"calls": [{"tool": "schematic_add_node", "arguments": {"scene_name": scene, "type": kind.split(",")[0]}} for _ in range(count)]})
        listed = editor.call("schematic_get_handles", {"scene_name": scene})["handles"]
        step(editor, "batch", {"calls": [{"tool": "schematic_set_parameter", "arguments": {"scene_name": scene, "node_id": h["node_id"], "parameters": {
            "anchor": uid, **parameters(i)}}} for i, h in enumerate(listed)]})
        view = cv.frame_camera(editor, scene, [6.0, 6.0, 8.0], [0.0, 0.5, 0.0], [[x, y, z] for x in (-2.5, 2.5) for y in (0.0, 1.0) for z in (-2.5, 2.5)])
        listed = editor.call("schematic_get_handles", {"scene_name": scene, "viewport": view["title"]})["handles"]
        check(f"the view shows {count} of {kind}", len(listed) == count and all(h["shown"] for h in listed), f"{sum(h['shown'] for h in listed)}")
        editor.call("mouse_wheel", {"x": view["x"] + 0.5 * view["width"], "y": view["y"] + 0.9 * view["height"], "dy": 0.0})
        times = {False: [], True: []}
        for show in (False, True) * 3:
            editor.call("level_set_piece_handle_visualization", {"show": show, "viewport": view["title"]})
            times[show].append(frame_median(editor))
        print(f"MEASURE: {count} of {kind}, median frame ms with them {[round(t, 2) for t in times[True]]}, without {[round(t, 2) for t in times[False]]}")
        editor.close(scene)


def wire(editor, scene, source, out_pin, sink, in_pin, tool="schematic_connect"):
    """A link from a parameter of one piece to a parameter of another."""
    schematic = Schematic(editor, scene)
    source, sink = schematic.node(source), schematic.node(sink)
    return step(editor, tool, {"scene_name": scene, "source_node_id": source["id"], "source_slot": slot_of(source, out_pin), "sink_node_id": sink["id"], "sink_slot": slot_of(sink, in_pin)})


def flow_of(editor):
    """The flow report of the last recorded entry."""
    reply = editor.call("level_get_flow_report", {})
    return (reply["flow"] or {}) if reply["latest"] else {}


def check_piece_links(editor, work):
    images = os.path.join(pav.REPO_ROOT, "logs")
    first_scene = editor.scene_names()[0]
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)
    title = next(v for v in editor.call("get_viewports")["viewports"] if v["scene"] == scene)["title"]
    ids = dict(zip(("source", "a", "b", "top", "other"), place(
        editor, scene, ("architecture.wall", "source", [0.0, 0.0, 0.0], {}), ("architecture.wall", "a", [0.0, 0.0, 4.0], {}), ("architecture.wall", "b", [0.0, 0.0, 8.0], {}),
        ("basic.block", "top", [0.0, 3.0, 8.0], {}), ("basic.block", "other", [9.0, 0.0, 0.0], {}))))
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": ids["top"], "connector": "base", "to_piece_id": ids["b"], "to_connector": "top"})
    # SV3: source.height -> a.height -> b.height, and on b stands a piece.
    wire(editor, scene, "source", "height", "a", "height")
    wire(editor, scene, "a", "height", "b", "height")
    def shown_height(name):
        bounds = level_state(editor, scene)[0][name][2]
        return round(bounds["max"][1] - bounds["min"][1], 5)

    def shown():
        """shown_state() without what the edited piece has only after the release: its record and its body."""
        state = shown_state(editor, scene)
        for piece in state["pieces"]:
            if piece["name"] == "source":
                for key in ("parameters_text", "mesh_key", "physics"):
                    del piece[key]
        return state

    heights = lambda: [shown_height(n) for n in ("source", "a", "b")]
    top_base = lambda: level_state(editor, scene)[0]["top"][2]["min"][1]
    in_step = lambda: len(set(heights())) == 1 and abs(top_base() - heights()[0]) < 1e-3

    # Every writer of the source reaches both in its entry.
    entry(editor, scene, "an edit of the source", "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["source"], "parameters": {"height": 4.0}})
    check("the chain has the source's height, and the piece on its end follows", heights() == [4.0] * 3 and in_step(), f"{heights()}, {top_base()}")
    record = next(p for p in editor.call("get_item_properties", {"item_id": ids["source"]})["properties"] if p["name"].endswith("Kit_piece.parameters"))["value"]
    entry(editor, scene, "a raw record of the source", "set_item_property", {"item_id": ids["source"], "property": "Kit_piece.parameters", "value": record.replace("0x1p+2", "0x1.4p+2")})
    check("the chain has it", heights() == [5.0] * 3 and in_step(), str(heights()))
    entry(editor, scene, "a Replace of the source", "level_replace_pieces", {"scene_name": scene, "node_ids": [ids["source"]], "shape": "basic.block"})
    check("the chain has the replaced piece's height", in_step(), str(heights()))
    step(editor, "undo", {"count": 3})
    start = shown_state(editor, scene)

    # A piece handle drag of the source, read while it is held.
    def handle_drag(name, node="source", **arguments):
        index = next(i for i, h in enumerate(editor.call("level_get_piece_handles", {"scene_name": scene, "node_id": ids[node]})["handles"]) if h["parameter"] == name)
        editor.call("level_drag_piece_handle", {"scene_name": scene, "node_id": ids[node], "index": index, "release": False, **arguments})
        editor.wait_idle()

    def handle(action, **arguments):
        editor.call("level_drag_piece_handle", {"scene_name": scene, "node_id": ids["source"], "action": action, **arguments})
        editor.wait_idle()

    def drag_checks(label, begin, move, end, cancel):
        editor.call("clear_undo_history")
        seen = []
        begin()
        for amount in (None, 0, 1):
            if amount is not None:
                move(amount)
            seen.append((heights()[0], in_step()))
        held = shown()
        depth = undo_depth(editor)
        editor.call("capture_screenshot", {"path": os.path.join(images, f"schematic_{label.replace(' ', '_')}.png")})
        end()
        released = shown_state(editor, scene)
        check(f"{label}: at every step the chain and the piece on it have the source's height", all(ok for _, ok in seen) and len({h for h, _ in seen}) == 3 and seen[-1][0] != 3.0, str(seen))
        check(f"{label}: the release shows the same, in one entry", held == shown() and (depth, undo_depth(editor)) == (0, 1), f"{depth}, {undo_depth(editor)}: {difference(held, shown())}")
        step(editor, "undo")
        check(f"{label}: one undo gives the start back", shown_state(editor, scene) == start, difference(start, shown_state(editor, scene)))
        step(editor, "redo")
        check(f"{label}: and its redo the release", shown_state(editor, scene) == released, difference(released, shown_state(editor, scene)))
        step(editor, "undo")
        depth = undo_depth(editor)
        begin()
        moved = heights()[2] != 3.0
        cancel()
        check(f"{label}: Escape gives the start back and records nothing", moved and shown_state(editor, scene) == start and undo_depth(editor) == depth, difference(start, shown_state(editor, scene)))

    drag_checks("handle drag", lambda: handle_drag("height", offset=0.5), lambda i: handle("move", offset=(1.0, 0.75)[i]), lambda: handle("release"), lambda: handle("cancel"))

    # The rows: the source's in Properties and on the canvas.
    editor.call("set_window_layout", {"placements": [
        {"window": title}, {"window": "Schematic", "target": title, "direction": "left", "fraction": 0.6},
        {"window": "Properties", "target": title, "direction": "down", "fraction": 0.6}]})
    open_window(editor, scene)
    editor.call("select_items", {"scene_name": scene, "ids": [ids["source"]]})
    editor.wait_frames(3)
    if "height" not in [item["shown"] for item in window_items(editor, "Properties")]:  # an earlier group may have opened it
        editor.call("imgui_click", {"window": "Properties", "label": "Kit Piece"})
        editor.wait_frames(3)
    canvas_rows = [n["name"] for n in Schematic(editor, scene).nodes if n["type"] == "schematic_piece" and "height" in [p["name"] for p in n["inputs"]]]
    for label, window, index in (("Properties row drag", "Properties", 0), ("canvas row drag", "Schematic", canvas_rows.index("source"))):
        place_of = item_center(editor, "height", index, window)

        def move(i, place_of=place_of):
            editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": place_of[0] + (90.0, 40.0)[i], "y": place_of[1]}]})
            editor.wait_idle()

        def escape():
            editor.call("key_press", {"key": "escape"})
            release(editor)

        drag_checks(label, lambda: drag(editor, "height", 60.0, index, window), move, lambda: release(editor), escape)
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})

    # A value a driven piece refuses, through 4 - height: it keeps the last accepted step, and the release records that.
    rest = add_value(editor, scene, "math", {"operation": 1, "a": 4.0}, [-300.0, 400.0])
    source = Schematic(editor, scene).node("source")
    step(editor, "schematic_connect", {"scene_name": scene, "source_node_id": source["id"], "source_slot": slot_of(source, "height"), "sink_node_id": rest, "sink_slot": 1})
    drive(editor, scene, rest, "other", "height")
    before = shown_state(editor, scene)
    handle_drag("height", offset=0.5)
    accepted = shown_height("other")
    handle("move", offset=3.0)
    held = shown()
    kept = shown_height("other")
    handle("cancel")
    check("a refused value leaves the last accepted one at a step", accepted == kept == 0.5 and sum(bool(r) for r in held["refusals"]) == 1, f"{accepted}, {kept}, {held['refusals']}")
    check("and a cancelled drag nothing", shown_state(editor, scene) == before, difference(before, shown_state(editor, scene)))
    entry(editor, scene, "an edit to the refused height", "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["source"], "parameters": {"height": 6.0}})
    check("after which an entry leaves the value from before it", shown_height("other") == 1.0, str(shown_height("other")))
    step(editor, "undo")
    handle_drag("height", offset=0.5)
    handle("move", offset=3.0)
    handle("release")
    check("the release of the drag records what it showed", held == shown(), difference(held, shown()))
    step(editor, "undo")
    drive(editor, scene, rest, "other", "height", "schematic_disconnect")

    # A link beats every supply: b is joined to a wall that supplies another height.
    far_wall, = place(editor, scene, ("architecture.wall", "joined", [4.0, 0.0, 8.0], {"height": 3.0}))
    connection = {"scene_name": scene, "node_id": far_wall, "connector": "start", "to_piece_id": ids["b"], "to_connector": "end"}
    step(editor, "level_connect_pieces", connection)
    height_of = lambda name: level_state(editor, scene)[0][name][1]["height"]
    entry(editor, scene, "an edit of a wall joined to a driven one", "level_set_piece_parameters", {"scene_name": scene, "node_id": far_wall, "parameters": {"height": 6.0}})
    flow = flow_of(editor)
    skipped = [s for s in flow.get("not_taken", []) if s["piece"]["name"] == "b" and s["reason"] == "driven"]
    taken = [t["piece"]["name"] for t in flow.get("taken", [])]
    check("the driven wall keeps its link's height and the flow report says so", height_of("b") == height_of("source") and "b" not in taken and skipped and not flow.get("limit_reached"),
          f"b {height_of('b')}, source {height_of('source')}, joined {height_of('joined')}: {str(flow)[:600]}")
    entry(editor, scene, "an edit of the source of a joined wall", "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["source"], "parameters": {"height": 3.5}})
    check("the driven wall supplies its value to its neighbour", height_of("b") == 3.5 and height_of("joined") == 3.5, f"{height_of('b')}, {height_of('joined')}")
    # The flow changes a source: joined.height -> other.height.
    wire(editor, scene, "joined", "height", "other", "height")
    entry(editor, scene, "an edit whose flow reaches a source", "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["source"], "parameters": {"height": 4.5}})
    check("what the flowed piece drives follows in it", height_of("other") == 4.5, str(height_of("other")))
    handle_drag("height", offset=0.5)
    held = shown()
    follows = shown_height("other") == shown_height("joined") == shown_height("source") != 4.5
    handle("release")
    check("and at a step of a drag, as the release records it", follows and held == shown(), difference(held, shown()))
    step(editor, "undo")

    # A transform drag: the wall fit changes a length that drives.
    step(editor, "delete_nodes", {"scene_name": scene, "ids": [far_wall]})
    corner = place(editor, scene, ("architecture.wall", "w1", [20.0, 0.0, 0.0], {"length": 4.0}), ("architecture.wall", "w2", [24.0, 0.0, 0.0], {"length": 4.0}))
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": corner[1], "connector": "start", "to_piece_id": corner[0], "to_connector": "end"})
    wire(editor, scene, "w2", "length", "other", "width")
    before = shown_state(editor, scene)
    editor.call("select_items", {"scene_name": scene, "ids": [corner[0]]})
    drag_to = {"translation": [0.0, 0.0, 1.5], "frames": 3, "release": False}
    editor.call("drag_selection", drag_to)
    editor.wait_idle()
    held = shown_state(editor, scene)
    state = level_state(editor, scene)[0]
    lengths = state["w2"][1]["length"], state["other"][1]["width"]
    editor.call("drag_selection", {"action": "release"})
    editor.wait_idle()
    check("a transform drag that fits a wall shows what its length drives", lengths[0] == lengths[1] != 4.0, str(lengths))
    check("and the release records it", held == shown_state(editor, scene), difference(held, shown_state(editor, scene)))
    step(editor, "undo")
    check("the undo gives both back", shown_state(editor, scene) == before, difference(before, shown_state(editor, scene)))
    editor.call("drag_selection", drag_to)
    editor.call("cancel_transform_drag", {})
    editor.wait_idle()
    check("and so does the cancel", shown_state(editor, scene) == before, difference(before, shown_state(editor, scene)))
    wire(editor, scene, "a", "length", "w2", "length")
    driven_length = level_state(editor, scene)[0]["w2"][1]["length"]
    entry(editor, scene, "a move of the neighbour of a wall of driven length", "transform_selection", {"translation": [0.0, 0.0, 1.5]})
    check("the wall does not fit: it keeps its link's length", level_state(editor, scene)[0]["w2"][1]["length"] == driven_length and not flow_of(editor).get("limit_reached"))

    # A drag of a floor's edge: the wall on the next edge takes its length, which drives.
    floor = step(editor, "level_create_layout", {"scene_name": scene, "name": "floor", "position": [50.0, 0.0, 0.0], "pattern": {"kind": "floor"}})["id"]
    on_floor, wide = place(editor, scene, ("architecture.wall", "on floor", [50.0, 0.0, -8.0], {}), ("basic.block", "wide", [60.0, 0.0, 0.0], {}))
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": on_floor, "connector": "base", "to_piece_id": floor, "to_connector": "edge_0"})
    wire(editor, scene, "on floor", "length", "wide", "width")
    before = shown_state(editor, scene)
    editor.call("select_items", {"scene_name": scene, "ids": [floor]})
    editor.call("level_select_segment_handle", {"scene_name": scene, "layout_id": floor, "index": 1})
    editor.wait_idle()
    edge = editor.call("level_get_segment_handles")["handles"][1]["position"]
    outward = [edge[0] + (1.0 if edge[0] > 51.0 else -1.0 if edge[0] < 49.0 else 0.0), edge[1], edge[2] + (1.0 if edge[2] > 1.0 else -1.0 if edge[2] < -1.0 else 0.0)]
    widths = lambda: (level_state(editor, scene)[0]["on floor"][1]["length"], level_state(editor, scene)[0]["wide"][1]["width"])
    start_widths = widths()
    step(editor, "transform_selection", {"translation": outward, "end_edit": False})
    held, held_widths = shown_state(editor, scene), widths()
    step(editor, "transform_selection", {"translation": outward, "end_edit": True})
    check("a held floor edge shows what the length of the wall on it drives", held_widths[0] == held_widths[1] != start_widths[0], f"{start_widths}, {held_widths}")
    check("and the release records it", held == shown_state(editor, scene), difference(held, shown_state(editor, scene)))
    step(editor, "undo")
    check("the undo gives the floor's pieces back", shown_state(editor, scene) == before, difference(before, shown_state(editor, scene)))
    editor.call("level_select_segment_handle", {"scene_name": scene, "layout_id": floor})

    # Cycles.
    texts = refused(editor, "schematic_connect", {"scene_name": scene, **cycle_link(editor, scene, "b", "a", "thickness")})
    check("a link that closes a cycle is refused and names the path", "a.height -> b.height, b.thickness -> a.thickness" in texts, texts)

    # What a link cannot reach, and what stays driven.
    before = level_state(editor, scene)
    foliage = {"scene_name": scene, "ids": [ids["b"]], "flags": ["foliage"]}
    step(editor, "set_item_flags", {**foliage, "enabled": True})  # no undo entry
    step(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["source"], "parameters": {"height": 2.5}})
    check("a driven piece made foliage hides and is still driven", height_of("b") == 2.5 and Schematic(editor, scene).node("b")["hidden"], str(height_of("b")))
    step(editor, "undo")
    step(editor, "set_item_flags", {**foliage, "enabled": False})
    check("without the flag, and with the undo, all is back", level_state(editor, scene) == before)
    layout = step(editor, "level_create_layout", {"scene_name": scene, "name": "layout", "position": [30.0, 0.0, 20.0], "items": [{"shape": "basic.block"}], "pattern": {"kind": "line", "count": 2}})
    layout_id = layout.get("id", layout.get("layout_id"))
    step(editor, "level_set_layout_lock", {"scene_name": scene, "layout_id": layout_id, "locked": False})
    step(editor, "reparent_item", {"scene_name": scene, "item_id": ids["other"], "parent_id": layout_id})
    step(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": corner[1], "parameters": {"thickness": 0.35}})
    step(editor, "schematic_disconnect", {"scene_name": scene, **cycle_link(editor, scene, "a", "w2", "length")})
    step(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": corner[1], "parameters": {"length": 5.0}})
    check("a driven child of an unlocked layout is still driven", level_state(editor, scene)[0]["other"][1]["width"] == 5.0, str(level_state(editor, scene)[0]["other"][1]))
    editor.close(scene)

    # Links and connections that drive each other: the limit ends it and is reported.
    scene = create_scene(editor)
    place_ids = place(editor, scene, ("architecture.wall", "p", [0.0, 0.0, 0.0], {"height": 2.0}), ("architecture.wall", "q", [4.0, 0.0, 0.0], {"height": 2.0}))
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": place_ids[1], "connector": "start", "to_piece_id": place_ids[0], "to_connector": "end"})
    math_node = add_value(editor, scene, "math", {"operation": 1, "a": 5.0}, [-300.0, 0.0])  # 5 - q.height
    q = Schematic(editor, scene).node("q")
    step(editor, "schematic_connect", {"scene_name": scene, "source_node_id": q["id"], "source_slot": slot_of(q, "height"), "sink_node_id": math_node, "sink_slot": 1})
    drive(editor, scene, math_node, "p", "height")
    flow = flow_of(editor)
    heights = {n: level_state(editor, scene)[0][n][1]["height"] for n in "pq"}
    check("links and connections that drive each other end at the limit, which the flow report has", flow.get("limit_reached") is True and [p["name"] for p in flow.get("pending", [])] == ["p"], f"{heights} {str(flow)[:500]}")
    depth, before = undo_depth(editor), level_state(editor, scene)
    step(editor, "undo")
    step(editor, "redo")
    check("and undo and redo give the same state", level_state(editor, scene) == before and undo_depth(editor) == depth)
    editor.close(scene)
    open_window(editor, first_scene)


def cycle_link(editor, scene, source, sink, pin):
    schematic = Schematic(editor, scene)
    source, sink = schematic.node(source), schematic.node(sink)
    return {"source_node_id": source["id"], "source_slot": slot_of(source, pin), "sink_node_id": sink["id"], "sink_slot": slot_of(sink, pin)}


def hover_viewport(editor, scene):
    viewport = next(v for v in editor.call("get_viewports")["viewports"] if v["scene"] == scene)
    editor.call("mouse_wheel", {"x": viewport["x"] + 0.5 * viewport["width"], "y": viewport["y"] + 0.5 * viewport["height"], "dy": 0.0})
    editor.wait_frames(5)


def check_priority(editor, work):
    """Who may write a driven parameter, and what happens (doc/editor/schematic_view.md "Links drive parameters")."""
    images = os.path.join(pav.REPO_ROOT, "logs")
    first_scene = editor.scene_names()[0]
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)
    title = next(v for v in editor.call("get_viewports")["viewports"] if v["scene"] == scene)["title"]
    ids = dict(zip(("source", "wall", "free", "rock"), place(
        editor, scene, ("basic.block", "source", [0.0, 0.0, 0.0], {"height": 2.0}), ("architecture.wall", "wall", [0.0, 0.0, 5.0], {}),
        ("architecture.wall", "free", [6.0, 0.0, 5.0], {}), ("nature.rock_spire", "rock", [0.0, 0.0, 12.0], {}))))
    wire(editor, scene, "source", "height", "wall", "height")
    number = add_value(editor, scene, "float", {"value": 0.5}, [-400.0, 300.0])
    drive(editor, scene, number, "wall", "thickness")
    level = lambda: {p["name"]: p for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"]}
    value = lambda name, pin="height": level()[name]["parameters"][pin]
    drivers = lambda name: level()[name]["drivers"]
    check("level_get_pieces names the drivers", drivers("wall") == {"height": "source.height", "thickness": "Float.value"} and drivers("free") == {} == drivers("source"), str(drivers("wall")))

    # MCP: a set is refused, a raw record is followed by the link's value; of several pieces the others take theirs.
    before, depth = level_state(editor, scene), undo_depth(editor)
    text = refused(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["wall"], "parameters": {"height": 7.0, "length": 6.0}})
    check("a set of a driven parameter is refused as a whole and names the driver", "driven by source.height" in text and level_state(editor, scene) == before and undo_depth(editor) == depth, text)
    entry(editor, scene, "a set of another parameter", "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["wall"], "parameters": {"length": 6.0}})
    raw = level()["free"]["parameters_text"].replace('"height":"0x1.8p+1"', '"height":"0x1.cp+2"')
    writes = [{"tool": "set_item_property", "arguments": {"item_id": ids[n], "property": "Kit_piece.parameters", "value": raw}} for n in ("wall", "free")]
    entry(editor, scene, "a raw record on a driven and a free wall", "batch", {"calls": writes})
    check("the driven wall keeps the links' values, the free one has the record's", (value("wall"), value("wall", "thickness"), value("free")) == (2.0, 0.5, 7.0) and value("wall", "length") == 4.0,
          f"{level()['wall']['parameters']}, {value('free')}")
    step(editor, "undo", {"count": 2})

    # The seed: a link ends "from seed", a new seed leaves the driven parameter, a driven seed is refused.
    rock = level()["rock"]["parameters"]
    check("the rock's height is from the seed", "height" in rock["derive"], str(rock["derive"]))
    node = Schematic(editor, scene).node("rock")
    source = Schematic(editor, scene).node("source")
    after = entry(editor, scene, "a link into a derived height", "schematic_connect", {"scene_name": scene, "source_node_id": source["id"], "source_slot": slot_of(source, "height"),
                                                                                    "sink_node_id": node["id"], "sink_slot": slot_of(node, "height")})
    check("the height is the link's and no longer from the seed", after[0]["rock"][1]["height"] == 2.0 and "height" not in after[0]["rock"][1]["derive"], str(after[0]["rock"][1]))
    text = refused(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["rock"], "parameters": {"derive": rock["derive"]}})
    check("a toggle back to the seed is refused", "driven by" in text, text)
    after = entry(editor, scene, "a new seed", "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["rock"], "parameters": {"seed": 4711}})
    check("the seed's other values change, the driven height stays", after[0]["rock"][1]["height"] == 2.0 and after[0]["rock"][1]["radius"] != rock["radius"], str(after[0]["rock"][1]))
    seed = add_value(editor, scene, "integer", {"value": 99}, [-400.0, 700.0])
    drive(editor, scene, seed, "rock", "seed")
    text = refused(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["rock"], "parameters": {"seed": 5}})
    check("a new seed is refused while the seed is driven, and what derives follows the link", "driven by Integer.value" in text and value("rock", "seed") == 99 and value("rock", "radius") != after[0]["rock"][1]["radius"], text)

    # Flow and wall fit.
    joined, = place(editor, scene, ("architecture.wall", "joined", [4.0, 0.0, 5.0], {}))
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": joined, "connector": "start", "to_piece_id": ids["wall"], "to_connector": "end"})
    entry(editor, scene, "an edit of the joined wall", "level_set_piece_parameters", {"scene_name": scene, "node_id": joined, "parameters": {"height": 6.0}})
    reasons = {(s["piece"]["name"], s["reason"]) for s in flow_of(editor).get("not_taken", [])}
    check("flow leaves the driven height alone and says so", value("wall") == 2.0 and ("wall", "driven") in reasons, str(reasons))
    wire(editor, scene, "source", "width", "wall", "length")
    length = value("wall", "length")
    editor.call("select_items", {"scene_name": scene, "ids": [joined]})
    entry(editor, scene, "a move of the joined wall", "transform_selection", {"translation": [0.0, 0.0, 2.0]})
    check("a wall of driven length does not fit", value("wall", "length") == length == 1.0, str(value("wall", "length")))
    step(editor, "delete_nodes", {"scene_name": scene, "ids": [joined]})
    drive(editor, scene, Schematic(editor, scene).node("source")["id"], "wall", "length", "schematic_disconnect")

    # The handles: none in the view for a driven parameter, the others stay.
    camera = editor.call("get_scene_cameras", {"scene_name": scene})["cameras"][0]
    step(editor, "set_node_transform", {"scene_name": scene, "node_id": camera.get("node_id", camera.get("id")), "translation": [3.0, 6.0, 20.0]})
    editor.call("set_window_layout", {"placements": [{"window": title}]})
    editor.call("level_set_piece_handle_visualization", {"show": True})
    editor.call("select_items", {"scene_name": scene, "ids": [ids["wall"]]})
    editor.wait_frames(5)
    shown = lambda: {h["parameter"]: (h["shown"], h.get("driver")) for h in editor.call("level_get_piece_handles", {"scene_name": scene, "viewport": title})["handles"]}
    handles = shown()
    check("the view shows no handle of a driven parameter and those of the others", handles.get("height") == (False, "source.height") and handles.get("length") == (True, None), str(handles))

    # Copies: a duplicate keeps the input links, copies of linked pieces are linked among themselves, none drives an original.
    links = lambda: sorted((n[l["source_node_id"]], l["source_slot"], n[l["sink_node_id"]], l["sink_slot"]) for s in [Schematic(editor, scene)] for n in [{x["id"]: x["name"] for x in s.nodes}] for l in s.links)
    start = links()
    entry(editor, scene, "a duplicate of a driven piece", "level_duplicate_group", {"scene_name": scene, "group_id": ids["wall"], "offset": [0.0, 0.0, 30.0]})
    check("it has the drivers of its original", drivers("wall Copy") == drivers("wall") and value("wall Copy") == 2.0, str(links()))
    entry(editor, scene, "an edit of the driver", "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["source"], "parameters": {"height": 3.5}})
    check("which drives both", value("wall") == value("wall Copy") == 3.5)
    step(editor, "undo", {"count": 2})
    check("the undos leave the links of before", links() == start, str(links()))

    def keys(label, key, expected_new):
        editor.call("select_items", {"scene_name": scene, "ids": [ids["source"], ids["wall"]]})
        editor.wait_frames(2)
        if key == "d":
            editor.call("key_press", {"key": "d", "modifiers": ["ctrl"]})
        else:
            editor.call("clipboard_copy_nodes", {"scene_name": scene, "node_ids": [ids["source"], ids["wall"]]})
            editor.call("clipboard_paste", {"scene_name": scene})
        editor.wait_idle()
        editor.wait_frames(3)
        names = lambda link: (link[0], link[2])
        new = sorted(names(l) for l in links() if l not in start)
        check(f"{label} of two linked pieces links the copies among themselves", new == expected_new, str(new))
        copy = level()["source Copy"]["id"]
        step(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": copy, "parameters": {"height": 5.0}})
        check(f"{label}: the copy of the source drives the copy of the wall alone", (value("wall"), value("wall Copy")) == (2.0, 5.0), f"{value('wall')}, {value('wall Copy')}")
        step(editor, "undo", {"count": 2})
        check(f"{label}: the undo takes copies and links away", links() == start and "wall Copy" not in level(), str(links()))
        step(editor, "redo")
        check(f"{label}: the redo brings them back", sorted(names(l) for l in links() if l not in start) == expected_new, str(links()))
        step(editor, "undo")

    both = [("Float", "wall Copy"), ("source Copy", "wall Copy")]
    keys("Ctrl+D", "d", both)
    keys("copy and paste", "v", both)
    step(editor, "set_item_property", {"item_id": ids["wall"], "property": SHOWN, "value": False})
    step(editor, "level_duplicate_group", {"scene_name": scene, "group_id": ids["wall"], "offset": [0.0, 0.0, 30.0]})
    check("the copy of a hidden driven piece is hidden and driven", drivers("wall Copy") == drivers("wall") and Schematic(editor, scene).node("wall Copy")["hidden"], str(drivers("wall Copy")))
    step(editor, "undo", {"count": 2})
    editor.call("clipboard_copy_nodes", {"scene_name": scene, "node_ids": [ids["source"], ids["wall"]]})
    other_scene = create_scene(editor)
    editor.call("clipboard_paste", {"scene_name": other_scene})
    editor.wait_idle()
    pasted = {p["name"]: p["drivers"] for p in editor.call("level_get_pieces", {"scene_name": other_scene})["pieces"]}
    check("a paste into another scene has the links among the copies alone", pasted == {"source Copy": {}, "wall Copy": {"height": "source Copy.height"}}, str(pasted))
    editor.close(other_scene)
    placed, = place(editor, scene, ("architecture.wall", "placed", [0.0, 0.0, 40.0], value and {"height": value("wall")}))
    check("a placed piece with the values of a driven one has no link", drivers("placed") == {})
    step(editor, "undo")

    # Replace, of one and of several.
    replace = {"scene_name": scene, "node_ids": [ids["wall"]], "shape": "basic.block", "parameters": {"height": 9.0}}
    reply = step(editor, "level_replace_pieces", replace)
    piece = reply["pieces"][0]
    check("a Replace keeps the link of a parameter the shape has, over a given value, and names the waiting one",
          piece["parameters"]["height"] == value("wall") == 2.0 and piece["drivers"] == {"height": "source.height"} and reply["waiting_links"] == ["Float.value -> wall.thickness"], str(reply)[:700])
    check("get_schematic lists what waits", Schematic(editor, scene).reply["waiting_links"] == ["Float.value -> wall.thickness"])
    step(editor, "undo")
    check("its undo has both links again", links() == start and not Schematic(editor, scene).reply["waiting_links"])
    reply = step(editor, "level_replace_pieces", {"scene_name": scene, "node_ids": [ids["source"], ids["wall"], ids["free"]], "shape": "basic.cylinder"})
    check("a Replace of several does so for each", reply["waiting_links"] == ["Float.value -> wall.thickness"] and value("wall") == value("source") == 2.0 and drivers("wall") == {"height": "source.height"}, str(reply["waiting_links"]))
    step(editor, "undo")

    # The rows.
    editor.call("set_window_layout", {"placements": [
        {"window": title}, {"window": "Schematic", "target": title, "direction": "left", "fraction": 0.6},
        {"window": "Properties", "target": title, "direction": "down", "fraction": 0.7},
        {"window": "Level Kit", "target": "Schematic", "direction": "down", "fraction": 0.4}]})
    open_window(editor, scene)
    editor.call("select_items", {"scene_name": scene, "ids": [ids["wall"]]})
    editor.wait_frames(3)
    if "height" not in [item["shown"] for item in window_items(editor, "Properties")]:
        editor.call("imgui_click", {"window": "Properties", "label": "Kit Piece"})
        editor.wait_frames(3)
    rows_before = level_state(editor, scene)
    for window in ("Properties", "Level Kit", "Schematic"):
        def find(label):
            found = [i for i in window_items(editor, window) if i["shown"] == label]
            return min(found, key=lambda i: i["center_y"]) if found else None
        def scroll_to(label):
            if window == "Level Kit":
                row = editor.call("get_imgui_items", {"window": window, "visible_only": False, "label_contains": label})["items"][0]
                editor.call("imgui_scroll_to_item", {"window": window, "id": row["id"], "align": "center"})
                editor.wait_frames(3)

        def click(label):
            scroll_to(label)
            item = find(label)
            editor.call("mouse_click", {"x": item["center_x"], "y": item["center_y"]})
            editor.wait_idle()
            editor.wait_frames(5)

        reveal = {"scene_name": scene, "scene_node_id": ids["wall"]}
        editor.call("open_schematic_window", reveal)
        editor.wait_frames(5)
        if window == "Level Kit":
            hover_viewport(editor, scene)  # the window acts on the scene of the last hovered viewport
        scroll_to("height.driver")
        items = window_items(editor, window)
        check(f"{window}: a driven row is disabled, with its driver and Disconnect under it", find("height.driver") is not None and find("height.disconnect") is not None and
              any(i["shown"] == "height" and i["status"]["disabled"] for i in items), str([i["shown"] for i in items])[:900])
        editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_driven_row.png")})
        depth = undo_depth(editor)
        click("height.driver")
        canvas, selected = selected_names(editor, scene)
        check(f"{window}: a click on the driver shows it", canvas == selected == ["source"] and undo_depth(editor) == depth, f"{canvas}, {selected}")
        editor.call("open_schematic_window", reveal)
        editor.wait_frames(5)
        click("thickness.driver")
        canvas, selected = selected_names(editor, scene)
        check(f"{window}: so does one on a value node", canvas == ["Float"] and undo_depth(editor) == depth, f"{canvas}, {selected}")
        editor.call("open_schematic_window", reveal)
        editor.wait_frames(5)
        driven_rows = lambda: sum(i["shown"] == "height.driver" for i in window_items(editor, window))  # the canvas may show the rock's too
        driven_before = driven_rows()
        click("height.disconnect")
        check(f"{window}: Disconnect is one entry, and the value stays", drivers("wall") == {"thickness": "Float.value"} and value("wall") == 2.0 and undo_depth(editor) == depth + 1, f"{drivers('wall')}, {undo_depth(editor) - depth}")
        editor.wait_frames(3)
        check(f"{window}: the row can be edited again", driven_rows() == driven_before - 1 and any(i["shown"] == "height" and not i["status"]["disabled"] for i in window_items(editor, window)))
        check(f"{window}: and the handle is back", shown()["height"][1] is None, str(shown()))
        step(editor, "undo")
        check(f"{window}: one undo brings the link back", level_state(editor, scene) == rows_before)
    # Paste Properties: the record of the free wall on the driven one, over the links.
    properties = lambda label: next(i for i in window_items(editor, "Properties") if i["shown"] == label)
    depth = undo_depth(editor)
    for name, label in (("free", "Copy Properties"), ("wall", "Paste Properties")):
        editor.call("select_items", {"scene_name": scene, "ids": [ids[name]]})
        editor.wait_frames(5)
        row = properties("Purpose")
        editor.call("mouse_click", {"x": row["center_x"], "y": row["center_y"], "button": "right"})
        editor.wait_frames(3)
        editor.call("imgui_click", {"label": label})
        editor.wait_idle()
        editor.wait_frames(3)
    check("a pasted record gives way where the wall is driven", (value("wall"), value("wall", "thickness"), value("wall", "length")) == (2.0, 0.5, 4.0) and undo_depth(editor) == depth + 1,
          f"{level()['wall']['parameters']}, {undo_depth(editor) - depth}")
    step(editor, "undo")
    check("its undo gives everything back", level_state(editor, scene) == rows_before)
    editor.call("select_items", {"scene_name": scene, "ids": [ids["wall"], ids["free"]]})
    editor.wait_frames(3)
    check("several selected pieces have no parameter rows", "height" not in [i["shown"] for i in window_items(editor, "Properties")])
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})

    # A layout's children, and a load.
    layout = step(editor, "level_create_layout", {"scene_name": scene, "name": "layout", "position": [30.0, 0.0, 0.0], "items": [{"shape": "architecture.wall"}], "pattern": {"kind": "line", "count": 2}})
    children = [p for p in level().values() if p["name"] not in ids]
    check("a generated child is driven by nothing", len(children) == 2 and all(p["drivers"] == {} for p in children), str(len(children)))
    saved = level_state(editor, scene)
    path = os.path.join(work, "priority.glb")
    editor.save(scene, path)
    editor.close(scene)
    scene = load(editor, path)
    check("a load gives the drivers back", drivers("wall") == {"height": "source.height", "thickness": "Float.value"} and level_state(editor, scene)[0].keys() == saved[0].keys(), str(drivers("wall")))
    text = refused(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": level()["wall"]["id"], "parameters": {"height": 7.0}})
    check("and the refusal", "driven by source.height" in text, text)
    editor.close(scene)
    open_window(editor, first_scene)


def check_unread(editor, work):
    """The driving checks as a user meets them, with the window closed: nothing reads the schematic between the steps."""
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)
    ids = dict(zip(("a", "b", "side", "free"), place(
        editor, scene, ("architecture.wall", "a", [0.0, 0.0, 0.0], {}), ("architecture.wall", "b", [0.0, 0.0, 6.0], {}), ("architecture.wall", "side", [4.0, 0.0, 0.0], {}),
        ("basic.block", "free", [20.0, 0.0, 0.0], {}))))
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": ids["side"], "connector": "start", "to_piece_id": ids["a"], "to_connector": "end"})
    number = add_value(editor, scene, "float", {"value": 2.0}, [-600.0, 0.0])
    length = add_value(editor, scene, "float", {"value": 4.0}, [-600.0, 300.0])
    # The ids and slots, read once: from here on no get_schematic.
    schematic = Schematic(editor, scene)
    nodes = {n["name"]: n["id"] for n in schematic.nodes}
    pin = lambda name, node="a": slot_of(schematic.node(node), name)
    link = lambda source, sink, name, tool="schematic_connect", slot=0: step(editor, tool, {"scene_name": scene, "source_node_id": source, "source_slot": slot, "sink_node_id": nodes[sink], "sink_slot": pin(name, sink)})
    pieces = lambda where=None: {p["name"]: p for p in editor.call("level_get_pieces", {"scene_name": where or scene})["pieces"]}
    value = lambda name, parameter_name="height": pieces()[name]["parameters"][parameter_name]
    set_value = lambda name, where=None, **values: refused(editor, "level_set_piece_parameters", {"scene_name": where or scene, "node_id": ids[name], "parameters": values})
    link(number, "a", "height")
    link(number, "b", "height")
    check("a value drives two walls", (value("a"), value("b")) == (2.0, 2.0))

    # a) an undo brings the link back: refused at once.
    link(number, "a", "height", "schematic_disconnect")
    step(editor, "undo")
    text = set_value("a", height=7.0)
    check("after the undo of a disconnect an edit is refused", "driven by Float.value" in text and value("a") == 2.0, text)
    step(editor, "undo")
    step(editor, "redo")
    text = set_value("b", height=7.0)
    check("and after an undo and redo of a link", "driven by" in text and value("b") == 2.0, text)
    step(editor, "delete_nodes", {"scene_name": scene, "ids": [ids["b"]]})
    step(editor, "undo")
    text = set_value("b", height=7.0)
    check("and after the undo of a deletion", "driven by" in text, text)
    entry_depth = undo_depth(editor)
    step(editor, "schematic_set_parameter", {"scene_name": scene, "node_id": number, "parameters": {"value": 3.5}})
    check("a changed constant drives both in one entry", (value("a"), value("b")) == (3.5, 3.5) and undo_depth(editor) == entry_depth + 1)
    step(editor, "undo")
    check("whose undo gives both back", (value("a"), value("b")) == (2.0, 2.0))

    # c) the flow and the fit of a Replace's own entry ask about the new shape's parameters.
    link(length, "a", "length")
    link(number, "side", "height")
    step(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": ids["side"], "parameters": {"thickness": 0.4}})
    step(editor, "level_replace_pieces", {"scene_name": scene, "node_ids": [ids["side"]], "shape": "basic.block"})
    text = set_value("side", height=7.0)
    check("a replaced piece is driven where the shape has the parameter", "driven by" in text and value("side") == 2.0, text)
    step(editor, "level_replace_pieces", {"scene_name": scene, "node_ids": [ids["side"]], "shape": "architecture.wall"})
    reasons = {(s["piece"]["name"], s["reason"]) for s in flow_of(editor).get("not_taken", [])}
    check("the flow of a Replace leaves the driven height alone", value("side") == 2.0 and pieces()["side"]["drivers"] == {"height": "Float.value"}, str(reasons))
    step(editor, "undo", {"count": 3})

    # A drag of an unrelated piece, and one of the neighbour of a wall of driven length.
    editor.call("select_items", {"scene_name": scene, "ids": [ids["side"]]})
    before = pieces()
    editor.call("drag_selection", {"translation": [0.0, 0.0, 1.5], "frames": 3, "release": False})
    held = value("a", "length")
    editor.call("cancel_transform_drag", {})
    editor.wait_idle()
    check("a held neighbour does not fit a wall of driven length", held == 4.0 and pieces() == before, str(held))
    path = os.path.join(work, "unread.glb")
    editor.save(scene, path)
    editor.close(scene)

    # b) a load.
    scene = load(editor, path)
    ids = {name: piece["id"] for name, piece in pieces().items()}
    text = set_value("a", length=6.0)
    check("a loaded driven length is refused", "driven by" in text and value("a", "length") == 4.0, text)
    editor.close(scene)
    scene = load(editor, path)
    ids = {name: piece["id"] for name, piece in pieces().items()}
    editor.call("select_items", {"scene_name": scene, "ids": [ids["side"]]})
    step(editor, "transform_selection", {"translation": [0.0, 0.0, 1.5]})
    check("a loaded wall of driven length does not fit its moved neighbour", value("a", "length") == 4.0, str(value("a", "length")))
    editor.close(scene)


def connections_of(editor, scene):
    """What get_schematic lists, by names: (kind, owner, connector, target, target connector, state, drawn)."""
    return sorted((c["kind"], c["owner_name"], c["connector"], str(c["target_name"]), c["target_connector"], c["state"], c["drawn"])
                  for c in editor.call("get_schematic", {"scene_name": scene, "include_nodes": False})["connections"])


def connector_pins(editor, scene):
    """{(scene node id, connector, side): window pixel} of the connector pins on the canvas."""
    window = editor.call("get_schematic", {"scene_name": scene, "include_nodes": False, "include_connector_pins": True}).get("window", {})
    return {(p["scene_node_id"], p["connector"], p["side"]): tuple(p["position"]) for p in window.get("connector_pins", [])}


def check_connections(editor, work):
    """Connections as the records have them, drawn on the canvas (doc/editor/schematic_view.md "Connections")."""
    images = os.path.join(pav.REPO_ROOT, "logs")
    first_scene = editor.scene_names()[0]
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)
    title = next(v for v in editor.call("get_viewports")["viewports"] if v["scene"] == scene)["title"]
    names = ("a", "b", "c", "d")
    ids = dict(zip(names, place(editor, scene, *[("architecture.wall", name, [6.0 * i, 0.0, 0.0], {}) for i, name in enumerate(names)])))
    join = lambda node, connector, to, to_connector: step(editor, "level_connect_pieces", {
        "scene_name": scene, "node_id": ids[node], "connector": connector, "to_piece_id": ids[to], "to_connector": to_connector})
    row = lambda *ends, state="active", drawn="link", kind="connector": (kind, *ends, state, drawn)

    check("a scene without connections lists none", connections_of(editor, scene) == [])
    before = Schematic(editor, scene).graph()
    join("b", "start", "a", "end")
    join("c", "start", "b", "end")
    chain = [row("b", "start", "a", "end"), row("c", "start", "b", "end")]
    check("each record is one connection", connections_of(editor, scene) == chain, str(connections_of(editor, scene)))
    check("no connection is a link of the graph", Schematic(editor, scene).links == [] and Schematic(editor, scene).graph()["links"] == before["links"])
    step(editor, "undo")
    check("the undo of a join takes it away", connections_of(editor, scene) == chain[:1])
    step(editor, "redo")
    check("and the redo brings it back", connections_of(editor, scene) == chain)

    # A cycle, which the graph would refuse.
    entry(editor, scene, "a join that closes a cycle", "level_connect_pieces", {
        "scene_name": scene, "node_id": ids["a"], "connector": "start", "to_piece_id": ids["c"], "to_connector": "end", "auto_connect": False})
    cycle = connections_of(editor, scene)
    check("a cycle is drawn whole", len(cycle) == 3 and all(c[5:] == ("active", "link") for c in cycle), str(cycle))
    step(editor, "undo")

    # What the records of level_get_connections say, from both ends.
    for name in ("a", "b", "c"):
        listed = {(c["connector"], c["other_name"], c["other_connector"]) for c in editor.call("level_get_connections", {"scene_name": scene, "node_id": ids[name]})["connections"]}
        drawn = {(c[2], c[3], c[4]) for c in chain if c[1] == name} | {(c[4], c[1], c[2]) for c in chain if c[3] == name}
        check(f"the connections of '{name}' are those level_get_connections has", listed == drawn, f"{listed}, {drawn}")

    # Dormant: a switched off connector; hidden and missing ends.
    entry(editor, scene, "a connector switched off", "level_set_piece_connectors", {"scene_name": scene, "node_id": ids["a"], "connectors": {"end": False}})
    dormant = next(c for c in editor.call("get_schematic", {"scene_name": scene})["connections"] if c["owner_name"] == "b")
    check("a connection to it is dormant and says why", dormant["state"] == "dormant" and "disabled" in dormant["reason"] and dormant["drawn"] == "link", str(dormant))
    step(editor, "undo")
    check("until the undo", connections_of(editor, scene) == chain)
    step(editor, "set_item_property", {"item_id": ids["a"], "property": SHOWN, "value": False})
    check("an end that is not shown is a stub", connections_of(editor, scene) == [row("b", "start", "a", "end", drawn="stub"), chain[1]], str(connections_of(editor, scene)))
    step(editor, "undo")
    step(editor, "delete_nodes", {"scene_name": scene, "ids": [ids["a"]]})
    listed = connections_of(editor, scene)
    check("a missing target leaves a dormant stub", listed == [row("b", "start", "None", "end", state="dormant", drawn="stub"), chain[1]], str(listed))
    step(editor, "undo")
    check("until it is back", connections_of(editor, scene) == chain, str(connections_of(editor, scene)))
    step(editor, "set_item_property", {"item_id": ids["a"], "property": "name", "value": "renamed"})
    check("a rename shows", ("connector", "b", "start", "renamed", "end", "active", "link") in connections_of(editor, scene), str(connections_of(editor, scene)))
    step(editor, "undo")
    entry(editor, scene, "a removed connection", "level_remove_connection", {"scene_name": scene, "node_id": ids["b"], "connector": "end"})
    check("is gone, whichever end is named", connections_of(editor, scene) == chain[:1])
    step(editor, "undo")

    # A floor layout and a surface attachment.
    floor = step(editor, "level_create_layout", {"scene_name": scene, "name": "floor", "position": [12.0, 0.0, 6.0], "pattern": {"kind": "floor"}})
    ids["floor"] = floor.get("id", floor.get("layout_id"))
    join("d", "base", "floor", "edge_0")
    record = next(c for c in connections_of(editor, scene) if "floor" in (c[1], c[3]))
    check("a floor layout that does not show is a stub", record[6] == "stub" and {record[1], record[3]} == {"d", "floor"}, str(record))
    step(editor, "set_item_property", {"item_id": ids["floor"], "property": SHOWN, "value": True})
    record = next(c for c in connections_of(editor, scene) if "floor" in (c[1], c[3]))
    check("shown, it is an end of a link", record[6] == "link", str(record))
    table, lamp = place(editor, scene, ("basic.block", "table", [0.0, 0.0, 5.0], {"width": 3.0, "depth": 3.0}), ("basic.block", "lamp", [0.0, 1.3, 5.0], {"width": 0.5, "height": 0.5, "depth": 0.5}))
    step(editor, "level_snap_to_surface", {"scene_name": scene, "node_ids": [lamp], "attach": True})
    ids["table"], ids["lamp"] = table, lamp
    surface = [c for c in connections_of(editor, scene) if c[0] == "surface"]
    check("a surface attachment links the piece to its support", surface == [("surface", "lamp", "", "table", "", "active", "link")], str(surface))

    # The canvas.
    step(editor, "schematic_set_node_layout", {"scene_name": scene, "node_id": Schematic(editor, scene).node("lamp")["id"], "position": [360.0, 640.0]})
    editor.call("set_window_layout", {"placements": [{"window": title}, {"window": "Schematic", "target": title, "direction": "left", "fraction": 0.7}]})
    open_window(editor, scene)
    pins = connector_pins(editor, scene)
    check("connected connectors have pins on both sides, free ones none",
          {(ids["b"], "start", "left"), (ids["b"], "start", "right"), (ids["a"], "end", "right")} <= pins.keys() and (ids["a"], "start", "left") not in pins, str(sorted(k[1:] for k in pins if k[0] in (ids["a"], ids["b"]))))
    check("the support and the piece on it have one each", {(ids["lamp"], "rests on", "left"), (ids["table"], "carries", "right")} <= pins.keys())
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_connections.png")})
    depth = undo_depth(editor)
    heads = [i for i in window_items(editor, "Schematic") if i["shown"] == "connectors"]
    a_pin = pins[(ids["a"], "end", "left")]
    head = min(heads, key=lambda i: abs(i["center_x"] - a_pin[0]) + abs(i["center_y"] - a_pin[1]))
    editor.call("mouse_click", {"x": head["center_x"], "y": head["center_y"]})
    editor.wait_frames(5)
    unfolded = connector_pins(editor, scene)
    check("unfolded, a node has its free connectors too, and that is no undo entry", (ids["a"], "start", "left") in unfolded and undo_depth(editor) == depth, str(sorted(k[1:] for k in unfolded if k[0] == ids["a"])))
    check("the connected ones keep their places", all(abs(unfolded[k][1] - pins[k][1]) < 1.0 for k in pins if k[0] == ids["a"]))
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_connections_unfolded.png")})
    editor.call("mouse_click", {"x": head["center_x"], "y": head["center_y"]})
    editor.wait_frames(5)
    check("and folds again", (ids["a"], "start", "left") not in connector_pins(editor, scene))

    # A stub's menu shows its node.
    step(editor, "set_item_property", {"item_id": ids["a"], "property": SHOWN, "value": False})
    editor.wait_frames(5)
    x, y = connector_pins(editor, scene)[(ids["b"], "start", "right")]
    editor.call("mouse_click", {"x": x + 4.0, "y": y, "button": "right"})
    editor.wait_frames(3)
    editor.call("imgui_click", {"label": "Show 'a'"})
    editor.wait_idle()
    editor.wait_frames(5)
    check("the menu of a stub shows the node", connections_of(editor, scene)[0] == chain[0] and selected_names(editor, scene)[0] == ["a"], str(connections_of(editor, scene)[0]))
    step(editor, "undo", {"count": 2})

    # A drag: the canvas has what the preview has, at each step.
    open_window(editor, scene)
    editor.call("select_items", {"scene_name": scene, "ids": [ids["c"]]})
    at_start = connections_of(editor, scene)
    editor.call("drag_selection", {"translation": [0.0, 0.0, 4.0], "frames": 3, "release": False})
    editor.wait_frames(2)
    held = connections_of(editor, scene)
    held_records = {(c["connector"], c["other_name"]) for c in editor.call("level_get_connections", {"scene_name": scene, "node_id": ids["c"]})["connections"]}
    check("held, the canvas shows the preview's connections", {(c[2], c[3]) for c in held if c[1] == "c"} == {c for c in held_records}, f"{held_records}, {[c for c in held if c[1] == 'c']}")
    editor.call("drag_selection", {"action": "release"})
    editor.wait_idle()
    released = connections_of(editor, scene)
    check("a release has what the last step showed", released == held, f"{held}, {released}")
    step(editor, "undo")
    check("its undo gives the connections back", connections_of(editor, scene) == at_start)

    # Out of view: the nodes keep their pins' places, and a change of the connections reaches them.
    reference = connector_pins(editor, scene)
    editor.call("schematic_set_view", {"scene_name": scene, "zoom": 3.0})
    open_window(editor, scene, scene_node_id=ids["lamp"])
    editor.wait_frames(5)
    far = connector_pins(editor, scene)
    offset = lambda pins: (pins[(ids["b"], "start", "left")][0] - pins[(ids["a"], "end", "left")][0], pins[(ids["b"], "start", "left")][1] - pins[(ids["a"], "end", "left")][1])
    ratio = offset(far)[0] / offset(reference)[0]
    check("the pins of nodes out of view are where the nodes are", abs(offset(far)[1] - ratio * offset(reference)[1]) < 2.0, f"{offset(far)}, {offset(reference)}")
    step(editor, "level_remove_connection", {"scene_name": scene, "node_id": ids["b"], "connector": "start"})
    editor.wait_frames(3)
    after = connector_pins(editor, scene)
    check("a connection removed out of view takes its pins", (ids["a"], "end", "left") not in after and (ids["b"], "start", "left") not in after and (ids["b"], "end", "left") in after)
    step(editor, "undo")
    editor.wait_frames(3)
    check("and the undo brings them back", {(ids["a"], "end", "left"), (ids["b"], "start", "left")} <= connector_pins(editor, scene).keys())

    # A load.
    path = os.path.join(work, "connections.glb")
    listed = [c[:6] for c in connections_of(editor, scene)]
    editor.save(scene, path)
    editor.close(scene)
    scene = load(editor, path)
    check("a load gives the connections back", [c[:6] for c in connections_of(editor, scene)] == listed, str(connections_of(editor, scene)))
    editor.close(scene)

    # Twenty joined walls, to look at.
    scene = create_scene(editor)
    walls = place(editor, scene, *[("architecture.wall", f"wall {i}", [6.0 * (i % 5), 0.0, 6.0 * (i // 5)], {}) for i in range(20)])
    calls = [{"tool": "set_item_property", "arguments": {"item_id": walls[i], "property": "Kit_piece.attachment", "value": attachment_text(editor, scene, walls[i], "start", walls[i - 1], "end")}} for i in range(1, 20)]
    step(editor, "batch", {"calls": calls})
    number = add_value(editor, scene, "float", {"value": 2.5}, [-500.0, 200.0])
    for name in ("wall 0", "wall 6", "wall 12"):
        drive(editor, scene, number, name, "height")
    open_window(editor, scene)
    editor.call("set_window_layout", {"placements": [{"window": "Schematic"}]})
    step(editor, "level_set_piece_connectors", {"scene_name": scene, "node_id": walls[8], "connectors": {"end": False}})
    step(editor, "set_item_property", {"item_id": walls[18], "property": SHOWN, "value": False})
    open_window(editor, scene)
    editor.call("schematic_set_view", {"scene_name": scene, "zoom": 0.7})
    editor.wait_frames(5)
    check("twenty walls have a link per connection but to the hidden one", sum(c[6] == "link" for c in connections_of(editor, scene)) == 17, str(connections_of(editor, scene)))
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_twenty_walls.png")})
    editor.close(scene)
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    open_window(editor, first_scene)


def check_connect_edit(editor, _work):
    """Connections made and removed on the canvas (doc/editor/schematic_view.md "Connections")."""
    images = os.path.join(pav.REPO_ROOT, "logs")
    first_scene = editor.scene_names()[0]
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)
    names = ("a", "b", "c", "crate")
    ids = dict(zip(names, place(editor, scene, *[("architecture.wall", name, [6.0 * i, 0.0, 2.0 * i], {}) for i, name in enumerate(names[:3])], ("basic.block", "crate", [0.0, 0.0, 8.0], {}))))
    floor = step(editor, "level_create_layout", {"scene_name": scene, "name": "floor", "position": [9.0, 0.0, 9.0], "pattern": {"kind": "floor"}})
    ids["floor"] = floor["id"]
    step(editor, "set_item_property", {"item_id": ids["floor"], "property": SHOWN, "value": True})
    editor.call("set_window_layout", {"placements": [{"window": "Schematic"}]})
    open_window(editor, scene)
    pins = lambda: connector_pins(editor, scene)
    tip = lambda: editor.call("get_schematic", {"scene_name": scene, "include_nodes": False})["window"].get("connect_tip", "")
    position = lambda name: [round(v, 4) for v in next(n for n in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if n["id"] == ids[name])["position"]]
    row = lambda *ends: ("connector", *ends, "active", "link")

    def unfold(name):
        """Click the connectors header of a node: the one nearest to the node's title."""
        items = window_items(editor, "Schematic")
        order = [n["name"] for n in Schematic(editor, scene).nodes if n["type"] == "schematic_piece"]
        heads = [i for i in items if i["shown"] == "connectors"]
        head = heads[order.index(name)]
        editor.call("mouse_click", {"x": head["center_x"], "y": head["center_y"]})
        editor.wait_frames(5)

    def move_to(x, y):
        editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": y}]})
        editor.wait_frames(3)

    def begin(name, connector, side="right"):
        """Hold a link that starts at a connector pin; its free takers show on the other nodes."""
        x, y = pins()[(ids[name], connector, side)]
        editor.call("mouse_drag", {"from": [x, y], "to": [x + 40.0, y + 25.0], "frames": 5, "hold": True})
        editor.wait_frames(3)

    def over(name, connector, side="left"):
        x, y = pins()[(ids[name], connector, side)]
        move_to(x, y)
        return tip()

    def drop():
        editor.call("mouse_release", {})
        editor.wait_idle()
        editor.wait_frames(3)

    unfold("a")
    at_rest = pins()
    check("only the unfolded node has pins", {k[0] for k in at_rest} == {ids["a"]}, str(sorted(at_rest)))

    # A drag shows what takes it, and only that.
    depth = undo_depth(editor)
    begin("a", "end")
    offered = {(name, c) for (node, c, _) in pins() for name in names[1:] + ("floor",) if node == ids[name]}
    check("a drag from a wall's end shows the free connectors that take it", {("b", "start"), ("b", "end"), ("c", "start")} <= offered and ("b", "base") not in offered, str(sorted(offered)))
    text = over("b", "start")
    check("over one the tip says which piece moves", text == "Moves 'a': its 'end' to 'start' of 'b'", text)
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_connect_drag.png")})
    places = {name: position(name) for name in ids if name != "floor"}
    drop()
    made = connections_of(editor, scene)
    check("the drop joins them in one entry", made == [row("a", "end", "b", "start")] and undo_depth(editor) == depth + 1, f"{made}, {undo_depth(editor) - depth}")
    moved = {name for name in places if position(name) != places[name]}
    check("the piece the drag started at moved, and no other", moved == {"a"}, str(moved))
    joined = [c["joined"] for c in editor.call("level_get_connections", {"scene_name": scene, "node_id": ids["a"]})["connections"]]
    check("and meets the other", joined == [True], str(joined))
    check("the rows of the drag are gone after it", not any(k[0] == ids["c"] for k in pins()), str(sorted(pins())))
    after = shown_state(editor, scene)
    step(editor, "undo")
    check("one undo takes the join and the move back", connections_of(editor, scene) == [] and {n: position(n) for n in places} == places)
    step(editor, "redo")
    check("and one redo gives them again", shown_state(editor, scene) == after, difference(after, shown_state(editor, scene)))

    step(editor, "undo", {"count": 2})  # the floor's node goes and returns
    step(editor, "redo", {"count": 2})
    editor.wait_frames(5)

    # A floor stays, whichever end the drag starts at.
    unfold("floor")
    begin("floor", "edge_0")
    text = over("c", "base")
    check("from a floor the wall is what moves", text == "Moves 'c': its 'base' to 'edge_0' of 'floor'", text)
    place_of_c = position("c")
    drop()
    check("and it does", row("c", "base", "floor", "edge_0") in connections_of(editor, scene) and position("c") != place_of_c, str(connections_of(editor, scene)))
    step(editor, "undo")
    unfold("floor")

    # Refusals, each at the drag and with its reason; a drop on one does nothing.
    unfold("b")
    depth, state = undo_depth(editor), connections_of(editor, scene)

    def refuses(label, start, end, *words):
        begin(*start)
        text = over(*end)
        drop()
        check(f"refused at the drag: {label}", all(w in text for w in words) and connections_of(editor, scene) == state and undo_depth(editor) == depth, text)

    refuses("an occupied target", ("b", "end"), ("a", "end"), "'end' of 'a'", "connected already")
    refuses("an occupied start", ("a", "end"), ("b", "end"), "'end' of 'a'", "connected already")
    refuses("the same piece", ("b", "end"), ("b", "start"), "cannot connect to itself")
    unfold("floor")
    refuses("types that do not join", ("b", "end"), ("floor", "edge_1"), "share no connector type")
    unfold("floor")
    step(editor, "level_set_piece_connectors", {"scene_name": scene, "node_id": ids["c"], "connectors": {"start": False}})
    begin("b", "end")
    check("a connector that is switched off is not offered", (ids["c"], "start", "left") not in pins() and (ids["c"], "end", "left") in pins())
    editor.call("key_press", {"key": "escape"})
    drop()
    step(editor, "undo")
    check("a drag dropped nowhere is nothing", connections_of(editor, scene) == state and undo_depth(editor) == depth)

    # A play.
    step(editor, "physics_play", {"scene_name": scene})
    begin("b", "end")
    text = over("c", "start")
    drop()
    (x0, y0), (x1, y1) = pins()[(ids["a"], "end", "right")], pins()[(ids["b"], "start", "left")]
    editor.call("mouse_click", {"x": 0.5 * (x0 + x1), "y": 0.5 * (y0 + y1)})
    editor.call("key_press", {"key": "delete"})
    editor.wait_idle()
    check("while a scene plays a drag is refused with the reason, and Delete does nothing", "plays" in text and connections_of(editor, scene) == state, f"{text}, {connections_of(editor, scene)}")
    step(editor, "physics_stop", {"scene_name": scene, "result": "revert"})

    # A locked layout's child has no node, so no drag reaches it.
    step(editor, "level_create_layout", {"scene_name": scene, "name": "row", "position": [24.0, 0.0, 0.0], "locked": True,
                                         "items": [{"shape": "architecture.wall"}], "pattern": {"kind": "line", "count": 1}})
    child = next(p["id"] for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"] if p["id"] not in ids.values())
    begin("b", "end")
    check("a locked layout's child is not offered", child not in {k[0] for k in pins()} and (ids["c"], "start", "left") in pins())
    editor.call("key_press", {"key": "escape"})
    drop()
    step(editor, "undo")

    # Removal from the menu of a pin, at either end.
    open_window(editor, scene)
    state = connections_of(editor, scene)
    for name, connector, side, other in (("a", "end", "right", "b"), ("b", "start", "left", "a")):
        depth = undo_depth(editor)
        x, y = pins()[(ids[name], connector, side)]
        editor.call("mouse_click", {"x": x, "y": y, "button": "right"})
        editor.wait_frames(3)
        editor.call("imgui_click", {"label": f"Remove Connection to '{other}'"})
        editor.wait_idle()
        editor.wait_frames(3)
        check(f"the menu of '{name}' removes the connection in one entry", connections_of(editor, scene) == [] and undo_depth(editor) == depth + 1, str(connections_of(editor, scene)))
        step(editor, "undo")
        check("and its undo gives it back", connections_of(editor, scene) == state)

    # Links are selected with a click, and Delete takes them with nodes and links of parameters.
    def click_link(first, second, **arguments):
        (x0, y0), (x1, y1) = first, second
        editor.call("mouse_click", {"x": 0.5 * (x0 + x1), "y": 0.5 * (y0 + y1), **arguments})
        editor.wait_frames(3)

    link_ends = lambda: (pins()[(ids["a"], "end", "right")], pins()[(ids["b"], "start", "left")])
    depth = undo_depth(editor)
    click_link(*link_ends())
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_connection_selected.png")})
    editor.call("key_press", {"key": "delete"})
    editor.wait_idle()
    check("Delete removes a selected connection in one entry", connections_of(editor, scene) == [] and undo_depth(editor) == depth + 1, f"{connections_of(editor, scene)}, {undo_depth(editor) - depth}")
    step(editor, "undo")

    click_link(*link_ends(), modifiers=["menu"])
    editor.wait_idle()
    check("Alt+click on a connection removes it in one entry", connections_of(editor, scene) == [] and undo_depth(editor) == depth + 1, f"{connections_of(editor, scene)}, {undo_depth(editor) - depth}")
    step(editor, "undo")

    step(editor, "level_snap_to_surface", {"scene_name": scene, "node_ids": [place(editor, scene, ("basic.block", "lamp", [0.0, 1.2, 8.0], {"width": 0.4, "height": 0.4, "depth": 0.4}))[0]], "attach": True})
    number = add_value(editor, scene, "float", {"value": 2.5}, [-250.0, 300.0])
    drive(editor, scene, number, "c", "height")
    ids["lamp"] = next(n["scene_node_id"] for n in Schematic(editor, scene).nodes if n["name"] == "lamp")
    step(editor, "schematic_set_node_layout", {"scene_name": scene, "node_id": Schematic(editor, scene).node("lamp")["id"], "position": [400.0, 900.0]})
    open_window(editor, scene)
    before = shown_state(editor, scene)
    listed = connections_of(editor, scene)
    check("a connection of each kind is there", {c[0] for c in listed} == {"connector", "surface"}, str(listed))
    depth = undo_depth(editor)
    click_link(*link_ends())
    click_link(pins()[(ids["crate"], "carries", "right")], pins()[(ids["lamp"], "rests on", "left")], modifiers=IMGUI_CTRL)
    # The title of the value node: the canvas is at zoom 1, and a node's pins of connectors are on its border.
    left, _ = pins()[(ids["lamp"], "rests on", "left")]
    title = min((i for i in window_items(editor, "Schematic") if i["center_x"] < left - 400.0), key=lambda i: abs(i["center_x"] - (left - 500.0)) + abs(i["center_y"] - 480.0))
    editor.call("mouse_click", {"x": title["center_x"], "y": title["center_y"] - 23.0, "modifiers": IMGUI_CTRL})
    editor.wait_frames(3)
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_mixed_selection.png")})
    editor.call("key_press", {"key": "delete"})
    editor.wait_idle()
    graph = Schematic(editor, scene)
    check("Delete takes two connections and a node with its link in one entry",
          connections_of(editor, scene) == [] and graph.links == [] and number not in [n["id"] for n in graph.nodes] and undo_depth(editor) == depth + 1,
          f"{connections_of(editor, scene)}, {len(graph.links)}, {undo_depth(editor) - depth}")
    step(editor, "undo")
    check("one undo gives all of it back", shown_state(editor, scene) == before and connections_of(editor, scene) == listed, difference(before, shown_state(editor, scene)))
    editor.close(scene)
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    open_window(editor, first_scene)


def cut_between_columns(editor, window, x=None):
    """A cut stroke (Y held) from above to below at x, or through the widest gap between the window's node columns."""
    items = [i for i in window_items(editor, window) if i["center_y"] > 120.0 and i["shown"] != window]
    columns = sorted(i["center_x"] for i in items)
    gap = max(range(1, len(columns)), key=lambda i: columns[i] - columns[i - 1])
    x = x or 0.5 * (columns[gap] + columns[gap - 1])
    rows = [i["center_y"] for i in items]
    editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": x, "y": 130.0}, {"type": "key", "keycode": "y", "pressed": True}]})
    editor.call("mouse_drag", {"from": [x, 130.0], "to": [x + 2.0, max(rows) + 80.0], "frames": 20})
    editor.call("inject_input_events", {"events": [{"type": "key", "keycode": "y", "pressed": False}]})
    editor.wait_frames(5)
    editor.wait_idle()


def check_cut(editor, _work):
    """One stroke that cuts several links is one undo entry in every graph window (doc/editor/graph_editor.md)."""
    first_scene = editor.scene_names()[0]
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)

    def one_cut(label, window, count, state, links_left, x=None):
        before, depth = state(), undo_depth(editor)
        cut_between_columns(editor, window, x)
        after = state()
        check(f"{label}: a stroke cuts {count} links in one entry", links_left() == 0 and undo_depth(editor) == depth + 1, f"{links_left()} left, {undo_depth(editor) - depth} entries")
        step(editor, "undo")
        check(f"{label}: one undo gives all of them back", state() == before)
        step(editor, "redo")
        check(f"{label}: and one redo cuts them", state() == after)
        step(editor, "undo")

    walls = dict(zip("abc", place(editor, scene, *[("architecture.wall", name, [12.0, 0.0, 4.0 * i], {}) for i, name in enumerate("abc")])))
    number = add_value(editor, scene, "float", {"value": 2.5}, [0.0, 200.0])
    links = lambda: len(Schematic(editor, scene).links)
    heights = lambda: [level_state(editor, scene)[0][name][1]["height"] for name in "abc"]
    editor.call("set_window_layout", {"placements": [{"window": "Schematic"}]})
    for count, name in ((None, "a"), (2, "b"), (3, "c")):
        drive(editor, scene, number, name, "height")
        if count is not None:
            open_window(editor, scene)
            one_cut(f"schematic, {count} parameter links", "Schematic", count, lambda: shown_state(editor, scene), links)
    check("the driven walls follow again after the undo", heights() == [2.5] * 3, str(heights()))
    step(editor, "schematic_set_parameter", {"scene_name": scene, "node_id": number, "parameters": {"value": 3.5}})
    check("with a new value too", heights() == [3.5] * 3, str(heights()))

    # Connections among them.
    far = place(editor, scene, ("architecture.wall", "far", [0.0, 0.0, 12.0], {}))[0]
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": far, "connector": "end", "to_piece_id": walls["c"], "to_connector": "start"})
    step(editor, "schematic_set_node_layout", {"scene_name": scene, "node_id": Schematic(editor, scene).node("far")["id"], "position": [0.0, 600.0]})
    open_window(editor, scene)
    one_cut("schematic, parameter and connection links", "Schematic", 4, lambda: (shown_state(editor, scene), connections_of(editor, scene)),
            lambda: links() + len(connections_of(editor, scene)))
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})

    # The windows of the other graphs, which record through the same stack.
    for kind, window, types in (("geometry", "Geometry Graph", ("float", "math")), ("texture", "Texture Graph", ("perlin", "blend"))):
        asset = f"cut {kind}"
        step(editor, "create_graph_mesh" if kind == "geometry" else "create_graph_texture", {"scene_name": scene, "name": asset})
        editor.call(f"open_{kind}_graph_window", {"scene_name": scene, ("graph_mesh" if kind == "geometry" else "graph_texture"): asset})
        editor.call("set_window_layout", {"placements": [{"window": window}]})
        source, sink = (step(editor, f"{kind}_graph_add_node", {"type": type_name})["id"] for type_name in types)
        for node_id, x in ((source, 0.0), (sink, 700.0)):
            step(editor, f"{kind}_graph_set_node_layout", {"node_id": node_id, "position": [x, 0.0]})
        for slot in (0, 1):
            step(editor, f"{kind}_graph_connect", {"source_node_id": source, "source_slot": 0, "sink_node_id": sink, "sink_slot": slot})
        editor.wait_frames(10)
        middle = next(i["center_x"] for i in window_items(editor, window) if i["shown"] == window)  # the two nodes are framed about it
        graph_links = lambda kind=kind: sorted((l["source_node_id"], l["source_slot"], l["sink_node_id"], l["sink_slot"]) for l in editor.call(f"get_{kind}_graph")["links"])
        one_cut(f"{kind} graph", window, 2, graph_links, lambda: len(graph_links()), middle)
        if kind == "texture":
            step(editor, "texture_graph_add_node", {"type": types[0]})
            seeds = lambda: [n["parameters"].get("seed") for n in editor.call("get_texture_graph")["nodes"]]
            before, depth = seeds(), undo_depth(editor)
            editor.call("set_window_layout", {"placements": [{"window": window}, {"window": "Texture Graph Palette", "target": window, "direction": "left", "fraction": 0.3}]})
            editor.call("imgui_click", {"window": "Texture Graph Palette", "label": "Reseed all"})
            editor.wait_idle()
            check("Reseed all of two nodes is one entry", sum(a != b for a, b in zip(before, seeds())) == 2 and undo_depth(editor) == depth + 1, f"{before}, {seeds()}, {undo_depth(editor) - depth}")
            step(editor, "undo")
            check("and its undo gives the seeds back", seeds() == before)
        editor.call("set_window_visibility", {"title": window, "visible": False})
    editor.call("set_window_visibility", {"title": "Texture Graph Palette", "visible": False})
    editor.close(scene)
    open_window(editor, first_scene)


def popup_kinds(editor):
    """What the Pins... popup shows: {kind: checked}; empty without the popup."""
    return {i["display_label"]: i["status"]["checked"] for i in editor.call("get_imgui_items", {"limit": 3000, "visible_only": True})["items"]
            if str(i.get("window")).startswith("##Popup") and i["status"]["checkable"]}


def click_popup(editor, label):
    window = next(i["window"] for i in editor.call("get_imgui_items", {"limit": 3000, "visible_only": True})["items"] if str(i.get("window")).startswith("##Popup"))
    editor.call("imgui_click", {"window": window, "label": label})
    editor.wait_frames(3)


def check_pin_popup(editor, window, kind, hidden_nodes=None):
    """The popup by mouse: one kind, None, All, and the button beside it. hidden_nodes gives the nodes the window hides."""
    frame = next(i for i in window_items(editor, window) if i["shown"] == window)

    def drawn():
        """The widgets, and the nodes, pins and links, which are items while the mouse is over the canvas: here over an empty corner."""
        editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": frame["center_x"] + 0.5 * frame["width"] - 20.0, "y": frame["center_y"] + 0.5 * frame["height"] - 20.0}]})
        editor.wait_frames(3)
        return sorted(str(i["id"]) for i in window_items(editor, window) if i["shown"] not in ("Pins...", "Show All Pins"))

    has_button = lambda: any(i["shown"] == "Show All Pins" for i in window_items(editor, window))
    before = drawn()
    editor.call("imgui_click", {"window": window, "label": "Pins..."})
    editor.wait_frames(3)
    kinds = popup_kinds(editor)
    check(f"{window}: Pins... lists the kinds, all shown", kind in kinds and all(kinds.values()) and not has_button(), str(kinds))
    click_popup(editor, kind)
    one = drawn()
    check(f"{window}: a click hides the pins of one kind", popup_kinds(editor) == {**kinds, kind: False} and len(one) < len(before) and has_button(), f"{popup_kinds(editor)}, {len(before)} items, then {len(one)}")
    click_popup(editor, kind)
    check(f"{window}: and the next shows them again", popup_kinds(editor) == kinds and drawn() == before and not has_button(), str(popup_kinds(editor)))
    click_popup(editor, "None")
    check(f"{window}: None hides every kind", popup_kinds(editor) == dict.fromkeys(kinds, False) and len(drawn()) <= len(one), str(popup_kinds(editor)))
    click_popup(editor, "All")
    check(f"{window}: All shows every kind", popup_kinds(editor) == kinds and drawn() == before, str(popup_kinds(editor)))
    click_popup(editor, kind)
    editor.call("key_press", {"key": "escape"})
    editor.wait_frames(3)
    hidden = hidden_nodes() if hidden_nodes else [True]
    check(f"{window}: the choice stays when the popup closes", popup_kinds(editor) == {} and drawn() == one and bool(hidden), f"{hidden}, {len(one)} items, then {len(drawn())}")
    editor.call("imgui_click", {"window": window, "label": "Show All Pins"})
    editor.wait_frames(3)
    check(f"{window}: Show All Pins shows every kind", drawn() == before and not has_button() and not (hidden_nodes and hidden_nodes()), "")


def check_seed_pin_kind(editor, scene):
    """The seed links of a graph are a kind of their own, and a graph that changes while they are hidden."""
    step(editor, "create_graph_mesh", {"scene_name": scene, "name": "seed links"})
    editor.call("open_geometry_graph_window", {"scene_name": scene, "graph_mesh": "seed links"})
    editor.call("set_window_layout", {"placements": [{"window": "Geometry Graph"}, {"window": "Node Properties", "target": "Geometry Graph", "direction": "right", "fraction": 0.3}]})

    def add(type_name, **parameters):
        node_id = step(editor, "geometry_graph_add_node", {"type": type_name})["id"]
        if parameters:
            step(editor, "geometry_graph_set_parameter", {"node_id": node_id, "parameters": parameters})
        return node_id

    seed = add("group_input", name="seed", type="int")
    width = add("group_input", name="width", type="float", min=0.0, max=4.0, derive={"min": 1.0, "max": 2.0})
    count = add("group_input", name="count", type="int", order=1)
    number = add("math")
    link = lambda source, sink: {"source_node_id": source, "source_slot": 0, "sink_node_id": sink, "sink_slot": 0}
    step(editor, "geometry_graph_connect", link(seed, width))
    step(editor, "geometry_graph_connect", link(count, number))
    editor.wait_frames(10)

    def view(**arguments):
        reply = editor.call("geometry_graph_set_view", {"zoom": 0.6, **arguments})
        editor.wait_frames(3)
        return {kind["name"]: kind["shown"] for kind in reply["pin_kinds"]}, reply["hidden_node_ids"]

    kinds, hidden = view(hidden_pin_kinds=["seed"])
    check("without the seed links the input that feeds them alone is hidden, and no other int input", hidden == [seed] and kinds["int"] and not kinds["seed"], f"{hidden}, {seed}, {kinds}")
    editor.call("geometry_graph_select_nodes", {"node_ids": [seed, width], "link": link(seed, width)})
    editor.wait_frames(3)
    chosen = [i["shown"] for i in window_items(editor, "Node Properties") if i["shown"].startswith(("Node Group", "Link"))]
    check("a hidden node and link are not selected", chosen == ["Node Group Input"], str(chosen))
    step(editor, "geometry_graph_connect", {**link(seed, number), "sink_slot": 1})
    check("a new link of a shown kind brings the node back at once", view()[1] == [], "")
    step(editor, "undo")
    check("and its undo hides it again", view()[1] == [seed], "")
    view(hidden_pin_kinds=[])


def check_shape_pin_kinds(editor):
    """The kinds that only the graph of a kit shape has. Nothing is edited: an exit would write it to the shape's file."""
    editor.call("level_edit_kit_shape", {"shape": "basic.cylinder"})
    editor.call("set_window_layout", {"placements": [{"window": "Geometry Graph"}]})
    editor.wait_frames(10)
    kinds = {kind["name"] for kind in editor.call("geometry_graph_set_view", {"zoom": 0.6})["pin_kinds"]}
    check("a shape's graph has the kinds of its members and of the seed links", {"connector", "handle", "detail_count", "seed"} <= kinds, str(sorted(kinds)))
    editor.call("imgui_click", {"window": "Geometry Graph", "label": "Pins..."})
    editor.wait_frames(3)
    shown = popup_kinds(editor)
    check("the popup writes the names in words", {"detail count", "seed"} <= shown.keys() and all(shown.values()), str(shown))
    editor.call("key_press", {"key": "escape"})
    editor.wait_frames(3)
    for title in ("Geometry Graph", "Node Properties"):
        editor.call("set_window_visibility", {"title": title, "visible": False})


def check_pin_kinds(editor, _work):
    """The kinds of pins a canvas shows (doc/editor/graph_editor.md "Pin kinds")."""
    first_scene = editor.scene_names()[0]
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)
    top, below = place(editor, scene, ("basic.block", "top", [0.0, 3.0, 0.0], {}), ("architecture.wall", "below", [0.0, 0.0, 0.0], {}))
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": top, "connector": "base", "to_piece_id": below, "to_connector": "top"})
    number = add_value(editor, scene, "float", {"value": 2.0}, [-900.0, -400.0])
    twice = add_value(editor, scene, "math", {"operation": 2, "b": 1.5}, [-600.0, -400.0])
    alone = add_value(editor, scene, "float", {"value": 1.0}, [-900.0, 200.0])
    connect(editor, scene, number, twice)
    drive(editor, scene, twice, "below", "height")
    for name, position in (("top", [0.0, -400.0]), ("below", [400.0, 0.0])):
        step(editor, "schematic_set_node_layout", {"scene_name": scene, "node_id": Schematic(editor, scene).node(name)["id"], "position": position})
    editor.call("set_window_layout", {"placements": [{"window": "Schematic"}]})
    open_window(editor, scene)

    def view(**arguments):
        reply = editor.call("schematic_set_view", {"scene_name": scene, "zoom": 0.6, **arguments})
        editor.wait_frames(5)
        return {kind["name"]: kind["shown"] for kind in reply["pin_kinds"]}, reply["hidden_node_ids"]

    drawn = lambda: {name: [i["shown"] for i in window_items(editor, "Schematic")].count(name) for name in ("B", "height")}  # a row of the math node, one of a piece
    selected = lambda: sorted(editor.call("get_schematic", {"scene_name": scene})["window"]["selected_node_ids"])
    state = lambda: (shown_state(editor, scene), connections_of(editor, scene))
    before, depth = state(), undo_depth(editor)
    kinds, hidden = view()
    check("the schematic lists its kinds of pins, joins and supports among them, and shows all", {"float", "int", "joins", "rests on"} <= kinds.keys() and all(kinds.values()) and hidden == [], f"{kinds}, {hidden}")
    all_drawn = drawn()
    editor.call("schematic_select_nodes", {"scene_name": scene, "node_ids": [number, alone]})
    editor.wait_frames(3)
    chosen = selected()
    kinds, hidden = view(hidden_pin_kinds=["float"])
    check("without float pins the value nodes that drive a piece are hidden; a node without links and the pieces stay",
          hidden == sorted([number, twice]) and [name for name, shown in kinds.items() if not shown] == ["float"] and (all_drawn, drawn()) == ({"B": 1, "height": 2}, {"B": 0, "height": 2}), f"{hidden}, {kinds}, {all_drawn}, {drawn()}")
    check("a hidden node is not selected", (chosen, selected()) == (sorted([number, alone]), [alone]), f"{chosen}, {selected()}")
    check("a call without the names keeps the choice", view() == (kinds, hidden), "")
    error = editor.refusal("schematic_set_view", {"scene_name": scene, "zoom": 0.6, "hidden_pin_kinds": ["joins", "ropes"]})
    check("an unknown kind is refused, and the choice stays", "no pins of the kind 'ropes'" in (error or "") and view() == (kinds, hidden), str(error))
    joins = len(connector_pins(editor, scene))
    kinds, hidden = view(hidden_pin_kinds=["joins"])
    check("without joins no piece has a connector pin and no node is hidden", joins > 0 and connector_pins(editor, scene) == {} and hidden == [] and drawn() == all_drawn, f"{joins}, {connector_pins(editor, scene)}, {hidden}")
    kinds, hidden = view(hidden_pin_kinds=[])
    check("an empty list shows all again", all(kinds.values()) and hidden == [] and len(connector_pins(editor, scene)) == joins and drawn() == all_drawn, f"{kinds}, {hidden}, {drawn()}")
    check("the choice changes no graph and is no undo entry", state() == before and undo_depth(editor) == depth, difference(dict(enumerate(before)), dict(enumerate(state()))))
    check_pin_popup(editor, "Schematic", "float", lambda: view()[1])
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})

    for kind, window, types, pin_kind in (("geometry", "Geometry Graph", ("float", "math"), "float"), ("texture", "Texture Graph", ("perlin", "blend"), "rgba")):
        asset = f"pins {kind}"
        step(editor, f"create_graph_{'mesh' if kind == 'geometry' else 'texture'}", {"scene_name": scene, "name": asset})
        editor.call(f"open_{kind}_graph_window", {"scene_name": scene, ("graph_mesh" if kind == "geometry" else "graph_texture"): asset})
        editor.call("set_window_layout", {"placements": [{"window": window}]})
        source, sink = (step(editor, f"{kind}_graph_add_node", {"type": type_name})["id"] for type_name in types)
        step(editor, f"{kind}_graph_connect", {"source_node_id": source, "source_slot": 0, "sink_node_id": sink, "sink_slot": 0})
        for node_id, x in ((source, 0.0), (sink, 700.0)):
            step(editor, f"{kind}_graph_set_node_layout", {"node_id": node_id, "position": [x, 0.0]})
        editor.wait_frames(10)
        hidden_nodes = lambda kind=kind: (editor.call(f"{kind}_graph_set_view", {"zoom": 0.6})["hidden_node_ids"], editor.wait_frames(3))[0]
        hidden_nodes()  # the zoom the checks read the canvas at
        check_pin_popup(editor, window, pin_kind, hidden_nodes)
        editor.call("set_window_visibility", {"title": window, "visible": False})
    check_seed_pin_kind(editor, scene)
    check_shape_pin_kinds(editor)
    editor.call("set_window_layout", {"placements": [{"window": "Render Graph"}]})
    editor.wait_frames(10)  # its layout and the framing
    check_pin_popup(editor, "Render Graph", "viewport texture")
    editor.call("set_window_visibility", {"title": "Render Graph", "visible": False})
    editor.close(scene)
    open_window(editor, first_scene)


def check_connection_scale(editor, work, count):
    """The cost of count walls in rows, each connected to the one before it."""
    scene = create_scene(editor)
    side = int(count ** 0.5) + 1
    walls = [("architecture.wall", f"wall {i}", [6.0 * (i % side), 0.0, 6.0 * (i // side)], {}) for i in range(count)]
    ids = [node for first in range(0, count, 500) for node in place(editor, scene, *walls[first:first + 500])]
    calls = [{"tool": "set_item_property", "arguments": {"item_id": ids[i], "property": "Kit_piece.attachment", "value": attachment_text(editor, scene, ids[i], "start", ids[i - 1], "end")}}
             for i in range(count) if i % side != 0]
    for first in range(0, len(calls), 500):
        step(editor, "batch", {"calls": calls[first:first + 500]})
    listing = lambda: editor.call("get_schematic", {"scene_name": scene, "include_nodes": False})
    reply = listing()
    check(f"the {count} walls have their connections", len(reply["connections"]) == len(calls), str(len(reply["connections"])))
    path = os.path.join(work, "connection_scale.glb")
    editor.save(scene, path)
    editor.close(scene)
    scene, load_ms = timed(lambda: load(editor, path))
    reply = listing()
    check("a load has them", len(reply["connections"]) == len(calls), str(len(reply["connections"])))
    print(f"MEASURE: {count} walls, {len(calls)} connections: load {load_ms:.0f} ms, then the first update {reply['last_update']}")
    ids = {p["name"]: p["id"] for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"]}
    step(editor, "level_remove_connection", {"scene_name": scene, "node_id": ids["wall 5"], "connector": "start"})
    print(f"MEASURE: one connection removed: {listing()['last_update']}")
    step(editor, "undo")
    print(f"MEASURE: its undo: {listing()['last_update']}")

    def frame_ms(label):
        editor.wait_frames(10)
        latest = editor.call("get_frame_ticks", {"max_count": 1})["latest_tick"]
        editor.wait_frames(120)
        ticks = sorted(tick[2] for tick in editor.call("get_frame_ticks", {"after_tick": latest})["ticks"])
        print(f"MEASURE: {count} walls, {label}: median frame {ticks[len(ticks) // 2]:.2f} ms", flush=True)

    editor.call("set_window_layout", {"placements": [{"window": "$primary_viewport"}]})
    frame_ms("no Schematic window")
    editor.call("set_window_layout", {"placements": [{"window": "$primary_viewport"}, {"window": "Schematic", "target": "$primary_viewport", "direction": "left", "fraction": 0.7}]})
    latest = editor.call("get_frame_ticks", {"max_count": 1})["latest_tick"]
    open_window(editor, scene)
    ticks = [tick[2] for tick in editor.call("get_frame_ticks", {"after_tick": latest})["ticks"]]
    print(f"MEASURE: the longest frame of the opening: {max(ticks):.0f} ms")
    frame_ms("all in view")
    open_window(editor, scene, scene_node_id=ids["wall 5"])
    editor.call("schematic_set_view", {"scene_name": scene, "zoom": 1.0})
    frame_ms("at zoom 1, nearly all out of view")
    latest = editor.call("get_frame_ticks", {"max_count": 1})["latest_tick"]
    step(editor, "level_remove_connection", {"scene_name": scene, "node_id": ids["wall 5"], "connector": "start"})
    editor.wait_frames(5)
    ticks = [tick[2] for tick in editor.call("get_frame_ticks", {"after_tick": latest})["ticks"]]
    print(f"MEASURE: the longest frame of a removed connection: {max(ticks):.0f} ms")
    editor.close(scene)


def check_handles(editor, work):
    """The handle nodes (doc/editor/schematic_view.md "Handle nodes"): from the palette to a wall that follows the pointer."""
    import curve_verify as cv  # noqa: E402 - frames the camera from the viewport's real size
    import level_tools_verify as ltv  # noqa: E402 - the motion that a pointer drag is
    images = os.path.join(pav.REPO_ROOT, "logs")
    first_scene = editor.scene_names()[0]
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
    scene = create_scene(editor)
    title = next(v for v in editor.call("get_viewports")["viewports"] if v["scene"] == scene)["title"]
    wall, block = place(editor, scene, ("architecture.wall", "wall", [0.0, 0.0, 0.0], {}), ("basic.block", "block", [6.0, 0.0, 0.0], {}))

    def handles(**arguments):
        return editor.call("schematic_get_handles", {"scene_name": scene, **arguments})

    def handle(node_id, **arguments):
        return next(h for h in handles(**arguments)["handles"] if h["node_id"] == node_id)

    def height(name="wall"):
        return next(p for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"] if p["name"] == name)["world_aabb"]["max"][1]

    def set_node(node_id, **parameters):
        step(editor, "schematic_set_parameter", {"scene_name": scene, "node_id": node_id, "parameters": parameters})

    def warnings(node_id):
        return next(n for n in Schematic(editor, scene).nodes if n["id"] == node_id).get("warnings", [])

    def script(node_id, action="drag", **arguments):
        reply = editor.call("schematic_drag_handle", {"scene_name": scene, "node_id": node_id, "action": action, **arguments})
        editor.wait_idle()
        return reply

    def near(a, b, tolerance=1.0e-3):
        return all(abs(x - y) < tolerance for x, y in zip(a, b)) if isinstance(a, list) else abs(a - b) < tolerance

    # The user's path: palette, a drop of the wall on the anchor row, a link, the handle in the view.
    trees = [w["display_name"] for w in editor.call("get_imgui_windows")["windows"] if w["display_name"].startswith("Scene Hierarchy")]
    tree = next(t for t in trees if any(i["shown"] == "wall" for i in window_items(editor, t)))
    layout = [
        {"window": title}, {"window": "Schematic", "target": title, "direction": "left", "fraction": 0.6},
        {"window": tree, "target": title, "direction": "down", "fraction": 0.5}, {"window": "Schematic Palette", "target": "Schematic", "direction": "down", "fraction": 0.3}]
    editor.call("set_window_layout", {"placements": layout})
    open_window(editor, scene)
    editor.call("schematic_select_nodes", {"scene_name": scene, "node_ids": []})
    depth = undo_depth(editor)
    editor.call("imgui_click", {"window": "Schematic Palette", "label": "Handles"})
    editor.wait_frames(3)
    editor.call("imgui_click", {"window": "Schematic Palette", "label": "Distance Handle"})
    editor.wait_idle()
    listed = handles()["handles"]
    check("a click in the palette adds a handle node, one entry", len(listed) == 1 and undo_depth(editor) == depth + 1, str(listed))
    node = listed[0]["node_id"]
    for _ in range(2):
        editor.call("imgui_click", {"window": "Schematic Palette", "label": "Distance Handle"})
        editor.wait_idle()
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_palette_places.png")})
    placed = [n["position"] for n in Schematic(editor, scene).nodes]
    check("nodes of the palette lie on no other node", len(placed) == 5 and all(abs(a[0] - b[0]) >= 200.0 or abs(a[1] - b[1]) >= 200.0 for i, a in enumerate(placed) for b in placed[:i]), str(placed))
    for _ in range(2):
        step(editor, "undo")
    open_window(editor, scene)
    row = next(i for i in window_items(editor, "Schematic") if "(drop node)" in i["shown"])
    start = item_center(editor, "wall", window=tree)
    editor.call("mouse_drag", {"from": list(start), "to": [row["center_x"], row["center_y"]], "frames": 12})
    editor.wait_idle()
    check("the wall dropped from the hierarchy is the anchor, one entry", handle(node)["anchor_id"] == wall and undo_depth(editor) == depth + 2, str(handle(node)))
    step(editor, "undo")
    check("its undo leaves none", handle(node)["anchor_id"] is None and handle(node)["anchor_uid"] == "")
    editor.call("select_items", {"scene_name": scene, "ids": [wall]})
    editor.wait_frames(3)
    x, y = item_center(editor, "Use Selected")
    editor.call("mouse_click", {"x": x, "y": y})
    editor.wait_idle()
    check("Use Selected takes the selected scene node", handle(node)["anchor_id"] == wall, str(handle(node)))
    editor.call("set_window_layout", {"placements": [{"window": "Schematic"}, {"window": "Node Properties", "target": "Schematic", "direction": "right", "fraction": 0.4}]})
    open_window(editor, scene)
    editor.call("select_items", {"scene_name": scene, "ids": [block]})
    editor.call("schematic_select_nodes", {"scene_name": scene, "node_ids": [node]})
    editor.wait_frames(5)
    depth = undo_depth(editor)
    clear = max((i for i in window_items(editor, "Node Properties") if "clear" in i["shown"]), key=lambda i: i["center_y"])  # the anchor is the last row
    editor.call("mouse_click", {"x": clear["center_x"], "y": clear["center_y"]})
    editor.wait_idle()
    check("Node Properties has the anchor too: its x clears it, one entry", handle(node)["anchor_id"] is None and undo_depth(editor) == depth + 1, str(handle(node)))
    step(editor, "undo")
    check("whose undo gives the anchor back", handle(node)["anchor_id"] == wall)
    editor.call("set_window_layout", {"placements": layout})
    drive(editor, scene, node, "wall", "height")
    check("the wall has the value of the node", near(height(), 1.0), str(height()))
    set_node(node, value=2.0)
    editor.call("select_items", {"scene_name": scene, "ids": []})

    def frame(eye=(4.0, 4.0, 9.0), center=(0.0, 1.0, 0.0)):
        view = cv.frame_camera(editor, scene, list(eye), list(center), [[center[0] + x, center[1] + y, center[2]] for x in (-1.0, 1.0) for y in (-1.0, 3.0)])
        editor.call("set_gizmo_visibility", {"translate": False, "rotate": False, "scale": False})
        return view

    def point_to(position):
        editor.call("mouse_wheel", {"x": round(position[0]), "y": round(position[1]), "dy": 0.0})
        editor.wait_frames(3)

    def pull(view, node_id, meters, **more):
        """Holds a drag of the handle; the motion along its direction that the pixels are."""
        at = handle(node_id, viewport=view["title"])
        point_to(at["window_position"])
        begin = [round(c) for c in at["window_position"]]
        end = [round(c) for c in ltv.window_point(view, [at["position"][i] + meters * at["direction"][i] for i in range(3)])]
        editor.call("mouse_drag", {"from": begin, "to": end, "frames": 8, "hold": True, **more})
        editor.wait_idle()
        return ltv.pointer_motion_along(view, begin, end, at["position"], at["direction"])

    def move(position):
        editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": round(position[0]), "y": round(position[1])}]})
        editor.wait_idle()

    view = frame()
    shown = handle(node, viewport=view["title"])
    check("the view shows the handle at the top of the wall", shown["shown"] and near(shown["position"], [0.0, 2.0, 0.0]) and near(shown["direction"], [0.0, 1.0, 0.0]) and shown["problem"] is None, str(shown))
    point_to(shown["window_position"])
    state = handles()
    check("the pointer on it hovers it, with its value", state["hovered"] == node and "2.000 m" in (state["readout"] or {}).get("value", ""), str(state["readout"]))
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_handle_hover.png")})

    before, depth = shown_state(editor, scene), undo_depth(editor)
    motion = pull(view, node, 0.6)
    held, value = shown_state(editor, scene), handle(node)["value"]
    top, depth_held = height(), undo_depth(editor)
    check("a held drag moves the value, the wall and the handle", near(value, 2.0 + motion, 0.11) and near(top, value) and near(handle(node)["position"][1], value) and depth_held == depth, f"{motion}, {value}, {top}")
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_handle_drag.png")})
    steps = []
    at = handle(node, viewport=view["title"])["window_position"]
    for dy in (-10, -20, -30, -40):
        move([at[0], at[1] + dy])
        steps.append((handle(node)["value"], height()))
    check("the wall follows at every step", all(near(v, h) for v, h in steps) and len({v for v, _ in steps}) >= 3, str(steps))
    held = shown_state(editor, scene)
    release(editor)
    after = shown_state(editor, scene)
    check("the release keeps what shows, in one entry", after == held and undo_depth(editor) == depth + 1, difference(held, after))
    step(editor, "undo")
    check("the undo gives the start back", shown_state(editor, scene) == before, difference(before, shown_state(editor, scene)))
    step(editor, "redo")
    check("the redo the release", shown_state(editor, scene) == after)
    step(editor, "undo")

    def ended(label, end, expected=None, entries=0):
        start, count = shown_state(editor, scene), undo_depth(editor)
        pull(view, node, 0.6)
        moved = height() > 2.05
        end()
        editor.wait_idle()
        editor.wait_frames(3)
        move([at[0], at[1] - 60])
        release(editor)
        state = shown_state(editor, scene)
        check(f"{label} mid-drag gives the start back and records nothing of it", moved and (state == start if expected is None else expected()) and undo_depth(editor) == count + entries,
              f"moved {moved}, {undo_depth(editor) - count} entries: {difference(start, state)}")

    ended("Escape", lambda: editor.call("key_press", {"key": "escape"}))
    show = lambda visible: editor.call("level_set_piece_handle_visualization", {"show": visible, "viewport": view["title"]})
    ended("the view's Parameter Handles switched off", lambda: show(False))
    check("the view shows and hovers no handle then", not handle(node, viewport=view["title"])["shown"])
    show(True)
    ended("a mesh component mode", lambda: editor.call("set_mesh_component_mode", {"mode": "face"}))
    editor.call("set_mesh_component_mode", {"mode": "object"})
    ended("an MCP edit", lambda: editor.call("set_item_property", {"item_id": wall, "property": SHOWN, "value": True}), entries=1)
    ended("an undo", lambda: editor.call("undo"), entries=-1)
    ended("the removal of the node", lambda: editor.call("schematic_remove_node", {"scene_name": scene, "node_id": node}), expected=lambda: not handles()["handles"], entries=1)
    step(editor, "undo")
    check("the undo of the removal brings the handle and its anchor back", handle(node)["anchor_id"] == wall and near(height(), 2.0))
    ended("the removal of the anchor", lambda: editor.call("delete_nodes", {"scene_name": scene, "ids": [wall]}), expected=lambda: handle(node)["anchor_id"] is None, entries=1)
    gone = handle(node, viewport=view["title"])
    check("a handle without its anchor is not shown and says so", not gone["shown"] and "not in the scene" in gone["problem"] and any("not in the scene" in w for w in warnings(node)), str(gone))
    step(editor, "undo")
    check("the undo of the removal puts it back on the anchor", handle(node)["anchor_id"] == wall and near(handle(node)["position"], [0.0, 2.0, 0.0]), str(handle(node)))

    # Copies.
    uid = handle(node)["anchor_uid"]
    editor.call("clipboard_copy_nodes", {"scene_name": scene, "node_ids": [wall]})
    step(editor, "clipboard_paste", {"scene_name": scene})
    check("a copy of the anchor leaves the handle at the original", handle(node)["anchor_id"] == wall and handle(node)["anchor_uid"] == uid)
    step(editor, "undo")
    open_window(editor, scene)
    editor.call("schematic_select_nodes", {"scene_name": scene, "node_ids": [node]})
    editor.wait_frames(3)
    step(editor, "schematic_clipboard", {"scene_name": scene, "action": "duplicate"})
    copies = [h for h in handles()["handles"] if h["node_id"] != node]
    check("a copy of the node has the same anchor", len(copies) == 1 and copies[0]["anchor_id"] == wall, str(copies))
    step(editor, "undo")
    editor.call("set_window_visibility", {"title": "Schematic", "visible": False})

    # The tool, snap and range.
    depth = undo_depth(editor)
    reply = script(node, offset=0.37)
    check("a scripted drag is one entry", near(reply["value"], 2.37) and near(height(), 2.37) and undo_depth(editor) == depth + 1, str(reply))
    step(editor, "undo")
    values = [script(node, offset=0.37, snap=0.25, release=False)["value"], script(node, "move", offset=0.37, snap=0.1, snap_mode="relative")["value"], script(node, "move", offset=500.0)["value"], script(node, "move", offset=-500.0)["value"]]
    script(node, "cancel")
    check("it snaps absolute and relative, and holds the range", near(values, [2.25, 2.4, 100.0, 0.0]), str(values))
    check("its cancel gives the start back", near(height(), 2.0) and undo_depth(editor) == depth)
    set_node(node, value=2.1, snap=0.5)
    view = frame()
    editor.call("inject_input_events", {"events": [{"type": "key", "keycode": "left_control", "pressed": True, "modifiers": ["ctrl"]}]})
    pull(view, node, 0.7, modifiers=["ctrl"])
    snapped = handle(node)["value"]
    editor.call("key_press", {"key": "escape"})
    release(editor)
    editor.call("inject_input_events", {"events": [{"type": "key", "keycode": "left_control", "pressed": False}]})
    pull(view, node, 0.7)
    free = handle(node)["value"]
    editor.call("key_press", {"key": "escape"})
    release(editor)
    on_step = lambda v: near(v / 0.5, round(v / 0.5), 1.0e-3)
    check("the node's own snap step holds with the Move tool's snap on, Ctrl turns it over", on_step(snapped) != on_step(free), f"{snapped}, {free}")
    set_node(node, value=2.0, snap=0.0)

    # A linked origin that the handle's own value moves: the pointer mapping stays that of the press.
    vector = add_value(editor, scene, "vector", {}, [-900.0, 500.0])
    connect(editor, scene, node, vector, 1)
    top_node = add_value(editor, scene, "handle_distance", {"anchor": uid, "value": 0.5, "axis": [1.0, 0.0, 0.0]}, [-600.0, 500.0])
    connect(editor, scene, vector, top_node, slot_of(next(n for n in Schematic(editor, scene).nodes if n["id"] == top_node), "origin"))
    check("a linked origin places the handle on top of the wall", near(handle(top_node)["position"], [0.5, 2.0, 0.0]), str(handle(top_node)))
    script(node, offset=1.0, release=False)
    check("and it moves with the wall mid-drag", near(handle(top_node)["position"], [0.5, 3.0, 0.0]), str(handle(top_node)))
    script(node, "cancel")
    itself = add_value(editor, scene, "float", {"value": 1.0}, [-1200.0, 700.0])  # at 0 the linked handle would be at the place of the other one
    text = refused(editor, "schematic_connect", {"scene_name": scene, "source_node_id": vector, "source_slot": 0, "sink_node_id": node, "sink_slot": slot_of(next(n for n in Schematic(editor, scene).nodes if n["id"] == node), "origin")})
    check("its own value cannot feed its origin inside the graph", "cycle" in text, text)

    # A linked value takes no drag and says why.
    connect(editor, scene, itself, top_node, 0)
    view = frame()
    linked = handle(top_node, viewport=view["title"])
    point_to(linked["window_position"])
    state, depth = handles(), undo_depth(editor)
    check("a handle whose value is linked says so on hover", state["hovered"] == top_node and "Driven by Float.value" in str(state["readout"]), str(state["readout"]))
    pull(view, top_node, 0.5)
    release(editor)
    check("and takes no drag", handle(top_node)["value"] == linked["value"] and undo_depth(editor) == depth and "Driven" in refused(editor, "schematic_drag_handle", {"scene_name": scene, "node_id": top_node, "offset": 0.5}))
    step(editor, "schematic_remove_node", {"scene_name": scene, "node_id": top_node})

    # Frames and values with a defined result.
    step(editor, "set_node_transform", {"scene_name": scene, "node_id": block, "translation": [6.0, 0.0, 0.0], "scale": [1.0, 2.0, -1.0]})
    block_uid = editor.call("get_node_details", {"scene_name": scene, "node_id": block}).get("uid") or next(p["uid"] for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"] if p["id"] == block)
    scaled = add_value(editor, scene, "handle_distance", {"anchor": block_uid, "value": 1.0}, [-600.0, 900.0])
    at_scaled = handle(scaled)
    check("a scaled anchor scales the way of the grip", near(at_scaled["position"], [6.0, 2.0, 0.0]) and near(at_scaled["world_per_unit"], 2.0), str(at_scaled))
    check("a drag of it is in meters of the world", near(script(scaled, offset=1.0)["value"], 1.5))
    set_node(scaled, axis=[0.0, 0.0, 1.0], value=1.0)
    check("a mirrored anchor mirrors the direction", near(handle(scaled)["direction"], [0.0, 0.0, -1.0]) and near(script(scaled, offset=0.25)["value"], 1.25), str(handle(scaled)))
    output = lambda: next(n for n in Schematic(editor, scene).nodes if n["id"] == scaled)["output_payloads"][0].get("value")
    for label, parameters, words, has_output in (
            ("a zero axis", {"axis": [0.0, 0.0, 0.0]}, "axis", True), ("a value that is not finite", {"value": None}, "not finite", False),
            ("an origin that is not finite", {"origin": [None, 0.0, 0.0]}, "not finite", True), ("zero meters per unit", {"meters_per_unit": 0.0}, "zero", True)):
        set_node(scaled, **parameters)
        found = handle(scaled)
        check(f"{label} leaves no handle, with a warning", words in (found["problem"] or "") and any(words in w for w in warnings(scaled)) and (output() is not None) == has_output
              and refused(editor, "schematic_drag_handle", {"scene_name": scene, "node_id": scaled, "offset": 0.5}) != "", f"{found['problem']}, {warnings(scaled)}, {output()}")
        step(editor, "undo")
    set_node(scaled, min=5.0, max=1.0)
    check("min above max is no range, with a warning", near(output(), 1.25) and any("Min is above max" in w for w in warnings(scaled)) and near(script(scaled, offset=20.0)["value"], 21.25), f"{output()}, {warnings(scaled)}")
    step(editor, "undo")
    step(editor, "undo")

    # A piece handle at the same spot wins.
    set_node(node, value=2.0)
    editor.call("select_items", {"scene_name": scene, "ids": [wall]})
    view = frame()
    pieces = editor.call("level_get_piece_handles", {"scene_name": scene, "viewport": view["title"]})
    own = next((h for h in pieces["handles"] if h["parameter"] == "length"), None)
    if check("the wall has a handle for its length", own is not None, str([(h["parameter"], h["side"]) for h in pieces["handles"]])):
        same = add_value(editor, scene, "handle_distance", {"value": 0.0, "origin": own["position"]}, [-600.0, 1200.0])
        point_to(own["window_position"])
        piece_hover = editor.call("level_get_piece_handles", {"scene_name": scene, "viewport": view["title"]})["hovered"]
        check("a piece handle at the same spot wins", piece_hover is not None and handles()["hovered"] is None, f"{piece_hover}, {handles()['hovered']}")
        editor.call("select_items", {"scene_name": scene, "ids": []})
        point_to([own["window_position"][0] + 1, own["window_position"][1]])
        check("and without it the schematic's is hovered", handles()["hovered"] == same, str(handles()["hovered"]))
        step(editor, "schematic_remove_node", {"scene_name": scene, "node_id": same})
    editor.call("select_items", {"scene_name": scene, "ids": []})

    # An anchor that the value moves: a block, twice as high as made, that stands on the wall. The motion counts from the press, not from where the grip went.
    depth = undo_depth(editor)
    step(editor, "level_connect_pieces", {"scene_name": scene, "node_id": block, "connector": "base", "to_piece_id": wall, "to_connector": "top"})
    rider = add_value(editor, scene, "handle_distance", {"anchor": block_uid, "value": 2.0, "origin": [0.0, -1.0, 0.0], "snap": 0.001}, [-600.0, 1500.0])
    drive(editor, scene, node, "wall", "height", "schematic_disconnect")
    drive(editor, scene, rider, "wall", "height")
    grip = handle(rider)["position"][1]
    view = frame(center=(0.0, 2.0, 0.0))
    motion = pull(view, rider, 0.4)
    first = (handle(rider)["value"], height(), handle(rider)["position"][1])
    pressed = handle(rider, viewport=view["title"])["window_position"]
    move([pressed[0], pressed[1] - 120])
    far = (handle(rider)["value"], handle(rider)["position"][1])
    editor.wait_frames(20)
    check("a value that moves its own anchor stays with a pointer that rests", (handle(rider)["value"], handle(rider)["position"][1]) == far, f"{far}")
    editor.call("key_press", {"key": "escape"})
    release(editor)
    check("its drag is the pointer's motion since the press, and its grip is where the values say", near(first[0], 2.0 + 0.5 * motion, 0.02) and near(first[1], first[0]) and near(first[2] - grip, 3.0 * (first[0] - 2.0), 3.0e-3),
          f"{motion}, {first}, {grip}")
    check("and its Escape gives all back", near(height(), 2.0) and near(handle(rider)["position"][1], grip))
    for _ in range(undo_depth(editor) - depth):
        step(editor, "undo")
    check("the undo of it all leaves the first handle driving", [h["node_id"] for h in handles()["handles"]] == [node, scaled] and near(height(), 2.0), str(handles()["handles"]))

    # Two views of the scene: each hovers its own, and a drag in one shows in both.
    view = frame()
    point_to([view["x"] + 0.5 * view["width"], view["y"] + 0.9 * view["height"]])
    editor.call("key_press", {"key": "f1"})
    editor.wait_idle()
    second = next(v["title"] for v in editor.call("get_viewports")["viewports"] if v["scene"] == scene and v["title"] != view["title"])
    editor.call("set_window_layout", {"placements": [{"window": view["title"]}, {"window": second, "target": view["title"], "direction": "right", "fraction": 0.5}]})
    editor.wait_frames(10)
    places = [handle(node, viewport=name) for name in (view["title"], second)]
    check("both views of the scene show the handle, each at its place", all(p["shown"] for p in places) and places[0]["window_position"][0] + 100 < places[1]["window_position"][0], str(places))
    x, y = (round(c) for c in places[1]["window_position"])
    point_to([x, y])
    check("the second view hovers it", handles()["hovered"] == node, str(handles()["hovered"]))
    editor.call("mouse_drag", {"from": [x, y], "to": [x, y - 60], "frames": 8, "hold": True})
    editor.wait_idle()
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_handle_views.png")})
    grips = [handle(node, viewport=name)["window_position"][1] for name in (view["title"], second)]
    check("a drag in it moves the handle in both", handle(node)["value"] > 2.2 and all(grip < p["window_position"][1] - 20 for grip, p in zip(grips, places)), f"{grips}")
    editor.call("key_press", {"key": "escape"})
    release(editor)
    check("Escape gives the start back", near(height(), 2.0), str(height()))
    depth = undo_depth(editor)
    editor.call("mouse_drag", {"from": [x, y], "to": [x, y - 60], "frames": 8, "hold": True})
    editor.call("set_window_visibility", {"title": second, "visible": False})
    editor.wait_frames(5)
    hidden = (height(), handles()["dragging"], undo_depth(editor) - depth)
    release(editor)
    check("a view that is hidden mid-drag ends it as a release does", hidden[0] > 2.2 and hidden[1:] == (None, 1) and undo_depth(editor) == depth + 1 and near(height(), hidden[0]), str(hidden))
    step(editor, "undo")

    # A view of another scene, and a play.
    other = create_scene(editor)
    viewports = {v["scene"]: v["title"] for v in editor.call("get_viewports")["viewports"]}
    check("a view of another scene shows none of them", not handle(node, viewport=viewports[other])["shown"])
    editor.close(other)
    view = frame()
    step(editor, "physics_play", {"scene_name": scene})
    editor.wait_frames(2)
    point_to(handle(node, viewport=view["title"])["window_position"])
    playing = handles()
    text = refused(editor, "schematic_drag_handle", {"scene_name": scene, "node_id": node, "offset": 0.5})
    before_pull = handle(node)["value"]
    pull(view, node, 0.5)
    release(editor)
    check("while the scene plays a handle takes no drag and says so on hover", "play" in text.lower() and "play" in str(playing["readout"]).lower() and handle(node)["value"] == before_pull, f"{text}, {playing['readout']}")
    step(editor, "physics_stop", {"scene_name": scene, "result": "revert"})

    # A held drag and a play, a save and a load, a close.
    script(node, offset=0.5, release=False)
    text = refused(editor, "physics_play", {"scene_name": scene})
    check("a play is refused while a handle is dragged", "in progress" in text and near(height(), 2.5), text)
    script(node, "release")
    path = os.path.join(work, "handles.glb")
    saved = [(h["name"], h["value"], h["anchor_name"], h["position"]) for h in handles()["handles"]]
    editor.save(scene, path)
    loaded = load(editor, path)
    found = [(h["name"], h["value"], h["anchor_name"], h["position"]) for h in editor.call("schematic_get_handles", {"scene_name": loaded})["handles"]]
    check("a saved scene has the handle at its anchor again", found == saved and saved[0][2] == "wall", f"{found}, {saved}")
    editor.close(loaded)
    view = frame()
    pull(view, node, 0.4)
    editor.close(scene)
    release(editor)
    check("a scene closes during a drag of a handle", scene not in editor.scene_names())
    open_window(editor, first_scene)


class Handle_scene:
    """A new scene, a view of it, and the pointer on the handles of its handle nodes."""

    def __init__(self, editor, *pieces):
        self.editor = editor
        self.first_scene = editor.scene_names()[0]
        editor.call("set_window_visibility", {"title": "Schematic", "visible": False})
        self.scene = create_scene(editor)
        self.ids = dict(zip([piece[1] for piece in pieces], place(editor, self.scene, *pieces)))
        self.uids = {p["name"]: p["uid"] for p in self.pieces()}
        self.view = None

    def pieces(self):
        return self.editor.call("level_get_pieces", {"scene_name": self.scene})["pieces"]

    def height(self, name="wall"):
        return next(p for p in self.pieces() if p["name"] == name)["world_aabb"]["max"][1]

    def handles(self, **arguments):
        return self.editor.call("schematic_get_handles", {"scene_name": self.scene, **arguments})

    def handle(self, node_id, **arguments):
        return next(h for h in self.handles(**arguments)["handles"] if h["node_id"] == node_id)

    def graph_node(self, node_id):
        return next(n for n in Schematic(self.editor, self.scene).nodes if n["id"] == node_id)

    def set(self, node_id, **parameters):
        step(self.editor, "schematic_set_parameter", {"scene_name": self.scene, "node_id": node_id, "parameters": parameters})

    def script(self, node_id, action="drag", **arguments):
        reply = self.editor.call("schematic_drag_handle", {"scene_name": self.scene, "node_id": node_id, "action": action, **arguments})
        self.editor.wait_idle()
        return reply

    def frame(self, eye, center, reach=1.5):
        import curve_verify as cv  # noqa: E402 - frames the camera from the viewport's real size
        self.view = cv.frame_camera(self.editor, self.scene, list(eye), list(center),
                                    [[center[0] + x, center[1] + y, center[2] + z] for x in (-reach, reach) for y in (-reach, reach) for z in (-reach, reach)])
        self.editor.call("set_gizmo_visibility", {"translate": False, "rotate": False, "scale": False})

    def pixel(self, point):
        import level_tools_verify as ltv  # noqa: E402
        return [round(c) for c in ltv.window_point(self.view, point)]

    def hover(self, node_id):
        at = self.handle(node_id, viewport=self.view["title"])["window_position"]
        self.editor.call("mouse_wheel", {"x": round(at[0]), "y": round(at[1]), "dy": 0.0})
        self.editor.wait_frames(3)
        return self.handles()

    def press(self, node_id):
        """Holds the button on the handle's grip; the pixel of the press. The first move only begins the drag."""
        self.hover(node_id)
        at = [round(c) for c in self.handle(node_id, viewport=self.view["title"])["window_position"]]
        self.editor.call("mouse_drag", {"from": at, "to": at, "frames": 2, "hold": True})
        self.editor.wait_idle()
        return at

    def move(self, pixel):
        self.editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": round(pixel[0]), "y": round(pixel[1])}]})
        self.editor.wait_idle()

    def escape(self):
        self.editor.call("key_press", {"key": "escape"})
        release(self.editor)

    def control(self, pressed):
        self.editor.call("inject_input_events", {"events": [{"type": "key", "keycode": "left_control", "pressed": pressed, "modifiers": ["ctrl"] if pressed else []}]})
        self.editor.wait_idle()

    def close(self):
        self.editor.close(self.scene)
        open_window(self.editor, self.first_scene)


def is_near(a, b, tolerance=1.0e-3):
    return all(abs(x - y) < tolerance for x, y in zip(a, b)) if isinstance(a, (list, tuple)) else abs(a - b) < tolerance


def check_handle_angle(editor, work):
    """The node handle_angle: an arc whose drag counts the turns."""
    images = os.path.join(pav.REPO_ROOT, "logs")
    s = Handle_scene(editor, ("architecture.wall", "wall", [0.0, 0.0, 0.0], {}), ("basic.block", "block", [8.0, 0.0, 0.0], {}))
    scene = s.scene
    node = add_value(editor, scene, "handle_angle", {"anchor": s.uids["wall"], "origin": [0.0, 1.0, 1.0], "axis": [0.0, 0.0, 1.0], "value": 90.0, "min": 0.0, "max": 720.0}, [-900.0, 0.0])
    share = add_value(editor, scene, "math", {"operation": 2, "b": 0.0125}, [-600.0, 0.0])  # a wall 1.125 m high at 90 degrees
    connect(editor, scene, node, share)
    drive(editor, scene, share, "wall", "height")
    s.frame([1.0, 2.0, 9.0], [0.0, 1.0, 1.0])

    def at_angle(node_id, degrees):
        """The pixel of the arc at the angle."""
        h = s.handle(node_id)
        a = math.radians(degrees)
        return s.pixel([h["start"][i] + math.cos(a) * h["axis_u"][i] + math.sin(a) * h["axis_v"][i] for i in range(3)])

    shown = s.handle(node, viewport=s.view["title"])
    check("the grip is on the arc at the angle", shown["shown"] and is_near(shown["position"], [0.0, 2.0, 1.0]) and is_near(shown["direction"], [0.0, 0.0, 1.0]), str(shown))
    state = s.hover(node)
    check("the pointer on it hovers it, with degrees", state["hovered"] == node and "90.0 deg" in (state["readout"] or {}).get("value", ""), str(state["readout"]))

    before, depth = shown_state(editor, scene), undo_depth(editor)
    s.press(node)
    values = []
    for degrees in range(90, 541, 30):
        s.move(at_angle(node, degrees))
        values.append((degrees, s.handle(node)["value"], s.height()))
    check("a drag round more than one turn counts it, and the wall follows at every step", all(abs(d - v) < 1.5 and is_near(h, max(0.0125 * v, 0.0), 0.01) for d, v, h in values[1:]), str(values))
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_handle_angle_drag.png")})
    for degrees in range(540, 781, 30):
        s.move(at_angle(node, degrees))
    limit = s.handle(node)["value"]
    for degrees in range(780, 689, -30):
        s.move(at_angle(node, degrees))
    check("it stops at max, and comes back as far as the pointer went over", limit == 720.0 and abs(s.handle(node)["value"] - 690.0) < 1.5, f"{limit}, {s.handle(node)['value']}")
    for degrees in range(690, -61, -30):
        s.move(at_angle(node, degrees))
    check("and at min", s.handle(node)["value"] == 0.0, str(s.handle(node)["value"]))
    for degrees in range(-60, 181, 30):
        s.move(at_angle(node, degrees))
    held = shown_state(editor, scene)
    check("no entry before the release", undo_depth(editor) == depth)
    release(editor)
    check("the release keeps what shows, in one entry", shown_state(editor, scene) == held and undo_depth(editor) == depth + 1 and abs(s.handle(node)["value"] - 180.0) < 1.5, difference(held, shown_state(editor, scene)))
    step(editor, "undo")
    check("whose undo gives the start back", shown_state(editor, scene) == before, difference(before, shown_state(editor, scene)))
    s.press(node)
    s.move(at_angle(node, 150))
    moved = s.handle(node)["value"]
    s.escape()
    check("Escape gives it back too", moved > 140.0 and shown_state(editor, scene) == before and undo_depth(editor) == depth, str(moved))

    # The wrap of -180 to 180, and the center.
    s.set(node, value=170.0, min=-1000.0, max=1000.0)
    s.press(node)
    s.move(at_angle(node, 190))
    over = s.handle(node)["value"]
    center = s.pixel(s.handle(node)["start"])
    s.move(center)
    at_center = s.handle(node)["value"]
    s.escape()
    check("half a turn is no jump, and the center gives no step", abs(over - 190.0) < 1.5 and at_center == over, f"{over}, {at_center}")

    # Snap in degrees: the Rotate tool's 15, or the node's own.
    snapped = {}
    for snap, target in ((0.0, 170.0 + 28.0), (50.0, 170.0 + 48.0)):
        s.set(node, snap=snap, value=170.0)
        s.press(node)
        s.control(True)
        s.move(at_angle(node, target))
        snapped[snap] = s.handle(node)["value"]
        s.control(False)
        s.escape()
    check("Ctrl snaps to the Rotate tool's degrees, or to the node's own", is_near([snapped[0.0], snapped[50.0]], [195.0, 200.0]), str(snapped))
    s.set(node, snap=0.0, value=90.0)
    values = [s.script(node, offset=100.0, snap=45.0, release=False)["value"], s.script(node, "move", offset=100.0, snap=45.0, snap_mode="relative")["value"], s.script(node, "move", offset=-400.0)["value"]]
    s.script(node, "cancel")
    check("a scripted drag is in degrees", is_near(values, [180.0, 180.0, -310.0]), str(values))

    # Edge on: the arc is a line on the screen and the drag goes along it, the way the grip moves.
    for label, value, sign in (("near", 0.0, 1.0), ("far", 180.0, -1.0)):
        s.set(node, value=value)
        s.frame([9.0, 1.0, 1.0], [0.0, 1.0, 1.0])  # along the reference, across the axis
        h = s.handle(node, viewport=s.view["title"])
        start = s.press(node)
        up = s.pixel([h["position"][0], h["position"][1] + 0.5, h["position"][2]])
        s.move(up)
        turned = s.handle(node)["value"] - value
        s.escape()
        check(f"edge on to the arc a drag up turns the {label} side up", h["shown"] and abs(turned - sign * math.degrees(0.5)) < 1.5, f"{turned}, {start}, {up}")

    # A mirrored anchor.
    step(editor, "set_node_transform", {"scene_name": scene, "node_id": s.ids["block"], "translation": [8.0, 0.0, 0.0], "scale": [-1.0, 1.0, 1.0]})
    mirrored = add_value(editor, scene, "handle_angle", {"anchor": s.uids["block"], "origin": [0.0, 1.0, 1.0], "axis": [0.0, 0.0, 1.0], "min": 0.0, "max": 400.0}, [-900.0, 500.0])
    s.frame([8.0, 1.0, 10.0], [8.0, 1.0, 1.0])
    first = s.handle(mirrored)
    s.press(mirrored)
    s.move(s.pixel([8.0 - math.sqrt(0.5), 1.0 + math.sqrt(0.5), 1.0]))
    turned = s.handle(mirrored)["value"]
    s.escape()
    check("a mirrored anchor turns as its own points do, clockwise in the world", is_near(first["position"], [7.0, 1.0, 1.0]) and abs(turned - 45.0) < 1.5, f"{first['position']}, {turned}")
    for label, parameters, words in (("a zero axis", {"axis": [0.0, 0.0, 0.0]}, "axis is zero"), ("a reference along the axis", {"reference": [0.0, 0.0, 2.0]}, "along the axis"),
                                     ("a zero reference", {"reference": [0.0, 0.0, 0.0]}, "reference is zero"), ("a zero radius", {"radius": 0.0}, "radius")):
        s.set(mirrored, **parameters)
        problem = s.handle(mirrored)["problem"]
        check(f"{label} leaves no handle, with a warning", words in (problem or "") and problem in s.graph_node(mirrored).get("warnings", []), str(problem))
        step(editor, "undo")

    # A linked value, and a save and a load.
    number = add_value(editor, scene, "float", {"value": 30.0}, [-1200.0, 500.0])
    connect(editor, scene, number, mirrored)
    text = refused(editor, "schematic_drag_handle", {"scene_name": scene, "node_id": mirrored, "offset": 5.0})
    check("a linked value gives the angle and takes no drag", s.handle(mirrored)["value"] == 30.0 and "Driven by Float.value" in text, text)
    saved = [(h["type"], h["value"], h["anchor_name"], h["position"]) for h in s.handles()["handles"]]
    path = os.path.join(work, "handle_angle.glb")
    editor.save(scene, path)
    loaded = load(editor, path)
    found = [(h["type"], h["value"], h["anchor_name"], h["position"]) for h in editor.call("schematic_get_handles", {"scene_name": loaded})["handles"]]
    check("a saved scene has the angle handles again", found == saved and len(saved) == 2, f"{found}, {saved}")
    editor.close(loaded)
    s.close()


def check_handle_point(editor, work):
    """The node handle_point: a point dragged in a plane, or along an arm, whose components drive a wall."""
    images = os.path.join(pav.REPO_ROOT, "logs")
    s = Handle_scene(editor, ("architecture.wall", "wall", [0.0, 0.0, 0.0], {}), ("basic.block", "block", [12.0, 0.0, 0.0], {}))
    scene = s.scene
    start = [3.0, 2.0, 1.0]
    node = add_value(editor, scene, "handle_point", {"anchor": s.uids["wall"], "value": start, "min": [0.5, 0.5, -5.0], "max": [6.0, 6.0, 5.0]}, [-900.0, 0.0])
    parts = add_value(editor, scene, "components", {}, [-600.0, 0.0])
    connect(editor, scene, node, parts)
    pins = Schematic(editor, scene).node("wall")
    for slot, name in ((0, "length"), (1, "height")):
        step(editor, "schematic_connect", {"scene_name": scene, "source_node_id": parts, "source_slot": slot, "sink_node_id": pins["id"], "sink_slot": slot_of(pins, name)})
    size = lambda: [next(p for p in s.pieces() if p["name"] == "wall")["parameters"][name] for name in ("length", "height")]
    follows = lambda: is_near(size(), s.handle(node)["value"][:2])
    check("the components of the point drive two parameters of a wall", size() == [3.0, 2.0], str(size()))
    s.frame([4.0, 5.0, 11.0], [2.0, 1.5, 0.0], 3.0)
    shown = s.handle(node, viewport=s.view["title"])
    check("the point is shown at its place, with an arm for each axis", shown["shown"] and is_near(shown["position"], start) and sorted(shown["arm_window_positions"]) == ["x", "y", "z"], str(shown))
    state = s.hover(node)
    check("the pointer on it hovers it, with its place", state["hovered"] == node and "3.000, 2.000, 1.000 m" in (state["readout"] or {}).get("value", ""), str(state["readout"]))

    # Free: the plane of the view.
    before, depth = shown_state(editor, scene), undo_depth(editor)
    at = s.press(node)
    seen = []
    for i in range(1, 6):
        s.move([at[0] + 20 * i, at[1] - 16 * i])
        seen.append((s.handle(node, viewport=s.view["title"]), follows()))
    under = [abs(h["window_position"][0] - (at[0] + 20 * (i + 2))) + abs(h["window_position"][1] - (at[1] - 16 * (i + 2))) for i, (h, _) in enumerate(seen[1:])]
    check("a free drag keeps the point under the pointer, and the wall follows at every step", max(under) < 4.0 and all(ok for _, ok in seen), f"{under}, {[h['value'] for h, _ in seen]}")
    editor.call("capture_screenshot", {"path": os.path.join(images, "schematic_handle_point_drag.png")})
    held = shown_state(editor, scene)
    check("no entry before the release", undo_depth(editor) == depth)
    release(editor)
    check("the release keeps what shows, in one entry", shown_state(editor, scene) == held and undo_depth(editor) == depth + 1, difference(held, shown_state(editor, scene)))
    step(editor, "undo")
    check("whose undo gives the start back", shown_state(editor, scene) == before, difference(before, shown_state(editor, scene)))
    at = s.press(node)
    s.move([at[0] + 40, at[1] - 40])
    s.move([at[0] + 60, at[1] - 60])
    moved = s.handle(node)["value"]
    s.escape()
    check("Escape gives it back too", moved != start and shown_state(editor, scene) == before and undo_depth(editor) == depth, str(moved))

    def drag_to(world, arm=None, control=False):
        """The value of a drag by the mark, or an arm, that takes the point from its place to the world position; not recorded."""
        h = s.hover(node) and s.handle(node, viewport=s.view["title"])
        grab = [round(c) for c in (h["arm_window_positions"][arm] if arm else h["window_position"])]
        origin = s.pixel(h["position"])
        target = s.pixel(world)
        editor.call("mouse_wheel", {"x": grab[0], "y": grab[1], "dy": 0.0})
        editor.wait_frames(3)
        editor.call("mouse_drag", {"from": grab, "to": grab, "frames": 2, "hold": True})
        editor.wait_idle()
        if control:
            s.control(True)
        end = [grab[i] + target[i] - origin[i] for i in range(2)]
        s.move([grab[0] + 3, grab[1]])
        s.move(end)
        value = s.handle(node)["value"]
        if control:
            s.control(False)
        s.escape()
        return value

    # The arms, and the planes.
    along = {axis: drag_to([start[i] + (0.8 if i == index else 0.0) for i in range(3)], arm=axis) for index, axis in enumerate("xyz")}
    check("a drag of an arm goes along its axis alone", all(is_near(v[index], start[index] + 0.8, 0.12) and [v[i] for i in range(3) if i != index] == [start[i] for i in range(3) if i != index]
          for index, v in enumerate(along.values())), str(along))
    for plane, target in (("xz", [4.0, 2.0, 2.0]), ("xy", [4.0, 3.0, 1.0]), ("yz", [3.0, 3.0, 2.0])):
        s.set(node, plane=plane)
        s.frame([9.0, 5.0, 9.0], [2.0, 1.5, 0.0], 3.0)
        arms = s.handle(node, viewport=s.view["title"])["arm_window_positions"]
        value = drag_to(target)
        check(f"in the plane {plane} the point goes where the pointer is on it", is_near(value, target, 0.03) and sorted(arms) == sorted(plane), f"{value}, {sorted(arms)}")
    s.set(node, plane="xz")
    snapped = [drag_to([3.93, 2.0, 1.52], control=True)]
    s.set(node, snap=[0.75, 0.0, 0.0])
    snapped.append(drag_to([3.93, 2.0, 1.52], control=True))
    s.set(node, snap_to="module")
    snapped.append(drag_to([3.93, 2.0, 1.72], control=True))
    check("Ctrl snaps to the Move tool's step, the node's own per axis, and the module of the level",
          is_near(snapped[0], [3.9, 2.0, 1.5], 1.0e-3) and is_near(snapped[1], [3.75, 2.0, 1.5], 1.0e-3) and is_near(snapped[2], [4.0, 2.0, 2.0]), str(snapped))
    check("the box holds it", s.script(node, offset=[50.0, 50.0, -50.0], release=False)["value"] == [6.0, 2.0, -5.0], str(s.handle(node)["value"]))
    s.script(node, "cancel")
    check("an offset that is no place is refused", "[x, y, z]" in refused(editor, "schematic_drag_handle", {"scene_name": scene, "node_id": node, "offset": 1.0}))

    # The plane seen edge on: along the line that it is on the screen.
    s.frame([2.0, 2.0, 12.0], [2.0, 2.0, 0.0], 3.0)
    value = drag_to([4.0, 3.0, 1.0])
    check("edge on to the plane the drag goes along the line it is on the screen", is_near(value, [4.0, 2.0, 1.0], 0.05), str(value))
    s.set(node, plane="free", snap_to="step", snap=[0.0, 0.0, 0.0])
    arms = s.handle(node, viewport=s.view["title"])["arm_window_positions"]
    check("an arm along the line of sight is not there", sorted(arms) == ["x", "y"], str(sorted(arms)))

    # Refusals, a frame that is mirrored, odd values.
    number = add_value(editor, scene, "vector", {"value": [2.0, 1.0, 0.0]}, [-1200.0, 0.0])
    connect(editor, scene, number, node)
    state = s.hover(node)
    text = refused(editor, "schematic_drag_handle", {"scene_name": scene, "node_id": node, "offset": [1.0, 0.0, 0.0]})
    check("a linked point is where the link says, takes no drag and says so on hover", s.handle(node)["value"] == [2.0, 1.0, 0.0] and size() == [2.0, 1.0] and "Driven by Vector.value" in text
          and "Driven by Vector.value" in str(state["readout"]), f"{text}, {state['readout']}")
    step(editor, "undo")
    step(editor, "physics_play", {"scene_name": scene})
    text = refused(editor, "schematic_drag_handle", {"scene_name": scene, "node_id": node, "offset": [1.0, 0.0, 0.0]})
    check("a playing scene takes no drag", "play" in text.lower(), text)
    step(editor, "physics_stop", {"scene_name": scene, "result": "revert"})
    step(editor, "set_node_transform", {"scene_name": scene, "node_id": s.ids["block"], "translation": [12.0, 0.0, 0.0], "scale": [-2.0, 1.0, 1.0]})
    mirrored = add_value(editor, scene, "handle_point", {"anchor": s.uids["block"], "value": [1.0, 0.0, 0.0]}, [-900.0, 500.0])
    check("in a scaled and mirrored frame the grip goes with the drag", is_near(s.handle(mirrored)["position"], [10.0, 0.0, 0.0])
          and is_near(s.script(mirrored, offset=[-1.0, 0.5, 0.0])["value"], [1.5, 0.5, 0.0]) and is_near(s.handle(mirrored)["position"], [9.0, 0.5, 0.0]), str(s.handle(mirrored)))
    for label, parameters, words, shown in (("a value that is not finite", {"value": [None, 0.0, 0.0]}, "not finite", False), ("min above max", {"min": [0.0, 200.0, 0.0]}, "Min is above max", True)):
        s.set(mirrored, **parameters)
        found = s.graph_node(mirrored).get("warnings", [])
        check(f"{label} is a warning", any(words in w for w in found) and (s.handle(mirrored)["problem"] is None) == shown, str(found))
        step(editor, "undo")

    saved = [(h["type"], h["value"], h["anchor_name"], h["position"]) for h in s.handles()["handles"]]
    path = os.path.join(work, "handle_point.glb")
    editor.save(scene, path)
    loaded = load(editor, path)
    found = [(h["type"], h["value"], h["anchor_name"], h["position"]) for h in editor.call("schematic_get_handles", {"scene_name": loaded})["handles"]]
    check("a saved scene has the points again", found == saved and len(saved) == 2, f"{found}, {saved}")
    editor.close(loaded)
    s.close()


def attachment_text(editor, scene, node, connector, target, target_connector):
    """A Kit_piece.attachment record between two nodes that stay where they are."""
    uids = attachment_text.uids.setdefault(scene, {})
    if not uids:
        uids.update({p["id"]: p["uid"] for p in editor.call("level_get_pieces", {"scene_name": scene})["pieces"]})
    return json.dumps({"connector": connector, "gap": "0x0p+0", "owner": uids[node], "target": uids[target], "target_connector": target_connector, "twist_steps": 0}, separators=(",", ":"), sort_keys=True)


attachment_text.uids = {}


GROUPS = {"nodes": check_nodes, "edits": check_edits, "inline-edit": check_inline_edit, "links": check_links, "live": check_live, "piece-links": check_piece_links, "priority": check_priority, "unread": check_unread, "connections": check_connections, "connect-edit": check_connect_edit, "cut": check_cut, "pin-kinds": check_pin_kinds, "handles": check_handles, "handle-angle": check_handle_angle, "handle-point": check_handle_point, "roundtrip": check_roundtrip, "usd": check_usd}


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--pieces", type=int, help="the pieces of the scale and canvas groups (3000), the handles of handle-scale (100)")
    for name in (*GROUPS, "scale", "canvas", "connection-scale", "handle-scale"):
        parser.add_argument(f"--only-{name}", action="store_true", help=f"run the {name} group alone")
    verify_jobs.add_arguments(parser)
    args = parser.parse_args()
    if verify_jobs.is_parent(args):
        return verify_jobs.run_jobs(args, "schematic")
    verify_jobs.enter_working_directory(args, pav)

    work = tempfile.mkdtemp(prefix="schematic_verify_")
    chosen = [name for name in GROUPS if getattr(args, "only_" + name.replace("-", "_"))]
    groups = [(name, GROUPS[name], work) for name in (chosen or ([] if (args.only_scale or args.only_canvas or args.only_connection_scale or args.only_handle_scale) else GROUPS))]
    if args.only_scale:
        groups.append(("scale", check_scale, work, args.pieces or 3000))
    if args.only_canvas:
        groups.append(("canvas", check_canvas, work, args.pieces or 3000))
    if args.only_connection_scale:
        groups.append(("connection-scale", check_connection_scale, work, args.pieces or 3000))
    if args.only_handle_scale:
        groups.append(("handle-scale", check_handle_scale, work, args.pieces or 100))
    start = time.monotonic()
    try:
        editor = pav.Editor(args.editor)

        def run_group(name, function, *arguments):
            print(f"group {name}", flush=True)
            function(editor, *arguments)

        verify_jobs.run_groups("schematic", verify_jobs.select_groups(args, groups), run_group, pav.REPO_ROOT)
    except Exception as error:  # noqa: BLE001 - a failed step is a failed check
        traceback.print_exc()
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

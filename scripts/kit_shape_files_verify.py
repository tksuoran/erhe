#!/usr/bin/env python3
"""Verification of the kit shapes that are files (doc/plans/level_kit_graph_shapes.md D6) over MCP.

Each headless editor runs in a working directory whose res/editor/kit_shapes holds the fixtures of
src/editor/geometry_graph/test/kit_shapes, changed between the launches:

  1  the fixture shape beside a truncated file: the catalog, the thumbnails, placed pieces, a save
  2  the fixture's file truncated: the saved pieces load with their record and mesh, name the reason, and save unchanged
  3  the file fixed and basic.block as a file too: the pieces follow the kit again; a file block against the code block

The switch of a shape from C++ to its shipped file (--only-switch runs it alone): one editor without files makes, prepares and
saves a scene; one with the files of res/editor/kit_shapes makes the same scene, and loads the saved one. Both must give the
same meshes, collision, connectors, handles, thumbnails keys and schematic. A shape whose graph gives the bits of the code has
the same mesh bytes and nothing to prepare again; one that rounds elsewhere (near) has the same meshes within a tolerance and
is prepared anew. The code run and the file run's own scene are made side by side, in two editors.

--shapes compares the named shapes alone (and runs no checks of loaded and failed files). --measure also prints the times
of handle drag steps and of placing 500 pieces for both, one editor at a time so that the times are of one editor.

--compare-editor PATH does none of this: it makes the scene of every shape with the editor and with that other one, such as a
build of an older commit, with the shipped files and without them. Every byte of the meshes and what the editor says of the
pieces are to be equal, for near shapes too.

Usage: python3 scripts/kit_shape_files_verify.py [--only-files] [--only-switch] [--shapes ID ...] [--measure] [--compare-editor PATH] [--editor PATH] [--cwd DIR]
Exit code 0 = pass.
"""

import argparse
import base64
import concurrent.futures
import hashlib
import json
import math
import os
import re
import shutil
import statistics
import struct
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
import prepared_asset_verify as pav  # noqa: E402
from prepared_asset_verify import check  # noqa: E402

REPO_ROOT = pav.REPO_ROOT
FIXTURES = os.path.join(REPO_ROOT, "src", "editor", "geometry_graph", "test", "kit_shapes")
FIXTURE = "basic.fixture_block"
TRUNCATED = "basic.fixture_truncated"
PIECES = [
    {"shape": FIXTURE, "name": "wide", "position": [0.0, 0.0, 0.0], "parameters": {"width": 2.25}},
    {"shape": FIXTURE, "name": "tall", "position": [4.0, 0.0, 0.0], "parameters": {"height": 1.5}},
    {"shape": "basic.block", "name": "code", "position": [8.0, 0.0, 0.0], "parameters": {"width": 1.25}},
]


def make_workdir(work, run="run"):
    """A working directory with its own res/editor/kit_shapes; the rest of res/ is the repository's. Returns it and that directory."""
    workdir = pav.make_workdir(work, run)
    res = os.path.join(workdir, "res")
    os.unlink(res)  # the link to the repository's
    for directory, excluded in (("", "editor"), ("editor", "kit_shapes")):
        os.makedirs(os.path.join(res, directory), exist_ok=True)
        for name in os.listdir(os.path.join(REPO_ROOT, "res", directory)):
            if name != excluded:
                editor_build.link(os.path.join(REPO_ROOT, "res", directory, name), os.path.join(res, directory, name))
    kit_shapes = os.path.join(res, "editor", "kit_shapes")
    os.makedirs(kit_shapes)
    return workdir, kit_shapes


def pieces_of(editor, scene):
    return {piece["name"]: piece for piece in editor.call("level_get_pieces", {"scene_name": scene})["pieces"]}


def call_error(editor, tool, arguments):
    try:
        editor.call(tool, arguments)
    except RuntimeError as error:
        return str(error)
    return ""


def piece_record(node):
    """The kit piece properties of a node of a saved scene; empty for one that is no piece."""
    erhe_node = node.get("extensions", {}).get("ERHE_node", {})
    return {name: value for key in ("properties", "mesh_properties") for name, value in erhe_node.get(key, {}).items() if name.startswith("Kit_piece.")}


def saved_records(path):
    """The piece_record() of each piece of a saved scene, by name."""
    with open(path, encoding="utf-8") as file:
        document = json.load(file)
    return {node["name"]: record for node in document["nodes"] if (record := piece_record(node))}


def wait_thumbnails(editor, timeout=120.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        reply = editor.call("level_get_kit_thumbnails")
        if reply["queued_count"] + reply["building_count"] == 0:
            return reply
        editor.wait_frames()
    raise RuntimeError("the thumbnails did not finish")


def file_errors(editor):
    return [line for line in editor.read_log().splitlines() if "Kit shape file '" in line]


def window_labels(editor, scene):
    """The labels in the Level Kit window, shown beside the viewport of the scene, which it acts on once the pointer was there."""
    title = next(view for view in editor.call("get_viewports")["viewports"] if view["scene"] == scene)["title"]
    editor.call("set_window_layout", {"placements": [{"window": title}, {"window": "Level Kit", "target": title, "direction": "left", "fraction": 0.4}]})
    editor.wait_frames(3)
    view = next(view for view in editor.call("get_viewports")["viewports"] if view["scene"] == scene)
    editor.call("mouse_wheel", {"x": view["x"] + 0.5 * view["width"], "y": view["y"] + 0.5 * view["height"], "dy": 0.0})
    editor.wait_frames(3)
    items = editor.call("get_imgui_items", {"window": "Level Kit", "limit": 1000, "visible_only": False})["items"]
    return {item.get("display_label") or "" for item in items}


def close(a, b):
    return all(abs(x - y) < 1e-4 for x, y in zip(a, b))


def run_with_fixture(editor, scene_path):
    editor.call("create_scene")
    editor.wait_idle()
    scene = editor.scene_names()[-1]
    catalog = editor.call("level_get_kits", {"scene_name": scene})
    shapes = {shape["id"]: shape for shape in catalog["shapes"]}
    check("the catalog has the fixture's shape with its file, a C++ shape without one",
          shapes[FIXTURE]["file"] == f"res/editor/kit_shapes/{FIXTURE}.json" and shapes["basic.block"]["file"] == "", json.dumps(shapes.get(FIXTURE, {}).get("file")))
    failed = {entry["id"]: entry for entry in catalog["failed_shapes"]}
    check("the catalog lists the truncated file as a failed shape with its reason, and as no shape",
          list(failed) == [TRUNCATED] and "is not valid JSON" in failed[TRUNCATED]["failure"] and TRUNCATED not in shapes, json.dumps(catalog["failed_shapes"]))
    errors = file_errors(editor)
    check("the log has one error line for it", len(errors) == 1 and TRUNCATED in errors[0], "\n".join(errors))
    error = call_error(editor, "level_get_kits", {"scene_name": scene, "shapes": [TRUNCATED]})
    check("asking the catalog for the failed shape names the reason", "is not valid JSON" in error, error)

    requested = editor.call("level_get_kit_thumbnails", {"request_all": True, "scene_name": scene})
    thumbnails = wait_thumbnails(editor)
    entry = next(entry for entry in thumbnails["shapes"] if entry["id"] == FIXTURE)
    check("every shape has a thumbnail, the fixture's too",
          thumbnails["current_count"] == thumbnails["shape_count"] == len(catalog["shapes"]) and entry["has_image"], json.dumps({"requested": requested["requested_count"], "current": thumbnails["current_count"], "fixture": entry}))

    labels = window_labels(editor, scene)
    check("the Level Kit window lists the fixture as a shape and has a section of failed ones",
          "Fixture Block" in labels and "Failed Shapes" in labels, json.dumps(sorted(labels)[:40]))
    error = call_error(editor, "level_place_pieces", {"scene_name": scene, "pieces": [{"shape": TRUNCATED, "position": [0, 0, 0]}]})
    check("a failed shape is not placed", TRUNCATED in error, error)
    editor.call("level_place_pieces", {"scene_name": scene, "pieces": PIECES})
    editor.wait_idle()
    placed = pieces_of(editor, scene)
    check("the placed pieces follow the kit and have the sizes given",
          all(piece["follows_kit"] for piece in placed.values()) and close(placed["wide"]["world_aabb"]["min"], [-1.125, 0.0, -0.5]) and close(placed["wide"]["world_aabb"]["max"], [1.125, 1.0, 0.5]),
          json.dumps({name: [piece["problem"], piece["world_aabb"]] for name, piece in placed.items()}))
    editor.save(scene, scene_path)
    return placed


def run_with_broken_file(editor, scene_path, second_path, placed):
    scene = editor.load(scene_path)
    loaded = pieces_of(editor, scene)
    problems = {name: loaded[name]["problem"] for name in ("wide", "tall")}
    check("the pieces of the failed shape load and name the reason", all("is not valid JSON" in problem for problem in problems.values()), json.dumps(problems))
    check("they keep their record and their mesh",
          all(loaded[name]["parameters_text"] == placed[name]["parameters_text"] and loaded[name]["shape"] == FIXTURE and
              close(loaded[name]["world_aabb"]["max"], placed[name]["world_aabb"]["max"]) for name in problems), json.dumps(loaded["wide"]["world_aabb"]))
    check("the other piece follows its kit", loaded["code"]["follows_kit"], loaded["code"]["problem"])
    error = call_error(editor, "level_set_piece_parameters", {"scene_name": scene, "node_id": loaded["wide"]["id"], "parameters": {"width": 1.0}})
    check("a parameter edit of such a piece is refused", FIXTURE in error, error)
    # A changed scene, so that the save writes it.
    editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": "basic.block", "name": "added", "position": [12.0, 0.0, 0.0]}]})
    editor.wait_idle()
    editor.save(scene, second_path)
    first, second = saved_records(scene_path), saved_records(second_path)
    check("a save keeps their records unchanged", all(first[name] == second[name] and first[name] for name in problems), json.dumps([first.get("wide"), second.get("wide")]))


def run_with_fixed_file(editor, scene_path, placed):
    scene = editor.load(scene_path)
    loaded = pieces_of(editor, scene)
    check("with the file fixed the pieces follow the kit again, at their values",
          all(loaded[name]["follows_kit"] and loaded[name]["parameters"] == placed[name]["parameters"] for name in ("wide", "tall")), json.dumps(loaded["wide"]["problem"]))
    editor.call("level_set_piece_parameters", {"scene_name": scene, "node_id": loaded["wide"]["id"], "parameters": {"width": 3.0}})
    editor.wait_idle()
    changed = pieces_of(editor, scene)["wide"]
    check("a parameter edit works", close(changed["world_aabb"]["max"], [1.5, 1.0, 0.5]), json.dumps(changed["world_aabb"]))

    block = next(shape for shape in editor.call("level_get_kits", {"scene_name": scene, "shapes": ["basic.block"]})["shapes"])
    check("basic.block is the file's, one shape", block["file"].endswith("/basic.block.json") and block["replaces_code_shape"], json.dumps([block["file"], block["replaces_code_shape"]]))
    check("a piece placed as the code block has the file block's shape at the same record",
          loaded["code"]["follows_kit"] and loaded["code"]["parameters_text"] == placed["code"]["parameters_text"] and close(loaded["code"]["world_aabb"]["max"], placed["code"]["world_aabb"]["max"]),
          json.dumps([loaded["code"]["problem"], loaded["code"]["parameters_text"]]))


class Switch_shape:
    """What the scene of the switch has of one shape: pieces of these values, and two joined by these connectors (piece, target), None for a shape without connectors."""

    def __init__(self, shape, sizes, edit, join, layout, drag, near=False, drag_from=0.5, fixed=None, has_handles=True):
        self.shape = shape
        fixed = fixed or {}   # in every piece's values: "derive": [] where lengths are from the seed by default
        self.fixed = fixed
        self.sizes = [{**fixed, **values} for values in sizes]
        self.edit = {**fixed, **edit}      # the parameters an edit gives a piece
        self.join = join
        self.layout = {**fixed, **layout}  # the parameters of the pieces of a line layout
        self.drag = drag      # the parameter the measured pieces differ in
        self.drag_from = drag_from  # its value in the first of them
        self.has_handles = has_handles  # without one, which make_switch_scene() checks, none is dragged and no drag step is measured
        self.near = near      # the graph gives the lengths of the code within c. 1e-5 m, not their bits


SWITCH_SHAPES = [
    Switch_shape("basic.block",
                 [{}, {"width": 0.05}, {"width": 64.0, "height": 0.05}, {"width": 1.3, "height": 2.7, "depth": 0.6}, {"depth": 33.3},
                  {"seed": 17, "derive": ["width", "height", "depth"]}, {"width": 2.0, "shading": "smooth"}],
                 {"width": 1.75, "height": 0.6}, ("left", "right"), {"width": 0.8}, "width"),
    Switch_shape("basic.stairs",
                 [{}, {"rise": 0.1, "width": 0.3}, {"rise": 16.0, "width": 32.0, "step_rise_limit": 1.0}, {"rise": 3.0, "step_rise_limit": 0.2},
                  {"rise": 16.0, "step_rise_limit": 0.125}, {"rise": 2.3, "width": 1.7, "step_rise_limit": 0.05}, {"seed": 17, "derive": ["rise", "width"]}, {"shading": "smooth"}],
                 {"rise": 1.5, "width": 1.75}, ("top", "bottom"), {"rise": 0.6}, "width", near=True, drag_from=1.0),
    Switch_shape("basic.wedge",
                 [{}, {"run": 0.1, "rise": 0.05, "width": 0.1}, {"run": 64.0, "rise": 32.0, "width": 64.0}, {"run": 0.1, "rise": 32.0}, {"run": 2.5, "rise": 0.7, "width": 1.3},
                  {"seed": 17, "derive": ["run", "rise", "width"]}, {"shading": "smooth"}],
                 {"run": 3.0, "rise": 0.75}, ("top", "bottom"), {"rise": 0.5}, "width"),
    Switch_shape("basic.floor_slab",
                 [{}, {"width": 0.1, "depth": 0.1, "thickness": 0.01}, {"width": 64.0, "thickness": 4.0}, {"width": 1.3, "depth": 2.7, "thickness": 0.15},
                  {"seed": 17, "derive": ["width", "depth", "thickness"]}, {"shading": "smooth"}],
                 {"width": 1.75, "thickness": 0.3}, ("left", "right"), {"width": 0.8}, "width"),
    Switch_shape("harbour.quay_wall",
                 [{}, {"length": 1.0, "height": 0.5, "thickness": 1.0}, {"length": 32.0, "height": 16.0, "batter": 10.0, "fenders": 4}, {"batter": 0.0, "fenders": 0},
                  {"length": 2.3, "height": 1.7, "thickness": 1.35, "batter": 3.5, "fenders": 3}, {"seed": 17, "derive": ["length", "height", "thickness", "batter", "fenders"]},
                  {"shading": "smooth"}],
                 {"length": 3.5, "fenders": 1}, ("start", "end"), {"length": 1.5}, "height", near=True),
    Switch_shape("machine.gear",
                 [{}, {"teeth": 8, "body": "solid"}, {"teeth": 40, "module": 0.2, "face_width": 1.0, "bore": 1.0}, {"body": "spokes", "spokes": 3}, {"teeth": 17, "body": "spokes", "spokes": 8},
                  {"seed": 17, "derive": ["teeth", "module", "face_width", "bore", "body", "spokes"]}, {"shading": "faceted"}],
                 {"teeth": 24, "body": "spokes"}, ("base", "axis"), {"teeth": 12}, "face_width", near=True, drag_from=0.1),
    Switch_shape("harbour.lighthouse",
                 [{}, {"height": 6.0, "base_radius": 1.0, "gallery": "none"}, {"height": 60.0, "base_radius": 10.0, "taper": 0.9, "bands": 6, "segments": 24}, {"segments": 8, "bands": 1},
                  {"segments": 20, "detail": 0.1}, {"seed": 17, "derive": ["height", "base_radius", "taper", "bands", "gallery"]}, {"shading": "faceted"}],
                 {"height": 14.0, "bands": 2}, ("base", "top"), {"base_radius": 1.5}, "height", near=True, drag_from=8.0),
    Switch_shape("architecture.wall",
                 [{}, {"length": 0.1}, {"length": 64.0, "thickness": 0.02}, {"length": 2.3, "height": 2.7, "thickness": 0.6},
                  {"seed": 17, "derive": ["length", "height", "thickness"]}, {"shading": "smooth"}],
                 {"length": 1.75, "height": 2.1}, ("start", "end"), {"length": 1.2}, "length"),
    Switch_shape("basic.cylinder",
                 [{}, {"radius": 0.025}, {"radius": 32.0, "height": 0.05, "segments": 64}, {"segments": 3}, {"radius": 1.3, "height": 2.7, "segments": 11, "detail": 1.0},
                  {"seed": 17, "derive": ["radius", "height"]}, {"segments": 40, "detail": 0.1}, {"shading": "faceted"}],
                 {"radius": 0.75, "segments": 24}, ("base", "top"), {"radius": 0.4}, "radius"),
    Switch_shape("traversal.ladder",
                 [{}, {"height": 0.5, "rung_spacing": 0.5}, {"height": 12.0, "rung_spacing": 0.15, "lean": 20.0}, {"height": 2.45, "rung_spacing": 0.35, "width": 1.5},
                  {"width": 0.3, "lean": 0.0}, {"seed": 17, "derive": ["height", "width", "lean"]}, {"shading": "smooth"}],
                 {"height": 4.1, "lean": 5.0}, ("bottom", "top"), {"height": 1.7}, "height", near=True),
    Switch_shape("architecture.pillar",
                 [{}, {"profile": "round"}, {"width": 0.05, "height": 64.0}, {"profile": "round", "width": 16.0, "height": 0.1, "segments": 64}, {"profile": "round", "segments": 3},
                  {"profile": "round", "segments": 40, "detail": 0.1}, {"width": 0.7, "height": 2.7}, {"seed": 17, "derive": ["profile", "width", "height"]}, {"shading": "faceted"}],
                 {"profile": "round", "width": 0.8}, ("base", "top"), {"width": 0.4}, "width", near=True),
    Switch_shape("prop.crate",
                 [{}, {"width": 0.3, "depth": 4.0}, {"slats": 5, "lid": "open"}, {"lid": "none", "height": 1.3}, {"seed": 17, "derive": ["width", "height", "depth", "slats"]}, {"shading": "smooth"}],
                 {"width": 1.25, "lid": "open"}, ("base", "top"), {"slats": 4}, "width", near=True, fixed={"derive": []}),
    Switch_shape("prop.pot",
                 [{}, {"form": "amphora"}, {"form": "urn", "height": 3.0, "width": 0.15}, {"form": "bowl", "segments": 20}, {"form": "planter", "segments": 8},
                  {"seed": 17, "derive": ["height", "width"]}, {"shading": "faceted"}],
                 {"form": "urn", "height": 0.9}, ("base", "top"), {"width": 0.3}, "height", near=True, fixed={"derive": []}),
    Switch_shape("prop.table",
                 [{}, {"form": "bench", "legs": "trestles"}, {"form": "stool", "width": 0.3, "depth": 0.3}, {"form": "shelf", "height": 3.0}, {"form": "shelf", "legs": "trestles", "width": 4.0},
                  {"legs": "trestles"}, {"seed": 17, "derive": ["width", "depth", "height"]}, {"shading": "smooth"}],
                 {"form": "stool", "width": 1.8}, ("base", "top"), {"legs": "trestles"}, "width", near=True),
    Switch_shape("prop.market_stall",
                 [{}, {"awning": "flat", "width": 8.0}, {"awning": "peaked", "depth": 4.0, "height": 6.0}, {"width": 1.2, "depth": 0.6, "overhang": 0.0},
                  {"seed": 17, "derive": ["width", "depth", "height"]}, {"shading": "smooth"}],
                 {"width": 2.5, "awning": "peaked"}, ("start", "end"), {"depth": 1.5}, "width", near=True, fixed={"derive": []}),
    Switch_shape("prop.cart",
                 [{}, {"sides": "open"}, {"sides": "boards", "length": 4.0, "width": 2.5}, {"length": 0.8, "width": 0.5, "wheel_radius": 0.8}, {"segments": 16},
                  {"seed": 17, "derive": ["length", "width", "wheel_radius"]}, {"shading": "smooth"}],
                 {"length": 2.0, "sides": "boards"}, ("base", "base"), {"width": 1.2}, "length", near=True, fixed={"derive": []}),
    Switch_shape("prop.well",
                 [{}, {"roof": "none"}, {"roof": "gable"}, {"radius": 3.0, "wall_height": 1.5, "segments": 20, "roof": "gable"}, {"radius": 0.4, "wall_height": 0.4, "segments": 8},
                  {"seed": 17, "derive": ["radius", "wall_height"]}, {"shading": "faceted"}],
                 {"roof": "gable", "radius": 1.0}, ("base", "base"), {"wall_height": 1.1}, "radius", near=True),
    Switch_shape("architecture.timber_bay",
                 [{}, {"infill": "open"}, {"infill": "plaster", "rails": 3, "panels": 4}, {"infill": "half", "panels": 1}, {"panels": 4, "rails": 0, "length": 16.0},
                  {"length": 0.5, "height": 8.0, "post_width": 0.4}, {"seed": 17, "derive": ["length", "height", "post_width", "infill", "rails", "panels"]}, {"shading": "smooth"}],
                 {"length": 3.0, "infill": "half"}, ("start", "end"), {"infill": "plaster"}, "length", near=True),
    Switch_shape("industrial.tank",
                 [{}, {"pose": "lying", "ends": "cone", "bands": 4}, {"ends": "flat", "bands": 0, "segments": 8}, {"radius": 8.0, "height": 32.0, "segments": 24},
                  {"pose": "lying", "radius": 0.3, "segments": 20, "detail": 0.1}, {"seed": 17, "derive": ["radius", "height", "pose", "ends", "bands"]}, {"shading": "faceted"}],
                 {"ends": "cone", "bands": 3}, ("base", "top"), {"pose": "lying"}, "radius", near=True),
    Switch_shape("industrial.container",
                 [{}, {"length": "short", "door": "open", "ribs": 2}, {"length": "long", "ribs": 6}, {"door": "ajar", "door_angle": 60.0}, {"door": "open", "door_angle": 5.0},
                  {"seed": 17, "derive": ["length", "ribs", "door", "door_angle"]}, {"shading": "smooth"}],
                 {"length": "short", "door": "ajar"}, ("base", "top"), {"ribs": 3}, "door_angle", near=True, drag_from=10.0, fixed={"derive": []},
                 has_handles=False),
    Switch_shape("machine.rack",
                 [{}, {"teeth": 4, "module": 0.005}, {"teeth": 40, "module": 0.2, "face_width": 1.0, "height": 1.0}, {"teeth": 13},
                  {"seed": 17, "derive": ["teeth", "module", "face_width", "height"]}, {"shading": "faceted"}],
                 {"teeth": 9}, ("start", "end"), {"height": 0.12}, "face_width", near=True, drag_from=0.1),
    Switch_shape("machine.piston",
                 [{}, {"rings": 1, "diameter": 0.05}, {"rings": 4, "diameter": 2.0, "height": 2.0}, {"diameter": 0.35, "height": 0.1},
                  {"seed": 17, "derive": ["diameter", "height", "rings"]}, {"shading": "faceted"}],
                 {"diameter": 0.4, "rings": 2}, ("base", "crown"), {"height": 0.5}, "diameter", near=True, drag_from=0.3),
    Switch_shape("machine.connecting_rod",
                 [{}, {"length": 0.1, "small_bore": 1.0, "big_bore": 0.02}, {"length": 4.0, "small_bore": 0.01, "big_bore": 1.0}, {"small_bore": 0.2, "big_bore": 0.02, "length": 2.0},
                  {"seed": 17, "derive": ["length", "small_bore", "big_bore", "thickness"]}, {"shading": "faceted"}],
                 {"length": 0.8}, ("small_end", "big_end"), {"thickness": 0.1}, "length", near=True),
    Switch_shape("machine.follower",
                 [{}, {"form": "knife"}, {"form": "flat", "stem": 4.0}, {"diameter": 0.5, "stem": 0.05}, {"seed": 17, "derive": ["form", "stem", "diameter"]},
                  {"shading": "faceted"}],
                 {"form": "knife", "stem": 0.6}, ("base", "top"), {"form": "flat"}, "stem", near=True, drag_from=0.3),
    Switch_shape("machine.pulley",
                 [{}, {"form": "sprocket"}, {"grooves": 4, "width": 1.0, "diameter": 4.0, "bore": 1.0}, {"form": "sprocket", "teeth": 32, "diameter": 0.08},
                  {"form": "sprocket", "teeth": 8, "bore": 1.0}, {"seed": 17, "derive": ["form", "diameter", "width", "grooves", "teeth", "bore"]}, {"shading": "faceted"}],
                 {"grooves": 3, "width": 0.1}, ("base", "axis"), {"form": "sprocket"}, "diameter", near=True),
    Switch_shape("machine.cylinder",
                 [{}, {"fins": 0}, {"fins": 10, "bore": 2.0, "height": 4.0, "wall": 0.5}, {"bore": 0.05, "height": 0.1, "wall": 0.01},
                  {"seed": 17, "derive": ["bore", "height", "fins", "wall"]}, {"shading": "faceted"}],
                 {"fins": 4, "height": 0.7}, ("base", "top"), {"bore": 0.2}, "height", near=True),
    Switch_shape("machine.pillow_block",
                 [{}, {"bolts": "four"}, {"bore": 1.0, "height": 1.2, "width": 3.0, "depth": 0.6, "bolts": "four"},
                  {"bore": 0.5, "height": 0.05, "width": 0.1, "depth": 0.03}, {"seed": 17, "derive": ["bore", "height", "width", "depth", "bolts"]}, {"shading": "faceted"}],
                 {"bolts": "four", "height": 0.3}, ("base", "axis"), {"width": 0.6}, "width", near=True),
    Switch_shape("machine.bearing",
                 [{}, {"form": "roller", "elements": 20}, {"form": "needle", "elements": 6, "diameter": 2.0, "bore": 1.0, "width": 0.5},
                  {"bore": 1.0, "diameter": 0.05, "width": 0.01}, {"seed": 17, "derive": ["form", "bore", "diameter", "width", "elements"]}, {"shading": "faceted"}],
                 {"form": "needle", "width": 0.2}, ("base", "axis"), {"elements": 8}, "diameter", near=True),
    Switch_shape("light.lantern",
                 [{}, {"mount": "hanging", "chain_length": 1.5}, {"mount": "bracket", "size": 1.0}, {"sides": 4, "size": 0.15}, {"sides": 8},
                  {"seed": 17, "derive": ["mount", "size", "chain_length", "sides"]}],
                 {"mount": "bracket", "size": 0.5}, ("base", "top"), {"mount": "hanging"}, "size", near=True),
    Switch_shape("light.lamp_post",
                 [{}, {"head": "globe", "arms": 2}, {"head": "hood"}, {"head": "hood", "arms": 4, "height": 8.0}, {"head": "lantern", "arms": 3, "segments": 12},
                  {"seed": 17, "derive": ["height", "arms", "arm_length", "head"]}],
                 {"head": "hood", "arms": 1}, ("base", "base"), {"arms": 2, "head": "globe"}, "height", near=True, drag_from=3.0),
    Switch_shape("traversal.trestle",
                 [{}, {"braces": 0}, {"braces": 3, "splay": 15.0, "height": 8.0, "width": 4.0}, {"splay": 0.0, "width": 0.5, "height": 0.5},
                  {"seed": 17, "derive": ["height", "width", "splay", "braces"]}, {"shading": "smooth"}],
                 {"braces": 1, "height": 2.5}, ("base", "top"), {"splay": 12.0}, "height", near=True, drag_from=1.0),
    Switch_shape("traversal.scaffold",
                 [{}, {"braces": "none"}, {"braces": "single", "levels": 4}, {"width": 8.0, "depth": 4.0, "levels": 6, "level_height": 3.0},
                  {"seed": 17, "derive": ["width", "depth", "levels", "braces"]}, {"shading": "smooth"}],
                 {"levels": 3, "braces": "single"}, ("left", "right"), {"depth": 1.5}, "width", near=True, drag_from=2.0),
    Switch_shape("industrial.truss",
                 [{}, {"pattern": "pratt", "bays": 7}, {"pattern": "cross", "bays": 16, "length": 16.0, "width": 2.0, "height": 2.0}, {"bays": 2, "length": 1.0, "width": 0.2, "height": 0.2},
                  {"seed": 17, "derive": ["length", "width", "height", "bays", "pattern"]}, {"shading": "smooth"}],
                 {"pattern": "cross", "height": 1.0}, ("start", "end"), {"pattern": "pratt"}, "length", near=True, drag_from=4.0),
    Switch_shape("industrial.vent",
                 [{}, {"form": "fan", "slats": 8}, {"form": "stack", "height": 2.0}, {"form": "duct_elbow", "width": 2.0, "slats": 3},
                  {"seed": 17, "derive": ["form", "width", "height", "slats"]}, {"shading": "smooth"}],
                 {"form": "duct_elbow", "height": 1.5}, ("base", "base"), {"form": "fan"}, "width", near=True, drag_from=1.0, fixed={"derive": []}),
    Switch_shape("industrial.pipe",
                 [{}, {"form": "elbow"}, {"form": "tee"}, {"form": "elbow", "flanges": "none", "diameter": 0.5, "length": 1.0, "bend_angle": 15.0, "segments": 16},
                  {"form": "tee", "flanges": "none", "diameter": 0.1, "length": 16.0, "segments": 6}, {"form": "elbow", "diameter": 0.5, "length": 1.0, "segments": 7},
                  {"seed": 17, "derive": ["form", "diameter", "length", "bend_angle", "flanges"]}, {"shading": "faceted"}],
                 {"form": "tee", "diameter": 0.3}, ("start", "end"), {"flanges": "none"}, "length", near=True, drag_from=1.0),
    Switch_shape("architecture.buttress",
                 [{}, {"cap": "weathered", "steps": 1}, {"cap": "pinnacle", "steps": 4, "height": 8.0, "depth": 3.0, "width": 2.0},
                  {"cap": "gabled", "steps": 2, "height": 1.0, "depth": 0.3, "width": 0.2}, {"seed": 17, "derive": ["height", "depth", "width", "steps", "cap"]},
                  {"shading": "smooth"}],
                 {"cap": "pinnacle", "steps": 2}, ("back", "back"), {"width": 0.6}, "height", near=True, drag_from=1.0),
    Switch_shape("machine.crankshaft",
                 [{}, {"throws": 1}, {"throws": 6, "phase": "cross"}, {"throws": 4, "stroke": 2.0, "journal": 1.0, "web": 0.5},
                  {"throws": 3, "phase": "cross", "stroke": 0.05, "journal": 0.02, "web": 0.01}, {"seed": 17, "derive": ["throws", "stroke", "journal", "web", "phase"]},
                  {"shading": "faceted"}],
                 {"throws": 3, "phase": "cross"}, ("start", "end"), {"stroke": 0.25}, "stroke", near=True, drag_from=0.15, has_handles=False),
    Switch_shape("harbour.crane",
                 [{}, {"form": "tower"}, {"form": "tower", "height": 20.0, "jib_length": 16.0, "jib_heading": 105.0, "jib_angle": 60.0},
                  {"height": 2.0, "jib_length": 1.0, "jib_heading": 225.0, "jib_angle": 10.0},
                  {"seed": 17, "derive": ["form", "height", "jib_length", "jib_heading", "jib_angle"]}, {"shading": "smooth"}],
                 {"form": "tower", "jib_length": 6.0}, ("base", "base"), {"jib_length": 5.0}, "height", near=True, drag_from=3.0, fixed={"derive": []}),
    Switch_shape("machine.washer",
                 [{}, {"form": "lock"}, {"form": "toothed", "teeth": 16}, {"form": "lock", "diameter": 0.5, "thickness": 0.002},
                  {"form": "toothed", "teeth": 6, "diameter": 0.01, "thickness": 0.1}, {"seed": 17, "derive": ["form", "diameter", "thickness", "teeth"]},
                  {"shading": "faceted"}],
                 {"form": "toothed", "diameter": 0.08}, ("base", "top"), {"form": "lock"}, "diameter", near=True, drag_from=0.01),
    Switch_shape("machine.bolt",
                 [{}, {"head": "socket"}, {"head": "round", "turns": 30}, {"head": "countersunk", "thread_style": "rings", "length": 0.05, "diameter": 0.5}, {"head": "none", "thread": 1.0},
                  {"diameter": 0.5, "length": 4.0, "turns": 40, "thread": 1.0}, {"diameter": 0.01, "length": 0.05, "turns": 4, "thread": 0.2}, {"thread_style": "rings", "turns": 40, "length": 4.0},
                  {"seed": 17, "derive": ["head", "diameter", "length", "thread", "turns", "thread_style"]}, {"shading": "faceted"}],
                 {"head": "round", "diameter": 0.08}, ("nut", "seat"), {"head": "socket"}, "diameter", near=True, drag_from=0.02),
    Switch_shape("machine.nut",
                 [{}, {"form": "square"}, {"form": "wing"}, {"form": "cap"}, {"form": "cap", "diameter": 0.5, "height": 0.005},
                  {"form": "wing", "diameter": 0.01, "height": 0.5}, {"seed": 17, "derive": ["form", "diameter", "height"]}, {"shading": "faceted"}],
                 {"form": "cap", "diameter": 0.08}, ("bolt", "base"), {"form": "wing"}, "diameter", near=True, drag_from=0.02),
    Switch_shape("machine.cam",
                 [{}, {"profile": "eccentric"}, {"profile": "heart"}, {"profile": "snail"}, {"radius": 2.0, "lift": 0.01, "thickness": 1.0, "bore": 1.0},
                  {"radius": 0.03, "lift": 1.0, "bore": 0.01}, {"seed": 17, "derive": ["profile", "radius", "lift", "thickness", "bore"]},
                  {"shading": "faceted"}],
                 {"profile": "heart", "lift": 0.12}, ("axis", "base"), {"profile": "snail"}, "radius", near=True, drag_from=0.1),
    Switch_shape("machine.camshaft",
                 [{}, {"lobes": 1, "step": 0.0}, {"lobes": 8, "length": 8.0, "step": 180.0}, {"lobes": 3, "lift": 0.5, "radius": 1.0, "step": 37.0},
                  {"seed": 17, "derive": ["lobes", "length", "lift", "radius"]}, {"shading": "faceted"}],
                 {"lobes": 6, "step": 45.0}, ("start", "end"), {"lobes": 2}, "length", near=True, drag_from=1.0),
    Switch_shape("machine.bevel_gear",
                 [{}, {"teeth": 8, "cone": 30.0}, {"teeth": 32, "cone": 60.0, "module": 0.2}, {"teeth": 17, "face_width": 1.0, "bore": 1.0},
                  {"seed": 17, "derive": ["teeth", "module", "face_width", "bore"]}, {"shading": "faceted"}],
                 {"teeth": 12, "cone": 30.0}, ("axis", "base"), {"teeth": 20}, "face_width", near=True, drag_from=0.02, has_handles=False),
    Switch_shape("machine.spring",
                 [{}, {"form": "extension"}, {"form": "torsion"}, {"coils": 3, "length": 4.0, "diameter": 2.0, "wire": 0.1}, {"coils": 16, "length": 0.05, "wire": 0.03},
                  {"form": "torsion", "coils": 16, "diameter": 2.0}, {"form": "extension", "coils": 3, "diameter": 0.04, "wire": 0.004},
                  {"seed": 17, "derive": ["form", "diameter", "wire", "coils", "length"]}, {"shading": "faceted"}],
                 {"length": 0.55, "coils": 6}, ("start", "end"), {"form": "extension"}, "length", near=True, drag_from=0.3),
    Switch_shape("machine.worm",
                 [{}, {"form": "wheel"}, {"starts": 3, "turns": 6}, {"form": "wheel", "teeth": 40, "module": 0.2, "diameter": 1.0, "starts": 3}, {"form": "wheel", "teeth": 17},
                  {"module": 0.005, "diameter": 1.0, "turns": 2, "starts": 2}, {"seed": 17, "derive": ["form", "module", "diameter", "starts", "turns", "teeth"]},
                  {"form": "wheel", "shading": "faceted"}],
                 {"form": "wheel", "teeth": 20}, ("mesh", "axis"), {"form": "wheel"}, "module", near=True, drag_from=0.02, has_handles=False),
    Switch_shape("prop.barrel",
                 [{}, {"pose": "lying"}, {"hoops": 2, "segments": 8}, {"hoops": 3, "bulge": 0.0, "pose": "lying", "segments": 9},
                  {"height": 2.0, "radius": 1.0, "bulge": 0.2, "segments": 24}, {"detail": 0.5, "segments": 20},
                  {"seed": 17, "derive": ["height", "radius", "bulge", "hoops", "pose"]}, {"shading": "faceted"}],
                 {"hoops": 3, "radius": 0.35}, ("base", "top"), {"pose": "lying"}, "height", near=True, drag_from=0.5, fixed={"derive": []}),
    Switch_shape("architecture.torii",
                 [{}, {"segments": 2, "lean": 0.0}, {"width": 12.0, "height": 15.0, "curve": 0.2, "post_width": 1.0, "segments": 24},
                  {"width": 6.0, "height": 2.0, "post_width": 1.0}, {"lean": 8.0, "width": 6.0},
                  {"seed": 17, "derive": ["width", "height", "curve", "post_width", "lean"]}, {"shading": "faceted"}],
                 {"width": 4.0, "curve": 0.15}, ("opening_front", "opening_back"), {"segments": 6}, "width", near=True, drag_from=2.0,
                 fixed={"derive": []}),
    Switch_shape("architecture.railing",
                 [{}, {"style": "rail", "infill": 8}, {"style": "picket", "length": 16.0, "bay_length": 8.0}, {"style": "lattice", "infill": 1},
                  {"length": 6.0, "infill": 3}, {"length": 0.5, "bay_length": 8.0, "height": 0.4},
                  {"seed": 17, "derive": ["length", "height", "bay_length", "post_width", "style", "infill"]}, {"shading": "faceted"}],
                 {"style": "picket", "length": 3.0}, ("start", "end"), {"style": "rail"}, "length", near=True, drag_from=1.0),
    Switch_shape("architecture.bridge_deck",
                 [{}, {"supports": "none", "parapet": "none"}, {"supports": "piers", "parapet": "open", "spans": 3},
                  {"spans": 4, "length": 32.0, "courses": 16}, {"width": 1.2, "height": 16.0, "thickness": 1.0},
                  {"seed": 17, "derive": ["length", "thickness", "height", "supports", "spans", "parapet", "parapet_height", "courses"]},
                  {"shading": "smooth"}],
                 {"parapet": "open", "spans": 2}, ("start", "end"), {"supports": "piers"}, "length", near=True, drag_from=2.0),
    Switch_shape("architecture.stepped_platform",
                 [{}, {"tiers": 1}, {"tiers": 9, "tier_inset": 8.0, "width": 64.0, "depth": 64.0, "tier_rise": 0.05},
                  {"width": 0.5, "depth": 0.5, "tier_rise": 4.0}, {"seed": 17, "derive": ["width", "depth", "tiers", "tier_rise", "tier_inset"]},
                  {"shading": "smooth"}],
                 {"tiers": 5, "width": 6.0}, ("base", "top"), {"tiers": 1}, "width", near=True, drag_from=2.0),
    Switch_shape("ruin.broken_arch",
                 [{}, {"gap": 0.5, "gap_center": 0.75}, {"gap": 0.15, "gap_center": 0.25}, {"span": 8.0, "rise": 3.0, "thickness": 1.0, "segments": 48},
                  {"segments": 2}, {"seed": 17, "derive": ["span", "rise", "depth", "thickness", "gap", "gap_center"]}, {"shading": "faceted"}],
                 {"span": 3.0, "gap": 0.4}, ("start", "end"), {"gap": 0.2}, "span", near=True, drag_from=1.0, fixed={"derive": []}),
    Switch_shape("architecture.door_wall",
                 [{}, {"length": 2.0, "opening_width": 1.8}, {"height": 2.5, "opening_height": 2.4, "thickness": 0.02}, {"length": 64.0, "height": 32.0, "thickness": 4.0},
                  {"opening_width": 0.3, "opening_height": 0.5}, {"seed": 17, "derive": ["length", "height", "thickness", "opening_width", "opening_height"]},
                  {"shading": "smooth"}],
                 {"length": 5.0, "opening_width": 1.5}, ("start", "end"), {"opening_height": 2.0}, "length", near=True, drag_from=3.0),
    Switch_shape("architecture.stone_lantern",
                 [{}, {"cap": "square"}, {"cap": "square", "height": 4.0, "width": 0.3, "cap_curve": 1.0}, {"cap": "hexagonal", "height": 0.6, "width": 2.0, "cap_curve": 0.0},
                  {"seed": 17, "derive": ["height", "width", "cap", "cap_curve"]}, {"shading": "faceted"}],
                 {"cap": "square", "height": 2.0}, ("base", "base"), {"cap_curve": 0.8}, "height", near=True, drag_from=1.0,
                 fixed={"derive": []}),
    Switch_shape("architecture.arch",
                 [{}, {"segments": 2}, {"segments": 3, "span": 0.3, "rise": 0.2, "thickness": 8.0}, {"segments": 7},
                  {"span": 32.0, "rise": 32.0, "segments": 48, "depth": 0.05}, {"span": 32.0, "rise": 32.0, "segments": 48, "thickness": 0.05}, {"depth": 16.0},
                  {"seed": 17, "derive": ["span", "rise", "depth", "thickness"]}, {"shading": "faceted"}],
                 {"span": 3.0, "rise": 1.2}, ("start", "end"), {"segments": 9}, "span", near=True, drag_from=1.0),
    Switch_shape("architecture.spiral_stairs",
                 [{}, {"turn": "right"}, {"rise": 0.2, "radius": 0.6, "newel_width": 0.1}, {"rise": 12.0, "radius": 4.0, "newel_width": 1.0, "turn": "right"},
                  {"rise": 4.8, "step_rise_limit": 0.05}, {"rise": 3.0, "step_rise_limit": 0.4},
                  {"seed": 17, "derive": ["rise", "radius", "turn", "newel_width"]}, {"shading": "faceted"}],
                 {"rise": 2.0, "turn": "right"}, ("bottom", "top"), {"radius": 1.4}, "radius", near=True, drag_from=1.0),
    Switch_shape("architecture.stairs",
                 [{}, {"form": "l_landing"}, {"form": "u_landing", "rise": 3.0, "width": 2.0}, {"rise": 0.1, "width": 0.3, "wall_height": 0.05},
                  {"form": "u_landing", "rise": 12.0, "width": 8.0, "step_rise_limit": 1.0, "wall_height": 1.5}, {"rise": 12.0, "step_rise_limit": 0.1875}, {"rise": 1.5, "step_rise_limit": 0.05},
                  {"form": "l_landing", "rise": 0.4, "step_rise_limit": 0.2}, {"seed": 17, "derive": ["rise", "width", "wall_height", "form"]}, {"shading": "smooth"}],
                 {"rise": 1.5, "width": 1.6}, ("top", "bottom"), {"form": "u_landing"}, "width", near=True, drag_from=1.0),
    Switch_shape("architecture.battlement",
                 [{}, {"merlon": "swallowtail"}, {"merlon": "pointed", "length": 24.0, "merlon_width": 0.4, "crenel_width": 0.3}, {"length": 0.5, "height": 0.2, "thickness": 0.05, "merlon_height": 0.2},
                  {"merlon": "pointed", "thickness": 4.0, "height": 3.0, "merlon_height": 3.0, "merlon_width": 4.0}, {"length": 6.0, "crenel_width": 2.0},
                  {"seed": 17, "derive": ["length", "height", "thickness", "merlon_height", "merlon_width", "crenel_width", "merlon"]}, {"shading": "smooth"}],
                 {"merlon": "swallowtail", "length": 4.0}, ("start", "end"), {"merlon": "pointed"}, "length", near=True, drag_from=1.0),
    Switch_shape("architecture.pediment",
                 [{}, {"dentils": 0}, {"width": 64.0, "pitch": 45.0, "depth": 8.0, "dentils": 16}, {"width": 1.0, "pitch": 8.0, "depth": 0.1, "recess": 0.5},
                  {"seed": 17, "derive": ["width", "pitch", "depth", "recess", "dentils"]}, {"shading": "smooth"}],
                 {"width": 5.0, "dentils": 6}, ("start", "end"), {"dentils": 0}, "width", near=True, drag_from=2.0),
    Switch_shape("architecture.entablature",
                 [{}, {"frieze": "plain"}, {"length": 8.0, "height": 0.2, "cornice": 0.0}, {"length": 0.5, "height": 2.5, "depth": 3.0, "cornice": 0.3}, {"depth": 0.2},
                  {"seed": 17, "derive": ["length", "height", "depth", "cornice", "frieze"]}, {"shading": "smooth"}],
                 {"length": 3.0, "height": 0.4}, ("start", "end"), {"frieze": "plain"}, "length", near=True, drag_from=1.0),
    Switch_shape("architecture.roof",
                 [{}, {"form": "hip"}, {"form": "shed"}, {"form": "pyramid"}, {"form": "gable", "width": 32.0, "depth": 1.0, "pitch": 60.0, "overhang": 0.6, "curve": 0.3},
                  {"form": "hip", "width": 32.0, "depth": 32.0, "pitch": 60.0, "overhang": 0.6, "curve": 0.3}, {"form": "hip", "width": 2.0, "depth": 7.0, "overhang": 0.0},
                  {"form": "shed", "width": 1.0, "depth": 1.0, "pitch": 15.0, "overhang": 0.0}, {"seed": 17, "derive": ["form", "width", "depth", "pitch", "overhang", "curve"]},
                  {"form": "hip", "curve": 0.004}, {"form": "hip", "shading": "smooth"}],
                 {"form": "hip", "width": 6.0}, ("base", "base"), {"form": "pyramid"}, "width", near=True, drag_from=4.0),
    Switch_shape("light.garland",
                 [{}, {"item": "flag"}, {"item": "paper_lantern", "count": 24}, {"span": 1.0, "count": 3, "sag": 0.15},
                  {"span": 1.0, "count": 24}, {"item": "paper_lantern", "span": 2.0, "count": 24},
                  {"item": "flag", "span": 24.0, "count": 13}, {"sag": 0.05}, {"seed": 17, "derive": ["span", "sag", "count", "item"]}, {"shading": "faceted"}],
                 {"item": "paper_lantern", "span": 5.0}, ("start", "end"), {"item": "flag"}, "span", near=True, drag_from=2.0,
                 fixed={"derive": []}),
    Switch_shape("architecture.window_wall",
                 [{}, {"head": "round"}, {"head": "pointed", "mullions": 4, "transoms": 3}, {"length": 64.0, "height": 32.0, "thickness": 4.0, "opening_width": 4.0, "opening_height": 6.0, "sill_height": 4.0},
                  {"head": "round", "length": 2.0, "height": 2.5, "thickness": 0.02, "opening_width": 0.3, "opening_height": 0.3, "sill_height": 0.1, "segments": 32},
                  {"head": "pointed", "segments": 4, "mullions": 0, "transoms": 0}, {"head": "round", "opening_width": 4.0, "opening_height": 0.3, "length": 6.0},
                  {"seed": 17, "derive": ["length", "height", "thickness", "opening_width", "opening_height", "sill_height", "head", "mullions", "transoms"]}, {"shading": "smooth"}],
                 {"head": "round", "opening_width": 1.5}, ("start", "end"), {"mullions": 3}, "length", near=True, drag_from=3.0),
    Switch_shape("harbour.boat",
                 [{}, {"form": "skiff"}, {"form": "barge", "thwarts": 4}, {"length": 2.0, "beam": 4.0, "sheer": 0.3, "heel": 25.0}, {"form": "skiff", "length": 12.0, "beam": 0.8, "sheer": 0.0, "thwarts": 0},
                  {"form": "barge", "sleepers": "none", "length": 2.0, "beam": 4.0, "heel": 25.0},
                  {"seed": 17, "derive": ["form", "length", "beam", "sheer", "thwarts", "heel", "sleepers"]}, {"shading": "faceted"}],
                 {"form": "skiff", "beam": 1.8}, ("base", "base"), {"thwarts": 3}, "length", near=True, drag_from=3.0,
                 fixed={"derive": []}),
    Switch_shape("harbour.buoy",
                 [{}, {"form": "cone", "bands": 2, "seed": 3}, {"form": "sphere", "bands": 3, "seed": 5}, {"form": "spar", "tilt": 12.0, "seed": 8}, {"size": 0.4, "tilt": 0.0, "segments": 8},
                  {"size": 3.0, "tilt": 12.0, "bands": 3, "segments": 16, "seed": 1000000}, {"seed": 17, "derive": ["form", "size", "tilt", "bands"]}, {"shading": "faceted"}],
                 {"form": "cone", "size": 1.3}, ("base", "base"), {"size": 0.7}, "size", near=True, fixed={"derive": []}),
    Switch_shape("harbour.mooring",
                 [{}, {"rope": "coil", "seed": 3}, {"form": "cleat", "rope": "coil", "seed": 5}, {"form": "post", "rope": "coil", "seed": 8}, {"form": "pile_cluster", "rope": "coil", "seed": 2},
                  {"form": "pile_cluster", "lean": 8.0, "seed": 9}, {"form": "cleat"}, {"size": 0.2, "lean": 0.0, "segments": 6}, {"form": "post", "size": 2.0, "lean": 8.0, "segments": 16, "seed": 1000000},
                  {"seed": 17, "derive": ["form", "size", "lean", "rope"]}, {"shading": "faceted"}],
                 {"form": "pile_cluster", "rope": "coil"}, ("base", "base"), {"rope": "coil"}, "size", near=True, fixed={"derive": []}),
    Switch_shape("harbour.pier",
                 [{}, {"length": 1.0, "width": 1.2, "pile_depth": 0.5}, {"length": 16.0, "width": 8.0, "pile_depth": 16.0, "pile_spacing": 1.0, "segments": 12, "seed": 3},
                  {"length": 5.3, "pile_spacing": 1.5, "plank_jitter": 1.0, "seed": 5}, {"braces": "none", "plank_jitter": 0.0, "segments": 6, "seed": 8},
                  {"seed": 17, "derive": ["length", "pile_depth", "pile_spacing", "braces", "plank_jitter"]}, {"shading": "faceted"}],
                 {"length": 3.5, "plank_jitter": 0.8}, ("start", "end"), {"length": 1.5}, "length", near=True, drag_from=2.0, fixed={"derive": []}),
    Switch_shape("harbour.cargo",
                 [{}, {"load": "sacks", "seed": 3}, {"load": "barrels", "layers": 3, "seed": 5}, {"load": "mixed", "layers": 1, "seed": 8}, {"load": "mixed", "seed": 9}, {"load": "mixed", "layers": 3},
                  {"width": 0.6, "fill": 0.5, "layers": 1}, {"width": 3.0, "fill": 1.0, "layers": 3, "seed": 1000000}, {"seed": 17, "derive": ["load", "layers", "fill", "width"]}, {"shading": "smooth"}],
                 {"load": "mixed", "layers": 3}, ("base", "top"), {"layers": 1}, "width", near=True, drag_from=0.8, fixed={"derive": []}),
    Switch_shape("industrial.antenna",
                 [{}, {"elements": 5, "tilt": 40.0, "seed": 3}, {"form": "whip", "elements": 5, "tilt": 20.0, "seed": 5}, {"form": "array", "elements": 5, "tilt": 40.0, "seed": 8},
                  {"elements": 1, "tilt": 0.0, "height": 1.0}, {"form": "whip", "elements": 1, "height": 1.0}, {"form": "array", "tilt": 0.0, "height": 20.0, "seed": 1000000},
                  {"seed": 17, "derive": ["form", "height", "elements", "tilt"]}, {"shading": "faceted"}],
                 {"height": 4.5, "elements": 4}, ("base", "base"), {"form": "array"}, "height", near=True, drag_from=2.0, fixed={"derive": []}),
    Switch_shape("prop.signpost",
                 [{}, {"arms": 4, "lean": 6.0, "seed": 3}, {"arms": 1, "lean": 0.0, "seed": 5}, {"arms": 3, "seed": 8}, {"height": 1.0, "arm_length": 1.5, "arms": 4, "seed": 9},
                  {"height": 6.0, "arm_length": 0.3, "arms": 4, "lean": 6.0, "seed": 1000000}, {"seed": 17, "derive": ["height", "arms", "arm_length", "lean"]}, {"shading": "smooth"}],
                 {"arms": 4, "lean": 5.0}, ("base", "base"), {"arms": 1}, "height", near=True, drag_from=2.0, fixed={"derive": []}),
    Switch_shape("light.fire",
                 [{}, {"form": "torch", "seed": 3}, {"form": "campfire", "seed": 5}, {"form": "campfire", "size": 2.0, "flame": 0.1, "seed": 1000000}, {"size": 0.3, "flame": 1.5, "seed": 8},
                  {"form": "torch", "size": 2.0, "flame": 1.5}, {"seed": 17, "derive": ["form", "size", "flame"]}, {"shading": "faceted"}],
                 {"size": 0.8, "flame": 0.7}, ("base", "base"), {"form": "torch"}, "size", near=True, fixed={"derive": []}),
    Switch_shape("ruin.broken_pillar",
                 [{}, {"profile": "round", "seed": 3}, {"profile": "round", "segments": 3, "fallen": 3, "seed": 5}, {"profile": "round", "segments": 64, "fallen": 0, "standing": 0.7, "seed": 8},
                  {"width": 16.0, "height": 0.1, "fallen": 1, "seed": 1000000}, {"width": 0.05, "height": 64.0, "fallen": 3}, {"profile": "round", "segments": 40, "detail": 0.1},
                  {"seed": 17, "derive": ["profile", "width", "height", "standing", "fallen"]}, {"shading": "faceted"}],
                 {"profile": "round", "fallen": 3}, ("base", "base"), {"fallen": 1}, "width", near=True, fixed={"derive": []}),
    Switch_shape("ruin.broken_wall",
                 [{}, {"break": "jagged", "seed": 3}, {"break": "slope", "seed": 5}, {"steps": 3, "intact": 0.3, "seed": 8}, {"steps": 24, "intact": 0.8, "course": 0.05, "seed": 9},
                  {"break": "jagged", "steps": 24, "course": 1.0, "length": 64.0, "height": 32.0, "seed": 1000000}, {"break": "slope", "steps": 3, "length": 0.1, "height": 0.1, "thickness": 0.02},
                  {"seed": 17, "derive": ["length", "height", "thickness", "intact", "break", "course", "steps"]}, {"shading": "smooth"}],
                 {"break": "jagged", "steps": 12}, ("start", "end"), {"steps": 5}, "length", near=True, drag_from=3.0, fixed={"derive": []}),
    Switch_shape("ruin.rubble",
                 [{}, {"blocks": 4, "seed": 3}, {"blocks": 48, "seed": 5}, {"radius": 8.0, "height": 0.6, "block_size": 1.5, "seed": 8}, {"radius": 0.3, "height": 0.2, "block_size": 1.5, "seed": 9},
                  {"blocks": 13, "block_size": 0.1, "seed": 1000000}, {"seed": 17, "derive": ["radius", "height", "blocks", "block_size"]}, {"shading": "smooth"}],
                 {"blocks": 24, "height": 0.5}, None, {"blocks": 9}, "radius", near=True, fixed={"derive": []}),
    Switch_shape("ruin.cracked_floor",
                 [{}, {"fragments": 3, "seed": 3}, {"fragments": 24, "tilt": 4.0, "missing": 0.2, "seed": 5}, {"tilt": 0.0, "missing": 0.0}, {"tilt": 0.0, "missing": 0.0, "thickness": 0.01},
                  {"width": 6.3, "depth": 1.2, "thickness": 4.0, "fragments": 16, "seed": 1000000}, {"seed": 17, "derive": ["width", "depth", "thickness", "fragments", "tilt", "missing"]},
                  {"shading": "smooth"}],
                 {"fragments": 12, "tilt": 3.0}, ("left", "right"), {"fragments": 6}, "width", near=True, drag_from=1.0, fixed={"derive": []}),
    Switch_shape("traversal.rope_bridge",
                 [{}, {"span": 2.0, "sag": 0.03, "seed": 3}, {"span": 16.0, "width": 3.0, "sag": 0.1, "plank_gap": 0.01, "missing": 0.15, "seed": 5}, {"missing": 0.0, "plank_gap": 0.04, "rail_height": 0.6},
                  {"span": 9.5, "missing": 0.15, "rail_height": 1.5, "seed": 1000000}, {"seed": 17, "derive": ["span", "sag", "missing", "rail_height"]}, {"shading": "faceted"}],
                 {"span": 8.0, "missing": 0.15}, ("start", "end"), {"span": 4.0}, "span", near=True, drag_from=4.0, fixed={"derive": []}),
    Switch_shape("architecture.tower",
                 [{}, {"top": "flat", "slit_rows": 0}, {"profile": "square", "slit_rows": 2, "height": 7.0}, {"width": 2.5, "height": 3.5, "batter": 0.0, "wall": 0.2, "opening_width": 0.8, "opening_height": 2.0},
                  {"width": 16.0, "height": 30.0, "batter": 10.0, "wall": 0.7, "opening_width": 1.8, "opening_height": 3.4, "slit_rows": 2}, {"profile": "square", "top": "flat", "width": 2.5, "height": 3.5, "wall": 0.2},
                  {"seed": 17, "derive": ["profile", "width", "height", "batter", "wall", "top", "slit_rows"]}, {"shading": "faceted"}],
                 {"profile": "square", "width": 4.0}, ("left", "right"), {"slit_rows": 2}, "width", near=True, drag_from=3.0),
    Switch_shape("architecture.tunnel",
                 [{}, {"profile": "pointed"}, {"profile": "square"}, {"segments": 2}, {"profile": "pointed", "segments": 3},
                  {"length": 1.0, "bore_width": 1.2, "bore_height": 2.3, "wall": 0.1, "segments": 48},
                  {"profile": "pointed", "length": 32.0, "bore_width": 8.0, "bore_height": 8.0, "wall": 2.0, "segments": 48},
                  {"seed": 17, "derive": ["length", "wall", "profile"]}, {"shading": "faceted"}],
                 {"profile": "pointed", "bore_width": 3.0}, ("start", "end"), {"segments": 7}, "length", near=True, drag_from=3.0),
    Switch_shape("architecture.column",
                 [{}, {"order": "ionic"}, {"order": "corinthian"}, {"flutes": 0}, {"order": "ionic", "flutes": 1, "segments": 8}, {"order": "corinthian", "height": 0.5, "width": 4.0, "flutes": 24, "segments": 20},
                  {"order": "corinthian", "height": 24.0, "width": 0.1, "taper": 0.3}, {"seed": 17, "derive": ["order", "height", "width", "flutes", "taper"]}, {"shading": "faceted"}],
                 {"order": "corinthian", "width": 0.7}, ("base", "top"), {"flutes": 12}, "height", near=True, drag_from=3.0),
    Switch_shape("nature.rock",
                 [{}, {"form": "angular", "seed": 3}, {"form": "slab", "pieces": 4, "seed": 5}, {"form": "layered", "pieces": 1, "seed": 8}, {"form": "layered", "size": 32.0, "roughness": 1.0, "pieces": 4, "seed": 9},
                  {"size": 0.05, "roughness": 0.0, "seed": 1000000}, {"seed": 17, "derive": ["form", "size", "roughness", "pieces"]}, {"shading": "smooth"}],
                 {"form": "layered", "pieces": 4}, None, {"form": "slab"}, "size", near=True, fixed={"derive": []}),
    Switch_shape("nature.tree",
                 [{}, {"species": "conifer", "seed": 3}, {"species": "bare", "seed": 5}, {"species": "broadleaf", "seed": 8, "detail": 1.0}, {"species": "conifer", "trunk_height": 32.0, "canopy_size": 0.2, "seed": 9},
                  {"species": "bare", "trunk_height": 0.1, "canopy_size": 32.0, "detail": 0.1, "seed": 1000000}, {"seed": 17, "derive": ["trunk_height", "canopy_size", "species"]}, {"shading": "faceted"}],
                 {"trunk_height": 2.5}, None, {"species": "conifer"}, "canopy_size", near=True, drag_from=2.0, fixed={"derive": []}),
    Switch_shape("nature.bush",
                 [{}, {"size": 0.1, "twigs": 1, "seed": 3}, {"size": 16.0, "twigs": 6, "seed": 5}, {"detail": 0.1, "seed": 8}, {"size": 1.3, "detail": 1.0, "seed": 1000000},
                  {"seed": 17, "derive": ["size", "twigs"]}, {"shading": "faceted"}],
                 {"size": 1.5, "twigs": 5}, None, {"twigs": 2}, "size", near=True, fixed={"derive": []}),
    Switch_shape("nature.grass_tuft",
                 [{}, {"form": "reed", "seed": 3}, {"form": "pampas", "seed": 5}, {"form": "reed", "height": 3.0, "blades": 40, "spread": 1.0, "detail": 1.0, "seed": 8}, {"height": 0.1, "blades": 4, "spread": 0.0, "seed": 1000000},
                  {"form": "pampas", "blades": 40, "detail": 0.1, "seed": 9}, {"seed": 17, "derive": ["form", "height", "blades", "spread"]}, {"shading": "faceted"}],
                 {"form": "pampas", "height": 1.5}, None, {"form": "reed"}, "height", near=True, fixed={"derive": []}),
    Switch_shape("nature.succulent",
                 [{}, {"form": "aloe", "seed": 3}, {"form": "yucca", "seed": 5}, {"form": "yucca", "size": 4.0, "leaves": 32, "spread": 85.0, "detail": 1.0, "seed": 8}, {"size": 0.2, "leaves": 6, "spread": 10.0, "seed": 1000000},
                  {"form": "aloe", "leaves": 32, "detail": 0.1, "seed": 9}, {"seed": 17, "derive": ["form", "size", "leaves", "spread"]}, {"shading": "faceted"}],
                 {"form": "yucca", "leaves": 10}, None, {"form": "aloe"}, "size", near=True, drag_from=1.0, fixed={"derive": []}),
    Switch_shape("nature.palm_shrub",
                 [{}, {"species": "cycad", "seed": 3}, {"species": "seedling", "seed": 5}, {"species": "cycad", "size": 6.0, "fronds": 16, "detail": 1.0, "seed": 8}, {"size": 0.3, "fronds": 3, "seed": 1000000},
                  {"species": "seedling", "fronds": 16, "detail": 0.1, "seed": 9}, {"seed": 17, "derive": ["species", "size", "fronds"]}, {"shading": "faceted"}],
                 {"species": "cycad", "fronds": 8}, None, {"species": "seedling"}, "size", near=True, drag_from=1.0, fixed={"derive": []}),
    Switch_shape("nature.leaf_plant",
                 [{}, {"form": "taro", "seed": 3}, {"form": "strelitzia", "seed": 5}, {"form": "fern", "seed": 8}, {"form": "tree_fern", "seed": 9}, {"form": "tree_fern", "height": 8.0, "leaves": 14, "droop": 1.0, "leaf_width": 0.6, "detail": 1.0, "seed": 11},
                  {"height": 0.3, "leaves": 3, "droop": 0.0, "leaf_width": 0.1, "detail": 0.1, "seed": 1000000}, {"seed": 17, "derive": ["form", "height", "leaves", "droop", "leaf_width"]}, {"shading": "faceted"}],
                 {"form": "strelitzia", "leaves": 6}, None, {"form": "fern"}, "height", near=True, drag_from=1.5, fixed={"derive": []}),
    Switch_shape("nature.palm",
                 [{}, {"species": "date", "seed": 3}, {"species": "royal", "seed": 5}, {"species": "fan", "seed": 8}, {"species": "bottle", "seed": 9, "detail": 1.0},
                  {"species": "fan", "height": 40.0, "fronds": 24, "bend": 0.5, "droop": 1.0, "segments": 12, "detail": 1.0, "seed": 11},
                  {"species": "coconut", "height": 1.5, "fronds": 3, "bend": 0.0, "droop": 0.0, "segments": 4, "detail": 0.1, "seed": 1000000},
                  {"seed": 17, "derive": ["species", "height", "bend", "fronds", "frond_length", "droop"]}, {"shading": "faceted"}],
                 {"species": "fan", "fronds": 10}, None, {"species": "royal"}, "height", near=True, drag_from=6.0, fixed={"derive": []}),
    Switch_shape("nature.palm_clump",
                 [{}, {"species": "rhapis", "seed": 3}, {"species": "nipa", "seed": 5}, {"species": "areca", "height": 16.0, "stems": 9, "fronds": 10, "spread": 1.0, "detail": 1.0, "seed": 8},
                  {"species": "rhapis", "height": 0.5, "stems": 1, "fronds": 2, "spread": 0.0, "seed": 1000000}, {"species": "nipa", "stems": 9, "detail": 0.1, "seed": 9},
                  {"seed": 17, "derive": ["species", "stems", "height", "spread", "fronds"]}, {"shading": "faceted"}],
                 {"species": "rhapis", "stems": 3}, None, {"species": "nipa"}, "height", near=True, drag_from=3.0, fixed={"derive": []}),
    Switch_shape("nature.bamboo",
                 [{}, {"culms": 3, "seed": 3}, {"culms": 12, "seed": 5}, {"culms": 16, "height": 16.0, "radius": 4.0, "lean": 20.0, "cane_width": 0.03, "detail": 1.0, "seed": 8},
                  {"culms": 4, "height": 1.0, "radius": 0.1, "lean": 0.0, "cane_width": 0.3, "detail": 0.1, "seed": 1000000}, {"seed": 17, "derive": ["height", "culms", "radius", "lean", "cane_width"]},
                  {"shading": "faceted"}],
                 {"culms": 5, "lean": 8.0}, None, {"culms": 10}, "height", near=True, drag_from=4.0, fixed={"derive": []}),
    Switch_shape("nature.boulder_cluster",
                 [{}, {"form": "angular", "count": 10, "seed": 3}, {"form": "worn", "count": 2, "seed": 5}, {"radius": 16.0, "count": 10, "size_spread": 1.0, "roughness": 1.0, "seed": 8},
                  {"radius": 0.3, "size_spread": 0.0, "roughness": 0.0, "seed": 1000000}, {"seed": 17, "derive": ["radius", "count", "size_spread", "form", "roughness"]}, {"shading": "faceted"}],
                 {"radius": 1.5, "count": 7}, None, {"form": "worn"}, "radius", near=True, drag_from=1.0, fixed={"derive": []}),
    Switch_shape("nature.stepping_stone",
                 [{}, {"sides": 5, "seed": 3}, {"sides": 9, "seed": 5}, {"diameter": 4.0, "thickness": 0.05, "seed": 8}, {"diameter": 0.3, "thickness": 0.5, "seed": 1000000},
                  {"seed": 17, "derive": ["diameter", "thickness", "sides"]}, {"shading": "faceted"}],
                 {"diameter": 1.5, "sides": 6}, ("base", "top"), {"sides": 8}, "diameter", near=True, fixed={"derive": []}),
    Switch_shape("nature.rock_arch",
                 [{}, {"segments": 8, "seed": 3}, {"segments": 24, "roughness": 1.0, "seed": 5}, {"span": 12.0, "rise": 10.0, "thickness": 4.0, "depth": 6.0, "seed": 8},
                  {"span": 1.0, "rise": 1.0, "thickness": 0.4, "depth": 0.5, "roughness": 0.0, "seed": 1000000}, {"seed": 17, "derive": ["span", "rise", "thickness", "depth", "roughness"]}, {"shading": "smooth"}],
                 {"span": 4.0, "rise": 2.5}, ("start", "end"), {"depth": 2.0}, "span", near=True, drag_from=2.0, fixed={"derive": []}),
    Switch_shape("nature.rock_spire",
                 [{}, {"form": "stack", "seed": 3}, {"form": "hoodoo", "strata": 4, "segments": 6, "seed": 5}, {"form": "mesa", "height": 60.0, "radius": 32.0, "roughness": 1.0, "strata": 16, "segments": 20, "seed": 8},
                  {"height": 0.5, "radius": 0.2, "lean": 15.0, "taper": 1.0, "roughness": 0.0, "seed": 1000000}, {"seed": 17, "derive": ["form", "height", "radius", "taper", "lean", "roughness", "strata"]},
                  {"shading": "smooth"}],
                 {"form": "hoodoo", "height": 4.0}, None, {"form": "mesa"}, "height", near=True, drag_from=3.0, fixed={"derive": []}),
    Switch_shape("nature.basalt_columns",
                 [{}, {"column_width": 0.15, "seed": 3}, {"radius": 0.25, "column_width": 4.0, "seed": 5}, {"radius": 16.0, "height": 32.0, "height_spread": 0.9, "step": 2.0, "seed": 8},
                  {"height": 0.2, "height_spread": 0.0, "step": 0.05, "seed": 1000000}, {"seed": 17, "derive": ["radius", "column_width", "height", "height_spread"]}, {"shading": "smooth"}],
                 {"height": 2.0, "step": 0.2}, None, {"radius": 1.0}, "height", near=True, drag_from=2.0, fixed={"derive": []}),
    Switch_shape("nature.cliff",
                 [{}, {"strata": "layered", "height": 9.0, "seed": 3}, {"strata": "blocky", "ledges": 3, "overhang": 0.25, "seed": 5}, {"length": 64.0, "height": 48.0, "depth": 32.0, "strata": "layered", "ledges": 3, "roughness": 1.0, "seed": 8},
                  {"length": 1.0, "height": 0.5, "depth": 1.5, "overhang": -0.25, "roughness": 0.0, "ledges": 0, "seed": 1000000}, {"seed": 17, "derive": ["length", "height", "depth", "strata", "overhang", "roughness", "ledges"]},
                  {"shading": "smooth"}],
                 {"height": 4.0, "ledges": 2}, ("end", "start"), {"strata": "layered"}, "height", near=True, drag_from=3.0, fixed={"derive": []}),
    Switch_shape("nature.shore",
                 [{}, {"undulation": 1.0, "seed": 3}, {"length": 64.0, "run": 64.0, "rise": 4.0, "berm": 0.8, "seed": 5}, {"length": 1.0, "run": 2.0, "rise": 0.1, "berm": 0.0, "undulation": 0.0, "seed": 1000000},
                  {"seed": 17, "derive": ["length", "run", "undulation", "berm"]}, {"shading": "faceted"}],
                 {"length": 6.0, "rise": 1.5}, ("end", "start"), {"rise": 0.5}, "length", near=True, drag_from=4.0, fixed={"derive": []}),
    Switch_shape("nature.water",
                 [{}, {"subdivisions": 31}, {"width": 64.0, "depth": 1.0, "subdivisions": 3}, {"seed": 17, "derive": ["width", "depth"]}, {"shading": "smooth"}],
                 {"width": 5.0, "subdivisions": 2}, ("right", "left"), {"depth": 4.0}, "width", near=True, drag_from=4.0),
    Switch_shape("nature.hill",
                 [{}, {"rocks": 4, "segments": 40, "seed": 3}, {"rocks": 1, "segments": 8, "seed": 5}, {"radius": 128.0, "height": 32.0, "seed": 8}, {"radius": 0.5, "height": 0.05, "seed": 1000000},
                  {"seed": 17, "derive": ["radius", "height", "rocks"]}, {"shading": "faceted"}],
                 {"height": 1.5, "rocks": 3}, None, {"radius": 2.0}, "height", near=True, drag_from=1.0, fixed={"derive": []}),
    Switch_shape("nature.land_mass",
                 [{}, {"erosion": 1.0, "segments": 48, "seed": 3}, {"erosion": 0.0, "segments": 8, "seed": 5}, {"footprint": 128.0, "height": 32.0, "seed": 8}, {"footprint": 0.5, "height": 0.05, "seed": 1000000},
                  {"seed": 17, "derive": ["footprint", "height", "erosion"]}, {"shading": "smooth"}],
                 {"footprint": 5.0, "erosion": 0.8}, ("top", "base"), {"footprint": 3.0}, "height", near=True, drag_from=1.0, fixed={"derive": []}),
    Switch_shape("nature.dune",
                 [{}, {"asymmetry": 0.8, "segments": 48, "seed": 3}, {"asymmetry": 0.0, "segments": 9, "seed": 5}, {"length": 64.0, "width": 32.0, "height": 8.0, "seed": 8},
                  {"length": 2.1, "width": 2.0, "height": 0.05, "seed": 1000000}, {"seed": 17, "derive": ["length", "width", "height", "asymmetry"]}, {"shading": "faceted"}],
                 {"height": 1.2}, None, {"length": 8.0}, "height", near=True, drag_from=0.6, fixed={"derive": []}),
    Switch_shape("nature.ground_patch",
                 [{}, {"irregularity": 0.6, "segments": 48, "seed": 3}, {"irregularity": 0.0, "dome": 0.0, "segments": 8, "seed": 5}, {"size": 32.0, "thickness": 0.4, "dome": 0.1, "seed": 8},
                  {"size": 0.2, "thickness": 0.01, "seed": 1000000}, {"seed": 17, "derive": ["size", "irregularity", "dome"]}, {"shading": "faceted"}],
                 {"size": 2.0, "dome": 0.08}, None, {"thickness": 0.1}, "size", near=True, drag_from=1.0, fixed={"derive": []}),
    Switch_shape("nature.log",
                 [{}, {"form": "stump", "seed": 3}, {"form": "driftwood", "stubs": 4, "seed": 5}, {"length": 8.0, "width": 2.0, "bend": 1.0, "segments": 14, "seed": 8}, {"form": "stump", "length": 0.3, "width": 2.0, "seed": 9},
                  {"form": "driftwood", "length": 0.3, "width": 0.1, "bend": 0.0, "stubs": 0, "segments": 6, "seed": 1000000}, {"seed": 17, "derive": ["form", "length", "width", "bend", "stubs"]}, {"shading": "faceted"}],
                 {"form": "driftwood", "length": 3.0}, ("top", "base"), {"form": "stump"}, "length", near=True, drag_from=1.5, fixed={"derive": []}),
    Switch_shape("nature.shell",
                 [{}, {"form": "scallop", "seed": 3}, {"form": "starfish", "ribs": 5, "seed": 5}, {"size": 2.0, "ribs": 12, "seed": 8}, {"form": "scallop", "size": 2.0, "ribs": 12, "seed": 9},
                  {"form": "starfish", "size": 0.05, "ribs": 12, "seed": 1000000}, {"seed": 17, "derive": ["form", "size", "ribs"]}, {"shading": "faceted"}],
                 {"form": "scallop", "size": 0.5}, None, {"form": "starfish"}, "size", near=True, drag_from=0.3, fixed={"derive": []}),
    Switch_shape("nature.blocky_tree",
                 [{}, {"form": "tiers", "blocks": 4, "seed": 3}, {"form": "cluster", "blocks": 4, "seed": 5}, {"trunk_height": 8.0, "canopy_size": 8.0, "blocks": 1, "seed": 8}, {"form": "cluster", "blocks": 1, "seed": 9},
                  {"form": "cluster", "trunk_height": 0.3, "canopy_size": 0.5, "seed": 1000000}, {"seed": 17, "derive": ["form", "trunk_height", "canopy_size", "blocks"]}, {"shading": "smooth"}],
                 {"form": "tiers", "canopy_size": 2.5}, None, {"form": "cluster"}, "canopy_size", near=True, drag_from=1.5, fixed={"derive": []}),
]


NEAR_SHAPES = {entry.shape for entry in SWITCH_SHAPES if entry.near}
# Files without a code shape to compare with; the values of their pieces under --compare-editor.
GRAPH_SHAPES = {
    "architecture.opening_wall": [{}, {"length": 6.0, "opening_x": -1.5, "sill_height": 0.0, "opening_height": 0.9}, {"seed": 17, "derive": ["length", "height", "thickness", "opening_width", "opening_x"]}],
    "architecture.window_row": [{}, {"length": 6.0, "windows": 5, "window_width": 0.8, "arch_radius": 0.0}, {"length": 3.0, "windows": 8, "arch_radius": 0.15, "sill_depth": 0.04, "detail": 1.0},
                                {"seed": 17, "derive": ["length", "height", "thickness", "windows", "window_width", "window_height", "sill_height", "arch_radius"]}],
    "prop.bracket": [{}, {"width": 0.6, "holes": 3, "height": 0.15, "thickness": 0.012}, {"height": 0.6, "depth": 0.4, "thickness": 0.06, "holes": 1, "bolt": 0.05, "detail": 1.0},
                     {"seed": 17, "derive": ["width", "height", "depth", "thickness", "holes", "bolt", "bevel"]}],
    "prop.cog_wheel": [{}, {"diameter": 0.4, "teeth": 9, "spokes": 3}, {"diameter": 2.0, "teeth": 24, "spokes": 6, "thickness": 0.2, "detail": 1.0},
                       {"seed": 17, "derive": ["diameter", "teeth", "thickness", "bore", "spokes", "bevel"]}],
    "architecture.gutter": [{}, {"length": 6.0, "brackets": 6, "ends": "start"}, {"width": 0.3, "wall": 0.02, "brackets": 3, "ends": "both", "detail": 1.0},
                            {"seed": 17, "derive": ["length", "width", "wall", "brackets", "ends"]}],
    "prop.crate_open": [{}, {"width": 2.0, "height": 0.4, "depth": 0.5, "frame": 0.1}, {"width": 0.5, "height": 1.2, "depth": 0.5, "wall": 0.06, "frame": 0.3},
                        {"seed": 17, "derive": ["width", "height", "depth", "wall", "frame"]}]
}


def read_meshes(path):
    """(node name, [(attribute name, component type, bytes)], [digest of a primitive's whole data], shape id) of each mesh of a saved scene, by
    the node that has it; the shape is that of its piece record, "" without one. The attributes are a primitive's positions and indices, and
    the facets and all attributes of its geometry, the texture coordinates and normals among them."""
    with open(path, encoding="utf-8") as file:
        document = json.load(file)
    buffers = []
    for buffer in document.get("buffers", []):
        if buffer["uri"].startswith("data:"):
            buffers.append(base64.b64decode(buffer["uri"].split(",", 1)[1]))
        else:
            with open(os.path.join(os.path.dirname(path), buffer["uri"]), "rb") as file:
                buffers.append(file.read())

    def accessor(name, index):
        entry = document["accessors"][index]
        view = document["bufferViews"][entry["bufferView"]]
        size = {"SCALAR": 1, "VEC2": 2, "VEC3": 3, "VEC4": 4}[entry["type"]] * {5120: 1, 5121: 1, 5122: 2, 5123: 2, 5125: 4, 5126: 4}[entry["componentType"]]
        stride = view.get("byteStride", size)
        begin = view.get("byteOffset", 0) + entry.get("byteOffset", 0)
        data = buffers[view["buffer"]]
        return name, entry["componentType"], b"".join(data[begin + i * stride:begin + i * stride + size] for i in range(entry["count"]))

    # The lists of the topology are accessors, the attributes buffer views.
    def topology_of(geometry):
        return [accessor(key, geometry[key]) for key in ("facet_vertex_counts", "facet_vertex_indices", "edge_vertices") if key in geometry]

    def geometry_attributes_of(geometry):
        attributes = []
        for entry in geometry["attributes"]:
            view = document["bufferViews"][entry["buffer_view"]]
            begin = view.get("byteOffset", 0)
            component = 5126 if entry["element_type"] in ("float", "vec2f", "vec3f", "vec4f") else 0
            attributes.append((f"{entry['element']} {entry['name']}", component, buffers[view["buffer"]][begin:begin + view["byteLength"]]))
        return attributes

    def digest_of(attributes):
        digest = hashlib.sha256()
        for name, _, data in attributes:
            digest.update(name.encode() + data)
        return digest.digest()

    meshes = []
    for node in document["nodes"]:
        if "mesh" in node:
            accessors, digests = [], []
            for primitive in document["meshes"][node["mesh"]]["primitives"]:
                own = [accessor(name, index) for name, index in sorted(primitive["attributes"].items())] + [accessor("indices", primitive["indices"])]
                geometry = primitive["extensions"]["ERHE_geometry"]
                topology = topology_of(geometry)
                if not topology:
                    raise RuntimeError(f"no facets in the geometry of '{node.get('name', '')}'")
                attributes = own + topology + geometry_attributes_of(geometry)
                accessors += attributes
                digests.append(digest_of(attributes))
            meshes.append((node.get("name", ""), accessors, digests, piece_record(node).get("Kit_piece.shape", "")))
    return meshes


# By which the values of a near shape may differ (doc/editor/level_kit_graph_shapes.md "Converting a C++ shape"): metres
# of a position; tiles of a texture coordinate, and the length of a normal.
POSITION_TOLERANCE, OTHER_TOLERANCE = 1.0e-5, 1.0e-4
# Of the tangents and of texcoord_1, made from the edges of a facet: the rounding of a position over the size of the facet. A
# tangent seam is 1e-2 and more.
FACET_TOLERANCE = 1.0e-3
FACET_ATTRIBUTES = ("tangent", "texcoord_1")
# MikkTSpace splits a quad along its shorter diagonal; where the two are equal a last bit chooses. That turns the bitangent,
# which no shader reads (it is made from the normal and the tangent), and in these shapes the tangent too.
DIAGONAL_ATTRIBUTES = ("bitangent",)
DIAGONAL_TANGENT_SHAPES = ("industrial.pipe", "architecture.tower")


def mesh_difference(a, b, shape):
    """What is not within the tolerance of a mesh of the shape in two scenes; "" when all is. NaN is not."""
    skipped = DIAGONAL_ATTRIBUTES + (("tangent",) if shape in DIAGONAL_TANGENT_SHAPES else ())
    if [entry[:2] for entry in a] != [entry[:2] for entry in b]:
        return "other attributes"
    for (name, component, x), (_, _, y) in zip(a, b):
        if name.split(" ")[-1] in skipped or (x == y and component != 5126):
            continue
        if component != 5126:
            return f"{name} differs"
        x, y = (struct.unpack(f"<{len(data) // 4}f", data) for data in (x, y))
        if len(x) != len(y):
            return f"{len(x)} and {len(y)} values of {name}"
        tolerance = POSITION_TOLERANCE if name.startswith("POSITION") or name.endswith("centroid") else (FACET_TOLERANCE if name.split(" ")[-1] in FACET_ATTRIBUTES else OTHER_TOLERANCE)
        beyond = [abs(p - q) for p, q in zip(x, y) if not abs(p - q) <= tolerance]
        if beyond:
            return f"{name} differs by {max(beyond)}, at {len(beyond)} of {len(x)} values"
    return ""


def compare_meshes(expected, other):
    """The first differences of the meshes of two scenes in file order, with the shapes of the pieces; equal bytes unless the shape is near."""
    if [(name, shape) for name, _, _, shape in expected] != [(name, shape) for name, _, _, shape in other]:
        return ["other nodes with a mesh, or of another shape"]
    differences = []
    for (name, a, a_digests, shape), (_, b, b_digests, _) in zip(expected, other):
        difference = mesh_difference(a, b, shape) if shape in NEAR_SHAPES else ("" if a_digests == b_digests else "other bytes")
        if difference:
            differences.append(f"{name}: {difference}")
    return differences[:5]


# The pieces of make_flow() and their shapes.
FLOW_PIECES = {"flow wall": "architecture.wall", "flow next": "architecture.wall", "flow railing": "architecture.railing"}


def make_switch_scene(editor, shapes):
    """Pieces of each shape at many values, placed, edited, replaced, joined, laid out and, with a handle, dragged by it; and a floor
    with walls, which take its values and give theirs on."""
    editor.call("create_scene")
    editor.wait_idle()
    scene = editor.scene_names()[-1]
    all_ids = {}
    for index, entry in enumerate(shapes):
        left = 200.0 * index
        pieces = [{"shape": entry.shape, "name": f"{entry.shape} size {i}", "position": [left, 0.0, 70.0 * i], "parameters": values} for i, values in enumerate(entry.sizes)]
        pieces += [{"shape": entry.shape, "name": f"{entry.shape} {name}", "position": [left + x, 0.0, -10.0]} for name, x in (("edited", 10.0), ("dragged", 20.0), ("joined", 30.0), ("host", 40.0))]
        pieces += [{"shape": "basic.block" if entry.shape == "basic.wedge" else "basic.wedge", "name": f"{entry.shape} replaced", "position": [left + 50.0, 0.0, -10.0]}]
        ids = {piece["name"].removeprefix(entry.shape + " "): piece["id"] for piece in editor.call("level_place_pieces", {"scene_name": scene, "pieces": pieces})["pieces"]}
        editor.wait_idle()
        steps = (
            ("level_set_piece_parameters", {"node_id": ids["edited"], "parameters": entry.edit}),
            ("level_replace_pieces",       {"node_ids": [ids["replaced"]], "shape": entry.shape}),
            ("level_create_layout",        {"position": [left, 0.0, -30.0], "items": [{"shape": entry.shape, "parameters": entry.layout}], "pattern": {"kind": "line", "count": 5, "step": 1.5}}),
        ) + ((("level_drag_piece_handle", {"node_id": ids["dragged"], "index": 0, "offset": 0.4}),) if entry.has_handles else ()) + (
            (("level_connect_pieces", {"node_id": ids["joined"], "connector": entry.join[0], "to_piece_id": ids["host"], "to_connector": entry.join[1]}),) if entry.join else ())
        for tool, arguments in steps:
            editor.call(tool, {"scene_name": scene, **arguments})
            editor.wait_idle()
        handles = editor.call("level_get_piece_handles", {"scene_name": scene, "node_id": ids["dragged"]})["handles"]
        if bool(handles) != entry.has_handles:
            raise RuntimeError(f"{entry.shape} has {len(handles)} handles; its Switch_shape says has_handles={entry.has_handles}")
        all_ids[entry.shape] = ids
    make_flow(editor, scene)
    return scene, all_ids


def make_flow(editor, scene):
    """A floor whose edge gives a wall its values, that wall another at its end, and it a railing on its top."""
    floor = editor.call("level_create_layout", {"scene_name": scene, "name": "flow floor", "position": [0.0, 0.0, -100.0],
                                                "pattern": {"kind": "floor", "floor": {"wall_thickness": 0.3, "room_height": 2.5, "wall_material": "Kit Stone"}}})
    editor.wait_idle()
    ids = {}
    for name, connector, target, target_connector in (("flow wall", "base", floor["id"], "edge_0"), ("flow next", "start", "flow wall", "end"),
                                                      ("flow railing", "base", "flow wall", "top")):
        reply = editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": FLOW_PIECES[name], "name": name, "connect": {
            "connector": connector, "to_piece_id": ids.get(target, target), "to_connector": target_connector}}]})
        ids[name] = reply["pieces"][0]["id"]
        editor.wait_idle()
    editor.call("level_set_piece_parameters", {"scene_name": scene, "node_id": ids["flow wall"], "parameters": {"thickness": 0.4}})
    editor.wait_idle()


def describe_scene(editor, scene):
    """What the editor says of each piece, without the ids of the session."""
    keys = ("name", "shape", "parameters_text", "parameters", "mesh_key", "collision", "world_aabb", "position", "rotation_xyzw", "materials", "follows_kit", "problem", "physics", "light_frames")
    pieces = editor.call("level_get_pieces", {"scene_name": scene})["pieces"]
    connectors = editor.call("level_get_connectors", {"scene_name": scene, "node_ids": [piece["id"] for piece in pieces]})["pieces"]
    schematic = editor.call("get_schematic", {"scene_name": scene})["nodes"]

    def without_ids(value):
        if isinstance(value, dict):
            session = ("node", "scene_name")  # the uid a schematic node names its piece by
            return {key: without_ids(entry) for key, entry in value.items() if not key.endswith("id") and not key.endswith("ids") and key not in session}
        return [without_ids(entry) for entry in value] if isinstance(value, list) else value

    # The hull is compared by its point count and its reach along 26 directions; which equal points it was made of is no matter of the shape.
    for piece in pieces:
        physics = piece["physics"]
        physics["collision_shape"] = re.sub(r"source points = \d+, ", "", physics["collision_shape"])
        if piece["collision"] == "convex_hull" and physics["hull_reach"] is None and "hull vertices = 0" not in physics["collision_shape"]:
            raise RuntimeError(f"no reach of the hull of '{piece['name']}': {physics['collision_shape']}")

    order = lambda entry: json.dumps(entry, sort_keys=True)
    handles = [without_ids(editor.call("level_get_piece_handles", {"scene_name": scene, "node_id": piece["id"]})) for piece in pieces if piece["name"].endswith((" edited", " dragged"))]
    return {
        "pieces":     sorted((without_ids({key: piece.get(key) for key in keys}) for piece in pieces), key=order),
        "connectors": sorted((without_ids(piece) for piece in connectors), key=order),
        "schematic":  sorted((without_ids({key: node.get(key) for key in ("name", "type", "shape", "problem", "inputs", "outputs", "parameters", "output_payloads")}) for node in schematic), key=order),
        "handles":    sorted(handles, key=order),
    }


def float_step(value):
    """From the 32 bit float nearest to the value to the next one."""
    return 2.0 ** (max(math.frexp(value)[1], -125) - 24)


def first_difference(a, b, path=""):
    """The first place two JSON values differ in, floats by more than 1e-5, with both values there; "" when there is none.
    The bounds of a piece are rounded where it stands, so there one float step more is no difference of the piece."""
    if isinstance(a, dict) and isinstance(b, dict) and a.keys() == b.keys():
        return next((found for found in (first_difference(a[key], b[key], f"{path}/{key}") for key in a) if found), "")
    if isinstance(a, list) and isinstance(b, list) and len(a) == len(b):
        return next((found for found in (first_difference(x, y, f"{path}/{i}") for i, (x, y) in enumerate(zip(a, b))) if found), "")
    if isinstance(a, float) and isinstance(b, float) and abs(a - b) <= 1.0e-5 + (float_step(max(abs(a), abs(b))) if "/world_aabb/" in path else 0.0):
        return ""
    return "" if a == b else f"{path}: {json.dumps(a)[:200]} and {json.dumps(b)[:200]}"


def describe_shape(editor, scene, shape_id):
    shape = editor.call("level_get_kits", {"scene_name": scene, "shapes": [shape_id]})["shapes"][0]
    source = {key: shape.pop(key) for key in ("file", "replaces_code_shape")}
    shape["property_mappings"].sort(key=lambda mapping: mapping["property"])  # their order says nothing (kit_shape_compare.cpp sorts them too)
    return shape, source


def measure(editor, scene, entry, node_id, label):
    """Prints the times of held handle drag steps and of placing 500 pieces of different sizes."""
    steps = []
    if entry.has_handles:
        editor.call("set_log_levels", {"loggers": {"editor.scene": "trace"}})
        start = len(editor.read_log())
        editor.call("level_drag_piece_handle", {"scene_name": scene, "node_id": node_id, "index": 0, "offset": 0.01, "release": False})
        for i in range(200):
            editor.call("level_drag_piece_handle", {"scene_name": scene, "node_id": node_id, "action": "move", "offset": 0.01 + 0.005 * i})
        editor.call("level_drag_piece_handle", {"scene_name": scene, "node_id": node_id, "action": "cancel"})
        editor.wait_idle()
        lines = [line for line in editor.read_log()[start:].splitlines() if "preview step" in line and line.endswith(" ms")]
        steps = [float(line[:-3].rsplit(" ", 1)[1]) for line in lines]
        editor.call("set_log_levels", {"loggers": {"editor.scene": "info"}})
    placing = []
    for run in range(5):
        pieces = [{"shape": entry.shape, "position": [2.0 * (i % 25), 0.0, 1000.0 + 2.0 * (i // 25)], "parameters": {**entry.fixed, entry.drag: entry.drag_from + 0.001 * i + 0.0001 * (run + 1)}} for i in range(500)]
        begin = time.monotonic()
        editor.call("level_place_pieces", {"scene_name": scene, "pieces": pieces}, 600.0)
        editor.wait_idle()
        placing.append(1000.0 * (time.monotonic() - begin))
        editor.call("undo")
        editor.wait_idle()
    drag = f"median {statistics.median(steps):.3f} ms, max {max(steps):.3f} ms" if steps else "no handle"
    print(f"MEASURE {entry.shape} {label}: {len(steps)} drag steps, {drag}; "
          f"500 pieces placed in {statistics.median(placing):.0f} ms (median of {len(placing)})", flush=True)


def make_run(exe, workdir, path, shapes):
    """One run's editor, the switch scene made in it and saved to path, and what the editor says of both."""
    editor = pav.Editor(exe, workdir)
    scene, ids = make_switch_scene(editor, shapes)
    editor.call("level_get_kit_thumbnails", {"request_all": True, "scene_name": scene})
    thumbnails = {entry["id"]: entry for entry in wait_thumbnails(editor)["shapes"]}
    run = {"scene": describe_scene(editor, scene), "shapes": {
        entry.shape: (*describe_shape(editor, scene, entry.shape), thumbnails[entry.shape]) for entry in shapes}}
    editor.save(scene, path)
    return editor, scene, ids, run


def run_code(exe, workdir, path, shapes, is_measured):
    """The run without files, to its end: the second part of the file run loads its scene."""
    editor, scene, ids, run = make_run(exe, workdir, path, shapes)
    if is_measured:
        for entry in shapes:
            measure(editor, scene, entry, ids[entry.shape]["edited"], "code")
    editor.close(scene)
    loaded = editor.load(path)
    loaded_scene = describe_scene(editor, loaded)
    status = editor.export(loaded)
    check("the scene of the code shape is prepared", status.get("state") == "done", json.dumps(status)[:300])
    editor.stop()
    return run, loaded_scene


def near_nodes(editor, scene):
    """The ids of the pieces of the near shapes, a layout for its own pieces."""
    layouts = {child["id"]: layout["id"] for layout in editor.call("level_get_layouts", {"scene_name": scene})["layouts"] for child in layout["children"]}
    pieces = editor.call("level_get_pieces", {"scene_name": scene})["pieces"]
    return sorted({layouts.get(piece["id"], piece["id"]) for piece in pieces if piece["shape"] in NEAR_SHAPES})


def run_switch(exe, work, shapes, is_measured):
    code_workdir, _ = make_workdir(work, "code")
    file_workdir = pav.make_workdir(work, "file")
    code_path, file_path, loaded_path = (os.path.join(work, name) for name in ("code.gltf", "file.gltf", "loaded.gltf"))
    runs = {}
    with concurrent.futures.ThreadPoolExecutor(max_workers=1) as executor:
        code_run = executor.submit(run_code, exe, code_workdir, code_path, shapes, is_measured)
        if is_measured:
            code_run.result()  # a second editor would be in the times
        editor, scene, ids, runs["file"] = make_run(exe, file_workdir, file_path, shapes)
        print("MEASURE startup: " + next(line for line in editor.read_log().splitlines() if "Kit shape files:" in line), flush=True)
        if is_measured:
            for entry in shapes:
                measure(editor, scene, entry, ids[entry.shape]["edited"], "file")
        editor.close(scene)
        runs["code"], loaded_code_scene = code_run.result()
    loaded = editor.load(code_path)
    loaded_scene = describe_scene(editor, loaded)
    status = editor.status(loaded)
    near = near_nodes(editor, loaded)
    missing = editor.status(loaded)["kinds"]
    if near:
        editor.call("delete_nodes", {"scene_name": loaded, "ids": near})
    kept = editor.status(loaded)["kinds"]
    check("the prepared meshes and BVHs of the shapes that give the bits of the code are all present with the file",
          all(kept[kind]["missing"] == 0 and kept[kind]["present"] > 0 for kind in ("local_mesh", "raytrace_bvh")), json.dumps(kept)[:900])
    if near:
        editor.call("undo")
        editor.wait_idle()
    counts = editor.export(loaded)["export"]["counts"]
    check("an export with the file makes the meshes and BVHs that are missing",
          all(counts[kind]["made"] == missing[kind]["missing"] and counts[kind]["present"] > 0 for kind in ("local_mesh", "raytrace_bvh")), json.dumps([missing, counts])[:900])
    editor.save(loaded, loaded_path)
    editor.stop()
    code, file = runs["code"], runs["file"]
    for name in code["shapes"]:
        (code_shape, code_source, code_thumbnail), (file_shape, file_source, file_thumbnail) = code["shapes"][name], file["shapes"][name]
        check(f"{name}: one run has the code shape, the other the file", code_source["file"] == "" and file_source["replaces_code_shape"], json.dumps([code_source, file_source]))
        budgets = code_shape.pop("triangle_budget"), file_shape.pop("triangle_budget")  # stated by hand in the code, counted for a file
        check(f"{name}: the file has no more triangles than the code shape states", budgets[1] <= budgets[0], str(budgets))
        difference = first_difference([code_shape, code_thumbnail], [file_shape, file_thumbnail])
        check(f"{name}: the catalog says the same of both, and the thumbnails have one key", not difference, difference)
    shipped = {name.removesuffix(".json") for name in os.listdir(os.path.join(REPO_ROOT, "res", "editor", "kit_shapes")) if name.endswith(".json")}
    check("every shipped file of a code shape is compared", shipped - set(GRAPH_SHAPES) == {entry.shape for entry in SWITCH_SHAPES}, str(sorted(shipped)))
    for expected, other, label in ((code["scene"], file["scene"], "made with the file"), (loaded_code_scene, loaded_scene, "loaded with the file")):
        for key, value in expected.items():
            difference = first_difference(value, other[key])
            check(f"the scene {label} has the {key} of the same scene of the code shapes", len(value) > 0 and not difference, difference or f"{len(value)} entries")
    expected = read_meshes(code_path)
    for path, label in ((file_path, "made with the file"), (loaded_path, "loaded with the file")):
        differences = compare_meshes(expected, read_meshes(path))
        check(f"the scene {label} has the same meshes", not differences and len(expected) >= 10 * len(shapes), "; ".join(differences) or f"{len(expected)} meshes")


def make_compared_scene(exe, workdir, path, shapes, graph_shapes):
    """The switch scene and a piece of each of the graph shapes, saved to path; what the editor says of it, and its meshes."""
    editor = pav.Editor(exe, workdir)
    scene, _ = make_switch_scene(editor, shapes)
    if graph_shapes:
        pieces = [{"shape": shape, "name": f"{shape} size {i}", "position": [-200.0 * (index + 1), 0.0, 70.0 * i], "parameters": values}
                  for index, shape in enumerate(graph_shapes) for i, values in enumerate(GRAPH_SHAPES[shape])]
        editor.call("level_place_pieces", {"scene_name": scene, "pieces": pieces})
        editor.wait_idle()
    described = describe_scene(editor, scene)
    editor.save(scene, path)
    editor.stop()
    return described, read_meshes(path)


def run_compare(exe, other_exe, work, shapes, graph_shapes):
    for source, used_graph_shapes in (("files", graph_shapes), ("code", [])):
        with concurrent.futures.ThreadPoolExecutor(max_workers=2) as executor:
            runs = []
            for name, binary in (("this", exe), ("other", other_exe)):
                workdir = pav.make_workdir(work, f"{name}_{source}") if source == "files" else make_workdir(work, f"{name}_{source}")[0]
                runs.append(executor.submit(make_compared_scene, binary, workdir, os.path.join(work, f"{name}_{source}.gltf"), shapes, used_graph_shapes))
            (described, meshes), (other_described, other_meshes) = (run.result() for run in runs)
        placed = {shape for _, _, _, shape in meshes}
        wanted = {entry.shape for entry in shapes} | set(used_graph_shapes)
        check(f"the scene of the {source} has every shape", wanted <= placed, str(sorted(wanted - placed)))
        differences = [name for (name, _, digests, shape), other in zip(meshes, other_meshes) if (name, digests, shape) != (other[0], other[2], other[3])]
        check(f"the scene of the {source} has the mesh bytes of the other editor", not differences and len(meshes) == len(other_meshes), f"{len(meshes)} meshes, {len(differences)} differ: {differences[:8]}")
        for key, value in described.items():
            difference = first_difference(value, other_described[key])
            check(f"the scene of the {source} has the {key} of the other editor", len(value) > 0 and not difference, difference or f"{len(value)} entries")


def run_files(exe, work):
    workdir, kit_shapes = make_workdir(work)
    first_path, second_path = os.path.join(work, "first.gltf"), os.path.join(work, "second.gltf")
    fixture = os.path.join(kit_shapes, f"{FIXTURE}.json")
    shutil.copy(os.path.join(FIXTURES, f"{FIXTURE}.json"), fixture)
    shutil.copy(os.path.join(FIXTURES, f"{TRUNCATED}.json"), kit_shapes)
    editor = pav.Editor(exe, workdir)
    placed = run_with_fixture(editor, first_path)
    editor.stop()
    check("the first editor ended without an error", editor.process.returncode == 0, str(editor.process.returncode))

    shutil.copy(os.path.join(FIXTURES, f"{TRUNCATED}.json"), fixture)
    editor = pav.Editor(exe, workdir)
    run_with_broken_file(editor, first_path, second_path, placed)
    editor.stop()

    shutil.copy(os.path.join(FIXTURES, f"{FIXTURE}.json"), fixture)
    with open(fixture, encoding="utf-8") as source, open(os.path.join(kit_shapes, "basic.block.json"), "w", encoding="utf-8") as target:
        target.write(source.read().replace(FIXTURE, "basic.block"))
    editor = pav.Editor(exe, workdir)
    run_with_fixed_file(editor, second_path, placed)
    editor.stop()


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=editor_build.default_editor(), help="editor binary (relative to the repository root or absolute)")
    parser.add_argument("--cwd", help="the directory the working directory is made in; default: a temporary one")
    parser.add_argument("--only-files", action="store_true", help="run the checks of loaded and failed files alone")
    parser.add_argument("--only-switch", action="store_true", help="run the comparison of a C++ shape with its shipped file alone")
    parser.add_argument("--shapes", nargs="+", metavar="ID", choices=[entry.shape for entry in SWITCH_SHAPES], help="compare these shapes alone")
    parser.add_argument("--measure", action="store_true", help="print the times of handle drag steps and of placing 500 pieces")
    parser.add_argument("--compare-editor", metavar="PATH", help="compare the meshes of every shape with those of this editor binary alone")
    args = parser.parse_args()
    if args.only_files and (args.only_switch or args.shapes or args.measure):
        parser.error("--only-files compares no shape")
    if args.compare_editor and (args.only_files or args.only_switch or args.measure):
        parser.error("--compare-editor runs alone")
    shapes = [entry for entry in SWITCH_SHAPES if not args.shapes or entry.shape in args.shapes]
    exe = args.editor if os.path.isabs(args.editor) else os.path.join(REPO_ROOT, args.editor)
    if args.cwd:
        os.makedirs(args.cwd, exist_ok=True)
    work = os.path.realpath(tempfile.mkdtemp(prefix="kit_shape_files_verify_", dir=args.cwd))
    start = time.monotonic()
    try:
        if args.compare_editor:
            run_compare(exe, os.path.join(REPO_ROOT, args.compare_editor), work, shapes, [] if args.shapes else sorted(GRAPH_SHAPES))
        elif not (args.only_switch or args.shapes):
            run_files(exe, work)
        if not (args.only_files or args.compare_editor):
            run_switch(exe, work, shapes, args.measure)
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

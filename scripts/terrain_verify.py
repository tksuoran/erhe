#!/usr/bin/env python3
"""Verify the terrain item and its chunks (doc/editor/terrain.md, doc/plans/terrain_implementation.md).

Launches a headless editor (ERHE_AI_DRIVER=1, stopped by its own pid) and checks over MCP:

- create: a 2 x 2 region noise terrain made by terrain_create reports its settings, 512 x 512
  samples and 64 chunks; a second terrain made with the same arguments in another scene has the
  same hash; undo removes the terrain and redo restores it with the same hash; the terrain is
  listed in the scene's items (show_in_ui, the Scene Hierarchy window row) and its chunks are not;
  terrain_create refuses arguments outside the library's limits; a chunk id selects the terrain and is
  refused by delete, reparent and copy, the terrain refuses a child and a copy; deleting the terrain
  removes it with its chunks as one undo entry, undo and redo restore the hash; the group logs no
  warning or error;
- render: render_scene_image from a camera above the terrain differs from the image of the empty
  scene over most of the image, in terrain colors (green, grey, white), and the frame's LOD
  selection (lod_nodes) has the chunk under the camera at level 0 and the far corner chunk at a
  higher level; hiding the terrain gives the empty scene's image;
- pick: raycast straight down at three positions hits a chunk of the terrain at the height
  terrain_get_height reports, within 1 mm; outside the terrain terrain_get_height reports outside;
  a click on a chunk in the scene's viewport selects the terrain item;
- regions: terrain_add_region beside the noise terrain raises the sample and chunk counts and draws the quads across
  the border (raycast and terrain_get_height); its heights and hash equal those of a reference terrain made at once
  over the same region set with the same fill; a flat region changes the hash and the kept height range, which equals
  a pass over the samples after each change; the corner quad of four regions follows the diagonal region; removing
  the region restores the hash and takes the border quads out of the ray; undo and redo of both restore the hashes
  and the quads; the tools refuse invalid arguments (types included) with replies of their own and the last region;
  the Create window's Terrain form makes a terrain of its defaults; the Properties window with the terrain selected
  shows the Terrain group (a capture_screenshot whose allocated region cells are drawn in their color), its grid
  submits a few dozen cells with a region 3000 regions away, a click on a + cell adds a region, two clicks on it
  remove it, a selection change and an MCP add drop an armed removal, a drag of Snow Height records one undo entry;
  the group logs no warning or error;
- (in create) closing the scene of the second terrain logs that all its tracked items were released.

Usage: python3 scripts/terrain_verify.py [--editor <binary>] [--only-create] [--only-render] [--only-pick] [--only-regions] [--keep]
(default editor: build_ninja_linux_vulkan_headless/bin/editor)
"""

import argparse
import math
import re
import os
import shutil
import sys
import tempfile
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import prepared_asset_verify as pav  # noqa: E402
from prepared_asset_verify import Editor, check  # noqa: E402
from mcp_viewport_isolation import isolate_viewport  # noqa: E402

DEFAULT_EDITOR = "build_ninja_linux_vulkan_headless/bin/editor"
OUTPUT_DIR     = ""  # the work directory main() makes

TERRAIN_NAME = "Verify Terrain"
# 2 x 2 regions of 256 samples at 1 m: local 0 .. 511 m, placed so the terrain is centred on the origin.
TERRAIN_ORIGIN = [-256.0, 0.0, -256.0]
TERRAIN_ARGS = {
    "name":           TERRAIN_NAME,
    "position":       TERRAIN_ORIGIN,
    "sample_spacing": 1.0,
    "region_size":    256,
    "region_min":     [0, 0],
    "region_count":   [2, 2],
    "fill":           {"kind": "noise", "height": 10.0, "amplitude": 40.0, "feature_size": 200.0, "octave_count": 7, "seed": 7}
}
IMAGE_SIZE = (320, 180)


def create_scene(editor):
    before = set(editor.scene_names())
    editor.call("create_scene")
    deadline = time.monotonic() + 60.0
    while time.monotonic() < deadline:
        added = sorted(set(editor.scene_names()) - before)
        if added:
            editor.wait_idle()
            return added[0]
    raise RuntimeError("create_scene made no scene")


def add_sun(editor, scene):
    editor.call("create_light", {"scene_name": scene, "name": "Sun", "type": "directional", "intensity": 3.0, "position": [0.0, 300.0, 0.0]})
    editor.wait_idle()
    # Tilted 50 degrees about x and 30 degrees about y, so slopes shade and hills cast shadows.
    ax = math.radians(-50.0) * 0.5
    ay = math.radians(30.0) * 0.5
    qx = (math.sin(ax), 0.0, 0.0, math.cos(ax))
    qy = (0.0, math.sin(ay), 0.0, math.cos(ay))
    # qy * qx
    x = qy[3] * qx[0] + qy[0] * qx[3] + qy[1] * qx[2] - qy[2] * qx[1]
    y = qy[3] * qx[1] - qy[0] * qx[2] + qy[1] * qx[3] + qy[2] * qx[0]
    z = qy[3] * qx[2] + qy[0] * qx[1] - qy[1] * qx[0] + qy[2] * qx[3]
    w = qy[3] * qx[3] - qy[0] * qx[0] - qy[1] * qx[1] - qy[2] * qx[2]
    editor.call("set_node_transform", {"scene_name": scene, "node_name": "Sun", "rotation_xyzw": [x, y, z, w]})
    editor.wait_idle()


def create_terrain(editor, scene, arguments=None):
    reply = editor.call("terrain_create", dict(TERRAIN_ARGS if arguments is None else arguments, scene_name=scene))
    editor.wait_idle()
    return reply


def terrain_get(editor, scene):
    return editor.call("terrain_get", {"scene_name": scene, "terrain_name": TERRAIN_NAME})


def height_at(editor, scene, x, z):
    return editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": TERRAIN_NAME, "x": x, "z": z})


def render(editor, scene, name, eye, target, lod_nodes=None):
    path = os.path.join(OUTPUT_DIR, name)
    camera = {"eye": eye, "target": target, "fov_y_degrees": 60.0, "near": 0.1, "far": 2000.0}
    arguments = {"scene": scene, "camera": camera, "width": IMAGE_SIZE[0], "height": IMAGE_SIZE[1], "output": "png", "path": path}
    if lod_nodes is not None:
        arguments["lod_nodes"] = lod_nodes
    reply = editor.call("render_scene_image", arguments)
    return path, reply


# --- create -------------------------------------------------------------------------------------

def run_create(editor, scene, created):
    check("create: terrain_create reports the settings",
          (created.get("name") == TERRAIN_NAME) and (created.get("sample_spacing") == 1.0) and (created.get("region_size") == 256)
          and (created.get("region_count") == 4) and (created.get("regions") == [[0, 0], [1, 0], [0, 1], [1, 1]])
          and (created.get("position") == TERRAIN_ORIGIN),
          f"name {created.get('name')}, spacing {created.get('sample_spacing')}, region size {created.get('region_size')}, "
          f"regions {created.get('regions')}, position {created.get('position')}")
    bounds = created.get("sample_bounds", {})
    check("create: 512 x 512 samples", (created.get("sample_count") == 512 * 512) and (bounds.get("min") == [0, 0]) and (bounds.get("max") == [512, 512]),
          f"sample_count {created.get('sample_count')}, bounds {bounds}")
    check("create: 64 chunks", (created.get("chunk_count") == 64) and (len(created.get("chunks", [])) == 64), f"chunk_count {created.get('chunk_count')}")
    low, high = created.get("height_min"), created.get("height_max")
    check("create: the noise fill varies the heights", (low is not None) and (high is not None) and (high - low > 10.0), f"heights {low} .. {high}")
    first_hash = created.get("hash", "")
    check("create: terrain_get reads back the hash terrain_create reported", terrain_get(editor, scene).get("hash") == first_hash, first_hash)

    nodes = {node["id"]: node for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    terrain_node = nodes.get(created["id"], {})
    check("create: the terrain is listed in the scene's items (Terrain, show_in_ui, content)",
          (terrain_node.get("type") == "Terrain") and terrain_node.get("show_in_ui") and terrain_node.get("content"), str(terrain_node)[:300])
    chunk_ids = [chunk["id"] for chunk in created["chunks"]]
    listed_chunks = [chunk_id for chunk_id in chunk_ids if nodes.get(chunk_id, {}).get("show_in_ui", True)]
    chunk_root = next((node["id"] for node in nodes.values() if (node.get("parent_id") == created["id"]) and (node.get("name") == "chunks")), None)
    parented = [chunk_id for chunk_id in chunk_ids if (chunk_root is not None) and (nodes.get(chunk_id, {}).get("parent_id") == chunk_root)]
    check("create: the chunks are under the terrain's chunk root, content, and not listed",
          (listed_chunks == []) and (len(parented) == 64) and all(nodes[chunk_id].get("content") for chunk_id in parented),
          f"{len(listed_chunks)} listed, {len(parented)} under the terrain")
    rows = editor.call("get_imgui_items", {"label_contains": TERRAIN_NAME, "visible_only": False, "limit": 200}).get("items", [])
    labels = [row.get("display_label", "") for row in rows if row.get("window", "").startswith("Scene Hierarchy")]
    check("create: the Hierarchy window has a row of the terrain and none of a chunk",
          (TERRAIN_NAME in labels) and not any("chunk" in label for label in labels), str(labels)[:300])

    editor.call("undo")
    editor.wait_idle()
    nodes_after_undo = {node["id"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    refusal = editor.refusal("terrain_get", {"scene_name": scene, "terrain_name": TERRAIN_NAME})
    check("create: undo removes the terrain and its chunks",
          (refusal is not None) and (created["id"] not in nodes_after_undo) and not any(chunk_id in nodes_after_undo for chunk_id in chunk_ids),
          refusal or "terrain_get still answers")
    editor.call("redo")
    editor.wait_idle()
    redone = terrain_get(editor, scene)
    check("create: redo restores the terrain with the same hash and chunks",
          (redone.get("hash") == first_hash) and (redone.get("chunk_count") == 64) and ([c["id"] for c in redone.get("chunks", [])] == chunk_ids),
          f"{redone.get('hash')}, {redone.get('chunk_count')} chunks")

    second_scene = create_scene(editor)
    second = create_terrain(editor, second_scene)
    check("create: a second terrain made with the same arguments has the same hash", second.get("hash") == first_hash and first_hash != "",
          f"{first_hash} / {second.get('hash')}")
    check_close_released(editor, second_scene)

    for label, arguments in (
        ("a sample spacing of 0.1 m", dict(TERRAIN_ARGS, name="bad", sample_spacing=0.1)),
        ("a region size of 100",      dict(TERRAIN_ARGS, name="bad", region_size=100)),
        ("an octave count of 0",      dict(TERRAIN_ARGS, name="bad", fill={"kind": "noise", "octave_count": 0})),
        ("a duplicate name",          dict(TERRAIN_ARGS)),
        ("a position out of float range", dict(TERRAIN_ARGS, name="bad", position=[1.0e300, 0.0, 0.0]))
    ):
        check(f"create: terrain_create refuses {label}", editor.refusal("terrain_create", dict(arguments, scene_name=scene)) is not None)

    run_structure(editor, scene, created, chunk_ids, first_hash)


def chunk_parent_ids(editor, scene, chunk_ids):
    nodes = {node["id"]: node for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    return [nodes.get(chunk_id, {}).get("parent_id") for chunk_id in chunk_ids]


def run_structure(editor, scene, created, chunk_ids, first_hash):
    """A terrain is one unit: its parts are never selected, edited, deleted, moved or copied on their own."""
    terrain_id = created["id"]
    chunk_id   = chunk_ids[9]
    nodes      = editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]
    children   = {node["name"]: node["id"] for node in nodes if node.get("parent_id") == terrain_id}
    chunk_root = children.get("chunks")
    material   = children.get("Terrain material")
    check("structure: the terrain's children are its material and the chunk root",
          (chunk_root is not None) and (material is not None) and (len(children) == 2), str(children))
    expected_parents = [chunk_root] * len(chunk_ids)

    for label, part in (("a chunk", chunk_id), ("the material", material), ("the chunk root", chunk_root)):
        editor.call("select_items", {"scene_name": scene, "ids": [part]})
        editor.wait_idle()
        selected = [item.get("id") for item in editor.call("get_selection").get("items", [])]
        check(f"structure: select_items with {label} selects the terrain", selected == [terrain_id], str(selected))
        editor.call("select_items", {"scene_name": scene, "ids": []})
        editor.wait_idle()
        refusals = {
            "delete":    editor.refusal("delete_nodes", {"scene_name": scene, "ids": [part]}),
            "reparent":  editor.refusal("reparent_item", {"scene_name": scene, "item_id": part, "parent_id": 0}),
            "copy":      editor.refusal("clipboard_copy_nodes", {"scene_name": scene, "node_ids": [part]}),
            "rename":    editor.refusal("set_item_property", {"item_id": part, "property": "name", "value": "renamed"}),
            "hide":      editor.refusal("set_item_property", {"item_id": part, "property": "visible", "value": "false"}),
            "unseal":    editor.refusal("set_item_property", {"item_id": part, "property": "lock_edit", "value": "false"}),
            "flags":     editor.refusal("set_item_flags", {"scene_name": scene, "ids": [part], "flags": ["lock_edit"], "enabled": False}),
            "unlock":    editor.refusal("unlock_items", {"scene_name": scene, "ids": [part]}),
            "transform": editor.refusal("set_node_transform", {"scene_name": scene, "node_id": part, "translation": [1.0, 2.0, 3.0]})
        }
        editor.wait_idle()
        accepted = [name for name, refusal in refusals.items() if refusal is None]
        check(f"structure: {label} refuses delete, reparent, copy, rename, hide, unseal, flags, unlock and transform", accepted == [], f"accepted {accepted}")
    check("structure: assign_mesh_material on a chunk is refused",
          editor.refusal("assign_mesh_material", {"scene_name": scene, "mesh_id": chunk_id, "material_id": material}) is not None)
    check("structure: merge_static_subtree of the terrain, a chunk or the scene root holding it is refused",
          all(editor.refusal("merge_static_subtree", {"scene_name": scene, "node_id": node_id}) is not None for node_id in (terrain_id, chunk_id, chunk_root)))
    check("structure: reparent_item of another item under the terrain is refused",
          editor.refusal("reparent_item", {"scene_name": scene, "item_name": "Sun", "parent_id": terrain_id}) is not None)
    check("structure: clipboard_copy_nodes of the terrain is refused",
          editor.refusal("clipboard_copy_nodes", {"scene_name": scene, "node_ids": [terrain_id]}) is not None)
    editor.wait_idle()
    after = terrain_get(editor, scene)
    check("structure: after the refusals the terrain is unchanged",
          (after.get("hash") == first_hash) and (after.get("chunk_count") == 64) and (chunk_parent_ids(editor, scene, chunk_ids) == expected_parents)
          and ([c["name"] for c in after.get("chunks", [])] == [c["name"] for c in created["chunks"]]))

    # A group holding a terrain is not copied (a clone would silently leave the terrain out).
    editor.call("create_node", {"scene_name": scene, "name": "Terrain group"})
    editor.wait_idle()
    group = next(node["id"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if node["name"] == "Terrain group")
    editor.call("reparent_item", {"scene_name": scene, "item_id": terrain_id, "parent_id": group})
    editor.wait_idle()
    check("structure: clipboard_copy_nodes of a group holding the terrain is refused",
          editor.refusal("clipboard_copy_nodes", {"scene_name": scene, "node_ids": [group]}) is not None)
    editor.call("undo")
    editor.call("undo")
    editor.wait_idle()

    # Ctrl+X on the selected terrain is refused (nothing deleted, clipboard unchanged), so Ctrl+V pastes no terrain.
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()
    log_start = len(pav.read_log())
    editor.call("key_press", {"key": "x", "modifiers": ["ctrl"]})
    editor.wait_idle()
    editor.call("key_press", {"key": "v", "modifiers": ["ctrl"]})
    editor.wait_idle()
    log = pav.read_log()[log_start:]
    alive = terrain_get(editor, scene)
    copies = [node["name"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"] if node["name"].startswith(TERRAIN_NAME + " Copy")]
    check("structure: Cut of the terrain is refused, Paste pastes no terrain and the editor and terrain survive",
          ("Cut refused" in log) and (alive.get("hash") == first_hash) and (alive.get("chunk_count") == 64) and (copies == []),
          f"cut refused logged {'Cut refused' in log}, copies {copies}")
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()

    editor.call("delete_nodes", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()
    part_ids = chunk_ids + [chunk_root, material]
    present = {node["id"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    check("structure: delete_nodes of the terrain removes it with its parts",
          (terrain_id not in present) and not any(c in present for c in part_ids)
          and (editor.refusal("terrain_get", {"scene_name": scene, "terrain_name": TERRAIN_NAME}) is not None))
    stack = editor.call("get_undo_redo_stack").get("undo", [])
    check("structure: the delete is one undo entry with one remove", bool(stack) and (stack[-1]["description"].count("Item_remove") == 1),
          stack[-1]["description"][:300] if stack else "")
    editor.call("undo")
    editor.wait_idle()
    restored = terrain_get(editor, scene)
    check("structure: undo of the delete restores the terrain, its chunks under it and its hash",
          (restored.get("hash") == first_hash) and (restored.get("chunk_count") == 64)
          and (chunk_parent_ids(editor, scene, chunk_ids) == expected_parents), f"{restored.get('hash')}, {restored.get('chunk_count')} chunks")
    editor.call("redo")
    editor.wait_idle()
    present = {node["id"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]}
    check("structure: redo of the delete removes the terrain and its parts again", (terrain_id not in present) and not any(c in present for c in part_ids))
    editor.call("undo")
    editor.wait_idle()
    check("structure: undo again restores the same hash", terrain_get(editor, scene).get("hash") == first_hash)


# --- render -------------------------------------------------------------------------------------

def classify_terrain_pixel(r, g, b):
    """'grass', 'rock' (rock and snow) or None: the ramp's colors (grass 0.2 0.4 0.1, rock 0.4 0.38 0.35, snow 0.9)
    lit; dark and black pixels and blue sky are none."""
    if max(r, g, b) < 50:
        return None
    if (g >= r + 10) and (g >= b + 20):
        return "grass"
    if (abs(r - g) <= 16) and (r >= b - 4) and (r - b <= 30):
        return "rock"
    return None


def run_render(editor, scene, created, baseline_path):
    editor.call("set_graphics_preset", {"lod_enabled": True})
    editor.wait_idle()
    # The camera stands 4 m above the surface in the first chunk and looks across the terrain, down.
    eye_x, eye_z = TERRAIN_ORIGIN[0] + 40.0, TERRAIN_ORIGIN[2] + 40.0
    ground = height_at(editor, scene, eye_x, eye_z)["height"]
    eye    = [eye_x, ground + 4.0, eye_z]
    target = [eye_x + 120.0, ground - 40.0, eye_z + 120.0]
    chunk_ids = [chunk["id"] for chunk in created["chunks"]]
    path, reply = render(editor, scene, "terrain_low.png", eye, target, lod_nodes=chunk_ids)

    width, height, pixels = pav.decode_png(path)
    _, _, empty = pav.decode_png(baseline_path)
    covered = 0
    counts = {"grass": 0, "rock": 0, None: 0}
    for i in range(0, len(pixels), 4):
        if pixels[i:i + 3] != empty[i:i + 3]:
            covered += 1
            counts[classify_terrain_pixel(pixels[i], pixels[i + 1], pixels[i + 2])] += 1
    total = width * height
    lit = counts["grass"] + counts["rock"]
    check("render: the terrain covers most of the image (differs from the empty scene's image)", covered > 0.6 * total, f"{covered} / {total} pixels")
    check("render: most covered pixels are the ramp's colors lit, with grass and rock both present",
          (lit > 0.5 * max(covered, 1)) and (counts["grass"] > 0.02 * covered) and (counts["rock"] > 0.02 * covered),
          f"grass {counts['grass']}, rock {counts['rock']}, other {counts[None]} of {covered}")

    selection = reply.get("lod_selection", {})
    columns   = selection.get("columns", [])
    # The capture's own color column is the one at the camera; an open viewport of the scene adds its own.
    color_columns = sorted(
        (index for index, column in enumerate(columns) if column.get("purpose") == "color"),
        key=lambda index: sum((a - b) ** 2 for a, b in zip(columns[index].get("origin", [0.0, 0.0, 0.0]), eye))
    )
    levels_by_name = {}
    for entry in selection.get("entries", []):
        if entry.get("purpose") != "color" or not color_columns:
            continue
        level = entry.get("levels", [0])[color_columns[0]]
        name = entry.get("node_name", "")
        levels_by_name[name] = max(level, levels_by_name.get(name, 0))
    chunk_names = {tuple(chunk["chunk"]): chunk["name"] for chunk in created["chunks"]}
    near_level = levels_by_name.get(chunk_names[(0, 0)])
    far_level  = levels_by_name.get(chunk_names[(7, 7)])
    check("render: every chunk carries a five level chain", all(entry.get("level_count") == 5 for entry in selection.get("entries", [])) and len(levels_by_name) > 0,
          f"{len(levels_by_name)} chunks reported, level counts {sorted({entry.get('level_count') for entry in selection.get('entries', [])})}")
    check("render: the chunk under the camera draws level 0 and the far corner chunk a higher level",
          (near_level == 0) and (far_level is not None) and (far_level > 0), f"near {near_level}, far {far_level}, levels {sorted(set(levels_by_name.values()))}")

    # Hidden, the terrain and its chunks leave the image.
    editor.call("set_item_property", {"item_id": created["id"], "property": "visible", "value": "false"})
    editor.wait_idle()
    hidden_path, _ = render(editor, scene, "terrain_hidden.png", eye, target)
    _, _, hidden = pav.decode_png(hidden_path)
    differing = sum(1 for i in range(0, len(hidden), 4) if hidden[i:i + 3] != empty[i:i + 3])
    check("render: hiding the terrain hides its chunks (the image is the empty scene's)", differing < 0.01 * total, f"{differing} pixels differ")
    editor.call("set_item_property", {"item_id": created["id"], "property": "visible", "value": "true"})
    editor.wait_idle()

    # An overview from high above, for reading by eye: the ramp, the shadows, no holes between chunks.
    overview, _ = render(editor, scene, "terrain_overview.png", [0.0, 450.0, 380.0], [0.0, 0.0, 0.0])
    print(f"images: {path}, {overview}", flush=True)


# --- pick ---------------------------------------------------------------------------------------

def run_pick(editor, scene, created):
    chunk_ids = {chunk["id"] for chunk in created["chunks"]}
    for x, z in ((-200.25, -150.5), (0.3, 0.7), (190.0, 230.125)):
        expected = height_at(editor, scene, x, z)
        hit = editor.call("raycast", {"scene_name": scene, "origin": [x, 1000.0, z], "direction": [0.0, -1.0, 0.0], "max_distance": 5000.0})
        ok = hit.get("hit") and not expected.get("outside") and (hit.get("mesh_id") in chunk_ids) \
            and (abs(hit["position"][1] - expected["height"]) <= 1.0e-3)
        check(f"pick: a ray straight down at ({x}, {z}) hits a terrain chunk at the terrain_get_height height within 1 mm", ok,
              f"ray {hit.get('position')} on {hit.get('mesh_name')}, height {expected.get('height')}")
    outside = height_at(editor, scene, 300.0, 0.0)
    check("pick: terrain_get_height reports outside beyond the terrain", outside.get("outside") is True, str(outside))

    # A click on a chunk in the scene's viewport selects the terrain item.
    viewport = isolate_viewport(editor.call, scene_name=scene)
    camera_name = viewport.get("camera")
    half = math.radians(-90.0) * 0.5
    editor.call("set_node_transform", {"scene_name": scene, "node_name": camera_name, "translation": [12.0, 150.0, 7.0],
                                       "rotation_xyzw": [math.sin(half), 0.0, 0.0, math.cos(half)]})
    editor.call("edit_camera", {"scene_name": scene, "camera_name": camera_name, "z_far": 1000.0})
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()
    editor.call("mouse_click", {"x": viewport["x"] + viewport["width"] * 0.5, "y": viewport["y"] + viewport["height"] * 0.5})
    editor.wait_idle()
    selection = editor.call("get_selection")
    selected_ids = [item.get("id") for item in selection.get("items", selection.get("selection", []))]
    check("pick: a click on a chunk in the viewport selects the terrain item", selected_ids == [created["id"]], str(selection)[:300])


# --- regions ------------------------------------------------------------------------------------

def region_call(editor, tool, scene, region, **extra):
    arguments = {"scene_name": scene, "terrain_name": TERRAIN_NAME, "region": region}
    arguments.update(extra)
    reply = editor.call(tool, arguments)
    editor.wait_idle()
    return reply


def undo_depth(editor):
    return len(editor.call("get_undo_redo_stack").get("undo", []))


def ray_on_terrain(editor, scene, local_x, local_z):
    """(True, height) when a ray straight down at the local position hits a chunk of a terrain, else (False, None)."""
    x, z = TERRAIN_ORIGIN[0] + local_x, TERRAIN_ORIGIN[2] + local_z
    hit = editor.call("raycast", {"scene_name": scene, "origin": [x, 1000.0, z], "direction": [0.0, -1.0, 0.0], "max_distance": 5000.0})
    if hit.get("hit") and str(hit.get("mesh_name", "")).startswith("chunk "):
        return True, hit["position"][1]
    return False, None


def check_quads(editor, scene, label, points, present):
    """Each point's quad is drawn (present) or not: the ray and terrain_get_height agree with that."""
    details = []
    ok = True
    for local_x, local_z in points:
        on_chunk, ray_height = ray_on_terrain(editor, scene, local_x, local_z)
        height = height_at(editor, scene, TERRAIN_ORIGIN[0] + local_x, TERRAIN_ORIGIN[2] + local_z)
        if present:
            good = on_chunk and (height.get("outside") is False) and (abs(ray_height - height["height"]) <= 1.0e-3)
        else:
            good = (not on_chunk) and (height.get("outside") is True)
        ok = ok and good
        details.append(f"({local_x}, {local_z}): ray {'hit ' + format(ray_height, '.3f') if on_chunk else 'miss'}, outside {height.get('outside')}")
    check(f"regions: {label}", ok, "; ".join(details))


def check_kept_range(editor, scene, label):
    state = terrain_get(editor, scene)
    kept = state.get("kept_height_range")
    check(f"regions: {label}: the kept height range equals a full pass over the heights",
          (kept is not None) and (kept == [state.get("height_min"), state.get("height_max")]), f"kept {kept}, full {state.get('height_min')} .. {state.get('height_max')}")


# Local positions in the quad strip between region (1, 0) and region (2, 0), and of the corner quad of regions (1, 1) .. (2, 2).
SEAM_POINTS   = ((511.5, 100.25), (511.25, 3.5), (511.75, 250.5))
CORNER_POINTS = ((511.5, 511.5),)


def run_regions(editor, scene):
    noise_fill = TERRAIN_ARGS["fill"]
    before = terrain_get(editor, scene)
    hash0 = before.get("hash")
    check("regions: the terrain starts with 4 regions, 512 x 512 samples and 64 chunks",
          (before.get("region_count") == 4) and (before.get("sample_count") == 512 * 512) and (before.get("chunk_count") == 64), str(before.get("regions")))
    check_kept_range(editor, scene, "at the start")
    check_quads(editor, scene, "before the add the quads beyond the border are not drawn", SEAM_POINTS, False)

    added = region_call(editor, "terrain_add_region", scene, [2, 0], fill=noise_fill)
    hash1 = added.get("hash")
    check("regions: terrain_add_region beside the terrain raises the sample and chunk counts",
          (added.get("region_count") == 5) and (added.get("sample_count") == 512 * 512 + 256 * 256) and (added.get("chunk_count") == 80)
          and ([2, 0] in added.get("regions", [])) and (hash1 not in (None, hash0)),
          f"{added.get('region_count')} regions, {added.get('sample_count')} samples, {added.get('chunk_count')} chunks")
    check_quads(editor, scene, "after the add the quads across the border are drawn (the neighbour chunk was rebuilt)", SEAM_POINTS, True)
    check_kept_range(editor, scene, "after the add")

    # The heights at and across the border, for the comparison with a reference terrain below.
    probe_points = ((511.0, 0.0), (512.0, 17.0), (512.0, 255.0), (600.25, 100.75), (767.0, 255.0), (511.5, 128.5))
    added_heights = [height_at(editor, scene, TERRAIN_ORIGIN[0] + x, TERRAIN_ORIGIN[2] + z).get("height") for x, z in probe_points]

    # The control: a flat region far below the noise is a different surface, and the kept range follows it.
    flat = region_call(editor, "terrain_add_region", scene, [0, 2], fill={"kind": "flat", "height": -100.0})
    check("regions: a flat region at -100 m makes another hash and lowers the kept height range to -100",
          (flat.get("hash") not in (hash0, hash1)) and ((flat.get("kept_height_range") or [0.0])[0] == -100.0), str(flat.get("kept_height_range")))
    check_kept_range(editor, scene, "with the flat region")
    editor.call("undo")
    editor.wait_idle()
    check("regions: undo of the flat region gives the hash after the first add", terrain_get(editor, scene).get("hash") == hash1)
    check_kept_range(editor, scene, "after the undo of the flat region")

    # The corner quad of regions (1, 1), (2, 1), (1, 2), (2, 2) exists only while all four do.
    region_call(editor, "terrain_add_region", scene, [2, 1], fill=noise_fill)
    region_call(editor, "terrain_add_region", scene, [1, 2], fill=noise_fill)
    check_quads(editor, scene, "without the diagonal region the corner quad is not drawn", CORNER_POINTS, False)
    region_call(editor, "terrain_add_region", scene, [2, 2], fill=noise_fill)
    check_quads(editor, scene, "the diagonal region draws the corner quad", CORNER_POINTS, True)
    region_call(editor, "terrain_remove_region", scene, [2, 2])
    check_quads(editor, scene, "removing the diagonal region removes the corner quad", CORNER_POINTS, False)
    for _ in range(4):
        editor.call("undo")
        editor.wait_idle()
    check("regions: undo of the corner sequence gives the hash after the first add", terrain_get(editor, scene).get("hash") == hash1)

    removed = region_call(editor, "terrain_remove_region", scene, [2, 0])
    check("regions: terrain_remove_region restores the earlier hash and counts",
          (removed.get("hash") == hash0) and (removed.get("sample_count") == 512 * 512) and (removed.get("chunk_count") == 64)
          and ([c["chunk"] for c in removed.get("chunks", [])] == [c["chunk"] for c in before.get("chunks", [])]),
          f"{removed.get('hash')}, {removed.get('chunk_count')} chunks")
    check_quads(editor, scene, "after the remove the quads across the border are gone from the chunk meshes", SEAM_POINTS, False)
    check_kept_range(editor, scene, "after the remove")
    expected = (("undo of the remove", "undo", hash1, 80, True), ("undo of the add", "undo", hash0, 64, False),
                ("redo of the add", "redo", hash1, 80, True), ("redo of the remove", "redo", hash0, 64, False))
    for label, tool, expected_hash, expected_chunks, present in expected:
        editor.call(tool)
        editor.wait_idle()
        state = terrain_get(editor, scene)
        check(f"regions: {label} restores the hash and {expected_chunks} chunks",
              (state.get("hash") == expected_hash) and (state.get("chunk_count") == expected_chunks), f"{state.get('hash')}, {state.get('chunk_count')} chunks")
        check_quads(editor, scene, f"{label}: the border quads are {'drawn' if present else 'not drawn'}", SEAM_POINTS[:1], present)

    # Continuity, sharply: a reference terrain made at once with the same fill over the same region set has the same heights.
    reference_offset = 5000.0
    reference = editor.call("terrain_create", {
        "scene_name": scene, "name": "Reference Terrain", "position": [TERRAIN_ORIGIN[0] + reference_offset, 0.0, TERRAIN_ORIGIN[2]],
        "region_size": 256, "region_min": [0, 0], "region_count": [3, 2], "fill": noise_fill})
    editor.wait_idle()
    reference = editor.call("terrain_remove_region", {"scene_name": scene, "terrain_name": "Reference Terrain", "region": [2, 1]})
    editor.wait_idle()
    mismatches = []
    for (local_x, local_z), ours in zip(probe_points, added_heights):
        theirs = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": "Reference Terrain",
                                                    "x": TERRAIN_ORIGIN[0] + reference_offset + local_x, "z": TERRAIN_ORIGIN[2] + local_z}).get("height")
        if (ours is None) or (ours != theirs):
            mismatches.append(f"({local_x}, {local_z}): {ours} / {theirs}")
    check("regions: the added region equals the same region of a terrain made at once with the same fill (hash and heights at and across the border)",
          (reference.get("hash") == hash1) and (reference.get("regions") == added.get("regions")) and not mismatches,
          f"hash {reference.get('hash')} / {hash1}; {'; '.join(mismatches)}")
    editor.call("delete_nodes", {"scene_name": scene, "ids": [reference["id"]]})
    editor.wait_idle()

    for label, tool, arguments in (
        ("an allocated region",              "terrain_add_region",    {"region": [0, 0]}),
        ("an out-of-range coordinate",       "terrain_add_region",    {"region": [1 << 21, 0]}),
        ("an octave count of 0",             "terrain_add_region",    {"region": [3, 0], "fill": {"kind": "noise", "octave_count": 0}}),
        ("a fill kind that is not a string", "terrain_add_region",    {"region": [3, 0], "fill": {"kind": 3}}),
        ("an unknown argument",              "terrain_add_region",    {"region": [3, 0], "bogus": 1}),
        ("a terrain_name that is not a string", "terrain_add_region", {"region": [3, 0], "terrain_name": 5}),
        ("a negative terrain_id",            "terrain_remove_region", {"region": [0, 0], "terrain_id": -1, "terrain_name": None}),
        ("a scene_name that is not a string", "terrain_remove_region", {"region": [0, 0], "scene_name": 7}),
        ("an unallocated region",            "terrain_remove_region", {"region": [5, 5]})
    ):
        merged = dict({"scene_name": scene, "terrain_name": TERRAIN_NAME}, **arguments)
        merged = {key: value for key, value in merged.items() if value is not None}
        refusal = editor.refusal(tool, merged)
        check(f"regions: {tool} refuses {label} with a reply of its own", (refusal is not None) and ("threw" not in refusal), str(refusal)[:200])
    for label, arguments in (("a name that is not a string", {"name": 5}), ("a fill kind that is not a string", {"name": "bad", "fill": {"kind": []}})):
        refusal = editor.refusal("terrain_create", dict({"scene_name": scene}, **arguments))
        check(f"regions: terrain_create refuses {label} with a reply of its own", (refusal is not None) and ("threw" not in refusal), str(refusal)[:200])
    single = editor.call("terrain_create", {"scene_name": scene, "name": "Single Region", "region_size": 64, "position": [0.0, -500.0, 0.0]})
    editor.wait_idle()
    last = editor.refusal("terrain_remove_region", {"scene_name": scene, "terrain_name": "Single Region", "region": [0, 0]})
    check("regions: terrain_remove_region refuses the last region of a terrain", (last is not None) and ("last region" in last), str(last))
    editor.call("delete_nodes", {"scene_name": scene, "ids": [single["id"]]})
    editor.wait_idle()
    check("regions: the terrain is unchanged after the refusals", terrain_get(editor, scene).get("hash") == hash0)

    run_regions_ui(editor, scene, hash0)


def region_cells(editor, window):
    """The region grid cells the window submitted in the recorded frame, by coordinate."""
    items = editor.call("get_imgui_items", {"window": window, "limit": 5000, "visible_only": False, "label_contains": "region "}).get("items", [])
    cells = {}
    for item in items:
        match = re.search(r"region (-?\d+) (-?\d+)$", item.get("display_label", ""))
        if match:
            cells[(int(match.group(1)), int(match.group(2)))] = item
    return cells


def click_cell(editor, window, region):
    cell = region_cells(editor, window).get(region)
    if cell is None:
        return False
    editor.call("imgui_click", {"window": window, "label": cell["display_label"]})
    editor.wait_idle()
    return True


def item_by_label(editor, window, label):
    items = editor.call("get_imgui_items", {"window": window, "limit": 3000, "visible_only": False, "label_contains": label}).get("items", [])
    return next((item for item in items if (item.get("label") == label) or (item.get("display_label") == label) or item.get("display_label", "").startswith(label + ".")), None)


def run_regions_ui(editor, scene, hash0):
    terrain_id = terrain_get(editor, scene)["id"]
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()

    # The Create window's Terrain entry: its form with the defaults makes a 1 x 1 region terrain under the scene root.
    editor.call("set_window_visibility", {"title": "Create", "visible": True, "focus": True})
    editor.wait_idle()
    editor.call("imgui_click", {"window": "Create", "label": "Terrain"})
    editor.wait_idle()
    editor.call("imgui_click", {"window": "Create", "label": "Create Terrain"})
    editor.wait_idle()
    made = editor.call("terrain_get", {"scene_name": scene, "terrain_name": "Terrain"}) if editor.refusal(
        "terrain_get", {"scene_name": scene, "terrain_name": "Terrain"}) is None else {}
    check("regions: the Create window's Terrain form makes a terrain with the defaults (1 region of 256, 16 chunks, flat)",
          (made.get("region_count") == 1) and (made.get("region_size") == 256) and (made.get("sample_spacing") == 1.0)
          and (made.get("chunk_count") == 16) and (made.get("height_min") == 0.0) and (made.get("height_max") == 0.0), str(made)[:300])
    if made:
        editor.call("undo")
        editor.wait_idle()
    editor.call("set_window_visibility", {"title": "Create", "visible": False})
    editor.wait_idle()

    properties = "Properties"
    editor.call("set_window_visibility", {"title": properties, "visible": True, "focus": True})
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()
    headers = [i for i in editor.call("get_imgui_items", {"window": properties, "limit": 3000, "visible_only": False, "label_contains": "Terrain"}).get("items", [])
               if (i.get("display_label") == "Terrain") and i.get("status", {}).get("openable")]
    if headers and not headers[-1].get("status", {}).get("opened"):
        editor.call("imgui_scroll_to_item", {"window": properties, "id": headers[-1]["id"]})
        editor.call("imgui_click", {"window": properties, "id": headers[-1]["id"]})
        editor.wait_idle()
    cells = region_cells(editor, properties)
    if (0, 0) in cells:
        editor.call("imgui_scroll_to_item", {"window": properties, "label": cells[(0, 0)]["display_label"], "align": "center"})
        editor.wait_idle()
    image_path = os.path.join(OUTPUT_DIR, "terrain_properties.png")
    editor.call("capture_screenshot", {"path": image_path})
    print(f"image: {image_path}", flush=True)
    # The read-only rows draw text, which the item recorder does not list; the screenshot shows them.
    rows = [label for label in ("Snow Height", "New Region Fill") if item_by_label(editor, properties, label) is not None]
    cells = region_cells(editor, properties)
    colored = False
    if ((1, 1) in cells) and os.path.isfile(image_path):
        width, _, pixels = pav.decode_png(image_path)
        x, y = int(cells[(1, 1)]["center_x"]), int(cells[(1, 1)]["center_y"])
        offset = (y * width + x) * 4
        r, g, b = pixels[offset], pixels[offset + 1], pixels[offset + 2]
        colored = (g > r + 20) and (g > b + 20) and (g > 60)
    ring = {(i, j) for i in range(-1, 3) for j in range(-1, 3)}
    check("regions: the Properties window shows the Terrain group's rows and the region grid (4 regions and their ring), the allocated cells in their color",
          (len(rows) == 2) and (set(cells) == ring) and colored, f"rows {rows}, cells {sorted(cells)}, colored {colored}")

    # A far region: the grid draws the visible cells of its compressed layout only, and both groups stay reachable.
    region_call(editor, "terrain_add_region", scene, [3000, 300], fill={"kind": "flat", "height": 0.0})
    editor.wait_frames(2)
    far_cells = region_cells(editor, properties)
    check("regions: with a region 3000 regions away the grid submits a few dozen cells, the far region and the near ones among them",
          (len(far_cells) <= 64) and ((3000, 300) in far_cells) and ((1, 1) in far_cells), f"{len(far_cells)} cells")
    editor.call("undo")
    editor.wait_idle()

    depth = undo_depth(editor)
    click_cell(editor, properties, (2, 0))
    state = terrain_get(editor, scene)
    check("regions: a click on the + cell of region (2, 0) adds it with the section's fill (flat 0) as one undo entry",
          ([2, 0] in state.get("regions", [])) and (state.get("chunk_count") == 80) and (undo_depth(editor) == depth + 1), str(state.get("regions")))
    click_cell(editor, properties, (2, 0))
    check("regions: one click on an allocated cell only arms its removal", [2, 0] in terrain_get(editor, scene).get("regions", []))
    click_cell(editor, properties, (2, 0))
    state = terrain_get(editor, scene)
    check("regions: a second click on the cell removes the region and restores the hash",
          ([2, 0] not in state.get("regions", [])) and (state.get("hash") == hash0) and (undo_depth(editor) == depth + 2), str(state.get("regions")))

    # An armed removal is dropped by a selection change and by a change of the region set.
    click_cell(editor, properties, (1, 1))
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()
    click_cell(editor, properties, (1, 1))
    check("regions: a selection change disarms: after it one click on the armed cell removes nothing",
          [1, 1] in terrain_get(editor, scene).get("regions", []))
    region_call(editor, "terrain_add_region", scene, [3, 0], fill={"kind": "flat", "height": 0.0})
    click_cell(editor, properties, (1, 1))
    check("regions: a region set change disarms: after an MCP add one click on the armed cell removes nothing",
          [1, 1] in terrain_get(editor, scene).get("regions", []))
    editor.call("undo")
    editor.wait_idle()
    check("regions: undo of the MCP add restores the hash", terrain_get(editor, scene).get("hash") == hash0)
    editor.call("select_items", {"scene_name": scene, "ids": [terrain_id]})
    editor.wait_idle()

    depth = undo_depth(editor)
    snow = item_by_label(editor, properties, "Snow Height")
    if snow is not None:
        editor.call("imgui_scroll_to_item", {"window": properties, "id": snow["id"]})
        rect = editor.call("get_imgui_item_rect", {"window": properties, "id": snow["id"]})
        x, y = rect["center_x"], rect["center_y"]
        editor.call("mouse_drag", {"from": [x, y], "to": [x - 40.0, y], "frames": 10})
        editor.wait_idle()
    after = terrain_get(editor, scene)
    check("regions: a drag of Snow Height records one entry and lowers the snow height, the heights unchanged",
          (after.get("snow_height", 120.0) < 120.0) and (after.get("hash") == hash0) and (undo_depth(editor) == depth + 1), f"snow {after.get('snow_height')}")
    editor.call("undo")
    editor.wait_idle()
    check("regions: undo of the snow height edit gives 120 m back", terrain_get(editor, scene).get("snow_height") == 120.0)


def check_close_released(editor, scene):
    """Closing a terrain's scene releases every item of it, the terrain's parts and the undo history's included."""
    log_start = len(pav.read_log())
    editor.close(scene)
    pattern = re.compile(r"scene-close (check: all \d+ tracked items of closed scene '" + re.escape(scene) + r"' released.*|leak: .*)")
    found = None
    for _ in range(240):
        match = pattern.search(pav.read_log()[log_start:])
        if match:
            found = match.group(0)
            break
        editor.wait_frames(5)
    check("create: closing a terrain's scene releases all its items", (found is not None) and found.startswith("scene-close check: all"), str(found))


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--only-create", action="store_true", help="run only the create group")
    parser.add_argument("--only-render", action="store_true", help="run only the render group")
    parser.add_argument("--only-pick",   action="store_true", help="run only the pick group")
    parser.add_argument("--only-regions", action="store_true", help="run only the regions group")
    parser.add_argument("--keep", action="store_true", help="keep the work directory with the rendered images")
    args = parser.parse_args()
    run_all = not (args.only_create or args.only_render or args.only_pick or args.only_regions)

    start = time.monotonic()
    global OUTPUT_DIR
    OUTPUT_DIR = os.path.realpath(tempfile.mkdtemp(prefix="terrain_verify_"))
    print(f"work directory {OUTPUT_DIR}", flush=True)
    editor = None
    try:
        editor = Editor(args.editor)
        scene = create_scene(editor)
        add_sun(editor, scene)
        baseline_path = None
        created = create_terrain(editor, scene)
        if run_all or args.only_render:
            # The baseline is the same camera with the terrain undone.
            eye_x, eye_z = TERRAIN_ORIGIN[0] + 40.0, TERRAIN_ORIGIN[2] + 40.0
            ground = height_at(editor, scene, eye_x, eye_z)["height"]
            editor.call("undo")
            editor.wait_idle()
            baseline_path, _ = render(editor, scene, "empty.png", [eye_x, ground + 4.0, eye_z], [eye_x + 120.0, ground - 40.0, eye_z + 120.0])
            editor.call("redo")
            editor.wait_idle()
        if run_all or args.only_create:
            log_start = len(pav.read_log())
            run_create(editor, scene, created)
            warnings = [line for line in pav.read_log()[log_start:].splitlines() if ("] [W] [" in line) or ("] [E] [" in line)]
            check("create: the group logs no warning or error", warnings == [], "; ".join(warnings[:3])[:400])
        if run_all or args.only_render:
            run_render(editor, scene, created, baseline_path)
        if run_all or args.only_pick:
            run_pick(editor, scene, created)
        if run_all or args.only_regions:
            log_start = len(pav.read_log())
            run_regions(editor, scene)
            warnings = [line for line in pav.read_log()[log_start:].splitlines() if ("] [W] [" in line) or ("] [E] [" in line)]
            check("regions: the group logs no warning or error", warnings == [], "; ".join(warnings[:3])[:400])
    except Exception as error:  # noqa: BLE001 - a failed step is a failed check
        check("run completed without an error", False, f"{type(error).__name__}: {error}")
    finally:
        for launched in pav.LAUNCHED:
            launched.stop()
        if args.keep:
            print(f"kept {OUTPUT_DIR}")
        else:
            shutil.rmtree(OUTPUT_DIR, ignore_errors=True)
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed, {len(failed)} failed in {time.monotonic() - start:.0f} s")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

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
- sculpt: on a flat terrain one raise dab raises the centre sample by strength times the time step and leaves a
  sample outside the radius unchanged, a lower dab mirrors it; smooth lowers the peak of a raised bump; flatten brings
  the samples of a noise area to the height under the first point; raycast after a stroke meets the new surface; a
  stroke across a chunk border leaves the shared samples at one height in terrain_get_height and in rays on both
  chunks; terrain_stroke refuses invalid arguments (types included) and changes nothing; a stroke beside the terrain
  records nothing; the Terrain tool: set_active_tool terrain, a held left drag over the terrain changes the heights
  while held (terrain_get answers during the live edit, terrain_stroke is refused), the release records one undo
  entry, Escape during a drag restores the heights and records nothing, a capture_screenshot with the tool active
  shows the brush circle in the brush color; the group logs no warning or error;
- undo: one undo after a stroke of many dabs restores the hash from before it, redo the hash after it, each stroke is
  one undo entry; the group logs no warning or error;
- (in create) closing the scene of the second terrain logs that all its tracked items were released.

Usage: python3 scripts/terrain_verify.py [--editor <binary>] [--only-create] [--only-render] [--only-pick] [--only-regions]
       [--only-sculpt] [--only-undo] [--keep]
(default editor: build_ninja_linux_vulkan_headless/bin/editor)
"""

import argparse
import json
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


# --- sculpt -------------------------------------------------------------------------------------

# A flat terrain of 2 x 2 regions of 64 samples at 1 m: chunk and region borders at local x = 64 and z = 64.
SCULPT_NAME   = "Sculpt Terrain"
SCULPT_ORIGIN = [1000.0, 0.0, 0.0]
SCULPT_ARGS   = {"name": SCULPT_NAME, "position": SCULPT_ORIGIN, "sample_spacing": 1.0, "region_size": 64, "region_min": [0, 0],
                 "region_count": [2, 2], "fill": {"kind": "flat", "height": 0.0}}


def ensure_sculpt_terrain(editor, scene):
    if editor.refusal("terrain_get", {"scene_name": scene, "terrain_name": SCULPT_NAME}) is not None:
        editor.call("terrain_create", dict(SCULPT_ARGS, scene_name=scene))
        editor.wait_idle()
    return editor.call("terrain_get", {"scene_name": scene, "terrain_name": SCULPT_NAME})


def sculpt_world(local_x, local_z):
    return [SCULPT_ORIGIN[0] + local_x, SCULPT_ORIGIN[2] + local_z]


def named_height(editor, scene, name, x, z):
    reply = editor.call("terrain_get_height", {"scene_name": scene, "terrain_name": name, "x": x, "z": z})
    return None if reply.get("outside") else reply["height"]


def sculpt_height(editor, scene, local_x, local_z):
    x, z = sculpt_world(local_x, local_z)
    return named_height(editor, scene, SCULPT_NAME, x, z)


def stroke(editor, scene, name, operation, points, **extra):
    arguments = {"scene_name": scene, "terrain_name": name, "operation": operation, "points": points}
    arguments.update(extra)
    reply = editor.call("terrain_stroke", arguments)
    editor.wait_idle()
    return reply


def ray_down(editor, scene, x, z):
    hit = editor.call("raycast", {"scene_name": scene, "origin": [x, 1000.0, z], "direction": [0.0, -1.0, 0.0], "max_distance": 5000.0})
    if hit.get("hit") and str(hit.get("mesh_name", "")).startswith("chunk "):
        return hit
    return None


def undo_entries(editor):
    return editor.call("get_undo_redo_stack").get("undo", [])


def run_sculpt(editor, scene):
    created = ensure_sculpt_terrain(editor, scene)
    check("sculpt: the flat sculpt terrain has 128 x 128 samples at height 0 and 4 chunks",
          (created.get("sample_count") == 128 * 128) and (created.get("height_min") == 0.0) and (created.get("height_max") == 0.0)
          and (created.get("chunk_count") == 4), f"{created.get('sample_count')} samples, {created.get('chunk_count')} chunks")
    one_dab = {"radius": 5.0, "strength": 2.0, "falloff": 1.0, "time_step": 0.5}  # centre weight 1: 2 m/s * 0.5 s = 1 m

    depth = len(undo_entries(editor))
    raised = stroke(editor, scene, SCULPT_NAME, "raise", [sculpt_world(32.0, 32.0)], **one_dab)
    centre, near_centre, outside = sculpt_height(editor, scene, 32.0, 32.0), sculpt_height(editor, scene, 34.0, 32.0), sculpt_height(editor, scene, 40.0, 32.0)
    check("sculpt: a raise stroke of one dab raises the centre by strength times the time step (1 m), a sample 2 m out less, "
          "and leaves a sample outside the radius at 0",
          raised.get("recorded") and (raised.get("dab_count") == 1) and (abs(centre - 1.0) <= 1.0e-5) and (0.0 < near_centre < 1.0) and (outside == 0.0)
          and (len(undo_entries(editor)) == depth + 1),
          f"centre {centre}, 2 m out {near_centre}, outside {outside}, recorded {raised.get('recorded')}")
    lowered = stroke(editor, scene, SCULPT_NAME, "lower", [sculpt_world(96.0, 32.0)], **one_dab)
    centre_low, near_low, outside_low = sculpt_height(editor, scene, 96.0, 32.0), sculpt_height(editor, scene, 98.0, 32.0), sculpt_height(editor, scene, 104.0, 32.0)
    check("sculpt: a lower stroke of one dab mirrors it (-1 m at the centre, the same share 2 m out, 0 outside)",
          lowered.get("recorded") and (abs(centre_low + 1.0) <= 1.0e-5) and (abs(near_low + near_centre) <= 1.0e-5) and (outside_low == 0.0),
          f"centre {centre_low}, 2 m out {near_low}, outside {outside_low}")

    x, z = sculpt_world(32.0, 32.0)
    hit = ray_down(editor, scene, x, z)
    check("sculpt: raycast after the stroke meets the raised surface (1 m) on a chunk of the terrain",
          (hit is not None) and (abs(hit["position"][1] - 1.0) <= 1.0e-3), str(hit)[:200])

    smoothed = stroke(editor, scene, SCULPT_NAME, "smooth", [sculpt_world(32.0, 32.0)], radius=5.0, strength=30.0, falloff=0.5, time_step=1.0 / 60.0)
    peak = sculpt_height(editor, scene, 32.0, 32.0)
    check("sculpt: smooth lowers the peak of the raised bump", smoothed.get("recorded") and (peak < centre - 1.0e-3) and (peak > 0.0), f"peak {centre} -> {peak}")

    # Flatten on the noise terrain: every sample within the hard-edged radius goes to the height under the first point.
    first = [TERRAIN_ORIGIN[0] + 100.0, TERRAIN_ORIGIN[2] + 100.0]
    reference = height_at(editor, scene, first[0], first[1])["height"]
    probes = [(dx, dz) for dx in range(-2, 3) for dz in range(-2, 3)]
    far_probe = (first[0] + 8.0, first[1])
    before = [height_at(editor, scene, first[0] + dx, first[1] + dz)["height"] for dx, dz in probes]
    far_before = height_at(editor, scene, far_probe[0], far_probe[1])["height"]
    flattened = stroke(editor, scene, TERRAIN_NAME, "flatten", [first, [first[0] + 2.0, first[1]]], radius=4.0, strength=100.0, falloff=0.0, time_step=0.1)
    after = [height_at(editor, scene, first[0] + dx, first[1] + dz)["height"] for dx, dz in probes]
    far_after = height_at(editor, scene, far_probe[0], far_probe[1])["height"]
    check("sculpt: flatten brings a noise area to the reference height (the height under the first point) and leaves a sample outside unchanged",
          flattened.get("recorded") and (max(before) - min(before) > 0.01) and all(abs(h - reference) <= 1.0e-4 for h in after) and (far_after == far_before),
          f"reference {reference}, before {min(before):.3f} .. {max(before):.3f}, after {min(after):.4f} .. {max(after):.4f}, outside {far_before} -> {far_after}")
    editor.call("undo")
    editor.wait_idle()

    # A stroke across the chunk border at local x = 64: both chunks are rebuilt and draw the shared samples at one height.
    border = stroke(editor, scene, SCULPT_NAME, "raise", [sculpt_world(64.0, 32.0)], radius=6.0, strength=2.0, falloff=1.0, time_step=0.5)
    shared = sculpt_height(editor, scene, 64.0, 32.0)
    left, right = ray_down(editor, scene, *sculpt_world(64.0 - 1.0e-3, 32.0)), ray_down(editor, scene, *sculpt_world(64.0 + 1.0e-3, 32.0))
    off_left, off_right = ray_down(editor, scene, *sculpt_world(63.5, 32.25)), ray_down(editor, scene, *sculpt_world(64.5, 32.25))
    expected_left, expected_right = sculpt_height(editor, scene, 63.5, 32.25), sculpt_height(editor, scene, 64.5, 32.25)
    check("sculpt: a stroke across a chunk border leaves the shared sample at one height in terrain_get_height and in rays on both chunks",
          border.get("recorded") and (abs(shared - 1.0) <= 1.0e-5) and (left is not None) and (right is not None)
          and (left.get("mesh_name") != right.get("mesh_name")) and (abs(left["position"][1] - shared) <= 1.0e-3) and (abs(right["position"][1] - shared) <= 1.0e-3)
          and (off_left is not None) and (off_right is not None) and (abs(off_left["position"][1] - expected_left) <= 1.0e-3)
          and (abs(off_right["position"][1] - expected_right) <= 1.0e-3) and (expected_left > 0.1) and (expected_right > 0.1),
          f"shared {shared}, rays {left and left['mesh_name']} {left and left['position'][1]} / {right and right['mesh_name']} {right and right['position'][1]}, "
          f"off-border {off_left and off_left['position'][1]} / {expected_left}, {off_right and off_right['position'][1]} / {expected_right}")

    # A stroke that changes no sample records nothing.
    depth = len(undo_entries(editor))
    beside = stroke(editor, scene, SCULPT_NAME, "raise", [[SCULPT_ORIGIN[0] - 500.0, 0.0]], **one_dab)
    check("sculpt: a stroke beside the terrain changes no sample and records nothing",
          (beside.get("recorded") is False) and (len(undo_entries(editor)) == depth), f"recorded {beside.get('recorded')}")

    fine = editor.call("terrain_create", {"scene_name": scene, "name": "Fine Terrain", "position": [0.0, -800.0, 3000.0], "sample_spacing": 0.25, "region_size": 64})
    editor.wait_idle()
    hash_before = terrain_get_named(editor, scene, SCULPT_NAME).get("hash")
    good = {"operation": "raise", "radius": 5.0, "points": [sculpt_world(20.0, 20.0)]}
    for label, arguments in (
        ("an empty point list",                 {"points": []}),
        ("4097 points",                         {"points": [sculpt_world(20.0, 20.0)] * 4097}),
        ("a radius below 0.5 m",                {"radius": 0.2}),
        ("a radius above 200 m",                {"radius": 250.0}),
        ("an unknown operation",                {"operation": "dig"}),
        ("an operation that is not a string",   {"operation": 5}),
        ("a point that is not an array",        {"points": [5.0]}),
        ("a point of three numbers",            {"points": [[1.0, 2.0, 3.0]]}),
        ("a point with a string",               {"points": [["a", 2.0]]}),
        ("a strength that is not a number",     {"strength": "x"}),
        ("a falloff of 2",                      {"falloff": 2.0}),
        ("a time step of 0",                    {"time_step": 0.0}),
        ("an unknown argument",                 {"bogus": 1}),
        ("points that is not an array",         {"points": "here"}),
        ("a flatten whose first point has no quad", {"operation": "flatten", "points": [[SCULPT_ORIGIN[0] - 500.0, 0.0]]}),
        ("no radius",                           {"radius": None}),
        ("a radius above 256 sample spacings (64 m at 0.25 m)", {"terrain_name": "Fine Terrain", "radius": 100.0, "points": [[1.0, 3001.0]]})
    ):
        merged = dict({"scene_name": scene, "terrain_name": SCULPT_NAME}, **good)
        merged.update(arguments)
        merged = {key: value for key, value in merged.items() if value is not None}
        refusal = editor.refusal("terrain_stroke", merged)
        check(f"sculpt: terrain_stroke refuses {label} with a reply of its own", (refusal is not None) and ("threw" not in refusal), str(refusal)[:200])
    editor.wait_idle()
    check("sculpt: the terrain is unchanged after the refusals", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == hash_before)
    editor.call("delete_nodes", {"scene_name": scene, "ids": [fine["id"]]})
    editor.wait_idle()

    run_tool(editor, scene)
    run_edge_lines(editor, scene)


def terrain_get_named(editor, scene, name):
    return editor.call("terrain_get", {"scene_name": scene, "terrain_name": name})


def color_bytes(color):
    """The 8-bit sRGB form of a linear color the overlay lines draw with."""
    def encode(c):
        c = min(max(c, 0.0), 1.0)
        return 255.0 * ((12.92 * c) if (c <= 0.0031308) else (1.055 * (c ** (1.0 / 2.4)) - 0.055))
    return [encode(c) for c in color[:3]]


def brush_pixels(path, viewport, color):
    """The pixels of the viewport within a small distance of the brush color (read from terrain_get_tool_settings)."""
    target = color_bytes(color)
    width, height, pixels = pav.decode_png(path)
    count = 0
    for y in range(max(0, int(viewport["y"])), min(height, int(viewport["y"] + viewport["height"]))):
        for x in range(max(0, int(viewport["x"])), min(width, int(viewport["x"] + viewport["width"]))):
            offset = (y * width + x) * 4
            if all(abs(pixels[offset + i] - target[i]) <= 24.0 for i in range(3)):
                count += 1
    return count


def tool_state(editor):
    return editor.call("terrain_get_tool_settings")


def wait_tool(editor, predicate, frames=120):
    """The tool's state once the predicate holds (read each frame), else the last state read."""
    state = tool_state(editor)
    for _ in range(frames):
        if predicate(state):
            return state
        editor.wait_frames(1)
        state = tool_state(editor)
    return state


TOOL_SETTINGS = {"operation": "raise", "radius": 10.0, "strength": 5.0, "falloff": 0.5}


def run_tool(editor, scene):
    """The Terrain tool through the input drivers (the path of the level tools verify script): hover, Shift + wheel, a
    held left drag, the release, Escape, the brush-centre rule; its values set through terrain_set_tool_settings, so the
    run does not depend on the editor settings file."""
    viewport = isolate_viewport(editor.call, scene_name=scene)
    title, camera_name = viewport.get("title"), viewport.get("camera")
    half = math.radians(-90.0) * 0.5
    down = [math.sin(half), 0.0, 0.0, math.cos(half)]

    def look(translation, rotation):
        editor.call("set_node_transform", {"scene_name": scene, "node_name": camera_name, "translation": translation, "rotation_xyzw": rotation})
        editor.call("edit_camera", {"scene_name": scene, "camera_name": camera_name, "z_far": 1000.0})
        editor.wait_idle()
        return next(v for v in editor.call("get_viewports")["viewports"] if v.get("title") == title)

    x0, z0 = -100.0, -120.0
    viewport = look([x0, 150.0, z0], down)
    cx, cy = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
    editor.call("select_items", {"scene_name": scene, "ids": []})
    editor.wait_idle()

    def hover_centre():
        editor.call("mouse_wheel", {"x": cx, "y": cy, "dy": 0.0})

    saved = tool_state(editor)
    reply = editor.call("set_active_tool", {"tool": "terrain"})
    check("tool: set_active_tool terrain makes the Terrain tool active",
          (reply.get("active_tool") == "terrain") and (editor.call("get_input_state").get("active_tool") == "terrain") and tool_state(editor).get("tool_active"),
          f"{reply.get('active_tool')}")
    try:
        written = editor.call("terrain_set_tool_settings", TOOL_SETTINGS)
        refusals = {label: editor.refusal("terrain_set_tool_settings", arguments) for label, arguments in (
            ("radius 300", {"radius": 300.0}), ("operation dig", {"operation": "dig"}), ("strength as text", {"strength": "x"}),
            ("an unknown argument", {"size": 3.0}), ("falloff -1 with a valid radius", {"radius": 12.0, "falloff": -1.0}))}
        check("tool: terrain_set_tool_settings writes the values and refuses invalid ones with nothing changed",
              all(written.get(key) == value for key, value in TOOL_SETTINGS.items()) and all(refusals.values()) and (tool_state(editor).get("radius") == 10.0),
              json.dumps({k: (v or "")[:80] for k, v in refusals.items()}))

        hover_centre()
        state = wait_tool(editor, lambda r: r.get("brush") is not None)
        brush = state.get("brush") or {}
        centre = brush.get("center", [0.0, 0.0, 0.0])
        ground = height_at(editor, scene, centre[0], centre[2]).get("height")
        check("tool: the brush is the point under the pointer at the terrain's height, its circle drawn at the radius",
              (brush.get("terrain_id") == terrain_get(editor, scene).get("id")) and (abs(centre[0] - x0) < 0.5) and (abs(centre[2] - z0) < 0.5)
              and (ground is not None) and (abs(centre[1] - ground) <= 1.0e-3) and (abs(brush.get("circle_radius", 0.0) - 10.0) <= 1.0e-3),
              json.dumps(brush))

        editor.call("mouse_wheel", {"x": cx, "y": cy, "dy": 1.0, "modifiers": ["shift"]})
        state = wait_tool(editor, lambda r: abs(r.get("radius", 0.0) - 10.0) > 1.0e-3)
        brush = state.get("brush") or {}
        check("tool: Shift + wheel up scales the radius by 1.1 and the brush circle follows",
              (abs(state.get("radius", 0.0) - 11.0) <= 1.0e-4) and (abs(brush.get("radius", 0.0) - 11.0) <= 1.0e-4)
              and (abs(brush.get("circle_radius", 0.0) - 11.0) <= 1.0e-3), f"radius {state.get('radius')}, brush {json.dumps(brush)}")
        editor.call("mouse_wheel", {"x": cx, "y": cy, "dy": -1.0, "modifiers": ["shift"]})
        state = wait_tool(editor, lambda r: abs(r.get("radius", 0.0) - 11.0) > 1.0e-3)
        check("tool: Shift + wheel down gives the radius back", abs(state.get("radius", 0.0) - 10.0) <= 1.0e-4, str(state.get("radius")))

        brush_path = os.path.join(OUTPUT_DIR, "terrain_brush.png")
        editor.call("capture_screenshot", {"path": brush_path})
        print(f"image: {brush_path}", flush=True)
        editor.call("set_active_tool", {"tool": None})
        hover_centre()
        wait_tool(editor, lambda r: r.get("brush") is None)
        plain_path = os.path.join(OUTPUT_DIR, "terrain_no_brush.png")
        editor.call("capture_screenshot", {"path": plain_path})
        color = state.get("brush_color", [1.0, 1.0, 1.0, 1.0])
        with_brush, without_brush = brush_pixels(brush_path, viewport, color), brush_pixels(plain_path, viewport, color)
        check("tool: a capture_screenshot with the tool active shows the brush circles in the brush color, which the image without the tool lacks",
              (with_brush > 200) and (with_brush > 4 * without_brush), f"{with_brush} pixels of {[round(c, 2) for c in color]} with the tool, {without_brush} without")
        editor.call("set_active_tool", {"tool": "terrain"})
        hover_centre()
        wait_tool(editor, lambda r: r.get("brush") is not None)

        hash0 = terrain_get(editor, scene).get("hash")
        h0 = height_at(editor, scene, x0, z0)["height"]
        depth = len(undo_entries(editor))
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 30.0, cy], "frames": 20, "hold": True})
        held = terrain_get(editor, scene).get("hash")
        held_state = editor.call("get_input_state")
        held_depth = len(undo_entries(editor))
        blocked = editor.refusal("terrain_stroke", {"scene_name": scene, "terrain_name": TERRAIN_NAME, "operation": "raise", "radius": 5.0, "points": [[x0, z0]]})
        check("tool: during a held left drag the heights have changed already, nothing is recorded yet and terrain_stroke is refused",
              (held != hash0) and (held_depth == depth) and (held_state.get("active_mouse_command") == "Terrain_tool.stroke") and tool_state(editor).get("stroke_open")
              and (blocked is not None) and ("terrain stroke is in progress" in blocked),
              f"hash changed {held != hash0}, depth {held_depth} / {depth}, command {held_state.get('active_mouse_command')}, refusal {str(blocked)[:120]}")
        editor.call("mouse_release", {})
        editor.wait_idle()
        after = terrain_get(editor, scene).get("hash")
        entries = undo_entries(editor)
        h1 = height_at(editor, scene, x0, z0)["height"]
        check("tool: the release records one undo entry, a raise stroke, and the height under the pointer rose",
              (len(entries) == depth + 1) and ("Terrain stroke raise" in entries[-1].get("description", "")) and (after != hash0) and (h1 > h0 + 0.1),
              f"depth {len(entries)} / {depth + 1}, last {entries[-1].get('description', '')[:120] if entries else None}, height {h0} -> {h1}")

        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx - 20.0, cy], "frames": 10, "hold": True})
        changed = terrain_get(editor, scene).get("hash")
        editor.call("key_press", {"key": "escape"})
        editor.call("mouse_release", {})
        editor.wait_idle()
        check("tool: Escape during a drag writes the heights from before the stroke back and records nothing",
              (changed != after) and (terrain_get(editor, scene).get("hash") == after) and (len(undo_entries(editor)) == depth + 1),
              f"changed while held {changed != after}")

        editor.call("undo")
        editor.wait_idle()
        check("tool: undo of the tool's stroke restores the hash from before it", terrain_get(editor, scene).get("hash") == hash0)

        # The brush-centre rule: a hit whose (x, z) has a quad gives a brush at the terrain's height there, one whose
        # (x, z) has none gives none. Beside the terrain: no brush and no stroke.
        ensure_sculpt_terrain(editor, scene)
        sculpt_before = terrain_get_named(editor, scene, SCULPT_NAME)
        viewport = look([SCULPT_ORIGIN[0] + 32.0, 150.0, SCULPT_ORIGIN[2] - 60.0], down)
        cx, cy = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
        hover_centre()
        editor.wait_frames(3)
        state = tool_state(editor)
        depth = len(undo_entries(editor))  # the camera moves of look() are undo entries of their own
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 10.0, cy], "frames": 5})
        editor.wait_idle()
        check("tool: a pointer beside the terrain, where no quad is, gives no brush and a drag there no stroke",
              (state.get("brush") is None) and (len(undo_entries(editor)) == depth)
              and (terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == sculpt_before.get("hash")),
              f"brush {json.dumps(state.get('brush'))}, depth {len(undo_entries(editor))} / {depth}")

        # On an outer skirt wall the hit's (x, z) lies on the terrain's edge: a brush there or none are both the rule;
        # a stroke started there changes allocated samples only and records at most one entry.
        wall_eye = [SCULPT_ORIGIN[0] + 32.0, -0.5, SCULPT_ORIGIN[2] - 12.0]
        wall_hit = editor.call("raycast", {"scene_name": scene, "origin": wall_eye, "direction": [0.0, 0.0, 1.0], "max_distance": 100.0})
        viewport = look(wall_eye, [0.0, 1.0, 0.0, 0.0])  # looking along +z, at the wall
        cx, cy = viewport["x"] + viewport["width"] * 0.5, viewport["y"] + viewport["height"] * 0.5
        hover_centre()
        editor.wait_frames(3)
        state = tool_state(editor)
        brush = state.get("brush")
        depth = len(undo_entries(editor))
        editor.call("mouse_drag", {"from": [cx, cy], "to": [cx + 10.0, cy], "frames": 5})
        editor.wait_idle()
        after = terrain_get_named(editor, scene, SCULPT_NAME)
        added = len(undo_entries(editor)) - depth
        on_edge = (brush is None) or ((abs(brush["center"][2] - SCULPT_ORIGIN[2]) < 0.01) and (abs(brush["center"][1]) < 1.0e-3))
        check("tool: a pointer on an outer skirt wall gives no brush or one on the terrain's edge at the terrain's height, and a stroke "
              "started there changes allocated samples only and records at most one entry",
              wall_hit.get("hit") and str(wall_hit.get("mesh_name", "")).startswith("chunk ") and (abs(wall_hit["position"][1] + 0.5) < 1.0e-3)
              and on_edge and (added <= 1) and (after.get("regions") == sculpt_before.get("regions"))
              and (after.get("sample_count") == sculpt_before.get("sample_count")) and ((added == 1) or (after.get("hash") == sculpt_before.get("hash"))),
              f"wall hit {wall_hit.get('position')}, brush {json.dumps(brush)}, entries added {added}")
        if added == 1:
            editor.call("undo")
            editor.wait_idle()

        # Far from the origin every interior pointer position gives a brush: the rule has no tolerance a float ulp exceeds.
        far = editor.call("terrain_create", {"scene_name": scene, "name": "Far Terrain", "position": [100000.0, 0.0, 100000.0], "sample_spacing": 0.25,
                                             "region_size": 256, "fill": {"kind": "noise", "height": 0.0, "amplitude": 4.0, "feature_size": 20.0}})
        editor.wait_idle()
        centre_x, centre_z = 100000.0 + 32.0, 100000.0 + 32.0
        missing = []
        positions = 0
        for label, translation, rotation in (
            ("straight down", [centre_x, 40.0, centre_z], down),
            ("at 45 degrees", [centre_x, 30.0, centre_z + 30.0], [math.sin(math.radians(-45.0) * 0.5), 0.0, 0.0, math.cos(math.radians(-45.0) * 0.5)])
        ):
            viewport = look(translation, rotation)
            for i in range(-3, 4):
                for j in range(-3, 4):
                    x = viewport["x"] + viewport["width"] * (0.5 + 0.04 * i)
                    y = viewport["y"] + viewport["height"] * (0.5 + 0.04 * j)
                    editor.call("mouse_wheel", {"x": x, "y": y, "dy": 0.0})
                    state = wait_tool(editor, lambda r: (r.get("brush") or {}).get("terrain_id") == far["id"], frames=10)
                    positions += 1
                    if (state.get("brush") or {}).get("terrain_id") != far["id"]:
                        missing.append(f"{label} ({i}, {j})")
        check("tool: on a terrain at 100 km with 0.25 m spacing every one of 98 interior pointer positions gives a brush (down and at 45 degrees)",
              (positions == 98) and not missing, f"{len(missing)} of {positions} without a brush: {', '.join(missing[:6])}")
        editor.call("delete_nodes", {"scene_name": scene, "ids": [far["id"]]})
        editor.wait_idle()
    finally:
        for button in editor.call("get_input_state").get("buttons", []):
            editor.call("mouse_release", {"button": button})
        editor.call("set_active_tool", {"tool": None})
        editor.call("terrain_set_tool_settings", {key: saved[key] for key in ("operation", "radius", "strength", "falloff")})
        editor.wait_idle()


def find_key(value, key):
    """The first value of the key anywhere in a JSON reply, else None."""
    if isinstance(value, dict):
        if key in value:
            return value[key]
        value = list(value.values())
    if isinstance(value, list):
        for item in value:
            found = find_key(item, key)
            if found is not None:
                return found
    return None


def chunk_facets(editor, scene, chunk_ids):
    """Facet count per chunk: the Geometry a full build makes (0 while a chunk has none)."""
    return [(editor.call("get_node_details", {"scene_name": scene, "node_id": chunk_id}).get("mesh") or {}).get("facet_count") for chunk_id in chunk_ids]


def run_edge_lines(editor, scene):
    """Edge lines on in a viewport style queue no full build of a terrain chunk (they draw none), and a chunk a stroke
    rebuilds afterwards is like its neighbours: no Geometry."""
    state = terrain_get(editor, scene)
    chunk_ids = [chunk["id"] for chunk in state["chunks"]]
    saved = editor.call("set_viewport_style", {})  # changes nothing; replies with the current style
    log_start = len(pav.read_log())
    reply = editor.call("set_viewport_style", {"edge_lines": True})
    try:
        editor.wait_idle()
        lines = [line for line in pav.read_log()[log_start:].splitlines() if "full build tasks queued" in line]
        queued = [int(re.search(r"(\d+) full build tasks queued", line).group(1)) for line in lines]
        facets = chunk_facets(editor, scene, chunk_ids)
        check("edge lines: turning edge lines on queues no full build task (the scenes hold no prepared mesh) and no chunk gains a Geometry",
              reply.get("full_builds_queued") and (len(queued) >= 1) and all(count == 0 for count in queued) and (len(chunk_ids) > 0) and all(f == 0 for f in facets),
              f"full_builds_queued {reply.get('full_builds_queued')}, logged {queued}, chunks {len(chunk_ids)}, chunks with facets {sum(1 for f in facets if f)}")
        first = [TERRAIN_ORIGIN[0] + 96.0, TERRAIN_ORIGIN[2] + 96.0]  # inside chunk (1, 1)
        stroked = stroke(editor, scene, TERRAIN_NAME, "raise", [first], radius=5.0, strength=2.0, time_step=0.5)
        facets = chunk_facets(editor, scene, chunk_ids)
        check("edge lines: a chunk a stroke rebuilds afterwards is like its neighbours (no Geometry, no edge lines)",
              stroked.get("recorded") and (stroked.get("rebuilt_chunks", 0) >= 1) and (len(chunk_ids) > 0) and all(f == 0 for f in facets),
              f"rebuilt {stroked.get('rebuilt_chunks')}, chunks {len(chunk_ids)}, chunks with facets {sum(1 for f in facets if f)}")
        editor.call("undo")
        editor.wait_idle()
    finally:
        editor.call("set_viewport_style", {"edge_lines": bool(find_key(saved, "edge_lines"))})
        editor.wait_idle()


# --- undo ---------------------------------------------------------------------------------------

def settle_viewport_hover(editor, scene):
    """The first hover of a scene's viewport starts the Level Kit window's thumbnails for that scene; they are built
    before a group's log scan starts, so the scan reads the group's own lines."""
    viewport = isolate_viewport(editor.call, scene_name=scene)
    editor.call("mouse_wheel", {"x": viewport["x"] + viewport["width"] * 0.5, "y": viewport["y"] + viewport["height"] * 0.5, "dy": 0.0})
    deadline = time.monotonic() + 300.0
    while time.monotonic() < deadline:
        editor.wait_frames(5)
        if editor.call("get_executor_status").get("background_idle") and (sum(editor.call("level_get_kit_thumbnails").get(key, 0) for key in ("queued_count", "building_count")) == 0):
            return
    raise RuntimeError("the background work after the first viewport hover did not finish")


def run_undo(editor, scene):
    ensure_sculpt_terrain(editor, scene)
    hash_a = terrain_get_named(editor, scene, SCULPT_NAME).get("hash")
    depth = len(undo_entries(editor))
    points = [sculpt_world(10.0 + 2.5 * i, 96.0) for i in range(40)]
    first = stroke(editor, scene, SCULPT_NAME, "raise", points, radius=5.0, strength=2.0, time_step=1.0 / 60.0)
    hash_b = first.get("hash")
    entries = undo_entries(editor)
    check("undo: a raise stroke of 40 dabs changes the hash and is one undo entry",
          (first.get("dab_count") == 40) and first.get("recorded") and (hash_b != hash_a) and (len(entries) == depth + 1)
          and ("Terrain stroke raise" in entries[-1].get("description", "")), entries[-1].get("description", "")[:160] if entries else "")
    # The dabs run with nothing drawn between them: the two chunks they dirty (row 1, columns 0 and 1) are rebuilt once.
    check("undo: the MCP stroke rebuilds the chunks it dirtied once each, after its last dab",
          first.get("rebuilt_chunks") == 2, f"rebuilt_chunks {first.get('rebuilt_chunks')}")
    editor.call("undo")
    editor.wait_idle()
    check("undo: one undo restores the hash from before the stroke", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == hash_a)
    editor.call("redo")
    editor.wait_idle()
    check("undo: redo restores the hash after the stroke", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == hash_b)
    check_kept_range_named(editor, scene, SCULPT_NAME, "after the redo")

    second = stroke(editor, scene, SCULPT_NAME, "lower", [sculpt_world(30.0 + 3.0 * i, 100.0) for i in range(10)], radius=8.0, strength=4.0, time_step=1.0 / 60.0)
    entries = undo_entries(editor)
    check("undo: a second stroke is a second undo entry",
          second.get("recorded") and (len(entries) == depth + 2) and all("Terrain stroke" in e.get("description", "") for e in entries[-2:]),
          "; ".join(e.get("description", "")[:80] for e in entries[-2:]))
    editor.call("undo")
    editor.wait_idle()
    check("undo: undo of the second stroke gives the hash after the first", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == hash_b)
    editor.call("undo")
    editor.wait_idle()
    check("undo: undo of the first stroke gives the hash from before both", terrain_get_named(editor, scene, SCULPT_NAME).get("hash") == hash_a)
    check_kept_range_named(editor, scene, SCULPT_NAME, "after both undos")


def check_kept_range_named(editor, scene, name, label):
    state = terrain_get_named(editor, scene, name)
    kept = state.get("kept_height_range")
    check(f"undo: {label}: the kept height range equals a full pass over the heights",
          (kept is not None) and (kept == [state.get("height_min"), state.get("height_max")]), f"kept {kept}, full {state.get('height_min')} .. {state.get('height_max')}")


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
    parser.add_argument("--only-sculpt", action="store_true", help="run only the sculpt group (MCP strokes and the Terrain tool)")
    parser.add_argument("--only-undo",   action="store_true", help="run only the undo group")
    parser.add_argument("--keep", action="store_true", help="keep the work directory with the rendered images")
    args = parser.parse_args()
    run_all = not (args.only_create or args.only_render or args.only_pick or args.only_regions or args.only_sculpt or args.only_undo)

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
        for group, enabled, run in (("sculpt", args.only_sculpt, run_sculpt), ("undo", args.only_undo, run_undo)):
            if run_all or enabled:
                settle_viewport_hover(editor, scene)
                log_start = len(pav.read_log())
                run(editor, scene)
                warnings = [line for line in pav.read_log()[log_start:].splitlines() if ("] [W] [" in line) or ("] [E] [" in line)]
                check(f"{group}: the group logs no warning or error", warnings == [], "; ".join(warnings[:3])[:400])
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

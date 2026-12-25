#!/usr/bin/env python3
"""Verify animated properties of the editor (doc/editor/editor.md "Scene playback", doc/erhe/scene.md "Animation playback").

Launches a headless editor through prepared_asset_verify.Editor (deterministic clock, default layout, stopped by its
own pid) and checks over MCP. Every wait reads a reply; nothing sleeps. Scenes are small glTF files this script writes
with ERHE_animation channels, one animation per animated property.

- light-camera: lights and cameras. Per property (Light range, outer_spot_angle and temperature, Camera exposure and
  fov_y) the scene is rendered through render_scene_image at two playhead times and after the stop: the two playing
  images differ from each other and from the image before the play, the image after the stop equals the image before
  it byte for byte (decoded pixels). The scene has no temporal effect, no indirect diffuse and no animation of the
  scene's lighting but the one played; two renders before any play must be equal, which proves it. A curve that
  overshoots the field of view is clamped at the property and the group logs no warning or error.
- scene: the scene's ambient_light, the same three images at two playhead times and after the stop. A curve that
  overshoots below zero is clamped per component at the property, and the group logs no warning or error.
- material: materials, the same three images per property: base_color and emissive of an opaque cube, alpha_cutoff of a
  masked cube whose vertex alpha runs from 0 to 1, diffuse_transmission of a leaf panel that shades the floor through
  the tint maps. With the shadow map cache on, the clip of the opaque material redraws no shadow pass of the light and
  the clip of the leaf does. A curve that overshoots opacity is clamped at the property, and the group logs no warning
  or error.
- expression: "Edit as expression" of a row in the Properties window, on a material value an animation has a channel on:
  refused when the write runs, with the reason in the status bar, no undo entry and the value as it was. The same entry
  goes in once the key is undone.
- window: the Animation window's channel list of one animation with a color (Light.color), a scalar (Light.intensity),
  a bool (Item_base.visible), a transform (translation) and a material color channel, read through
  get_scene_animations: the label names the target and the owner-qualified property, the components are r g b a for
  a color and x y z for a vector and none for a scalar, and the bool channel's menu offers STEP alone. A screenshot of
  the window is taken (--shots keeps it). With a second scene open, + Key keys the scene of the selection and turns the
  window to it, and Stop stops that scene alone.
- rows: keys from the rows of the Properties window, driven through the input tools. The row's context menu inserts and
  removes a key and a channel, refuses a property that takes none, and offers the removal of a body; the tooltip names
  the key mark, which follows the playhead, undo and redo. A slider drag, a checkbox on two items and Reset to default
  at a paused pose adopt the pose, and their undo gives back the unset value under the pose; with autokey on the key
  is in the edit's one undo entry; a drag that ends where it began leaves the pose. While the animation plays an edit
  writes the value under the pose. MCP set_item_property adopts nothing. Add Property under an inherited pose adds the authored value,
  and Remove expression and Edit as expression give each item of a selection its own value. After the scene of the
  animation's targets is closed no new item shows a key mark. --shots <directory> keeps the screenshot of the three marks.
- adoption: what an edit at a paused pose does to the authored values (doc/editor/editor.md "Keyframing"). Selecting,
  scrubbing and showing the node through a viewport's camera change nothing and record nothing. A gizmo drag, a
  scripted drag, a numeric edit, MCP set_node_transform, Reset Transform and a Properties row each adopt what they
  edit; their undo gives back the authored value and shows the pose again, the redo shows the edit, and after a stop
  neither leaves a layer. A drag given up with Escape or a cancel, a drag back to its start and a refused set leave
  both. An edit that ends at the pose of one of two lights leaves that pose and the other light's edit. While the
  animation plays an edit goes under the pose. The orthographic zoom scales the width that shows when paused and the
  authored one while playing.
- sequence: the sequence of a scene through the windows (doc/editor/editor.md "Sequences"). The Properties rows of a
  sequence choose the source and the clip that takes keys; a drag of a clip's Start moves the paused pose while it runs
  and is one undo entry, and a drag into the neighbour stops at the last legal place. + Key with no clip chosen makes an
  animation in a clip at the playhead, and the next one past its end extends it; the row's key mark is in the time of
  the clip. The close of a scene that plays its sequence releases all its items. --shots keeps a screenshot of the rows.
- timeline: the Timeline window (doc/editor/editor.md "Timeline window") through the input tools: the button that makes a
  sequence, the selection by click, Ctrl and box and the clip that takes the keys, the transport, the scrub, zoom, pan
  and Home, the double-click that opens the Animation window, the rename and the mute of a track and the loop with one
  undo entry each, a clip value in the inspector, the selection over the undo of a structural edit, the controls during
  a physics play, the ruler alone in a short dock and the unique item ids. --shots keeps the window wide, narrow, short and empty.
- timeline-edit: the gestures of the Timeline window (doc/editor/editor.md "Dragging clips"), each with its result and its
  one undo entry: drops from the Hierarchy, the first of which makes the sequence, a move in time and to another track, of
  one and of two clips, trims of a forward, a reversed and a repeated clip, a retime, a duplicate, the menus of a clip and
  of a track and the Delete key. A held move shows the pose of the moved clip, refuses an undo and a physics play, stops
  beside an occupied place and snaps, which Ctrl inverts. Escape gives the sequence back, a drag back to its start records
  nothing, and no gesture starts during a physics play. --shots keeps the previews, a drag, a blocked one and the menus.
- timeline-frames: the frames of the sequence's frame_rate (doc/editor/editor.md "Frames") in both windows. The Timeline's frame
  field and frame rate field (the latter one undo entry per change, also 23.976), a scrub on its ruler that lands on a frame while the
  magnet is on, Ctrl inverts and the magnet off leaves it, the Animation window's own magnet with the frame rate of its scene's
  sequence (the property's default for a scene without one) and the snap of a key dragged in its curve canvas. A held key or tangent
  blocks play and target changes. Escape restores the pose, release records one undo entry and physics play prevents either drag.
  --shots keeps a screenshot of each toolbar.
- physics-gate: a scene with a dynamic body and a sequence while it plays physics (doc/editor/operations.md "While a scene
  plays"). The sequence plays and seeks, and a revert leaves its playhead and pose. The key entries of a Properties row, which
  carry the play's text as the tooltip, and the Animation window's key buttons are disabled, sequence_edit and animation_create_key are
  refused with that text, and all of them work after the stop.

Usage: python3 scripts/animation_verify.py [--editor <binary>] [--cwd <working directory>]
                                           [--only-light-camera] [--only-material] [--only-scene]
                                           [--only-expression] [--only-window] [--only-rows] [--only-adoption]
                                           [--only-sequence] [--only-timeline] [--only-timeline-edit]
                                           [--only-timeline-frames] [--only-physics-gate]
                                           [--shots <directory>]
"""

import argparse
import base64
import json
import math
import os
import re
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
from erhe_mcp import IMGUI_CTRL  # noqa: E402
from prepared_asset_verify import RESULTS, Editor, Gltf_builder, check, decode_png  # noqa: E402

CAMERA  = "Cam"
WIDTH   = 320
HEIGHT  = 180
TIMES   = (0.25, 0.75)
MARGIN  = 0.001


def float_bits(values):
    return list(struct.unpack(f"<{len(values)}I", struct.pack(f"<{len(values)}f", *values)))


def cube_vertices():
    """Positions, normals and indices of a unit cube centered at the origin."""
    faces = [((1, 0, 0), (0, 1, 0), (0, 0, 1)), ((-1, 0, 0), (0, 0, 1), (0, 1, 0)),
             ((0, 1, 0), (0, 0, 1), (1, 0, 0)), ((0, -1, 0), (1, 0, 0), (0, 0, 1)),
             ((0, 0, 1), (1, 0, 0), (0, 1, 0)), ((0, 0, -1), (0, 1, 0), (1, 0, 0))]
    positions, normals, indices = [], [], []
    for normal, u, v in faces:
        base = len(positions)
        for su, sv in ((-1, -1), (1, -1), (1, 1), (-1, 1)):
            positions.append([0.5 * (n + su * a + sv * b) for n, a, b in zip(normal, u, v)])
            normals.append(list(normal))
        indices += [base, base + 1, base + 2, base, base + 2, base + 3]
    return positions, normals, indices


def write_scene(path, scene_group=False):
    """The scene: a floor, a cube, a spot light above them and the camera. The animations, one per property:
    (name, target uid, property, key at 0, key at 1) with the key at 0 the authored value. The scene group has the
    animations on the scene item (a target uid of None) instead."""
    binary, views, accessors = bytearray(), [], []

    def add(data, component_type, accessor_type, count, bounds=None):
        views.append({"buffer": 0, "byteOffset": len(binary), "byteLength": len(data)})
        binary.extend(data)
        accessor = {"bufferView": len(views) - 1, "componentType": component_type, "count": count, "type": accessor_type}
        if bounds:
            accessor.update(bounds)
        accessors.append(accessor)
        return len(accessors) - 1

    def add_floats(values, accessor_type, bounds=None):
        count = len(values) // {"SCALAR": 1, "VEC3": 3}[accessor_type]
        return add(struct.pack(f"<{len(values)}f", *values), 5126, accessor_type, count, bounds)

    cube_positions, cube_normals, cube_indices = cube_vertices()
    floor_positions = [[-10.0, 0.0, -10.0], [10.0, 0.0, -10.0], [10.0, 0.0, 10.0], [-10.0, 0.0, 10.0]]
    meshes = []
    for positions, normals, indices in ((floor_positions, [[0.0, 1.0, 0.0]] * 4, [0, 2, 1, 0, 3, 2]), (cube_positions, cube_normals, cube_indices)):
        flat = [c for p in positions for c in p]
        bounds = {"min": [min(p[i] for p in positions) for i in range(3)], "max": [max(p[i] for p in positions) for i in range(3)]}
        position = add_floats(flat, "VEC3", bounds)
        normal   = add_floats([c for n in normals for c in n], "VEC3")
        index    = add(struct.pack(f"<{len(indices)}H", *indices), 5123, "SCALAR", len(indices))
        meshes.append({"primitives": [{"attributes": {"POSITION": position, "NORMAL": normal}, "indices": index, "material": 0}]})

    times = add_floats([0.0, 1.0], "SCALAR", {"min": [0.0], "max": [1.0]})
    channels = [
        ("Range",       "lamp", "range",            40.0, 4.0),
        ("Outer Spot",  "lamp", "outer_spot_angle", 1.0,  0.4),
        ("Temperature", "lamp", "temperature",      0.0,  2000.0),
        ("Exposure",    "cam",  "exposure",         1.0,  4.0),
        ("Fov",         "cam",  "fov_y",            0.8,  0.3),
        ("Overshoot",   "cam",  "fov_y",            0.8,  4.0),
    ]
    if scene_group:
        channels = [
            ("Ambient",           None, "ambient_light", [0.0, 0.0, 0.0], [0.9, 0.6, 0.3]),
            ("Ambient overshoot", None, "ambient_light", [0.0, 0.0, 0.0], [-1.0, 0.5, -2.0]),
        ]
    placeholder = add_floats([0.0, 0.0, 0.0], "VEC3")
    animations, entries = [], []
    for index, (name, uid, prop, first, last) in enumerate(channels):
        output = add_floats(first + last, "VEC3") if isinstance(first, list) else add_floats([first, last], "SCALAR")
        target = {"scene": 0} if uid is None else {"uid": uid}
        animations.append({
            "name": name,
            "samplers": [{"input": times, "output": output, "interpolation": "LINEAR"},
                         {"input": add_floats([0.0], "SCALAR", {"min": [0.0], "max": [0.0]}), "output": placeholder, "interpolation": "STEP"}],
            "channels": [{"sampler": 1, "target": {"path": "translation"}}],
        })
        entries.append({"animation": index, "placeholder_sampler": 1, "channels": [{"sampler": 0, "target": target, "property": prop}]})

    half = 0.5 * math.atan2(3.0, 6.0)
    document = {
        "asset": {"version": "2.1"},
        "extensionsUsed": ["KHR_lights_punctual", "ERHE_animation"],
        "extensions": {
            "KHR_lights_punctual": {"lights": [{"type": "spot", "color": [1.0, 1.0, 1.0], "intensity": 2000.0, "range": 40.0,
                                                "spot": {"innerConeAngle": 0.0, "outerConeAngle": 0.5}}]},
            "ERHE_animation": {"version": 1, "animations": entries},
        },
        "buffers": [{"byteLength": len(binary), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(binary)).decode("ascii")}],
        "bufferViews": views, "accessors": accessors, "animations": animations, "meshes": meshes,
        "materials": [{"name": "Grey", "pbrMetallicRoughness": {"baseColorFactor": [0.6, 0.6, 0.6, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.8}}],
        "cameras": [{"type": "perspective", "perspective": {"yfov": 0.8, "znear": 0.1, "zfar": 100.0}}],
        "nodes": [
            {"name": "Floor", "mesh": 0},
            {"name": "Cube", "mesh": 1, "translation": [0.0, 0.5, 0.0]},
            {"name": "Lamp", "uid": "lamp", "translation": [0.0, 3.0, 0.0], "rotation": [-math.sqrt(0.5), 0.0, 0.0, math.sqrt(0.5)],
             "extensions": {"KHR_lights_punctual": {"light": 0}}},
            {"name": CAMERA, "uid": "cam", "camera": 0, "translation": [0.0, 3.0, 6.0], "rotation": [-math.sin(half), 0.0, 0.0, math.cos(half)]},
        ],
        "scene": 0, "scenes": [{"nodes": [0, 1, 2, 3]}],
    }
    with open(path, "w", encoding="utf-8") as file:
        json.dump(document, file, indent=1)
    return [(name, prop) for name, _, prop, _, _ in channels]


def write_material_scene(path):
    """The scene: a floor, an opaque, a masked and a half transparent cube, a leaf panel between a spot light and the
    floor, and the camera. Returns (animation name, target material, property)."""
    builder = Gltf_builder()
    cube_positions, cube_normals, cube_indices = cube_vertices()

    def cube(scale, material, colors=None):
        positions = [[c * s for c, s in zip(p, scale)] for p in cube_positions]
        bounds    = {"min": [min(p[i] for p in positions) for i in range(3)], "max": [max(p[i] for p in positions) for i in range(3)]}
        attributes = {
            "POSITION": builder.accessor(struct.pack(f"<{3 * len(positions)}f", *[c for p in positions for c in p]), 5126, len(positions), "VEC3", bounds),
            "NORMAL":   builder.accessor(struct.pack(f"<{3 * len(positions)}f", *[c for n in cube_normals for c in n]), 5126, len(positions), "VEC3")
        }
        if colors is not None:
            attributes["COLOR_0"] = builder.accessor(struct.pack(f"<{4 * len(colors)}f", *[c for color in colors for c in color]), 5126, len(colors), "VEC4")
        indices = builder.accessor(struct.pack(f"<{len(cube_indices)}H", *cube_indices), 5123, len(cube_indices), "SCALAR")
        return {"primitives": [{"attributes": attributes, "indices": indices, "material": material}]}

    def scalars(values, kind="SCALAR", extra=None):
        return builder.accessor(struct.pack(f"<{len(values)}f", *values), 5126, len(values) // {"SCALAR": 1, "VEC3": 3}[kind], kind, extra)

    white_to_clear = [[1.0, 1.0, 1.0, p[0] + 0.5] for p in cube_positions]
    meshes = [cube([20.0, 0.1, 20.0], 0), cube([1.0, 1.0, 1.0], 1), cube([1.0, 1.0, 1.0], 2, white_to_clear), cube([2.0, 0.02, 2.0], 3), cube([1.0, 1.0, 1.0], 4)]
    channels = [
        ("Base Color",   "opaque", "base_color",           [0.6, 0.6, 0.6], [0.1, 0.8, 0.1]),
        ("Emissive",     "opaque", "emissive",             [0.0, 0.0, 0.0], [0.5, 0.2, 0.0]),
        ("Cutoff",       "masked", "alpha_cutoff",         [0.5],           [0.9]),
        ("Transmission", "leaf",   "diffuse_transmission", [0.1],           [0.9]),
        ("Overshoot",    "pane",   "opacity",              [0.5],           [3.0]),
    ]
    times, hold = scalars([0.0, 1.0], extra={"min": [0.0], "max": [1.0]}), scalars([0.0], extra={"min": [0.0], "max": [0.0]})
    placeholder = scalars([0.0, 0.0, 0.0], "VEC3")
    animations, entries = [], []
    for index, (name, uid, prop, first, last) in enumerate(channels):
        output = scalars(first + last, "VEC3" if len(first) == 3 else "SCALAR")
        animations.append({
            "name": name,
            "samplers": [{"input": times, "output": output, "interpolation": "LINEAR"}, {"input": hold, "output": placeholder, "interpolation": "STEP"}],
            "channels": [{"sampler": 1, "target": {"path": "translation"}}],
        })
        entries.append({"animation": index, "placeholder_sampler": 1, "channels": [{"sampler": 0, "target": {"uid": uid}, "property": prop}]})

    def material(name, color, **fields):
        return {"name": name, "pbrMetallicRoughness": {"baseColorFactor": color, "metallicFactor": 0.0, "roughnessFactor": 0.8}, **fields}

    half = 0.5 * math.atan2(3.0, 6.0)
    binary = builder.padded_binary()
    document = {
        "asset": {"version": "2.1"},
        "extensionsUsed": ["KHR_lights_punctual", "KHR_materials_diffuse_transmission", "KHR_materials_volume", "ERHE_animation"],
        "extensions": {
            "KHR_lights_punctual": {"lights": [{"type": "spot", "color": [1.0, 1.0, 1.0], "intensity": 2000.0, "range": 40.0,
                                                "spot": {"innerConeAngle": 0.0, "outerConeAngle": 0.5}}]},
            "ERHE_animation": {"version": 1, "animations": entries},
        },
        "buffers": [{"byteLength": len(binary), "uri": "data:application/octet-stream;base64," + base64.b64encode(bytes(binary)).decode("ascii")}],
        "bufferViews": builder.views, "accessors": builder.accessors, "animations": animations, "meshes": meshes,
        "materials": [
            material("Floor", [0.6, 0.6, 0.6, 1.0]),
            material("Opaque", [0.6, 0.6, 0.6, 1.0], uid="opaque"),
            material("Masked", [0.6, 0.6, 0.6, 1.0], uid="masked", alphaMode="MASK", alphaCutoff=0.5),
            material("Leaf", [0.2, 0.6, 0.2, 1.0], uid="leaf", extensions={
                "KHR_materials_diffuse_transmission": {"diffuseTransmissionFactor": 0.1, "diffuseTransmissionColorFactor": [0.3, 1.0, 0.3]},
                "KHR_materials_volume": {"thicknessFactor": 0.025}}),
            material("Pane", [0.6, 0.2, 0.2, 0.5], uid="pane", alphaMode="BLEND"),
        ],
        "cameras": [{"type": "perspective", "perspective": {"yfov": 0.8, "znear": 0.1, "zfar": 100.0}}],
        "nodes": [
            {"name": "Floor", "mesh": 0, "translation": [0.0, -0.05, 0.0]},
            {"name": "Opaque Cube", "mesh": 1, "translation": [-1.7, 0.5, 0.0]},
            {"name": "Masked Cube", "mesh": 2, "translation": [0.0, 0.5, 1.2]},
            {"name": "Leaf Panel", "mesh": 3, "translation": [0.0, 1.8, -0.6]},
            {"name": "Pane Cube", "mesh": 4, "translation": [1.7, 0.5, 0.0]},
            {"name": "Lamp", "translation": [0.0, 4.0, 0.0], "rotation": [-math.sqrt(0.5), 0.0, 0.0, math.sqrt(0.5)],
             "extensions": {"KHR_lights_punctual": {"light": 0}}},
            {"name": CAMERA, "camera": 0, "translation": [0.0, 3.0, 6.0], "rotation": [-math.sin(half), 0.0, 0.0, math.cos(half)]},
        ],
        "scene": 0, "scenes": [{"nodes": [0, 1, 2, 3, 4, 5, 6]}],
    }
    with open(path, "w", encoding="utf-8") as file:
        json.dump(document, file, indent=1)
    return [(name, uid.capitalize(), prop) for name, uid, prop, _, _ in channels]


def render(editor, scene, path):
    editor.call("render_scene_image", {"scene": scene, "camera_node": CAMERA, "width": WIDTH, "height": HEIGHT, "output": "png", "path": path})
    return decode_png(path)


def logged_problems(editor, log_start):
    return [line for line in editor.read_log()[log_start:].splitlines()
            if (("] [W] [" in line) or ("] [E] [" in line)) and ("Used fallback smooth normal" not in line)]


def run_light_camera(editor, work):
    log_start = len(editor.read_log())
    path = os.path.join(work, "light_camera.gltf")
    channels = write_scene(path)
    scene = editor.open_foreign(path)
    editor.wait_idle()
    editor.call("select_items", {"scene_name": scene, "ids": []})

    def image(tag):
        return render(editor, scene, os.path.join(work, f"{tag}.png"))

    def properties(item):
        return {entry["name"]: (entry.get("source"), entry.get("value")) for entry in editor.call("get_item_properties", {"scene_name": scene, "item_name": item})["properties"]}

    animations = {animation["name"]: animation for animation in editor.call("get_scene_animations", {"scene_name": scene})["animations"]}
    check("light-camera: every channel was made and none is refused",
          sorted(animations) == sorted(name for name, _ in channels) and all(len(a["channels"]) == 1 and not a["channels"][0]["refusal"] for a in animations.values()),
          json.dumps({name: [(c["property"], c["refusal"]) for c in a["channels"]] for name, a in animations.items()}))

    base = image("base")
    check("light-camera: two renders before any play are equal", image("base_again") == base)

    for name, prop in channels:
        if name == "Overshoot":
            continue
        playing = []
        for time in TIMES:
            editor.call("animation_playback", {"scene_name": scene, "animation": name, "time": time})
            playing.append(image(f"{name}_{time}".replace(" ", "_")))
        editor.call("animation_playback", {"action": "stop"})
        after = image(f"{name}_stop".replace(" ", "_"))
        check(f"light-camera: {prop}: the two playhead times differ from each other and from the image before the play",
              (playing[0] != playing[1]) and (playing[0] != base) and (playing[1] != base))
        check(f"light-camera: {prop}: the image after the stop equals the image before the play byte for byte", after == base)

    # A curve that overshoots the field of view is clamped at the property.
    editor.call("animation_playback", {"scene_name": scene, "animation": "Overshoot", "time": 1.0})
    posed = properties(CAMERA)["fov_y"]
    editor.call("animation_playback", {"action": "stop"})
    restored = properties(CAMERA)["fov_y"]
    check("light-camera: fov_y: a curve to 4 radians reads pi less a margin while it plays and the authored value after the stop",
          (posed[0] == "animated") and abs(float(posed[1]) - (math.pi - MARGIN)) < 1e-5 and (restored[0] != "animated") and abs(float(restored[1]) - 0.8) < 1e-6,
          f"{posed} / {restored}")
    check("light-camera: the group logs no warning or error", logged_problems(editor, log_start) == [], "; ".join(logged_problems(editor, log_start)[:3])[:400])
    editor.close(scene)


def run_scene(editor, work):
    log_start = len(editor.read_log())
    path = os.path.join(work, "scene.gltf")
    channels = write_scene(path, scene_group=True)
    scene = editor.open_foreign(path)
    editor.wait_idle()
    editor.call("select_items", {"scene_name": scene, "ids": []})

    def image(tag):
        return render(editor, scene, os.path.join(work, f"{tag}.png"))

    def ambient():
        entry = next(p for p in editor.call("get_item_properties", {"scene_name": scene, "item_name": scene})["properties"] if p["name"] == "ambient_light")
        return entry.get("source"), [float(v) for v in re.findall(r"-?\d+(?:\.\d+)?(?:e-?\d+)?", str(entry.get("value")))][:3]

    animations = {animation["name"]: animation for animation in editor.call("get_scene_animations", {"scene_name": scene})["animations"]}
    check("scene: every channel was made and none is refused",
          sorted(animations) == sorted(name for name, _ in channels) and all(len(a["channels"]) == 1 and not a["channels"][0]["refusal"] for a in animations.values()),
          json.dumps({name: [(c["property"], c["refusal"]) for c in a["channels"]] for name, a in animations.items()}))

    base = image("scene_base")
    check("scene: two renders before any play are equal", image("scene_base_again") == base)
    playing = []
    for time in TIMES:
        editor.call("animation_playback", {"scene_name": scene, "animation": "Ambient", "time": time})
        playing.append(image(f"scene_ambient_{time}"))
    editor.call("animation_playback", {"action": "stop"})
    after = image("scene_ambient_stop")
    check("scene: ambient_light: the two playhead times differ from each other and from the image before the play",
          (playing[0] != playing[1]) and (playing[0] != base) and (playing[1] != base))
    check("scene: ambient_light: the image after the stop equals the image before the play byte for byte", after == base)

    editor.call("animation_playback", {"scene_name": scene, "animation": "Ambient overshoot", "time": 1.0})
    posed = ambient()
    editor.call("animation_playback", {"action": "stop"})
    restored = ambient()
    check("scene: ambient_light: a curve below zero reads 0 per component while it plays and the authored value after the stop",
          (posed[0] == "animated") and (len(posed[1]) == 3) and all(abs(a - b) < 1e-5 for a, b in zip(posed[1], [0.0, 0.5, 0.0])) and (restored[0] != "animated") and (restored[1] == [0.0, 0.0, 0.0]),
          f"{posed} / {restored}")
    check("scene: the group logs no warning or error", logged_problems(editor, log_start) == [], "; ".join(logged_problems(editor, log_start)[:3])[:400])
    editor.close(scene)


def run_material(editor, work):
    log_start = len(editor.read_log())
    path = os.path.join(work, "material.gltf")
    channels = write_material_scene(path)
    shadow_tint = editor.call("set_graphics_preset", {})["shadow_tint"]
    check("material: the preset draws the tint maps", editor.call("set_graphics_preset", {"shadow_tint": True})["shadow_tint"] is True)
    scene = editor.open_foreign(path)
    editor.wait_idle()
    editor.call("select_items", {"scene_name": scene, "ids": []})

    def image(tag):
        return render(editor, scene, os.path.join(work, f"{tag}.png"))

    def opacity():
        return editor.call("get_material_details", {"scene_name": scene, "material_name": "Pane"})["opacity"]

    def pose(name, time):
        editor.call("animation_playback", {"scene_name": scene, "animation": name, "time": time})

    def pass_draw_counts():
        """The cumulative draws of the light's shadow pass, once frames passed that drew none."""
        def read():
            editor.wait_frames(8)
            lights = editor.call("get_scene_lights", {"scene_name": scene})["lights"]
            return next(light for light in lights if light["name"] == "Lamp").get("shadow_draw_count")
        counts = read()
        for _ in range(20):
            again = read()
            if again == counts:
                break
            counts = again
        return counts

    animations = {animation["name"]: animation for animation in editor.call("get_scene_animations", {"scene_name": scene})["animations"]}
    check("material: every channel was made and none is refused",
          sorted(animations) == sorted(name for name, _, _ in channels) and all(len(a["channels"]) == 1 and not a["channels"][0]["refusal"] for a in animations.values()),
          json.dumps({name: [(c["property"], c["refusal"]) for c in a["channels"]] for name, a in animations.items()}))

    base = image("material_base")
    check("material: two renders before any play are equal", image("material_base_again") == base)
    for name, material, prop in channels:
        if name == "Overshoot":
            continue
        playing = []
        for time in TIMES:
            pose(name, time)
            playing.append(image(f"material_{prop}_{time}"))
        editor.call("animation_playback", {"action": "stop"})
        after = image(f"material_{prop}_stop")
        check(f"material: {prop} of {material}: the two playhead times differ from each other and from the image before the play",
              (playing[0] != playing[1]) and (playing[0] != base) and (playing[1] != base))
        check(f"material: {prop} of {material}: the image after the stop equals the image before the play byte for byte", after == base)

    for name, redraws in (("Emissive", False), ("Transmission", True)):
        pose(name, TIMES[0])
        before = pass_draw_counts()
        pose(name, TIMES[1])
        after = pass_draw_counts()
        check(f"material: the clip '{name}' {'redraws' if redraws else 'keeps'} the light's shadow pass", bool(before) and ((after != before) == redraws), f"{before} / {after}")
        editor.call("animation_playback", {"action": "stop"})

    pose("Overshoot", 1.0)
    posed = opacity()
    editor.call("animation_playback", {"action": "stop"})
    restored = opacity()
    check("material: opacity: a curve to 3 reads 1 while it plays and the authored value after the stop", (posed == 1.0) and (restored == 0.5), f"{posed} / {restored}")
    check("material: the group logs no warning or error", logged_problems(editor, log_start) == [], "; ".join(logged_problems(editor, log_start)[:3])[:400])
    editor.close(scene)
    editor.call("set_graphics_preset", {"shadow_tint": shadow_tint})


def run_expression(editor):
    before = set(editor.scene_names())
    editor.call("create_scene")
    editor.wait_idle()
    scene = next(name for name in editor.scene_names() if name not in before)
    editor.call("create_material", {"scene_name": scene, "name": "Driven", "metallic": 0.25})
    editor.call("animation_create_key", {"scene_name": scene, "items": ["Driven"], "properties": ["metallic"], "time": 0.0})
    editor.wait_idle()
    animation = editor.call("get_scene_animations", {"scene_name": scene})["animations"][0]["name"]

    def items(**arguments):
        return editor.call("get_imgui_items", dict({"limit": 5000}, **arguments))["items"]

    def metallic():
        entries = editor.call("get_item_properties", {"scene_name": scene, "item_name": "Driven"})["properties"]
        return next((entry["value"], entry["expression"]) for entry in entries if entry["name"] == "metallic")

    def undo_entries():
        return editor.call("get_undo_redo_stack")["undo"]

    def edit_as_expression():
        rows = [item for item in items() if item.get("label") in ("Metallic", "* Metallic") and item.get("window", "").startswith("Properties")]
        if not rows:
            raise RuntimeError("no Metallic row in a Properties window")
        editor.call("imgui_scroll_to_item", {"window": rows[0]["window"], "id": rows[0]["id"]})
        editor.wait_frames(3)
        editor.call("imgui_click", {"window": rows[0]["window"], "id": rows[0]["id"], "button": "right"})
        editor.wait_frames(3)
        entries = [item for item in items(visible_only=True) if item.get("label") == "Edit as expression"]
        if not entries:
            raise RuntimeError("no 'Edit as expression' in the row's context menu")
        editor.call("imgui_click", {"window": entries[0]["window"], "id": entries[0]["id"]})
        editor.wait_frames(3)
        editor.wait_idle()

    editor.call("open_properties_window", {"scene_name": scene, "material": "Driven"})
    editor.wait_frames(5)
    start   = (metallic(), undo_entries())
    refusal = f"'metallic' of 'Driven' is animated by '{animation}'; remove its channel to give it an expression"
    edit_as_expression()
    notices = [item["label"] for item in items() if ("StatusBar" in item.get("window", "")) and (refusal in item.get("label", ""))]
    check("expression: the row's entry is refused on a keyed value, with the reason in the status bar", len(notices) == 1, str(notices))
    check("expression: the refused write left the value and the undo stack alone", (metallic(), undo_entries()) == start, f"{metallic()} {undo_entries()}")
    editor.call("undo")
    editor.wait_idle()
    edit_as_expression()
    check("expression: the same entry gives the value an expression once the key is undone", metallic()[1] is not None, str(metallic()))
    editor.close(scene)


class Rows:
    """The rows of the Properties window that follows the selection, driven through the input tools."""

    def __init__(self, editor, scene):
        self.editor = editor
        self.scene  = scene
        # In front: the expression group docks a window of its own over it.
        editor.call("set_window_visibility", {"title": "Properties", "visible": True, "focus": True})
        editor.wait_frames(3)

    def select(self, *paths):
        self.editor.call("select_items", {"scene_name": self.scene, "paths": list(paths)})
        self.editor.wait_frames(3)

    def items(self, window=None):
        arguments = {"limit": 5000}
        if window is not None:
            arguments["window"] = window
        return self.editor.call("get_imgui_items", arguments)["items"]

    def row(self, label):
        """The widget of a row; a label starts with "* " when the value differs from the default."""
        found = [item for item in self.items("Properties") if item.get("label") in (label, "* " + label)]
        if not found:
            raise RuntimeError(f"no row {label} in the Properties window")
        return found[0]

    def open_group(self, label):
        if not self.row(label)["status"]["opened"]:
            self.editor.call("imgui_click", {"window": "Properties", "id": self.row(label)["id"]})
            self.editor.wait_frames(2)

    def open_menu(self, label):
        self.editor.call("imgui_click", {"window": "Properties", "id": self.row(label)["id"], "button": "right"})
        self.editor.wait_frames(2)

    def entry(self, label):
        """The entry of the open context menu; None when it has none."""
        return next((item for item in self.items() if (item.get("label") == label) and
                     (item["window"].startswith("##Popup") or "###Menu_" in item["window"])), None)

    def close_menu(self):
        self.editor.call("key_press", {"key": "escape"})
        self.editor.wait_frames(2)

    def choose(self, label, *entries):
        self.open_menu(label)
        self.choose_entries(*entries)

    def choose_entries(self, *entries):
        for entry in entries:
            found = self.entry(entry)
            if (found is None) or found["status"]["disabled"]:
                raise RuntimeError(f"no enabled '{entry}' in the context menu: {found}")
            self.editor.call("imgui_click", {"window": found["window"], "id": found["id"]})
            self.settle()

    def settle(self):
        self.editor.wait_frames(2)
        self.editor.wait_idle()

    def hover_text(self, window, item_id):
        """Every text the tooltips show while the pointer is on the item."""
        self.editor.call("imgui_hover", {"window": window, "id": item_id})
        self.editor.wait_frames(2)
        return "\n".join(item.get("label") or "" for item in self.items() if item["window"].startswith("##Tooltip"))

    def mark(self, label):
        """What the row's tooltip says of its key: "key", "channel" or "none"."""
        text = self.hover_text("Properties", self.row(label)["id"])
        return "key" if "Key: at the playhead" in text else "channel" if "Key: none at the playhead" in text else "none"

    def drag_slider(self, label, start, end, hold=False):
        """Drags from one fraction of the row's slider to another."""
        rect  = self.row(label)
        point = lambda fraction: [rect["x"] + fraction * rect["width"], rect["center_y"]]
        self.editor.call("mouse_drag", {"from": point(start), "to": point(end), "hold": hold})
        if not hold:
            self.settle()

    def click(self, label):
        self.editor.call("imgui_click", {"window": "Properties", "id": self.row(label)["id"]})
        self.settle()


def run_rows(editor, shots):
    before = set(editor.scene_names())
    editor.call("create_scene")
    editor.wait_idle()
    scene = next(name for name in editor.scene_names() if name not in before)
    rows  = Rows(editor, scene)
    editor.call("create_material", {"scene_name": scene, "name": "Paint"})
    for name in ("First", "Second"):
        editor.call("create_node", {"scene_name": scene, "name": name, "position": [0.0, 0.0, 0.0]})
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Crate", "position": [3.0, 1.0, 0.0], "motion_mode": "dynamic"})
    editor.wait_idle()

    def value(item, name):
        """(effective value, value source, authored value or None)"""
        entries = editor.call("get_item_properties", {"scene_name": scene, "item_name": item})["properties"]
        entry   = next(entry for entry in entries if entry["name"] == name)
        return entry["value"], entry["source"], entry["local"]

    def number(item, name):
        return float(value(item, name)[0])

    def set_value(item, name, new_value):
        editor.call("set_item_property", {"scene_name": scene, "item_name": item, "property": name, "value": new_value})
        editor.wait_idle()

    def playback(**arguments):
        editor.call("animation_playback", arguments)
        editor.wait_frames(2)

    def depth():
        return len(editor.call("get_undo_redo_stack")["undo"])

    def step(tool):
        editor.call(tool)
        rows.settle()

    def key_counts():
        """The number of keys of each channel of the scene's animations, by target and property."""
        animations = editor.call("get_scene_animations", {"scene_name": scene})["animations"]
        return {(channel["target"], channel["property"].split(".")[-1]): channel["keyframes"] for animation in animations for channel in animation["channels"]}

    # Insert Key with no animation, its undo and redo.
    rows.select("Paint")
    set_value("Paint", "metallic", 0.25)
    start = depth()
    check("rows: a row of an unkeyed property has no mark", rows.mark("Metallic") == "none")
    rows.choose("Metallic", "Insert Key", "Create New")
    check("rows: Insert Key makes the animation, the channel and the key in one undo entry",
          (key_counts() == {("Paint", "metallic"): 1}) and (depth() == start + 1), f"{key_counts()} {depth() - start}")
    check("rows: the mark is filled at the key", rows.mark("Metallic") == "key")
    step("undo")
    check("rows: the undo takes the key, the animation and the mark back",
          (key_counts() == {}) and (depth() == start) and (rows.mark("Metallic") == "none"), f"{key_counts()} {depth() - start}")
    step("redo")
    animation = editor.call("get_scene_animations", {"scene_name": scene})["animations"][0]["name"]
    editor.call("set_animation_target", {"animation": animation, "scene_name": scene})
    editor.wait_frames(2)
    check("rows: the redo brings them back", (key_counts() == {("Paint", "metallic"): 1}) and (rows.mark("Metallic") == "key"), str(key_counts()))

    # A second key, 0.75 at 1 s, then no authored value under the curve.
    playback(action="stop")
    set_value("Paint", "metallic", 0.75)
    playback(time=1.0)
    playback(action="stop")
    editor.call("animation_create_key", {"scene_name": scene, "items": ["Paint"], "properties": ["metallic"], "time": 1.0})
    playback(action="stop")
    set_value("Paint", "metallic", None)
    playback(time=0.5)
    pose = number("Paint", "metallic")
    check("rows: the pose at 0.5 s is between the keys, over no authored value", (abs(pose - 0.5) < 0.01) and (value("Paint", "metallic")[2] is None), str(value("Paint", "metallic")))
    check("rows: the mark is hollow between the keys", rows.mark("Metallic") == "channel")
    text = rows.hover_text("Properties", rows.row("Metallic")["id"])
    check("rows: the tooltip names the authored value under the pose", "Authored: 0" in text, text.replace("\n", " | ")[:300])

    # MCP set_item_property writes under the pose.
    start = depth()
    set_value("Paint", "metallic", 0.9)
    check("rows: set_item_property leaves the pose and writes the authored value",
          (number("Paint", "metallic") == pose) and (value("Paint", "metallic")[1] == "animated") and (abs(float(value("Paint", "metallic")[2]) - 0.9) < 1e-6), str(value("Paint", "metallic")))
    step("undo")

    # A slider drag at a paused pose, autokey off.
    start = depth()
    rows.drag_slider("Metallic", 0.5, 0.8, hold=True)
    held = value("Paint", "metallic")
    check("rows: the drag at a paused pose shows its value before the release", (held[1] == "local") and (float(held[0]) > 0.7), str(held))
    editor.call("mouse_release")
    rows.settle()
    edited = value("Paint", "metallic")
    check("rows: the drag is one undo entry and makes no key", (edited == held) and (depth() == start + 1) and (key_counts() == {("Paint", "metallic"): 2}), f"{edited} {depth() - start} {key_counts()}")
    step("undo")
    check("rows: its undo gives back the unset value under the pose", (value("Paint", "metallic")[1:] == ("animated", None)) and (number("Paint", "metallic") == pose) and (depth() == start), str(value("Paint", "metallic")))
    step("redo")
    check("rows: its redo gives the edited value", value("Paint", "metallic") == edited, str(value("Paint", "metallic")))
    step("undo")
    playback(time=0.5)

    # Autokey: the key is in the edit's entry.
    playback(autokey="modified")
    start = depth()
    rows.drag_slider("Metallic", 0.5, 0.9)
    keyed = number("Paint", "metallic")
    check("rows: an autokeyed drag is one undo entry with one key", (keyed > 0.8) and (depth() == start + 1) and (key_counts() == {("Paint", "metallic"): 3}), f"{keyed} {depth() - start} {key_counts()}")
    check("rows: the mark is filled at the new key", rows.mark("Metallic") == "key")
    playback(time=0.0)
    first = number("Paint", "metallic")
    check("rows: the mark follows the playhead", rows.mark("Metallic") == "key")
    playback(time=0.25)
    check("rows: the mark is hollow off the keys", rows.mark("Metallic") == "channel")
    playback(time=0.5)
    check("rows: the curve has the edited value at the playhead", (number("Paint", "metallic") == keyed) and (abs(first - 0.25) < 0.01), f"{number('Paint', 'metallic')} {first}")
    step("undo")
    check("rows: one undo takes the key and the edit back",
          (number("Paint", "metallic") == pose) and (value("Paint", "metallic")[2] is None) and (key_counts() == {("Paint", "metallic"): 2}) and (rows.mark("Metallic") == "channel"),
          f"{value('Paint', 'metallic')} {key_counts()}")
    step("redo")
    check("rows: one redo brings both back", (number("Paint", "metallic") == keyed) and (key_counts() == {("Paint", "metallic"): 3}) and (rows.mark("Metallic") == "key"), f"{value('Paint', 'metallic')} {key_counts()}")
    start = depth()
    rows.choose("Metallic", "Remove Key")
    check("rows: Remove Key is one undo entry and leaves the channel", (key_counts() == {("Paint", "metallic"): 2}) and (depth() == start + 1) and (rows.mark("Metallic") == "channel"), f"{key_counts()} {depth() - start}")
    step("undo")
    step("undo")

    # While the animation plays (at speed 0, so the pose stands still) an edit writes the value under the pose.
    playback(autokey="off", time=0.5, speed=0.0, action="play")
    start = depth()
    rows.drag_slider("Metallic", 0.5, 0.2)
    playing = value("Paint", "metallic")
    check("rows: a drag while the animation plays writes the authored value under the pose",
          (float(playing[0]) == pose) and (playing[1] == "animated") and (float(playing[2]) < 0.3) and (depth() == start + 1), f"{playing} {depth() - start}")
    step("undo")
    check("rows: its undo gives back the unset value", value("Paint", "metallic")[2] is None, str(value("Paint", "metallic")))
    playback(autokey="modified")
    rows.drag_slider("Metallic", 0.5, 0.2)
    playing = value("Paint", "metallic")
    check("rows: an autokeyed drag while the animation plays keys the edited value",
          (playing[0] == playing[2]) and (float(playing[0]) < 0.3) and (key_counts() == {("Paint", "metallic"): 3}) and (depth() == start + 1), f"{playing} {key_counts()}")
    step("undo")
    playback(autokey="off", action="pause", speed=1.0, time=0.5)

    # Reset to default, a one-click commit.
    set_value("Paint", "metallic", 0.9)
    start = depth()
    rows.choose("Metallic", "Reset to default")
    check("rows: Reset to default at a paused pose shows the default", (value("Paint", "metallic")[1:] == ("default", None)) and (depth() == start + 1), str(value("Paint", "metallic")))
    step("undo")
    check("rows: its undo gives back the authored value under the pose", (number("Paint", "metallic") == pose) and (value("Paint", "metallic")[1:] == ("animated", "0.9")), str(value("Paint", "metallic")))
    step("undo")
    playback(time=0.5)

    # The three marks: Metallic hollow, Reflectance filled, the other rows without one.
    editor.call("animation_create_key", {"scene_name": scene, "items": ["Paint"], "properties": ["reflectance"], "time": 0.5})
    editor.wait_frames(2)
    check("rows: two rows have their own marks", (rows.mark("Metallic"), rows.mark("Reflectance")) == ("channel", "key"))
    if shots:
        os.makedirs(shots, exist_ok=True)
        editor.call("capture_screenshot", {"path": os.path.abspath(os.path.join(shots, "rows_marks.png"))})
    rows.open_menu("Reflectance")
    removal = rows.entry("Remove Key")
    check("rows: Remove Key is disabled on the only key of a channel", removal["status"]["disabled"], str(removal["status"]))
    rows.close_menu()
    start = depth()
    rows.choose("Reflectance", "Remove Channel")
    check("rows: Remove Channel is one undo entry", (("Paint", "reflectance") not in key_counts()) and (depth() == start + 1) and (rows.mark("Reflectance") == "none"), f"{key_counts()} {depth() - start}")
    step("undo")
    check("rows: its undo brings the channel and the mark back", (key_counts().get(("Paint", "reflectance")) == 1) and (rows.mark("Reflectance") == "key"), str(key_counts()))
    rows.choose("Reflectance", "Show in Animation Window")
    if shots:
        editor.call("capture_screenshot", {"path": os.path.abspath(os.path.join(shots, "rows_window.png"))})
    rows.open_menu("Name")
    insert = rows.entry("Insert Key")
    reason = rows.hover_text(insert["window"], insert["id"]) if insert else ""
    check("rows: Insert Key of a property that takes none is disabled, with the reason as its tooltip", (insert is not None) and insert["status"]["disabled"] and ("takes no key" in reason), f"{insert} {reason}"[:400])
    rows.close_menu()

    # A checkbox on two items.
    playback(time=0.0)
    editor.call("animation_create_key", {"scene_name": scene, "items": ["First", "Second"], "properties": ["visible"], "time": 0.0})
    playback(time=0.5)
    rows.select("First", "Second")
    check("rows: the combined row of two keyed items has a hollow mark", rows.mark("Visible") == "channel")
    visible = lambda: [value(name, "visible") for name in ("First", "Second")]
    posed   = visible()
    start   = depth()
    rows.click("Visible")
    check("rows: a checkbox at a paused pose edits every item in one undo entry", ([v[:2] for v in visible()] == [("false", "local")] * 2) and (depth() == start + 1), f"{visible()} {depth() - start}")
    step("undo")
    check("rows: its undo gives every item its unset value back", [v[2] for v in visible()] == [v[2] for v in posed] == [None, None], str(visible()))
    playback(time=0.5, autokey="modified")
    rows.click("Visible")
    counts = key_counts()
    check("rows: an autokeyed checkbox keys every item in the same entry",
          ([v[0] for v in visible()] == ["false"] * 2) and (counts[("First", "visible")] == 2) and (counts[("Second", "visible")] == 2) and (depth() == start + 1), f"{visible()} {counts} {depth() - start}")
    check("rows: the mark is filled when every item has the key", rows.mark("Visible") == "key")
    step("undo")
    check("rows: one undo takes both keys back", (key_counts()[("First", "visible")] == 1) and (visible() == posed), f"{visible()} {key_counts()}")
    set_value("First", "visible", False)
    playback(time=0.5)
    rows.select("First")
    start = depth()
    rows.click("Visible")
    check("rows: an autokeyed checkbox from the pose back to the authored value is keyed",
          (value("First", "visible") == ("false", "animated", "false")) and (key_counts()[("First", "visible")] == 2) and (depth() == start + 1), f"{value('First', 'visible')} {key_counts()} {depth() - start}")
    step("undo")
    check("rows: its undo leaves the authored value and shows the pose", (value("First", "visible") == ("true", "animated", "false")) and (key_counts()[("First", "visible")] == 1), str(value("First", "visible")))
    playback(autokey="off")

    # A node with a body: the physics plan's Q5.
    editor.call("select_items", {"scene_name": scene, "paths": ["Crate"]})
    editor.wait_frames(3)
    rows.open_group("Local Transform")
    start = depth()
    rows.open_menu("Translation.z")
    insert = rows.entry("Insert Key")
    check("rows: Insert Key on a node with a body is disabled", insert["status"]["disabled"], str(insert["status"]))
    rows.close_menu()
    rows.choose("Translation.z", "Remove Body and Insert Key")
    bodies = [entry["name"] for entry in editor.call("get_item_properties", {"scene_name": scene, "item_name": "Crate"})["properties"] if (entry["name"] == "Node_physics.motion_mode") and entry["local"]]
    check("rows: Remove Body and Insert Key is one undo entry", (key_counts().get(("Crate", "translation")) == 1) and (bodies == []) and (depth() == start + 1), f"{key_counts()} {bodies} {depth() - start}")
    step("undo")
    check("rows: its undo takes the key back", ("Crate", "translation") not in key_counts(), str(key_counts()))

    check_rows_authored_values(editor, scene, rows, value, set_value, playback, depth, step)

    # A transform row: the adoption of one component leaves the rest of the pose, and a drag back to its start leaves all of it.
    set_value("First", "translation", "4 0 0")
    editor.call("animation_create_key", {"scene_name": scene, "items": ["First"], "time": 0.0})
    playback(action="stop")
    set_value("First", "translation", "0 0 0")
    set_value("First", "scale", "2 2 2")
    rows.select("First")
    rows.open_group("Local Transform")
    playback(time=0.5)
    transform = lambda: [value("First", name) for name in ("translation", "rotation", "scale")]
    posed     = transform()
    check("rows: the transform rows show the pose over the authored transform", posed[0] == ("4 0 0", "animated", "0 0 0"), str(posed))
    drag  = rows.row("Translation.x")
    point = [drag["center_x"], drag["center_y"]]
    start = depth()
    moves = [{"type": "mouse_move", "x": point[0] + dx, "y": point[1], "dx": step_dx, "dy": 0.0, "frame": frame}
             for frame, dx, step_dx in ((4, 10.0, 10.0), (5, 20.0, 10.0), (8, 10.0, -10.0), (9, 0.0, -10.0))]
    editor.call("inject_input_events", {"events": [
        {"type": "mouse_move", "x": point[0], "y": point[1], "dx": 0.0, "dy": 0.0, "frame": 0},
        {"type": "mouse_button", "x": point[0], "y": point[1], "button": "left", "pressed": True, "frame": 2}] + moves + [
        {"type": "mouse_button", "x": point[0], "y": point[1], "button": "left", "pressed": False, "frame": 12}]})
    rows.settle()
    check("rows: a drag that ends where it began records nothing and leaves the pose", (transform() == posed) and (depth() == start), f"{transform()} {depth() - start}")
    editor.call("mouse_drag", {"from": point, "to": [point[0] + 60.0, point[1]]})
    rows.settle()
    moved = transform()
    check("rows: a translation drag at a paused pose adopts the translation alone",
          (moved[0][1] == "local") and (float(moved[0][0].split()[0]) > 4.0) and (moved[1:] == posed[1:]) and (depth() == start + 1), f"{moved} {depth() - start}")
    step("undo")
    check("rows: its undo gives the authored transform back", [v[2] for v in transform()] == [v[2] for v in posed], str(transform()))
    playback(action="stop")
    check("rows: the stop leaves the authored transform", [v[0] for v in transform()] == [v[2] for v in posed], str(transform()))
    # Create an empty animation through the Hierarchy and explicitly key it while another is the edit target.
    for tree in editor.call("get_editor_references")["item_trees"]:
        title = tree["label"]
        if title.startswith("Scene Hierarchy"):
            editor.call("set_window_visibility", {"title": title, "visible": True, "focus": True})
            editor.wait_frames(3)
            hierarchy_row = next((item for item in rows.items(title) if item.get("display_label") == "First"), None)
            if hierarchy_row is not None:
                break
    else:
        raise RuntimeError("no Scene Hierarchy window shows First")
    start = depth()
    editor.call("imgui_click", {"window": hierarchy_row["window"], "id": hierarchy_row["id"], "button": "right"})
    rows.settle()
    rows.choose_entries("Create", "Animation")

    def animations():
        return editor.call("get_scene_animations", {"scene_name": scene})["animations"]

    created = next(item for item in animations() if item["name"] != animation)
    check("rows: Hierarchy Create Animation adds an empty animation in one undo entry",
          (created["channels"] == []) and (depth() == start + 1), str(animations()))
    step("undo")
    check("rows: undo removes the empty animation", all(item["id"] != created["id"] for item in animations()))
    step("redo")
    editor.call("set_window_visibility", {"title": "Properties", "visible": True, "focus": True})
    rows.select("Paint")
    start = depth()
    rows.choose("Metallic", "Insert Key", created["name"])
    keyed = next(item for item in animations() if item["id"] == created["id"])
    check("rows: Insert Key can target another animation in one undo entry",
          ([(c["target"], c["keyframes"]) for c in keyed["channels"]] == [("Paint", 1)]) and (depth() == start + 1), str(keyed))
    step("undo")
    check("rows: undo removes the chosen animation's key and keeps the animation",
          next(item for item in animations() if item["id"] == created["id"])["channels"] == [])
    step("redo")

    editor.call("set_animation_target", {"animation": created["name"], "scene_name": scene})
    editor.call("select_items", {"scene_name": scene, "ids": [created["id"]]})
    rows.settle()
    def playback_bounds():
        state = editor.call("animation_playback", {"scene_name": scene})
        return state["start_time"], state["end_time"]

    editor.call("animation_create_key", {"scene_name": scene, "items": ["Paint"], "properties": ["metallic"], "time": 12.0})
    rows.settle()
    late_key = next(item for item in animations() if item["id"] == created["id"])
    check("rows: a late key leaves the default playback range fixed",
          (late_key["end_time"] == 12.0) and (playback_bounds() == (0.0, 10.0)), str(late_key))
    step("undo")
    rows.open_group("Animation")
    start = depth()
    for label, seconds in (("Start Time", "0.5"), ("End Time", "2.5")):
        editor.call("imgui_click", {"window": "Properties", "id": rows.row(label)["id"], "modifiers": IMGUI_CTRL})
        editor.call("type_text", {"text": seconds})
        editor.call("key_press", {"key": "enter"})
        rows.settle()

    check("rows: editing Start and End Time updates the preview range in two undo entries",
          (playback_bounds() == (0.5, 2.5)) and (depth() == start + 2), str(playback_bounds()))
    check("rows: editing the preview range preserves the keys",
          next(item for item in animations() if item["id"] == created["id"])["channels"] == keyed["channels"])
    step("undo")
    check("rows: undo restores the default end time", playback_bounds() == (0.5, 10.0), str(playback_bounds()))
    step("redo")
    check("rows: redo restores the authored end time", playback_bounds() == (0.5, 2.5), str(playback_bounds()))
    editor.call("animation_create_key", {"scene_name": scene, "items": ["Paint"], "properties": ["metallic"], "time": 3.0})
    rows.settle()
    keyed = next(item for item in animations() if item["id"] == created["id"])
    check("rows: a key beyond End Time extends only the stored key range",
          (keyed["end_time"] == 3.0) and (playback_bounds() == (0.5, 2.5)), str(keyed))
    check("rows: Properties displays read-only first and last key time rows",
          all(rows.row(label)["status"]["disabled"] for label in ("First Key Time", "Last Key Time")))
    editor.call("set_window_visibility", {"title": "Animation", "visible": True, "focus": True})
    rows.settle()
    strip_end = next(item for item in rows.items("Animation") if item.get("label") == "##timeline_end")
    start = depth()
    editor.call("imgui_click", {"window": "Animation", "id": strip_end["id"], "modifiers": IMGUI_CTRL})
    editor.call("type_text", {"text": "4"})
    editor.call("key_press", {"key": "enter"})
    rows.settle()
    check("rows: the Animation strip edits the same End Time in one undo entry",
          (number(created["name"], "end_time") == 4.0) and (playback_bounds() == (0.5, 4.0)) and (depth() == start + 1),
          str(playback_bounds()))
    editor.call("set_window_visibility", {"title": "Properties", "visible": True, "focus": True})
    rows.select("Paint")
    ids = {item["id"] for item in animations()}
    start = depth()
    rows.choose("Metallic", "Insert Key", "Create New")
    new_animations = [item for item in animations() if item["id"] not in ids]
    check("rows: Create New makes a separate animation even with an edit target",
          (len(new_animations) == 1) and (len(new_animations[0]["channels"]) == 1) and (depth() == start + 1), str(new_animations))
    editor.close(scene)
    check_marks_after_scene_close(editor)


def check_rows_authored_values(editor, scene, rows, value, set_value, playback, depth, step):
    """The entries that write what an item authors: Add Property under a pose, and the expression entries on a selection."""
    # Holder holds the intensity for the lights below it: 4, with a pose of 10 over it; Inner inherits both.
    editor.call("create_node", {"scene_name": scene, "name": "Holder", "position": [0.0, 0.0, 0.0]})
    editor.wait_idle()
    editor.call("create_node", {"scene_name": scene, "name": "Inner", "parent_node_name": "Holder", "position": [0.0, 0.0, 0.0]})
    set_value("Holder", "Light.intensity", 10.0)
    editor.call("animation_create_key", {"scene_name": scene, "items": ["Holder"], "properties": ["Light.intensity"], "time": 0.0})
    playback(action="stop")
    set_value("Holder", "Light.intensity", 4.0)
    playback(time=0.0)
    check("rows: the holder shows the pose over its authored value", value("Holder", "Light.intensity") == ("10", "animated", "4"), str(value("Holder", "Light.intensity")))
    rows.select("Inner")
    start = depth()
    editor.call("imgui_click", {"window": "Properties", "id": rows.row("Add Property")["id"]})
    editor.wait_frames(3)
    editor.call("type_text", {"text": "light.intensity"})
    editor.wait_frames(3)
    entry = rows.entry("Light.intensity  (Intensity)")
    editor.call("imgui_click", {"window": entry["window"], "id": entry["id"]})
    rows.settle()
    check("rows: Add Property under an inherited pose adds the authored value", (value("Inner", "Light.intensity") == ("4", "local", "4")) and (depth() == start + 1), str(value("Inner", "Light.intensity")))
    playback(action="stop")

    for name, text in (("Quarter", "0.25"), ("Most", "0.75")):
        editor.call("create_material", {"scene_name": scene, "name": name})
        editor.wait_idle()
        editor.call("set_item_property", {"scene_name": scene, "item_name": name, "property": "metallic", "expression": text})
        editor.wait_idle()
    metallic = lambda: [value(name, "metallic") for name in ("Quarter", "Most")]
    driven   = metallic()
    rows.select("Quarter", "Most")
    start = depth()
    rows.choose("= Metallic", "Remove expression")
    check("rows: Remove expression leaves each selected item its own result",
          (metallic() == [("0.25", "local", "0.25"), ("0.75", "local", "0.75")]) and (depth() == start + 1), f"{metallic()} {depth() - start}")
    rows.choose("Metallic", "Edit as expression")
    check("rows: Edit as expression starts each selected item from its own value",
          (metallic() == [("0.25", "expression", "0.25"), ("0.75", "expression", "0.75")]) and (depth() == start + 2), f"{metallic()} {depth() - start}")
    step("undo")
    step("undo")
    check("rows: their undo gives each item its expression back", metallic() == driven, str(metallic()))


def check_marks_after_scene_close(editor):
    """An animation outlives the scene of its targets: no light made after the close is taken for the one that died."""
    def create_scene():
        before = set(editor.scene_names())
        editor.call("create_scene")
        editor.wait_idle()
        return next(name for name in editor.scene_names() if name not in before)

    def create_light(scene, name):
        editor.call("create_light", {"scene_name": scene, "name": name, "type": "point", "position": [0.0, 1.0, 0.0], "color": [1.0, 1.0, 1.0], "intensity": 4.0, "range": 9.0, "cast_shadow": False})
        editor.wait_idle()

    closing = create_scene()
    staying = create_scene()
    create_light(closing, "Lamp")
    editor.call("animation_create_key", {"scene_name": closing, "items": ["Lamp"], "properties": ["intensity"], "time": 0.0})
    editor.wait_idle()
    # A pasted animation keeps its targets, so the copy is an animation of one scene on an item of the other.
    animation = editor.call("get_scene_animations", {"scene_name": closing})["animations"][0]
    editor.call("clipboard_copy_nodes", {"scene_name": closing, "node_ids": [animation["id"]]})
    editor.call("clipboard_paste", {"scene_name": staying})
    editor.wait_idle()
    copy = editor.call("get_scene_animations", {"scene_name": staying})["animations"][0]["name"]
    editor.call("set_animation_target", {"animation": copy, "scene_name": staying})
    editor.wait_frames(2)
    rows = Rows(editor, closing)
    rows.select("Lamp")
    check("rows: an item shows the marks of the animation its own scene plays", rows.mark("Intensity") == "key")
    # The marks of the staying scene are read once before the close, so they know the light that dies.
    rows.select()
    create_light(staying, "Before")
    before_close = Rows(editor, staying)
    before_close.select("Before")
    check("rows: an item the animation does not name has no mark", before_close.mark("Intensity") == "none")
    # Nothing else keeps the light alive past the close: the clipboard and the undo stack let go of it.
    editor.call("create_node", {"scene_name": staying, "name": "Other", "position": [0.0, 0.0, 0.0]})
    editor.wait_idle()
    other = editor.call("get_node_details", {"scene_name": staying, "node_name": "Other"})["id"]
    editor.call("clipboard_copy_nodes", {"scene_name": staying, "node_ids": [other]})
    rows.select()
    editor.call("clear_undo_history")
    editor.close(closing)
    editor.wait_frames(4)
    rows  = Rows(editor, staying)
    marks = []
    for index in range(12): # one of them gets the memory of the light that died
        create_light(staying, f"New {index}")
        rows.select(f"New {index}")
        marks.append(rows.mark("Intensity"))
    check("rows: no light made after the close of the targets' scene has a mark", marks == ["none"] * len(marks), str(marks))
    editor.close(staying)


def run_window(editor, shots):
    before = set(editor.scene_names())
    editor.call("create_scene")
    editor.wait_idle()
    scene = next(name for name in editor.scene_names() if name not in before)
    editor.call("create_material", {"scene_name": scene, "name": "Paint"})
    editor.call("create_light", {"scene_name": scene, "name": "Lamp", "type": "spot"})
    editor.call("create_node", {"scene_name": scene, "name": "Mover", "position": [0.0, 0.0, 0.0]})
    editor.wait_idle()
    for item, properties in (("Lamp", ["color", "intensity"]), ("Mover", ["visible", "translation"]), ("Paint", ["base_color"])):
        editor.call("animation_create_key", {"scene_name": scene, "items": [item], "properties": properties, "time": 0.0})
    editor.wait_idle()
    animation = editor.call("get_scene_animations", {"scene_name": scene})["animations"][0]
    editor.call("set_animation_target", {"animation": animation["name"], "scene_name": scene})
    editor.wait_frames(3)
    animation = editor.call("get_scene_animations", {"scene_name": scene})["animations"][0]
    channels = {(c["target"], c["property"].split(".")[-1]): c for c in animation["channels"]}
    summary = json.dumps({" ".join(key): (c["label"], c["component_names"], c["interpolation_modes"]) for key, c in channels.items()})
    check("window: the five channels exist", len(channels) == 5, summary)
    color, intensity = channels.get(("Lamp", "color")), channels.get(("Lamp", "intensity"))
    visible, material = channels.get(("Mover", "visible")), channels.get(("Paint", "base_color"))
    translation = next((c for key, c in channels.items() if key[0] == "Mover" and key[1] != "visible"), None)
    check("window: a light color is labelled by its owner and named r g b", (color is not None) and (color["label"] == "Lamp Light.color") and (color["component_names"] == ["r", "g", "b"]), summary)
    check("window: a material color is labelled by its owner and named r g b",
          (material is not None) and (material["label"] == "Paint Material.base_color") and (material["component_names"] == ["r", "g", "b"]), summary)
    check("window: a scalar has no component name, and its menu offers the three modes",
          (intensity is not None) and (intensity["label"] == "Lamp Light.intensity") and (intensity["component_names"] == []) and (intensity["interpolation_modes"] == ["Step", "Linear", "Cubic Spline"]), summary)
    check("window: a bool channel is labelled by its owner and its menu offers STEP alone",
          (visible is not None) and visible["label"] == "Mover Item_base.visible" and (visible["component_names"] == []) and (visible["interpolation_modes"] == ["Step"]) and (visible["interpolation"] == "Step"), summary)
    check("window: a transform channel stays readable and is named x y z",
          (translation is not None) and (translation["label"] == "Mover Translation") and (translation["component_names"] == ["x", "y", "z"]), summary)
    if shots:
        os.makedirs(shots, exist_ok=True)
        editor.call("capture_screenshot", {"path": os.path.abspath(os.path.join(shots, "window_channels.png"))})
    check_window_scenes(editor, scene)
    editor.close(scene)


def check_window_scenes(editor, first):
    """The transport drives the scene of the target and names it; a key button turns the window to the scene it keyed."""
    before = set(editor.scene_names())
    editor.call("create_scene")
    editor.wait_idle()
    second = next(name for name in editor.scene_names() if name not in before)
    editor.call("create_node", {"scene_name": second, "name": "Other", "position": [0.0, 0.0, 0.0]})
    editor.wait_idle()

    def items():
        return editor.call("get_imgui_items", {"window": "Animation", "limit": 5000})["items"]

    def press(found):
        editor.call("imgui_click", {"window": found["window"], "id": found["id"]})
        editor.wait_frames(2)
        editor.wait_idle()

    def button(*labels):
        return next(item for item in items() if item.get("label") in labels)

    def state(scene):
        return editor.call("animation_playback", {"scene_name": scene})["state"]

    check("window: no scene but the target's has a playback", [entry["scene"] for entry in editor.call("get_editor_references")["scene_animations"]] == [first])
    editor.call("animation_playback", {"scene_name": first, "action": "play", "looping": True})
    editor.call("select_items", {"scene_name": second, "paths": ["Other"]})
    editor.wait_frames(3)
    press(button("+ Key"))
    target     = editor.call("get_editor_references")["animation_window"]
    animations = editor.call("get_scene_animations", {"scene_name": second})["animations"]
    check("window: + Key in another scene keys that scene's new animation and targets it",
          (len(animations) == 1) and (target is not None) and (target["uid"] == animations[0]["id"]), f"{target} {len(animations)}")
    check("window: the first scene plays on", state(first) == "playing", state(first))
    press(button("\U000f04db", "Stop (seek to start)"))
    check("window: Stop stops the scene of the target alone", (state(first), state(second)) == ("playing", "stopped"), f"{state(first)} {state(second)}")
    editor.call("animation_playback", {"scene_name": first, "action": "stop"})
    editor.close(second)


class Posed:
    """A scene whose items author one value and show another while their animation is paused."""

    def __init__(self, editor):
        before = set(editor.scene_names())
        editor.call("create_scene")
        editor.wait_idle()
        self.editor = editor
        self.scene  = next(name for name in editor.scene_names() if name not in before)

    def value(self, item, name):
        """(effective value, value source, authored value or None)"""
        entries = self.editor.call("get_item_properties", {"scene_name": self.scene, "item_name": item})["properties"]
        entry   = next(entry for entry in entries if entry["name"] == name)
        return entry["value"], entry["source"], entry["local"]

    def transform(self, item):
        return [self.value(item, name) for name in ("translation", "rotation", "scale")]

    def set_value(self, item, name, value):
        self.editor.call("set_item_property", {"scene_name": self.scene, "item_name": item, "property": name, "value": value})
        self.editor.wait_idle()

    def playback(self, **arguments):
        self.editor.call("animation_playback", arguments)
        self.editor.wait_frames(3)

    def key(self, item, name, *times_and_values):
        """Keys the values and leaves the item with the one it authors now."""
        authored = self.value(item, name)[2]
        for time, value in times_and_values:
            if self.editor.call("get_scene_animations", {"scene_name": self.scene})["animations"]:
                self.playback(action="stop")
            self.set_value(item, name, value)
            self.editor.call("animation_create_key", {"scene_name": self.scene, "items": [item], "properties": [name], "time": time})
        self.playback(action="stop")
        self.set_value(item, name, authored)

    def select(self, *paths):
        self.editor.call("select_items", {"scene_name": self.scene, "paths": list(paths)})
        self.editor.wait_frames(3)

    def depth(self):
        return len(self.editor.call("get_undo_redo_stack")["undo"])

    def step(self, *tools):
        for tool in tools:
            self.editor.call(tool)
            self.settle()

    def settle(self):
        self.editor.wait_frames(3)
        self.editor.wait_idle()


def numbers(text):
    return [float(v) for v in re.findall(r"-?\d+(?:\.\d+)?(?:e[-+]?\d+)?", str(text))]


def run_adoption(editor):
    import curve_verify as cv        # noqa: E402
    import level_tools_verify as ltv  # noqa: E402
    posed  = Posed(editor)
    scene  = posed.scene
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Mover", "position": [0.0, 1.0, 0.0], "motion_mode": "none"})
    for name in ("First", "Second"):
        editor.call("create_light", {"scene_name": scene, "name": name, "type": "point", "position": [0.0, 4.0, 0.0], "color": [1.0, 1.0, 1.0], "intensity": 4.0, "range": 9.0, "cast_shadow": False})
    editor.wait_idle()
    turned = "0.7071068 0 0.7071068 0"
    posed.key("Mover", "translation", (0.0, "1 1 0"), (1.0, "3 1 0"))
    posed.key("Mover", "rotation",    (0.0, turned))
    posed.key("Mover", "scale",       (0.0, "2 2 2"))
    posed.key("First",  "intensity", (0.0, 10.0))
    posed.key("Second", "intensity", (0.0, 20.0))
    cv.frame_camera(editor, scene, [2.0, 4.0, 9.0], [2.0, 1.0, 0.0], [[0.0, 0.0, 0.0], [5.0, 2.0, 0.0]])
    viewport = cv.viewport_of(editor, scene)
    cv.choose_move_tool(editor, viewport)
    transform = lambda: posed.transform("Mover")
    authored  = transform()
    check_adoption_gizmo(editor, posed, viewport, ltv, transform, authored)
    check_adoption_mcp(editor, posed, transform, authored)
    check_adoption_rows(editor, posed)
    check_adoption_camera(editor, posed, cv)
    check_paused_skew_and_cut(editor, posed, cv)
    editor.close(scene)
    check_adoption_refused_entry(editor)


def check_adoption_gizmo(editor, posed, viewport, ltv, transform, authored):
    base = lambda state: [v[2] for v in state]

    # Selecting and scrubbing.
    start = posed.depth()
    posed.select("Mover")
    for time in (0.25, 1.0, 0.5):
        posed.playback(time=time)
    pose = transform()
    check("adoption: a selected node shows the pose over its authored transform", ([v[1] for v in pose] == ["animated"] * 3) and (pose[0][0] == "2 1 0") and (base(pose) == base(authored)), str(pose))
    posed.playback(action="stop")
    check("adoption: selecting a keyed node and scrubbing leaves the authored transform and records nothing", (transform() == authored) and (posed.depth() == start), f"{transform()} {posed.depth() - start}")
    anchor = editor.call("get_transform_state")["anchor_frame"]["translation"]
    check("adoption: the gizmo follows the node to its authored place at the stop", max(abs(a - b) for a, b in zip(anchor, numbers(authored[0][0]))) < 1e-4, str(anchor))
    posed.playback(time=0.5)

    # A gizmo drag, its undo and redo, at the pose and after a stop.
    ltv.gizmo_drag(editor, viewport, ltv.TRANSLATE_X, [1.0, 0.0, 0.0])
    posed.settle()
    edited = transform()
    check("adoption: a gizmo drag at a paused pose moves the node from the pose in one undo entry",
          (edited[0][1] == "local") and (numbers(edited[0][0])[0] > 2.5) and (posed.depth() == start + 1), f"{edited} {posed.depth() - start}")
    check("adoption: the drag leaves the pose and the authored values it did not edit", edited[1:] == pose[1:], str(edited))
    posed.step("undo")
    check("adoption: its undo gives the authored transform back and shows the pose again", transform() == pose, str(transform()))
    posed.step("redo")
    check("adoption: its redo shows the edit again", transform() == edited, str(transform()))
    posed.playback(time=0.25)
    sought = transform()
    check("adoption: a seek after the edit samples the clip over it", (sought[0][:2] == ("1.5 1 0", "animated")) and (base(sought) == base(edited)), str(sought))
    posed.step("undo")
    check("adoption: an undo after the seek shows the pose at the playhead", (transform()[0][0] == "1.5 1 0") and (base(transform()) == base(authored)), str(transform()))
    posed.step("redo")
    check("adoption: a redo after the seek shows the edit", transform()[0] == edited[0], str(transform()))
    posed.playback(action="stop")
    stopped = transform()
    check("adoption: after the stop the node holds the edit", (stopped[0] == edited[0]) and (stopped[1:] == authored[1:]), str(stopped))
    posed.step("undo")
    check("adoption: an undo after the stop leaves no layer behind", transform() == authored, str(transform()))
    posed.step("redo")
    check("adoption: a redo after the stop leaves no layer behind", transform() == stopped, str(transform()))
    posed.step("undo")
    posed.playback(time=0.5)

    # Given up: Escape, the cancel tool, and a drag back to its start.
    ltv.gizmo_drag(editor, viewport, ltv.TRANSLATE_X, [1.0, 0.0, 0.0], hold=True)
    held = transform()
    editor.call("key_press", {"key": "escape"})
    editor.wait_frames(2)
    cancelled = transform()
    editor.call("mouse_release")
    posed.settle()
    check("adoption: the held drag shows its step", (held[0][1] == "local") and (numbers(held[0][0])[0] > 2.5), str(held))
    check("adoption: Escape gives the pose and the authored transform back and records nothing", (cancelled == pose) and (transform() == pose) and (posed.depth() == start), f"{cancelled} {transform()} {posed.depth() - start}")
    editor.call("drag_selection", {"translation": [0.0, 0.0, 1.0], "frames": 3, "release": False})
    editor.call("cancel_transform_drag")
    posed.settle()
    check("adoption: cancel_transform_drag does the same for a scripted drag", (transform() == pose) and (posed.depth() == start), f"{transform()} {posed.depth() - start}")
    editor.call("drag_selection", {"translation": [0.0, 0.0, 1.0], "frames": 3, "release": False})
    editor.call("drag_selection", {"action": "move", "translation": [0.0, 0.0, 0.0]})
    editor.call("drag_selection", {"action": "release"})
    posed.settle()
    check("adoption: a drag back to its start leaves the pose and records nothing", (transform() == pose) and (posed.depth() == start), f"{transform()} {posed.depth() - start}")
    editor.call("drag_selection", {"translation": [0.0, 0.0, 1.0], "frames": 3, "release": False})
    posed.playback(time=1.0)
    editor.call("drag_selection", {"action": "release"})
    posed.settle()
    sought = transform()
    posed.step("undo")
    check("adoption: a seek during a drag changes neither the edit nor its undo",
          (numbers(sought[0][0]) == [2.0, 1.0, 1.0]) and (posed.depth() == start) and (base(transform()) == base(authored)), f"{sought} {transform()} {posed.depth() - start}")
    posed.playback(time=0.5)

    # The numeric fields of the Transform window, through the tool that shares their path.
    editor.call("transform_selection", {"space": "local", "translation": [2.0, 1.0, 5.0]})
    posed.settle()
    check("adoption: a numeric translation adopts the translation alone", (transform()[0] == ("2 1 5", "local", "2 1 5")) and (transform()[1:] == pose[1:]) and (posed.depth() == start + 1), str(transform()))
    posed.step("undo")
    check("adoption: its undo shows the pose again", transform() == pose, str(transform()))
    editor.call("transform_selection", {"space": "local", "translation": [2.0, 1.0, 0.0]})
    posed.settle()
    check("adoption: a numeric edit that keeps the value records nothing", (transform() == pose) and (posed.depth() == start), str(transform()))

    # While the animation plays, standing still at speed 0, the edit goes under the pose.
    posed.playback(time=0.5, speed=0.0, action="play")
    editor.call("drag_selection", {"translation": [0.0, 0.0, 1.0], "frames": 4})
    posed.settle()
    playing = transform()
    check("adoption: a drag while the animation plays writes the translation under the pose in one undo entry",
          ([v[:2] for v in playing] == [v[:2] for v in pose]) and (numbers(playing[0][2]) == [2.0, 1.0, 1.0]) and (base(playing)[1:] == base(authored)[1:]) and (posed.depth() == start + 1), f"{playing} {posed.depth() - start}")
    posed.step("undo")
    check("adoption: its undo gives the authored transform back under the pose", transform() == pose, str(transform()))
    posed.playback(action="pause", speed=1.0, time=0.5)

    # Autokey: the key of the edited component is in the drag's entry, paused and playing.
    keys = lambda: {c["property"]: c["keyframes"] for a in editor.call("get_scene_animations", {"scene_name": posed.scene})["animations"] for c in a["channels"] if c["target"] == "Mover"}
    before = keys()
    for mode, arguments in (("paused", {}), ("playing", {"speed": 0.0, "action": "play"})):
        posed.playback(autokey="modified", **arguments)
        editor.call("drag_selection", {"translation": [0.0, 0.0, 1.0], "frames": 4})
        posed.settle()
        keyed = transform()
        check(f"adoption: an autokeyed drag while {mode} keys the edited translation alone in one undo entry",
              (numbers(keyed[0][0]) == [2.0, 1.0, 1.0]) and (base(keyed)[1:] == base(authored)[1:]) and (keys() == dict(before, translation=before["translation"] + 1)) and (posed.depth() == start + 1), f"{keyed} {before} {keys()} {posed.depth() - start}")
        posed.step("undo")
        check(f"adoption: its undo takes the key and the edit back while {mode}", (transform() == pose) and (keys() == before), f"{transform()} {keys()}")
    posed.playback(autokey="off", action="pause", speed=1.0, time=0.5)

    # A command that writes the transform of the selected node.
    posed.step("Geometry.ResetTransform")
    check("adoption: Reset Transform shows at a paused pose", ([v[0] for v in transform()] == ["0 0 0", "0 0 0 1", "1 1 1"]) and (posed.depth() == start + 1), f"{transform()} {posed.depth() - start}")
    posed.step("undo")
    check("adoption: its undo gives the authored transform back and shows the pose again", transform() == pose, str(transform()))


def check_adoption_mcp(editor, posed, transform, authored):
    base = lambda state: [v[2] for v in state]
    posed.select()
    posed.playback(time=0.5)
    pose  = transform()
    start = posed.depth()
    move  = lambda **arguments: editor.call("set_node_transform", dict({"scene_name": posed.scene, "node_name": "Mover"}, **arguments))
    move(space="local", translation=[7.0, 1.0, 0.0])
    posed.settle()
    edited = transform()
    check("adoption: set_node_transform with a local translation adopts the translation alone", (edited[0] == ("7 1 0", "local", "7 1 0")) and (edited[1:] == pose[1:]) and (posed.depth() == start + 1), f"{edited} {posed.depth() - start}")
    posed.step("undo")
    check("adoption: its undo gives the authored transform back and shows the pose again", transform() == pose, str(transform()))
    posed.step("redo")
    check("adoption: its redo shows the edit", transform() == edited, str(transform()))
    posed.step("undo")
    posed.playback(action="stop")
    check("adoption: after its undo and a stop the node holds what it authored", transform() == authored, str(transform()))
    posed.playback(time=0.5)
    move(translation=[7.0, 1.0, 0.0])
    posed.settle()
    check("adoption: a world set adopts the three components", [v[:2] for v in transform()] == [("7 1 0", "local"), (pose[1][0], "local"), (pose[2][0], "local")], str(transform()))
    posed.step("undo")
    check("adoption: the undo of the world set shows the pose again", transform() == pose, str(transform()))
    posed.playback(speed=0.0, action="play")
    move(space="local", translation=[7.0, 1.0, 0.0])
    posed.settle()
    playing = transform()
    check("adoption: a local set while the animation plays writes the supplied component under the pose",
          ([v[:2] for v in playing] == [v[:2] for v in pose]) and (base(playing) == ["7 1 0"] + base(authored)[1:]), str(playing))
    posed.step("undo")
    posed.playback(action="pause", speed=1.0, time=0.5)
    editor.call("physics_play", {"scene_name": posed.scene})
    editor.wait_frames(3)
    refusal = editor.refusal("set_node_transform", {"scene_name": posed.scene, "node_name": "Mover", "translation": [7.0, 1.0, 0.0]})
    editor.call("physics_stop", {"scene_name": posed.scene, "result": "revert"})
    posed.settle()
    check("adoption: a set refused during a physics play leaves the pose and the authored transform", (refusal is not None) and (transform() == pose) and (posed.depth() == start), f"{refusal} {transform()}")


def check_adoption_rows(editor, posed):
    rows = Rows(editor, posed.scene)
    lights = lambda: [posed.value(name, "intensity") for name in ("First", "Second")]
    posed.playback(time=0.0)
    rows.select("First", "Second")
    pose  = lights()
    start = posed.depth()
    rect  = rows.row("Intensity")
    editor.call("mouse_click", {"x": rect["center_x"], "y": rect["center_y"], "modifiers": IMGUI_CTRL})
    editor.wait_frames(2)
    editor.call("key_press", {"key": "a", "modifiers": IMGUI_CTRL})
    editor.call("type_text", {"text": "20"})
    editor.call("key_press", {"key": "enter"})
    posed.settle()
    edited = lights()
    check("adoption: an edit that ends at one light's pose keeps that pose and shows the other light's edit",
          (pose == [("10", "animated", "4"), ("20", "animated", "4")]) and (edited == [("20", "local", "20"), pose[1]]) and (posed.depth() == start + 1), f"{pose} {edited} {posed.depth() - start}")
    posed.step("undo")
    check("adoption: the undo of the row edit shows the pose again", (lights() == pose) and (posed.depth() == start), str(lights()))
    posed.step("redo")
    check("adoption: the redo of the row edit shows the edit", lights() == edited, str(lights()))
    posed.playback(action="stop")
    posed.step("undo")
    check("adoption: the undo of the row edit after a stop leaves no layer behind", [v[:2] for v in lights()] == [("4", "local")] * 2, str(lights()))


def check_paused_skew_and_cut(editor, posed, cv):
    scene = {"scene_name": posed.scene}
    details = lambda name: editor.call("get_node_details", dict(scene, node_name=name))
    editor.call("create_node", dict(scene, name="Offset Parent", position=[12.0, 0.0, 0.0]))
    posed.settle()
    editor.call("create_node", dict(scene, name="Nested", parent_node_name="Offset Parent", position=[15.0, 2.0, 0.0]))
    posed.settle()
    original = details("Nested")
    posed.key("Nested", "translation", (0.0, "4 2 0"), (1.0, "6 2 0"))
    posed.select("Offset Parent/Nested")
    posed.playback(time=0.25)
    editor.call("transform_selection", {"space": "local", "skew": [0.25, 0.0, 0.0]})
    posed.settle()
    changed = details("Nested")["local_transform"]["skew"]
    posed.playback(time=0.75)
    posed.step("undo")
    after = details("Nested")["local_transform"]
    check("adoption: undo restores skew while a later key pose is visible",
          (changed == [0.25, 0.0, 0.0]) and (after["skew"] == original["local_transform"]["skew"]) and
          (after["translation"] == [5.5, 2.0, 0.0]), f"{changed} -> {after}")
    posed.step("redo")
    check("adoption: redo restores the skew under the pose", details("Nested")["local_transform"]["skew"] == changed)
    posed.step("undo")

    viewport = cv.viewport_of(editor, posed.scene)
    x, y = viewport["x"] + 0.5 * viewport["width"], viewport["y"] + 0.5 * viewport["height"]
    editor.call("mouse_click", {"x": x, "y": y})
    posed.select("Offset Parent/Nested")
    posed.playback(time=0.75)
    editor.call("key_press", {"key": "x", "modifiers": ["ctrl"]})
    posed.settle()
    nodes = editor.call("get_scene_nodes", scene)["nodes"]
    check("adoption: Cut removes the posed child", all(node["name"] != "Nested" for node in nodes))
    posed.playback(action="stop")
    editor.call("clipboard_paste", scene)
    posed.settle()
    pasted = details("Nested Copy")
    check("adoption: Paste puts the cut child's authored transform in world space",
          pasted["world_transform"] == original["world_transform"], str(pasted["world_transform"]))


def check_adoption_camera(editor, posed, cv):
    """The camera of the viewport: what the fly camera reads back from a pose, its motion and the orthographic zoom."""
    viewport = cv.viewport_of(editor, posed.scene)
    camera   = viewport["camera_path"].split("/")[-1]
    x, y     = viewport["x"] + 0.5 * viewport["width"], viewport["y"] + 0.5 * viewport["height"]
    posed.select()
    posed.key(camera, "translation", (0.0, "0 2 12"))
    for name, value in (("ortho_width", 8.0), ("ortho_height", 6.0)):
        posed.set_value(camera, name, value)
    posed.key(camera, "ortho_width", (0.0, 20.0))
    editor.call("mouse_wheel", {"x": x, "y": y, "dy": 0.0})  # the fly camera takes the hovered viewport's camera
    editor.wait_frames(4)
    authored = posed.transform(camera)
    posed.playback(time=0.0)
    editor.wait_frames(10)
    pose = posed.transform(camera)
    check("adoption: the viewport's camera at a pose keeps its authored transform", (pose[0][:2] == ("0 2 12", "animated")) and ([v[2] for v in pose] == [v[2] for v in authored]), f"{authored} {pose}")

    # The wheel of a perspective view is the camera's own motion.
    start = posed.depth()
    posed.playback(speed=0.0, action="play")
    editor.call("mouse_wheel", {"x": x, "y": y, "dy": 2.0})
    editor.wait_frames(30)
    playing = posed.transform(camera)
    check("adoption: camera motion while the animation plays leaves the pose", playing[0][:2] == pose[0][:2], str(playing))
    base_move = max(abs(a - b) for a, b in zip(numbers(playing[0][2]), numbers(authored[0][2])))
    check("adoption: the camera base moves from its authored position", 0.01 < base_move < 4.0, f"{authored} -> {playing}")
    posed.playback(action="stop", speed=1.0)
    posed.set_value(camera, "translation", authored[0][2])
    posed.set_value(camera, "rotation", authored[1][2])
    posed.playback(time=0.0)
    start = posed.depth()
    editor.call("mouse_wheel", {"x": x, "y": y, "dy": 2.0})
    editor.wait_frames(30)
    moved = posed.transform(camera)
    check("adoption: camera motion at a paused pose moves the camera from the pose and records nothing",
          (moved[0][1] == "local") and (moved[0][0] != pose[0][0]) and (max(abs(a - b) for a, b in zip(numbers(moved[0][0]), [0.0, 2.0, 12.0])) < 4.0) and (posed.depth() == start), f"{moved} {posed.depth() - start}")

    posed.playback(action="stop")
    posed.set_value(camera, "projection_type", "Orthographic")
    size = lambda: [posed.value(camera, name) for name in ("ortho_width", "ortho_height")]
    posed.playback(speed=0.0, action="play")
    start = size()
    editor.call("mouse_wheel", {"x": x, "y": y, "dy": 1.0})
    posed.settle()
    playing = size()
    check("adoption: the orthographic zoom while the animation plays scales the authored width under the pose",
          (start[0] == ("20", "animated", "8")) and (playing[0][:2] == start[0][:2]) and (abs(float(playing[0][2]) - 7.2) < 1e-3) and (abs(float(playing[1][2]) - 5.4) < 1e-3), f"{start} {playing}")
    posed.playback(action="pause", speed=1.0, time=0.0)
    editor.call("mouse_wheel", {"x": x, "y": y, "dy": 1.0})
    posed.settle()
    paused = size()
    check("adoption: the orthographic zoom at a paused pose scales the width it shows", (paused[0][1] == "local") and (abs(float(paused[0][0]) - 18.0) < 1e-3), str(paused))
    posed.playback(action="stop")


def check_adoption_refused_entry(editor):
    """A kit wall whose floor cannot fit the move: the entry is refused after it ran in part."""
    posed = Posed(editor)
    scene = posed.scene
    floor = editor.call("level_create_layout", {"scene_name": scene, "name": "Ground", "position": [0.0, 0.0, 0.0], "pattern": {"kind": "floor"}})
    editor.wait_idle()
    for k in range(4):
        wall = editor.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": "architecture.wall", "name": f"Wall {k}", "connect": {"connector": "base", "to_piece_id": floor["id"], "to_connector": f"edge_{k}"}}]})["pieces"][0]
        editor.wait_idle()
    posed.set_value("Wall 3", "Node_physics.motion_mode", None)  # a keyed node has no body
    posed.key("Wall 3", "scale", (0.0, "1 1 1"))
    posed.playback(time=0.0)
    pose     = posed.transform("Wall 3")
    start    = posed.depth()
    position = wall["position"]
    far_away = [position[0] * -4.0, position[1], position[2] * -4.0]
    refusal  = editor.refusal("set_node_transform", {"scene_name": scene, "node_name": "Wall 3", "translation": far_away, "rotation_xyzw": wall["rotation_xyzw"]})
    posed.settle()
    check("adoption: a set whose entry is refused leaves the pose and the authored transform",
          (refusal is not None) and ("cannot fit" in refusal) and (pose[2][1] == "animated") and (posed.transform("Wall 3") == pose) and (posed.depth() == start), f"{refusal} {pose} {posed.transform('Wall 3')} {posed.depth() - start}")
    posed.playback(action="stop")
    editor.close(scene)


def check_sequence_ruler(editor, posed, animation):
    """The ruler of the curve canvas is in the time of the animation: a scrub there puts the sequence where the edit clip plays that time."""
    scene = posed.scene
    editor.call("set_window_visibility", {"title": "Animation", "visible": True, "focus": True})
    posed.playback(scene_name=scene, source="sequence")
    editor.call("sequence_edit", {"scene_name": scene, "action": "edit_clip", "clip": 1, "speed": 2.0})
    posed.playback(scene_name=scene, edit_clip=1)
    editor.call("set_animation_target", {"animation": animation, "scene_name": scene})
    editor.wait_frames(3)
    frame = next(item for item in editor.call("get_imgui_items", {"window": "Animation", "limit": 5000})["items"] if item.get("label") in ("\U000f0ef6", "Frame visible curves (Home)"))
    editor.call("imgui_click", {"window": frame["window"], "id": frame["id"]})
    editor.wait_frames(3)

    def scrub(start, end, hold=False):
        canvas = next(item for item in editor.call("get_imgui_items", {"window": "Animation", "limit": 5000})["items"] if item.get("label") == "curve_canvas")
        point  = lambda fraction: [canvas["x"] + fraction * canvas["width"], canvas["y"] + 6.0]
        editor.call("mouse_drag", {"from": point(start), "to": point(end), "hold": hold})
        editor.wait_frames(2)
        return editor.call("animation_playback", {"scene_name": scene})

    state  = scrub(0.5, 0.6)
    inside = (state["source"], state["time"], state["edit_time"])
    before = scrub(0.5, 0.001)["time"]
    after  = scrub(0.5, 0.999)["time"]
    posed.playback(scene_name=scene, edit_clip=None)  # the window shows the animation of the edit clip without making it the source
    posed.playback(scene_name=scene, source=animation)
    local = scrub(0.5, 0.6)["time"]  # the same place in the preview, whose time is that of the animation
    check("sequence: a scrub on the curve canvas seeks to where the edit clip plays that time",
          (inside[0] == "sequence") and (0.2 < local < 0.9) and (inside[2] is not None) and (abs(inside[2] - local) < 1e-5) and (abs(inside[1] - (3.0 + local / 2.0)) < 1e-5), f"{inside} {local}")
    check("sequence: a scrub past the clip stops at its ends", (before, after) == (3.0, 3.5), f"{before} {after}")
    posed.playback(scene_name=scene, source="sequence")
    posed.playback(scene_name=scene, edit_clip=None, time=1.5)
    posed.step("undo")


def run_sequence(editor, shots):
    log_start = len(editor.read_log())
    posed     = Posed(editor)
    scene     = posed.scene
    for name in ("Mover", "Other"):
        editor.call("create_node", {"scene_name": scene, "name": name, "position": [0.0, 0.0, 0.0]})
    editor.wait_idle()
    posed.key("Mover", "translation", (0.0, "0 0 0"), (1.0, "4 0 0"))
    animation = editor.call("get_scene_animations", {"scene_name": scene})["animations"][0]["name"]
    for start in (1.0, 3.0):
        editor.call("sequence_edit", {"scene_name": scene, "action": "place_clip", "animation": animation, "start": start})
    editor.wait_idle()
    read  = lambda: editor.call("get_scene_sequence", {"scene_name": scene})
    clips = lambda: read()["sequence"]["clips"]
    x     = lambda item: numbers(posed.value(item, "translation")[0])[0]

    rows = Rows(editor, scene)
    editor.call("select_items", {"scene_name": scene, "ids": [read()["sequence"]["id"]]})
    editor.wait_frames(3)
    rows.click("Play Sequence")
    check("sequence: the row makes the sequence the source, stopped", (read()["playback"]["source"], read()["playback"]["state"]) == ("sequence", "stopped"), str(read()["playback"]))
    posed.playback(scene_name=scene, time=1.5)
    check("sequence: the paused scene shows the clip", abs(x("Mover") - 2.0) < 1e-4, str(x("Mover")))
    rows.open_group("Clip")
    if shots:
        os.makedirs(shots, exist_ok=True)
        editor.call("capture_screenshot", {"path": os.path.abspath(os.path.join(shots, "sequence_rows.png"))})

    depth = posed.depth()
    rect  = rows.row("Start")
    point = lambda pixels: [rect["center_x"] + pixels, rect["center_y"]]
    editor.call("mouse_drag", {"from": point(0), "to": point(20), "hold": True})
    editor.wait_frames(2)
    held, pose = clips()[0]["start"], x("Mover")
    check("sequence: a drag of Start moves the clip and the paused pose while it runs", (held > 1.0) and (abs(pose - 4.0 * max(0.0, 1.5 - held)) < 1e-3), f"{held} {pose}")
    editor.call("mouse_drag", {"from": point(20), "to": point(-20), "hold": False})
    posed.settle()
    moved = clips()[0]["start"]
    check("sequence: the finished drag is one undo entry", (moved != 1.0) and (posed.depth() == depth + 1), f"{moved} {posed.depth() - depth}")
    posed.step("undo")
    check("sequence: its undo gives the place and the pose back", (clips()[0]["start"] == 1.0) and (abs(x("Mover") - 2.0) < 1e-4), f"{clips()[0]['start']} {x('Mover')}")
    editor.call("mouse_drag", {"from": point(0), "to": point(400), "steps": 80})
    posed.settle()
    end = clips()[0]["end"]
    check("sequence: a drag into the neighbour stops before it", 2.0 < end <= 3.0, str(end))
    posed.step("undo")

    check_sequence_ruler(editor, posed, animation)

    # The keys of the windows: queued entries, made inside the ImGui iteration.
    def press(label):
        found = next(item for item in editor.call("get_imgui_items", {"window": "Animation", "limit": 5000})["items"] if item.get("label") == label)
        editor.call("imgui_click", {"window": found["window"], "id": found["id"]})
        posed.settle()

    editor.call("set_animation_target", {"scene_name": scene})  # shows no animation; the source stays
    editor.call("set_window_visibility", {"title": "Animation", "visible": True, "focus": True})
    editor.call("set_item_property", {"scene_name": scene, "item_id": read()["sequence"]["id"], "property": "end_time", "value": 8.0})
    posed.settle()
    posed.select("Other")
    depth = posed.depth()
    press("+ Key")
    made = clips()
    check("sequence: + Key places a new animation in a clip at the playhead, in one entry, and that clip takes the next keys",
          (len(made) == 3) and (made[2]["start"] == made[2]["end"] == 1.5) and (posed.depth() == depth + 1) and (read()["playback"] == dict(read()["playback"], source="sequence", edit_clip=2)), f"{made[2:]} {read()['playback']}")
    target = editor.call("get_editor_references")["animation_window"]
    check("sequence: the window shows the animation it keyed", (target is not None) and (target["uid"] == made[2]["animation_id"]), str(target))
    posed.playback(scene_name=scene, time=5.5)
    editor.call("set_node_transform", {"scene_name": scene, "node_name": "Other", "space": "local", "translation": [6.0, 0.0, 0.0]})  # adopts the pose
    posed.settle()
    press("+ Key")
    grown = clips()
    check("sequence: the next + Key past the end extends the clip in the entry of the key", (grown[2]["end"] == 5.5) and (grown[2]["source_out"] == 4.0) and (posed.depth() == depth + 3), f"{grown[2]} {posed.depth() - depth}")
    posed.playback(scene_name=scene, time=3.5)
    check("sequence: the pose between the keys", abs(x("Other") - 3.0) < 1e-3, str(x("Other")))
    editor.call("set_window_visibility", {"title": "Properties", "visible": True, "focus": True})
    editor.wait_frames(3)
    rows.select("Other")
    rows.open_group("Local Transform")
    marks = []
    for time in (3.5, 5.5, 0.5):
        posed.playback(scene_name=scene, time=time)
        marks.append(rows.mark("Translation.x"))
    check("sequence: the key mark follows the time of the clip, and shows no key outside it", marks == ["channel", "key", "channel"], str(marks))
    posed.step("undo")
    check("sequence: the undo of the key takes the longer clip back", clips()[2]["end"] == 1.5, str(clips()[2]))

    posed.playback(scene_name=scene, action="play")
    editor.close(scene)
    report = []
    for _ in range(240):
        if report:
            break
        editor.wait_frames(5)
        report = [line for line in editor.read_log()[log_start:].splitlines() if ("scene-close" in line) and (f"'{scene}'" in line)]
    check("sequence: the close of the playing scene releases all its items", bool(report) and all("scene-close check: all" in line for line in report), "\n".join(report))
    errors = [line for line in editor.read_log()[log_start:].splitlines() if "] [E] [" in line]
    check("sequence: the group logs no error", not errors, "\n".join(errors))


class Timeline:
    """The Timeline window of one scene, driven through the input tools; positions come from its items and its range."""

    def __init__(self, editor, scene):
        self.editor = editor
        self.scene  = scene

    def items(self):
        return self.editor.call("get_imgui_items", {"window": "Timeline", "limit": 5000})["items"]

    def item(self, *labels, index=0):
        found = [item for item in self.items() if item.get("label") in labels]
        if len(found) <= index:
            raise RuntimeError(f"no item {labels} in the Timeline window")
        return found[index]

    def settle(self):
        self.editor.wait_frames(3)
        self.editor.wait_idle()

    def press(self, *labels, index=0, **arguments):
        found = self.item(*labels, index=index)
        self.editor.call("imgui_click", dict({"window": found["window"], "id": found["id"]}, **arguments))
        self.settle()

    def read(self):
        return self.editor.call("get_scene_sequence", {"scene_name": self.scene})

    def selected(self):
        return self.read()["timeline"]["selected_clips"]

    def range(self):
        view = self.read()["timeline"]
        return view["time_min"], view["time_max"]

    def playback(self):
        return self.editor.call("animation_playback", {"scene_name": self.scene})

    def point(self, time, track=None):
        """The pixel of a time on a track, or on the ruler."""
        items  = self.items()
        canvas = next(item for item in items if item.get("label") == "timeline_ruler")
        low, high = self.range()
        x = canvas["x"] + canvas["width"] * (time - low) / (high - low)
        return [x, canvas["center_y"] if track is None else [item for item in items if item.get("label") == "M"][track]["center_y"]]

    def click(self, time, track, **arguments):
        x, y = self.point(time, track)
        self.editor.call("mouse_click", dict({"x": x, "y": y}, **arguments))
        self.settle()

    def drag(self, start, end, **arguments):
        self.editor.call("mouse_drag", dict({"from": start, "to": end}, **arguments))
        self.editor.wait_frames(2)

    def wheel(self, point, amount):
        self.editor.call("inject_input_events", {"events": [{"type": "mouse_wheel", "pointer_x": point[0], "pointer_y": point[1], "x": 0.0, "y": amount}]})
        self.editor.wait_frames(2)


def find_viewport_title(editor, scene):
    return next(entry for entry in editor.call("get_viewports")["viewports"] if entry["scene"] == scene)["title"]


def lay_out_windows(editor, viewport, *placements):
    """Shows the viewport and the placements; the pointer crosses the viewport, so the Timeline window shows its scene."""
    editor.call("set_window_layout", {"placements": [{"window": viewport}, *placements]})
    editor.wait_frames(4)
    rect = next(entry for entry in editor.call("get_viewports")["viewports"] if entry["title"] == viewport)
    editor.call("inject_input_events", {"events": [{"type": "mouse_move", "x": rect["x"] + rect["width"] / 2, "y": rect["y"] + rect["height"] / 2}]})
    editor.wait_frames(3)


def make_animations(posed, *animations):
    """Two seconds of linear keys per (animation, item, property, value at the end), on new nodes; the ids by name."""
    editor, scene = posed.editor, posed.scene
    for name in dict.fromkeys(item for _, item, _, _ in animations):
        editor.call("create_node", {"scene_name": scene, "name": name, "position": [0.0, 0.0, 0.0]})
    editor.wait_idle()
    ids = {}
    for name, item, prop, last in animations:
        editor.call("set_animation_target", {"scene_name": scene})
        first = "1 1 1" if prop == "scale" else "0 0 0"
        for time, value in ((0.0, first), (2.0, last)):
            posed.set_value(item, prop, value)
            editor.call("animation_create_key", {"scene_name": scene, "items": [item], "properties": [prop], "time": time})
            posed.playback(action="stop")
        posed.set_value(item, prop, first)
        entry = next(a for a in editor.call("get_scene_animations", {"scene_name": scene})["animations"] if a["id"] not in ids.values())
        editor.call("set_item_property", {"scene_name": scene, "item_id": entry["id"], "property": "name", "value": name})
        ids[name] = entry["id"]
    posed.settle()
    return ids


def run_timeline(editor, shots):
    log_start = len(editor.read_log())
    posed     = Posed(editor)
    scene     = posed.scene
    timeline  = Timeline(editor, scene)

    def shot(name):
        if shots:
            os.makedirs(shots, exist_ok=True)
            editor.call("capture_screenshot", {"path": os.path.abspath(os.path.join(shots, name))})

    viewport = find_viewport_title(editor, scene)
    layout   = lambda *placements: lay_out_windows(editor, viewport, *placements)

    def edit(action, **arguments):
        editor.call("sequence_edit", dict({"scene_name": scene, "action": action}, **arguments))
        posed.settle()

    def one_entry(label, depth):
        check(f"timeline: {label} is one undo entry", posed.depth() == depth + 1, str(posed.depth() - depth))

    layout({"window": "Timeline", "target": viewport, "direction": "down", "fraction": 0.25})
    shot("timeline_empty.png")
    depth = posed.depth()
    timeline.press("Create Sequence")
    made = timeline.read()["sequence"]
    check("timeline: the button of an empty scene makes a sequence with a track", (made is not None) and ([track["name"] for track in made["tracks"]] == ["Track 1"]), str(made))
    one_entry("the sequence the button makes", depth)
    timeline.press("+ Track")
    check("timeline: + Track adds a track", [track["name"] for track in timeline.read()["sequence"]["tracks"]] == ["Track 1", "Track 2"])
    edit("add_track", name="Props")

    animations = make_animations(posed, ("Walk", "Mover", "translation", "4 0 0"), ("Grow", "Other", "scale", "3 3 3"), ("Spin", "Third", "translation", "0 2 0"), ("Gone", "Third", "scale", "2 2 2"))
    edit("place_clip", animation="Walk", track=0, start=0.0)                                                         # 0
    edit("place_clip", animation="Walk", track=0, start=3.0, source_in=0.5, source_out=1.5, name="Walk trimmed", before="release", after="release")  # 1
    edit("place_clip", animation="Walk", track=0, start=5.0, direction="reverse", name="Walk back", before="release")  # 2
    edit("place_clip", animation="Grow", track=1, start=0.5, speed=2.0, repeat_count=3.0, name="Grow x3", after="release")  # 3
    edit("place_clip", animation="Grow", track=1, start=4.5, muted=True, name="Grow muted")                           # 4
    edit("place_clip", animation="Gone", track=2, start=1.0)                                                         # 5
    edit("place_clip", animation="Spin", track=2, start=4.0)                                                         # 6
    editor.call("select_items", {"scene_name": scene, "ids": [animations["Gone"]]})
    editor.call("delete_selected_scene_items", {"scene_name": scene})
    posed.settle()
    editor.call("set_item_property", {"scene_name": scene, "item_id": timeline.read()["sequence"]["id"], "property": "end_time", "value": 8.0})
    posed.settle()
    check("timeline: the clip of the deleted animation is missing", timeline.read()["sequence"]["clips"][5]["animation"] is None)
    timeline.press("\U000f0ef6", "Frame the sequence (Home)")

    # While the preview is the source a clip is selected, and the choice for the keys waits for the transport.
    posed.playback(scene_name=scene, source="Walk", time=1.0)
    timeline.click(5.5, 2)
    state = timeline.playback()
    check("timeline: a click selects a clip while the scene previews an animation, which goes on",
          (timeline.selected(), state["source"], state["time"], timeline.read()["playback"]["edit_clip"]) == ([6], "animation", 1.0, None), f"{timeline.selected()} {state}")
    shot("timeline_preview.png")
    timeline.press("\U000f040a", "Play the sequence")
    state = timeline.playback()
    check("timeline: Play makes the sequence the source, and the selected clip takes the keys",
          (state["source"], state["state"], state["edit_clip"], state["animation"]) == ("sequence", "playing", 6, "Spin"), str(state))
    timeline.press("\U000f03e4", "Pause")
    paused = timeline.playback()
    check("timeline: Pause keeps the time", (paused["state"] == "paused") and (paused["time"] > 0.0) and (timeline.playback()["time"] == paused["time"]), str(paused))
    timeline.press("\U000f04db", "Stop (the scene shows its authored values)")
    state = timeline.playback()
    check("timeline: Stop rewinds", (state["state"], state["time"], posed.value("Mover", "translation")[1]) == ("stopped", 0.0, "local"), str(state))
    timeline.press("\U000f04ad", "To end")
    at_end = timeline.playback()["time"]
    timeline.press("\U000f04ae", "To start")
    check("timeline: to end and to start", (at_end, timeline.playback()["time"]) == (8.0, 0.0), str(at_end))

    timeline.drag(timeline.point(0.5), timeline.point(1.0), hold=True)
    scrubbed, x = timeline.playback()["time"], numbers(posed.value("Mover", "translation")[0])[0]
    check("timeline: a scrub on the ruler moves the playhead and the pose while it runs", (abs(scrubbed - 1.0) < 0.02) and (abs(x - 2.0 * scrubbed) < 1e-3), f"{scrubbed} {x}")
    timeline.drag(timeline.point(1.0), timeline.point(3.5))
    check("timeline: the scrub ends at the release", abs(timeline.playback()["time"] - 3.5) < 0.02, str(timeline.playback()["time"]))

    # Selection, and the clip that takes the keys.
    edit_clip = lambda: timeline.read()["playback"]["edit_clip"]
    timeline.click(3.5, 0)
    check("timeline: a click selects the clip under the pointer alone, and it takes the keys", (timeline.selected(), edit_clip()) == ([1], 1), f"{timeline.selected()} {edit_clip()}")
    timeline.click(1.0, 1, modifiers=IMGUI_CTRL)
    check("timeline: Ctrl adds a clip, and the first keeps the keys", (timeline.selected(), edit_clip()) == ([1, 3], 1), f"{timeline.selected()} {edit_clip()}")
    timeline.click(3.5, 0, modifiers=IMGUI_CTRL)
    check("timeline: Ctrl takes a clip out, and the one left takes the keys", (timeline.selected(), edit_clip()) == ([3], 3), f"{timeline.selected()} {edit_clip()}")
    timeline.click(7.6, 2)
    check("timeline: a click beside the clips selects none, and none takes the keys", (timeline.selected(), edit_clip()) == ([], None), f"{timeline.selected()} {edit_clip()}")
    timeline.drag(timeline.point(7.6, 1), timeline.point(4.6, 2))
    check("timeline: a box selects the clips it touches", (sorted(timeline.selected()), edit_clip()) == ([4, 6], None), f"{timeline.selected()} {edit_clip()}")
    timeline.click(3.5, 0)
    shot("timeline_wide.png")

    ids        = [item["id"] for item in timeline.items() if item["id"] != 0]
    duplicates = [item.get("label") for item in timeline.items() if (item["id"] != 0) and (ids.count(item["id"]) > 1)]
    check("timeline: every item of the window has an id of its own", not duplicates, str(duplicates))

    # The view.
    framed = timeline.range()
    point  = timeline.point(2.0, 0)
    timeline.wheel(point, 3.0)
    zoomed = timeline.range()
    after  = timeline.point(2.0, 0)
    check("timeline: the wheel zooms in around the cursor", ((zoomed[1] - zoomed[0]) < 0.8 * (framed[1] - framed[0])) and (abs(after[0] - point[0]) < 1.0), f"{framed} {zoomed} {point} {after}")
    timeline.drag(point, [point[0] + 60, point[1]], button="middle")
    panned = timeline.range()
    check("timeline: a middle drag pans", (panned[0] < zoomed[0]) and (abs((panned[1] - panned[0]) - (zoomed[1] - zoomed[0])) < 1e-3), f"{zoomed} {panned}")
    timeline.drag(point, [point[0] - 30, point[1]], button="right")
    check("timeline: a right drag pans", timeline.range()[0] > panned[0], str(timeline.range()))
    editor.call("key_press", {"key": "home"})
    editor.wait_frames(3)
    check("timeline: Home frames the sequence", timeline.range() == framed, f"{timeline.range()} {framed}")
    check("timeline: zoom and pan change no selection", timeline.selected() == [1], str(timeline.selected()))

    # A short dock keeps the ruler interactive and the hidden selection safe.
    depth = posed.depth()
    wide_width = timeline.item("timeline_ruler")["width"]
    layout({"window": "Timeline", "target": viewport, "direction": "down", "fraction": 0.045})
    labels = {item.get("label") for item in timeline.items()}
    check("timeline: a short dock shows only the full-width ruler",
          (timeline.item("timeline_ruler")["width"] > wide_width) and labels.isdisjoint({"##time", "+ Track", "timeline_canvas", "Start", "* Start"}), str(labels))
    timeline.drag(timeline.point(0.5), timeline.point(1.0))
    check("timeline: the slim ruler scrubs the sequence", abs(timeline.playback()["time"] - 1.0) < 0.02, str(timeline.playback()["time"]))
    shot("timeline_slim.png")
    editor.call("key_press", {"key": "delete"})
    timeline.settle()
    check("timeline: Delete leaves the hidden clip alone", (timeline.selected(), posed.depth()) == ([1], depth))
    timeline.wheel(timeline.point(1.0), 3.0)
    check("timeline: the slim ruler zooms", timeline.range() != framed)
    editor.call("key_press", {"key": "home"})
    timeline.settle()
    check("timeline: Home frames the slim ruler", timeline.range() == framed)
    layout({"window": "Timeline", "target": viewport, "direction": "down", "fraction": 0.25})
    check("timeline: expanding restores the tracks, selection and view",
          timeline.item("timeline_canvas")["status"]["visible"] and (timeline.selected(), timeline.range()) == ([1], framed))

    # Edits: the inspector, the headers and the loop.
    inspector = lambda label: timeline.item(label, "* " + label)
    depth  = posed.depth()
    before = timeline.read()["sequence"]["clips"][1]["start"]
    rect   = inspector("Start")
    timeline.drag([rect["center_x"], rect["center_y"]], [rect["center_x"] + 20, rect["center_y"]])
    posed.settle()
    check("timeline: a drag in the inspector moves the clip", timeline.read()["sequence"]["clips"][1]["start"] > before, str(timeline.read()["sequence"]["clips"][1]["start"]))
    one_entry("the drag in the inspector", depth)
    posed.step("undo")
    check("timeline: its undo gives the start back", timeline.read()["sequence"]["clips"][1]["start"] == before)

    depth = posed.depth()
    timeline.press("Track 2", double=True)
    editor.call("inject_input_events", {"events": [{"type": "text", "utf8_text": "Size"}]})
    editor.call("key_press", {"key": "enter"})
    posed.settle()
    names = lambda: [track["name"] for track in timeline.read()["sequence"]["tracks"]]
    check("timeline: a double-click on the name of a track renames it", names() == ["Track 1", "Size", "Props"], str(names()))
    one_entry("the rename", depth)
    posed.step("undo")
    check("timeline: its undo gives the name back", names() == ["Track 1", "Track 2", "Props"], str(names()))
    timeline.press("Track 2", double=True)
    editor.call("inject_input_events", {"events": [{"type": "text", "utf8_text": "Nothing"}]})
    editor.call("key_press", {"key": "escape"})
    posed.settle()
    check("timeline: Escape gives the rename up", (names()[1] == "Track 2") and (posed.depth() == depth), f"{names()} {posed.depth() - depth}")

    timeline.press("M", index=0)
    muted = lambda: [track["muted"] for track in timeline.read()["sequence"]["tracks"]]
    check("timeline: M mutes the track", muted() == [True, False, False], str(muted()))
    check("timeline: a muted track drives nothing", not any(lane["target"] == "Mover" for lane in timeline.read()["lanes"]))
    one_entry("the mute", depth)
    posed.step("undo")
    check("timeline: its undo unmutes the track", muted() == [False, False, False], str(muted()))
    timeline.press("\U000f0457", "Play once - press to loop")
    check("timeline: the loop button sets the loop of the sequence", timeline.read()["sequence"]["loop"] == "repeat")
    one_entry("the loop", depth)
    posed.step("undo")

    # A structural edit and its undo move the indices of the clips behind it.
    timeline.click(5.5, 2)
    edit("remove_clip", clip=0)
    check("timeline: the selection follows a removed clip before it", (timeline.selected(), edit_clip()) == ([5], 5), f"{timeline.selected()} {edit_clip()}")
    posed.step("undo")
    check("timeline: and its undo", (timeline.selected(), edit_clip()) == ([6], 6), f"{timeline.selected()} {edit_clip()}")
    edit("remove_clip", clip=6)
    check("timeline: a removed clip leaves the selection", timeline.selected() == [], str(timeline.selected()))
    posed.step("undo")

    # The double-click, from the preview as well.
    layout({"window": "Timeline", "target": viewport, "direction": "down", "fraction": 0.25})
    posed.playback(scene_name=scene, source="Walk")
    timeline.click(1.0, 1, double=True)
    state   = timeline.playback()
    target  = editor.call("get_editor_references")["animation_window"]
    windows = {window["display_name"]: window for window in editor.call("get_imgui_windows")["windows"]}
    check("timeline: a double-click opens the animation of the clip, which takes the keys",
          (state["source"], state["edit_clip"], (target or {}).get("uid")) == ("sequence", 3, animations["Grow"]) and ("Animation" in windows), f"{state} {target}")

    # While the scene plays physics the transport works and the edits are refused.
    layout({"window": "Timeline", "target": viewport, "direction": "down", "fraction": 0.25})
    editor.call("physics_play", {"scene_name": scene})
    editor.wait_frames(3)
    check("timeline: a physics play disables the edit controls", all(timeline.item(*labels)["status"]["disabled"] for labels in (("M",), ("+ Track",), ("Track 1",), ("\U000f0457",))))
    timeline.press("\U000f04ad", "To end")
    check("timeline: and leaves the transport", timeline.playback()["time"] == 8.0, str(timeline.playback()))
    timeline.click(1.0, 0)
    check("timeline: and the selection", timeline.selected() == [0], str(timeline.selected()))
    editor.call("physics_stop", {"scene_name": scene, "result": "revert"})
    editor.wait_frames(3)

    timeline.press("\U000f04ae", "To start")
    timeline.drag(timeline.point(0.5), timeline.point(1.4))
    timeline.click(5.5, 0)
    layout({"window": "Timeline", "target": viewport, "direction": "right", "fraction": 0.2})
    shot("timeline_narrow.png")
    timeline.click(1.0, 0)
    timeline.click(5.5, 2, modifiers=IMGUI_CTRL)
    layout({"window": "Animation", "target": viewport, "direction": "down", "fraction": 0.25}, {"window": "Timeline", "target": "Animation", "direction": "right", "fraction": 0.5})
    editor.wait_frames(3)
    shot("timeline_beside_animation.png")

    editor.close(scene)
    report = []
    for _ in range(240):
        if report:
            break
        editor.wait_frames(5)
        report = [line for line in editor.read_log()[log_start:].splitlines() if ("scene-close" in line) and (f"'{scene}'" in line)]
    check("timeline: the close of the scene releases all its items", bool(report) and all("scene-close check: all" in line for line in report), "\n".join(report))
    errors = [line for line in editor.read_log()[log_start:].splitlines() if "] [E] [" in line]
    check("timeline: the group logs no error", not errors, "\n".join(errors))


class Timeline_edit:
    """Clips of one scene dragged in its Timeline window."""

    def __init__(self, editor, shots):
        self.editor   = editor
        self.shots    = shots
        self.posed    = Posed(editor)
        self.scene    = self.posed.scene
        self.timeline = Timeline(editor, self.scene)
        self.viewport = find_viewport_title(editor, self.scene)

    def shot(self, name):
        if self.shots:
            os.makedirs(self.shots, exist_ok=True)
            self.editor.call("capture_screenshot", {"path": os.path.abspath(os.path.join(self.shots, name))})

    def edit(self, action, **arguments):
        self.editor.call("sequence_edit", dict({"scene_name": self.scene, "action": action}, **arguments))
        self.posed.settle()

    def clips(self):
        return self.timeline.read()["sequence"]["clips"]

    def drag_state(self):
        return self.timeline.read()["timeline"]["drag"]

    def values(self, clip):
        found = self.clips()[clip]
        return {name: found[name] for name in ("track", "start", "end", "source_in", "source_out", "speed", "repeat_count")}

    def is_at(self, clip, **expected):
        """Each value is the expected one; a time may be off by less than what the pointer tells apart."""
        found = self.values(clip)
        return all(abs(found[name] - value) < (0.5 * self.pixel() if name in ("start", "end", "source_in", "source_out") else 0.01) for name, value in expected.items())

    def pixel(self):
        low, high = self.timeline.range()
        return (high - low) / self.timeline.item("timeline_ruler")["width"]

    def at(self, time, track, offset=0.0):
        x, y = self.timeline.point(time, track)
        return [x + offset, y]

    def edge(self, clip, side, time=None):
        """A pixel on the edge of the clip, or where that pixel goes when the edge goes to `time`."""
        found = self.clips()[clip]
        return self.at(found[side] if time is None else time, found["track"], 2.0 if side == "start" else -2.0)

    def drag(self, start, end, **arguments):
        """A whole drag, or with hold=True up to before its release."""
        self.timeline.drag(start, end, **arguments)
        self.editor.wait_frames(3)

    def release(self):
        self.editor.call("mouse_release")
        self.posed.settle()

    def key(self, key, **arguments):
        self.editor.call("key_press", dict({"key": key}, **arguments))
        self.posed.settle()

    def one_entry(self, label, depth, before, after):
        """The gesture is one undo entry, whose undo and redo give the two arrangements."""
        recorded = self.posed.depth() - depth
        self.posed.step("undo")
        undone = self.clips()
        self.posed.step("redo")
        check(f"timeline-edit: {label} is one undo entry, and its undo and redo give both arrangements",
              (recorded, undone == before, self.clips() == after) == (1, True, True), f"{recorded} {undone == before} {self.clips() == after}")

    def notice(self, part):
        return any(part in str(item.get("label")) for item in self.editor.call("get_imgui_items", {"limit": 5000, "label_contains": part})["items"])

    def menu(self, label):
        return next((item for item in self.editor.call("get_imgui_items", {"limit": 5000})["items"] if (item.get("display_label") == label) and ("Popup" in item["window"])), None)

    def press_menu(self, label):
        found = self.menu(label)
        if found is None:
            raise RuntimeError(f"no menu entry '{label}'")
        self.editor.call("imgui_click", {"window": found["window"], "id": found["id"]})
        self.posed.settle()


def run_timeline_edit(editor, shots):
    log_start = len(editor.read_log())
    view      = Timeline_edit(editor, shots)
    posed, timeline, scene = view.posed, view.timeline, view.scene
    make_animations(posed, ("Walk", "Mover", "translation", "4 0 0"), ("Grow", "Other", "scale", "3 3 3"), ("Spin", "Third", "translation", "0 2 0"))
    hierarchy = None
    trees     = [window["display_name"] for window in editor.call("get_imgui_windows")["windows"] if window["display_name"].startswith("Scene Hierarchy")]
    for name in trees:
        placements = [{"window": "Timeline", "target": view.viewport, "direction": "down", "fraction": 0.3}, {"window": name, "target": view.viewport, "direction": "left", "fraction": 0.2}]
        if editor.refusal("set_window_layout", {"placements": [{"window": view.viewport}, *placements]}):
            continue  # ImGui lists the window of a closed scene too
        lay_out_windows(editor, view.viewport, *placements)
        if any(item.get("label") == "Mover" for item in editor.call("get_imgui_items", {"window": name, "limit": 500})["items"]):
            hierarchy = name
            break

    def row(label):
        return next((item for item in editor.call("get_imgui_items", {"window": hierarchy, "limit": 500})["items"] if item.get("label") == label), None)

    folder = row("Animations")
    editor.call("mouse_click", {"x": folder["x"] + 8.0, "y": folder["center_y"]})
    editor.wait_frames(3)
    source = lambda label: [row(label)["center_x"], row(label)["center_y"]]

    # A drop on the window of a scene without a sequence.
    window = next(entry for entry in editor.call("get_imgui_windows")["windows"] if entry["display_name"] == "Timeline")
    depth  = posed.depth()
    target = [window["x"] + window["width"] / 2, window["y"] + window["height"] / 2]
    view.drag(source("Walk"), target, hold=True)
    view.shot("timeline_drop_first.png")
    check("timeline-edit: an animation over the window makes nothing yet", timeline.read()["sequence"] is None)
    view.release()
    made = timeline.read()
    check("timeline-edit: a drop on a scene without a sequence makes it, with a track and the clip",
          (made["sequence"] is not None) and ([track["name"] for track in made["sequence"]["tracks"]] == ["Track 1"]) and ([(clip["animation"], clip["start"], clip["end"]) for clip in made["sequence"]["clips"]] == [("Walk", 0.0, 2.0)]), str(made["sequence"]))
    check("timeline-edit: that is one undo entry, and the clip is selected", (posed.depth() - depth, timeline.selected()) == (1, [0]), f"{posed.depth() - depth} {timeline.selected()}")
    posed.step("undo")
    check("timeline-edit: its undo takes the sequence out again", timeline.read()["sequence"] is None)
    posed.step("redo")

    editor.call("set_item_property", {"scene_name": scene, "item_id": timeline.read()["sequence"]["id"], "property": "end_time", "value": 12.0})
    view.edit("add_track")
    timeline.press("\U000f0ef6", "Frame the sequence (Home)")

    # Drops on a track, on an occupied place and below the tracks.
    before, depth = view.clips(), posed.depth()
    view.drag(source("Grow"), view.at(2.0, 1, 5.0), hold=True)
    view.shot("timeline_drop_preview.png")
    check("timeline-edit: the preview of a drop edits nothing", (view.clips() == before) and (posed.depth() == depth))
    view.release()
    check("timeline-edit: a drop places a clip on the track under the pointer, snapped to the end of a clip", view.is_at(1, track=1, start=2.0, end=4.0) and (view.clips()[1]["start"] == 2.0), str(view.clips()[1:]))
    view.one_entry("a drop on a track", depth, before, view.clips())
    before, depth = view.clips(), posed.depth()
    view.drag(source("Spin"), view.at(0.6, 0))
    posed.settle()
    check("timeline-edit: a drop on a clip lands at the nearest free place, with the reason in the status bar",
          (view.clips()[2]["start"], view.clips()[2]["track"]) == (2.0, 0) and view.notice("'Spin' and 'Walk' overlap on track 'Track 1'"), str(view.clips()[2:]))
    posed.step("undo")
    view.drag(source("Spin"), view.at(5.0, 1, 0.0)[:1] + [view.at(5.0, 1)[1] + (view.at(5.0, 1)[1] - view.at(5.0, 0)[1])], hold=True)
    view.shot("timeline_drop_new_track.png")
    view.release()
    check("timeline-edit: a drop below the tracks makes a track for it", (len(timeline.read()["sequence"]["tracks"]), view.clips()[2]["track"]) == (3, 2) and view.is_at(2, start=5.0), str(view.clips()[2:]))
    view.one_entry("a drop below the tracks", depth, before, view.clips())
    view.drag(source("Walk"), view.at(8.0, 0), hold=True)
    view.key("escape")
    view.release()
    check("timeline-edit: Escape gives a drop up", len(view.clips()) == 3, str(view.clips()[3:]))

    # A move: the window's canvas drag of A8, the pose and the one entry.
    lay_out_windows(editor, view.viewport, {"window": "Timeline", "target": view.viewport, "direction": "down", "fraction": 0.3})
    view.edit("add_track", name="Free")
    view.edit("edit_clip", clip=0, start=1.0)
    view.edit("edit_clip", clip=1, start=8.0)
    view.edit("edit_clip", clip=2, track=2, start=5.0)
    timeline.press("\U000f0ef6", "Frame the sequence (Home)")
    posed.playback(scene_name=scene, source="sequence", time=3.0)
    pose = lambda: numbers(posed.value("Mover", "translation")[0])[0]
    before, depth = view.clips(), posed.depth()
    view.drag(view.at(2.0, 0), view.at(3.0, 0), hold=True)
    held = view.clips()[0]
    check("timeline-edit: a held drag of the body has moved the clip in the sequence", view.is_at(0, start=2.0, end=4.0) and (view.drag_state() or {}).get("gesture") == "move", f"{held} {view.drag_state()}")
    check("timeline-edit: and the pose at the playhead is that of the moved clip", abs(pose() - 2.0 * (3.0 - held["start"])) < 1e-3, f"{pose()} {held['start']}")
    check("timeline-edit: and no entry is recorded", posed.depth() == depth)
    refusal = editor.refusal("undo", {})
    view.key("z", modifiers=["ctrl"])
    check("timeline-edit: an undo waits for the end of the drag, over MCP with the reason", ("a clip is dragged in the Timeline window" in str(refusal)) and (view.drag_state() is not None) and (posed.depth() == depth), f"{refusal} {view.drag_state()}")
    refusal = editor.refusal("physics_play", {"scene_name": scene})
    check("timeline-edit: so does a physics play", "a clip is dragged in the Timeline window" in str(refusal), str(refusal))
    view.release()
    after = view.clips()
    check("timeline-edit: the release keeps what the drag showed", after[0] == held, f"{after[0]} {held}")
    view.one_entry("a move", depth, before, after)
    posed.step("undo")

    # Escape, and a drag back to its start.
    depth = posed.depth()
    view.drag(view.at(2.0, 0), view.at(5.0, 0), hold=True)
    moved = view.clips() != before
    view.key("escape")
    check("timeline-edit: Escape gives the sequence back in the middle of the drag", moved and (view.clips() == before) and (view.drag_state() is None) and (abs(pose() - 4.0) < 1e-3), f"{moved} {view.drag_state()} {pose()}")
    view.drag(view.at(5.0, 0), view.at(6.0, 0), hold=True)
    view.release()
    check("timeline-edit: what is left of the drag does nothing, and nothing is recorded", (view.clips() == before) and (posed.depth() == depth), str(posed.depth() - depth))
    editor.call("undo")
    posed.settle()
    check("timeline-edit: the undo stack is free again", posed.depth() == depth - 1, str(posed.depth() - depth))
    posed.step("redo")
    view.drag(view.at(2.0, 0), view.at(4.0, 0), hold=True)
    view.drag(view.at(4.0, 0), view.at(2.0, 0), hold=True)
    view.release()
    check("timeline-edit: a drag that ends where it began records nothing", (view.clips() == before) and (posed.depth() == depth), str(posed.depth() - depth))

    # Tracks, an occupied place, snapping.
    depth = posed.depth()
    view.drag(view.at(2.0, 0), view.at(2.0, 3))
    posed.settle()
    after = view.clips()
    check("timeline-edit: a drag to another track keeps the time", (after[0]["track"], after[0]["start"]) == (3, 1.0), str(after[0]))
    view.one_entry("a move to another track", depth, before, after)
    posed.step("undo")

    view.edit("place_clip", animation="Grow", track=0, start=5.0, name="Block", muted=True)  # 3
    before, depth = view.clips(), posed.depth()
    view.drag(view.at(2.0, 0), view.at(5.4, 0), hold=True)
    state = view.drag_state()
    check("timeline-edit: a move into a clip stops at its nearer side and names it",
          view.is_at(0, start=3.0, end=5.0) and ((state or {}).get("blocking_clip") == 3) and view.notice("'Walk' and 'Block' overlap on track 'Track 1'"), f"{view.values(0)} {state}")
    view.shot("timeline_move_blocked.png")
    view.drag(view.at(5.4, 0), view.at(7.4, 0), hold=True)
    check("timeline-edit: and passes it to the other side", view.is_at(0, start=7.0, end=9.0), str(view.values(0)))
    view.drag(view.at(7.4, 0), view.at(10.5, 0), hold=True)
    check("timeline-edit: in the free the refusal goes", ((view.drag_state() or {}).get("blocking_clip", 0) is None) and not view.notice("overlap on track"), str(view.drag_state()))
    view.key("escape")
    view.release()

    near = 5.0 + 5.0 * view.pixel()  # its end is five pixels past the start of Spin, on a track of its own
    view.drag(view.at(2.0, 0), view.at(near - 1.0, 3), hold=True)
    state = view.drag_state()
    check("timeline-edit: an edge near the edge of another clip snaps to it", (abs(view.values(0)["end"] - 5.0) < 1e-5) and (abs(state["snap_time"] - 5.0) < 1e-5), f"{view.values(0)} {state}")
    view.shot("timeline_move_snapped.png")
    view.drag(view.at(near - 1.0, 3), view.at(near - 1.0, 3, 1.0), modifiers=IMGUI_CTRL, hold=True)
    state = view.drag_state()
    check("timeline-edit: Ctrl while dragging gives the snapping up", (view.values(0)["end"] - 5.0 > 3.0 * view.pixel()) and (state["snap_time"] is None) and (len(view.clips()) == len(before)), f"{view.values(0)} {state}")
    view.key("escape")
    view.release()
    posed.playback(scene_name=scene, source="sequence", time=6.31)
    playhead = timeline.playback()["time"]
    view.drag(view.at(2.0, 0), view.at(7.31 + 4.0 * view.pixel(), 3), hold=True)
    check("timeline-edit: the start snaps to the playhead", abs(view.values(0)["start"] - playhead) < 1e-5, f"{view.values(0)} {playhead}")
    view.key("escape")
    view.release()
    timeline.press("\U000f0347", "Snapping is on (Ctrl while dragging inverts)")
    view.drag(view.at(2.0, 0), view.at(near - 1.0, 3), hold=True)
    state = view.drag_state()
    check("timeline-edit: with the button off nothing snaps", state["snap_time"] is None, str(state))
    view.drag(view.at(near - 1.0, 3), view.at(near - 1.0, 3, 1.0), modifiers=IMGUI_CTRL, hold=True)
    check("timeline-edit: and Ctrl snaps", view.drag_state()["snap_time"] == 5.0, str(view.drag_state()))
    view.key("escape")
    view.release()
    timeline.press("\U000f0347", "Snapping is off (Ctrl while dragging inverts)")
    check("timeline-edit: none of these recorded anything", (view.clips() == before) and (posed.depth() == depth), str(posed.depth() - depth))

    # Frames: between the marks a start lands on one thirtieth.
    view.drag(view.at(2.0, 0), view.at(2.55, 3))
    posed.settle()
    start = view.values(0)["start"]
    check("timeline-edit: a start in the free lands on a frame", abs(start * 30.0 - round(start * 30.0)) < 1e-3, str(start))
    posed.step("undo")

    # Edges.
    for name, side, time, expected in (("the end", "end", 2.5, {"start": 1.0, "end": 2.5, "source_in": 0.0, "source_out": 1.5}), ("the start", "start", 1.5, {"start": 1.5, "end": 3.0, "source_in": 0.5, "source_out": 2.0})):
        before, depth = view.clips(), posed.depth()
        view.drag(view.edge(0, side), view.edge(0, side, time))
        posed.settle()
        check(f"timeline-edit: a drag of {name} trims", view.is_at(0, speed=1.0, **expected), str(view.values(0)))
        view.one_entry(f"a trim of {name}", depth, before, view.clips())
        posed.step("undo")
    view.drag(view.edge(0, "end"), view.edge(0, "end", 4.2))
    posed.settle()
    check("timeline-edit: an edge stops at the last key, and nothing is recorded", (view.clips() == before) and (posed.depth() == depth), str(view.values(0)))
    view.edit("edit_clip", clip=0, direction="reverse")
    before, depth = view.clips(), posed.depth()
    view.drag(view.edge(0, "end"), view.edge(0, "end", 2.5))
    posed.settle()
    check("timeline-edit: the end of a reversed clip trims what it plays last", view.is_at(0, start=1.0, end=2.5, source_in=0.5, source_out=2.0), str(view.values(0)))
    view.one_entry("a trim of a reversed clip", depth, before, view.clips())
    posed.step("undo", "undo")
    view.edit("edit_clip", clip=0, repeat_count=1.5)
    view.drag(view.edge(0, "end"), view.edge(0, "end", 5.0 - 5.0 * view.pixel()))
    posed.settle()
    check("timeline-edit: the end of a repeated clip changes the repeats and snaps to a whole one", view.is_at(0, start=1.0, end=5.0, repeat_count=2.0, source_out=2.0), str(view.values(0)))
    posed.step("undo", "undo")

    before, depth = view.clips(), posed.depth()
    view.drag(view.edge(0, "end"), view.edge(0, "end", 2.0), modifiers=["menu"], hold=True)
    check("timeline-edit: an Alt drag of an edge is a retime", (view.drag_state() or {}).get("gesture") == "retime", str(view.drag_state()))
    view.shot("timeline_retime.png")
    view.release()
    check("timeline-edit: it changes the speed and keeps the source range", view.is_at(0, start=1.0, end=2.0, speed=2.0, source_in=0.0, source_out=2.0), str(view.values(0)))
    view.one_entry("a retime", depth, before, view.clips())
    posed.step("undo")

    # A duplicate. Ctrl is down at the press and inverts the snapping only after it was up once.
    view.drag(view.at(2.0, 0), view.at(9.5, 0), modifiers=IMGUI_CTRL, hold=True)
    check("timeline-edit: a Ctrl drag moves a copy", (len(view.clips()) == 5) and (view.clips()[0] == before[0]) and view.is_at(4, track=0, start=8.5) and (timeline.selected() == [4]), f"{view.clips()[4:]} {timeline.selected()}")
    view.key("escape")
    view.release()
    check("timeline-edit: Escape takes the copy away and gives the selection back", (view.clips() == before) and (timeline.selected() == [0]) and (posed.depth() == depth), f"{timeline.selected()} {posed.depth() - depth}")
    view.drag(view.at(2.0, 0), view.at(9.5, 0), modifiers=IMGUI_CTRL)
    posed.settle()
    view.one_entry("a duplicate", depth, before, view.clips())
    posed.step("undo")
    timeline.click(2.0, 0, modifiers=IMGUI_CTRL)
    check("timeline-edit: a Ctrl click without a drag toggles the selection", (len(view.clips()) == 4) and (timeline.selected() == [0]), str(timeline.selected()))

    # Several clips.
    timeline.click(6.0, 2, modifiers=IMGUI_CTRL)
    check("timeline-edit: two clips are selected", sorted(timeline.selected()) == [0, 2], str(timeline.selected()))
    before, depth = view.clips(), posed.depth()
    view.drag(view.at(6.0, 2), view.at(7.0, 2))
    posed.settle()
    after = view.clips()
    check("timeline-edit: the selected clips move together", (abs((after[0]["start"] - before[0]["start"]) - (after[2]["start"] - before[2]["start"])) < 1e-5) and view.is_at(2, start=6.0) and (sorted(timeline.selected()) == [0, 2]), f"{view.values(0)} {view.values(2)}")
    view.one_entry("a move of two clips", depth, before, after)
    posed.step("undo")
    timeline.click(6.0, 2)
    check("timeline-edit: a click on one of several selected clips selects it alone", timeline.selected() == [2], str(timeline.selected()))

    # The menu of a clip.
    posed.playback(scene_name=scene, source="sequence", time=2.0)
    timeline.click(1.5, 0, button="right")
    view.shot("timeline_clip_menu.png")
    before, depth = view.clips(), posed.depth()
    view.press_menu("Split at Playhead")
    after = view.clips()
    check("timeline-edit: Split at Playhead cuts the clip", view.is_at(0, start=1.0, end=2.0, source_out=1.0) and view.is_at(4, start=2.0, end=3.0, source_in=1.0), f"{view.values(0)} {after[4:]}")
    view.one_entry("a split", depth, before, after)
    posed.step("undo")
    for entry, name, value in (("Mute", "muted", True), ("Hold First Pose Before", "before", "release"), ("Hold Last Pose After", "after", "release")):
        timeline.click(1.5, 0, button="right")
        view.press_menu(entry)
        check(f"timeline-edit: the menu entry {entry} sets '{name}'", (view.clips()[0][name] == value) and (posed.depth() == depth + 1), str(view.clips()[0]))
        posed.step("undo")
    timeline.click(1.5, 0, button="right")
    view.press_menu("Delete")
    check("timeline-edit: the menu deletes the clip", [clip["animation"] for clip in view.clips()] == ["Grow", "Spin", "Grow"], str(view.clips()))
    view.one_entry("a delete by the menu", depth, before, view.clips())
    posed.step("undo")
    posed.playback(scene_name=scene, time=4.0)
    timeline.click(1.5, 0, button="right")
    split = view.menu("Split at Playhead")
    check("timeline-edit: a split is offered only where the clip plays", (split is not None) and split["status"]["disabled"], str(split))
    view.key("escape")

    # The Delete key, which is the scene's while another window has the focus.
    posed.select("Mover")
    timeline.click(1.5, 0)
    view.key("delete")
    nodes = lambda: [node["name"] for node in editor.call("get_scene_nodes", {"scene_name": scene})["nodes"]]
    check("timeline-edit: the Delete key deletes the selected clip and not the selected node", (len(view.clips()) == 3) and ("Mover" in nodes()), f"{len(view.clips())} {nodes()}")
    view.one_entry("a delete by the key", depth, before, view.clips())
    posed.step("undo")
    timeline.click(1.5, 0)
    timeline.press("Track 1", double=True)
    view.key("delete")
    view.key("escape")
    check("timeline-edit: in a text field the key is the field's", (len(view.clips()) == 4) and (posed.depth() == depth), str(posed.depth() - depth))

    # The menu of a track.
    timeline.press("Track 1", button="right")
    view.shot("timeline_track_menu.png")
    view.press_menu("Rename")
    editor.call("type_text", {"text": "Body"})
    view.key("enter")
    check("timeline-edit: the menu of a track renames it", timeline.read()["sequence"]["tracks"][0]["name"] == "Body", str(timeline.read()["sequence"]["tracks"]))
    posed.step("undo")
    timeline.press("Track 1", button="right")
    view.press_menu("Mute")
    check("timeline-edit: and mutes it", timeline.read()["sequence"]["tracks"][0]["muted"])
    posed.step("undo")
    timeline.press("Track 1", button="right")
    view.press_menu("Remove Track")
    read = timeline.read()["sequence"]
    check("timeline-edit: and removes it with its clips", ([track["name"] for track in read["tracks"]] == ["Track 2", "Track 3", "Free"]) and ([clip["animation"] for clip in read["clips"]] == ["Grow", "Spin"]), str(read))
    view.one_entry("a removed track", depth, before, view.clips())
    posed.step("undo")

    # A clip that is all body.
    view.edit("place_clip", animation="Walk", track=3, start=10.0, source_in=0.0, source_out=0.0)  # 4
    view.drag([view.at(10.0, 3)[0] + 2.0, view.at(10.0, 3)[1]], view.at(11.0, 3, 2.0))
    posed.settle()
    check("timeline-edit: a clip of one moment stays movable", view.is_at(4, start=11.0, end=11.0), str(view.values(4)))
    posed.step("undo", "undo")

    # While the scene plays physics no gesture starts.
    before, depth = view.clips(), posed.depth()
    editor.call("physics_play", {"scene_name": scene})
    editor.wait_frames(3)
    for label, start, end, arguments in (("a move", view.at(2.0, 0), view.at(4.0, 0), {}), ("a trim", view.edge(0, "end"), view.edge(0, "end", 2.0), {}), ("a duplicate", view.at(2.0, 0), view.at(9.0, 0), {"modifiers": IMGUI_CTRL})):
        view.drag(start, end, hold=True, **arguments)
        check(f"timeline-edit: {label} is refused during a physics play, with the reason in the status bar", (view.drag_state() is None) and (view.clips() == before) and view.notice("the scene is playing"), str(view.drag_state()))
        editor.call("mouse_release")
    view.key("delete")
    check("timeline-edit: so is the Delete key", view.clips() == before)
    editor.call("physics_stop", {"scene_name": scene, "result": "revert"})
    editor.wait_frames(3)
    check("timeline-edit: and the play leaves no entry", posed.depth() == depth, str(posed.depth() - depth))

    # The pointer leaves the window.
    view.drag(view.at(2.0, 0), [view.at(4.0, 0)[0], 100.0], hold=True)
    state = view.drag_state()
    check("timeline-edit: a drag goes on outside of the window, on the outer track", (state is not None) and (view.values(0)["track"] == 0) and view.is_at(0, start=3.0), f"{state} {view.values(0)}")
    view.key("escape")
    view.release()
    check("timeline-edit: and Escape gives it up there", (view.clips() == before) and (posed.depth() == depth))
    errors = [line for line in editor.read_log()[log_start:].splitlines() if "] [E] [" in line]
    check("timeline-edit: the group logs no error", not errors, "\n".join(errors))
    editor.close(scene)


def float32(value):
    return struct.unpack("f", struct.pack("f", value))[0]


def frame_time(frame, rate):
    """The time of a frame as the editor computes it: in double from the float rate, then a float."""
    return float32(frame / float32(rate))


def is_on_frame(time, rate):
    return abs(time * rate - round(time * rate)) < 2e-4 * max(1.0, time)


def run_timeline_frames(editor, shots):
    log_start = len(editor.read_log())
    posed     = Posed(editor)
    scene     = posed.scene
    timeline  = Timeline(editor, scene)

    def shot(name):
        if shots:
            os.makedirs(shots, exist_ok=True)
            editor.call("capture_screenshot", {"path": os.path.abspath(os.path.join(shots, name))})

    def animation_items():
        return editor.call("get_imgui_items", {"window": "Animation", "limit": 5000})["items"]

    def animation_item(*labels):
        return next(item for item in animation_items() if item.get("label") in labels)

    def press_animation(*labels, **arguments):
        found = animation_item(*labels)
        editor.call("imgui_click", dict({"window": found["window"], "id": found["id"]}, **arguments))
        posed.settle()

    def type_into(press, text):
        press()
        editor.call("type_text", {"text": text})
        editor.call("key_press", {"key": "enter"})
        posed.settle()

    def time_of():
        return timeline.playback()["time"]

    ids      = make_animations(posed, ("Walk", "Mover", "translation", "4 0 0"))
    viewport = find_viewport_title(editor, scene)
    layout   = lambda: lay_out_windows(
        editor, viewport,
        {"window": "Animation", "target": viewport, "direction": "down", "fraction": 0.25},
        {"window": "Timeline", "target": "Animation", "direction": "right", "fraction": 0.5})
    layout()
    magnet = "\U000f0347"

    # The Animation window without a sequence: the frame rate of the property's default.
    editor.call("set_animation_target", {"animation": "Walk", "scene_name": scene})
    posed.settle()
    strip = lambda: animation_item("timeline_strip")
    scrub = lambda fraction, **arguments: (editor.call("mouse_drag", dict({"from": [strip()["x"] + 0.2 * strip()["width"], strip()["center_y"]], "to": [strip()["x"] + fraction * strip()["width"], strip()["center_y"]]}, **arguments)), posed.settle(), time_of())[-1]
    on = scrub(0.373)
    check("timeline-frames: the Animation window's scrub lands on a frame of the default 30 fps without a sequence", is_on_frame(on, 30.0) and (on > 0.0), str(on))
    inverted = scrub(0.373, modifiers=IMGUI_CTRL)
    check("timeline-frames: Ctrl inverts it", (not is_on_frame(inverted, 30.0)) and (abs(inverted - on) < 0.5 / 30.0 + 1e-6), f"{inverted} {on}")
    press_animation(magnet)
    off = scrub(0.373)
    check("timeline-frames: the magnet of the window turns it off", (off == inverted), f"{off} {inverted}")
    press_animation(magnet)
    check("timeline-frames: and on", scrub(0.373) == on)
    shot("timeline_frames_animation.png")

    # A key dragged in the curve canvas lands on a frame; the keys are at 0 s and 2 s.
    editor.call("set_window_visibility", {"title": "Animation", "visible": True, "focus": True})
    posed.settle()
    end_time = lambda: editor.call("get_scene_animations", {"scene_name": scene})["animations"][0]["end_time"]

    def key_point(time=2.0):
        canvas = max((item for item in editor.call("get_imgui_items", {"limit": 5000, "visible_only": False})["items"] if "curve_pane" in item.get("window", "")), key=lambda item: item["width"] * item["height"])
        # Times -0.1 - 2.1 and values -0.4 - 4.4 under a ruler of 22 pixels. The initial slope is 2.
        return [canvas["x"] + (canvas["width"] * ((time + 0.1) / 2.2)), canvas["y"] + canvas["height"] - ((canvas["height"] - 22.0) * ((2.0 * time + 0.4) / 4.8))]

    def drag_key(**arguments):
        x, y = key_point()
        editor.call("mouse_drag", dict({"from": [x, y], "to": [x + 41.0, y]}, **arguments))
        posed.settle()
        return end_time()

    depth = posed.depth()
    snapped = drag_key()
    check("timeline-frames: a key dragged in the curve canvas lands on a frame", is_on_frame(snapped, 30.0) and (snapped != 2.0), str(snapped))
    posed.step("undo")
    check("timeline-frames: its undo gives the time back, and the drag was one entry", (end_time() == 2.0) and (posed.depth() == depth), f"{end_time()} {posed.depth() - depth}")
    free = drag_key(modifiers=IMGUI_CTRL)
    posed.step("undo")
    check("timeline-frames: Ctrl leaves the time as dragged", (not is_on_frame(free, 30.0)) and (abs(free - snapped) <= 0.5 / 30.0 + 1e-6) and (frame_time(round(free * 30.0), 30.0) == snapped), f"{free} {snapped}")
    press_animation(magnet)
    off = drag_key()
    posed.step("undo")
    press_animation(magnet)
    check("timeline-frames: so does the magnet off", off == free, f"{off} {free}")

    def held_drag(label, start, end):
        depth = posed.depth()
        pose = lambda: posed.value("Mover", "translation")[0]
        before = pose()
        editor.call("mouse_drag", {"from": start, "to": end, "hold": True})
        editor.wait_frames(3)
        held = pose()
        play = editor.refusal("physics_play", {"scene_name": scene})
        target = editor.refusal("set_animation_target", {"scene_name": scene})
        check(f"timeline-frames: a held {label} drag shows its pose and blocks play and a change of target",
              (held != before) and (posed.depth() == depth) and all("dragged in the Animation window" in str(reason) for reason in (play, target)), f"{before} -> {held}, {play}, {target}")
        editor.call("key_press", {"key": "escape"})
        editor.call("mouse_release")
        posed.settle()
        check(f"timeline-frames: Escape restores the {label} without an entry", (pose(), posed.depth()) == (before, depth))
        editor.call("mouse_drag", {"from": start, "to": end})
        posed.settle()
        check(f"timeline-frames: releasing the {label} keeps the pose in one entry", (pose(), posed.depth()) == (held, depth + 1))
        posed.step("undo")
        check(f"timeline-frames: undo restores the {label}", (pose(), posed.depth()) == (before, depth))
        editor.call("physics_play", {"scene_name": scene})
        editor.call("mouse_drag", {"from": start, "to": end, "hold": True})
        editor.wait_frames(3)
        check(f"timeline-frames: physics play prevents a {label} drag", (pose(), posed.depth()) == (before, depth))
        editor.call("mouse_release")
        editor.call("physics_stop", {"scene_name": scene, "result": "revert"})
        posed.settle()

    posed.playback(scene_name=scene, time=1.0)
    x, y = key_point()
    held_drag("key", [x, y], [x - 35.0, y])

    # The end key stays selected. Its incoming cubic handle is a third of the way to the previous key.
    press_animation("Mover Translation", button="right")
    for label in ("Interpolation", "Cubic Spline"):
        menu = next(item for item in editor.call("get_imgui_items", {"limit": 5000})["items"] if item.get("label") == label)
        editor.call("imgui_click", {"window": menu["window"], "id": menu["id"]})
        posed.settle()
    x, y = key_point(4.0 / 3.0)
    held_drag("tangent", [x, y], [x, y + 20.0])
    posed.step("undo")  # back to linear
    posed.playback(scene_name=scene, action="stop")

    # The Timeline: the sequence and its frame fields.
    edit = lambda action, **arguments: (editor.call("sequence_edit", dict({"scene_name": scene, "action": action}, **arguments)), posed.settle())
    edit("add_track")
    edit("place_clip", animation="Walk", track=0, start=0.0)
    editor.call("set_item_property", {"scene_name": scene, "item_id": timeline.read()["sequence"]["id"], "property": "end_time", "value": 4.0})
    posed.settle()
    layout()
    timeline.press("\U000f0ef6", "Frame the sequence (Home)")
    shot("timeline_frames_timeline.png")
    check("timeline-frames: a sequence has 30 fps by default", timeline.read()["sequence"]["frame_rate"] == 30.0)
    type_into(lambda: timeline.press("##frame", modifiers=IMGUI_CTRL), "15")
    state = timeline.playback()
    check("timeline-frames: the frame field seeks the sequence to the time of the frame", (state["source"], state["time"]) == ("sequence", frame_time(15, 30.0)), str(state))
    depth = posed.depth()
    type_into(lambda: timeline.press("##frame_rate", modifiers=IMGUI_CTRL), "24")
    check("timeline-frames: the frame rate field sets the rate of the sequence in one undo entry", (timeline.read()["sequence"]["frame_rate"], posed.depth()) == (24.0, depth + 1), f"{timeline.read()['sequence']['frame_rate']} {posed.depth() - depth}")
    posed.step("undo")
    check("timeline-frames: its undo gives 30 fps back", (timeline.read()["sequence"]["frame_rate"], posed.depth()) == (30.0, depth))
    posed.step("redo")
    rate = timeline.read()["sequence"]["frame_rate"]

    # A scrub on the ruler lands on a frame of 24 fps.
    target = 1.0137
    snapped_scrub = lambda **arguments: (timeline.drag(timeline.point(0.5), timeline.point(target), **arguments), timeline.settle(), time_of())[-1]
    on = snapped_scrub()
    check("timeline-frames: a scrub on the ruler lands on a frame", is_on_frame(on, 24.0) and (abs(on - target) <= 0.5 / 24.0 + 0.01), f"{on}")
    free = snapped_scrub(modifiers=IMGUI_CTRL)
    check("timeline-frames: Ctrl leaves the scrub where it is", (not is_on_frame(free, 24.0)) and (abs(free - target) < 0.01), f"{free}")
    timeline.press(magnet)
    check("timeline-frames: the magnet of the Timeline turns it off", not is_on_frame(snapped_scrub(), 24.0))
    check("timeline-frames: and Ctrl then snaps", is_on_frame(snapped_scrub(modifiers=IMGUI_CTRL), 24.0))
    timeline.press(magnet)
    check("timeline-frames: the magnet of the Animation window is its own", is_on_frame(snapped_scrub(), 24.0))

    # The Animation window follows the sequence.
    editor.call("set_animation_target", {"animation": "Walk", "scene_name": scene})
    posed.settle()
    editor.call("animation_playback", {"scene_name": scene, "source": "sequence"})
    posed.settle()
    check("timeline-frames: with a sequence the Animation window scrubs on its 24 fps", is_on_frame(scrub(0.373), 24.0) and (not is_on_frame(scrub(0.373, modifiers=IMGUI_CTRL), 24.0)))

    # 23.976 fps: the time of a frame is computed in double from the rate and made a float.
    type_into(lambda: timeline.press("##frame_rate", modifiers=IMGUI_CTRL), "23.976")
    rate = timeline.read()["sequence"]["frame_rate"]
    check("timeline-frames: a fractional rate is kept", abs(rate - 23.976) < 1e-5, str(rate))
    for frame in (24, 90):
        type_into(lambda: timeline.press("##frame", modifiers=IMGUI_CTRL), str(frame))
        check(f"timeline-frames: frame {frame} of 23.976 fps is {frame} / rate", time_of() == frame_time(frame, rate), f"{time_of()} {frame_time(frame, rate)}")
    posed.step("undo")
    layout()
    shot("timeline_frames_timeline_after.png")
    editor.call("set_window_layout", {"placements": [{"window": viewport}, {"window": "Animation", "target": viewport, "direction": "down", "fraction": 0.25}, {"window": "Timeline", "target": "Animation", "direction": "right", "fraction": 0.2}]})
    editor.wait_frames(4)
    shot("timeline_frames_narrow.png")
    errors = [line for line in editor.read_log()[log_start:].splitlines() if "] [E] [" in line]
    check("timeline-frames: the group logs no error", not errors, "\n".join(errors))
    editor.close(scene)


def run_physics_gate(editor, shots):
    log_start = len(editor.read_log())
    posed     = Posed(editor)
    scene     = posed.scene
    timeline  = Timeline(editor, scene)
    rows      = Rows(editor, scene)
    refused   = "the scene is playing"
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Crate", "position": [3.0, 4.0, 0.0], "motion_mode": "dynamic"})
    editor.call("create_material", {"scene_name": scene, "name": "Paint"})
    posed.settle()
    make_animations(posed, ("Walk", "Mover", "translation", "4 0 0"))
    for time, value in ((0.0, 0.25), (1.0, 0.75)):
        posed.set_value("Paint", "metallic", value)
        editor.call("animation_create_key", {"scene_name": scene, "items": ["Paint"], "properties": ["metallic"], "time": time})
        posed.playback(action="stop")
    editor.call("sequence_edit", {"scene_name": scene, "action": "add_track"})
    editor.call("sequence_edit", {"scene_name": scene, "action": "place_clip", "animation": "Walk", "track": 0, "start": 0.5})
    posed.settle()
    viewport = find_viewport_title(editor, scene)
    lay_out_windows(editor, viewport, {"window": "Animation", "target": viewport, "direction": "down", "fraction": 0.25}, {"window": "Timeline", "target": "Animation", "direction": "right", "fraction": 0.5},
                    {"window": "Properties", "target": viewport, "direction": "left", "fraction": 0.3})
    posed.playback(scene_name=scene, source="sequence", time=1.0)
    rows.select("Paint")
    animation = next(a["name"] for a in editor.call("get_scene_animations", {"scene_name": scene})["animations"] if any(c["target"] == "Paint" for c in a["channels"]))
    editor.call("set_animation_target", {"animation": animation, "scene_name": scene})
    posed.playback(scene_name=scene, source=animation, time=0.0)
    keys    = lambda: [(a["name"], [c["keyframes"] for c in a["channels"]]) for a in editor.call("get_scene_animations", {"scene_name": scene})["animations"]]
    x       = lambda: numbers(posed.value("Mover", "translation")[0])[0]
    crate_y = lambda: float(posed.value("Crate", "translation")[0].split()[1])

    def menu_state():
        rows.open_menu("Metallic")
        found = {label: rows.entry(label) for label in ("Insert Key", "Remove Key", "Remove Channel", "Show in Animation Window")}
        tips  = {label: rows.hover_text(found[label]["window"], found[label]["id"]) for label in ("Insert Key", "Remove Key", "Remove Channel") if found[label] is not None}
        rows.close_menu()
        return found, tips

    found, _ = menu_state()
    check("physics-gate: before a play the key entries of a row are enabled", not any(found[label]["status"]["disabled"] for label in ("Insert Key", "Remove Key", "Remove Channel")), str(found))
    pose, depth, before_y, entries = None, posed.depth(), crate_y(), keys()
    editor.call("physics_play", {"scene_name": scene})
    editor.wait_frames(6)

    # Key entries of a row: the menu opens, its edits are disabled with the play's text.
    found, tips = menu_state()
    check("physics-gate: the key entries of a row are disabled during the play", all(found[label]["status"]["disabled"] for label in ("Insert Key", "Remove Key", "Remove Channel")), str(found))
    check("physics-gate: each carries the play's text as its tooltip", all(refused in text for text in tips.values()) and (len(tips) == 3), str(tips))
    check("physics-gate: Show in Animation Window stays enabled", not found["Show in Animation Window"]["status"]["disabled"], str(found["Show in Animation Window"]))
    check("physics-gate: the menu edits nothing", (keys() == entries) and (posed.depth() == depth), f"{keys()} {posed.depth() - depth}")

    # The sequence plays and seeks while the scene plays physics.
    posed.playback(scene_name=scene, source="sequence", time=1.5)
    pose = x()
    check("physics-gate: the body falls and the sequence shows its pose", (crate_y() < before_y) and (abs(pose - 2.0) < 1e-3), f"{crate_y()} {before_y} {pose}")
    posed.playback(scene_name=scene, source="sequence", time=2.0)
    check("physics-gate: a seek during the play moves the pose of the sequence", abs(x() - 3.0) < 1e-3, f"{x()}")
    posed.playback(scene_name=scene, time=1.5)
    timeline.press("\U000f040a", "Play the sequence")
    check("physics-gate: the Timeline's Play works", timeline.playback()["state"] == "playing", str(timeline.playback()))
    timeline.press("\U000f03e4", "Pause")
    posed.playback(scene_name=scene, time=1.5)

    # The Animation window's key buttons.
    buttons = {label: animation_button for label in ("+ Key", "- Key", "Insert Key") for animation_button in [next(item for item in editor.call("get_imgui_items", {"window": "Animation", "limit": 5000})["items"] if item.get("label") == label)]}
    check("physics-gate: the Animation window's key buttons are disabled", all(item["status"]["disabled"] for item in buttons.values()), str(buttons))
    texts = {label: rows.hover_text("Animation", item["id"]) for label, item in buttons.items()}
    check("physics-gate: with the play's text", all(refused in text for text in texts.values()), str(texts))

    # MCP: the edit is refused, the transport is not.
    sequence = timeline.read()["sequence"]
    for action, arguments in (("add_track", {}), ("place_clip", {"animation": "Walk", "start": 3.0}), ("edit_clip", {"clip": 0, "speed": 2.0}), ("remove_clip", {"clip": 0})):
        text = editor.refusal("sequence_edit", dict({"scene_name": scene, "action": action}, **arguments))
        check(f"physics-gate: sequence_edit {action} is refused with the play's text", (text is not None) and (refused in text), str(text))
    text = editor.refusal("animation_create_key", {"scene_name": scene, "items": ["Paint"], "properties": ["metallic"], "time": 0.5})
    check("physics-gate: animation_create_key is refused with the play's text", (text is not None) and (refused in text), str(text))
    check("physics-gate: nothing changed", (timeline.read()["sequence"] == sequence) and (keys() == entries) and (posed.depth() == depth), f"{keys()} {posed.depth() - depth}")
    posed.playback(scene_name=scene, edit_clip=0)
    check("physics-gate: the choice of the edit clip is session state and works", timeline.playback()["edit_clip"] == 0)
    posed.playback(scene_name=scene, edit_clip=None, source="sequence", time=1.75)
    playhead, shown = timeline.playback()["time"], x()
    editor.call("physics_stop", {"scene_name": scene, "result": "revert"})
    editor.wait_frames(4)
    state = timeline.playback()
    check("physics-gate: a revert leaves the playhead and the pose", (state["source"], state["time"], x()) == ("sequence", playhead, shown) and (crate_y() == before_y), f"{state} {x()} {shown} {crate_y()} {before_y}")
    check("physics-gate: and the history", (posed.depth() == depth) and (keys() == entries), f"{posed.depth() - depth}")

    # After the stop.
    posed.playback(scene_name=scene, source=animation, time=0.0)
    rows.select("Paint")
    found, _ = menu_state()
    check("physics-gate: after the stop the key entries are enabled again", not any(found[label]["status"]["disabled"] for label in ("Insert Key", "Remove Channel")), str(found))
    rows.choose("Metallic", "Remove Channel")
    check("physics-gate: Remove Channel works and is one undo entry", (posed.depth() == depth + 1) and (keys() != entries), f"{posed.depth() - depth} {keys()}")
    posed.step("undo")
    editor.call("sequence_edit", {"scene_name": scene, "action": "add_track"})
    posed.settle()
    check("physics-gate: so does sequence_edit", len(timeline.read()["sequence"]["tracks"]) == 2)
    errors = [line for line in editor.read_log()[log_start:].splitlines() if "] [E] [" in line]
    check("physics-gate: the group logs no error", not errors, "\n".join(errors))
    editor.close(scene)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=None)
    parser.add_argument("--cwd", default=None, help="the editor's working directory (config/, res/, logs/); the repository root by default")
    parser.add_argument("--only-light-camera", action="store_true", help="run only the light-camera group")
    parser.add_argument("--only-material", action="store_true", help="run only the material group")
    parser.add_argument("--only-scene", action="store_true", help="run only the scene group")
    parser.add_argument("--only-expression", action="store_true", help="run only the expression group")
    parser.add_argument("--only-window", action="store_true", help="run only the window group")
    parser.add_argument("--only-rows", action="store_true", help="run only the rows group")
    parser.add_argument("--only-adoption", action="store_true", help="run only the adoption group")
    parser.add_argument("--only-sequence", action="store_true", help="run only the sequence group")
    parser.add_argument("--only-timeline", action="store_true", help="run only the timeline group")
    parser.add_argument("--only-timeline-edit", action="store_true", help="run only the timeline-edit group")
    parser.add_argument("--only-timeline-frames", action="store_true", help="run only the timeline-frames group")
    parser.add_argument("--only-physics-gate", action="store_true", help="run only the physics-gate group")
    parser.add_argument("--shots", default=None, help="directory the rows, window, sequence and timeline groups write their screenshots to")
    args = parser.parse_args()

    work = os.path.realpath(tempfile.mkdtemp(prefix="animation_verify_"))
    editor = None
    try:
        editor = Editor(args.editor or editor_build.default_editor(), workdir=args.cwd)
        run_all = not (args.only_light_camera or args.only_material or args.only_scene or args.only_expression or args.only_window or args.only_rows or args.only_adoption or args.only_sequence or args.only_timeline or args.only_timeline_edit or args.only_timeline_frames or args.only_physics_gate)
        if run_all or args.only_light_camera:
            run_light_camera(editor, work)
        if run_all or args.only_material:
            run_material(editor, work)
        if run_all or args.only_scene:
            run_scene(editor, work)
        if run_all or args.only_expression:
            run_expression(editor)
        if run_all or args.only_window:
            run_window(editor, args.shots)
        if run_all or args.only_rows:
            run_rows(editor, args.shots)
        if run_all or args.only_adoption:
            run_adoption(editor)
        if run_all or args.only_sequence:
            run_sequence(editor, args.shots)
        if run_all or args.only_timeline:
            run_timeline(editor, args.shots)
        if run_all or args.only_timeline_edit:
            run_timeline_edit(editor, args.shots)
        if run_all or args.only_timeline_frames:
            run_timeline_frames(editor, args.shots)
        if run_all or args.only_physics_gate:
            run_physics_gate(editor, args.shots)
    finally:
        if editor is not None:
            editor.stop()
        shutil.rmtree(work, ignore_errors=True)

    failed = [label for label, ok in RESULTS if not ok]
    print(f"{len(RESULTS) - len(failed)} / {len(RESULTS)} checks passed", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

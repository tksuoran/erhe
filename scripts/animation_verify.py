#!/usr/bin/env python3
"""Verify animated properties of the editor (doc/plans/animation.md, doc/erhe/scene.md "Animation playback").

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

Usage: python3 scripts/animation_verify.py [--editor <binary>] [--cwd <working directory>]
                                           [--only-light-camera] [--only-material] [--only-scene]
                                           [--only-expression]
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
                                                "spot": {"innerConeAngle": 0.0, "outerConeAngle": 1.0}}]},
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
                                                "spot": {"innerConeAngle": 0.0, "outerConeAngle": 1.0}}]},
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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=None)
    parser.add_argument("--cwd", default=None, help="the editor's working directory (config/, res/, logs/); the repository root by default")
    parser.add_argument("--only-light-camera", action="store_true", help="run only the light-camera group")
    parser.add_argument("--only-material", action="store_true", help="run only the material group")
    parser.add_argument("--only-scene", action="store_true", help="run only the scene group")
    parser.add_argument("--only-expression", action="store_true", help="run only the expression group")
    args = parser.parse_args()

    work = os.path.realpath(tempfile.mkdtemp(prefix="animation_verify_"))
    editor = None
    try:
        editor = Editor(args.editor or editor_build.default_editor(), workdir=args.cwd)
        run_all = not (args.only_light_camera or args.only_material or args.only_scene or args.only_expression)
        if run_all or args.only_light_camera:
            run_light_camera(editor, work)
        if run_all or args.only_material:
            run_material(editor, work)
        if run_all or args.only_scene:
            run_scene(editor, work)
        if run_all or args.only_expression:
            run_expression(editor)
    finally:
        if editor is not None:
            editor.stop()
        shutil.rmtree(work, ignore_errors=True)

    failed = [label for label, ok in RESULTS if not ok]
    print(f"{len(RESULTS) - len(failed)} / {len(RESULTS)} checks passed", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

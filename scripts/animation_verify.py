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

Usage: python3 scripts/animation_verify.py [--editor <binary>] [--cwd <working directory>] [--only-light-camera]
"""

import argparse
import base64
import json
import math
import os
import shutil
import struct
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402
from prepared_asset_verify import RESULTS, Editor, check, decode_png  # noqa: E402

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


def write_scene(path):
    """The scene: a floor, a cube, a spot light above them and the camera. The animations, one per property:
    (name, target uid, property, key at 0, key at 1) with the key at 0 the authored value."""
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
    placeholder = add_floats([0.0, 0.0, 0.0], "VEC3")
    animations, entries = [], []
    for index, (name, uid, prop, first, last) in enumerate(channels):
        output = add_floats([first, last], "SCALAR")
        animations.append({
            "name": name,
            "samplers": [{"input": times, "output": output, "interpolation": "LINEAR"},
                         {"input": add_floats([0.0], "SCALAR", {"min": [0.0], "max": [0.0]}), "output": placeholder, "interpolation": "STEP"}],
            "channels": [{"sampler": 1, "target": {"path": "translation"}}],
        })
        entries.append({"animation": index, "placeholder_sampler": 1, "channels": [{"sampler": 0, "target": {"uid": uid}, "property": prop}]})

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


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=None)
    parser.add_argument("--cwd", default=None, help="the editor's working directory (config/, res/, logs/); the repository root by default")
    parser.add_argument("--only-light-camera", action="store_true", help="run only the light-camera group")
    args = parser.parse_args()

    work = os.path.realpath(tempfile.mkdtemp(prefix="animation_verify_"))
    editor = None
    try:
        editor = Editor(args.editor or editor_build.default_editor(), workdir=args.cwd)
        run_all = not args.only_light_camera
        if run_all or args.only_light_camera:
            run_light_camera(editor, work)
    finally:
        if editor is not None:
            editor.stop()
        shutil.rmtree(work, ignore_errors=True)

    failed = [label for label, ok in RESULTS if not ok]
    print(f"{len(RESULTS) - len(failed)} / {len(RESULTS)} checks passed", flush=True)
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

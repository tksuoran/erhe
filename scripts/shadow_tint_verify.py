#!/usr/bin/env python3
"""Transparent shadows: headless checks of doc/erhe/shadows.md "Transparent shadows".

The scene: a floor whose top is the plane y = 0, a closed 2 cm leaf slab
("Leaf", a leaf material with its thickness) and a glass pane ("Pane",
alpha_blend, half covering, red), both parked far away, and one light 4 m
above the origin shining down. The camera sits low and looks at the floor
under the casters without seeing them. For a directional, a spot and a point
light in turn:

  - without the tint maps (graphics preset shadow_tint off) the leaf is an
    occluder;
  - with them the floor under the leaf receives the light times the leaf's
    transmittance, under the pane times the pane's, and under both times
    their product;
  - an edit of the leaf's transmission color changes the floor's color on
    the next frame (the shadow map cache redraws the passes);
  - an edit of a material no tint caster uses (the floor's opaque one, a leaf
    material on no mesh) keeps every cached pass of the light, a leaf that
    gets another material of the same draw lists and a pane whose blending
    mode ends or begins the tint redraw them (get_scene_lights
    shadow_draw_count / shadow_cube_face_draw_counts; not with --bucket-path,
    which keeps no pass);
  - with the casters parked the floor is lit as without the tint maps.

    python3 scripts/shadow_tint_verify.py [--editor <path>] [--only-<light type>] [--bucket-path] [--cwd <directory>]

--bucket-path runs the same checks with the draw lists off.

Launches the headless editor (prepared_asset_verify.Editor: deterministic
clock, default layout) and stops it, by its pid, at the end. One PASS/FAIL
line per check, exit code 1 when any check fails.
"""

import argparse
import json
import math
import os
import shutil
import sys
import tempfile

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402

import prepared_asset_verify as pav  # noqa: E402
from prepared_asset_verify import Editor, check  # noqa: E402
from leaf_material_verify import read_pfm, fmt  # noqa: E402

DEFAULT_EDITOR = editor_build.default_editor()
WIDTH   = 320
HEIGHT  = 180
PARKED  = [60.0, 1.0, 0.0]
LEAF_Y  = 1.0
PANE_Y  = 1.05  # close to the leaf: the floor's indirect light depends on the casters' height
LIGHT_Y = 4.0
TRANSMISSION       = 0.5
TRANSMISSION_COLOR = [0.2, 1.0, 0.2]
EDITED_COLOR       = [1.0, 0.2, 0.2]
PANE_COLOR         = [1.0, 0.0, 0.0]
PANE_ALPHA         = 0.5
TOLERANCE          = 0.03  # of the open floor's value; the tint color map is R11G11B10 float
DOWN               = [-math.sqrt(0.5), 0.0, 0.0, math.sqrt(0.5)]  # the light's -Z axis onto world -Y
LIGHT_TYPES        = ("directional", "spot", "point")


def write_scene(directory):
    builder = pav.Gltf_builder()
    document = {
        "asset": {"version": "2.0", "generator": "shadow_tint_verify.py"},
        "extensionsUsed": ["KHR_materials_diffuse_transmission", "KHR_materials_volume"],
        "scene": 0, "scenes": [{"nodes": [0, 1, 2]}],
        "nodes": [
            {"name": "Floor", "mesh": 0, "translation": [0.0, -0.05, 0.0]},
            {"name": "Leaf",  "mesh": 1, "translation": PARKED},
            {"name": "Pane",  "mesh": 2, "translation": PARKED}
        ],
        "meshes": [
            {"name": "floor", "primitives": [builder.primitive(pav.make_box(8.0, 0.05, 8.0), 0)]},
            {"name": "leaf",  "primitives": [builder.primitive(pav.make_box(1.0, 0.01, 1.0), 1)]},
            {"name": "pane",  "primitives": [builder.primitive(pav.make_box(1.0, 0.01, 1.0), 2)]}
        ],
        "materials": [
            {"name": "Floor Material",
             "pbrMetallicRoughness": {"baseColorFactor": [0.8, 0.8, 0.8, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.9}},
            {"name": "Leaf Material",
             "pbrMetallicRoughness": {"baseColorFactor": [0.1, 0.3, 0.1, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.5},
             "extensions": {
                 "KHR_materials_diffuse_transmission": {"diffuseTransmissionFactor": TRANSMISSION, "diffuseTransmissionColorFactor": TRANSMISSION_COLOR},
                 "KHR_materials_volume": {"thicknessFactor": 0.025}}},
            {"name": "Pane Material", "alphaMode": "BLEND",
             "pbrMetallicRoughness": {"baseColorFactor": PANE_COLOR + [PANE_ALPHA], "metallicFactor": 0.0, "roughnessFactor": 0.2}},
            {"name": "Spare Leaf Material",
             "pbrMetallicRoughness": {"baseColorFactor": [0.1, 0.3, 0.1, 1.0], "metallicFactor": 0.0, "roughnessFactor": 0.5},
             "extensions": {
                 "KHR_materials_diffuse_transmission": {"diffuseTransmissionFactor": TRANSMISSION, "diffuseTransmissionColorFactor": EDITED_COLOR},
                 "KHR_materials_volume": {"thicknessFactor": 0.025}}}
        ],
        "accessors": builder.accessors, "bufferViews": builder.views
    }
    binary = builder.padded_binary()
    document["buffers"] = [{"uri": "shadow_tint_scene.bin", "byteLength": len(binary)}]
    with open(os.path.join(directory, "shadow_tint_scene.bin"), "wb") as handle:
        handle.write(binary)
    path = os.path.join(directory, "shadow_tint_scene.gltf")
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(document, handle)
    return path


class Session:
    def __init__(self, editor, work_dir, scene, bucket_path):
        self.bucket_path = bucket_path
        self.e = editor
        self.work_dir = work_dir
        self.scene = scene
        self.index = 0

    def floor(self):
        """The mean color of a 9 x 9 patch of the floor at the origin."""
        self.index += 1
        path = os.path.join(self.work_dir, f"tint_{self.index}.pfm")
        camera = {"eye": [0.0, 0.6, 2.5], "target": [0.0, 0.0, 0.0], "fov_y_degrees": 50.0, "near": 0.05, "far": 100.0}
        self.e.call("render_scene_image", {"scene": self.scene, "camera": camera, "width": WIDTH, "height": HEIGHT,
                                           "output": "linear", "color_format": "rgba32f", "msaa_samples": 0, "path": path})
        rows = read_pfm(path)
        cx, cy = WIDTH // 2, HEIGHT // 2
        patch = [rows[y][x] for y in range(cy - 4, cy + 5) for x in range(cx - 4, cx + 5)]
        return [sum(p[c] for p in patch) / len(patch) for c in range(3)]

    def place(self, node, y):
        self.e.call("set_node_transform", {"scene_name": self.scene, "node_name": node, "translation": [0.0, y, 0.0]})
        self.e.wait_idle()

    def park(self, node):
        self.e.call("set_node_transform", {"scene_name": self.scene, "node_name": node, "translation": PARKED})
        self.e.wait_idle()

    def edit_material(self, name, **fields):
        self.e.call("edit_material", {"scene_name": self.scene, "material_name": name, **fields})
        self.e.wait_idle()

    def pass_draw_counts(self):
        """How often each shadow pass of the light was drawn (cumulative), once a frame kept every pass."""
        def read():
            self.e.wait_frames(8)
            lights = self.e.call("get_scene_lights", {"scene_name": self.scene})["lights"]
            light  = next(entry for entry in lights if entry["name"] == "Light")
            return light.get("shadow_draw_count"), light.get("shadow_cube_face_draw_counts")
        counts = read()
        for _ in range(20):
            again = read()
            if again == counts:
                break
            counts = again
        return counts

    def tint(self, enabled):
        reply = self.e.call("set_graphics_preset", {"shadow_tint": enabled})
        self.e.wait_idle()
        return reply.get("shadow_tint")


def check_color(label, measured, expected, scale):
    ok = all(abs(m - x) < TOLERANCE * scale for m, x in zip(measured, expected))
    check(label, ok, f"{fmt(measured)}, expected {fmt(expected)}")


def run_cache_key(s, tag, expected, leaf_transmittance, spare_transmittance, scale):
    """What redraws the kept shadow passes (doc/erhe/shadows.md "Transparent shadows"); the leaf stands over the floor."""
    before = s.pass_draw_counts()
    check(tag + "the light has counted shadow passes", (before[0] or 0) + sum(before[1] or []) > 0, str(before))
    s.edit_material("Floor Material", base_color=[0.3, 0.8, 0.3])
    s.edit_material("Floor Material", base_color=[0.8, 0.8, 0.8])
    after = s.pass_draw_counts()
    check(tag + "an edit of an opaque material keeps every pass", after == before, f"{before} / {after}")
    s.edit_material("Spare Leaf Material", thickness=0.03)
    after = s.pass_draw_counts()
    check(tag + "an edit of a leaf material no mesh uses keeps every pass", after == before, f"{before} / {after}")
    s.edit_material("Leaf Material", diffuse_transmission_color=EDITED_COLOR)
    after = s.pass_draw_counts()
    check(tag + "an edit of the leaf's material redraws the passes", after != before, f"{before} / {after}")
    check_color(tag + "the floor under the leaf takes the edited color", s.floor(), expected(spare_transmittance), scale)
    s.edit_material("Leaf Material", diffuse_transmission_color=TRANSMISSION_COLOR)
    check_color(tag + "the floor under the leaf takes the first color again", s.floor(), expected(leaf_transmittance), scale)
    before = s.pass_draw_counts()
    for material, transmittance in (("Spare Leaf Material", spare_transmittance), ("Leaf Material", leaf_transmittance)):
        s.e.call("assign_mesh_material", {"scene_name": s.scene, "mesh_name": "Leaf", "material_name": material, "render_preview": False})
        s.e.wait_idle()
        after = s.pass_draw_counts()
        check(tag + f"a leaf that gets '{material}' redraws the passes it reaches", after != before, f"{before} / {after}")
        check_color(tag + f"the floor under the leaf takes the color of '{material}'", s.floor(), expected(transmittance), scale)
        before = after


def run(s, light_type):
    tag = f"{light_type}: "
    leaf_transmittance   = [TRANSMISSION * c for c in TRANSMISSION_COLOR]
    edited_transmittance = [TRANSMISSION * c for c in EDITED_COLOR]
    pane_transmittance   = [(1.0 - PANE_ALPHA) * ((1.0 - PANE_ALPHA) + PANE_ALPHA * c) for c in PANE_COLOR]

    s.tint(False)
    open_floor = s.floor()
    s.place("Leaf", LEAF_Y)
    occluded = s.floor()
    print(f"  {tag}open {fmt(open_floor)} under the leaf without tint maps {fmt(occluded)}")
    scale = max(open_floor)
    check(tag + "without the tint maps a leaf is an occluder", occluded[1] < 0.5 * open_floor[1], f"{fmt(occluded)} vs {fmt(open_floor)}")

    # The light under a caster of transmittance T: the direct part of the open value times T, over the
    # part the occluder leaves (ambient light).
    def expected(transmittance):
        return [o + t * (f - o) for o, t, f in zip(occluded, transmittance, open_floor)]

    check(tag + "the preset turns the tint maps on", s.tint(True) is True)
    check_color(tag + "the floor under the leaf takes its transmittance", s.floor(), expected(leaf_transmittance), scale)

    s.e.call("edit_material", {"scene_name": s.scene, "material_name": "Leaf Material", "diffuse_transmission_color": EDITED_COLOR})
    s.e.wait_idle()
    check_color(tag + "a transmission color edit reaches the kept shadow passes", s.floor(), expected(edited_transmittance), scale)
    s.e.call("edit_material", {"scene_name": s.scene, "material_name": "Leaf Material", "diffuse_transmission_color": TRANSMISSION_COLOR})
    s.e.wait_idle()

    if not s.bucket_path:
        run_cache_key(s, tag, expected, leaf_transmittance, edited_transmittance, scale)

    s.place("Pane", PANE_Y)
    check_color(tag + "a leaf and a pane multiply", s.floor(), expected([a * b for a, b in zip(leaf_transmittance, pane_transmittance)]), scale)
    s.park("Leaf")
    check_color(tag + "the floor under the alpha_blend pane takes its transmittance", s.floor(), expected(pane_transmittance), scale)
    if not s.bucket_path:
        before = s.pass_draw_counts()
        s.edit_material("Pane Material", blending_mode="add")
        check(tag + "a pane that stops filtering light redraws the passes", s.pass_draw_counts() != before)
        check_color(tag + "the floor under it is lit as open", s.floor(), open_floor, scale)
        before = s.pass_draw_counts()
        s.edit_material("Pane Material", blending_mode="alpha_blend")
        check(tag + "a pane that filters light again redraws the passes", s.pass_draw_counts() != before)
        check_color(tag + "the floor under it takes its transmittance again", s.floor(), expected(pane_transmittance), scale)
    s.park("Pane")
    check_color(tag + "with the casters parked the floor is lit as without the tint maps", s.floor(), open_floor, scale)
    s.tint(False)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--cwd", default=None, help="the editor's working directory (config/, res/, logs/); the repository root by default")
    for light_type in LIGHT_TYPES:
        parser.add_argument(f"--only-{light_type}", action="store_true")
    parser.add_argument("--bucket-path", action="store_true", help="draw with the draw lists off (the render bucket path)")
    args = parser.parse_args()
    selected = [t for t in LIGHT_TYPES if getattr(args, f"only_{t}")] or list(LIGHT_TYPES)

    work_dir = tempfile.mkdtemp(prefix="shadow_tint_verify_")
    editor = Editor(args.editor, workdir=args.cwd)
    try:
        scene_path = write_scene(work_dir)
        for light_type in selected:
            editor.call("reset_editor_state")
            editor.wait_idle()
            editor.call("set_graphics_preset", {"use_draw_lists": not args.bucket_path})
            editor.wait_idle()
            scene = editor.open_foreign(scene_path)
            light = {"scene_name": scene, "name": "Light", "type": light_type, "intensity": 3.0 if light_type == "directional" else 40.0,
                     "position": [0.0, LIGHT_Y, 0.0]}
            if light_type == "spot":
                light.update({"inner_spot_angle": 0.5, "outer_spot_angle": 0.9})
            editor.call("create_light", light)
            editor.wait_idle()
            editor.call("set_node_transform", {"scene_name": scene, "node_name": "Light", "rotation_xyzw": DOWN})
            editor.wait_idle()
            run(Session(editor, work_dir, scene, args.bucket_path), light_type)
            editor.close(scene)
    finally:
        editor.stop()
        shutil.rmtree(work_dir, ignore_errors=True)
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed")
    for label in failed:
        print(f"  FAILED: {label}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

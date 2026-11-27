#!/usr/bin/env python3
"""Foliage wind: headless checks of doc/erhe/scene_renderer.md "Wind response".

    python3 scripts/foliage_wind_verify.py [--editor <path>] [--only-sway] [--only-spectrum]

Group sway (doc/plans/foliage_wind.md step 2): a scene with a ground slab, a
shadow-casting directional light and one piece of every vegetation kit shape
in a row. The simulation clock runs in manual mode, so the wind time moves
only by advance_time. Renders through one camera (render_scene_image, linear
rgba32f) and compares them pixel by pixel:

  - wind on: the images at t0 and t0 + 0.7 s differ over every piece and over
    the ground in every piece's shadow;
  - wind on, time frozen: two renders are identical;
  - wind off: renders before and after a time step are identical;
  - the shadow map cache redraws the sun's layer while wind time advances and
    keeps it with wind off (get_scene_lights shadow_draw_count).

The pixel classes come from a world-position render (shader_debug 36) and a
color render of the rest pose. PNG renders of wind on at t0 and t1 go to logs/foliage_wind/.

Group spectrum (step 3): a second scene with two trees and two grass tufts,
the pieces of one shape 5 m apart. Renders at 8 times 0.25 s apart:

  - the motion does not repeat with the lowest sinusoid: the color image at
    t0 differs from every later image over every piece;
  - the pieces of one shape do not sway in phase: the mean world x of each
    piece's pixels (world-position renders) traces a different path over the
    8 times for the two pieces.

PNG renders of the first two times go to logs/foliage_wind/.
Launches the headless editor (prepared_asset_verify.Editor: deterministic
clock, default layout) and stops it, by its pid, at the end. One PASS/FAIL
line per check, exit code 1 when any check fails.
"""

import argparse
import math
import os
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))

import prepared_asset_verify as pav  # noqa: E402
from prepared_asset_verify import Editor, check  # noqa: E402

DEFAULT_EDITOR = "build_vs2026_vulkan_headless/bin/Debug/editor.exe" if sys.platform == "win32" else "build_ninja_linux_vulkan_headless/bin/editor"
REPO_ROOT  = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUTPUT_DIR = os.path.join(REPO_ROOT, "logs", "foliage_wind")

# One piece of each vegetation shape and its x position, small to large. The grass tuft stands at the origin
# (identity transform: a swaying mesh keeps node-space vertices there).
PIECES = [
    ("nature.grass_tuft", 0.0), ("nature.succulent", 1.5), ("nature.leaf_plant", 3.5), ("nature.palm_shrub", 6.0),
    ("nature.bush", 9.0), ("nature.bamboo", 12.0), ("nature.palm_clump", 15.5), ("nature.tree", 19.5),
    ("nature.blocky_tree", 24.0), ("nature.palm", 29.0)
]
SHAPES     = [shape for shape, _ in PIECES]
ROW_CENTER = 14.5
WIDTH      = 1600
HEIGHT     = 600
TIME_STEP  = 0.7
SUN_TILT   = 35.0  # degrees below the horizon; the sun shines toward -Z
SCENE_SETTINGS_VERSION = 5
WIND       = {"_version": 1, "enabled": True, "direction_deg": 0.0, "speed": 8.0, "turbulence": 3.0}
# A pixel changed when a channel moved by more than this (linear, exposure 1).
DIFFERENCE = 1.0e-3
MIN_CHANGED_PIXELS = 4


# Group spectrum: shape, position; the pieces of one shape 5 m apart.
SPECTRUM_PIECES = [("nature.tree", -6.0), ("nature.tree", -1.0), ("nature.grass_tuft", 2.0), ("nature.grass_tuft", 7.0)]
SPECTRUM_CENTER = 0.5
SPECTRUM_STEP   = 0.25
SPECTRUM_TIMES  = 8
# The two pieces of a shape are out of phase when their sway paths differ by this share of the larger path.
PHASE_DIFFERENCE = 0.25


def camera(center=ROW_CENTER):
    if center == SPECTRUM_CENTER:
        return {"eye": [SPECTRUM_CENTER, 4.0, 16.0], "target": [SPECTRUM_CENTER, 2.0, 0.0], "fov_y_degrees": 45.0, "near": 0.1,
                "far": 200.0, "shadow_range": 60.0}
    return {"eye": [ROW_CENTER, 6.0, 24.0], "target": [ROW_CENTER, 3.0, -2.0], "fov_y_degrees": 45.0, "near": 0.1, "far": 200.0,
            "shadow_range": 80.0}


def read_pfm(path):
    """A flat list of (r, g, b) per pixel, row 0 the top row."""
    with open(path, "rb") as handle:
        data = handle.read()
    parts = data.split(b"\n", 3)
    width, height = (int(t) for t in parts[1].split())
    endian = "<" if float(parts[2]) < 0.0 else ">"
    floats = struct.unpack(f"{endian}{width * height * 3}f", parts[3][:width * height * 12])
    pixels = []
    for y in range(height):
        base = (height - 1 - y) * width * 3
        for x in range(width):
            i = base + (3 * x)
            pixels.append((floats[i], floats[i + 1], floats[i + 2]))
    return pixels


class Session:
    def __init__(self, editor, scene, center=ROW_CENTER, prefix=""):
        self.e = editor
        self.scene = scene
        self.center = center
        self.prefix = prefix
        self.index = 0

    def render(self, label, output="linear", shader_debug=0):
        self.index += 1
        extension = "pfm" if output == "linear" else "png"
        path = os.path.join(OUTPUT_DIR, f"{self.prefix}{self.index:02d}_{label}.{extension}")
        arguments = {"scene": self.scene, "camera": camera(self.center), "width": WIDTH, "height": HEIGHT, "output": output,
                     "msaa_samples": 0, "path": path, "shader_debug": shader_debug}
        if output == "linear":
            arguments["color_format"] = "rgba32f"
        self.e.call("render_scene_image", arguments)
        return path

    def pixels(self, label, shader_debug=0):
        return read_pfm(self.render(label, shader_debug=shader_debug))

    def advance(self, seconds):
        self.e.call("advance_time", {"seconds": seconds})
        deadline = time.monotonic() + 60.0
        while time.monotonic() < deadline:
            if self.e.call("advance_time", {}).get("pending_seconds", 0.0) <= 0.0:
                return
        raise RuntimeError("advance_time did not drain")

    def set_wind(self, enabled):
        wind = dict(WIND, enabled=enabled)
        self.e.call("set_scene_settings", {"scene_name": self.scene, "merge": True,
                                           "settings": {"_version": SCENE_SETTINGS_VERSION, "wind": wind}})
        self.e.wait_idle()
        settings = self.e.call("get_scene_settings", {"scene_name": self.scene}).get("settings") or {}
        check(f"set_scene_settings stores the wind override (enabled {enabled})", (settings.get("wind") or {}).get("enabled") == enabled)

    def sun_draw_count(self):
        for light in self.e.call("get_scene_lights", {"scene_name": self.scene}).get("lights", []):
            if light.get("name") == "Sun":
                return light.get("shadow_draw_count")
        return None


def classify(world, rest, pieces):
    """Per piece: the pixel indices of the piece (inside its rest bounds) and of the ground its rest pose shadows
    (darker than the open ground), each ground pixel going to the piece nearest along the row."""
    margin = 0.3
    boxes = [(piece["world_aabb"]["min"], piece["world_aabb"]["max"]) for piece in pieces]
    centers = [0.5 * (lo[0] + hi[0]) for lo, hi in boxes]
    piece_pixels  = [[] for _ in pieces]
    shadow_pixels = [[] for _ in pieces]
    ground = []
    for index, (x, y, z) in enumerate(world):
        if (abs(y) < 0.02) and (abs(z) < 15.0):
            ground.append(index)
            continue
        if y < 0.03:
            continue
        for i, (lo, hi) in enumerate(boxes):
            if (lo[0] - margin <= x <= hi[0] + margin) and (lo[2] - margin <= z <= hi[2] + margin) and (y <= hi[1] + margin):
                piece_pixels[i].append(index)
                break
    levels = sorted(sum(rest[i]) for i in ground)
    open_level = levels[len(levels) // 2] if levels else 0.0
    for index in ground:
        if sum(rest[index]) >= 0.85 * open_level:
            continue
        x = world[index][0]
        nearest = min(range(len(pieces)), key=lambda i: abs(centers[i] - x))
        shadow_pixels[nearest].append(index)
    return piece_pixels, shadow_pixels


def changed_count(a, b, indices):
    count = 0
    for i in indices:
        pa, pb = a[i], b[i]
        if (abs(pa[0] - pb[0]) > DIFFERENCE) or (abs(pa[1] - pb[1]) > DIFFERENCE) or (abs(pa[2] - pb[2]) > DIFFERENCE):
            count += 1
    return count


def identical(a, b):
    return a == b


def build_scene(editor, pieces, center):
    before = set(editor.scene_names())
    editor.call("create_scene")
    deadline = time.monotonic() + 60.0
    scene = None
    while (time.monotonic() < deadline) and (scene is None):
        added = sorted(set(editor.scene_names()) - before)
        scene = added[0] if added else None
    if scene is None:
        raise RuntimeError("create_scene made no scene")
    editor.wait_idle()
    editor.call("create_material", {"scene_name": scene, "name": "Ground Material", "base_color": [0.6, 0.6, 0.55],
                                    "roughness": 0.9, "metallic": 0.0})
    editor.wait_idle()
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Ground", "size": [80.0, 0.2, 40.0],
                                 "position": [center, -0.1, -8.0], "motion_mode": "none", "material_name": "Ground Material"})
    editor.call("create_light", {"scene_name": scene, "name": "Sun", "type": "directional", "intensity": 3.0,
                                 "position": [center, 20.0, 10.0]})
    editor.wait_idle()
    half = math.radians(-SUN_TILT) * 0.5
    editor.call("set_node_transform", {"scene_name": scene, "node_name": "Sun", "rotation_xyzw": [math.sin(half), 0.0, 0.0, math.cos(half)]})
    requests = [{"shape": shape, "position": [x, 0.0, 0.0], "name": f"wind {shape} {x}"} for shape, x in pieces]
    reply = editor.call("level_place_pieces", {"scene_name": scene, "pieces": requests})
    editor.wait_idle()
    return scene, reply["pieces"]


def run_sway(s, pieces):
    s.set_wind(False)
    world = s.pixels("world_position", shader_debug=36)

    # Wind off: time moves nothing. The scene view's shadow pass draws between the draw count reads (no render
    # between them: a render_scene_image camera fits the sun's layer anew).
    off_0 = s.pixels("off_t0")
    piece_pixels, shadow_pixels = classify(world, off_0, pieces)
    for shape, p, q in zip(SHAPES, piece_pixels, shadow_pixels):
        print(f"  {shape}: {len(p)} piece pixels, {len(q)} shadow pixels")
    s.e.wait_frames(4)
    count_off_0 = s.sun_draw_count()
    s.advance(TIME_STEP)
    count_off_1 = s.sun_draw_count()
    off_1 = s.pixels("off_t1")
    check("wind off: renders before and after a time step are identical", identical(off_0, off_1))

    # Wind on.
    s.set_wind(True)
    on_0 = s.pixels("on_t0")
    on_0_again = s.pixels("on_t0_again")
    check("wind on, time frozen: two renders are identical", identical(on_0, on_0_again))
    png_0 = s.render("on_t0", output="png")
    s.e.wait_frames(4)
    count_on_0 = s.sun_draw_count()
    s.advance(TIME_STEP)
    count_on_1 = s.sun_draw_count()
    on_1 = s.pixels("on_t1")
    png_1 = s.render("on_t1", output="png")
    for shape, p, q in zip(SHAPES, piece_pixels, shadow_pixels):
        moved = changed_count(on_0, on_1, p)
        check(f"wind on: {shape} moves", (len(p) > 0) and (moved >= MIN_CHANGED_PIXELS), f"{moved} of {len(p)} pixels changed")
        moved_shadow = changed_count(on_0, on_1, q)
        check(f"wind on: the shadow of {shape} moves", (len(q) > 0) and (moved_shadow >= MIN_CHANGED_PIXELS), f"{moved_shadow} of {len(q)} pixels changed")

    print(f"  sun shadow_draw_count: wind off {count_off_0} -> {count_off_1}, wind on {count_on_0} -> {count_on_1}")
    if None in (count_off_0, count_off_1, count_on_0, count_on_1):
        check("the scene view reports the sun's shadow draw count", False, "no shadow_draw_count (no view rendered the scene)")
    else:
        check("shadow map cache: wind off keeps the sun's layer while time advances", count_off_1 == count_off_0)
        check("shadow map cache: wind on redraws the sun's layer while time advances", count_on_1 > count_on_0)

    s.set_wind(False)
    print(f"  wind on t0: {png_0}")
    print(f"  wind on t1: {png_1}")


def piece_pixels_of(world, pieces):
    """Per piece: the pixel indices inside its rest bounds (above the ground)."""
    margin = 0.3
    result = [[] for _ in pieces]
    for index, (x, y, z) in enumerate(world):
        if y < 0.03:
            continue
        for i, piece in enumerate(pieces):
            lo, hi = piece["world_aabb"]["min"], piece["world_aabb"]["max"]
            if (lo[0] - margin <= x <= hi[0] + margin) and (lo[2] - margin <= z <= hi[2] + margin) and (y <= hi[1] + margin):
                result[i].append(index)
                break
    return result


def mean_world_x(world, indices, lo, hi):
    """The mean world x of the pixels in indices that still show the piece (inside its padded column)."""
    xs = [world[i][0] for i in indices if (world[i][1] >= 0.03) and (lo - 1.0 <= world[i][0] <= hi + 1.0)]
    return (sum(xs) / len(xs)) if xs else 0.0


def run_spectrum(s, pieces):
    s.set_wind(False)
    rest_world = s.pixels("spectrum_world_rest", shader_debug=36)
    columns = piece_pixels_of(rest_world, pieces)
    for (shape, x), p in zip(SPECTRUM_PIECES, columns):
        print(f"  {shape} at x {x}: {len(p)} pixels")
    s.set_wind(True)
    images = []
    paths = []
    pngs = []
    for step in range(SPECTRUM_TIMES):
        if step > 0:
            s.advance(SPECTRUM_STEP)
        images.append(s.pixels(f"spectrum_t{step}"))
        world = s.pixels(f"spectrum_world_t{step}", shader_debug=36)
        paths.append([mean_world_x(world, p, piece["world_aabb"]["min"][0], piece["world_aabb"]["max"][0])
                      for p, piece in zip(columns, pieces)])
        if step < 2:
            pngs.append(s.render(f"spectrum_t{step}", output="png"))

    for i, ((shape, x), p) in enumerate(zip(SPECTRUM_PIECES, columns)):
        moved = [changed_count(images[0], images[step], p) for step in range(1, SPECTRUM_TIMES)]
        check(f"spectrum: {shape} at x {x} differs at every later time from t0", (len(p) > 0) and (min(moved) >= MIN_CHANGED_PIXELS),
              f"changed pixels {moved}")
    for shape in sorted({shape for shape, _ in SPECTRUM_PIECES}):
        first, second = [i for i, (name, _) in enumerate(SPECTRUM_PIECES) if name == shape]
        sway_a = [row[first] - paths[0][first] for row in paths]
        sway_b = [row[second] - paths[0][second] for row in paths]
        scale = max(max(abs(v) for v in sway_a), max(abs(v) for v in sway_b))
        difference = max(abs(a - b) for a, b in zip(sway_a, sway_b))
        check(f"spectrum: the two {shape} pieces 5 m apart sway out of phase", (scale > 0.0) and (difference > PHASE_DIFFERENCE * scale),
              f"largest path difference {difference:.4f} m of {scale:.4f} m")

    s.set_wind(False)
    print(f"  spectrum t0: {pngs[0]}")
    print(f"  spectrum t1: {pngs[1]}")


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--only-sway", action="store_true", help="run only the sway group")
    parser.add_argument("--only-spectrum", action="store_true", help="run only the spectrum group")
    args = parser.parse_args()
    run_all = not (args.only_sway or args.only_spectrum)

    os.makedirs(OUTPUT_DIR, exist_ok=True)
    editor = Editor(args.editor)
    try:
        editor.call("reset_editor_state")
        editor.wait_idle()
        # Manual time from the start: the frames before the freeze do not move the wind time.
        editor.call("advance_time", {"mode": "manual"})
        if run_all or args.only_sway:
            scene, pieces = build_scene(editor, PIECES, ROW_CENTER)
            run_sway(Session(editor, scene), pieces)
            editor.call("advance_time", {"mode": "manual"})
        if run_all or args.only_spectrum:
            scene, pieces = build_scene(editor, SPECTRUM_PIECES, SPECTRUM_CENTER)
            run_spectrum(Session(editor, scene, SPECTRUM_CENTER, "spectrum_"), pieces)
        editor.call("advance_time", {"mode": "wall_clock"})
    finally:
        editor.stop()
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed")
    for label in failed:
        print(f"  FAILED: {label}")
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

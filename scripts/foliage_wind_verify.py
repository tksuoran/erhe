#!/usr/bin/env python3
"""Foliage wind: headless checks of doc/erhe/scene_renderer.md "Wind response".

    python3 scripts/foliage_wind_verify.py [--editor <path>] [--only-sway] [--only-spectrum] [--only-flag] [--only-branches]
                                           [--only-direction] [--only-gusts] [--only-flutter] [--only-bounds]
                                           [--only-normals] [--only-continuity] [--only-picking] [--only-bake]
                                           [--only-shadow-passes] [--only-lines]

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

Group flag (step 4b): a third scene with two trees 9 m apart, placed with the
foliage animation flag (level_get_pieces foliage_animation and wind). With the
flag cleared on one tree (set_item_property foliage_animation false):

  - between two times only the other tree's pixels change;
  - the cleared tree's pixels equal its wind-off render in the same flag state (the rest pose), and its
    world positions (shader_debug 36) in the wind equal those of the flagged tree's wind-off render;
  - undo of the edit makes it move again and redo stops it again;
  - set_item_flags setting the flag again makes it move again;
  - lightmap partition (lightmap_prepare_tiles, no full bake): the flagged
    tree is no source and the cleared one is; a tree cleared outside the
    partition is a stale source; flagging two sources in one call releases
    both (no lightmap, shown again, sway) with one relayout (log lines);
    the last source's flag reverts the partition;
  - replacing a rock by a tree gives the flag and wind; undo restores it;
  - a save and reload keeps a cleared flag cleared, as .gltf and as .usda
    (there the other tree still moves), and a file whose records
    are older than Kit_piece.version 1 (the flag and the version stripped)
    loads with the flag set on both trees.

PNG renders of the cleared state go to logs/foliage_wind/. The trees are a
branches shape (the wind vertex format), so the partition and the prepare run
on flag-cleared wind-format pieces. The lightmap checks save the scene to
logs/foliage_wind/ first, so its tiles go beside that file.

Group branches (steps 4c and 5): a fourth scene with one piece of every level 1
branch shape in three rows (a broadleaf, a conifer and a bare tree, the bush,
two palms, two palm clumps, two palm shrubs, the five leaf plant forms, two
succulents, two grass tufts, the bamboo and the cluster blocky tree), strong
wind (15 m/s), renders at 4 times 0.3 s apart: each plant's pixels change
between every two consecutive times. That the branches swing on their base
beyond the level 0 bend is asserted by the unit tests (Kit_nature_wind.*,
Wind_response.*), not here. PNG renders of the rest pose, of every strong wind
time and of two light breeze (2 m/s) times go to logs/foliage_wind/.

Group direction (step 6): a fifth scene with a tree and a grass tuft, seen from +Z, in a strong steady wind
(12 m/s, turbulence 0, gust strength 0: the lean alone). For direction_deg 0 the mean world x of each plant's
crown pixels (world-position renders, the upper half of the plant) lies right (+X) of its wind-off value, for
180 left of it. PNG renders of both directions go to logs/foliage_wind/.

Group gusts (step 6): a sixth scene with a 12 x 12 field of grass tufts 1.5 m apart, seen from above, wind along
+X at 5 m/s, turbulence 0.2, gust strength 1, gust size 12 m
(8 columns, so the main wave's alias lies outside the +-3 column shift search). Per column of tufts (across the wind) the response
is the count of pixels that differ from the wind-off render. Between renders 0.6 s apart the response profile
moves downwind: the column shift that best matches the later profile to the earlier one is 2 columns
(speed * dt = 3 m) within one column (1.5 m). With gust strength 0 the columns respond uniformly: the
profile's spread (standard deviation over mean) is below half of its spread with gusts. PNG renders of the gust
field at two times go to logs/foliage_wind/.

Group flutter (step 7): a seventh scene with a broadleaf tree, a coconut palm and a banana leaf plant, in a strong
wind (15 m/s, turbulence 1). The pixel classes per plant come from a base color render of the rest pose (shader_debug
37): foliage (green over red) and wood (red over green) below half the height of the lowest foliage pixel, which no
moving leaf covers and the crown's moving shadow mostly misses. Between two renders 0.1 s apart - short for the branch bend,
long for the 2 - 8 Hz flutter - the mean color change per foliage pixel, averaged over 4 steps, is above 1.5 times
that per wood pixel, for each plant (a count of changed pixels sees the shading of a bending trunk shift as much as a leaf moving). Every plant stays intact: at every time the
foliage-colored pixel count of its band of image columns stays within half of the rest count (a leaf turning face-on
grows its area). That the leaves move with the branch and plant flexibility at zero, that wood and every leaf's attachment stay
put and that the motion keeps its bounds is asserted by the unit tests (Wind_leaf_flutter.*, Wind_leaf_waves.*,
Kit_nature_wind.*leaf_coordinates*). PNG renders of two times go to logs/foliage_wind/.

Group bounds (step 7b): the render bounds follow the configured wind (doc/erhe/scene_renderer.md "Wind
response"). A tree, a bush, a palm, a grass tuft and a bamboo: level_get_pieces render_aabb over world_aabb pads by
nothing with wind off, by less than 2 m at the default wind (2 m/s, turbulence 1, gust strength 0.5), and more at
15 m/s and at the limits (30 m/s, turbulence 4, gust strength 1); the paddings are printed. A ground slab and a box
in the default wind: the ground around the box and its shadow is pixel-identical with and without a tree 15 m away.
A tree just left of the view (beyond its rest extent): not drawn at rest, drawn when a strong +X wind leans it into
the view, not drawn again at the default wind; render_scene_image draws unculled, so the refresh is checked on the
draw list entries' culling bounds (get_draw_lists), which equal render_aabb and grow and shrink at each change. PNG renders of the shadow scene and of
the view edge at both winds go to logs/foliage_wind/.

Group normals (step 8): a broadleaf tree and a banana leaf plant seen from +Z in a strong steady wind (15 m/s,
turbulence 0, gust strength 0: the lean alone, a static pose), rendered with the vertex normal debug view (shader_debug
1). For each plant the normal image of its pixels differs between wind off and wind on (the normals follow the lean).
On the tree's lower trunk (wood by a base color render, below half the height of the lowest foliage pixel), the frame
turns as the axis does: for a lean toward +X the normals of the trunk's +X side tilt down and of its -X side up, so
the mean of n.y * sign(n.x) is negative (positive for a lean toward -X), and its size is between 0.3 and 3 times
-sin(lean) * mean |n.x|, with the lean angle from a fit of the trunk pixels' world x over y (world-position renders).
With the foliage animation flag cleared on both plants the normal image in the wind equals the wind-off one. PNG
renders of the lit tree and of the normal view in the wind go to logs/foliage_wind/.

Group continuity: an eighth scene far from the world origin (a 5 x 5 field of grass tufts
1.5 m apart and a broadleaf tree around x = 200, z = 150) in a gusty wind (5 m/s, turbulence 1, gust strength 1,
gust size 12 m), time frozen after 40 s of wind. A small edit of the wind - speed 5.0 to 5.1, then direction_deg 0
to 1 - with no time step between the renders changes the plants' pixels by less than a quarter of what 0.5 s of
motion changes (the mean color change per plant pixel): the gust and leaf patterns are carried by the accumulated
wind (doc/erhe/scene_renderer.md "Gusts"), so an edit changes only amplitudes and the lean, in proportion to the
edit. PNG renders before and after each edit go to logs/foliage_wind/.

Group picking: a broadleaf tree in front of the scene's viewport camera, which looks along -Z at a height in the
crown, in a strong steady +X wind (30 m/s, turbulence 0, gust strength 0: the lean alone). The viewport pointer
picks a mesh with a wind response through the ID render at its drawn pose and the CPU raytrace leaves it out
(doc/editor/rendering.md "ID renderer"). pick_at scans the center row of the viewport across the tree three times:
flagged with wind off (the ID render at the rest pose), flagged in the wind (the swayed pose) and with the
foliage animation flag cleared in the wind (the raytrace at the rest pose). The first and the last scan hover the
tree at the same pixels; the swayed scan hovers it at pixels off the rest pose and does not hover it at pixels of
the rest pose the swayed plant has left. A raycast (the hover ray's mask) through the trunk misses the flagged
tree, hits it cleared, and misses it again once the flag is set again.

Group bake (step 9): the world-space bake of prepared assets (doc/editor/world_space_bake.md) asks the static
content predicate first. The flag group's two trees, the first with the foliage animation flag cleared, saved and
loaded again, with export settings, in the wind. Bake World-Space Meshes (its log lines name the reasons for the
nodes it keeps) keeps the flagged tree for its wind response; the cleared tree passes that test and is kept for its
static physics body, which every kit piece carries; the ground is baked. In the world-space form (render_scene_image
mesh_form world_space) the flagged tree still sways and the cleared one does not. With the flag set on both trees a
second bake keeps both for their wind response.

Group shadow passes (step 9): a point light 3 m over the ground and a tree 10 m from it along +X, in the wind, under
each culling classification (gpu: GPU-generated shadow commands where the device has them, reported by
get_scene_lights shadow_draw_list_counts_frame_index; then cpu). While wind time advances, the cube faces the tree's
render bounds reach are drawn again and every face they do not reach that holds the ground keeps its map
(shadow_cube_face_draw_counts): one swaying plant redraws only the passes whose view its bounds reach, on both paths.

Group lines: the edge lines and the selection outline of a swaying mesh draw at the pose the fill draws at
(doc/erhe/scene_renderer.md "Wind edge lines"). A broadleaf tree in the scene's viewport (capture_screenshot), the
ground hidden. Per pose the fill pixels (fill on against fill off), the edge line pixels (edge lines on against off)
and the selection outline pixels outside the fill (selected against not selected) are compared. Wind off: the pose
does not move as time advances and the lines lie on the fill. In a strong turbulent, gusty wind (every wind level)
after a time step: the fill leaves its rest pose, the rest pose lines and outline lie off it, the edge lines lie on it and the
outline rings it, and after a further step the lines move with it. PNG screenshots of the lines and of the
selected tree in the wind go to logs/foliage_wind/.

Every group but gusts, bounds, continuity and lines sets gust strength 0, so their motion comparisons see the steady wind of the earlier steps.

Launches the headless editor (prepared_asset_verify.Editor: deterministic
clock, default layout) and stops it, by its pid, at the end. One PASS/FAIL
line per check, exit code 1 when any check fails.
"""

import argparse
import json
import math
import os
import re
import shutil
import struct
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402

import prepared_asset_verify as pav  # noqa: E402
from erhe_mcp import print_skips, skip  # noqa: E402
from prepared_asset_verify import Editor, check  # noqa: E402
from mcp_viewport_isolation import isolate_viewport  # noqa: E402

DEFAULT_EDITOR = editor_build.default_editor()
REPO_ROOT  = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUTPUT_DIR = os.path.join(REPO_ROOT, "logs", "foliage_wind")
USD_PROBE  = os.path.join(REPO_ROOT, "src", "erhe", "usd", "test", "data", "cube.usda")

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
WIND       = {"_version": 2, "enabled": True, "direction_deg": 0.0, "speed": 8.0, "turbulence": 3.0, "gust_strength": 0.0,
              "gust_size": 20.0}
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

# Group flag: two trees 9 m apart, through the spectrum camera.
FLAG_PIECES = [("nature.tree", -4.0), ("nature.tree", 5.0)]

# Group branches: the level 1 branch shapes in three rows, large at the back, through a camera of their own; every
# value explicit (an empty derive list), sized so each piece reads in the render.
BRANCH_PIECES = [
    ("nature.tree", -10.0, {"species": "broadleaf", "derive": []}, -9.0), ("nature.tree", -5.0, {"species": "conifer", "derive": []}, -9.0),
    ("nature.tree", 0.0, {"species": "bare", "derive": []}, -9.0), ("nature.palm", 5.0, {"species": "coconut", "height": 4.5, "frond_length": 2.0, "derive": []}, -9.0),
    ("nature.palm", 10.0, {"species": "fan", "height": 4.5, "frond_length": 2.0, "derive": []}, -9.0), ("nature.bamboo", -14.5, {"derive": []}, -9.0),
    ("nature.bush", -9.0, {"size": 1.4, "derive": []}, -2.0), ("nature.palm_clump", -5.5, {"species": "areca", "height": 2.5, "derive": []}, -2.0),
    ("nature.palm_clump", -1.5, {"species": "nipa", "height": 2.5, "derive": []}, -2.0), ("nature.blocky_tree", 2.5, {"form": "cluster", "derive": []}, -2.0),
    ("nature.leaf_plant", 7.0, {"form": "banana", "height": 2.5, "derive": []}, -2.0), ("nature.leaf_plant", 11.5, {"form": "tree_fern", "height": 2.5, "derive": []}, -2.0),
    ("nature.grass_tuft", -6.0, {"form": "grass", "height": 1.2, "derive": []}, 4.0), ("nature.grass_tuft", -4.2, {"form": "reed", "height": 1.6, "derive": []}, 4.0),
    ("nature.palm_shrub", -2.0, {"species": "palmetto", "size": 1.6, "derive": []}, 4.0), ("nature.palm_shrub", 0.5, {"species": "cycad", "size": 1.6, "derive": []}, 4.0),
    ("nature.leaf_plant", 3.0, {"form": "taro", "height": 1.8, "derive": []}, 4.0), ("nature.leaf_plant", 5.2, {"form": "strelitzia", "height": 1.8, "derive": []}, 4.0),
    ("nature.leaf_plant", 7.2, {"form": "fern", "height": 1.5, "derive": []}, 4.0), ("nature.succulent", 9.2, {"form": "agave", "size": 1.3, "derive": []}, 4.0),
    ("nature.succulent", 11.0, {"form": "yucca", "size": 1.6, "derive": []}, 4.0)
]
BRANCH_CENTER = 2.5
BRANCH_CAMERA = {"eye": [BRANCH_CENTER, 7.0, 17.0], "target": [BRANCH_CENTER, 1.8, -2.5], "fov_y_degrees": 45.0, "near": 0.1,
                 "far": 200.0, "shadow_range": 50.0}
BRANCH_SIZE   = (1600, 900)
BRANCH_WIND   = {"speed": 15.0, "turbulence": 1.0}
BREEZE_WIND   = {"speed": 2.0, "turbulence": 1.0}
BRANCH_STEP   = 0.3
BRANCH_TIMES  = 4

# Group direction: a tree and a grass tuft seen from +Z, so a lean along X is sideways in the image.
DIRECTION_PIECES = [("nature.tree", -4.0), ("nature.grass_tuft", 4.0, {"form": "grass", "height": 1.5, "derive": []})]
DIRECTION_CAMERA = {"eye": [0.0, 3.0, 16.0], "target": [0.0, 2.5, 0.0], "fov_y_degrees": 45.0, "near": 0.1, "far": 200.0,
                    "shadow_range": 40.0}
DIRECTION_SIZE   = (1200, 800)
DIRECTION_WIND   = {"speed": 12.0, "turbulence": 0.0, "gust_strength": 0.0}
# The crown's mean x moves by at least this (m) toward the side the wind blows toward.
MIN_LEAN = 0.05

# Group gusts: a field of grass tufts, seen from above.
GUST_COLUMNS = 12
GUST_SPACING = 1.5
GUST_PIECES  = [("nature.grass_tuft", round((i - 5.5) * GUST_SPACING, 3), None, round((j - 5.5) * GUST_SPACING, 3))
                for j in range(GUST_COLUMNS) for i in range(GUST_COLUMNS)]
GUST_CAMERA  = {"eye": [0.0, 26.0, 4.0], "target": [0.0, 0.0, 0.0], "fov_y_degrees": 45.0, "near": 0.1, "far": 200.0,
                "shadow_range": 40.0}
GUST_SIZE    = (900, 900)
GUST_SPEED   = 5.0
GUST_WIND    = {"direction_deg": 0.0, "speed": GUST_SPEED, "turbulence": 0.2, "gust_strength": 1.0, "gust_size": 12.0}
GUST_STEP    = 0.6
GUST_TIMES   = 4

# Group flutter: a tree, a palm and a leaf plant in a strong wind, renders 0.1 s apart.
FLUTTER_PIECES = [("nature.tree", -4.5, {"species": "broadleaf", "derive": []}), ("nature.palm", 1.0, {"species": "coconut", "height": 4.5, "frond_length": 2.0, "derive": []}),
                  ("nature.leaf_plant", 5.5, {"form": "banana", "height": 2.5, "derive": []})]
FLUTTER_CAMERA = {"eye": [0.5, 3.5, 13.0], "target": [0.5, 2.6, 0.0], "fov_y_degrees": 45.0, "near": 0.1, "far": 200.0,
                  "shadow_range": 40.0}
FLUTTER_SIZE   = (1400, 800)
FLUTTER_WIND   = {"speed": 15.0, "turbulence": 1.0, "gust_strength": 0.0}
FLUTTER_STEP   = 0.1
FLUTTER_TIMES  = 5
BASE_COLOR     = 37  # shader_debug "Base Color (resolved)"
FLUTTER_RATIO  = 1.5 # the foliage's mean change over the wood's

# Group bounds: one piece of each shape whose padding the report states, the shadow scene and the view edge scene.
BOUNDS_PIECES = [("nature.tree", 0.0, {"species": "broadleaf", "derive": []}), ("nature.bush", 5.0), ("nature.palm", 10.0),
                 ("nature.grass_tuft", 15.0), ("nature.bamboo", 20.0)]
DEFAULT_WIND  = {"speed": 2.0, "turbulence": 1.0, "gust_strength": 0.5}
STRONG_WIND   = {"speed": 15.0, "turbulence": 1.0, "gust_strength": 0.5}
LIMIT_WIND    = {"speed": 30.0, "turbulence": 4.0, "gust_strength": 1.0}
# The largest padding (m) of a piece at the default wind.
MAX_DEFAULT_PADDING = 2.0
SHADOW_CAMERA = {"eye": [0.0, 5.0, 7.0], "target": [0.0, 0.0, -1.5], "fov_y_degrees": 45.0, "near": 0.1, "far": 200.0,
                 "shadow_range": 40.0}
SHADOW_SIZE   = (800, 600)
SHADOW_TREE_X = 15.0
# The view edge camera: the tree stands left of the view, beyond its rest extent, and leans into it in a +X wind.
EDGE_CAMERA   = {"eye": [0.0, 3.0, 12.0], "target": [0.0, 2.0, 0.0], "fov_y_degrees": 45.0, "near": 0.1, "far": 200.0,
                 "shadow_range": 40.0}
EDGE_SIZE     = (800, 600)
EDGE_TREE_X   = -7.8
EDGE_WIND     = {"direction_deg": 0.0, "speed": 15.0, "turbulence": 1.0, "gust_strength": 0.0}

# Group normals: a tree and a banana plant seen from +Z, so a lean along X turns the trunk's frame in the image plane.
NORMAL_PIECES = [("nature.tree", -3.0, {"species": "broadleaf", "derive": []}), ("nature.leaf_plant", 3.5, {"form": "banana", "height": 2.5, "derive": []})]
NORMAL_CAMERA = {"eye": [0.25, 2.6, 8.5], "target": [0.25, 2.0, 0.0], "fov_y_degrees": 45.0, "near": 0.1, "far": 200.0,
                 "shadow_range": 40.0}
NORMAL_SIZE   = (1200, 800)
NORMAL_WIND   = {"speed": 15.0, "turbulence": 0.0, "gust_strength": 0.0}
# Group continuity: plants far from the world origin, where a spatial phase jump is large.
CONTINUITY_X      = 200.0
CONTINUITY_Z      = 150.0
CONTINUITY_PIECES = ([("nature.grass_tuft", round(CONTINUITY_X - 3.0 + (1.5 * i), 3), None, round(CONTINUITY_Z + 1.5 + (1.5 * j), 3))
                      for j in range(5) for i in range(5)]
                     + [("nature.tree", CONTINUITY_X + 4.0, {"species": "broadleaf", "derive": []}, CONTINUITY_Z - 3.0)])
CONTINUITY_CAMERA = {"eye": [CONTINUITY_X + 1.0, 9.0, CONTINUITY_Z + 16.0], "target": [CONTINUITY_X + 1.0, 2.0, CONTINUITY_Z],
                     "fov_y_degrees": 45.0, "near": 0.1, "far": 200.0, "shadow_range": 40.0}
CONTINUITY_SIZE   = (1200, 800)
CONTINUITY_WIND   = {"direction_deg": 0.0, "speed": 5.0, "turbulence": 1.0, "gust_strength": 1.0, "gust_size": 12.0}
CONTINUITY_WARMUP = 40.0
CONTINUITY_STEP   = 0.5
# An edit's mean change per plant pixel over that of a CONTINUITY_STEP of motion.
CONTINUITY_RATIO  = 0.25
VERTEX_NORMAL = 1  # shader_debug "vertex normal": srgb_to_linear(0.5 + 0.5 n)
# The measured trunk tilt over the one the lean predicts.
NORMAL_TILT_RATIO = (0.3, 3.0)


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
    def __init__(self, editor, scene, center=ROW_CENTER, prefix="", view=None, size=(WIDTH, HEIGHT)):
        self.e = editor
        self.scene = scene
        self.center = center
        self.prefix = prefix
        self.view = view
        self.size = size
        self.index = 0

    def render(self, label, output="linear", shader_debug=0, mesh_form=None):
        self.index += 1
        extension = "pfm" if output == "linear" else "png"
        path = os.path.join(OUTPUT_DIR, f"{self.prefix}{self.index:02d}_{label}.{extension}")
        arguments = {"scene": self.scene, "camera": self.view if self.view else camera(self.center), "width": self.size[0],
                     "height": self.size[1], "output": output, "msaa_samples": 0, "path": path, "shader_debug": shader_debug}
        if output == "linear":
            arguments["color_format"] = "rgba32f"
        if mesh_form is not None:
            arguments["mesh_form"] = mesh_form
        self.e.call("render_scene_image", arguments)
        return path

    def pixels(self, label, shader_debug=0, mesh_form=None):
        return read_pfm(self.render(label, shader_debug=shader_debug, mesh_form=mesh_form))

    def advance(self, seconds):
        self.e.call("advance_time", {"seconds": seconds})
        deadline = time.monotonic() + 60.0
        while time.monotonic() < deadline:
            if self.e.call("advance_time", {}).get("pending_seconds", 0.0) <= 0.0:
                return
        raise RuntimeError("advance_time did not drain")

    def set_wind(self, enabled, overrides=None):
        wind = dict(WIND, enabled=enabled, **(overrides or {}))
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


def create_empty_scene(editor):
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
    return scene


def build_scene(editor, pieces, center, center_z=0.0, scene=None):
    """The pieces on a ground in the sun, in `scene` or in a new scene."""
    if scene is None:
        scene = create_empty_scene(editor)
    editor.call("create_material", {"scene_name": scene, "name": "Ground Material", "base_color": [0.6, 0.6, 0.55],
                                    "roughness": 0.9, "metallic": 0.0})
    editor.wait_idle()
    editor.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Ground", "size": [80.0, 0.2, 40.0],
                                 "position": [center, -0.1, center_z - 8.0], "motion_mode": "none", "material_name": "Ground Material"})
    editor.call("create_light", {"scene_name": scene, "name": "Sun", "type": "directional", "intensity": 3.0,
                                 "position": [center, 20.0, center_z + 10.0]})
    editor.wait_idle()
    half = math.radians(-SUN_TILT) * 0.5
    editor.call("set_node_transform", {"scene_name": scene, "node_name": "Sun", "rotation_xyzw": [math.sin(half), 0.0, 0.0, math.cos(half)]})
    requests = []
    for piece in pieces:
        shape, x = piece[0], piece[1]
        z = piece[3] if len(piece) > 3 else 0.0
        name = f"wind {shape} {x} {z}" if len(piece) > 3 else f"wind {shape} {x}"
        request = {"shape": shape, "position": [x, 0.0, z], "name": name}
        if (len(piece) > 2) and piece[2]:
            request["parameters"] = piece[2]
        requests.append(request)
    if not requests:
        return scene, []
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


def run_branches(s, pieces):
    s.set_wind(False)
    rest_world = s.pixels("branches_world_rest", shader_debug=36)
    pngs = [s.render("branches_rest", output="png")]
    columns = piece_pixels_of(rest_world, pieces)
    labels = [" ".join([shape] + [value for value in parameters.values() if isinstance(value, str)]) for shape, _, parameters, _ in BRANCH_PIECES]
    for label, p in zip(labels, columns):
        print(f"  {label}: {len(p)} pixels")
    s.set_wind(True, BREEZE_WIND)
    for step in range(2):
        if step > 0:
            s.advance(BRANCH_STEP)
        pngs.append(s.render(f"branches_breeze_t{step}", output="png"))
    s.set_wind(True, BRANCH_WIND)
    images = []
    for step in range(BRANCH_TIMES):
        if step > 0:
            s.advance(BRANCH_STEP)
        images.append(s.pixels(f"branches_t{step}"))
        pngs.append(s.render(f"branches_t{step}", output="png"))
    for label, p in zip(labels, columns):
        moved = [changed_count(images[step - 1], images[step], p) for step in range(1, BRANCH_TIMES)]
        check(f"branches: the {label} moves between every two times", (len(p) > 0) and (min(moved) >= MIN_CHANGED_PIXELS),
              f"changed pixels {moved} of {len(p)}")
    s.set_wind(False)
    for png in pngs:
        print(f"  branches: {png}")


def crown_mean_x(world, pieces, index):
    """The mean world x of the upper half of a plant's pixels: inside its rest bounds grown by 2 m."""
    lo, hi = pieces[index]["world_aabb"]["min"], pieces[index]["world_aabb"]["max"]
    half = 0.5 * hi[1]
    xs = [x for (x, y, z) in world if (y >= half) and (lo[0] - 2.0 <= x <= hi[0] + 2.0) and (lo[2] - 2.0 <= z <= hi[2] + 2.0)]
    return ((sum(xs) / len(xs)) if xs else None), len(xs)


def run_direction(s, pieces):
    s.set_wind(False)
    rest = s.pixels("direction_world_rest", shader_debug=36)
    rest_x = [crown_mean_x(rest, pieces, i) for i in range(len(pieces))]
    pngs = [s.render("direction_rest", output="png")]
    for direction, sign in ((0.0, 1.0), (180.0, -1.0)):
        s.set_wind(True, dict(DIRECTION_WIND, direction_deg=direction))
        world = s.pixels(f"direction_world_{int(direction)}", shader_debug=36)
        pngs.append(s.render(f"direction_{int(direction)}", output="png"))
        for i, piece in enumerate(DIRECTION_PIECES):
            (x0, n0), (x1, n1) = rest_x[i], crown_mean_x(world, pieces, i)
            lean = (x1 - x0) if ((x0 is not None) and (x1 is not None)) else 0.0
            check(f"direction: the {piece[0]} leans toward {'+X' if sign > 0.0 else '-X'} for direction_deg {direction:g}",
                  (sign * lean) > MIN_LEAN, f"crown mean x {x0} -> {x1} ({n0} -> {n1} pixels)")
    s.set_wind(False)
    for png in pngs:
        print(f"  direction: {png}")


def column_profile(rest_world, off, image):
    """Per column of tufts: the pixels that differ from the wind-off render, by the rest world x of the pixel."""
    profile = [0] * GUST_COLUMNS
    first = -5.5 * GUST_SPACING
    for index, (pa, pb) in enumerate(zip(off, image)):
        if (abs(pa[0] - pb[0]) <= DIFFERENCE) and (abs(pa[1] - pb[1]) <= DIFFERENCE) and (abs(pa[2] - pb[2]) <= DIFFERENCE):
            continue
        x, _, z = rest_world[index]
        column = int(round((x - first) / GUST_SPACING))
        if (0 <= column < GUST_COLUMNS) and (abs(z) <= 0.5 * GUST_COLUMNS * GUST_SPACING):
            profile[column] += 1
    return profile


def best_shift(earlier, later, limit=3):
    """The column shift s (|s| <= limit) whose later[c + s] best matches earlier[c] (normalized correlation)."""
    def normalized(values):
        mean = sum(values) / len(values)
        return [v - mean for v in values]
    a, b = normalized(earlier), normalized(later)
    scores = {}
    for shift in range(-limit, limit + 1):
        pairs = [(a[c], b[c + shift]) for c in range(GUST_COLUMNS) if 0 <= c + shift < GUST_COLUMNS]
        num = sum(x * y for x, y in pairs)
        den = math.sqrt(sum(x * x for x, _ in pairs) * sum(y * y for _, y in pairs)) or 1.0
        scores[shift] = num / den
    return max(scores, key=scores.get), scores


def spread(profile):
    mean = sum(profile) / len(profile)
    return (math.sqrt(sum((v - mean) ** 2 for v in profile) / len(profile)) / mean) if mean > 0.0 else 0.0


def run_gusts(s, pieces):
    s.set_wind(False)
    rest_world = s.pixels("gusts_world_rest", shader_debug=36)
    off = s.pixels("gusts_off")
    s.set_wind(True, dict(GUST_WIND, gust_strength=0.0))
    steady = column_profile(rest_world, off, s.pixels("gusts_steady"))
    s.set_wind(True, GUST_WIND)
    profiles = []
    pngs = []
    for step in range(GUST_TIMES):
        if step > 0:
            s.advance(GUST_STEP)
        profiles.append(column_profile(rest_world, off, s.pixels(f"gusts_t{step}")))
        if step < 2:
            pngs.append(s.render(f"gusts_t{step}", output="png"))
        print(f"  gusts t{step}: {profiles[-1]}")
    print(f"  gusts steady: {steady}")
    expected = round((GUST_SPEED * GUST_STEP) / GUST_SPACING)
    for step in range(1, GUST_TIMES):
        shift, scores = best_shift(profiles[step - 1], profiles[step])
        check(f"gusts: the response moves downwind between t{step - 1} and t{step}", abs(shift - expected) <= 1,
              f"best column shift {shift} (expected {expected} +- 1), correlation {scores[shift]:.2f}")
    gust_spread = sum(spread(p) for p in profiles) / len(profiles)
    check("gusts: with gust strength 0 the columns respond uniformly", spread(steady) < 0.5 * gust_spread,
          f"spread {spread(steady):.3f} steady, {gust_spread:.3f} with gusts")
    s.set_wind(False)
    for png in pngs:
        print(f"  gusts: {png}")


def piece_states(s):
    by_name = {piece["name"]: piece for piece in s.e.call("level_get_pieces", {"scene_name": s.scene})["pieces"]}
    return [(by_name[f"wind {shape} {x}"]["foliage_animation"], by_name[f"wind {shape} {x}"]["wind"]) for shape, x in FLAG_PIECES]


def pieces_by_name(s):
    return {piece["name"]: piece for piece in s.e.call("level_get_pieces", {"scene_name": s.scene})["pieces"]}


def wait_until(s, condition, what, timeout=60.0):
    """Polls the editor's reported state one frame at a time until condition() holds; False on a timeout (the check
    that follows reports it)."""
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        if condition():
            return True
        s.e.wait_frames(1)
    print(f"  timed out waiting for {what}")
    return False


def wait_states(s, expected):
    """level_get_pieces reports wind one message bus pump after a flag edit."""
    return wait_until(s, lambda: piece_states(s) == expected, f"piece states {expected}")


def wait_follow(s):
    """A reload refreshes the pieces over frames; each reports follows_kit once its refresh ran."""
    return wait_until(s, lambda: all(piece["follows_kit"] for piece in pieces_by_name(s).values()), "every piece follows its kit", 600.0)


def set_flag(s, node_id, enabled):
    s.e.call("set_item_flags", {"scene_name": s.scene, "ids": [node_id], "flags": ["foliage_animation"], "enabled": enabled})
    s.e.wait_idle()


def prepare_lightmap(s):
    # The pieces draw in place of their sources (proxy_hidden).
    s.e.call("lightmap_set_render", {"enabled": True})
    s.e.call("lightmap_prepare_tiles", {"scene_name": s.scene})
    def done():
        status = s.e.call("get_async_status").get("lightmap_prepare", {})
        return not status.get("in_flight", True)
    wait_until(s, done, "the lightmap prepare", 600.0)
    s.e.wait_idle()
    return s.e.call("get_async_status")["lightmap_prepare"]["last_result"]


def lightmap_state(s, name):
    piece = pieces_by_name(s)[name]
    return {key: piece[key] for key in ("lightmap_source", "proxy_hidden", "has_lightmap", "wind")}


def log_count(text):
    with open(editor_build.log_path(REPO_ROOT), "r", encoding="utf-8", errors="replace") as handle:
        return handle.read().count(text)


def run_lightmap(s, pieces, columns):
    """A flagged tree is no partition source and a cleared one is; setting the flag on a source releases it."""
    names = [f"wind {shape} {x}" for shape, x in FLAG_PIECES]
    ids = [piece["id"] for piece in pieces]
    ground = [n["id"] for n in s.e.call("get_scene_nodes", {"scene_name": s.scene})["nodes"] if n.get("name") == "Ground"]
    # A saved scene keeps its tiles beside its file under logs/, not in the shared untitled.lightmap of the working directory.
    scene_path = os.path.join(OUTPUT_DIR, "flag_lightmap_scene.gltf")
    shutil.rmtree(scene_path + ".lightmap", ignore_errors=True)
    job = s.e.client.save("save_scene", {"scene_name": s.scene, "path": scene_path, "set_as_source": True})
    if job.get("state") != "done":
        raise RuntimeError(f"save_scene {scene_path} failed: {json.dumps(job)[:400]}")
    set_flag(s, ids[0], False)
    wait_states(s, [(False, False), (True, True)])
    for node_id in ground + ids:
        s.e.call("set_item_property", {"scene_name": s.scene, "item_id": node_id, "property": "lightmapped", "value": "true"})
    s.e.wait_idle()
    result = prepare_lightmap(s)
    states = [lightmap_state(s, name) for name in names]
    check("lightmap prepare: the ground and the cleared tree are its sources, the flagged tree is not",
          result.get("committed") and (result.get("mesh_count") == 2) and states[0]["lightmap_source"] and states[0]["proxy_hidden"] and
          not states[1]["lightmap_source"] and not states[1]["proxy_hidden"], f"{json.dumps(result)} {json.dumps(states)}")

    # A tree cleared outside the partition is a stale source the auto re-prepare picks up.
    set_flag(s, ids[1], False)
    wait_states(s, [(False, False), (False, False)])
    stale = s.e.call("get_async_status")["lightmap_prepare"]["stale_sources"]
    check("a cleared lightmapped tree outside the partition counts as a stale source", stale == 1, f"stale_sources {stale}")
    result = prepare_lightmap(s)
    check("lightmap prepare: the ground and both cleared trees are its sources", result.get("committed") and (result.get("mesh_count") == 3),
          json.dumps(result))

    # Both trees flagged in one call leave the partition with one relayout.
    left_before     = log_count("is no longer static content and left the partition")
    relayout_before = log_count("relayout after released sources")
    s.e.call("set_item_flags", {"scene_name": s.scene, "ids": ids, "flags": ["foliage_animation"], "enabled": True})
    s.e.wait_idle()
    wait_states(s, [(True, True), (True, True)])
    wait_until(s, lambda: log_count("relayout after released sources") > relayout_before, "the relayout after the releases")
    s.e.wait_idle()
    left     = log_count("is no longer static content and left the partition") - left_before
    relayout = log_count("relayout after released sources") - relayout_before
    check("flagging two sources in one call releases both with one relayout", (left == 2) and (relayout == 1),
          f"{left} released, {relayout} relayouts")
    states = [lightmap_state(s, name) for name in names]
    check("flag set on partition sources: they leave the partition and show again, with no lightmap",
          all((not state["lightmap_source"]) and (not state["proxy_hidden"]) and (not state["has_lightmap"]) for state in states), json.dumps(states))
    moved, _ = moved_counts(s, "flag_released", columns)
    check("the released trees sway at the next frames", min(moved) >= MIN_CHANGED_PIXELS, f"changed pixels {moved}")

    # The last source: with the ground not lightmapped the cleared tree is the only source; its flag reverts the partition.
    s.e.call("lightmap_revert_tiles", {})
    s.e.wait_idle()
    for node_id in ground:
        s.e.call("set_item_property", {"scene_name": s.scene, "item_id": node_id, "property": "lightmapped", "value": "false"})
    set_flag(s, pieces[0]["id"], False)
    wait_states(s, [(False, False), (True, True)])
    result = prepare_lightmap(s)
    check("lightmap prepare with the cleared tree its only source", result.get("committed") and (result.get("mesh_count") == 1), json.dumps(result))
    set_flag(s, pieces[0]["id"], True)
    wait_states(s, [(True, True), (True, True)])
    state = lightmap_state(s, names[0])
    moved, _ = moved_counts(s, "flag_released_last", columns)
    check("flag set on the last partition source: the partition reverts, the tree shows again and sways",
          not state["lightmap_source"] and not state["proxy_hidden"] and (moved[0] >= MIN_CHANGED_PIXELS), f"{json.dumps(state)}, changed pixels {moved}")
    s.e.call("lightmap_set_render", {"enabled": False})  # a viewport draws shadow maps again
    s.e.call("lightmap_revert_tiles", {})
    s.e.wait_idle()


def run_replace(s):
    """A replace across wind follows placement and its undo restores the flag."""
    reply = s.e.call("level_place_pieces", {"scene_name": s.scene, "pieces": [{"shape": "nature.rock", "position": [0.5, 0.0, 4.0], "name": "replace rock"}]})
    s.e.wait_idle()
    rock = reply["pieces"][0]["id"]
    def state():
        piece = pieces_by_name(s)["replace rock"]
        return (piece["shape"], piece["foliage_animation"], piece["wind"])
    before = state()
    s.e.call("level_replace_pieces", {"scene_name": s.scene, "node_ids": [rock], "shape": "nature.tree"})
    s.e.wait_idle()
    wait_until(s, lambda: state()[2], "the replaced tree's wind response")
    after = state()
    s.e.call("undo")
    s.e.wait_idle()
    wait_until(s, lambda: not state()[2], "the undone rock's wind response")
    check("replace of a rock by a tree gives the flag and wind; undo restores the rock's state",
          (before == ("nature.rock", False, False)) and (after == ("nature.tree", True, True)) and (state() == before),
          f"before {before}, after {after}, undone {state()}")


def moved_counts(s, label, columns):
    """The changed pixels of each piece between renders at t and t + TIME_STEP, and the render at t + TIME_STEP."""
    before = s.pixels(f"{label}_t0")
    s.advance(TIME_STEP)
    after = s.pixels(f"{label}_t1")
    return [changed_count(before, after, p) for p in columns], after


def set_flag_property(s, node_id, value):
    s.e.call("set_item_property", {"scene_name": s.scene, "item_id": node_id, "property": "foliage_animation", "value": value})
    s.e.wait_idle()


def strip_flag_records(source, target):
    """A copy of a saved .gltf whose nodes carry neither the foliage animation flag nor Kit_piece.version."""
    with open(source, "r", encoding="utf-8") as handle:
        document = json.load(handle)
    stripped = 0
    for node in document.get("nodes", []):
        extension = node.get("extensions", {}).get("ERHE_node", {})
        for flags_key, properties_key in (("flags", "properties"), ("mesh_flags", "mesh_properties")):
            flags = extension.get(flags_key)
            if isinstance(flags, list) and ("foliage_animation" in flags):
                flags.remove("foliage_animation")
                stripped += 1
            properties = extension.get(properties_key, {})
            if "Kit_piece.version" in properties:
                del properties["Kit_piece.version"]
    with open(target, "w", encoding="utf-8") as handle:
        json.dump(document, handle)
    return stripped


def run_flag_usd(s, columns):
    """A plant of a .usda scene still moves after a reload, and a cleared one stands still."""
    path = os.path.join(OUTPUT_DIR, "flag_scene.usda")
    with open(path, "w", encoding="utf-8") as handle:
        handle.write('#usda 1.0\n\ndef Xform "Level"\n{\n}\n')
    s.e.close(s.scene)
    s.scene, pieces = build_scene(s.e, FLAG_PIECES, SPECTRUM_CENTER, scene=s.e.load(path))
    set_flag(s, pieces[0]["id"], False)
    wait_states(s, [(False, False), (True, True)])
    s.e.call("lock_items", {"scene_name": s.scene, "ids": [pieces[1]["id"]]})
    job  = s.e.client.save("save_scene", {"scene_name": s.scene, "path": path})
    if job.get("state") != "done":
        raise RuntimeError(f"save_scene {path} failed: {json.dumps(job)[:400]}")
    lost = job.get("lost_content") or []
    s.e.close(s.scene)
    s.scene = s.e.load(path)
    wait_follow(s)
    unsaved = next(entry for entry in s.e.call("list_scenes")["scenes"] if entry["name"] == s.scene)["unsaved_changes"]
    # A prim name has no blank and no dot, so the pieces are told by their places.
    states = [(piece["foliage_animation"], piece["wind"]) for piece in sorted(pieces_by_name(s).values(), key=lambda piece: piece["position"][0])]
    s.set_wind(True)
    moved, _ = moved_counts(s, "flag_usd", columns)
    check("save and reload as .usda: nothing is lost, the tree with the flag moves, also as it is locked, and the cleared one does not",
          not lost and not unsaved and (states == [(False, False), (True, True)]) and (moved[0] == 0) and (moved[1] >= MIN_CHANGED_PIXELS),
          f"lost {lost}, unsaved {unsaved}, states {json.dumps(states)}, changed pixels {moved}")


def run_flag(s, pieces):
    ids = [piece["id"] for piece in pieces]
    check("placed trees carry the foliage animation flag and a wind response", piece_states(s) == [(True, True), (True, True)],
          json.dumps(piece_states(s)))
    s.set_wind(False)
    world_rest = s.pixels("flag_world_rest", shader_debug=36)
    columns = piece_pixels_of(world_rest, pieces)
    for (shape, x), p in zip(FLAG_PIECES, columns):
        print(f"  {shape} at x {x}: {len(p)} pixels")
    s.set_wind(True)
    moved, _ = moved_counts(s, "flag_both", columns)
    check("flag set on both: both trees move", min(moved) >= MIN_CHANGED_PIXELS, f"changed pixels {moved}")

    depth = len(s.e.call("get_undo_redo_stack").get("undo", []))
    set_flag_property(s, ids[0], "false")
    wait_states(s, [(False, False), (True, True)])
    check("set_item_property foliage_animation false clears the flag and the wind response of that tree only",
          piece_states(s) == [(False, False), (True, True)], json.dumps(piece_states(s)))
    check("the flag edit is one undo entry", len(s.e.call("get_undo_redo_stack").get("undo", [])) == depth + 1)
    moved, cleared = moved_counts(s, "flag_cleared", columns)
    check("flag cleared on one: only the other tree moves", (moved[0] == 0) and (moved[1] >= MIN_CHANGED_PIXELS), f"changed pixels {moved}")
    # The color reference is the wind-off render in the same flag state: the shadow fit follows the casters' render
    # bounds, which the flag changes, so the shadows of another flag state sample another texel grid.
    s.set_wind(False)
    rest_cleared = s.pixels("flag_cleared_off")
    s.set_wind(True)
    at_rest = changed_count(rest_cleared, cleared, columns[0])
    check("flag cleared: the tree draws its rest pose (equal to its wind-off render)", (len(columns[0]) > 0) and (at_rest == 0),
          f"{at_rest} of {len(columns[0])} pixels differ")
    # Across the flag states, shadow-independent: the cleared tree in the wind draws the flagged tree's rest positions.
    world_cleared = s.pixels("flag_cleared_world", shader_debug=36)
    across = changed_count(world_rest, world_cleared, columns[0])
    check("flag cleared: the tree's world positions in the wind equal the flagged tree's wind-off positions",
          (len(columns[0]) > 0) and (across == 0), f"{across} of {len(columns[0])} pixels differ")
    png = s.render("flag_cleared", output="png")

    # The wind switches since are entries of their own, above that of the flag.
    while len(s.e.call("get_undo_redo_stack").get("undo", [])) > depth:
        s.e.call("undo")
        s.e.wait_idle()
    wait_states(s, [(True, True), (True, True)])
    moved, _ = moved_counts(s, "flag_undone", columns)
    check("undo of the flag edit: the tree moves again", (piece_states(s)[0] == (True, True)) and (min(moved) >= MIN_CHANGED_PIXELS),
          f"changed pixels {moved}, states {piece_states(s)}")
    s.e.call("redo")
    s.e.wait_idle()
    wait_states(s, [(False, False), (True, True)])
    moved, _ = moved_counts(s, "flag_redone", columns)
    check("redo of the flag edit: the tree stops again", (piece_states(s)[0] == (False, False)) and (moved[0] == 0) and (moved[1] >= MIN_CHANGED_PIXELS),
          f"changed pixels {moved}, states {piece_states(s)}")

    set_flag(s, ids[0], True)
    wait_states(s, [(True, True), (True, True)])
    moved, _ = moved_counts(s, "flag_set_again", columns)
    check("set_item_flags foliage_animation true: the tree moves again", (piece_states(s)[0] == (True, True)) and (min(moved) >= MIN_CHANGED_PIXELS),
          f"changed pixels {moved}, states {piece_states(s)}")

    run_lightmap(s, pieces, columns)
    run_replace(s)

    # A cleared flag stays cleared through a save and a reload; an older file gets it once at the load.
    set_flag(s, ids[0], False)
    wait_states(s, [(False, False), (True, True)])
    path = os.path.join(OUTPUT_DIR, "flag_scene.gltf")
    s.e.save(s.scene, path)
    s.e.close(s.scene)
    s.scene = s.e.load(path)
    wait_follow(s)
    check("save and reload: the cleared flag stays cleared, the other stays set", piece_states(s) == [(False, False), (True, True)],
          json.dumps(piece_states(s)))
    s.e.close(s.scene)
    old_path = os.path.join(OUTPUT_DIR, "flag_scene_v0.gltf")
    stripped = strip_flag_records(path, old_path)
    s.scene = s.e.load(old_path)
    wait_follow(s)
    check("a file of records before Kit_piece.version 1 loads with the flag set on both trees",
          (stripped > 0) and (piece_states(s) == [(True, True), (True, True)]), f"stripped {stripped}, states {json.dumps(piece_states(s))}")
    if "USD support not built" in (s.e.refusal("describe_usd_file", {"path": USD_PROBE}) or ""):
        skip("flag: save and reload of a .usda scene", "this editor is built without USD (ERHE_USD_LIBRARY=none)")
    else:
        run_flag_usd(s, columns)
    s.set_wind(False)
    print(f"  flag cleared: {png}")


def mean_change(a, b, indices):
    """The mean over indices of the summed absolute channel differences."""
    total = 0.0
    for i in indices:
        pa, pb = a[i], b[i]
        total += abs(pa[0] - pb[0]) + abs(pa[1] - pb[1]) + abs(pa[2] - pb[2])
    return total / max(len(indices), 1)


def color_classes(base, indices):
    """The foliage (green over red) and wood (red over green) pixels among indices, by the rest pose's base color."""
    foliage = [i for i in indices if base[i][1] > 1.15 * base[i][0]]
    wood    = [i for i in indices if base[i][0] > 1.15 * base[i][1]]
    return foliage, wood


def run_flutter(s, pieces):
    s.set_wind(False)
    rest_world = s.pixels("flutter_world_rest", shader_debug=36)
    rest_base  = s.pixels("flutter_base_rest", shader_debug=BASE_COLOR)
    columns    = piece_pixels_of(rest_world, pieces)
    classes    = []
    for column in columns:
        foliage, wood = color_classes(rest_base, column)
        # The lower half of the wood under the foliage: the trunk, which no moving leaf covers and the crown's
        # moving shadow mostly misses.
        lowest = min((rest_world[i][1] for i in foliage), default=0.0)
        classes.append((foliage, [i for i in wood if rest_world[i][1] < (0.5 * lowest)]))
    labels     = [shape for shape, _, _ in FLUTTER_PIECES]
    for label, (foliage, wood) in zip(labels, classes):
        print(f"  {label}: {len(foliage)} foliage pixels, {len(wood)} lower wood pixels")
    s.set_wind(True, FLUTTER_WIND)
    images = []
    bases  = []
    pngs   = []
    for step in range(FLUTTER_TIMES):
        if step > 0:
            s.advance(FLUTTER_STEP)
        images.append(s.pixels(f"flutter_t{step}"))
        bases.append(s.pixels(f"flutter_base_t{step}", shader_debug=BASE_COLOR))
        pngs.append(s.render(f"flutter_t{step}", output="png"))
    for label, (foliage, wood) in zip(labels, classes):
        # The mean color change per pixel, averaged over the steps: a fluttering leaf replaces what a pixel shows, a
        # bending trunk shifts its shading (a count of changed pixels sees both alike).
        foliage_changes = [mean_change(images[step - 1], images[step], foliage) for step in range(1, FLUTTER_TIMES)]
        wood_changes    = [mean_change(images[step - 1], images[step], wood) for step in range(1, FLUTTER_TIMES)]
        foliage_change  = sum(foliage_changes) / len(foliage_changes)
        wood_change     = sum(wood_changes) / len(wood_changes)
        check(f"flutter: the {label} foliage changes more than its wood in {FLUTTER_STEP} s steps",
              (len(foliage) > 0) and (len(wood) > 0) and (foliage_change > FLUTTER_RATIO * wood_change),
              f"foliage {[round(c, 4) for c in foliage_changes]} over {len(foliage)} pixels, wood {[round(c, 4) for c in wood_changes]} over {len(wood)}")
    # Intact: the foliage-colored pixels of each plant's band of image columns (the lean carries a plant out of its
    # rest bounds, not out of its band) stay within half of the rest count (a leaf turning face-on grows its area).
    width   = s.size[0]
    centers = [sum(i % width for i in column) / max(len(column), 1) for column in columns]
    edges   = [0.0] + [0.5 * (centers[i] + centers[i + 1]) for i in range(len(centers) - 1)] + [float(width)]
    def band_foliage(base, k):
        return sum(1 for i, pixel in enumerate(base) if (edges[k] <= (i % width) < edges[k + 1]) and (pixel[1] > 1.15 * pixel[0]))
    for k, label in enumerate(labels):
        rest   = band_foliage(rest_base, k)
        counts = [band_foliage(base, k) for base in bases]
        check(f"flutter: the {label} stays intact (foliage pixels of its band within half of the rest count)",
              (rest > 0) and all(abs(count - rest) <= (rest / 2.0) for count in counts), f"rest {rest}, times {counts}")
    s.set_wind(False)
    for png in pngs:
        print(f"  flutter: {png}")


def linear_to_srgb(c):
    c = min(max(c, 0.0), 1.0)
    return (12.92 * c) if (c <= 0.0031308) else ((1.055 * (c ** (1.0 / 2.4))) - 0.055)


def decode_normals(image):
    """The world normals of a vertex normal debug render; None where the pixel shows no surface."""
    normals = []
    for pixel in image:
        n = [(2.0 * linear_to_srgb(c)) - 1.0 for c in pixel]
        length = math.sqrt(sum(v * v for v in n))
        normals.append([v / length for v in n] if length > 0.5 else None)
    return normals


def lower_trunk(world, base, piece, lowest):
    """The wood pixels (red over green base color) of a plant below half its lowest foliage pixel, within 1.5 m."""
    lo, hi = piece["world_aabb"]["min"], piece["world_aabb"]["max"]
    return [i for i, (x, y, z) in enumerate(world)
            if (0.05 < y < (0.5 * lowest)) and (lo[0] - 1.5 <= x <= hi[0] + 1.5) and (lo[2] - 1.5 <= z <= hi[2] + 1.5)
            and (base[i][0] > 1.15 * base[i][1])]


def trunk_tilt(normals, world, indices):
    """The mean of n.y * sign(n.x), the mean |n.x| and the lean angle (radians, toward +X) of a straight-line fit of
    world x over y."""
    used = [i for i in indices if normals[i] is not None]
    if len(used) < 2:
        return 0.0, 0.0, 0.0, len(used)
    tilt = sum(normals[i][1] * (1.0 if normals[i][0] >= 0.0 else -1.0) for i in used) / len(used)
    side = sum(abs(normals[i][0]) for i in used) / len(used)
    ys = [world[i][1] for i in used]
    xs = [world[i][0] for i in used]
    my, mx = sum(ys) / len(ys), sum(xs) / len(xs)
    syy = sum((y - my) * (y - my) for y in ys)
    sxy = sum((y - my) * (x - mx) for x, y in zip(xs, ys))
    slope = (sxy / syy) if syy > 0.0 else 0.0
    return tilt, side, math.atan(slope), len(used)


def run_normals(s, pieces):
    labels = [shape for shape, _, _ in NORMAL_PIECES]
    s.set_wind(False)
    rest_world  = s.pixels("normals_world_rest", shader_debug=36)
    rest_base   = s.pixels("normals_base_rest", shader_debug=BASE_COLOR)
    rest_normal = s.pixels("normals_normal_rest", shader_debug=VERTEX_NORMAL)
    columns     = piece_pixels_of(rest_world, pieces)
    tree_foliage, _ = color_classes(rest_base, columns[0])
    lowest      = min((rest_world[i][1] for i in tree_foliage), default=0.0)
    rest_trunk  = lower_trunk(rest_world, rest_base, pieces[0], lowest)
    rest_tilt, _, rest_lean, rest_count = trunk_tilt(decode_normals(rest_normal), rest_world, rest_trunk)
    print(f"  normals: rest trunk {rest_count} pixels, tilt {rest_tilt:.4f}, lean {math.degrees(rest_lean):.2f} degrees")
    pngs = []
    for direction, sign in ((0.0, 1.0), (180.0, -1.0)):
        s.set_wind(True, dict(NORMAL_WIND, direction_deg=direction))
        normal = s.pixels(f"normals_normal_{int(direction)}", shader_debug=VERTEX_NORMAL)
        world  = s.pixels(f"normals_world_{int(direction)}", shader_debug=36)
        base   = s.pixels(f"normals_base_{int(direction)}", shader_debug=BASE_COLOR)
        if direction == 0.0:
            pngs.append(s.render("normals_lit_0", output="png"))
            pngs.append(s.render("normals_normal_0", output="png", shader_debug=VERTEX_NORMAL))
            for label, column in zip(labels, columns):
                changed = changed_count(rest_normal, normal, column)
                check(f"normals: the {label}'s normal image follows the lean", changed >= MIN_CHANGED_PIXELS,
                      f"{changed} of {len(column)} pixels differ")
        trunk = lower_trunk(world, base, pieces[0], lowest)
        tilt, side, lean, count = trunk_tilt(decode_normals(normal), world, trunk)
        predicted = -math.sin(lean - rest_lean) * side
        ratio = ((tilt - rest_tilt) / predicted) if predicted != 0.0 else 0.0
        check(f"normals: the tree's trunk frame turns with a lean toward {'+X' if sign > 0.0 else '-X'}",
              (sign * lean > sign * rest_lean) and (sign * (tilt - rest_tilt) < 0.0) and (NORMAL_TILT_RATIO[0] <= ratio <= NORMAL_TILT_RATIO[1]),
              f"{count} pixels, lean {math.degrees(lean):.2f} degrees, tilt {tilt:.4f} (rest {rest_tilt:.4f}), predicted {predicted:.4f}, ratio {ratio:.2f}")
    s.set_wind(True, dict(NORMAL_WIND, direction_deg=0.0))
    ids = [piece["id"] for piece in pieces]
    s.e.call("set_item_flags", {"scene_name": s.scene, "ids": ids, "flags": ["foliage_animation"], "enabled": False})
    s.e.wait_idle()
    wait_until(s, lambda: not any(piece["wind"] for piece in pieces_by_name(s).values()), "no piece has a wind response")
    cleared = s.pixels("normals_normal_cleared", shader_debug=VERTEX_NORMAL)
    differ = sum(changed_count(rest_normal, cleared, column) for column in columns)
    check("normals: with foliage animation cleared the normal image in the wind equals the wind-off one", differ == 0,
          f"{differ} of {sum(len(column) for column in columns)} pixels differ")
    s.e.call("set_item_flags", {"scene_name": s.scene, "ids": ids, "flags": ["foliage_animation"], "enabled": True})
    s.e.wait_idle()
    s.set_wind(False)
    for png in pngs:
        print(f"  normals: {png}")


def padding_of(piece):
    """The largest side of the render bounds' padding over the rest bounds (m), None without either."""
    world, render = piece.get("world_aabb"), piece.get("render_aabb")
    if not world or not render:
        return None
    return max(max(w - r for w, r in zip(world["min"], render["min"])), max(r - w for w, r in zip(world["max"], render["max"])))


def run_bounds_padding(s):
    paddings = {}
    for label, enabled, wind in [("off", False, DEFAULT_WIND), ("default", True, DEFAULT_WIND), ("strong", True, STRONG_WIND),
                                 ("limits", True, LIMIT_WIND)]:
        s.set_wind(enabled, wind)
        paddings[label] = {piece["shape"]: padding_of(piece) for piece in s.e.call("level_get_pieces", {"scene_name": s.scene})["pieces"]}
        print(f"  render bounds padding (m) at {label}: " + ", ".join(f"{shape} {value:.3f}" for shape, value in paddings[label].items()))
    shapes = [piece[0] for piece in BOUNDS_PIECES]
    check("level_get_pieces reports render_aabb for every piece", all(paddings["default"].get(shape) is not None for shape in shapes))
    if not all(paddings["default"].get(shape) is not None for shape in shapes):
        return
    check("wind off: the render bounds are the rest bounds", all(abs(paddings["off"][shape]) < 1.0e-5 for shape in shapes), json.dumps(paddings["off"]))
    check(f"default wind: every piece pads by less than {MAX_DEFAULT_PADDING} m",
          all(0.0 < paddings["default"][shape] < MAX_DEFAULT_PADDING for shape in shapes), json.dumps(paddings["default"]))
    check("the padding grows with the wind (default < strong <= limits)",
          all(paddings["default"][shape] < paddings["strong"][shape] <= paddings["limits"][shape] for shape in shapes))
    s.set_wind(False)


def ground_region(world, x_range, z_range):
    """The pixel indices of the ground inside the world xz rectangle."""
    return [i for i, (x, y, z) in enumerate(world) if (abs(y) < 0.02) and (x_range[0] <= x <= x_range[1]) and (z_range[0] <= z <= z_range[1])]


def run_bounds_shadow(e):
    scene, _ = build_scene(e, [], 0.0)
    s = Session(e, scene, 0.0, "bounds_shadow_", SHADOW_CAMERA, SHADOW_SIZE)
    e.call("create_shape", {"scene_name": scene, "shape": "box", "name": "Caster", "size": [1.0, 1.0, 1.0], "position": [0.0, 0.5, 0.0],
                            "motion_mode": "none", "material_name": "Ground Material"})
    e.wait_idle()
    s.set_wind(True, DEFAULT_WIND)
    world = s.pixels("world_position", shader_debug=36)
    # The box's shadow falls toward -Z (the sun shines toward -Z): the ground around the box and behind it.
    region = ground_region(world, (-1.5, 1.5), (-3.5, 1.0))
    without_tree = s.pixels("without_tree")
    png_without = s.render("without_tree", output="png")
    e.call("level_place_pieces", {"scene_name": scene, "pieces": [{"shape": "nature.tree", "position": [SHADOW_TREE_X, 0.0, 0.0],
                                                                   "name": "far tree", "parameters": {"species": "broadleaf", "derive": []}}]})
    e.wait_idle()
    with_tree = s.pixels("with_tree")
    png_with = s.render("with_tree", output="png")
    differ = changed_count(without_tree, with_tree, region)
    check(f"default wind: a tree {SHADOW_TREE_X} m away leaves the box's shadow region unchanged", (len(region) > 0) and (differ == 0),
          f"{differ} of {len(region)} pixels differ")
    s.set_wind(False)
    print(f"  shadow without the tree: {png_without}")
    print(f"  shadow with the tree:    {png_with}")


def run_bounds_edge(e):
    scene, pieces = build_scene(e, [("nature.tree", EDGE_TREE_X, {"species": "broadleaf", "derive": []})], 0.0)
    s = Session(e, scene, 0.0, "bounds_edge_", EDGE_CAMERA, EDGE_SIZE)
    left_of = EDGE_TREE_X + 4.0

    def tree_pixels(label):
        return sum(1 for (x, y, z) in s.pixels(label, shader_debug=36) if (y > 0.05) and (x < left_of))

    name = pieces[0]["name"]

    def paddings():
        """The render_aabb padding and the padding of the draw list entries' culling bounds, one flush after the change."""
        s.e.wait_frames(2)
        piece = s.e.call("level_get_pieces", {"scene_name": scene})["pieces"][0]
        entries = s.e.call("get_draw_lists", {"scene_name": scene, "mesh_name": name}).get("entries", [])
        boxes = [entry["world_aabb"] for entry in entries if entry.get("world_aabb")]
        if not boxes:
            return padding_of(piece), None
        union = {"min": [min(box["min"][i] for box in boxes) for i in range(3)], "max": [max(box["max"][i] for box in boxes) for i in range(3)]}
        return padding_of(piece), padding_of({"world_aabb": piece["world_aabb"], "render_aabb": union})

    # render_scene_image draws the draw lists unculled (no cull view): the refresh is shown on the entries' culling bounds.
    s.set_wind(False)
    rest = tree_pixels("rest")
    rest_padding = paddings()
    s.set_wind(True, EDGE_WIND)
    strong = tree_pixels("strong")
    png_strong = s.render("strong", output="png")
    strong_padding = paddings()
    s.set_wind(True, DEFAULT_WIND)
    default = tree_pixels("default")
    png_default = s.render("default", output="png")
    default_padding = paddings()
    print(f"  view edge tree padding (render_aabb, draw list entries): off {rest_padding}, strong {strong_padding}, default {default_padding}")
    check("view edge: the tree's rest pose lies outside the view", rest == 0, f"{rest} pixels")
    check("view edge: in a strong wind the tree leans into the view", strong > 0, f"{strong} pixels")
    check("view edge: back at the default wind the tree is outside the view again", default == 0, f"{default} pixels")
    matches = all((entry is not None) and (abs(entry - piece) < 1.0e-3) for piece, entry in (rest_padding, strong_padding, default_padding))
    check("the draw list entries' culling bounds follow the wind at each change (grown at strong, shrunk at default)",
          matches and (strong_padding[1] > default_padding[1] > rest_padding[1]),
          f"off {rest_padding}, strong {strong_padding}, default {default_padding}")
    s.set_wind(False)
    print(f"  view edge, strong wind:  {png_strong}")
    print(f"  view edge, default wind: {png_default}")


def run_continuity(s, pieces):
    s.set_wind(False)
    world = s.pixels("continuity_world_rest", shader_debug=36)
    plant = [i for i, (_, y, _) in enumerate(world) if y > 0.03]
    print(f"  continuity: {len(plant)} plant pixels")
    s.set_wind(True, CONTINUITY_WIND)
    s.advance(CONTINUITY_WARMUP)
    edits = [("speed", dict(CONTINUITY_WIND, speed=5.1)), ("direction", dict(CONTINUITY_WIND, speed=5.1, direction_deg=1.0))]
    for label, wind in edits:
        before = s.pixels(f"continuity_{label}_before")
        s.render(f"continuity_{label}_before", output="png")
        s.set_wind(True, wind)
        after = s.pixels(f"continuity_{label}_after")
        s.render(f"continuity_{label}_after", output="png")
        s.advance(CONTINUITY_STEP)
        moved = s.pixels(f"continuity_{label}_moved")
        edit_change = mean_change(before, after, plant)
        step_change = mean_change(after, moved, plant)
        check(f"continuity: a small {label} edit changes the plants less than {CONTINUITY_STEP} s of motion does",
              (step_change > 0.0) and (edit_change < CONTINUITY_RATIO * step_change),
              f"mean change {edit_change:.5f} by the edit, {step_change:.5f} by the time step (ratio {edit_change / max(step_change, 1e-12):.3f})")
    s.set_wind(False)


PICKING_PIECES = [("nature.tree", 0.0, {"species": "broadleaf", "derive": []})]
PICKING_WIND   = {"direction_deg": 0.0, "speed": 30.0, "turbulence": 0.0, "gust_strength": 0.0}
PICKING_EYE_Z  = 10.0
PICKING_STEP   = 3     # scan step (viewport pixels)
# Each difference set of the swayed and the rest scan holds at least this many samples; the two rest scans (ID render and
# raytrace) differ by at most PICKING_EDGE samples (an edge rounding at each silhouette crossing).
PICKING_MIN_SAMPLES = 3
PICKING_EDGE        = 4


def pick_row(s, viewport, x_range, name):
    """The scan positions (viewport pixels on the center row) whose pick_at nearest hit is the named node. pick_at arms
    the ID pass at the position; the ID readback lands frames later, so each position is read again after two frames."""
    y = 0.5 * viewport["height"]
    first = {"viewport": viewport["title"], "x": float(x_range[0]), "y": y}
    s.e.call("pick_at", first)
    s.e.wait_frames(8)  # the ID passes of the state before this scan leave the readback ring
    hits = set()
    for x in range(x_range[0], x_range[1] + 1, PICKING_STEP):
        arguments = {"viewport": viewport["title"], "x": float(x), "y": y}
        s.e.call("pick_at", arguments)
        s.e.wait_frames(2)
        pick = s.e.call("pick_at", arguments)
        if (pick.get("nearest") or {}).get("node") == name:
            hits.add(x)
    return hits


def trunk_hit(s, name):
    """The raycast tool's mask is the hover ray's (pickable_static): does a ray through the trunk hit the named node."""
    hit = s.e.call("raycast", {"scene_name": s.scene, "origin": [PICKING_PIECES[0][1], 0.5, PICKING_EYE_Z], "direction": [0.0, 0.0, -1.0]})
    return hit.get("hit", False) and (hit.get("node_name") == name)


def run_picking(s, pieces):
    import curve_verify as cv  # noqa: E402 - the scene camera and viewport helpers
    name = pieces[0]["name"]
    tree_id = pieces[0]["id"]

    def has_wind():
        return pieces_by_name(s)[name]["wind"]

    s.set_wind(True, PICKING_WIND)
    piece = pieces_by_name(s)[name]
    world, render = piece["world_aabb"], piece["render_aabb"]
    height = 0.6 * world["max"][1]
    x0 = PICKING_PIECES[0][1]
    cv.set_camera(s.e, s.scene, [x0, height, PICKING_EYE_Z], [x0, height, 0.0])
    viewport = cv.viewport_of(s.e, s.scene)
    left, right = cv.ndc_of(viewport, [render["min"][0] - 0.5, height, 0.0]), cv.ndc_of(viewport, [render["max"][0] + 0.5, height, 0.0])
    x_range = [max(1, int((0.5 + 0.5 * left[0]) * viewport["width"])), min(int(viewport["width"]) - 2, int((0.5 + 0.5 * right[0]) * viewport["width"]))]
    print(f"  picking: viewport {viewport['title']} {viewport['width']}x{viewport['height']}, scan x {x_range} at crown height {height:.2f} m")

    check("picking: the placed tree has a wind response", has_wind())
    check("picking: the CPU raytrace leaves the flagged tree out (a raycast through the trunk misses it)", not trunk_hit(s, name))
    s.set_wind(False, PICKING_WIND)
    off = pick_row(s, viewport, x_range, name)
    s.set_wind(True, PICKING_WIND)
    swayed = pick_row(s, viewport, x_range, name)
    s.e.call("set_item_flags", {"scene_name": s.scene, "ids": [tree_id], "flags": ["foliage_animation"], "enabled": False})
    s.e.wait_idle()
    wait_until(s, lambda: not has_wind(), "the tree has no wind response")
    cleared_hit = trunk_hit(s, name)
    rest = pick_row(s, viewport, x_range, name)
    print(f"  picking: hovered samples flagged wind off {len(off)}, flagged in the wind {len(swayed)}, cleared in the wind {len(rest)}")

    sway_only = sorted(swayed - rest)
    rest_only = sorted(rest - swayed)
    check("picking: wind off, the ID render hovers the flagged tree where the raytrace hovers it cleared",
          (len(rest) > 0) and (len(off ^ rest) <= PICKING_EDGE), f"{len(off ^ rest)} samples differ of {len(rest)}")
    check("picking: in the wind the pointer hovers the tree off its rest pose, where it sways to",
          len(sway_only) >= PICKING_MIN_SAMPLES, f"{len(sway_only)} samples, x {sway_only[:3]}..{sway_only[-3:]}")
    check("picking: in the wind a position on the rest pose that the swayed tree left does not hover it",
          len(rest_only) >= PICKING_MIN_SAMPLES, f"{len(rest_only)} samples, x {rest_only[:3]}..{rest_only[-3:]}")
    check("picking: clearing the foliage animation flag returns the tree to raytrace picking (a raycast through the trunk hits it)",
          cleared_hit)
    s.e.call("set_item_flags", {"scene_name": s.scene, "ids": [tree_id], "flags": ["foliage_animation"], "enabled": True})
    s.e.wait_idle()
    wait_until(s, has_wind, "the tree has a wind response")
    check("picking: setting the flag again leaves the tree out of the raytrace again", not trunk_hit(s, name))
    s.set_wind(False)


# Group lines: a broadleaf tree seen from +Z in the scene's viewport, the ground hidden, in a strong turbulent and gusty
# wind (every wind level moves), time frozen at a swayed pose.
LINES_PIECES   = [("nature.tree", 0.0, {"species": "broadleaf", "derive": []})]
LINES_WIND     = {"direction_deg": 0.0, "speed": 15.0, "turbulence": 1.0, "gust_strength": 0.5, "gust_size": 20.0}
LINES_EYE_Z    = 11.0
LINES_TIME     = 1.3
# Edge line pixels lie within LINES_FILL_RADIUS pixels of the drawn fill, selection outline pixels (outside the fill)
# within LINES_OUTLINE_RADIUS: at least LINES_MIN_SHARE of them, and of the rest pose lines at most LINES_REST_SHARE.
LINES_FILL_RADIUS    = 2
LINES_OUTLINE_RADIUS = 8
LINES_MIN_SHARE      = 0.97
LINES_REST_SHARE     = 0.9
LINES_NOISE          = 8


def viewport_pixels(path, viewport):
    """The RGB pixels inside the viewport rectangle of a capture_screenshot PNG, row by row."""
    width, height, data = pav.decode_png(path)
    x0, y0 = int(round(viewport["x"])), int(round(viewport["y"]))
    w, h = int(viewport["width"]), int(viewport["height"])
    pixels = []
    for y in range(max(0, y0), min(height, y0 + h)):
        row = 4 * (y * width)
        for x in range(max(0, x0), min(width, x0 + w)):
            o = row + (4 * x)
            pixels.append((data[o], data[o + 1], data[o + 2]))
    return pixels, min(width, x0 + w) - max(0, x0)


def differing(a, b):
    """The pixel indices where two screenshots differ by more than LINES_NOISE in a channel (the background shading
    moves by a few steps between frames)."""
    return {i for i, (pa, pb) in enumerate(zip(a, b))
            if (abs(pa[0] - pb[0]) > LINES_NOISE) or (abs(pa[1] - pb[1]) > LINES_NOISE) or (abs(pa[2] - pb[2]) > LINES_NOISE)}


def share_near(points, mask, width, radius):
    """The share of points with a mask pixel within radius pixels (a square neighbourhood)."""
    if not points:
        return 0.0
    near = 0
    for i in points:
        x, y = i % width, i // width
        if any(((yy * width) + xx) in mask for yy in range(y - radius, y + radius + 1) for xx in range(max(0, x - radius), min(width, x + radius + 1))):
            near += 1
    return near / len(points)


def run_lines(s, pieces):
    import curve_verify as cv  # noqa: E402 - the scene camera and viewport helpers
    name, tree_id = pieces[0]["name"], pieces[0]["id"]
    nodes = s.e.call("get_scene_nodes", {"scene_name": s.scene})
    ground = next(n for n in (nodes.get("nodes") or nodes.get("items") or []) if n.get("name") == "Ground")
    s.e.call("set_item_property", {"scene_name": s.scene, "item_id": ground["id"], "property": "visible", "value": False})
    s.e.wait_idle()
    # No gizmo and no size handles of the kit piece beside the selection outline.
    s.e.call("level_set_piece_handle_visualization", {"show": False})
    gizmo = s.e.call("set_gizmo_visibility", {})
    s.e.call("set_gizmo_visibility", {"translate": False, "rotate": False, "scale": False})
    height = 0.55 * pieces_by_name(s)[name]["world_aabb"]["max"][1]
    cv.set_camera(s.e, s.scene, [0.0, height, LINES_EYE_Z], [0.0, height, 0.0])
    viewport = cv.viewport_of(s.e, s.scene)
    print(f"  lines: viewport {viewport['title']} {viewport['width']}x{viewport['height']}")
    shots = [0]

    def shot(label):
        shots[0] += 1
        path = os.path.join(OUTPUT_DIR, f"lines_{shots[0]:02d}_{label}.png")
        s.e.call("capture_screenshot", {"path": path})
        pixels, width = viewport_pixels(path, viewport)
        return pixels, width, path

    def style(fill, edges):
        for which in ("not_selected", "selected"):
            s.e.call("set_viewport_style", {"style": which, "polygon_fill": fill, "edge_lines": edges, "corner_points": False,
                                            "polygon_centroids": False, "solid_wireframe": False})
        s.e.wait_idle()

    def pose(label):
        """The fill pixels, the edge line pixels and the selection outline pixels outside the fill of the current pose."""
        style(False, False)
        empty, width, _ = shot(f"{label}_empty")
        style(True, False)
        fill, _, _ = shot(f"{label}_fill")
        style(True, True)
        lines, _, lines_png = shot(f"{label}_lines")
        style(True, False)
        s.e.call("select_items", {"scene_name": s.scene, "ids": [tree_id]})
        s.e.wait_idle()
        style(True, True)
        selected, _, selected_png = shot(f"{label}_selected_lines")
        style(True, False)
        outlined, _, _ = shot(f"{label}_selected")
        s.e.call("select_items", {"scene_name": s.scene, "ids": []})
        s.e.wait_idle()
        fill_mask = differing(empty, fill)
        line_mask = differing(fill, lines)
        outline   = differing(fill, outlined) - fill_mask
        return fill_mask, line_mask, outline, width, (lines_png, selected_png)

    s.set_wind(False)
    rest_fill, rest_lines, rest_outline, width, _ = pose("rest")
    s.advance(LINES_TIME)
    off_fill, off_lines, _, _, _ = pose("rest_later")
    check("lines: wind off, the fill and the edge lines stay at the rest pose while time advances",
          (off_fill == rest_fill) and (off_lines == rest_lines), f"{len(off_fill ^ rest_fill)} fill, {len(off_lines ^ rest_lines)} line pixels differ")
    check("lines: wind off, the edge lines lie on the fill", share_near(rest_lines, rest_fill, width, LINES_FILL_RADIUS) >= LINES_MIN_SHARE,
          f"{share_near(rest_lines, rest_fill, width, LINES_FILL_RADIUS):.3f} of {len(rest_lines)} pixels")

    s.set_wind(True, LINES_WIND)
    s.advance(LINES_TIME)
    wind_fill, wind_lines, wind_outline, _, pngs = pose("wind")
    moved = len(wind_fill ^ rest_fill)
    check("lines: in the wind the fill leaves its rest pose", moved >= 200, f"{moved} fill pixels differ")
    rest_share = share_near(rest_lines, wind_fill, width, LINES_FILL_RADIUS)
    check("lines: the rest pose edge lines lie off the swayed fill (the check sees a rest pose line)", rest_share <= LINES_REST_SHARE,
          f"{rest_share:.3f} of {len(rest_lines)} pixels")
    line_share = share_near(wind_lines, wind_fill, width, LINES_FILL_RADIUS)
    check("lines: in the wind the edge lines lie on the swayed fill", line_share >= LINES_MIN_SHARE, f"{line_share:.3f} of {len(wind_lines)} pixels")
    rest_outline_share = share_near(rest_outline, wind_fill, width, LINES_OUTLINE_RADIUS)
    check("lines: the rest pose selection outline lies off the swayed fill (the check sees a rest pose outline)",
          rest_outline_share <= LINES_REST_SHARE, f"{rest_outline_share:.3f} of {len(rest_outline)} pixels")
    outline_share = share_near(wind_outline, wind_fill, width, LINES_OUTLINE_RADIUS)
    check("lines: in the wind the selection outline rings the swayed fill", (len(wind_outline) > 0) and (outline_share >= LINES_MIN_SHARE),
          f"{outline_share:.3f} of {len(wind_outline)} pixels (rest pose {len(rest_outline)})")
    s.advance(0.25)
    later_fill, later_lines, _, _, _ = pose("wind_later")
    later_share = share_near(later_lines, later_fill, width, LINES_FILL_RADIUS)
    check("lines: the edge lines follow the motion to a later time", (len(later_lines ^ wind_lines) > 0) and (later_share >= LINES_MIN_SHARE),
          f"{len(later_lines ^ wind_lines)} line pixels changed, {later_share:.3f} of {len(later_lines)} on the fill")
    s.set_wind(False)
    style(True, False)
    s.e.call("set_gizmo_visibility", {key: gizmo[key] for key in ("translate", "rotate", "scale") if key in gizmo})
    s.e.call("level_set_piece_handle_visualization", {"show": True})
    s.e.call("set_item_property", {"scene_name": s.scene, "item_id": ground["id"], "property": "visible", "value": True})
    s.e.wait_idle()
    for png in pngs:
        print(f"  lines: {png}")


BAKE_DIR = os.path.join(OUTPUT_DIR, "bake")


def kept_reasons(log_start):
    """reason -> count of the last world-space bake logged after log offset log_start."""
    with open(editor_build.log_path(REPO_ROOT), "r", encoding="utf-8", errors="replace") as handle:
        text = handle.read()[log_start:]
    planned = text.rfind("world-space bake planned")
    reasons = {}
    for match in re.finditer(r"world-space bake keeps (\d+) node\(s\): (.+)", text[max(planned, 0):]):
        reasons[match.group(2).strip()] = int(match.group(1))
    return reasons


def log_size():
    return os.path.getsize(editor_build.log_path(REPO_ROOT))


def run_bake(e):
    names = [f"wind {shape} {x}" for shape, x in FLAG_PIECES]
    scene, pieces = build_scene(e, FLAG_PIECES, SPECTRUM_CENTER)
    s = Session(e, scene, SPECTRUM_CENTER, "bake_")
    set_flag(s, pieces[0]["id"], False)
    wait_states(s, [(False, False), (True, True)])
    shutil.rmtree(BAKE_DIR, ignore_errors=True)
    os.makedirs(BAKE_DIR, exist_ok=True)
    path = os.path.join(BAKE_DIR, "bake_scene.glb")
    e.save(scene, path)
    e.close(scene)
    s.scene = e.load(path)
    wait_follow(s)
    s.set_wind(True)
    e.set_export_settings(s.scene, {})
    e.wait_idle()
    e.save(s.scene, path)
    check("bake: the loaded trees keep their flag states", piece_states(s) == [(False, False), (True, True)], json.dumps(piece_states(s)))

    # A kit piece carries a static physics body, which the bake keeps in its node space after the static content test.
    start = log_size()
    bake = pav.bake_world(e, s.scene)
    first = pav.world_status(e, s.scene)
    reasons = kept_reasons(start)
    print(f"  bake: {json.dumps(first)}, kept {json.dumps(reasons)}")
    check("bake: Bake World-Space Meshes keeps the flagged tree for its wind response, the cleared tree passes the static content "
          "test (kept for its physics body only) and the ground is baked",
          (bake.get("state") == "done") and first.get("available") and (first.get("admitted_count") == 1) and
          (reasons.get("wind response") == 1) and (reasons.get("physics") == 1), f"state {bake.get('state')}, kept {json.dumps(reasons)}")
    check("bake: the flagged tree keeps its wind response after the bake", pieces_by_name(s)[names[1]]["wind"])

    s.set_wind(False)
    world_rest = s.pixels("world_rest", shader_debug=36, mesh_form="world_space")
    columns = piece_pixels_of(world_rest, [pieces_by_name(s)[name] for name in names])
    s.set_wind(True)
    before = s.pixels("world_form_t0", mesh_form="world_space")
    s.advance(TIME_STEP)
    after = s.pixels("world_form_t1", mesh_form="world_space")
    moved = [changed_count(before, after, p) for p in columns]
    png = s.render("world_form_t1", output="png", mesh_form="world_space")
    check("bake: in the world-space form the flagged tree sways and the cleared one does not",
          (len(columns[0]) > 0) and (moved[0] == 0) and (moved[1] >= MIN_CHANGED_PIXELS), f"changed pixels {moved} of {[len(p) for p in columns]}")

    set_flag(s, pieces_by_name(s)[names[0]]["id"], True)
    wait_states(s, [(True, True), (True, True)])
    start = log_size()
    pav.bake_world(e, s.scene)
    second = pav.world_status(e, s.scene)
    reasons = kept_reasons(start)
    check("bake: with the flag set on both trees a second bake keeps both for their wind response and still bakes the ground",
          second.get("available") and (second.get("admitted_count") == 1) and (reasons.get("wind response") == 2) and ("physics" not in reasons),
          f"admitted {second.get('admitted_count')}, kept {json.dumps(reasons)}")
    s.set_wind(False)
    print(f"  world-space form in the wind: {png}")
    # A loaded scene's viewport stays in front of the next group's new scene, which then renders no view.
    e.close(s.scene)


SHADOW_PASS_LIGHT  = [0.0, 3.0, 0.0]
SHADOW_PASS_PIECES = [("nature.tree", 10.0, {"species": "broadleaf", "derive": []})]


def cube_faces_reached(box, light):
    """The cube faces (+X, -X, +Y, -Y, +Z, -Z) whose volume the box may reach: a face is reached when some point of the
    box has the face's axis as its dominant one, on the face's side (a superset of the exact test)."""
    lo = [box["min"][i] - light[i] for i in range(3)]
    hi = [box["max"][i] - light[i] for i in range(3)]

    def min_abs(i):
        return 0.0 if lo[i] <= 0.0 <= hi[i] else min(abs(lo[i]), abs(hi[i]))
    faces = []
    for axis in range(3):
        others = [min_abs(j) for j in range(3) if j != axis]
        for sign, extent in ((1, hi[axis]), (-1, -lo[axis])):
            faces.append((extent > 0.0) and all(extent >= other for other in others))
    return [i for i, reached in enumerate(faces) if reached]


def lamp_state(s):
    reply = s.e.call("get_scene_lights", {"scene_name": s.scene})
    for light in reply.get("lights", []):
        if light.get("name") == "Lamp":
            return light.get("shadow_cube_face_draw_counts"), ("shadow_draw_list_counts_frame_index" in reply)
    return None, False


def run_shadow_passes(e):
    scene, pieces = build_scene(e, SHADOW_PASS_PIECES, 0.0)
    e.call("create_light", {"scene_name": scene, "name": "Lamp", "type": "point", "intensity": 50.0, "position": SHADOW_PASS_LIGHT,
                            "range": 25.0})
    e.wait_idle()
    s = Session(e, scene, 0.0, "shadow_passes_")
    # The draw counts are the scene view's: its viewport must be the one shown (doc/agents/editor_runs.md).
    isolate_viewport(e.call, scene_name=scene)
    e.wait_idle()
    s.set_wind(True)
    render_aabb = pieces_by_name(s)[pieces[0]["name"]]["render_aabb"]
    reached = cube_faces_reached(render_aabb, SHADOW_PASS_LIGHT)
    print(f"  shadow passes: the tree's render bounds reach cube faces {reached}")
    for mode in ("gpu", "cpu"):
        e.call("set_culling_classification", {"mode": mode})
        e.wait_frames(8)
        s.advance(TIME_STEP)  # the passes the other mode stored are drawn once under this one
        e.wait_frames(2)
        counts_0, gpu_commands = lamp_state(s)
        s.advance(TIME_STEP)
        e.wait_frames(2)
        counts_1, _ = lamp_state(s)
        print(f"  shadow passes ({mode}): GPU-generated commands {gpu_commands}, face draw counts {counts_0} -> {counts_1}")
        if (counts_0 is None) or (counts_1 is None):
            check(f"shadow passes ({mode}): the scene view reports the lamp's cube face draw counts", False)
            continue
        redrawn = [f for f in range(6) if counts_1[f] > counts_0[f]]
        kept    = [f for f in range(6) if (f not in reached) and (counts_0[f] > 0)]
        check(f"shadow passes ({mode}): the faces the swaying tree reaches are drawn again", any(f in reached for f in redrawn),
              f"redrawn {redrawn}, reached {reached}")
        check(f"shadow passes ({mode}): every face the tree does not reach keeps its map", (len(kept) > 0) and all(counts_1[f] == counts_0[f] for f in kept),
              f"redrawn {redrawn}, not reached and drawn {kept}")
    e.call("set_culling_classification", {"mode": "gpu"})
    s.set_wind(False)


def run_bounds(e):
    scene, _ = build_scene(e, BOUNDS_PIECES, 10.0)
    run_bounds_padding(Session(e, scene, 10.0, "bounds_"))
    run_bounds_shadow(e)
    run_bounds_edge(e)


def close_scenes(editor, kept):
    """Closes a group's scenes: each holds a viewport with shadow maps, and ten of them exhaust a 12 GB GPU."""
    for name in sorted(set(editor.scene_names()) - kept):
        editor.close(name)


def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--only-sway", action="store_true", help="run only the sway group")
    parser.add_argument("--only-spectrum", action="store_true", help="run only the spectrum group")
    parser.add_argument("--only-flag", action="store_true", help="run only the foliage animation flag group")
    parser.add_argument("--only-branches", action="store_true", help="run only the branch level group")
    parser.add_argument("--only-direction", action="store_true", help="run only the wind direction lean group")
    parser.add_argument("--only-gusts", action="store_true", help="run only the gust field group")
    parser.add_argument("--only-flutter", action="store_true", help="run only the leaf flutter group")
    parser.add_argument("--only-bounds", action="store_true", help="run only the render bounds group")
    parser.add_argument("--only-normals", action="store_true", help="run only the normals group")
    parser.add_argument("--only-continuity", action="store_true", help="run only the wind edit continuity group")
    parser.add_argument("--only-picking", action="store_true", help="run only the pointer picking group")
    parser.add_argument("--only-bake", action="store_true", help="run only the world-space bake group")
    parser.add_argument("--only-shadow-passes", action="store_true", help="run only the shadow passes group")
    parser.add_argument("--only-lines", action="store_true", help="run only the edge line and selection outline group")
    args = parser.parse_args()
    run_all = not (args.only_sway or args.only_spectrum or args.only_flag or args.only_branches or args.only_direction or args.only_gusts
                   or args.only_flutter or args.only_bounds or args.only_normals or args.only_continuity or args.only_picking
                   or args.only_bake or args.only_shadow_passes or args.only_lines)

    os.makedirs(OUTPUT_DIR, exist_ok=True)
    editor = Editor(args.editor)
    try:
        editor.call("reset_editor_state")
        editor.wait_idle()
        # Manual time from the start: the frames before the freeze do not move the wind time.
        editor.call("advance_time", {"mode": "manual"})
        kept = set(editor.scene_names())
        if run_all or args.only_sway:
            scene, pieces = build_scene(editor, PIECES, ROW_CENTER)
            run_sway(Session(editor, scene), pieces)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_spectrum:
            scene, pieces = build_scene(editor, SPECTRUM_PIECES, SPECTRUM_CENTER)
            run_spectrum(Session(editor, scene, SPECTRUM_CENTER, "spectrum_"), pieces)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_flag:
            scene, pieces = build_scene(editor, FLAG_PIECES, SPECTRUM_CENTER)
            run_flag(Session(editor, scene, SPECTRUM_CENTER, "flag_"), pieces)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_branches:
            scene, pieces = build_scene(editor, BRANCH_PIECES, BRANCH_CENTER)
            run_branches(Session(editor, scene, BRANCH_CENTER, "branches_", BRANCH_CAMERA, BRANCH_SIZE), pieces)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_direction:
            scene, pieces = build_scene(editor, DIRECTION_PIECES, 0.0)
            run_direction(Session(editor, scene, 0.0, "direction_", DIRECTION_CAMERA, DIRECTION_SIZE), pieces)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_gusts:
            scene, pieces = build_scene(editor, GUST_PIECES, 0.0)
            run_gusts(Session(editor, scene, 0.0, "gusts_", GUST_CAMERA, GUST_SIZE), pieces)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_flutter:
            scene, pieces = build_scene(editor, FLUTTER_PIECES, 0.5)
            run_flutter(Session(editor, scene, 0.5, "flutter_", FLUTTER_CAMERA, FLUTTER_SIZE), pieces)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_bounds:
            run_bounds(editor)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_normals:
            scene, pieces = build_scene(editor, NORMAL_PIECES, 0.0)
            run_normals(Session(editor, scene, 0.0, "normals_", NORMAL_CAMERA, NORMAL_SIZE), pieces)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_continuity:
            scene, pieces = build_scene(editor, CONTINUITY_PIECES, CONTINUITY_X, CONTINUITY_Z)
            run_continuity(Session(editor, scene, CONTINUITY_X, "continuity_", CONTINUITY_CAMERA, CONTINUITY_SIZE), pieces)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_picking:
            scene, pieces = build_scene(editor, PICKING_PIECES, 0.0)
            run_picking(Session(editor, scene, 0.0, "picking_"), pieces)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_bake:
            run_bake(editor)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_shadow_passes:
            run_shadow_passes(editor)
            editor.call("advance_time", {"mode": "manual"})
        close_scenes(editor, kept)

        if run_all or args.only_lines:
            scene, pieces = build_scene(editor, LINES_PIECES, 0.0)
            run_lines(Session(editor, scene, 0.0, "lines_"), pieces)
        editor.call("advance_time", {"mode": "wall_clock"})
    finally:
        editor.stop()
    failed = [label for label, ok in pav.RESULTS if not ok]
    print(f"\n{len(pav.RESULTS) - len(failed)}/{len(pav.RESULTS)} checks passed")
    for label in failed:
        print(f"  FAILED: {label}")
    print_skips()
    return 1 if failed else 0


if __name__ == "__main__":
    sys.exit(main())

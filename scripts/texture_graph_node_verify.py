#!/usr/bin/env python3
"""Per-node checks of the texture graph node types (doc/editor/texture_graph.md
"Verification Strategy").

Launches its own headless editor through prepared_asset_verify.Editor
(doc/testing.md "Verify scripts"), lists the node types with
texture_graph_list_node_types, fails on a descriptor self-check failure the
list reports and on a library group that fails to load, and checks every
descriptor node and library group, or those of --only-stem / --only-nodes:

0. source: each standard source variant spans the value range and has steep
   steps, so the filters linked to it in check 2 have something to act on;
1. default: the node alone, each output exported at 64 x 64: the export
   succeeds, no value is NaN or infinite, and the image is not one constant
   unless constant is allowed (CONSTANT_BY_DEFINITION, or every input's
   default expression is constant, which the list tool reports);
2. connected: with the node's CONNECTED_PARAMETERS applied, each input linked
   alone to its source changes an output and each output is changed by some
   input; then every input linked at once, input i to source variant i: the
   exports are finite and every output has content;
3. sweep: from the connected state, each enum value, each bool state, each
   float at its extremes and an inner value, each color and size parameter
   at its extremes, one at a time: every output exports finite; an enum
   gives at least two distinct images, and a parameter's values and the
   connected state are not all one image;
4. seed: a seeded node's image changes after a reseed in the connected state;
5. reference: per channel mean and standard deviation of the check 1, check 2
   and sweep images, and the 4 x 4 block averages of the check 1 and 2 images,
   against scripts/texture_graph_reference/<stem>.json; an entry of a node the
   list no longer has under that stem fails. --record writes the entries of
   the nodes it ran into those files instead.

Every exception list below is two-sided: a listed case that no longer needs
its exception fails, so the lists hold only what they must.

--sheet writes logs/texture_graph_nodes/<stem>.png, per node output one row
of 128 x 128 cells (default, connected, then each sweep state) and
<stem>.txt naming each cell. One line is printed per failed check, then the
summary "nodes=<n> checks=<n> pass=<n> fail=<n>".
"""

import argparse
import json
import math
import os
import re
import shutil
import struct
import sys
import tempfile
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import editor_build  # noqa: E402

from erhe_mcp import DEFAULT_TIMEOUT_S  # noqa: E402
from prepared_asset_verify import REPO_ROOT, Editor  # noqa: E402

DEFAULT_EDITOR = editor_build.default_editor()
REFERENCE_DIR  = os.path.join(REPO_ROOT, "scripts", "texture_graph_reference")
SHEET_DIR      = os.path.join(REPO_ROOT, "logs", "texture_graph_nodes")
CHECK_SIZE     = 64
# Not a divisor or multiple of a noise source scale (16 - 32): at 16 x 16 every texel center sits at the
# center of a scale-16 noise cell, where a symmetric filter of the noise returns the point value.
SWEEP_SIZE     = 18
SHEET_SIZE     = 128
SHEET_COLUMNS  = 16
BLOCKS         = 4
STAT_TOLERANCE  = 0.05
BLOCK_TOLERANCE = 0.08
RESEED_VALUE   = 0.5
INNER_FRACTION = 0.3
EXPORT_TIMEOUT = 300.0

REFERENCE_FORMAT = 3

# Two renders of one value through different shader paths round to at most
# 1 LSB apart; an image "differs" when some channel moves by more than this.
DIFF_LSB = 2
# A connected render has content when some channel's standard deviation
# reaches 2 LSB: rounding noise around one constant stays below 0.5 LSB.
CONTENT_STD_AT_LEAST = 2.0 / 255.0


def noise_parameters(variant):
    """Variant k of the noise sources: seed and scale differ per input, so swapped inputs change the result."""
    scale = 16.0 + (4.0 * (variant % 5))
    return {"scale_x": scale, "scale_y": scale, "iterations": 1.0, "persistence": 0.5, "seed": round((0.137 * variant) % 1.0, 3)}


def sdf2d_parameters(variant):
    """Variant k of an off-center circle (a rotation about the center changes it): another radius and center per input."""
    return {"r": 0.3 + (0.04 * (variant % 4)), "cx": 0.15 - (0.2 * (variant % 3)), "cy": -0.1 + (0.12 * (variant % 4))}


# Input value type -> (source node type, output value type, parameters of
# variant k or None for a single variant). One octave at scale 16 - 32 spans
# nearly the full range and has gradients steep enough for edge_detect's 0.4
# threshold; check 0 tests both.
STANDARD_SOURCES = {
    "f":     ("perlin",       "f",     noise_parameters),
    "rgb":   ("perlin_color", "rgb",   noise_parameters),
    "rgba":  ("perlin_color", "rgb",   noise_parameters),
    "sdf2d": ("sdcircle",     "sdf2d", sdf2d_parameters),
    "fill":  ("bricks",       "fill",  None),
}


def weave_parameters(variant):
    """Narrow strands, so about half the texels are strand and the other half gap."""
    return {"width_x": 0.5, "width_y": 0.5}


# "<node>": input value type -> standard source replacing STANDARD_SOURCES for that node's inputs.
# Weave has sharp-edged strands; edge_detect_1 - _3 saturate on the smooth noise.
SOURCE_OVERRIDES = {
    "edge_detect_1": {"rgb": ("weave", "f", weave_parameters)},
    "edge_detect_2": {"rgb": ("weave", "f", weave_parameters)},
    "edge_detect_3": {"rgb": ("weave", "f", weave_parameters)},
    # Every brick of the bricks fill has one size and one orientation; the cairo tiles of two orientations differ.
    "fill_to_size2":        {"fill": ("cairo", "fill", None)},
    "fill_to_orientation2": {"fill": ("cairo", "fill", None)},
}
# Check 0: the first channel of a standard source's 64 x 64 export.
SOURCE_MIN_AT_MOST  = 0.1
SOURCE_MAX_AT_LEAST = 0.9
SOURCE_STD_AT_LEAST = 0.15
# At least this fraction of texels steps by more than SOURCE_EDGE_STEP to the
# next texel (a gradient near 10 per uv unit, the order edge_detect needs).
SOURCE_EDGE_STEP     = 0.15
SOURCE_EDGE_FRACTION = 0.1

# Nodes that are one constant by definition. Any other node may render a
# constant alone only when every input's default expression is constant.
CONSTANT_BY_DEFINITION = {
    "anisotropic_kuwahara__3": "a single value",
    "uniform":           "a single color",
    "uniform_greyscale": "a single value",
    "uniform_rgb":       "a single color",
    "uniform_sdf2d":     "a single distance",
    "uniform_fill":      "a single fill region",
    "colorspace_roundtrip": "white defaults survive the round trip",
    "normal_map":           "with Buffer on and the input unconnected, the buffer holds transparent black (as in Material Maker), so the alone render is the normal of a constant",
    "occlusion2":           "the input is unconnected, so the buffer of the inner blur holds transparent black and the occlusion of a constant is one value",
    "mwf_output":           "Metallic, Roughness, Normal and Occlusion (outputs 1, 2, 4, 5) are constants while the inputs are unconnected: the ORM defaults are constants and Normal is the normal map of the constant Height; the Albedo and Emission outputs are the pass-throughs of PASSTHROUGH_OUTPUTS",
    "tiler_advanced":       "output 0 is the tiled input, whose default is 0; the color map defaults read $uv but feed only the instance maps",
    "tiler_advanced_color": "output 0 is the tiled input, whose default is 1; the color map defaults read $uv but feed only the instance maps",
}

# Group outputs that pass a group input through: the output exports only while that input is linked. An unlinked
# group input has no value of its own in erhe (its default is that of the inner inputs it feeds, and a pass-through
# feeds none), so the export of the output fails with "no composable output", as that of an unconnected sink does.
# key "<type>:<output slot>" -> input name.
PASSTHROUGH_OUTPUTS = {
    "mwf_output:0": "Albedo",
    "mwf_output:3": "Emission",
}
NO_COMPOSABLE_OUTPUT = "no composable output"

# Parameters set for checks 2 - 4 (enum values by label), so the inputs and the other parameters reach the image.
CONNECTED_PARAMETERS = {
    "gaussian_blur":    ({"param0": 7, "param1": 20.0}, "at the default 2048 x 2048 grid and Sigma 4.8 texels, the blur moves an 18 x 18 export by under 2 LSB, so Direction shows nothing"),
    "anisotropic_kuwahara": ({"resolution": 7}, "at the default 2^9 grid the filter radius is a few texels, which moves an 18 x 18 export by under 2 LSB"),
    "multi_warp2":      ({"param0": 7}, "at the default 2^9 grid the height map differs by under a step from one texel to the next, so the warp moves an 18 x 18 export by under 2 LSB, so Intensity shows nothing"),
    "denoiser":         ({"param0": 7}, "at the default 2^10 grid the kernel radius of one or two texels moves an 18 x 18 export by under 2 LSB"),
    "fill_to_size2":    ({"formula": "Width"}, "the two cairo tile orientations have the same area, so Area is flat; Width differs"),
    "mesh":             ({"shape": "Input"}, "Shape 1 and Shape 2 draw a built-in block and do not read the input"),
    "roman_numerals":   ({"r": 0.3, "bevel": 1.0, "n": 8.0}, "bevel_map scales Bevel * Thickness, 0.005 at the defaults, under a texel; the default number 5 is one numeral, which has no spacing"),
    "roman_numerals_legacy": ({"r": 1.0, "bevel": 0.05, "n": 8.0}, "bevel_map scales Bevel, whose default is 0; the default number 5 is one numeral, which has no spacing"),
    "seven_segment":    ({"bevel": 0.1, "digits": 3.0}, "bevel_map scales Bevel (default 0); one digit has no spacing"),
    "sixteen_segment":  ({"b": 0.1, "dp": True}, "bevel_map scales Bevel (default 0); the decimal point parameters need Decimal Point"),
    "shear":            ({"amount": 0.5}, "Amount 0 is the identity"),
    "skew":             ({"amount": 0.5}, "Amount 0 is the identity"),
    "swirl":            ({"angle": 180.0}, "Angle 0 is the identity"),
    "magnify":          ({"scale": 2.0}, "Scale 1 is the identity, whatever the s map"),
    "warp":             ({"amount": 0.5}, "Amount 0 is the identity, whatever the height and strength maps"),
    "directional_warp": ({"angle": 90.0}, "anglemap scales Angle, whose default is 0"),
    "refract":          ({"refract": 1.5}, "a refraction index of 1 does not bend, whatever the height map"),
    "smooth_minmax":    ({"default_in1": 0.5, "default_in2": 0.5, "k": 0.1}, "an input linked alone meets the other's default 0, min(noise, 0) = 0"),
    "alter_hsv":        ({"all": 1.0}, "at All 0.2 the maps move a channel by under 3 LSB"),
    "color_pick":       ({"threshold": 0.3, "falloff": 0.2}, "at threshold 0.01 and falloff 0 no noise texel is near the picked color"),
    "bricks":           ({"round": 0.25}, "round_map scales Round, whose default is 0"),
    "bricks_legacy":        ({"round": 0.25}, "round_map scales Round, whose default is 0"),
    "bricks_uneven":        ({"round": 0.25}, "round_map scales Round, whose default is 0"),
    "bricks_uneven2_2":     ({"round": 0.25}, "round_map scales Round, whose default is 0"),
    "bricks_uneven3_2":     ({"round": 0.25}, "round_map scales Round, whose default is 0"),
    "bricks_uneven4":       ({"round": 0.25}, "round_map scales Round, whose default is 0"),
    "skewed_bricks":        ({"round": 0.25}, "round_map scales Round, whose default is 0"),
    "skewed_uneven_bricks": ({"round": 0.25}, "round_map scales Round, whose default is 0"),
    "shape":            ({"shape": "Polygon"}, "the default Circle has no sides"),
    "rotate":           ({"rotate": 45.0}, "the center does not matter at rotation 0"),
    "transform":        ({"rotate": 45.0, "translate_x": 0.3, "translate_y": 0.3}, "the extremes of Rotate, +-720 degrees, repeat rotation 0; the tx, ty and r maps scale Translate and Rotate, whose default is 0"),
    "scale":            ({"scale_x": 2.0, "scale_y": 2.0}, "the center does not matter at scale 1"),
    "supersample":      ({"size": 4}, "at the default size 2^9 the window is under a texel, so Count changes the average by under 3 LSB"),
    "tiler_advanced":       ({"translate_x": 0.3, "translate_y": 0.3, "rotate": 45.0}, "the tr_x, tr_y and r maps scale Translate and Rotate, whose default is 0"),
    "tiler_advanced_color": ({"translate_x": 0.3, "translate_y": 0.3, "rotate": 45.0, "variations": True}, "the tr_x, tr_y and r maps scale Translate and Rotate, whose default is 0; the seed reaches the image only through the input variation"),
    "circle_splatter_color": ({"variations": True}, "the seed reaches the image only through the input variation at Rnd Rotate, Rnd Scale and Rnd Opacity 0"),
    "crop":             ({"x1": -0.25, "x2": 0.25, "keep_aspect": True}, "the full default rectangle samples only inside, so the edge modes and the preview are unseen"),
    "kaleidoscope":     ({"variations": True}, "the seed reaches the image only through the input variation (the sector index)"),
    "kaleidoscope_legacy": ({"variations": True}, "the seed reaches the image only through the input variation (the sector index)"),
    "splines":          ({"splines": [{"x": 0.2, "y": 0.5, "width": 0.1, "offset": 0.0}, {"x": 0.4, "y": 0.2, "width": 0.1, "offset": 0.0},
                                      {"x": 0.6, "y": 0.8, "width": 0.1, "offset": 0.0}, {"x": 0.8, "y": 0.5, "width": 0.1, "offset": 1.0}]},
                         "the default splines are empty, which draws nothing whatever the inputs; one bezier shows the edge and the fill"),
    "custom_uv2":       ({"inputs": "4", "sx": 0.5, "sy": 0.5}, "with one input the tile offset floor(rand * 1) is 0, so the seed does not reach the image, and Clamp, Repeat and Extend agree inside the unit square; a scale under 1 leaves it"),
}

# "<node>:<input>": linking the input alone changes no output.
INPUT_SAME_OK = {
    "warp_dilation2_nobuf:hm": "the in input is unconnected, 0, and a dilation of 0 is 0 whatever the height map",
    "multi_warp2_edge_detect_3_3_3:heightmap": "the in input is unconnected, a constant, and a warp of a constant is that constant whatever the heightmap",
    "morphology3_shape_3:inx": "the output reads in2 at the best uv, and in2 is unconnected, a constant",
    "morphology3_shape_3:iny": "the output reads in2 at the best uv, and in2 is unconnected, a constant",
    "anisotropic_kuwahara_shader_1:b": "the in input is unconnected, black, and a Kuwahara filter of a constant is that constant whatever the tensor",
    "gaussian_blur_x:amount": "the in input is unconnected, a constant, and a blur of a constant is that constant whatever the amount",
    "gaussian_blur_y:amount": "the in input is unconnected, a constant, and a blur of a constant is that constant whatever the amount",
    "gaussian_blur_x_hq:amount": "the in input is unconnected, a constant, and a blur of a constant is that constant whatever the amount",
    "gaussian_blur_y_hq:amount": "the in input is unconnected, a constant, and a blur of a constant is that constant whatever the amount",
    "directional_blur2_edge_detect_3_3_2:amount": "the in input is unconnected, a constant, and a blur of a constant is that constant whatever the amount",
    "slope_blur2_edge_detect_3_3_2:heightmap": "the in input is unconnected, a constant, and a blur of a constant is that constant whatever the heightmap",
    "gaussian_blur:amount":    "the input is unconnected, so the buffer holds transparent black, as in Material Maker, and a blur of black is black whatever the amount",
    "directional_noise_tiler_2:mask": "the in input is unconnected, 0, so every tile adds 0 whatever the mask; the mask reaches only the instance map, where it drops a tile below 0.01, which the standard source does not do at this node's tile centers",
    "directional_noise_tiler_5:mask": "the in input is unconnected, 0, so every tile adds 0 whatever the mask; the mask reaches only the instance map, where it drops a tile below 0.01, which the standard source does not do at this node's tile centers",
    "clouds_noise2_tiler_2:mask": "the in input is unconnected, 0, so every tile adds 0 whatever the mask; the mask reaches only the instance map, where it drops a tile below 0.01, which the standard source does not do at this node's tile centers",
    "clouds_noise2_tiler:mask": "the in input is unconnected, 0, so every tile adds 0 whatever the mask; the mask reaches only the instance map, where it drops a tile below 0.01, which the standard source does not do at this node's tile centers",
    "clouds_noise2_tiler_5:mask": "the in input is unconnected, 0, so every tile adds 0 whatever the mask; the mask reaches only the instance map, where it drops a tile below 0.01, which the standard source does not do at this node's tile centers",
    "clouds_noise2_tiler_3:mask": "the in input is unconnected, 0, so every tile adds 0 whatever the mask; the mask reaches only the instance map, where it drops a tile below 0.01, which the standard source does not do at this node's tile centers",
    "dirt_tiler_5:mask": "the in input is unconnected, 0, so every tile adds 0 whatever the mask; the mask reaches only the instance map, where it drops a tile below 0.01, which the standard source does not do at this node's tile centers",
    "dirt_math_2:in2": "the compound sets the operation sin(A*B) and in1 is unconnected, 0, so the output is sin(0) = 0 whatever B, as in Material Maker",
    "dirt_math_3:in2": "the compound sets the operation sin(A*B) and in1 is unconnected, 0, so the output is sin(0) = 0 whatever B, as in Material Maker",
    "gaussian_blur_hq:amount": "the input is unconnected, so the buffer holds transparent black, as in Material Maker, and a blur of black is black whatever the amount",
    "directional_blur2:amount": "the input is unconnected, so the buffer holds transparent black, as in Material Maker, and a blur of black is black whatever the amount",
    "slope_blur2:heightmap":   "the input is unconnected, so the buffer holds transparent black, as in Material Maker, and a blur of black is black whatever the heightmap",
    "multi_warp2:heightmap": "the in input is unconnected, a constant, and a warp of a constant is that constant whatever the heightmap",
    "warp_dilation3:port0":  "port1 (the image) is unconnected, black, and a dilation of black is black whatever the height map port0",
    "dilate:source": "the mask is unconnected (a black buffer), so nothing is dilated and the output is black whatever the source",
    "dilate_dilate_pass_3:source": "the distance input is unconnected (0), so the output is black whatever the source",
    "normal2height_normal2height_base:nm": "h is unconnected (0), so the output is the small sum of the nm term over the symmetric kernel, under 2 LSB",
    "normal2height_normal2height_base:q": "h is unconnected (0), so the weights q sets multiply a constant and the output stays 0",
    "switch:in2":           "Source = Input 1 reads in1 only; check 3 selects each input (ENUM_ALL_DISTINCT)",
    "switch:in3":           "Source = Input 1 reads in1 only; check 3 selects each input (ENUM_ALL_DISTINCT)",
    "switch:in4":           "Source = Input 1 reads in1 only; check 3 selects each input (ENUM_ALL_DISTINCT)",
    "switch_grayscale:in2": "Source = Input 1 reads in1 only; check 3 selects each input (ENUM_ALL_DISTINCT)",
    "switch_grayscale:in3": "Source = Input 1 reads in1 only; check 3 selects each input (ENUM_ALL_DISTINCT)",
    "switch_grayscale:in4": "Source = Input 1 reads in1 only; check 3 selects each input (ENUM_ALL_DISTINCT)",
    "switch_rgb:in2":       "Source = Input 1 reads in1 only; check 3 selects each input (ENUM_ALL_DISTINCT)",
    "switch_rgb:in3":       "Source = Input 1 reads in1 only; check 3 selects each input (ENUM_ALL_DISTINCT)",
    "switch_rgb:in4":       "Source = Input 1 reads in1 only; check 3 selects each input (ENUM_ALL_DISTINCT)",
    "normal_blend2:a1":     "b and l1 default to the same flat normal, so the opacity has nothing to blend",
    "fill_to_color2:map":   "the edge color shows while in is unconnected (an empty fill), so map is not read",
    "warp:strength_map":    "it scales the slope of d, which is flat while d is unconnected",
    "custom_tiles:mortar_map":"the unconnected shape is the constant 0, so (0 - Mortar) / Bevel clamps to 0 whatever the maps",
    "custom_tiles:bevel_map":"the unconnected shape is the constant 0, so (0 - Mortar) / Bevel clamps to 0 whatever the maps",
    "tiler:mask": "the input default is 0, so no tile draws anything whatever the mask",
    "tiler_color:mask": "the input default has alpha 0, so no tile draws anything whatever the mask",
    "tiler_advanced:mask": "the input default is 0, so the tiled output and the maps stay constant whatever the mask",
    "splatter:mask": "the input default is 0, so no splat draws anything whatever the mask",
    "splatter_color:mask": "the input default has alpha 0, so no splat draws anything whatever the mask",
    "circle_splatter:mask": "the input default is 0, so no splat draws anything whatever the mask",
    "layer_variations:mask": "the unconnected input in is the constant 1, and mix(1, 1, mask) is 1 whatever the mask",
    "custom_uv2:map": "the unconnected input in1 is the constant vec4(1.0), so the sampling coordinate does not matter",
    "fill2_dilate_pass_3:distance": "the unconnected source is the constant vec4(1.0) and Amount 1 makes the distance factor 1, so the distance changes nothing",
    "fill_from_colors_fill_iterate:colors": "the unconnected in input is the zero-size fill vec4(0.0), for which the code returns before it reads colors",
    "fill_from_colors_fill_preprocess:trigger": "Material Maker's code does not read trigger; the link only orders the preprocess after the input buffer",
    "sd_mask_to_sdf_6520:mask": "the unconnected in input gives the distance sqrt(2), which the SDF preview draws black (1 - d * d < 0) whatever sign the mask gives it",
    "mwf_mix:c1": "h1 is unconnected, 0, so the index stays 0 and the output is the else-branch constant whatever the channel input",
    "mwf_mix:orm1": "h1 is unconnected, 0, so the index stays 0 and the output is the else-branch constant whatever the channel input",
    "mwf_mix:em1": "h1 is unconnected, 0, so the index stays 0 and the output is the else-branch constant whatever the channel input",
    "mwf_mix:nm1": "h1 is unconnected, 0, so the index stays 0 and the output is the else-branch constant whatever the channel input",
    "mwf_mix_smooth:c2": "h1 and h2 are unconnected, 0, so the mix factor is smoothstep(0) = 0 and the output is the first input whatever the second",
    "mwf_mix_smooth:orm2": "h1 and h2 are unconnected, 0, so the mix factor is smoothstep(0) = 0 and the output is the first input whatever the second",
    "mwf_mix_smooth:em2": "h1 and h2 are unconnected, 0, so the mix factor is smoothstep(0) = 0 and the output is the first input whatever the second",
    "mwf_mix_smooth:nm2": "h1 and h2 are unconnected, 0, so the mix factor is smoothstep(0) = 0 and the output is the first input whatever the second",
}
# "<node>:<slot>": no input linked alone changes the output.
OUTPUT_SAME_OK = {
    "spherize:1":        "the inside mask depends on the center and radius only",
    "spherize:2":        "the r - f field depends on the center and radius only",
    "sixteen_segment:1": "the display mask does not read bevel_map",
    "decompose:3":       "the alpha of the rgb standard source is 1",
    "colorspace_roundtrip:4": "the source alpha, as decompose:3",
    "bricks:1":          "the brick rectangle does not read the maps",
    "mwf_mix:1": "no input linked alone changes it: h1 alone picks the else-branch constant, and the channel inputs alone do not pick a channel",
    "mwf_mix:2": "no input linked alone changes it: h1 alone picks the else-branch constant, and the channel inputs alone do not pick a channel",
    "mwf_mix:3": "no input linked alone changes it: h1 alone picks the else-branch constant, and the channel inputs alone do not pick a channel",
    "mwf_mix:4": "no input linked alone changes it: h1 alone picks the else-branch constant, and the channel inputs alone do not pick a channel",
    "bricks_legacy:1": "it depends on the brick rectangle and the seed only, not the maps",
    "bricks_legacy:2": "it depends on the brick rectangle and the seed only, not the maps",
    "bricks_legacy:3": "it depends on the brick rectangle and the seed only, not the maps",
    "bricks_legacy:4": "it depends on the brick rectangle and the seed only, not the maps",
    "bricks_legacy:6": "it depends on the brick rectangle and the seed only, not the maps",
    "bricks_uneven:1": "it depends on the brick rectangle and the seed only, not the maps",
    "bricks_uneven:2": "it depends on the brick rectangle and the seed only, not the maps",
    "bricks_uneven:3": "it depends on the brick rectangle and the seed only, not the maps",
    "bricks_uneven:4": "it depends on the brick rectangle and the seed only, not the maps",
    "bricks_uneven:6": "it depends on the brick rectangle and the seed only, not the maps",
    "bricks_uneven2_2:1":   "the brick rectangle does not read the maps",
    "bricks_uneven3_2:1":   "the brick rectangle does not read the maps",
    "bricks_uneven4:1":     "the brick rectangle does not read the maps",
    "skewed_bricks:1":            "the skewed brick uv depends on the brick geometry only, not the maps",
    "skewed_bricks:2":            "the skewed corner uv depends on the brick geometry only, not the maps",
    "skewed_bricks:3":            "the brick fill depends on the brick geometry only, not the maps",
    "skewed_bricks:4":            "the corner fill depends on the brick geometry only, not the maps",
    "skewed_uneven_bricks:1":     "the skewed brick uv depends on the brick geometry only, not the maps",
    "skewed_uneven_bricks:2":     "the skewed corner uv depends on the brick geometry only, not the maps",
    "skewed_uneven_bricks:3":     "the brick fill depends on the brick geometry only, not the maps",
    "skewed_uneven_bricks:4":     "the corner fill depends on the brick geometry only, not the maps",
    "fill_from_colors_fill_preprocess:0": "the output is the fill of the cell grid, which reads $uv and the size only; trigger is not read",
}
# "<node>:<slot>": the connected render is flat (standard deviation below CONTENT_STD_AT_LEAST).
FLAT_OK = {
    "anisotropic_kuwahara_shader_2:0": "the structure tensor holds squared gradients of the smooth standard source, std 0.002",
    "smooth_curvature_598_3:0": "at Size 2^12 and Width 1 the emboss steps one texel of a 4096 grid, below 2 LSB of the smooth source in an 18 x 18 export",
    "smooth_curvature_598_2:0": "at Size 2^12 and Width 2 the emboss steps two texels of a 4096 grid, below 2 LSB of the smooth source in an 18 x 18 export",
    "decompose:3":     "the alpha of the rgb standard source is 1",
    "colorspace_roundtrip:4": "the source alpha, as decompose:3",
    "occlusion2:0":    "the occlusion of the smooth standard source stays within 0.02 of white",
    "mwf_output:5":    "the occlusion of the smooth standard source, as occlusion2:0",
    "bricks_legacy:6": "every brick of the default pattern lies the same way",
    "fill2_shader_1:0": "the sign of the channel sum of the rgba standard source, whose alpha is 1, is 1 everywhere",
    "fill_iterate:0": "the rgba standard source is no preprocessed fill grid, so every merge spans more than the unit square and writes the one fill (0, 0, 1, 1)",
}
# "<node>:<parameter>": every value of the enum gives the same image in the connected state.
ENUM_SAME_OK = {
    "generalized_kuwahara:buffer": "the buffer only caches the input at full resolution, so sampling it or the input directly gives the same image",
    "normal_map:buffer": "the buffer holds the input sampled at its own resolution, which the 18 x 18 export of a smooth source cannot tell from the input itself",
    "smooth_curvature2:param4": "the buffer holds the input sampled at its own resolution, which the 18 x 18 export of a smooth source cannot tell from the input itself",
    "controlled_variations:variable": "the standard source reads no controlled variation (only these four nodes do), so Variable and the value do not change the image",
    "iterate_variations:variable": "the standard source reads no controlled variation (only these four nodes do), so Variable and the value do not change the image",
    "layer_variations:variable": "the standard source reads no controlled variation (only these four nodes do), so Variable and the value do not change the image",
    "layer_variations_color:variable": "the standard source reads no controlled variation (only these four nodes do), so Variable and the value do not change the image",
    "symmetric_nearest_neighbor:buffer": "the buffer only caches the input at the filter's resolution, so sampling it or the input directly gives the same image",
}
# "<node>:<parameter>": every value of the enum gives a different image in the connected state.
ENUM_ALL_DISTINCT = {
    "switch:source":           "each value selects another input, linked to its own source variant",
    "switch_grayscale:source": "each value selects another input, linked to its own source variant",
    "switch_rgb:source":       "each value selects another input, linked to its own source variant",
}
# "<node>:<parameter>": the parameter's extremes and inner value give the image of the connected state.
EXTREME_SAME_OK = {
    "directional_noise_fbm2_2:persistence": "the compound sets Iterations 1, and fbm2's one octave divided by its own weight does not depend on persistence",
    "directional_noise_fbm2_3:persistence": "the compound sets Iterations 1, and fbm2's one octave divided by its own weight does not depend on persistence",
    "normal2height_normal2height_base:scale": "scale multiplies the nm term, which the symmetric kernel cancels to under 2 LSB at 18 x 18",
    "slope_dilate_pass_1:p": "steps divides by max(1.0, p) and p is at most 1, so p changes nothing",
    "slope_dilate_pass_2:p": "steps divides by max(1.0, p) and p is at most 1, so p changes nothing",
    "fill_to_color2:edgecolor":        "the edge color shows only where the fill has zero size; no fill output has such a region (the corner fill of bricks is corner x corner everywhere)",
    "fill_to_random_grey2:edgecolor":  "the edge color shows only where the fill has zero size; no fill output has such a region (the corner fill of bricks is corner x corner everywhere)",
    "fill_to_random_color:edgecolor":  "the edge color shows only where the fill has zero size; no fill output has such a region (the corner fill of bricks is corner x corner everywhere)",
    "fill_to_random_color2:edgecolor": "the edge color shows only where the fill has zero size; no fill output has such a region (the corner fill of bricks is corner x corner everywhere)",
    "fill_to_random_color3:edgecolor": "the edge color shows only where the fill has zero size; no fill output has such a region (the corner fill of bricks is corner x corner everywhere)",
    "controlled_variations:v1": "the standard source reads no controlled variation (only these four nodes do), so Variable and the value do not change the image",
    "variations_sdf2d:v1": "the sdcircle standard source reads no seed, so the seed modifier does not change the image",
    "variations_sdf2d:v2": "the sdcircle standard source reads no seed, so the seed modifier does not change the image",
    "variations_sdf2d:v3": "the sdcircle standard source reads no seed, so the seed modifier does not change the image",
    "variations_sdf2d:v4": "the sdcircle standard source reads no seed, so the seed modifier does not change the image",
    "variations_sdf2d:v5": "the sdcircle standard source reads no seed, so the seed modifier does not change the image",
    "auto_tones:size": "the minimum and maximum of the input do not depend on the resolution the zone reduces them at",
}
# "<node>:<sweep state>": the sweep state has non-finite values, as in Material Maker.
NONFINITE_OK = {
    "gaussian_blur_x_hq:quality=min": "with Quality 1 the step skips the center tap, and a texel whose Amount is near 0 has a zero kernel sum, so the blur divides 0 by 0, as in Material Maker's code",
    "gaussian_blur_y_hq:quality=min": "with Quality 1 the step skips the center tap, and a texel whose Amount is near 0 has a zero kernel sum, so the blur divides 0 by 0, as in Material Maker's code",
    "denoiser_voronoi_2:threshold=min": "Sharpening 0 divides by the zero threshold in the smartDeNoise code, as in Material Maker",
    "gaussian_blur_hq:param0=min":  "when the step skips the center tap, a texel whose Amount is near 0 has a zero kernel sum and the blur divides 0 by 0, as in Material Maker's gaussian_blur_x_hq code",
    "gaussian_blur_hq:param4=min":  "when the step skips the center tap, a texel whose Amount is near 0 has a zero kernel sum and the blur divides 0 by 0, as in Material Maker's gaussian_blur_x_hq code",
    "gaussian_blur_hq:param4=inner": "when the step skips the center tap, a texel whose Amount is near 0 has a zero kernel sum and the blur divides 0 by 0, as in Material Maker's gaussian_blur_x_hq code",
    "denoiser:param3=min": "Sharpening 0 divides by the zero threshold in the smartDeNoise code, as in Material Maker",
    "smooth_curvature2:param3=min": "Radius 0 divides 0 by 0 in the curvature code (r / q and the division by radius), as in Material Maker",
    "hbao_voronoi_2:threshold=min": "Sharpening 0 divides by the zero threshold in the smartDeNoise code, as in Material Maker",
    "normal2height_edge_detect_1:amount=min": "Amount 0 divides by the zero amount, as in Material Maker",
    "slope_dilate_pass_1:d=min": "Length 0 divides by the zero d, as in Material Maker",
    "slope_dilate_pass_2:d=min": "Length 0 divides by the zero d, as in Material Maker",
    "smooth_curvature2_598:radius=min": "Radius 0 divides 0 by 0 in the curvature code, as in Material Maker",
    "pattern:mix=Pow": "pow() of the sine wave 0.5 - 0.5 cos, which rounds below 0 at its minimum, as in Material Maker",
    "tones:in_min=max": "In Black = In White divides by zero in Material Maker's adjust_levels",
    "tones:in_max=min": "In White = In Black divides by zero in Material Maker's adjust_levels",
    "tones:in_mid=min": "In Mid = In Black divides by zero in Material Maker's adjust_levels",
    "tones:in_mid=max": "In Mid = In White divides by zero in Material Maker's adjust_levels",
    "skewed_bricks:rows=min": "Rows 0 makes the brick height 1 / 0, as in Material Maker",
    "skewed_bricks:columns=min": "Columns 0 divides by the zero column count, as in Material Maker",
    "skewed_bricks:corner=min": "Corner 0 divides by the zero corner size, as in Material Maker",
    "skewed_uneven_bricks:rows=min": "Rows 0 makes the brick height 1 / 0, as in Material Maker",
    "skewed_uneven_bricks:columns=min": "Columns 0 divides by the zero column count, as in Material Maker",
    "skewed_uneven_bricks:corner=min": "Corner 0 divides by the zero corner size, as in Material Maker",
}
# node type: why the node cannot be checked alone (its group checks it).
NOT_STANDALONE = {
    "occlusion2_fast_blur_fast_blur_shader": "it reads $in.texture and $in.size, which need a buffer behind the input; the group occlusion2_fast_blur checks it",
    "fast_blur_shader": "it reads $in.texture and $in.size, which need a buffer behind the input; the group fast_blur checks it",
}
# "<node>:<slot>": the output of the node alone (check 1) has non-finite values, as in Material Maker.
DEFAULT_NONFINITE_OK = {
    "fill_to_uv2:0": "the default fill vec4(0.0) has zero size, and stretch divides by it, as in Material Maker",
    "auto_tones:0": "the unconnected input is the constant 0.5, so its minimum equals its maximum and tones_map divides 0 by 0, as in Material Maker",
}
# Seeded nodes whose seed does not reach the image in the connected state.
RESEED_SAME_OK = {
    "variations_sdf2d": "the seed reaches the image only through the input's seed, and the sdcircle standard source reads none",
    "sdcirclerepeat": "the seed reaches the image only through the input variation, and the sdcircle standard source reads none",
}


EXCEPTION_TABLES = {
    "CONSTANT_BY_DEFINITION": CONSTANT_BY_DEFINITION, "CONNECTED_PARAMETERS": CONNECTED_PARAMETERS,
    "INPUT_SAME_OK": INPUT_SAME_OK, "OUTPUT_SAME_OK": OUTPUT_SAME_OK, "FLAT_OK": FLAT_OK,
    "ENUM_SAME_OK": ENUM_SAME_OK, "ENUM_ALL_DISTINCT": ENUM_ALL_DISTINCT, "EXTREME_SAME_OK": EXTREME_SAME_OK,
    "NONFINITE_OK": NONFINITE_OK, "DEFAULT_NONFINITE_OK": DEFAULT_NONFINITE_OK, "RESEED_SAME_OK": RESEED_SAME_OK,
    "NOT_STANDALONE": NOT_STANDALONE, "PASSTHROUGH_OUTPUTS": PASSTHROUGH_OUTPUTS,
}


class Results:
    def __init__(self):
        self.checks = 0
        self.failed = 0

    def record(self, name, number, failures):
        self.checks += 1
        if failures:
            self.failed += 1
            text = " ".join("; ".join(failures).split())
            print(f"FAIL {name} check {number}: {text}", flush=True)


# --- PNG -----------------------------------------------------------------------

def decode_png(path):
    """8-bit RGB / RGBA PNG -> (width, height, list of RGBA rows as bytes)."""
    with open(path, "rb") as file:
        data = file.read()
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError(f"not a PNG file: {path}")
    position = 8
    width = height = bit_depth = color_type = None
    idat = bytearray()
    while position + 8 <= len(data):
        length = struct.unpack(">I", data[position:position + 4])[0]
        kind   = data[position + 4:position + 8]
        chunk  = data[position + 8:position + 8 + length]
        position += 12 + length
        if kind == b"IHDR":
            width, height, bit_depth, color_type = struct.unpack(">IIBB", chunk[:10])
        elif kind == b"IDAT":
            idat += chunk
        elif kind == b"IEND":
            break
    if (bit_depth != 8) or (color_type not in (2, 6)):
        raise ValueError(f"unsupported PNG format (depth {bit_depth}, color type {color_type})")
    channels = 4 if (color_type == 6) else 3
    raw      = zlib.decompress(bytes(idat))
    stride   = width * channels
    rows     = []
    previous = bytearray(stride)
    offset   = 0
    for _ in range(height):
        filter_type = raw[offset]
        line = bytearray(raw[offset + 1:offset + 1 + stride])
        offset += 1 + stride
        for i in range(stride):
            left  = line[i - channels] if (i >= channels) else 0
            up    = previous[i]
            if filter_type == 1:
                line[i] = (line[i] + left) & 0xFF
            elif filter_type == 2:
                line[i] = (line[i] + up) & 0xFF
            elif filter_type == 3:
                line[i] = (line[i] + ((left + up) >> 1)) & 0xFF
            elif filter_type == 4:
                upper_left = previous[i - channels] if (i >= channels) else 0
                pa = abs(up - upper_left)
                pb = abs(left - upper_left)
                pc = abs(left + up - (2 * upper_left))
                predictor = left if ((pa <= pb) and (pa <= pc)) else (up if (pb <= pc) else upper_left)
                line[i] = (line[i] + predictor) & 0xFF
            elif filter_type != 0:
                raise ValueError(f"unsupported PNG filter {filter_type}")
        previous = line
        if channels == 3:
            rgba = bytearray()
            for x in range(width):
                rgba += line[(x * 3):(x * 3) + 3] + b"\xff"
            line = rgba
        rows.append(bytes(line))
    return width, height, rows


def encode_png(path, width, height, rows):
    def chunk(kind, payload):
        body = kind + payload
        return struct.pack(">I", len(payload)) + body + struct.pack(">I", zlib.crc32(body) & 0xFFFFFFFF)
    raw = b"".join(b"\x00" + row for row in rows)
    data = (b"\x89PNG\r\n\x1a\n" +
            chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0)) +
            chunk(b"IDAT", zlib.compress(raw, 6)) +
            chunk(b"IEND", b""))
    with open(path, "wb") as file:
        file.write(data)


# --- Image statistics ---------------------------------------------------------

def image_stats(width, height, rows, with_blocks=True):
    """Mean and standard deviation per channel, and BLOCKS x BLOCKS block averages, in [0, 1]."""
    count = width * height
    sums  = [0.0] * 4
    sq    = [0.0] * 4
    block_w = max(1, width // BLOCKS)
    block_h = max(1, height // BLOCKS)
    blocks = [[[0.0] * 4 for _ in range(BLOCKS)] for _ in range(BLOCKS)]
    for y, row in enumerate(rows):
        by = min(y // block_h, BLOCKS - 1)
        for x in range(width):
            bx = min(x // block_w, BLOCKS - 1)
            base = x * 4
            for c in range(4):
                value = row[base + c] / 255.0
                sums[c] += value
                sq[c]   += value * value
                blocks[by][bx][c] += value
    mean = [s / count for s in sums]
    std  = [math.sqrt(max(0.0, (q / count) - (m * m))) for q, m in zip(sq, mean)]
    stats = {
        "mean": [round(v, 4) for v in mean],
        "std":  [round(v, 4) for v in std],
    }
    if with_blocks:
        per_block = block_w * block_h
        stats["blocks"] = [[[round(v / per_block, 4) for v in cell] for cell in row] for row in blocks]
    return stats


def is_constant(rows):
    first = rows[0][0:4]
    return all(row == first * (len(row) // 4) for row in rows)


def images_differ(rows_a, rows_b):
    """True when some channel of some texel moves by more than DIFF_LSB."""
    for row_a, row_b in zip(rows_a, rows_b):
        if row_a != row_b and any(abs(a - b) > DIFF_LSB for a, b in zip(row_a, row_b)):
            return True
    return False


def any_output_differs(images_a, images_b):
    return any((slot in images_b) and images_differ(images_a[slot][2], images_b[slot][2]) for slot in images_a)


# --- Editor driving -------------------------------------------------------------

class Session:
    def __init__(self, editor, work_dir, types, results):
        self.editor   = editor
        self.work_dir = work_dir
        self.types    = {t["type"]: t for t in types}
        self.results  = results
        self.counter  = 0
        self.sources  = {}
        self.linked   = set()   # (node id, input slot) of the links made through connect()
        self.passthrough = {}   # output slot -> input slot of the node under check, from PASSTHROUGH_OUTPUTS

    def call(self, tool, arguments=None, timeout_s=DEFAULT_TIMEOUT_S):
        return self.editor.call(tool, arguments, timeout_s)

    def try_call(self, tool, arguments=None, timeout_s=DEFAULT_TIMEOUT_S):
        """(payload, None) on success, (None, error text) on an error result."""
        try:
            return self.call(tool, arguments, timeout_s), None
        except RuntimeError as error:
            return None, str(error)

    def export(self, node_id, slot, size, count_nonfinite=False):
        """(width, height, rows, reply) or an error text."""
        self.counter += 1
        path = os.path.join(self.work_dir, f"export_{self.counter}.png")
        arguments = {"node_id": node_id, "output_slot": slot, "path": path, "width": size, "height": size}
        if count_nonfinite:
            arguments["count_nonfinite"] = True
        reply, error = self.try_call("texture_graph_export_png", arguments, EXPORT_TIMEOUT)
        if error is not None:
            return error
        width, height, rows = decode_png(path)
        os.remove(path)
        return width, height, rows, reply

    def export_all(self, node_id, output_count, size, label, failures, nonfinite_ok=False, nonfinite_slots=()):
        """{slot: (width, height, rows)} of the outputs that export; a failure per error, and per non-finite
        output unless nonfinite_ok. self.nonfinite tells whether some output had a non-finite value."""
        images = {}
        self.nonfinite = False
        for slot in range(output_count):
            exported = self.export(node_id, slot, size, count_nonfinite=True)
            if slot in self.passthrough:
                open_input = (node_id, self.passthrough[slot]) not in self.linked
                if open_input and isinstance(exported, str) and (NO_COMPOSABLE_OUTPUT in exported):
                    continue
                if open_input and not isinstance(exported, str):
                    failures.append(f"{label}output {slot}: exports with its input unlinked, but it is in PASSTHROUGH_OUTPUTS")
                    continue
            if isinstance(exported, str):
                failures.append(f"{label}output {slot}: {exported}")
                continue
            width, height, rows, reply = exported
            images[slot] = (width, height, rows)
            if reply.get("nonfinite_texels", 0) != 0:
                self.nonfinite = True
                if not (nonfinite_ok or (slot in nonfinite_slots)):
                    failures.append(f"{label}output {slot}: {reply['nonfinite_texels']} non-finite texels")
            elif slot in nonfinite_slots:
                failures.append(f"{label}output {slot}: every value is finite, but it is in DEFAULT_NONFINITE_OK")
        return images

    def export_sheet(self, node_id, output_count):
        images = {}
        for slot in range(output_count):
            exported = self.export(node_id, slot, SHEET_SIZE)
            images[slot] = None if isinstance(exported, str) else exported[2]
        return images

    def add(self, node_type):
        return self.call("texture_graph_add_node", {"type": node_type})["id"]

    def connect(self, source, node_id, slot):
        _, error = self.try_call("texture_graph_connect", {
            "source_node_id": source[0], "source_slot": source[1], "sink_node_id": node_id, "sink_slot": slot
        })
        if error is None:
            self.linked.add((node_id, slot))
        return error

    def disconnect(self, source, node_id, slot):
        _, error = self.try_call("texture_graph_disconnect", {
            "source_node_id": source[0], "source_slot": source[1], "sink_node_id": node_id, "sink_slot": slot
        })
        if error is None:
            self.linked.discard((node_id, slot))
        return error

    def source(self, value_type, variant, node_type=""):
        """(node id, output slot) of variant `variant` of the standard source of value_type, or an error text."""
        standard = SOURCE_OVERRIDES.get(node_type, {}).get(value_type, STANDARD_SOURCES.get(value_type))
        if standard is None:
            return f"no standard source for type {value_type}"
        node_type, output_type, make_parameters = standard
        if (make_parameters is None) and (variant > 0):
            return f"standard source {node_type} has one variant, and the node has a second {value_type} input"
        key = (node_type, variant)
        if key not in self.sources:
            parameters = make_parameters(variant) if (make_parameters is not None) else {}
            self.sources[key] = self.make_source(node_type, variant, output_type, parameters)
        return self.sources[key]

    def make_source(self, node_type, variant, output_type, parameters):
        info = self.types.get(node_type)
        if info is None:
            return f"standard source {node_type} is not a node type of this build"
        slots = [i for i, output in enumerate(info["outputs"]) if output["type"] == output_type]
        if not slots:
            return f"standard source {node_type} has no {output_type} output"
        node_id = self.add(node_type)
        if parameters:
            _, error = self.set_parameters(node_id, parameters)
            if error is not None:
                return f"standard source {node_type}: {error}"
        failures = check_source(self, node_id, slots[0], output_type)
        self.results.record(f"{node_type} variant {variant} (standard source)", 0, failures)
        if failures:
            return f"standard source {node_type} variant {variant} failed check 0"
        return node_id, slots[0]

    def set_parameters(self, node_id, parameters):
        return self.try_call("texture_graph_set_parameter", {"node_id": node_id, "parameters": parameters})


def check_source(session, node_id, slot, output_type):
    """Check 0: the source spans the range, varies and has steep steps for edge filters."""
    if output_type not in ("f", "rgb", "rgba"):
        return []  # sdf2d / fill hold distances and fill data, not a displayable range
    exported = session.export(node_id, slot, CHECK_SIZE)
    if isinstance(exported, str):
        return [exported]
    width, height, rows = exported[0], exported[1], exported[2]
    values = [[row[x * 4] / 255.0 for x in range(width)] for row in rows]
    flat = [v for line in values for v in line]
    mean = sum(flat) / len(flat)
    std = math.sqrt(max(0.0, (sum(v * v for v in flat) / len(flat)) - (mean * mean)))
    steep = 0
    for y in range(height):
        for x in range(width):
            here = values[y][x]
            step = max(abs(values[y][(x + 1) % width] - here), abs(values[(y + 1) % height][x] - here))
            if step > SOURCE_EDGE_STEP:
                steep += 1
    failures = []
    if min(flat) > SOURCE_MIN_AT_MOST:
        failures.append(f"minimum {min(flat):.3f} above {SOURCE_MIN_AT_MOST}")
    if max(flat) < SOURCE_MAX_AT_LEAST:
        failures.append(f"maximum {max(flat):.3f} below {SOURCE_MAX_AT_LEAST}")
    if std < SOURCE_STD_AT_LEAST:
        failures.append(f"standard deviation {std:.3f} below {SOURCE_STD_AT_LEAST}")
    if (steep / len(flat)) < SOURCE_EDGE_FRACTION:
        failures.append(f"{steep} texels step over {SOURCE_EDGE_STEP}, fewer than {SOURCE_EDGE_FRACTION:.0%}")
    return failures


def new_scene(editor):
    before = set(editor.scene_names())
    editor.call("create_scene")
    deadline = time.monotonic() + 300.0
    while time.monotonic() < deadline:
        added = [name for name in editor.scene_names() if name not in before]
        if added:
            editor.wait_idle()
            return added[0]
    raise RuntimeError("create_scene: no new scene")


# --- Parameters ------------------------------------------------------------------

def resolve_value(parameter, value):
    """An enum value given by label -> its index."""
    if (parameter["kind"] == "enum") and isinstance(value, str):
        return parameter["enum_labels"].index(value)
    return value


def sweep_values(parameter):
    """(value, label) per sweep state: each enum value, each bool state, the extremes of a float, color or size."""
    name = parameter["name"]
    kind = parameter["kind"]
    if kind == "enum":
        return [(index, f"{name}={label}") for index, label in enumerate(parameter["enum_labels"])]
    if kind == "bool":
        return [(state, f"{name}={'true' if state else 'false'}") for state in (False, True)]
    if kind == "float":
        # The inner value catches a periodic parameter (an angle, a shift) whose extremes repeat the state.
        inner = parameter["min"] + (INNER_FRACTION * (parameter["max"] - parameter["min"]))
        return [(parameter["min"], f"{name}=min"), (parameter["max"], f"{name}=max"), (inner, f"{name}=inner")]
    if kind == "size":
        return [(parameter["min"], f"{name}=min"), (parameter["max"], f"{name}=max")]
    if kind == "color":
        return [([0.0, 0.0, 0.0, 0.0], f"{name}=min"), ([1.0, 1.0, 1.0, 1.0], f"{name}=max")]
    return []


def constant_allowed(info):
    """Constant by definition, or every input default is constant: it reads no $uv other than through another input."""
    if info["type"] in CONSTANT_BY_DEFINITION:
        return True
    if not info["inputs"]:
        return False
    input_call = re.compile(r"\$(" + "|".join(re.escape(pin["name"]) for pin in info["inputs"]) + r")\(\$uv\)")
    return all("$uv" not in input_call.sub("", pin["default"]) for pin in info["inputs"])


def default_only_parameters(info):
    """Parameters an input default expression reads ($name): with the inputs connected they cannot reach the image."""
    names = set()
    for parameter in info["parameters"]:
        pattern = re.compile(r"\$" + re.escape(parameter["name"]) + r"\b")
        if any(pattern.search(pin["default"]) for pin in info["inputs"]):
            names.add(parameter["name"])
    return names


def two_sided(failures, listed, holds, listed_text, unlisted_text):
    """An exception is needed exactly when the condition holds."""
    if holds and not listed:
        failures.append(unlisted_text)
    elif listed and not holds:
        failures.append(listed_text)


# --- Checks ----------------------------------------------------------------------

def compare_reference(entry, stats):
    failures = []
    for key in ("mean", "std"):
        for c, (expected, actual) in enumerate(zip(entry[key], stats[key])):
            if abs(expected - actual) > STAT_TOLERANCE:
                failures.append(f"{key}[{'rgba'[c]}] {actual:.3f} vs {expected:.3f}")
    if "blocks" in stats:
        worst = 0.0
        worst_at = None
        for y, (row_e, row_a) in enumerate(zip(entry["blocks"], stats["blocks"])):
            for x, (cell_e, cell_a) in enumerate(zip(row_e, row_a)):
                for c, (expected, actual) in enumerate(zip(cell_e, cell_a)):
                    difference = abs(expected - actual)
                    if difference > worst:
                        worst, worst_at = difference, (x, y, "rgba"[c], actual, expected)
        if worst > BLOCK_TOLERANCE:
            x, y, channel, actual, expected = worst_at
            failures.append(f"block ({x},{y}).{channel} {actual:.3f} vs {expected:.3f}")
    return failures


def compare_stats(label, reference, images, with_blocks):
    """Check 5 for one state: failures, and the stats per slot for --record."""
    failures = []
    stats_by_slot = {}
    for slot, (width, height, rows) in images.items():
        stats = image_stats(width, height, rows, with_blocks)
        stats_by_slot[str(slot)] = stats
        entry = (reference or {}).get(str(slot))
        if entry is None:
            failures.append(f"{label} output {slot}: no reference recorded")
        else:
            failures += [f"{label} output {slot}: {text}" for text in compare_reference(entry, stats)]
    return failures, stats_by_slot


def run_node(session, info, results, reference, recorded, sheet_rows):
    """Checks 1 - 5 of one node. reference: its entry, or an error text; recorded: the dict --record fills, or None."""
    node_type   = info["type"]
    outputs     = info["outputs"]
    inputs      = info["inputs"]
    parameters  = {p["name"]: p for p in info["parameters"]}
    added       = session.call("texture_graph_add_node", {"type": node_type})
    node_id     = added["id"]
    with_sheet  = sheet_rows is not None
    input_slots = {pin["name"]: slot for slot, pin in enumerate(inputs)}
    session.passthrough = {}
    for key, input_name in PASSTHROUGH_OUTPUTS.items():
        if key.split(":")[0] == node_type:
            session.passthrough[int(key.split(":")[1])] = input_slots[input_name]
    sheet_cells = {slot: [] for slot in range(len(outputs))}
    complete    = True

    # 1. default
    failures = []
    default_nonfinite = {slot for slot in range(len(outputs)) if f"{node_type}:{slot}" in DEFAULT_NONFINITE_OK}
    default_images = session.export_all(node_id, len(outputs), CHECK_SIZE, "", failures, nonfinite_slots=default_nonfinite)
    for slot, (_, _, rows) in default_images.items():
        if is_constant(rows) and not constant_allowed(info):
            failures.append(f"output {slot}: constant image {list(rows[0][0:4])}, and an input default reads $uv")
    complete = complete and (len(default_images) == (len(outputs) - len(session.passthrough))) # a pass-through output has no image while its input is unlinked
    results.record(node_type, 1, failures)
    if with_sheet:
        for slot, rows in session.export_sheet(node_id, len(outputs)).items():
            sheet_cells[slot].append(("default", rows))

    # The connected state: parameter overrides, then every input linked.
    state_values = {name: p.get("default") for name, p in parameters.items()}
    overrides, _ = CONNECTED_PARAMETERS.get(node_type, ({}, ""))
    state_images = default_images
    if overrides:
        failures = []
        values = {}
        for name, value in overrides.items():
            if name not in parameters:
                failures.append(f"CONNECTED_PARAMETERS names a parameter {name} the node does not have")
                continue
            values[name] = resolve_value(parameters[name], value)
        _, error = session.set_parameters(node_id, values)
        if error is not None:
            failures.append(f"CONNECTED_PARAMETERS: {error}")
        state_values.update(values)
        state_images = session.export_all(node_id, len(outputs), CHECK_SIZE, "overridden, unconnected: ", failures)
        if failures:
            results.record(node_type, 2, failures)

    # 2. connected
    connected_images = {}
    if inputs:
        failures = []
        sources = []
        variant_count = {}
        for pin in inputs:
            source_type = SOURCE_OVERRIDES.get(node_type, {}).get(pin["type"], STANDARD_SOURCES.get(pin["type"], (pin["type"],)))[0]
            variant = variant_count.get(source_type, 0)
            variant_count[source_type] = variant + 1
            sources.append(session.source(pin["type"], variant, node_type))
        changed_outputs = set()
        for slot, pin in enumerate(inputs):
            source = sources[slot]
            if isinstance(source, str):
                failures.append(f"input {pin['name']}: {source}")
                continue
            error = session.connect(source, node_id, slot)
            if error is not None:
                failures.append(f"input {pin['name']}: {error}")
                continue
            label = f"input {pin['name']} alone: "
            images = session.export_all(node_id, len(outputs), CHECK_SIZE, label, failures)
            error = session.disconnect(source, node_id, slot)
            if error is not None:
                failures.append(f"input {pin['name']}: disconnect: {error}")
            # A pass-through output exists only while its input is linked: it appears, which is a change.
            changed = {s for s in images if ((s not in state_images) and (s in session.passthrough)) or ((s in state_images) and images_differ(images[s][2], state_images[s][2]))}
            changed_outputs |= changed
            key = f"{node_type}:{pin['name']}"
            two_sided(failures, key in INPUT_SAME_OK, not changed,
                      f"input {pin['name']} alone changes an output, but {key} is in INPUT_SAME_OK",
                      f"linking input {pin['name']} alone changes no output")
        for slot in range(len(outputs)):
            key = f"{node_type}:{slot}"
            two_sided(failures, key in OUTPUT_SAME_OK, slot not in changed_outputs,
                      f"output {slot} changes with an input linked, but {key} is in OUTPUT_SAME_OK",
                      f"output {slot} changes with no input linked alone")
        for slot, pin in enumerate(inputs):
            source = sources[slot]
            if isinstance(source, str):
                continue
            error = session.connect(source, node_id, slot)
            if error is not None:
                failures.append(f"input {pin['name']}: {error}")
        connected_images = session.export_all(node_id, len(outputs), CHECK_SIZE, "connected: ", failures)
        for slot, (width, height, rows) in connected_images.items():
            std = max(image_stats(width, height, rows, False)["std"])
            key = f"{node_type}:{slot}"
            two_sided(failures, key in FLAT_OK, std < CONTENT_STD_AT_LEAST,
                      f"output {slot} has content (std {std:.4f}), but {key} is in FLAT_OK",
                      f"output {slot}: connected render is flat (std {std:.4f} below {CONTENT_STD_AT_LEAST:.4f})")
        complete = complete and (len(connected_images) == len(outputs))
        results.record(node_type, 2, failures)
        state_images = connected_images
        if with_sheet:
            for slot, rows in session.export_sheet(node_id, len(outputs)).items():
                sheet_cells[slot].append(("connected", rows))

    # 4. seed, in the connected state
    if info["seeded"]:
        failures = []
        seed = added["parameters"]["seed"]
        _, error = session.set_parameters(node_id, {"seed": RESEED_VALUE})
        if error is not None:
            failures.append(error)
        else:
            reseeded = session.export_all(node_id, len(outputs), CHECK_SIZE, "reseeded: ", failures)
            differs = any_output_differs(reseeded, state_images)
            if not failures:
                two_sided(failures, node_type in RESEED_SAME_OK, not differs,
                          f"an output changed after a reseed, but {node_type} is in RESEED_SAME_OK",
                          "no output changed after a reseed")
            session.set_parameters(node_id, {"seed": seed})
        results.record(node_type, 4, failures)

    # 3. sweep
    sweep_stats = {}
    sweep_images = {}
    failures = []
    swept = False
    # A periodic parameter (an angle, a phase) renders the same at both extremes, so each extreme is also compared with the state.
    default_only = default_only_parameters(info)
    state_sweep_images = session.export_all(node_id, len(outputs), SWEEP_SIZE, "sweep state: ", failures) if any(sweep_values(p) for p in parameters.values()) else {}
    for name, parameter in parameters.items():
        values = sweep_values(parameter)
        if not values:
            continue
        swept = True
        images_per_value = []
        for value, label in values:
            _, error = session.set_parameters(node_id, {name: value})
            if error is not None:
                failures.append(f"{label}: {error}")
                complete = False
                continue
            nonfinite_key = f"{node_type}:{label}"
            images = session.export_all(node_id, len(outputs), SWEEP_SIZE, f"{label} ", failures, nonfinite_key in NONFINITE_OK)
            if (nonfinite_key in NONFINITE_OK) and not session.nonfinite:
                failures.append(f"{label}: every value is finite, but {nonfinite_key} is in NONFINITE_OK")
            images_per_value.append(images)
            sweep_images[label] = images
            if len(images) != len(outputs):
                complete = False
            if with_sheet:
                for slot, rows in session.export_sheet(node_id, len(outputs)).items():
                    sheet_cells[slot].append((label, rows))
        _, error = session.set_parameters(node_id, {name: state_values[name]})
        if error is not None:
            failures.append(f"{name}: restore: {error}")
        if len(images_per_value) != len(values):
            continue
        key = f"{node_type}:{name}"
        if parameter["kind"] == "enum":
            if len(values) >= 2:
                same = not any(any_output_differs(images, images_per_value[0]) for images in images_per_value[1:])
                two_sided(failures, key in ENUM_SAME_OK, same,
                          f"{name}: the values give different images, but {key} is in ENUM_SAME_OK",
                          f"{name}: every value gives the same image")
            if key in ENUM_ALL_DISTINCT:
                for i in range(len(images_per_value)):
                    for j in range(i):
                        if not any_output_differs(images_per_value[i], images_per_value[j]):
                            failures.append(f"{values[i][1]} and {values[j][1]} give the same image, and {key} is in ENUM_ALL_DISTINCT")
        elif (parameter["kind"] in ("float", "size", "color")) and ((not inputs) or (name not in default_only)):
            compared = images_per_value + [state_sweep_images]
            same = not any(any_output_differs(compared[i], compared[j]) for i in range(len(compared)) for j in range(i))
            two_sided(failures, key in EXTREME_SAME_OK, same,
                      f"{name}: the extremes change the image, but {key} is in EXTREME_SAME_OK",
                      f"{name}: the extremes and the inner value give the image of the connected state")
    if swept:
        results.record(node_type, 3, failures)

    # 5. reference
    format_error = reference if isinstance(reference, str) else None
    entry = {} if (format_error is not None) else (reference or {})
    failures, default_stats = compare_stats("default", entry.get("default"), default_images, True)
    connected_stats = {}
    if inputs:
        state_failures, connected_stats = compare_stats("connected", entry.get("connected"), connected_images, True)
        failures += state_failures
    sweep_reference = entry.get("sweep", {})
    for label, images in sweep_images.items():
        state_failures, sweep_stats[label] = compare_stats(f"sweep {label}", sweep_reference.get(label), images, False)
        failures += state_failures
    for label in sorted(set(sweep_reference) - set(sweep_images)):
        failures.append(f"sweep {label}: the reference has a state the node no longer sweeps")
    if format_error is not None:
        failures = [format_error]
    if recorded is not None:
        if complete:
            new_entry = {"default": default_stats}
            if inputs:
                new_entry["connected"] = connected_stats
            if sweep_stats:
                new_entry["sweep"] = sweep_stats
            recorded.setdefault(info["stem"], {})[node_type] = new_entry
        else:
            print(f"{node_type}: not recorded, an export failed")
    else:
        results.record(node_type, 5, failures)

    if with_sheet:
        for slot in range(len(outputs)):
            sheet_rows.append((node_type, slot, sheet_cells[slot]))

    session.call("texture_graph_remove_node", {"node_id": node_id})


def check_stale_references(stem, reference, listed, results):
    """Check 5 over a stem's file: an entry of a node the list does not report under this stem fails."""
    if isinstance(reference, str):
        return
    failures = [f"{name} is no longer a node type of stem {stem}; re-record with --record" for name in sorted(set(reference) - listed)]
    results.record(f"{stem}.json", 5, failures)


# --- Reference files and sheets ---------------------------------------------------

def load_references(stems, record):
    """{stem: {node type: entry}}, or an error text per stem."""
    references = {}
    for stem in stems:
        path = os.path.join(REFERENCE_DIR, f"{stem}.json")
        if os.path.isfile(path):
            with open(path, "r", encoding="utf-8") as file:
                content = json.load(file)
            if content.get("format") == REFERENCE_FORMAT:
                references[stem] = content["nodes"]
            elif record:
                print(f"{os.path.relpath(path, REPO_ROOT)}: format {content.get('format')} replaced by format {REFERENCE_FORMAT}")
                references[stem] = {}
            else:
                references[stem] = (
                    f"{os.path.relpath(path, REPO_ROOT)} has reference format {content.get('format')}, "
                    f"expected {REFERENCE_FORMAT}; re-record with --record"
                )
        else:
            references[stem] = {}
    return references


def write_references(references, recorded, listed_by_stem):
    os.makedirs(REFERENCE_DIR, exist_ok=True)
    for stem, nodes in recorded.items():
        merged = dict(references.get(stem, {}))
        for name in sorted(set(merged) - listed_by_stem[stem]):
            print(f"{stem}.json: dropped {name}, no longer a node type of the stem")
            del merged[name]
        merged.update(nodes)
        path = os.path.join(REFERENCE_DIR, f"{stem}.json")
        # One line per output and state (per sweep state), so a re-record diffs per output.
        node_texts = []
        for node_type in sorted(merged):
            state_texts = []
            for state in ("default", "connected"):
                slots = merged[node_type].get(state)
                if slots is None:
                    continue
                slot_lines = [f'        "{slot}": {json.dumps(slots[slot], sort_keys=True)}' for slot in sorted(slots, key=int)]
                state_texts.append(f'      "{state}": {{\n' + ",\n".join(slot_lines) + "\n      }")
            sweep = merged[node_type].get("sweep")
            if sweep:
                label_lines = [f'        {json.dumps(label)}: {json.dumps(sweep[label], sort_keys=True)}' for label in sorted(sweep)]
                state_texts.append('      "sweep": {\n' + ",\n".join(label_lines) + "\n      }")
            node_texts.append(f'    "{node_type}": {{\n' + ",\n".join(state_texts) + "\n    }")
        with open(path, "w", encoding="utf-8", newline="\n") as file:
            file.write(f'{{\n  "format": {REFERENCE_FORMAT},\n  "nodes": {{\n' + ",\n".join(node_texts) + "\n  }\n}\n")
        print(f"recorded {len(nodes)} node(s) into {os.path.relpath(path, REPO_ROOT)}")


def write_sheet(stem, sheet_rows):
    """Per node output one or more sheet rows of cells: default, connected, then each sweep state."""
    os.makedirs(SHEET_DIR, exist_ok=True)
    layout = []  # (cell row, cell column, node type, slot, label, rows)
    cell_row = 0
    for node_type, slot, cells in sheet_rows:
        for index, (label, rows) in enumerate(cells):
            layout.append((cell_row + (index // SHEET_COLUMNS), index % SHEET_COLUMNS, node_type, slot, label, rows))
        cell_row += max(1, (len(cells) + SHEET_COLUMNS - 1) // SHEET_COLUMNS)
    width  = SHEET_COLUMNS * SHEET_SIZE
    height = max(1, cell_row) * SHEET_SIZE
    failed = b"\x40\x00\x40\xff" * SHEET_SIZE  # dark magenta marks a failed export
    rows   = [bytearray(b"\x00\x00\x00\xff" * width) for _ in range(height)]
    lines  = []
    for cell_y, cell_x, node_type, slot, label, image_rows in layout:
        lines.append(f"row {cell_y} column {cell_x}: {node_type} output {slot} {label}" + ("" if image_rows else " (export failed)"))
        start = cell_x * SHEET_SIZE * 4
        for y in range(SHEET_SIZE):
            source = image_rows[y] if image_rows else failed
            rows[(cell_y * SHEET_SIZE) + y][start:start + (SHEET_SIZE * 4)] = source
    encode_png(os.path.join(SHEET_DIR, f"{stem}.png"), width, height, [bytes(r) for r in rows])
    with open(os.path.join(SHEET_DIR, f"{stem}.txt"), "w", encoding="utf-8", newline="\n") as file:
        file.write("\n".join(lines) + "\n")


# --- Main ------------------------------------------------------------------------

def main():
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--editor", default=DEFAULT_EDITOR)
    parser.add_argument("--only-stem", default="", help="comma-separated stems to check")
    parser.add_argument("--only-nodes", default="", help="comma-separated node types to check")
    parser.add_argument("--record", action="store_true", help="write the check 1, 2 and 3 statistics as the reference")
    parser.add_argument("--sheet", action="store_true", help="write logs/texture_graph_nodes/<stem>.png and .txt")
    parser.add_argument("--keep", action="store_true", help="keep the temporary export directory")
    args = parser.parse_args()

    only_stems = {s for s in args.only_stem.split(",") if s}
    only_nodes = {s for s in args.only_nodes.split(",") if s}

    work_dir = tempfile.mkdtemp(prefix="texture_graph_node_verify_")
    editor = Editor(args.editor)
    results = Results()
    node_count = 0
    try:
        listing = editor.call("texture_graph_list_node_types")
        results.record("descriptor self-check", "list", list(listing["self_check_failures"]))
        # Descriptor nodes and library groups, whose pins and parameters the list reports from an instance.
        types = [t for t in listing["types"] if t["descriptor"] or t.get("library", False)]
        results.record("library groups", "list", [
            f"{t['type']}: {t['state']}: {t['error']}" for t in types if t.get("library", False) and (t["state"] != "loaded")
        ])
        known = {t["type"] for t in types}
        results.record("exception lists", "-", [
            f"{table_name} names {key}, and {key.split(':')[0]} is not a node type"
            for table_name, table in EXCEPTION_TABLES.items() for key in sorted(table) if key.split(":")[0] not in known
        ])
        for name in sorted(only_nodes - known):
            raise RuntimeError(f"--only-nodes: unknown node type {name}")
        selected = [
            t for t in types
            if ((not only_stems) or (t["stem"] in only_stems)) and ((not only_nodes) or (t["type"] in only_nodes))
        ]
        if not selected:
            raise RuntimeError("no node type selected")
        stems = []
        for t in selected:
            if t["stem"] not in stems:
                stems.append(t["stem"])
        listed_by_stem = {stem: {t["type"] for t in types if t["stem"] == stem} for stem in stems}
        references = load_references(stems, args.record)
        recorded = {} if args.record else None
        if not args.record:
            for stem in stems:
                check_stale_references(stem, references[stem], listed_by_stem[stem], results)

        scene = new_scene(editor)
        editor.call("create_graph_texture", {"name": "Node verify", "scene_name": scene})
        session = Session(editor, work_dir, types, results)
        for stem in stems:
            sheet_rows = [] if args.sheet else None
            stem_reference = references[stem]
            for info in (t for t in selected if t["stem"] == stem):
                if info["type"] in NOT_STANDALONE:
                    continue
                node_count += 1
                reference = stem_reference if isinstance(stem_reference, str) else stem_reference.get(info["type"])
                run_node(session, info, results, reference, recorded, sheet_rows)
            if args.sheet:
                write_sheet(stem, sheet_rows)
        if args.record:
            write_references(references, recorded, listed_by_stem)
    finally:
        try:
            editor.stop_or_raise()
        except RuntimeError as error:
            results.record("exit", 1, [str(error)])
        if not args.keep:
            shutil.rmtree(work_dir, ignore_errors=True)

    passed = results.checks - results.failed
    print(f"nodes={node_count} checks={results.checks} pass={passed} fail={results.failed}")
    return 1 if results.failed else 0


if __name__ == "__main__":
    sys.exit(main())

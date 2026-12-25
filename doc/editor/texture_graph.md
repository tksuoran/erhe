# Procedural texture graph

Stability: mostly stable

The editor's procedural texture node graph: a port of Material Maker's GLSL
composition model onto `erhe::graph`, `erhe::texgen` and the editor's graph
window. This document holds the architecture of the port, what the node library
covers against Material Maker's, and how it is verified.

Reference implementation: https://github.com/RodZill4/material-maker
(clone it locally to read the node definitions; MIT license - GLSL snippets
ported from it carry an attribution comment). Referred to below as
`<material-maker>`; record your own clone location in `memory-bank/local/`.

## Table of Contents

1. [Node Library Comparison](#node-library-comparison-erhe-vs-material-maker)
2. [Material Maker Architecture](#material-maker-architecture)
3. [erhe Existing Infrastructure](#erhe-existing-infrastructure)
4. [Architecture Decisions](#architecture-decisions)
5. [Verification Strategy](#verification-strategy)
6. [Key Files Reference](#key-files-reference)
7. [Known gaps](#known-gaps)
8. [Future work](#future-work)

---

## Node Library Comparison (erhe vs Material Maker)

Compared against Material Maker master: 392 `.mmg` node definitions under
`addons/material_maker/nodes/` plus ~19 engine-level node types in
`engine/nodes/gen_*.gd` (buffer, switch, image, text, graph/group, remote,
comment, export, iterate_buffer, ...). erhe has 294 descriptor node types
in `src/editor/texture_graph/nodes/descriptors/` (101 of them hidden
companions of the library groups), the descriptor-less `output`,
`material_output`, `buffer`, `image`, `iterate_begin` and `iterate_end`
nodes (`texture_graph_node_factory.cpp`) and 40 library groups under
`res/editor/texture_graph/library/` ("Library groups"). The 392 count
includes internal companion sub-nodes of compound graphs (`edge_detect_1..3`,
`fill_preprocess`, ...), so the user-visible Material Maker library is
somewhat smaller than the raw file count.

**Scope.** Every node of `material_maker/library/base.json` outside its 3D
and Workflow sections is ported, except: `text`, `custom` (a node whose
GLSL the user types), `pixels` and `pixels_smooth` ("Future work"); and,
out of scope, the 3D SDF and raymarching, `tex3d_*`, workflow (`mwf_*`),
mesh map (`meshmap`, `mesh_triplanar`) and painting families,
`variations_sdf3dc`, `variations_tex3d`, `remote` (exposed group
parameters replace it, "Groups"), `comment`, `comment_line`, `export`,
`autoexport`, `debug`, `portal`, `webcam` and Easy SDF (`sdf`, an embedded
shape editor).

**Vertical orientation.** The texgen fullscreen triangle's vertex shader takes
the uv sign from `device.get_info().coordinate_conventions.texture_origin`, as
all application code must (see the `Y_SIGN` note in `erhe::graphics`
`test_topology`), so row 0 is `uv.y = 0` on every backend and an erhe-composed
image agrees with Material Maker, whose GLSL these nodes are ported from.
Deriving `v_uv` straight from the NDC position instead hardcodes the
`bottom_left` (OpenGL) texture origin, which stores composed textures
vertically mirrored against their own shader uv space on Vulkan and Metal: node
previews and PNG exports come out upside down, a `seven_segment` 2 reads as a
5, and `profile`'s Fill style fills the top. `section_patterns` asserts the
mapping, and that a Buffer node round-trips it unchanged.

### erhe nodes and their Material Maker counterparts

| erhe node             | Category   | Material Maker source        | Coverage notes |
|-----------------------|------------|------------------------------|----------------|
| `uniform`             | Values     | `uniform.mmg`                | Full; palette label "Color (RGBA)". |
| `uniform_greyscale`   | Values     | `uniform_greyscale.mmg`      | Full; palette label "Float". |
| `uniform_rgb`         | Values     | none (erhe)                  | The `rgb` constant, "Color (RGB)". |
| `uniform_sdf2d`       | Values     | none (erhe)                  | The `sdf2d` constant, "SDF Distance". |
| `uniform_fill`        | Values     | none (erhe)                  | The `fill` constant, "Fill": one region, corner `x`, `y` and size `width`, `height`. |
| `perlin`              | Generators | `perlin.mmg`                 | Full grayscale port; the color variant is `perlin_color`. |
| `voronoi`             | Generators | `voronoi2.mmg`               | Full, including the `fill` output. |
| `bricks`              | Patterns   | `bricks3.mmg`                | Full: mortar, bevel and round map inputs, 6 bonds, brick and corner `fill` outputs. |
| `shape`               | Generators | `shape.mmg`                  | Full. |
| `fbm`                 | Generators | `fbm4.mmg`                   | Full. |
| `noise`               | Generators | `noise2.mmg`                 | Full. |
| `color_noise`         | Generators | `color_noise.mmg`            | Full. |
| `perlin_color`        | Generators | `perlin_color.mmg`           | Full. |
| `wavelet_noise`       | Generators | `wavelet_noise2.mmg`         | Full. |
| `noise_anisotropic`   | Generators | `noise_anisotropic.mmg`      | Full. |
| `noise_white`         | Generators | `noise_white.mmg`            | Full; MM's instance wrapper written directly (one call site). |
| `shard_fbm`           | Generators | `shard_fbm.mmg`              | Same inputs and parameters, noise function of erhe's own ("Shard FBM"). |
| `gradient`            | Gradients  | `gradient.mmg`               | Full (repeat / rotate / mirror + gradient widget). |
| `circular_gradient`   | Gradients  | `circular_gradient.mmg`      | Full. |
| `radial_gradient`     | Gradients  | `radial_gradient.mmg`        | Full. |
| `spiral_gradient`     | Gradients  | `spiral_gradient.mmg`        | Full; MM's bare `circular_gradient` helper renamed `mm_spiral_angle`. |
| `multigradient`       | Gradients  | `multigradient.mmg`          | Full (rgb input warps uv and offsets the seed). |
| `sine_wave`           | Patterns   | `sine_wave.mmg`              | Full. |
| `truchet`             | Patterns   | `truchet.mmg`                | Full (line and circle tiles). |
| `weave`               | Patterns   | `weave2.mmg`                 | Full; Width Map input; outputs Output, Horizontal mask, Vertical mask; Width X / Width Y and Stitch. |
| `pattern`             | Patterns   | `pattern.mmg`                | Full (6 waveforms x 6 combiners). `wave_*` / `mix_*` prefixed `pat_`. |
| `beehive`             | Patterns   | `beehive2.mmg`               | Full, including the `fill` output. |
| `cairo`               | Patterns   | `cairo.mmg`                  | Full, including the `fill` output. |
| `arc_pavement`        | Patterns   | `arc_pavement.mmg`           | Full, including the random-color and brick UV outputs. MM's `PI` spelled out; `pavement` prefixed `ap_`. |
| `iching`              | Patterns   | `iching.mmg`                 | Full. Grid-size default taken from the .mmg instance (4); the shader_model default of 0 is below its own minimum of 2. |
| `runes`               | Patterns   | `runes.mmg`                  | Full; sdline2's `sdLine` inlined as `rune_sd_line`. Grid-size default as for `iching`. |
| `roman_numerals`      | Patterns   | `roman_numerals3.mmg`        | Full; Number Map and Bevel Map inputs, Number 1..399, Align; uses the `sdline2` / `sdroundedbox` chunks. |
| `seven_segment`       | Patterns   | `seven_segment2.mmg`         | Full (multi-digit, Number Map and Bevel Map); `m` / `fs` prefixed `ss_` (`sixteen_segment` defines them differently). |
| `scratches`           | Patterns   | `scratches2.mmg`             | Full; Angle parameter. |
| `profile`             | Patterns   | `profile.mmg`                | Full (both styles), using the existing gradient parameter widget. |
| `japanese_glyphs`     | Patterns   | `japanese_glyphs2.mmg`       | Full (46 hiragana + 46 katakana, single glyph or grid); Bevel Map input; uses the `curve` / `sdline2` / `sdbox` chunks. |
| `blend`               | Filters    | `blend2.mmg`                 | Full; 1 to 7 layers ("Ports that grow"). |
| `colorize`            | Filters    | `colorize.mmg`               | Full, including gradient widget codegen. |
| `curve`               | Filters    | (erhe)                       | erhe's own Hermite tone curve per RGB channel, alpha pass-through, using Material Maker's curve parameter type. Not Material Maker's `curve.mmg`, which is `bezier_curve`. |
| `transform`           | Filters    | `transform2.mmg`             | Full. |
| `rotate`              | Transform  | `rotate.mmg`                 | Full. |
| `scale`               | Transform  | `scale.mmg`                  | Full. |
| `shear`               | Transform  | `shear.mmg`                  | Full. |
| `skew`                | Transform  | `skew.mmg`                   | Full. |
| `mirror`              | Transform  | `mirror.mmg`                 | Full. |
| `repeat`              | Transform  | `repeat.mmg`                 | Full. |
| `swirl`               | Transform  | `swirl.mmg`                  | Full; the rotation is written into the helper instead of calling a shared `rotate()` (globals dedup by exact string, so a shared symbol inside two globals would double-define). |
| `spherize`            | Transform  | `spherize.mmg`               | Full, including the mask and field outputs. |
| `magnify`             | Transform  | `magnify.mmg`                | Full. |
| `kaleidoscope`        | Transform  | `kaleidoscope2.mmg`          | Full, including Variations. |
| `warp`                | Transform  | `warp.mmg`                   | Full (both modes). MM's `$(name)_slope` instance helper is written inline (an early port, from before descriptors had `instance`). |
| `directional_warp`    | Transform  | `directional_warp.mmg`       | Full. |
| `refract`             | Transform  | `refract.mmg`                | Full; instance helper inlined as for `warp`. |
| `brightness_contrast` | Filters    | `brightness_contrast.mmg`    | Full. |
| `normal_map`          | Filters    | `normal_map2.mmg`            | Library group (`groups_height`); replaces the descriptor `normal_map`; writes Material Maker's normal encoding, which the material output converts ("Material output"). |
| `gaussian_blur`       | Filters    | `gaussian_blur.mmg`          | Library group (`groups_blur`); replaces the descriptor `blur`. |
| `math`                | Filters    | `math.mmg`                   | Full (37 operations); the vec3 variant is `math_v3`. |
| `invert`              | Filters    | `invert.mmg`                 | Full. |
| `quantize`            | Filters    | `quantize.mmg`               | Full. |
| `adjust_hsv`          | Filters    | `adjust_hsv.mmg`             | Full; `alter_hsv` is the variant with offsets. |
| `remap`               | Filters    | `remap.mmg`                  | Full. |
| `combine`             | Channels   | `combine.mmg`                | Full. |
| `decompose`           | Channels   | `decompose.mmg`              | Full (4 grayscale outputs). |
| `swap_channels`       | Channels   | `swap_channels.mmg`          | Full (10 sources per output channel). |
| `greyscale`           | Color      | `greyscale.mmg`              | Full (5 weightings). Input typed rgba, not MM's rgb (rgb sources link through the implicit conversion). |
| `tones`               | Color      | `tones.mmg`                  | Full levels control (in black/mid/white, out black/white). |
| `tones_map`           | Color      | `tones_map.mmg`              | Full. |
| `tones_range`         | Color      | `tones_range.mmg`            | Full. |
| `tones_step`          | Color      | `tones_step.mmg`             | Full. |
| `tonality`            | Color      | `tonality.mmg`               | Full (grayscale tone curve; `curve` is the per-RGB-channel sibling). |
| `convert_colorspace`  | Color      | `convert_colorspace.mmg`     | Full (RGB / HSV / YUV, both directions). |
| `colormap`            | Color      | `colormap.mmg`               | Full. |
| `palettize`           | Color      | `palettize.mmg`              | Full; MM's instance helper inlined as for `warp`. |
| `default_color`       | Color      | `default_color.mmg`          | Full. |
| `compare`             | Color      | `compare.mmg`                | Full. |
| `ensure_greyscale`    | Channels   | `ensure_greyscale.mmg`       | Explicit rgb -> f as the channel average; a direct link takes red instead ("Pin types and conversions"). |
| `ensure_rgba`         | Channels   | `ensure_rgba.mmg`            | Re-purposed likewise as the f -> rgba bridge. |
| `reroute`             | Utility    | `gen_reroute.gd` (engine)    | Pass-through wiring helper, same concept. |
| `switch` / `switch_grayscale` / `switch_rgb` | Utility | `gen_switch.gd` (engine) | Compile-time branch select, same semantics (the unselected branch emits no code). MM's node is dynamic-arity and typed "any"; erhe pins are static and per-type, so this is a fixed 4-choice switch registered once per value type. |
| `buffer`              | Utility    | `gen_buffer.gd` (engine)     | Explicit RTT cut point, same semantics (size, format, filter, mipmap; dirty-driven re-render). Format is a three-way choice where MM has a `f32` flag ("Buffer node"). |
| `image`               | Generators | `gen_image.gd` (engine)      | Samples a texture of the scene's content library instead of an image file; an sRGB texture reads as linear values ("Image node"). MM's `texture` node (a texture of the 3D scene) has no counterpart. |
| `iterate_begin` / `iterate_end` | Utility | `gen_iterate_buffer.gd` (engine) | MM's `iterate_buffer` as a zone of two nodes, created together by the palette entry "Iterate", so the graph stays acyclic ("Iteration"). Size, iterations (1 - 50), shrink, format, filter, mipmap; `autostop` and the iteration index uniform are not carried over. |
| `math_v3`             | Filters    | `math_v3.mmg`                 | Full; includes `sdf3d_rotate`. |
| `smooth_minmax`       | Filters    | `smooth_minmax.mmg`           | Full. |
| `alter_hsv`           | Filters    | `alter_hsv.mmg`               | Full; includes `adjust_hsv`. |
| `set_alpha`           | Filters    | `set_alpha.mmg`               | Full; the default sample of `a` reads `$in($uv)` (MM writes `uv`). |
| `color_conversion`    | Filters    | `color_conversion.mmg`        | Full. |
| `normal_map_convert`  | Filters    | `normal_map_convert.mmg`      | Full. |
| `pixelize`            | Filters    | `pixelize.mmg`                | Full. |
| `color_pick`          | Filters    | `color_pick.mmg`              | Full ("Ports that grow"). |
| `normal_blend2`       | Filters    | `normal_blend2.mmg`           | Full ("Ports that grow"). |
| `randomize`           | Utility    | `randomize.mmg`               | Full. |
| `pack_1x32_to_2x16`   | Utility    | `pack_1x32_to_2x16.mmg`       | Full; the four pack nodes share the `pack_1x32_to_2x16` include. |
| `pack_2x16_to_1x32`   | Utility    | `pack_2x16_to_1x32.mmg`       | Full. |
| `pack_2x32_to_4x16`   | Utility    | `pack_2x32_to_4x16.mmg`       | Full. |
| `pack_4x16_to_2x32`   | Utility    | `pack_4x16_to_2x32.mmg`       | Full. |
| `edge_detect`         | Filters    | `edge_detect.mmg`            | Full. |
| `edge_detect_1`       | Filters    | `edge_detect_1.mmg`          | Full. |
| `edge_detect_2`       | Filters    | `edge_detect_2.mmg`          | Full. |
| `edge_detect_3`       | Filters    | `edge_detect_3.mmg`          | Full. |
| `sharpen`             | Filters    | `sharpen.mmg`                | Full. |
| `make_tileable`       | Filters    | `make_tileable.mmg`          | Full. |
| `supersample`         | Filters    | `supersample.mmg`            | Full. |
| `normal2height_simple`| Filters    | `normal2height_simple.mmg`   | Full. |
| `height_to_angle`     | Transform  | `height_to_angle.mmg`        | Full; a zero gradient gives angle 0, where MM's `atan(0, 0)` is undefined GLSL. |
| `height_to_offset`    | Transform  | `height_to_offset.mmg`       | Full; a zero gradient gives offset 0, where MM divides 0 by 0. |
| `crop`                | Transform  | `crop.mmg`                   | Full. |
| `sixteen_segment`     | Generators | `sixteen_segment.mmg`        | Full; integer `clamp` bounds written as floats. |
| `mesh`                | Patterns   | `mesh.mmg`                   | Full. Default Shape 1 as in the instance block (shader_model says Input). |
| `weave_random`        | Patterns   | `weave_random.mmg`           | Full. |
| `diagonal_weave`      | Patterns   | `diagonal_weave.mmg`         | Full. |
| `translate`           | Transform  | `translate.mmg`              | Full. |
| `circle_map`          | Transform  | `circle_map.mmg`             | Full. |
| `inverse_circle_map`  | Transform  | `inverse_circle_map.mmg`     | Full; Godot's built-in `TAU` written as a literal. |
| `tile2x2`             | Transform  | `tile2x2.mmg`                | Full. |
| `trimsheet`           | Transform  | `trimsheet.mmg`              | Full. |
| `sdcircle`            | SDF        | `sdcircle.mmg`               | Full. |
| `sdbox`               | SDF        | `sdbox.mmg`                  | Full. |
| `sdline2`             | SDF        | `sdline2.mmg`                | Full. |
| `sdrhombus`           | SDF        | `sdrhombus.mmg`              | Full. |
| `sdarc`               | SDF        | `sdarc.mmg`                  | Full. |
| `sdngon`              | SDF        | `sdngon.mmg`                 | Full. |
| `sdarrow`             | SDF        | `sdarrow.mmg`                | Full. |
| `sdellipse`           | SDF        | `sdellipse.mmg`              | Full. |
| `sdtunnel`            | SDF        | `sdtunnel.mmg`               | Full. |
| `sdstairs`            | SDF        | `sdstairs.mmg`               | Full. |
| `sdkite`              | SDF        | `sdkite.mmg`                 | Full. |
| `sdcross`             | SDF        | `sdcross.mmg`                | Full. |
| `sdcutdisk`           | SDF        | `sdcutdisk.mmg`              | Full. |
| `sdegg`               | SDF        | `sdegg.mmg`                  | Full. |
| `sdequilateraltriangle` | SDF        | `sdequilateraltriangle.mmg`  | Full. |
| `sdheart`             | SDF        | `sdheart.mmg`                | Full. |
| `sdhexagram`          | SDF        | `sdhexagram.mmg`             | Full. |
| `sdisoscelestriangle` | SDF        | `sdisoscelestriangle.mmg`    | Full. |
| `sdmoon`              | SDF        | `sdmoon.mmg`                 | Full. |
| `sdparallelogram`     | SDF        | `sdparallelogram.mmg`        | Full. |
| `sdpie`               | SDF        | `sdpie.mmg`                  | Full. |
| `sdroundedbox`        | SDF        | `sdroundedbox.mmg`           | Full. |
| `sdroundedcross`      | SDF        | `sdroundedcross.mmg`         | Full. |
| `sdroundedx`          | SDF        | `sdroundedx.mmg`             | Full. |
| `sdstar`              | SDF        | `sdstar.mmg`                 | Full. |
| `sdstar5`             | SDF        | `sdstar5.mmg`                | Full. |
| `sdtrapezoid`         | SDF        | `sdtrapezoid.mmg`            | Full. |
| `sdtriangle`          | SDF        | `sdtriangle.mmg`             | Full. |
| `sdunevencapsule`     | SDF        | `sdunevencapsule.mmg`        | Full. |
| `sdvesica`            | SDF        | `sdvesica.mmg`               | Full. |
| `sdboolean_v`         | SDF        | `sdboolean_v.mmg`            | Full ("Ports that grow"). |
| `sdsmoothboolean_v`   | SDF        | `sdsmoothboolean_v.mmg`      | Full ("Ports that grow"). |
| `sdroundedshape`      | SDF        | `sdroundedshape.mmg`         | Full. |
| `sdannularshape`      | SDF        | `sdannularshape.mmg`         | Full. |
| `sdmorph`             | SDF        | `sdmorph.mmg`                | Full. |
| `sdtranslate`         | SDF        | `sdtranslate.mmg`            | Full ("Ports that grow"). |
| `sdrotate`            | SDF        | `sdrotate.mmg`               | Full ("Ports that grow"). |
| `sdscale`             | SDF        | `sdscale.mmg`                | Full ("Ports that grow"). |
| `sdscalexy`           | SDF        | `sdscalexy.mmg`              | Full ("Ports that grow"). |
| `sdshow`              | SDF        | `sdshow.mmg`                 | Full. |
| `sdshow2`             | SDF        | `sdshow2.mmg`                | Full; a flat distance field (zero gradient) divides by 1e-10, where MM divides by 0. |
| `fill_to_position2`   | Fill       | `fill_to_position2.mmg`      | Full. |
| `fill_to_size2`       | Fill       | `fill_to_size2.mmg`          | Full. |
| `fill_to_color2`      | Fill       | `fill_to_color2.mmg`         | Full. |
| `fill_to_random_grey2` | Fill       | `fill_to_random_grey2.mmg`   | Full. |
| `fill_to_random_color3` | Fill       | `fill_to_random_color3.mmg`  | Full. |
| `fill_to_uv2`         | Fill       | `fill_to_uv2.mmg`            | Full. |
| `fill_to_orientation2` | Fill       | `fill_to_orientation2.mmg`   | Full. |
| `fill_to_gradient2`   | Fill       | `fill_to_gradient2.mmg`      | Full. |
| `fill_select`         | Fill       | `fill_select.mmg`            | Full. |
| `fill_to_rgba`        | Fill       | `fill_to_rgba.mmg`           | Full. |
| `rgba_to_fill`        | Fill       | `rgba_to_fill.mmg`           | Full. |
| `bricks_uneven2_2`    | Patterns   | `bricks_uneven2_2.mmg`       | Full: mortar, bevel and round maps; brick and corner `fill` outputs. |
| `bricks_uneven3_2`    | Patterns   | `bricks_uneven3_2.mmg`       | Full: mortar, bevel and round maps; brick and corner `fill` outputs. |
| `bricks_uneven4`      | Patterns   | `bricks_uneven4.mmg`         | Full: mortar, bevel and round maps; brick and corner `fill` outputs. |
| `skewed_bricks`       | Patterns   | `skewed_bricks.mmg`          | Full; reads the `skewed_bricks` include chunk. |
| `skewed_uneven_bricks` | Patterns   | `skewed_uneven_bricks.mmg`   | Full; reads the `skewed_bricks` include chunk. |
| `custom_tiles`        | Patterns   | `custom_tiles.mmg`           | Full: an `sdf2d` shape input with an `instance` stanza; pattern and `fill` outputs. |
| `tiler`               | Transform  | `tiler.mmg`                  | Full. |
| `tiler_color`         | Transform  | `tiler_color.mmg`            | Full. |
| `tiler_advanced`      | Transform  | `tiler_advanced.mmg`         | Full. |
| `tiler_advanced_color` | Transform  | `tiler_advanced_color.mmg`   | Full. |
| `splatter`            | Transform  | `splatter.mmg`               | Full. |
| `splatter_color`      | Transform  | `splatter_color.mmg`         | Full. |
| `circle_splatter`     | Transform  | `circle_splatter.mmg`        | Full. |
| `circle_splatter_color` | Transform  | `circle_splatter_color.mmg`  | Full. |
| `tile2x2_variations`  | Transform  | `tile2x2_variations.mmg`     | Full. |
| `variations_greyscale` | Variations | `variations_greyscale.mmg`   | Full. |
| `variations_color`    | Variations | `variations_color.mmg`       | Full. |
| `variations_rgba`     | Variations | `variations_rgba.mmg`        | Full. |
| `variations_sdf2d`    | Variations | `variations_sdf2d.mmg`       | Full. |
| `sdrepeat`            | SDF        | `sdrepeat.mmg`               | Full. |
| `sdcirclerepeat`      | SDF        | `sdcirclerepeat.mmg`         | Full; reads the `sdcirclerepeat` include chunk. |
| `custom_uv2`          | Transform  | `custom_uv2.mmg`             | Full. |
| `controlled_variations` | Variations | `controlled_variations.mmg`  | Full. |
| `iterate_variations`  | Variations | `iterate_variations.mmg`     | Full. |
| `layer_variations`    | Variations | `layer_variations.mmg`       | Full. |
| `layer_variations_color` | Variations | `layer_variations_color.mmg` | Full. |
| `sdpolygon`           | SDF        | `sdpolygon.mmg`              | Full; polygon widget ("Point-list parameters"). |
| `polycurve`           | Generators | `polycurve.mmg`              | Full; polyline widget. |
| `splines`             | Generators | `splines.mmg`                | Full; splines widget without Material Maker's linked points (`point_groups`). |
| `distort`             | Transform  | `distort.mmg`                | Full; lattice widget. |
| `anisotropic_kuwahara` | Filters    | `anisotropic_kuwahara.mmg`   | Library group (`groups_warp`). |
| `auto_tones`          | Color      | `auto_tones.mmg`             | Library group (`groups_iterate`). |
| `bevel`               | Filters    | `bevel.mmg`                  | Library group (`groups_height`). |
| `binary_smooth`       | Filters    | `binary_smooth.mmg`          | Library group (`groups_blur`). |
| `classic_kuwahara`    | Filters    | `classic_kuwahara.mmg`       | Library group (`groups_warp`). |
| `clouds_noise2`       | Generators | `clouds_noise2.mmg`          | Library group (`groups_noise`). |
| `colorspace_roundtrip` | Filters    | `colorspace_roundtrip.mmg`   | Library group (`groups_plain`). |
| `convert_from_rgb`    | Filters    | `convert_from_rgb.mmg`       | Library group (`groups_plain`). |
| `convert_to_rgb`      | Filters    | `convert_to_rgb.mmg`         | Library group (`groups_plain`). |
| `crystal`             | Generators | `crystal.mmg`                | Library group (`groups_plain`). |
| `denoiser`            | Filters    | `denoiser.mmg`               | Library group (`groups_blur`). |
| `dilate`              | Filters    | `dilate.mmg`                 | Library group (`groups_height`). |
| `directional_blur2`   | Filters    | `directional_blur2.mmg`      | Library group (`groups_blur`). |
| `directional_noise`   | Generators | `directional_noise.mmg`      | Library group (`groups_noise`). |
| `dirt`                | Generators | `dirt.mmg`                   | Library group (`groups_noise`). |
| `emboss2`             | Filters    | `emboss2.mmg`                | Library group (`groups_blur`). |
| `fast_blur`           | Filters    | `fast_blur.mmg`              | Library group (`groups_blur`). |
| `fibers`              | Patterns   | `fibers.mmg`                 | Library group (`groups_plain`); the older bricks random color goes through `fill_to_random_color3`. |
| `fill2`               | Fill       | `fill2.mmg`                  | Library group (`groups_iterate`); autostop is not ported, so it runs all 50 iterations. |
| `fill_from_colors`    | Fill       | `fill_from_colors.mmg`       | Library group (`groups_iterate`); autostop is not ported, so it runs all 50 iterations. |
| `gaussian_blur_hq`    | Filters    | `gaussian_blur_hq.mmg`       | Library group (`groups_blur`). |
| `generalized_kuwahara` | Filters    | `generalized_kuwahara.mmg`   | Library group (`groups_warp`). |
| `hbao`                | Filters    | `hbao.mmg`                   | Library group (`groups_height`). |
| `make_tileable_square` | Filters    | `make_tileable_square.mmg`   | Library group (`groups_plain`). |
| `morphology3`         | Transform  | `morphology3.mmg`            | Library group (`groups_warp`). |
| `multi_warp2`         | Transform  | `multi_warp2.mmg`            | Library group (`groups_warp`). |
| `normal2height`       | Filters    | `normal2height.mmg`          | Library group (`groups_height`). |
| `occlusion2`          | Filters    | `occlusion2.mmg`             | Library group (`groups_height`). |
| `occlusion2_fast_blur` | Filters    | `occlusion2_fast_blur.mmg`   | Library group (`groups_height`), hidden: the inner graph of `occlusion2`, not a palette entry. |
| `sd_mask_to_sdf`      | SDF        | `sd_mask_to_sdf.mmg`         | Library group (`groups_iterate`); an iteration zone of 30 iterations. |
| `slope`               | Transform  | `slope.mmg`                  | Library group (`groups_height`). |
| `slope_blur2`         | Filters    | `slope_blur2.mmg`            | Library group (`groups_blur`). |
| `smooth_curvature`    | Filters    | `smooth_curvature.mmg`       | Library group (`groups_height`). |
| `smooth_curvature2`   | Filters    | `smooth_curvature2.mmg`      | Library group (`groups_height`). |
| `symmetric_nearest_neighbor` | Filters    | `symmetric_nearest_neighbor.mmg` | Library group (`groups_iterate`). |
| `warp_1`              | Generators | `warp_1.mmg`                 | Library group (`groups_plain`). |
| `warp_2`              | Generators | `warp_2.mmg`                 | Library group (`groups_plain`). |
| `warp_dilation3`      | Transform  | `warp_dilation3.mmg`         | Library group (`groups_warp`). |
| `sphere`              | Generators | `sphere.mmg`                 | Full (`shapes_3d`). |
| `box`                 | Generators | `box.mmg`                    | Full (`shapes_3d`); global `box` renamed `mm_box_3d`, since `japanese_glyphs` has a different `box`. |
| `optional`            | Utility    | `optional.mmg`               | Full. |
| `bezier_curve`        | Generators | `curve.mmg`                  | Full; erhe name `bezier_curve` (`curve` is erhe's tone curve), shares the `curve` include chunk. |
| `mwf_create_map`      | Workflow   | `mwf_create_map.mmg`         | Full. |
| `mwf_map`             | Workflow   | `mwf_map.mmg`                | Full. |
| `mwf_mix`             | Workflow   | `mwf_mix.mmg`                | Full ("Ports that grow"). |
| `mwf_mix_smooth`      | Workflow   | `mwf_mix_smooth.mmg`         | Full. |
| `mwf_mix_maps`        | Workflow   | `mwf_mix_maps.mmg`           | Full ("Ports that grow"). |
| `mwf_output`          | Workflow   | `mwf_output.mmg`             | Library group (`workflow`); the Albedo and Emission outputs pass their inputs through, so they compose nothing while the input is unlinked. Its normal_map uses the Sobel algorithm, the old default. |
| `output`              | Output     | (none)                       | erhe-specific: bakes one texture into `Content_library`, optional assign-to-material. MM's nearest concept is the material node. |
| `material_output`     | Output     | `material.mmg`               | PBR channel bake. MM also has `material_3d`, `material_unlit`, `material_dynamic`, `material_tesselated`, `material_raymarching` variants. |

### Legacy nodes

Material Maker keeps the older version of a node beside the newer one, and a
`.ptex` saved with the older version runs its own GLSL. erhe ports the older
versions whose output the newer erhe node does not reproduce
(`texture_nodes_legacy.cpp`), so the import of such a file is exact. A port
keeps the `.mmg` name, or takes the suffix `_legacy` when the newer version
holds that name. They are listed in the palette under "Legacy", labelled
with their `.mmg` (`Bricks (bricks.mmg)`), and keep Material Maker's
parameters, ports and GLSL verbatim.

| erhe node | Material Maker source | Coverage notes |
|---|---|---|
| `beehive_legacy` | `beehive.mmg` | Full. |
| `bricks_legacy` | `bricks.mmg` | Full; names the `bricks` include chunk, which `bricks_uneven` shares. |
| `bricks_uneven` | `bricks_uneven.mmg` | Full. |
| `fbm_legacy` | `fbm.mmg` | Full. |
| `fbm2` | `fbm2.mmg` | Full. |
| `fill_to_random_color` | `fill_to_random_color.mmg` | Full. |
| `fill_to_random_color2` | `fill_to_random_color2.mmg` | Full. |
| `japanese_glyphs_legacy` | `japanese_glyphs.mmg` | Full. |
| `kaleidoscope_legacy` | `kaleidoscope.mmg` | Full ("Ports that grow"). |
| `noise_legacy` | `noise.mmg` | Full. |
| `roman_numerals_legacy` | `roman_numerals.mmg` | Full. |
| `scratches_legacy` | `scratches.mmg` | Full. |
| `sdline` | `sdline.mmg` | Full. |
| `voronoi_legacy` | `voronoi.mmg` | Full. |
| `wavelet_noise_legacy` | `wavelet_noise.mmg` | Full; globals `wavelet` and `wavelet_noise` renamed `old_wavelet`, `old_wavelet_noise`, since `wavelet_noise` defines them differently. |
| `weave_legacy` | `weave.mmg` | Full. |

### Shard FBM

Material Maker's `shard_fbm` and `voronoi_triangle` are adapted from two
shaders of shadertoy.com (dlKyWw, ss3fW4) that state no licence, so erhe takes
neither function. `voronoi_triangle` has no erhe node. `shard_fbm` is erhe's
own noise behind the inputs and parameters of Material Maker's node: an
imported graph keeps its links and values, and its image is similar, not equal.

One octave (`shard_ramps()`) looks at the 27 lattice cells around the
position. A cell has an anchor point, random in the middle half of the cell,
and a plane through it with a random normal. The value of the cell is
`atan(steepness * distance to the plane)`: a ramp for a small steepness, a
sharp edge for a large one. The octave is the average of the cells' values,
weighted with `(1 - d^2 / 1.5625)^6` of the distance `d` to the anchor. The
weight ends at 1.25 cells, which is the nearest an anchor outside the 27 cells
can be, so no cell appears or vanishes with a step. The cells repeat with the
scale, which makes the texture and a sweep of Offset from 0 to 1 seamless.

`shard_fbm()` sums the octaves: each doubles the scale and multiplies the
amplitude with Persistence, and Folds applies `|2 v - 1|` to an octave's value
that many times.

### Material Maker families beyond erhe's original node set

Counts are approximate `.mmg` file counts per family. Each family is scored so
the ones still missing can be ordered, and the table is sorted by score,
highest first:

- **Cost** (1-5): implementation effort. 1 = trivial descriptor ports using
  existing `erhe::texgen` features (widgets, function-form inputs, buffers);
  3 = a new value type or a family of many small nodes; 5 = new engine
  machinery (iterate buffers, paint pipeline) or a scope change.
- **Benefit** (1-5): material-authoring value added in erhe, given what the
  existing nodes already cover.
- **Score** = Benefit / Cost. Coarse estimates for ordering the backlog, not
  commitments.

Cost and benefit scores are the estimates made when the family was first
ranked and are deliberately not restated afterwards, so a family erhe has
since ported shows what it was predicted to take. Ported families keep their
row rather than being deleted, so the table stays a complete comparison; what
is still missing is in "Future work".

| Material Maker family        | ~Count | Representative nodes | Cost | Benefit | Score | erhe status |
|------------------------------|--------|----------------------|------|---------|-------|-------------|
| Gradients                    | 5      | `gradient`, `circular_gradient`, `radial_gradient`, `spiral_gradient`, `multigradient` | 1 | 4 | 4.0 | All 5 ported as descriptors in a new "Gradients" palette category. |
| Switch                       | 1      | `switch` (engine, `gen_switch.gd`) | 1 | 3 | 3.0 | Registered once per value type (`switch`, `switch_grayscale`, `switch_rgb`) because erhe pins are static and per-type; 4 choices each. |
| Image / texture input        | 2      | `image`, `texture` (engine) | 2 | 5 | 2.5 | `image` ported as a sampler source over the scene's content library textures ("Image node"); `texture` not ported. |
| Transform / UV warps         | 25     | `translate`, `rotate`, `scale`, `shear`, `skew`, `warp`, `directional_warp`, `multi_warp`, `warp_dilation*`, `swirl`, `twist`, `spherize`, `kaleidoscope`, `mirror`, `repeat`, `custom_uv`, `distort`, `refract`, `magnify` | 2 | 5 | 2.5 | Descriptors: rotate, scale, shear, skew, mirror, repeat, swirl, spherize, magnify, kaleidoscope2, warp, directional_warp, refract, transform2, custom_uv2, translate, the tiler family; `distort` with the point-list nodes. Library groups: `multi_warp2` and `warp_dilation3` (both `groups_warp`), `morphology3` and `slope`. Still absent: `twist` (sdf3d, out of scope). |
| Color / tone filters         | 18     | `auto_tones`, `tonality`, `tones`, `tones_map/range/step`, `palettize`, `colormap`, `convert_colorspace`, `greyscale`, `ensure_greyscale`, `ensure_rgba`, `default_color`, `compare` | 2 | 4 | 2.0 | 14 nodes ported as descriptors; `auto_tones` is a library group (`groups_iterate`), as are `convert_from_rgb`, `convert_to_rgb` and `colorspace_roundtrip` (`groups_plain`). `tones` needed no levels widget after all: it is five color parameters. |
| Noise variants               | 15     | `voronoi2`, `voronoi_triangle`, `clouds_noise`, `wavelet_noise`, `noise_anisotropic`, `noise_white`, `directional_noise`, `perlin_color`, `crystal`, `shard_fbm`, `fbm2..4` | 2 | 3 | 1.5 | 4 nodes ported as descriptors, `shard_fbm` written anew and `voronoi_triangle` left out ("Shard FBM"). `voronoi2` replaces the `voronoi` node. `clouds_noise2`, `directional_noise` and `crystal` are library groups (`groups_noise`, `groups_noise`, `groups_plain`). `fbm4` replaces the `fbm` node with all its bases; `fbm2` and `fbm3` are its older versions. |
| Deterministic patterns       | 20     | `pattern`, `arc_pavement`, `beehive`, `cairo`, `iching`, `runes`, `japanese_glyphs`, `roman_numerals`, `seven_segment`, `scratches`, `splines`, `polycurve`, `profile`, `dirt` | 2 | 3 | 1.5 | 13 nodes ported, `splines` and `polycurve` with the point-list parameters ("Point-list parameters"). `dirt` is a library group (`groups_noise`), as is `fibers` (`groups_plain`). |
| 2D SDF                       | 51     | `sdcircle`, `sdbox`, `sdline`, `sdpolygon`, `sdstar`, `sdboolean`, `sdsmoothboolean`, `sdrepeat`, `sdmorph`, `sdshow` | 3 | 4 | 1.3 | The `sdf2d` value type, 30 shapes, 11 operators, `sdrepeat`, `sdcirclerepeat` and `variations_sdf2d` ported; `sdpolygon` is ported with the point-list parameters. New value type up front, then many tiny nodes; crisp resolution-independent shape authoring. |
| Height / normal / AO         | 12     | `normal2height`, `normal_blend`, `normal_map2`, `normal_map_convert`, `height_to_angle`, `height_to_offset`, `occlusion`, `hbao`, `slope`, `smooth_curvature` | 3 | 4 | 1.3 | Descriptors: `normal_map_convert`, `normal_blend2`, `height_to_angle`, `height_to_offset`, `normal2height_simple`. Library groups (`groups_height`): `normal_map`, `normal2height`, `occlusion2` (with its hidden inner graph `occlusion2_fast_blur`), `hbao`, `slope`, `smooth_curvature`, `smooth_curvature2`. |
| Brick / weave variants       | 13     | `bricks2`, `bricks3`, `bricks_uneven*`, `skewed_bricks`, `weave2`, `diagonal_weave`, `weave_random` | 2 | 2 | 1.0 | `bricks3` and `weave2` replace `bricks` and `weave`; the uneven and skewed variants and `custom_tiles` are ported. |
| Tiling / splatter            | 10     | `tiler`, `tiler_advanced`, `splatter`, `circle_splatter`, `tile2x2`, `make_tileable` | 4 | 4 | 1.0 | `tiler`, `tiler_color`, `tiler_advanced`, `tiler_advanced_color`, `splatter`, `splatter_color`, `circle_splatter`, `circle_splatter_color` and `tile2x2_variations` ported; `tile2x2` and `make_tileable` were ported before. |
| Bit packing                  | 4      | `pack_1x32_to_2x16`, `pack_2x16_to_1x32`, ... | 1 | 1 | 1.0 | The four `pack_*` nodes ported. |
| Image-processing filters     | 30     | `sharpen`, `emboss`, `edge_detect`, `dilate`, `morphology`, `denoiser`, `*_kuwahara`, `symmetric_nearest_neighbor`, `pixelize`, `supersample`, `fast_blur`, `directional_blur`, `slope_blur`, `bevel` | 4 | 3 | 0.75 | Descriptors: `sharpen`, `edge_detect*`, `pixelize`, `supersample`. Library groups: the blurs (`gaussian_blur`, `gaussian_blur_hq`, `fast_blur`, `directional_blur2`, `slope_blur2`, `emboss2`, `binary_smooth`, `denoiser`; `groups_blur`), `dilate` and `bevel` (`groups_height`), the Kuwahara filters (`classic_kuwahara`, `generalized_kuwahara`, `anisotropic_kuwahara`; `groups_warp`) and `symmetric_nearest_neighbor` (`groups_iterate`). `make_tileable_square` is a library group (`groups_plain`). |
| Node groups (subgraphs)      | 1      | `graph` (engine, `gen_graph.gd`) | 4 | 3 | 0.75 | Groups with interface pins, exposed parameters and asset editing in the window ("Groups"). The Material Maker compounds are converted to library group assets (`res/editor/texture_graph/library/`); each names its companion stem in `stem`, and `hidden` marks an inner graph that is not a palette entry. |
| Fill family                  | 25     | `fill`, `fill_to_color`, `fill_to_gradient`, `fill_to_position`, `fill_to_random_color`, `fill_to_size`, `fill_to_uv`, `rgba_to_fill` | 5 | 3 | 0.6 | The `fill` value type and 11 consumers are ported; `fill2` and `fill_from_colors` (derive a fill from an image) and `sd_mask_to_sdf` are library groups (`groups_iterate`) that run all 50 iterations, since `autostop` is not ported. |
| Variations / randomization   | 11     | `variations_*`, `randomize`, `controlled_variations`, `iterate_variations`, `layer_variations` | 4 | 2 | 0.5 | All ported: `variations_greyscale`, `variations_color`, `variations_rgba`, `variations_sdf2d`, `custom_uv2`, `randomize`, and with the controlled variation `controlled_variations`, `iterate_variations`, `layer_variations` and `layer_variations_color` (`doc/erhe/texgen.md`). |
| Editor conveniences          | ~8     | `comment`, `remote`, `export`, `portal`, `text`, `webcam` (engine) | 2 | 1 | 0.5 | Missing; low value in erhe (PNG export and MCP scripting already cover the main uses). |
| 3D SDF + raymarching         | 42     | `sdf3d_sphere`, `sdf3d_box`, `sdf3d_boolean`, `sdf3d_revolution`, `raymarching`, `material_raymarching` | 5 | 2 | 0.4 | Out of scope for the texture graph (no `sdf3d` type planned); the shape and operation nodes are planned as geometry graph nodes in `doc/plans/geometry_graph/sdf3d.md`. |
| 3D / mesh-based textures     | 42     | `tex3d_*` (36), `mesh`, `mesh_curvature`, `brush_triplanar`, `sphere`, `box`, `mwf_*` workflow nodes | 5 | 1 | 0.2 | Out of scope (erhe texture graph is 2D `vec2 uv` only). |
| Painting                     | 3      | `brush`, `brush_3d`, `brush_select_from_id` | 5 | 1 | 0.2 | Out of scope (interactive paint pipeline). |

---

## Material Maker Architecture

Material Maker (Godot 4, GDScript) is the reference. The load-bearing facts
for the port, established by reading `<material-maker>`:

### GLSL source composition, not per-node render-to-texture

Each node contributes GLSL *snippets*; the engine composes one monolithic
shader per rendered output and runs it once into a texture. There is no
per-node RTT except at explicit "buffer" nodes. The central data structure is
`ShaderCode` (`addons/material_maker/engine/nodes/gen_base.gd`):

- `globals[]` - function definitions, de-duplicated by exact code match
- `uniforms[]` - scalar/color parameters (live-editable without recompile)
- `defs` - per-node uniform declarations + emitted input-helper functions
- `code` - inline statements (shared subexpressions)
- `output_values[type]` - GLSL *expression* per output type, with `$uv` still
  unresolved - a node output is "an expression that, given uv, yields a value"

Composition (`gen_shader.gd::_get_shader_code`) walks the graph from an output
back through inputs. When node A samples input `s1` at a coordinate
(`$s1($uv + vec2(0.01, 0.0))`) the engine either *inlines* the source
expression with `$uv` rebound, or emits a helper function
`oNNN_input_s1(vec2 uv, ...)` wrapping the source subtree and substitutes a
call - the function form is used for multiply-sampled inputs (blur, warp) and
controlled by the input's `function: true` flag plus a variant-tracking
context (`gen_context.gd`) that de-duplicates repeated subtrees.

Final assembly fills a shader template (`buffer_compute.tres`):
`@COMMON_SHADER_FUNCTIONS` (rand/hash library) + `@GLOBALS` + `@DEFINITIONS`
+ `void main() { vec2 uv = ...; @CODE; result = @OUTPUT_VALUE; }`.

### Node definition format (.mmg)

Nodes are JSON data (`addons/material_maker/nodes/*.mmg`), ~400 of them. The
`shader_model` schema:

- `inputs[]`: `{name, type, default (GLSL expr used when unconnected),
  [function: true]}`
- `outputs[]`: `{type, <typename>: "<GLSL expression>"}` e.g.
  `"f": "perlin($(uv), vec2($(scale_x), $(scale_y)), ...)"`
- `parameters[]`: `{name, type (float|color|enum|boolean|size|gradient|curve|
  polygon|...), default, min, max, step, values[]}`
- `global`: GLSL function library injected once
- `code`: inline statements run before the output expression
- `includes`: named shared function libraries

Substitution grammar (`gen_shader.gd::replace_variables`):

- `$name` / `$(name)` - parameter value or built-in; `float` becomes a
  uniform `p_oNNN_name`, `enum` substitutes its `value` string *as a code
  fragment* (`blend_$blend_type` -> `blend_multiply`), `boolean` a literal,
  `size` -> `pow(2, v)`, `gradient`/`curve` -> a generated GLSL function
- built-ins: `$uv` (current coordinate expr), `$seed`, `$time`,
  `$name` -> unique node id `oNNN`, `$name_uv` -> variant-unique id
- `$input_name(coord)` - sample an input at a coordinate (inline or call)
- `$rnd(a, b)` -> `param_rnd(a, b, $seed + <positional offset>)`

### Type system (io_types.mmt)

| name    | GLSL  | signature | slot | meaning                |
|---------|-------|-----------|------|------------------------|
| `f`     | float | `vec2 uv` | 0    | grayscale              |
| `rgb`   | vec3  | `vec2 uv` | 0    | color                  |
| `rgba`  | vec4  | `vec2 uv` | 0    | color + alpha          |
| `sdf2d` | float | `vec2 uv` | 1    | 2D signed distance     |
| `sdf3d` | float | `vec3 p`  | 2    | 3D signed distance     |
| ...     |       |           |      |                        |

Connection compatibility = matching `slot` integer (`f`/`rgb`/`rgba` freely
interconnect); conversions are expression-rewrite templates
(`f`->`rgb` = `vec3($(value))`, `rgba`->`f` = `dot(rgb, vec3(1))/3`; erhe
takes red for -> `f`, "Pin types and conversions").

### Buffers, seeds, widgets, material output

- **Buffer node** (`gen_buffer.gd`): render my input subtree once into a real
  texture at a fixed resolution, expose it as a `sampler2D` - the explicit
  RTT cut point that stops expensive subtrees being inlined at every sample
  site. Driven by a dependency/dirty system.
- **Seeds**: `$seed` is a per-node uniform; seeds cascade from parent graphs;
  hash functions (`rand`/`rand2`/`rand3`) live in the common library.
- **Gradient/curve widgets** compile to GLSL helper functions plus uniform
  arrays of control points; only structural edits (add/remove stop) recompile.
- **Material node** (`material.mmg`): a node whose *inputs are the PBR
  channels* (albedo rgb, metallic f, roughness f, emission rgb, normal rgb,
  occlusion f, depth f, opacity f); each connected channel is baked to its own
  texture at a power-of-two size (16^2..8192^2, default 1024^2). Export packs
  channels (ORM) and emits engine-specific descriptors from text templates.

### MVP node subset

`uniform` (color constant), `perlin`, `voronoi`, `bricks`, `shape`, `blend`,
`colorize`, `transform`, `brightness_contrast`, `normal_map`, plus an output
node - covers the canonical noise -> warp -> colorize -> blend -> normal loop.

---

## erhe Existing Infrastructure

### Graph core - reuse unchanged

`src/erhe/graph/` (`erhe::graph`): `Graph`, `Node` (pins in fixed-capacity
`etl::vector` for pointer stability), `Pin` (semantic `std::size_t` key),
`Link`. `connect()` enforces key equality + acyclicity
(`would_create_cycle`); `sort()` is topological. Fully payload-agnostic; pin
keys are unenumerated so a texture graph adds its own. Covered by
`erhe_graph_tests` (`src/erhe/graph/test/`).

### Geometry graph - the pattern to follow

`src/editor/geometry_graph/` is the proven editor-level pattern: payload
variant + pin keys (`geometry_payload.hpp`), node base with parallel payload
vectors, dirty flags, `write/read_parameters` JSON + factory type name
(`geometry_graph_node.hpp`), string factory
(`geometry_graph_node_factory.cpp`), ax::NodeEditor window with undoable edits
through `Operation_stack` (`geometry_graph_window.cpp`), four payload-agnostic
undo operations (`geometry_graph_operations.cpp`), JSON v1 serialization with
full validation (`geometry_graph/graph_mesh_serialization.cpp`), MCP tool surface
(`mcp_server.cpp`). The async shadow-clone evaluation exists because geometry
ops are expensive; texture-graph evaluation is *string composition* (cheap),
so that machinery is **not** copied - see decisions below.

Note there is also an older, simpler `src/editor/graph/` ("Shader_graph",
`Graph_window`) - a second consumer of `erhe::graph` that proves the copy
precedent; it is unrelated to this feature despite the name.

### Graphics - everything needed exists

- **Shader from string**: `Shader_stages_create_info` (`.defines`,
  `.interface_blocks`, `.fragment_outputs`, `.no_vertex_input`, stages from
  `std::string_view`) -> `build_shader_stages()` -> `prototype.is_valid()`.
  `final_source()` injects version/defines/blocks. On-disk SPIR-V cache keyed
  by final source hash de-duplicates recompiles
  (`src/erhe/graphics/erhe_graphics/{shader_stages,spirv_cache}.hpp`).
- **Render-to-texture**: `Texture_create_info` (usage
  `color_attachment | sampled [| transfer_src]`), `Render_pass_descriptor`,
  fullscreen 3-vertex triangle from `gl_VertexID`. Working single-pass
  RTT-into-ImGui template: `src/editor/content_library/brdf_slice.cpp`
  (a `Texture_rendergraph_node` with `texture_for_gui` output); multi-pass
  chain template: `src/editor/rendergraph/post_processing.cpp`.
- **ImGui display**: `Imgui_renderer::image(Draw_texture_parameters)` takes a
  `Texture` directly (with `get_rtt_uv0/uv1` flip helpers).
- **Material binding**: assign into
  `material->data.texture_samplers.base_color.texture`; `Material_buffer`
  allocates the texture-heap handle automatically next frame. Register in
  `Content_library` (`content_library->textures->add(...)`) so browsers and
  `get_scene_textures` see it.
- **Readback + PNG**: blit texture -> host buffer (pattern in
  `src/erhe/graphics/test/gpu_test_fixture.cpp::read_texture_rgba8`), then
  `Image_writer::write_png` (fpng, headless-capable).
- **Headless GPU test suite**: `src/erhe/graphics/test/` runs a headless
  Vulkan device, fails tests on validation messages, and already has
  `draw_fullscreen_triangle(fragment_source, ...) -> pixels` - exactly the rig
  to validate composed shaders.

---

## Architecture Decisions

1. **Generation model: Material-Maker-faithful GLSL composition.** The value
   flowing through graph links is a *shader code fragment* (globals +
   uniforms + inline code + an output expression still containing `$uv`), not
   a texture. Rendering happens only at sinks: node preview thumbnails, the
   output node and buffer nodes. Rationale: the entire codegen core
   is pure string logic - unit-testable without a GPU; no intermediate
   quantization or VRAM cost; scalar parameter edits update uniforms without
   recompiling; the SPIR-V cache absorbs recompiles of unchanged sources.

2. **Fragment shader fullscreen pass, not compute.** Material Maker bakes via
   compute; the fragment RTT path has the `brdf_slice`/`post_processing`
   precedent and needs no storage image binding (which exists on every
   backend). Compute can be revisited for iterative buffers later.

3. **Pure codegen core is a new library `src/erhe/texgen/` (`erhe::texgen`)**
   with its own gtest suite (`src/erhe/texgen/test/`), no graphics
   dependency. It defines: the type system + conversion table, `Shader_code`,
   the substitution engine, `Node_descriptor`, and the graph composer that
   emits a complete fragment-shader body. GPU validation of composed sources
   lives in the existing `src/erhe/graphics/test/` suite (it links
   `erhe::texgen`), reusing the headless device fixture.

4. **Nodes are data: C++ descriptor tables, one generic node class.**
   Mirroring `.mmg` `shader_model`, a `Node_descriptor` holds inputs (name,
   type, default expression, function flag), outputs (type + expression),
   parameters (float/color/enum/bool/size...), global GLSL, and inline code -
   most node types are a descriptor entry with GLSL in raw string literals,
   not a bespoke class. This keeps the door open for loading
   `.mmg`-compatible JSON later without committing to it now.

   **Node descriptor sources.** `nodes/texture_node_builder.hpp` holds the
   builder helpers (`add_input`, `add_output`, `add_float`, `add_color`,
   `add_enum`, `add_bool`, `add_size`, `add_gradient`, `add_curve`,
   `add_polygon`, `add_polyline`, `add_splines`, `add_lattice`) and
   `Texture_node_registry`. Each family is one file
   `nodes/descriptors/texture_nodes_<stem>.cpp` defining
   `register_texture_nodes_<stem>(Texture_node_registry&)`, which calls
   `registry.add(descriptor, Palette_visibility, stem)`; a `hidden` node is
   known to the factory and absent from the palette.
   `nodes/texture_node_descriptors.cpp` calls every register function in a
   fixed order, owns the lookup and the self-check; registration order is
   the order within a palette category. `nodes/texture_node_includes.{hpp,cpp}`
   hold the shared GLSL chunks: `mm_include_<name>()` returns the
   `erhe::texgen::Global_chunk` whose code is the `global` of Material Maker's
   node `<name>`, verbatim, and a descriptor names it in `includes` where the
   `.mmg` does; `all_mm_include_chunks()` lists them for the self-check.
   A descriptor whose own `global` would define a function of a chunk names
   the chunk instead (`blend`, `adjust_hsv`).

   **Porting a Material Maker node.** `scripts/mmg_convert.py
   --material-maker <material-maker>` writes the C++ a port starts from; its
   output is edited and committed, the script is not a build step. The
   ported nodes and library groups were converted from Material Maker master
   at commit `842d7e17cdf1060793b4ae57d70d98f1b7b972a6` (2026-11-28); a
   later port diffs upstream against that commit. A newer Material Maker
   version of a node erhe has replaces it under the unversioned erhe name
   (`bricks` is `bricks3`, `blend` is `blend2`, the library group
   `normal_map` is `normal_map2`, the group `gaussian_blur` replaces
   `blur`; `REPLACEMENTS` in the script); graphs saved with the replaced
   node are not migrated. An older version whose output the newer one
   does not reproduce is ported beside it ("Legacy nodes").
   - `--descriptor <name>[,...] --out <file>`: per node the attribution
     comment, `build_<name>()` in the builder helpers, the register line and
     a coverage row for the table above. Label is the `shader_model` name,
     category from the node's section of `material_maker/library/base.json`
     (or that of its newest version), parameter labels from `label` without
     its `N:` row prefix (else `shortdesc`, else the name). Defaults are the
     values of the `.mmg`'s instance `parameters` block; a generic node is
     written as its template ("Ports that grow"). GLSL, enum code and labels
     are copied verbatim; a non-ASCII character is written as its UTF-8 `\x`
     escapes.
   - `--includes <name>[,...] --out <directory>`: writes
     `texture_node_includes.hpp` and `.cpp` with the named chunks added to
     those already committed; `--includes library` names every include of
     the library's 2D nodes, compounds' inner nodes included.
   - `--check <name>[,...] --editor <headless editor>`: launches the editor,
     reads `texture_graph_list_node_types` and prints each difference
     between the node erhe has and what `--descriptor` would write (label,
     category, inputs, output types, each parameter's kind, label, default,
     range and enum labels, parameter order).
   - `--diff <name>[,...]` or `--diff-stem <stem>`: per node a unified
     diff of the committed `build_<name>()` (left: what `--descriptor`
     writes, right: the committed function) or `identical`, then
     `diff: <n> identical, <m> differ: <names>`. Only line-end whitespace
     and comment lines are ignored; the exit code is 0. Material Maker's
     doc images are node screenshots, so this diff is the machine-made list
     of where a port deviates from its source.
   - `--group <name>[,...] [--stem <stem>] --out <file>`: converts a
     compound (a `.mmg` of type `graph`) to the library group asset
     `res/editor/texture_graph/library/<name>.json` and writes its companion
     descriptors, with their `hidden` register lines for
     `texture_nodes_<stem>.cpp` (default stem `groups_plain`), to `<file>`
     ("Library groups"). `--library-graph "<display name>"[,...]` adds an
     inline graph of Material Maker's `material_maker/library/base.json`,
     converted as the asset of its snake_case name (`warp_1`).
     `--dry-run` writes nothing and prints, per
     compound, the inner nodes, the counts, the companions and one
     `group <name>: lacks <type>: <reason>` line per inner node or remote
     parameter erhe cannot represent (else `lacks nothing`); `--group`
     without `--dry-run` writes no asset of a compound that lacks anything.

   The script changes no GLSL; it prints a `finding <node>: ...` line for
   each trap it recognizes: an instance-block default that differs from the
   `shader_model` default or lies outside the range, an integer literal
   argument of `pow` or `clamp`, a brace-initialized array and a GLSL reserved
   word as an identifier (Godot accepts them, glslang does not), a `global` that defines a function another
   erhe text defines differently (the self-check below would report it), an
   include with no chunk, a value or parameter type erhe lacks (the
   parameter is left out with a comment), `$in.variation` and `$?n`,
   `shader_model` fields with no descriptor equivalent (`custom`, `exports`,
   `preview_shader`), a generic template, every non-ASCII character, an
   input's `label` and `shortdesc`, a parameter's `control`, the instance's
   `seed` and `seed_locked`, a splines value's `point_groups`, the `@NOCODE` and `@KEEPTYPE` markers and the
   `$in.size` / `$in.texture` suffixes. Ignored without a finding:
   `longdesc`, `shortdesc` of parameters (but as a label fallback), a
   float's `widget`, `group_size`.

5. **Editor integration copies the geometry-graph pattern**
   (`src/editor/texture_graph/`): `Texture_payload` + `Texture_pin_key`,
   `Texture_graph_node` base, factory, `Texture_graph_window`, the four undo
   operations, JSON v1 serialization, MCP tools. `erhe::graph` is shared
   unchanged. We deliberately do NOT extract shared window/evaluator templates
   up front: the geometry graph is freshly stabilized behind a 120-check smoke
   sweep, and the texture graph does not need the async shadow-clone engine
   (composition is cheap; only shader *compiles* may need async, which is a
   different mechanism). Once the texture window exists and its real shape is
   known, a dedup pass across the three `erhe::graph` consumers can be
   evaluated as separate follow-up work.

6. **Unified expression payloads.** There are no separate scalar payload
   types: a float constant node outputs type `f` with expression `0.5`; a
   color constant outputs `rgba`. Any of `f`/`rgb`/`rgba` links to any other
   ("Pin types and conversions" below). Types: `f`, `rgb`, `rgba`, `sdf2d`,
   `fill`.

7. **Parameters as uniforms.** Float/color parameters become entries in one
   std140 UBO per composed shader (respecting the project's explicit
   alignment rules); editing them updates the UBO only. Enum/bool/size
   parameters substitute code fragments/literals and therefore recompile on
   change - matching Material Maker semantics.

8. **Evaluation model: dirty-flag incremental, synchronous composition.**
   Like the geometry graph, nodes are born dirty and widget edits call
   `mark_dirty()`; evaluation walks topo order recomposing only dirty
   subtrees. Each node caches its composed `Shader_code`. Preview rendering
   and output baking are recorded during the editor frame (the window's
   render hook), never blocking on GPU readback. Programs compile off the
   main thread ("Program compilation"). An iteration zone records a bounded
   part of its run per frame and continues it on the next frames; its result
   arrives when the run completes ("Iteration").

### Pin types and conversions

A pin's key is its value type (`Texture_pin_key`, the type plus one; pin
keys are not saved, a scene stores link slots). `Texture_graph` overrides
`erhe::graph::Graph::are_keys_compatible()` with
`erhe::texgen::is_link_compatible()`: a link needs equal Material Maker
slots, so any `f` / `rgb` / `rgba` output links to any `f` / `rgb` / `rgba`
input, `sdf2d` links only to `sdf2d` and `fill` only to `fill`. The node
editor's link drag, `Texture_graph_window::connect()` (UI drop and MCP
`texture_graph_connect`), `erhe::graph::Graph::connect()` and scene load all
ask that one predicate. A pin is filled with its type's color from
io_types.mmt: `f` #8D8D8D, `rgb` #33A3C7, `rgba` #335DC7, `sdf2d` #E8A31D,
`fill` #2DB76C.

The inputs of the `output`, `material_output` and `buffer` nodes are slot 0
types; an `sdf2d` or `fill` value reaches an image through a node that
converts it (`sdshow`, the `fill_to_*` nodes). A node preview or a PNG export
of an `sdf2d` or `fill` output shows Material Maker's preview of the value
(`doc/erhe/texgen.md` "Composition model"). The graph shows only the link: no
conversion node appears in the node editor, the MCP node listing or the
saved file.

The value converts where the input reads it, with the
`erhe::texgen::convert()` table (`value_type.cpp`):

| Link (source -> sink) | Sink reads |
|---|---|
| `f` -> `rgb`     | `vec3(v)` |
| `f` -> `rgba`    | `vec4(vec3(v), 1.0)` |
| `rgb` -> `f`     | `v.r` |
| `rgba` -> `f`    | `v.r` |
| `rgb` -> `rgba`  | `vec4(v, 1.0)` |
| `rgba` -> `rgb`  | `v.rgb` |

Descriptor nodes get the conversion from the composer at each typed input.
Sinks that render what is linked to an input (the output, buffer and
material output nodes, and the MCP export of an output node) build their
DAG with `build_texture_input_dag()`: when the source's type differs from
the input pin's, the DAG sink is a hidden identity Compose_node with one
input of the pin's type (`implicit_convert_<type>`), never registered in the
factory or palette. The `greyscale` (weightings) and `ensure_greyscale`
(average) nodes remain for a mix of the channels.

### Buffer node

`Texture_buffer_node` renders the subtree linked to its highest-channel
input into its own square texture; downstream compositions sample that
texture (`tex_<binding>`) instead of inlining the subtree. With no source,
linked directly or through an unconnected group input, it renders
transparent black, as Material Maker's `gen_buffer.gd`; so does the
`init` input of an iteration zone.

A buffer rendering its grayscale input stores one channel
(`Texture_target_format::unorm8_red` / `float16_red` / `float32_red` for
its format; srgb8 has none), as Material Maker stores a buffer whose source
is `f`. Its outputs read `.r` (`Compose_node` stored type grayscale); a
node sampling its texture itself (`$in.texture`, e.g. the fast blur of
`occlusion2`) reads (r, 0, 0, 1), as in Material Maker. The node preview
draws it as grey (`erhe::imgui::Texel_channels::red`).

An input a descriptor reads as `$in.texture` or `$in.size`
(`Node_descriptor::input_needs_sampler_source()`) needs a sampler source
(a buffer, an image node, an iteration zone) linked to it, directly or
through a group input of the same type. A node whose such input is linked to
any other source does not render; `Texture_descriptor_node::evaluate()`
sets the node's link error, drawn in red on the node, listed as
`link_error` by `get_texture_graph` and logged once when it changes. An
unlinked such input is no error: the node composes nothing until a buffer
is linked. Its parameters,
with their saved keys:

| Key | Values | New node | Saved graph without the key |
|---|---|---|---|
| `size_mode`  | `relative`, `absolute` | `relative` | `absolute` |
| `size_scale` | 0.25, 0.5, 1.0, 2.0 (relative mode) | 1.0 | 1.0 |
| `size`   | 128, 256, 512, 1024, 2048 (absolute mode) | 512 | 512 |
| `format` | `unorm8`, `float16`, `float32` (RGBA 8-bit unorm, 16-bit float, 32-bit float) | `float16` | `unorm8` |
| `filter` | `nearest`, `linear` | `linear` | `linear` |
| `mipmap` | `true`, `false` | `false` | `false` |
| `pause`  | `true`, `false` | `false` | `false` |
| `evaluation` | `buffer`, `scene_default`, `faster`, `exact` ("Faster and exact evaluation") | `buffer` | `buffer` |

**Size.** A buffer or an iteration zone (`Target_size`, shared code) takes
its resolution in one of two modes. `absolute` renders at `size`. `relative`
renders at `size_scale` times the size of its largest consumer, clamped to
128 - 2048, so scale 2.0 behind a 2048 output
stays 2048 and scale 0.25 behind a 256 output is 128. A new node is
relative at 1.0, so an intermediate target matches the resolution of the
output it feeds. A relative target without a consumer renders at 128, the
size of a preview. The node shows the resolved size below the scale combo.

The consumers of a node are the first outputs, material outputs, buffers and
iteration ends reached downstream of it; the walk passes through every other
node. A relative buffer or zone is a consumer at its own resolved size, so a
chain resolves from the output upstream. The walk crosses group boundaries in both directions,
as `request_consumer_previews()` does: a buffer inside a group scales from
the consumers of the group's output, a buffer feeding a group input from
the targets inside the group. Each group instance holds its own subgraph,
so two instances of one asset behind outputs of different sizes resolve by
themselves. A node with several consumers scales from the largest. An
`output` or `material_output` inside a group is no consumer: a target that
feeds only such an output renders at 128.

Inside an iteration zone the begin's image has the size of its end. A
consumer of the begin outside the loop counts for the zone; a relative
target inside the loop takes its size from the zone and never gives it one.
A group parameter linked to the inner `size` (the `pow2` map) makes that
target absolute, since the group writes the value; a buffer feeding that
group follows it.

`size` is always the stored absolute choice, never the resolved size. A
saved graph or a `texture_graph_set_parameter` call that carries `size`
without `size_mode` sets `absolute`, so a file written before the modes
renders as before; a call with neither key (`pause`) keeps the mode.
`get_texture_graph` reports `size_mode`, `size_scale` and the resolved
`target_size` (as of the last evaluation) of each buffer and zone end, and
a group's `inner_targets` list the resolved size of the targets inside it,
each with its `path`: the index of the node among its group's nodes, one per
group level.

The resolution runs when something it depends on changed: a node is added
or removed, a link is made or broken, a size, mode or scale is edited, or a
group asset reloads. `Graph::m_is_sorted`, which the graph clears on every
structural change, is the signal. The outermost graph runs
`Texture_graph::resolve_target_sizes()` before its evaluation, and no node
polls. A node whose resolved size differs from its last one is marked
dirty, so its target is re-created once. The bake key takes the resolved
size: two nodes that resolve to the same size share bytes.

A float buffer carries values outside [0, 1] and more than 8 bits of
precision from one subtree to the next; an 8-bit buffer clamps. A buffer
renders its subtree once, without the seed variation of its consumer, as
in Material Maker: a tiler or splatter with Variations fed through a
buffer repeats one image. Graph load
creates nodes with `make_saved_texture_graph_node()`, which gives a buffer
the `unorm8` format a file without the key was rendered with; the palette
and `texture_graph_add_node` use `make_texture_graph_node()`, with the
new-node values. An absent key in `texture_graph_set_parameter` keeps the
current value. The output and material output nodes bake 8-bit
(`Texture_renderer::color_format()`), and `texture_graph_export_png` writes
8-bit pixels.

`Texture_buffer_node::get_target_options()` hands the options to
`Texture_renderer::render_into()`, which re-creates the target when its
size, format or mip chain differs; a parameter edit marks the buffer dirty,
so the target is re-created once, on the frame the buffer re-renders. The
replaced target is released at once; the backend frees its memory when the
frames that used it complete. A buffer removed from the graph releases its
target (the node may stay in the undo stack); an undo re-inserts it dirty and
it renders again, so a paused buffer renders its current input once. With `mipmap` the renderer generates the mip
levels after the render (`Blit_command_encoder::generate_mipmaps()`).
`make_texture_sample_bindings()` carries each buffer's options into the
compositions that sample it, and the renderer picks one of four samplers
(nearest or linear, with or without mip levels; a linear filter with mips
is trilinear).

The renderer reads `Device::get_format_properties()` once per format. A
format that is not linearly filterable on the device (32-bit float on
Vulkan devices without `VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT`;
Metal reports it through `supports32BitFloatFiltering`, true on every Apple
silicon GPU) is sampled nearest and gets no mip levels, since mip
generation blits with linear filtering; a format that is not color
renderable falls back to `unorm8`. The renderer logs a warning naming the
substitution when it creates such a target.

### Faster and exact evaluation

A shader that reads an input many times per texel computes everything inlined
into that input each time: a Multi Warp of quality 50 reads its heightmap about
280 times, and a 9 octave noise behind it made one pass of 5.7 s on a Quest 3. A
buffer on the input is far cheaper, but it changes the image: detail finer than
its texels is lost or moves, and Material Maker has no such buffer. The user
chooses (user, 2026-12-14):

- **Scene**: `Scene_settings::graph_evaluation` (Properties "Graph
  Evaluation", MCP `set_scene_settings`), `faster` (the default) or `exact`. A
  change (`Texture_graph_baker::on_graph_evaluation_changed()`) bakes the graphs
  again that have a node following it. A graph outside a scene (an open group
  asset) takes `faster`.
- **Node**: Multi Warp's "Evaluation", `Scene Default` (the default), `Faster`
  or `Exact`. It is a configuration parameter of the library group `multi_warp2`,
  which sets the `evaluation` of a buffer on its heightmap input (`float32`, 2
  times the size of the node's target, at most 2048).
- **Buffer node**: `evaluation` offers the same choice to any graph; `buffer`,
  its default, always buffers.

A buffer passes its input (`Texture_buffer_node::passes_input()`) when the
choice is `exact`, and when the input is a texture already (a buffer, an image,
an iteration zone), which a second texture would only blur. It then is a node
like any other: no sampler source, composed as the identity
(`texture_pass_through_descriptor()`), no consumer for a relative size upstream.
`exact` bakes are byte-identical to those of a graph without the buffer. The two
choices have different bake keys, so an editor asset holds the bakes of both
once each was saved.

`mmg_convert.py` adds the buffer and the parameter to the groups of its
`EVALUATION_BUFFERS` table.

### Material output

`Texture_material_output_node` composes each channel the way the other
sinks do and carries the sampler declarations and the textures bound to
them (`make_texture_sample_bindings()`) in its `Material_channel_export`, so
a channel with a buffer, an image node or an iteration zone behind it,
directly or inside a group, renders the same in the bake, in the material
binding and in `texture_graph_export_material`.

A bake of the `output` and `material_output` nodes, plain or compressed,
is a hidden child prim of the owning Graph Texture
(`Texture_graph_node::attach_bake()`), so it enters and leaves the
content library with the graph on insert, remove, undo, redo and delete.
Deleting a Graph Texture removes it with its subtree
(`Item_remove_children::keep`, as for a terrain), so bakes attached after
the delete was recorded leave and return with it too. A node whose scene
picker names another scene binds that scene's Material to the bakes under
its Graph Texture, a cross-scene reference: `collect_graph_bake_slots()`
finds a bound bake's owner through its parent, so a save of the Material's
scene treats the slot as a graph bake. When the owner is gone (its scene
closed, or the Graph Texture deleted) the slot keeps the last bake: it
renders, and a save writes the slot empty.

Every bake of the `output` and `material_output` nodes has the full mip
chain: the renderer generates the levels after each render
(`Blit_command_encoder::generate_mipmaps()`, a 2x2 average per level in
linear light for the sRGB bakes; the bake sizes are powers of two, so no
level reads across the tile edge), and a size change re-creates the target
with the new level count. A bound bake is sampled with
`get_bake_sampler_state()`: linear filtering, linear mipmapping, repeat and
the device's maximum anisotropy. A compressed bake carries its own chain
(`doc/editor/graph_texture.md` "Compressed bakes").

The normal pin takes Material Maker's normal encoding, in which a flat
normal is (0.5, 0.5, 0.0) (`normal_map`, `normal_blend2` and every other
ported node). The node converts it as Material Maker's `material.mmg`
does, `n*vec3(-1.0, 1.0, -1.0)+vec3(1.0, 0.0, 1.0)`, into the tangent-space
encoding of the normal slot, so a flat normal bakes to (128, 128, 255), and
then rebuilds Z as `sqrt(1 - x*x - y*y)` (X and Y are scaled back where they
are longer than one). Material Maker's preview does the same (Godot ignores
the Z of a normal map), and a graph relies on it: `mwf_output` overlays two
normals channel by channel, which leaves no unit vector. Z keeps its sign, so
a conventional normal map linked straight in is still refused by the
compression (`doc/editor/graph_texture.md` "The normal slot"). A
graph that binds an `output` node's texture to a material's normal slot
puts `normal_map_convert` ("From/To OpenGL", the same conversion) before
the output.

The node's factors are the material scalars of its baked channels, as
Material Maker's `material.mmg` applies them: `albedo_color` (rgb) is the
base color factor of the albedo bake, `metallic` and `roughness` scale the
ORM bake's metallic and roughness (the roughness factor is in the bake while
"Normal to roughness" is in use, below), `emission_energy` is the emissive
factor, `normal_scale` the normal texture scale, and `occlusion_direct`
the material's `occlusion_direct_strength`, the share of the occlusion that
also darkens direct light (Material Maker's `ao`, Godot's AO light affect).
The defaults (white, 1, 1, 1, 1, 0) pass the bakes through unchanged. An
unconnected metallic pin bakes 0, where Material Maker reads `$metallic`
and renders `metallic * metallic`; the import notes that case.

The node's mip rows set how its compressed bakes are resampled: "Color mips",
"Normal mips" and "Data mips", each a filter combo with `lobes` and
`kaiser alpha` sliders where the filter reads them (`doc/editor/graph_texture.md`
"The mip settings"). "Normal to roughness" (`normal_variance_roughness`, 0 to
2, default 1, 0 off) widens the compressed roughness levels below 0 by the
spread of the linked normal of an assigned material. While it does, the ORM
bake holds `roughness` in G (linked roughness times the factor) and the
material's roughness factor is 1. With no ORM channel linked the node then
bakes a constant (1, 0.5, 1) and binds it to metallic-roughness only, with
material roughness 1 and metallic 0; without that bake they are 0.5 and 0.
`doc/editor/graph_texture.md` "Normal variance into roughness" has the rules.

The `output` node has the same mip rows, for the classes of the slots bound to
its `Graph_texture` (its one bake is encoded once per bound slot). It has no
normal to roughness row: its bake has no partner normal bake.

### Color encoding

Graph values are what Material Maker computes and shows: a color is
sRGB-encoded, so the value 0.5 displays as the 8-bit code 128 and an
exported PNG holds the values as they are. Ported shaders compute on these
values unchanged; the graph never converts between linear and sRGB inside a
composition. Where the values leave the graph, each consumer reads them by
that convention:

- Node previews draw with `erhe::imgui::Texel_transfer::srgb`: the ImGui
  shader decodes the stored values of a `unorm8` or float target before its
  linear blending, as it decodes an sRGB texture, so a preview shows what
  Material Maker shows. Data maps (normals, roughness) preview the same way,
  as in Material Maker.
- A bake a material samples as a color (base color, emissive) renders into
  an `srgb8` target (`Texture_target_format::srgb8`, `get_bake_format()`):
  `Texture_renderer` gives that program a `main()` that decodes
  `out_color` before the hardware encodes it again, so the target stores the
  composed values and a material sampling it reads them as sRGB colors. The
  Material output node bakes albedo and emissive this way and normal and ORM
  into `unorm8`; an Output node bakes for the kind of the material slots
  bound to its Graph Texture (base color when unbound) and bakes again when
  a binding changes the kind. A Graph Texture bound to slots of both kinds
  keeps the format its bake has.
- The Image node passes an sRGB texture's stored codes to the graph (see
  "Image node").

The composer's entry point is `texture_graph_main()`; `Texture_renderer`
writes `main()`, and an srgb8 target makes another program.

### Image node

`Texture_image_node` (`image`) has no input, one `rgba` output and one
parameter, `texture`: the name of a texture of the content library of the
scene that hosts the graph. The name is the texture's key, as for the other
by-name references of graph nodes; the node writes the texture's current
name, so a rename carries into the next save. It composes like a buffer: a
sampler source whose texture `make_texture_sample_bindings()` binds,
sampled with linear filtering and with the texture's mip levels when it has
them. An sRGB texture reaches the graph as its stored codes, as Material
Maker reads an image: the node renders a `unorm8` copy of it (sampled
through the hardware decode and encoded again, exact at 8 bits, with mip
levels) and binds the copy, so its export equals the source image. A linear
texture is bound as it is.

The picker lists the textures shown in the UI; the hidden bake of a Graph
Texture is not listed, since a graph shares its result through the Graph
Texture itself. The node holds the texture under the rules of
`doc/editor/coding_rules.md` "Scene-hosted references in editor parts": it
resolves the name in its own scene's library only, and only while that
scene is registered, so a scene closing takes the node and its texture out
together; it subscribes to `App_message_bus::items_removed` and drops the
texture when an undo takes it out of the library, keeping the name. A node
leaving the graph (into the undo history) drops its texture the same way,
keeping the texture's current name, so an undo of the removal resolves a
renamed texture.

A node whose texture is missing (no name, a name the library does not list,
a texture removed) has an output without a producer: a link from it reads
as unconnected (the consumer's default expression), its thumbnail is empty
and `texture_graph_export_png` answers that the node has no composable
output. The node resolves the name when it evaluates (a load, a parameter
edit, an undo) and, while it is drawn, once per frame until the texture is
found, since the content library announces no additions; a texture that
arrives later while the node is not drawn is found at the node's next edit.

### Point-list parameters

The polygon, polyline, splines and lattice parameters of `erhe::texgen`
(`doc/erhe/texgen.md` "Point-list parameter codegen") are used by
`sdpolygon`, `polycurve`, `splines` and `distort`. Each kind has a widget in
`texture_graph_widgets.cpp`, drawn on the canvas node and, with the gradient
and curve widgets, in the "Extra" row of the Node Properties window, since
these kinds are no registered properties. The widget is a square of uv
space, y down as in the image; a point is dragged to move it, and an edit
reaches the node in the frame it happens, as one undoable parameter
operation per gesture.

- Polygon and polyline: a double-click on empty space inserts a point on
  the nearest edge (Material Maker's `add_point`), a double-click on a point
  removes it while more than three remain.
- Splines: a double-click on empty space adds a straight bezier of four
  points across the click, a double-click on a point removes its bezier;
  the selected point's width and offset are edited below the box. Material
  Maker's linked points (`point_groups`) are not ported: each bezier moves
  on its own.
- Lattice: grid points move; the size steppers (1 - 8 per axis) resample
  the grid as Material Maker's `resize()`.

In the node's parameters, `texture_graph_set_parameter` and
`texture_graph_list_node_types` (whose `kind` is `polygon`, `polyline`,
`splines` or `lattice`) the values are JSON:

- polygon, polyline: `[{"x": f, "y": f}, ...]`, three points or more;
- splines: `[{"x": f, "y": f, "width": f, "offset": f}, ...]`, four points
  per bezier, possibly empty;
- lattice: `{"size": [x, y], "points": [{"x": f, "y": f}, ...]}` with
  `(x + 1) * (y + 1)` points, row major.

`Texture_descriptor_node::refuse_parameters()` refuses a value of another
shape or a lattice size outside 1 - 8 per axis, and nothing changes; a graph file's malformed list leaves the
parameter at its current points and logs a warning. `texture_graph_list_node_types` reports the
descriptor's own default; a node starts from the `Compose_node`
normalization of it (an empty polygon is Material Maker's triangle).

### Iteration

Material Maker's `iterate_buffer` feeds its own output back into its loop
input, a cycle `erhe::graph` refuses. erhe splits it into a zone of two
nodes, which the palette entry "Iterate" (and `texture_graph_add_node` with
type `iterate`, which answers with the end node) creates together, in one
undo step:

- `iterate_begin` (`Texture_iterate_begin_node`) has one `rgba` output, the
  image of the previous iteration. It is a sampler source.
- `iterate_end` (`Texture_iterate_end_node`) has the inputs `init` and
  `loop` and one `rgba` output, the result of the last iteration, also a
  sampler source. Its parameters, with their saved keys:

| Key | Values | New node |
|---|---|---|
| `zone`       | the id of its `iterate_begin` | - |
| `size_mode`  | `relative`, `absolute` | `relative` |
| `size_scale` | 0.25, 0.5, 1.0, 2.0 | 1.0 |
| `size`       | 128, 256, 512, 1024, 2048 | 512 |
| `iterations` | 1 - 50 | 5 |
| `shrink`     | `true`, `false` | `false` |
| `format`     | `unorm8`, `float16`, `float32` | `float16` |
| `filter`     | `nearest`, `linear` | `linear` |
| `mipmap`     | `true`, `false` | `false` |

The size keys behave as those of the buffer ("Buffer node").

The end holds its begin (`Texture_iterate_end_node::set_begin()`); the begin
saves its own id as `zone` and the end the id of its begin. Graph load and
paste pair each end with the begin of the same saved `zone` among the nodes
they create (`pair_texture_iteration_zones()`), so a pasted or duplicated
zone pairs with its own copy. Removing either node removes both in one undo
step, and copy, cut and duplicate take the other node along
(`Graph_editor_window_base::complete_node_set()`); undo re-inserts the same
node objects, which keep their pairing.

A run of the zone renders `init` into target A at `size`, then for each
iteration binds A as the begin's image, renders the `loop` subtree into
target B and swaps the two, always the full count. With `shrink` iteration
`i` renders at `size >> i`, at least 1 x 1, as Material Maker does (which
stops at 4 x 4); the loop subtree is composed by uv, so it reads the
previous, larger image through the sampler at the smaller size. A buffer
or a nested zone inside the loop subtree that depends on the begin renders
again in each iteration, before the loop subtree; a nested zone renders its
whole run there (`render_whole_run()`), inside one step of the outer run.
The budget does not split a nested zone's run: a large nested zone (2048 x
50) still records all its iterations into one frame's command buffer.

**Runs across frames.** One render of the end records at most
`c_iteration_texel_budget` texels of the run (2048 x 2048, one iteration at
the largest size) and always at least one step, so a run advances on every
frame. A step costs its target's area plus the area of each buffer and the
whole run of each nested zone in the loop subtree; init is a step of its
own. A run whose total fits the budget (a 256 x 50 zone) completes in the
render that starts it; a 2048 x 50 zone takes 51 frames (init, then one
iteration per frame). The budget counts texels, not time, so a frame's
command buffer stays bounded (50 iterations at 2048 in one command buffer
exceed Metal's GPU command timeout under KosmicKrisp) and a run takes the
same frames on every machine. The run keeps its next iteration and the
target that holds its current image; a render after which the run
continues requests the end's render for the next frame
(`request_preview_render()`, which reaches an enclosing group too), so a
run is driven by its own request and a steady graph renders nothing.
`mark_dirty()` of the end (an edit of the zone or of anything upstream, an
undo) and a render request from outside the zone (a sampled texture
upstream re-rendered, such as another zone completing its run) abandon the
run, and the next render starts one from init: a drag
upstream of a large zone renders init and the first steps each frame, and
the result arrives once the drag stops. Removing the zone ends its run and
releases its targets.

Until a run completes, the end's sampled texture is the result of the last
completed run and the begin's image outside the loop is that run's last
input, so no consumer samples a half-finished image. A run that fits one
render renders into the published pair of targets; a run that spans frames
renders into a second pair and publishes it at completion, then releases
the pair it replaced (the backend frees it when the frames using it
complete), so a zone holds four targets of its size only during a run that
spans frames. Targets are
re-created only when their size, format or mip chain changes, as for the
buffer node. The node shows "Iteration k / n" while a run is in progress,
and the MCP node listing reports the end's `iteration_run` (`active`,
`next_iteration`, `runs_started`, `runs_completed`, `last_run_renders`).

The begin has no image while `init` renders, so an `init` subtree that
samples it does not render. After a run the begin keeps the input of the
last iteration; a node that samples the begin outside the loop reads that
image. At completion the end requests one more render of the begin's
downstream nodes and of its own (`request_preview_render()`, without
marking them dirty), which rendered earlier with the previous images; they
render later in the frame or on the next one. The walk enters a group a
node feeds through its `group_input` and leaves a group through its
`group_output` to the group's consumers, so inner buffers and the nodes
behind a group render again too; the buffers and zones of the loop subtree,
at every nesting depth, rendered from the last iteration's input already
and get no request. A nested zone's whole run requests nothing, since a
request could reach the outer zone and abandon its run; the outermost zone,
when it publishes, walks the consumers of each zone nested in its loop and
of their begins.
An end without a paired begin iterates a
loop subtree that does not read the previous image; a begin without an end
has no image. `texture_graph_export_png` of the end exports its result, and
the node listing reports the size of a sampler source's texture as
`sampled_texture`.

### Groups

A group is a texture graph saved as a group asset and used as one node.
`nodes/texture_group_node.{hpp,cpp}` holds the three node types (palette
category "Group"):

- `group_input` and `group_output` (`Texture_group_input_node`,
  `Texture_group_output_node`) are the interface: one pin each, with the
  parameters `name`, `type` (`f`, `rgb`, `rgba`, `sdf2d`, `fill`) and `order`
  (an integer, 0 for a new node). The type of a linked interface node does
  not change (`texture_graph_set_parameter` refuses it).
- `group` (`Texture_group_node`) references a group asset by its `path`,
  loads it into a private subgraph (a `Graph_texture` of its own, read by
  `read_graph_texture_graph()`) and has one input pin per `group_input` and
  one output pin per `group_output`, named and typed by them, ordered by
  `order` and then by the node's place in the asset.

**The asset format** is the graph JSON of a Graph Texture (version 1,
`nodes` and `links`, links by node index) with an optional `parameters`
array, the group's exposed parameters (replacing Material Maker's
`remote`):

| Entry | Keys |
|---|---|
| linked parameter | `name`, `label`, `targets`: `[{node, parameter, map}]` (`map` optional); optional `kind`, `default`, `min`, `max` |
| configuration | `name`, `label`, `default` (an index, 0 when absent), `configurations`: `[{label, values: [{node, parameter, value}]}]` |

`node` is an index into `nodes`, `parameter` a key of that node's
parameters. A linked parameter takes its value, and its widget (kind, range,
enum labels) when the first target is a descriptor node, from its first
target; its value is written to every target when the asset loads and at
each edit. A target whose node holds the value in another form names a
`map`, a conversion of the value written to it
(`Texture_group_target_map`, `apply_texture_group_target_map()`):

| `map` | Takes | Writes |
|---|---|---|
| `pow2` | a size exponent, an integer 7 - 11 | the target size 2^n in pixels (a buffer's or an iteration zone's `size`, 128 - 2048), which makes that target absolute |
| `f32_format` | a bool | the target `format`: `float32` for true, `float16` for false |

A linked parameter may state its own `kind` (`bool`, `float` or `size`),
`default` and, for `float` and `size`, `min` and `max`
(`read_texture_group_parameter_statement()`); then those give its value,
widget and range, and no target does, so it may have no target. It must state them when every target
carries a map (Material Maker's "32 bits", a bool written to buffer formats
only). Otherwise the first target gives the kind and range, so it carries
no map; an asset whose first target has a map and that states no kind, or
that names an unknown map, is refused at load. A value a target's map does not take (an exponent outside 7 - 11)
is refused (`texture_graph_set_parameter` answers with the reason), and the
widget of a size parameter that also sizes a target through `pow2` spans
the exponents 7 - 11 only, so the inner shader and the buffer always agree
on the resolution. The map is part of the asset: the window's document
keeps it, `Save` writes it (and refuses a parameter whose first target has
one and states no kind), the panel shows it after the target and the stated
kind above the targets, and the MCP node listing and
`texture_graph_group_asset` report the map per target and the stated kind as
`statement`; the node listing also
reports each target's current `value`, after its map. A configuration is an enum of the configuration labels; its
value writes the configuration's values to their targets, at load and at
each edit. Parameters apply in their order in the array. A target or a
configuration value cannot name `arity` (an arity change rebuilds the pins
of a node whose links the asset holds); such an asset fails to load.

**The group node's parameters** are `path`, `interface` (the
`{inputs, outputs}` pin names and types, written so a graph whose asset
fails to load keeps its pins and links) and one key per exposed parameter.
They take the usual paths: the node's widgets, the properties window,
`texture_graph_set_parameter`, serialization and the parameter undo
operation. A value of the wrong kind (a configuration index out of range, a
string for a number) is refused. The `path` of a group whose pins are
linked does not change; setting the `path` of a failed group again reads
the asset again. A relative path is relative to the working directory.
`load_asset()` takes the asset's JSON and a key naming it, so an asset
that does not come from a file loads through it too.

**Loading.** The asset is read when the `path` is set (a graph load, a
paste, an edit, an undo), since the pins exist before the links. The
asset is refused, with the reason logged once and shown on the node and in
the node's `group` entry of the MCP node listing (`state`: `empty`,
`loaded`, `failed`; `error`; `asset`; `node_count`; `parameters`), when it
is not a valid graph, when it contains itself directly or through nested
groups (the key of every asset being loaded is on a per-thread stack), when
groups nest deeper than `texture_group_max_depth` (8), when a group inside
it fails, when it has more than 32 inputs or outputs, when an exposed
parameter names a node or parameter the asset lacks, when its interface
differs from pins that are linked, and, at a graph load or paste, when its
interface differs from the saved `interface` (the saved links name pins by
slot, so pins that were removed, retyped, renamed or reordered would drop
the graph or rewire it). A failed group has no subgraph and forwards
nothing; it keeps the saved pins and the saved values of its exposed
parameters and writes them back, so a graph with a failed group saves back
unchanged, and a later load or reload of an asset with those pins applies
the values. Setting the `path` again without `interface` (after
disconnecting the pins) takes the asset's pins. `interface` is written by
the group; `texture_graph_set_parameter` refuses a value other than the
current pins.

**Composition.** A group has no GLSL of its own; its outputs are the
outputs of its inner nodes. `get_linked_output()` resolves a link from a
group's output through its `group_output` to the inner producer, and a link
from a `group_input` through the group node to the outer producer, at each
read, so no payload holds a pointer into a subgraph that was replaced. An
interface node whose type differs from the value crossing it composes as
the identity of its type (`texture_conversion_descriptor()`), which converts
the value. The composition therefore flattens the group:
`build_texture_compose_dag()` creates a `Compose_node` per inner node as for
any node, and `compose_input()` carries the walk (and the interior walk of
an iteration zone) across the boundary. Compose ids follow the walk, inside
groups as outside, so the same graph composes to the same text after a load,
a paste or an asset reload (the program cache and the SPIR-V cache find it),
and two instances of an asset, or nested groups, are distinct nodes of the
walk and never share a name.

**Editing a group asset.** The Texture Graph window edits either the
target Graph Texture of a scene or one group asset file. Its toolbar has the
asset path field and `Open` (the path in the field), `Browse...` (the
native file dialog), `New` (an empty asset), and while an asset is open
`Save` (to the path in the field), `Save As...` (the native save dialog)
and `Scene Graph`, which closes the asset; picking a target Graph Texture
closes it too. Closing drops unsaved edits. The file dialog's choice
arrives through the `texture_group_file_chosen` queue message, since SDL
may call back on another thread. An open asset is a
`Texture_group_document` (`texture_group_document.{hpp,cpp}`): a
`Graph_texture` of its own, read with the asset's key on the nesting
guard's stack and evaluated by the window's `update()`, its path, its `label` (written back by `Save`) and its
parameter list, whose targets name nodes by id while the asset is edited
and by index in the file. Every edit of the graph is the usual undoable
edit; while the asset is open on its own a `group_input` forwards nothing,
so the nodes it feeds preview their inputs' defaults.

The panel left of the canvas lists the interface nodes (direction, name,
type, order; an edit is the node's parameter edit) and the exposed
parameters: name, label, the targets of a linked parameter (with their
map, read-only), and the
default, the configurations and their values of a configuration
parameter, each removable; `New Configuration Parameter` adds one with one
empty configuration. A node's context menu adds to the list: `Expose
Parameter` makes a linked parameter of one of the node's parameters,
`Add as Target of` adds the parameter to a linked parameter, `Add to
Configuration` records its current value in a configuration. A parameter
list edit is one undo step (`Texture_group_parameters_operation`). The
context menu of a group node in any graph has `Open Group Asset`
(`open_group_asset_of_node()`): it opens the file of a path or library
group, and the entry of an embedded group ("Embedded groups"); and
`Ungroup` (below).

`Save` refuses an asset whose parameter names a node that is no longer in
the graph or a parameter the node lacks. After the file is written, every
group node whose asset key is the saved file's, in every scene's Graph
Textures and nested in their groups, loads it again
(`Texture_group_node::reload_asset()`), keeping the values of the
parameters that still exist with the same kind. A refused reload (the
interface changed while the group's pins are linked) leaves the node with
its previous asset; the panel's "Last save" section and the log name each
group node with its outcome. The MCP tool `texture_graph_group_asset`
(actions `new`, `open` (a `path`, or the `node_id` of a group node of the
current graph), `save`, `save_as`, `close`, `expose`,
`new_configuration_parameter`, `add_configuration_value`, `status`) calls
the same window functions and returns the asset's path, label, `embedded`
(`{graph, entry}` of an open embedded asset, else null), interface,
parameters and the last save's reloads.

**Dirty propagation.** An inner node marks its group dirty at the change
(`on_inner_change()`), and that group its own enclosing group. A change from
outside (a link, an upstream node) marks the group's `group_input` nodes
dirty when the group evaluates, so the inner nodes that read them evaluate
and render again; the group evaluates its subgraph in its own
`evaluate()`. The group's `render_products()` renders the inner buffers,
iteration zones and nested groups that need it, in the subgraph's
topological order, before its own preview of output 0; a nested group
renders no preview. The window clears a node's render request before its
render, so a request made during the render (an inner zone's consumers)
stays for the next frame. Removing a group from the graph keeps its
subgraph (an undo re-inserts the node with its pins) and releases its
preview and the inner nodes' side effects: buffers and iteration zones drop
their targets (logged as "released its target") and are marked dirty, so an
undo renders them again.

**Ungroup.** `Ungroup` in a group node's context menu (any loaded group:
embedded, file or library) and the MCP tool `texture_graph_ungroup
{node_id}` (`Texture_graph_window::ungroup_node()`) replace the node by
its inner nodes in the graph the window edits (the target Graph Texture
or the open group asset), as one undo step. The inner nodes except
`group_input` and `group_output` are copied as a paste copies nodes,
with their layout centered on the group node, their seeds and their
current parameters, which hold the group's exposed parameter values
already written to their targets through each target's map; nested
groups stay group nodes. The embedded descriptors and groups the inner
nodes use join the graph's tables under the paste's refusal rule. Each
link into input pin i is connected to every inner consumer of that
`group_input`, each link out of output pin j from the inner producer of
that `group_output`, and a `group_input` linked to a `group_output`
joins the two outer ends; an unlinked input leaves its consumers
unlinked. An interface node composed as the identity of its type, so
where the narrowest interface type a link crossed has fewer channels than
both of its ends (`rgba` through `f` or `rgb`, `rgb` through `f`) the
link runs through a typed switch at its first input (`switch_grayscale`,
`switch_rgb`, `texture_ungroup_conversion()`), which converts as the
interface node did; every other crossing reads the same value over the
direct link. The rendered outputs therefore stay unchanged. Undo removes
the copies and restores the group node with its links and parameter
values; redo ungroups again. A group that is not loaded (failed, or with
no asset) is refused, and so is one whose expansion would instantiate
more than `texture_graph_max_instantiated_nodes`.

**Undo across a reload.** A reload rebuilds the pins of an unlinked group,
outside the undo history. Link records in the undo stack
(`Graph_link_record` in `graph_editor/graph_operations.hpp`) hold the node
and the pin's slot, key and name and resolve the pin at each undo and redo.
A pin that moved to another slot is found by its key and name; a pin
that no longer matches is not connected, and the log names the link.

### Library groups

`res/editor/texture_graph/library/<name>.json` is a group asset with a
`label`, a `category`, a `stem` and an `attribution`; the directory holds
Material Maker's license text beside the assets (`LICENSE.md`).
`texture_group_library.{hpp,cpp}` lists the directory once, when
`Texture_graph_window` is constructed on the main thread, sorted by name
(`std::filesystem` on the desktop, `SDL_EnumerateDirectory()` with an
`assets://` path on Android, where `res/` is in the APK's assets; files are read with
`erhe::file::read()`). Each file is parsed at the listing, since the
palette needs its label and category, and its JSON is kept. A file whose
name is a descriptor or a built-in node type is skipped with an error.

Each file is the factory type `<name>`: `make_texture_graph_node()` creates
a `Texture_group_node` and `set_library_entry()` loads the kept JSON under
the nesting key `library:<name>`, so library groups nest in each other and
in user assets with the guard of "Groups". The palette lists the library
groups under their category, except an asset with `"hidden": true` (the
asset of a compound's inline graph), which is created by its type name, as
a hidden companion descriptor is, and which `texture_graph_list_node_types`
lists with `palette: hidden`. A library group writes no `path`; a saved
graph stores the type name, so a load takes the library's current asset;
`texture_graph_set_parameter` refuses `path`. A file that does not parse,
or an asset that is refused at load, leaves every instance in the failed
state with the reason (the node, the MCP node listing, the list tool's
`state` and `error`), logged once per type and reason; graph load keeps a
failed instance's saved pins, as for a failed path group, and an instance
whose saved `interface` differs from the library asset's pins loads failed
with the saved pins. A saved node with an `interface` and no `path` whose
type the library no longer lists (a removed file, or a name that became a
built-in type) loads as a failed group of that type with its saved pins and
values (`make_saved_texture_graph_node()`), and saves back unchanged.

The editor does not write the library: `Open Group Asset` on a library
group opens its file, `Save` (the window and `texture_graph_group_asset`)
refuses a path in the library directory, and `Save As` writes a copy
elsewhere, which a path group can then reference.

`texture_graph_list_node_types` reports a library group from an instance:
`descriptor: false`, `library: true`, `state`, `error`, `stem` (the
asset's), its pins, and per exposed parameter the inner target's widget
(kind, range) with the asset's value as `default`; a configuration
parameter is an `enum` of its labels. An input's `default` is the default
expressions of the inner inputs it feeds, which an unlinked group input
reads.

**Conversion** (`mmg_convert.py --group`). Inner nodes keep their order in
the `.mmg`, so a re-run writes the same file. An inner node maps to:

| Material Maker | erhe |
|---|---|
| a node erhe has (`REPLACEMENTS` renames newer versions) | that type, its parameter values converted to erhe's JSON |
| an older version erhe ports beside the newer one ("Legacy nodes") | that port, through its `INNER_TYPES` row when the name is the newer version's (`bricks` to `bricks_legacy`) |
| an older version erhe has only as the newer one | the newer type through the `INNER_TYPES` port and parameter map (`blend`; `transform`, whose `repeat` becomes `mode`) |
| a shader `.mmg` the library does not name | a hidden companion descriptor of the `.mmg`'s own name |
| an inline `shader`, or a node whose float parameter is an expression (`"1.0+$fw"`, `"$uv.x"`) | a hidden companion descriptor `<group>_<inner name>`; the expression is substituted for the parameter in its GLSL and each `$name` of a named parameter becomes a float parameter |
| another compound | the library group of that name |
| an inline `graph` node (`occlusion2`'s Fast Blur) | its own asset `<group>_<node name>`, written with `"hidden": true`, instantiated like another compound |
| `ios` | one `group_input` / `group_output` per port, `order` the port index |
| `buffer`, `iterate_buffer` | `buffer` (mipmap off unless a version 2 buffer says otherwise: Material Maker declares `mipmap` but creates every buffer texture with one level, so its `textureLod` reads (`fast_blur`) read level 0) and an iteration zone (`size` 2^n with n clamped to 7 - 11 and a finding, since erhe has no other target size; `float16` or `float32` by `f32`) |
| `switch` | one `switch`, `switch_grayscale` or `switch_rgb` per output by that output's producer type (input `c * outputs + o` is choice `c` of switch `o`, as `gen_switch.gd`), all set by the one `source` parameter through a linked parameter or a configuration; more than 4 choices, or an `sdf2d` / `fill` producer, is a `lacks` line |
| `remote` | the asset's `parameters`: `linked_control` and `named_parameter` as linked parameters, `config_control` as a configuration; a linked target that holds a size in pixels or a format takes the map `pow2` or `f32_format`, after the targets without a map |

A linked parameter whose targets are all buffer sizes holds pixels and
needs no map; one whose targets are all buffer formats states `kind: bool`.
An enum value is matched to erhe's list by its code, then by its label,
since erhe's list may differ from the `.mmg`'s; a value erhe lacks is a
`lacks` line. An inner node whose GLSL reads its seed gets erhe's `seed` from
Material Maker's (`gen_base.gd` `_deserialize()`: `seed_int` / 2^32,
`seed`, `seed_value`, else from the node's position), so two noise nodes of
one compound differ as in Material Maker; the compound's own seed, which
Material Maker adds to an unlocked inner seed, has no erhe counterpart, so
an instance cannot be reseeded. A missing kind (a switch of several outputs, a linked parameter whose every
target needs a map and no stated kind fits them) is a `lacks` line.

### Preview textures

A node whose preview is only a picture for the canvas
(`uses_display_scaled_preview()`: every node with a descriptor, an image, a
group, and a buffer that passes its input) shows it in a texture of
`Preview_texture_pool`, which both graph editors share. The size rule, the
pool and its reuse are those of `doc/editor/geometry_nodes.md` "Node
previews". A buffer, an iteration zone and the output nodes show the texture
they render for others, at its configured size, so what a downstream node
samples never depends on the zoom.

- `render_preview_dag()` renders with `Texture_target_owner::preview_pool`:
  `Texture_renderer::render_into()` takes a texture from the pool once the
  program and the sampled textures are there, renders into it, generates its
  mip levels and only then assigns it to the node, so the node shows its old
  picture until the new one is recorded. A target of the right size is
  rendered into again, so a node that renders in every frame takes no texture.
- The two pools stay apart: `Preview_texture_pool::is_pool_texture()` tells
  its textures by their deleter. `render_into()` replaces a target of the other
  owner (a buffer that starts or stops passing its input), and
  `Texture_target_pool::recycle()` only lets a pool texture go. A paused buffer
  holds an image it rendered itself, never its preview, and a buffer without
  such an image has no sampled texture (`get_sampled_texture()`).
- Every such preview is RGBA8, the format of the geometry graph's previews, so
  the graphs reuse each other's textures. A 2048 one with its mip levels has
  21 MiB, so the 64 MiB limit of free textures keeps up to three; a float
  preview would exceed or nearly fill it, and none exists.
- A changed composition renders in the same frame, in topological order. A
  preview whose size alone is out of date keeps its picture meanwhile:
  `Texture_graph_baker::render_preview_resizes()` renders two per frame over
  all shown graphs, the hovered node first, then those that grow (the most
  stretched first), then those that shrink. One whose render fails keeps the
  old size until it asks for another one or its composition changes. An image
  node renders its preview alone then, not its full size copy
  (`render_preview_size()`).
- The baker reports to the pool whether a window shows a graph
  (`set_shown_graph()`). A graph that is hidden gives up its previews at once
  (`doc/editor/graph_texture.md` "Residency"), and so does a node that leaves its graph.
  The nodes inside a group have no preview: no window draws them (a group
  asset opens as a graph of its own).
- The canvas samples a preview with its mip levels, and a buffer's or bake's
  texture too when it has them.

`get_texture_graph_memory` reports the displayed, requested and actual size
of each such preview (`previews`), the pool (`preview_pool`) and the number
of renders (`render_count`), which stands still while nothing changes.
The gate is `scripts/texture_graph_smoke_test.py --only preview_textures` (zoom sweeps, off-screen and pool limits, idle frames, hide and show).

### Program compilation

`Texture_renderer` (`texture_graph/texture_renderer.{hpp,cpp}`) keeps one
program per composition (its stages and one pipeline per target format) in
a cache the main thread alone reads and writes. A render or
`request_program()` that finds no program makes a compile job on the main
thread (the bind group layout, the `params` block and the source) and spawns
a task on the foreground executor, which builds the stages and the pipeline
of the requested format under an `erhe::graphics::Scoped_worker_context`
(a pipeline of another format of a built program is a job of its own). The
task reads its job and the renderer's members that do not change after
construction (device, vertex source, fragment outputs, shared layouts) and,
for a pipeline job, the installed program's stages; it writes its job's
results and, last, the job's state under the renderer's job mutex. The
renderer's destructor waits for every spawned job, of which those not
started build nothing, so a window closed or a scene closed while a task
runs frees nothing the task reads; a job whose node was
removed is installed like any other. Without an executor, and on a device
without worker contexts (OpenGL without a window), the compile runs in
place. A failed compile is cached as before and logs its message once.

A request names its requester, the target the program renders into (a
node's preview, a buffer's target, a zone's init or loop target, a material
channel). A requester has at most one job spawned: a newer program it asks
for while that job runs waits as its one deferred job, and replaces the
inputs of its job that has not started, so a drag of a point list, gradient
or curve point, which composes a new program each frame, builds the program
in flight and the latest one only. A request that finds its program built,
failed or compiling for another requester drops the requester's job that has
not started. `take_finished_programs()` spawns a deferred job when its
requester's job finishes.

The render returns false while the program is pending, and the target keeps
the previous image. `Texture_graph_baker::update()` takes the finished
jobs once per frame (`take_finished_programs()`, the hand-off; a check of an
empty list when none runs); when a program arrived, every node of the walked
graphs that waits for one is asked to render again, before that frame's
render pass; a dropped job wakes them too. The window marks a node waiting
when its render found a program pending (`Texture_renderer::get_deferred_render_count()` changed across
`render_products()`); a node waiting renders on no other request than a
wake, `mark_dirty()` or `request_preview_render()`, and a node whose
composition samples a waiting texture (a buffer, a zone, a group's inner
buffer) waits too, so it is not drawn from an image of the previous
program. An iteration zone requests the programs of its init, loop and
interior targets before each render of its run and records no step while
any is pending (the run waits); a group does the same for its inner targets and its preview.
`Texture_material_output_node` renders each channel on its own: a channel
whose program or sampled texture waits keeps its previous texture while the
other channels render, so the material can mix old and new channels until
the program arrives.

`render_and_read()` (the export tools) waits for a pending job of its
program (spawning it when deferred) and compiles an absent one in place, so
a readback never shows another program's image. `texture_graph_export_png`
and `texture_graph_export_material` answer on a later frame while a texture
they sample is not current (`texture_dag_samples_pending_texture()`): it
waits for a program, it or its enclosing group waits for a requested render,
it or a node upstream of it is an iteration zone with a run in progress
(`has_run_in_progress()`), or a node upstream of it changed and is not
evaluated yet. Before its readback an export joins the render phase in
flight (`App_context::join_render_phase`), so the targets it samples are
rendered on the GPU, not only recorded. Inside `batch` such an export
reports that it cannot wait. `get_async_status` reports the jobs not yet
taken as `texture_programs` and the zones whose run continued in the last
rendered frame as `texture_iteration_runs`, both terms of `idle`
(`App_context::get_async_in_flight_count()`), so a script's idle wait covers
the compiles and the runs. A deferred export marks its request as making
progress while either is nonzero, so a run of many frames does not expire
the MCP request timeout.

A node whose `render_dag()` rendered nothing keeps the reason in
`get_render_error()`: the composition error marker, the compile error, or
the sampled texture that has no image; it is empty after a render and while
its program is pending. An export whose sampled texture is current but has
no image answers `Sampled texture failed` with
`describe_missing_sampled_texture()`, which names the node, its group and
that reason, through chains of buffers.


### Following Material Maker upstream

The ports track Material Maker at the commit named in "Porting a Material
Maker node". To take a newer Material Maker, with `<material-maker>` checked
out at it:

1. `git diff --stat <pinned commit>..HEAD -- addons/material_maker/nodes
   material_maker/library/base.json` in `<material-maker>` lists the
   changed and new `.mmg` files and library entries.
2. A changed descriptor node: `mmg_convert.py --diff <names>` (or
   `--diff-stem <stem>`) shows the generated function against the committed
   one; carry the upstream change into
   `src/editor/texture_graph/nodes/descriptors/texture_nodes_<stem>.cpp`
   and keep erhe's own edits (glslang fixes, renamed collisions), which
   show as the committed side of the diff. `--check <names> --editor
   <headless editor>` lists pin and parameter differences.
3. A changed or new compound: `--group <name> --dry-run` reports the inner
   types erhe lacks; `--group <name>` rewrites the asset under
   `res/editor/texture_graph/library/` and its companion descriptors.
4. A new library entry: `--descriptor <name>` or `--group <name>`, by its
   type; a new include chunk: `--includes <name>`. A newer version of a
   node erhe has goes into `REPLACEMENTS` and replaces the node under its
   name.
5. Build, then `texture_graph_node_verify.py --only-stem <stem> --sheet`
   (`--only-nodes` for groups) until every check passes. Material Maker's
   `material_maker/doc/images/` are node screenshots, not default renders,
   so the `--diff` list is what a reviewer reads; `--record` once the sheet
   looks right, then a run without it. Before committing, the check over all
   nodes on every backend tree.
6. Move the pinned commit in "Porting a Material Maker node" and update the
   coverage tables.

Some of erhe's own edits make a shader cheaper with the same result; an
upstream change of these functions is carried in by hand:

- `voronoise_noise_2d` and `old_voronoise_noise_2d` visit 4 x 4 cells in place
  of 5 x 5 at offset 0, where the points of the other cells are out of reach
  (bit-identical).
- The emboss loops of `smooth_curvature` and `emboss2` use the offset vector
  in place of `cos(atan())` of it, and `hbao` compares sines in place of angles
  (equal up to rounding: a few steps of 255 at most).

The importer's type map, `src/editor/texture_graph/material_maker_type_map.cpp`,
is generated from `REPLACEMENTS` and `INNER_TYPES` in `mmg_convert.py`:
`--type-map` writes it and `--type-map --check` exits 1 when the committed
file differs; neither needs a Material Maker checkout. A commit that changes
either table runs `--type-map` in the same commit.
### SDF render node

`sdf_render` (`Texture_sdf_render_node`, palette "SDF") renders a 3D SDF
function that a Graph Mesh publishes (`doc/editor/geometry_nodes.md` "SDF
function output"). It has no input; its outputs are height (`f`), normal
(`rgb`) and color index (`f`); its parameters are `graph_mesh`, `output`,
`flip_v` (on for palette nodes, off for imports) and `color_index_0` -
`color_index_7` (default `i`).

- It emits the published function with the suffix `_$name` into a
  descriptor of its own: the library functions as includes,
  `function_source` as `node_global`, and Material Maker's `raymarching.mmg`
  march and normal as instance functions. The slots are the uniform
  `params.sdf_slots_$name`, so a slot edit recomposes with no compile and a
  topology edit builds a new program. The composer substitutes `$name`
  (`doc/erhe/texgen.md`), so equal graphs compose equal text.
- It resolves the Graph Mesh by name in its scene's library when it
  evaluates, and `Graph_mesh_sdf_function_message` marks it dirty. A Graph
  Mesh that enters a host (also by undo) or is renamed re-announces its
  published names. The node holds the Graph Mesh by `weak_ptr`: a Graph
  Mesh whose material samples this Graph Texture closes no ownership loop.
  On `items_removed` and on leaving the graph the node drops the Graph Mesh
  and keeps the name.
- Failed states: an unsupported node, over 256 slots, a grid function.
- MCP: `get_texture_graph` reports `sdf_render {state, error,
  graph_mesh_resolved, source_hash, slot_count}` per node and
  `program_count`.

### Embedded descriptors

A Graph Texture owns node descriptors built from Material Maker inline
shader nodes (`embedded_descriptor.{hpp,cpp}`, `make_embedded_descriptor()`,
the C++ counterpart of `mmg_convert.py --descriptor` for one node). The
factory resolves a type name in the graph's own table before the registered
types, and a node holds its descriptor (`shared_ptr`), so a node kept by the
undo stack stays valid after the table changes.

- The graph JSON lists the descriptors the live nodes use under
  `descriptors` (`{name, shader_model, parameters}`); USD carries the same
  text as `erhe:graph:descriptors`. A refused entry fails the graph load.
- Refused: an unknown include, an io type outside `f`, `rgb`, `rgba`,
  `sdf2d`, `fill`, a field of `UNSUPPORTED_MODEL_FIELDS`, an unknown
  parameter type, an enum with no values, no output, over 64 KiB of GLSL
  (measured on the expansion at the largest arity), over 20000 entries, an
  input or parameter name that is no identifier (`[A-Za-z_][A-Za-z0-9_]*`)
  or that another input or parameter holds, a parameter named `arity` (the
  node saves its arity under that key).
- A GLSL keyword or reserved word that Godot takes as an identifier
  (`input`, `output`, `sample`, `filter`, `this`, ...;
  `c_glsl_reserved_words`) is renamed `mm_<word>` in the GLSL texts, token
  by token, `$name` and `$(name)` placeholders excepted; the saved source
  keeps Material Maker's text. A model where `mm_<word>` is taken already is
  refused.
- Godot renames user identifiers, GLSL does not; two more renames follow,
  each refused when the new name is taken. A variable or parameter named
  after a built-in function (`round`, `floor`, ...;
  `c_glsl_builtin_functions`) that the model also calls becomes
  `mm_<name>` at every use that is no call. A function the `global` defines
  becomes `<descriptor name>_<function>` (non-identifier characters as `_`,
  `mm_` first when the name starts with a digit) in every text of the
  model, so an old inline copy of a library function
  (`adjust_levels` of an older `tones`) does not collide with another text;
  built-in functions and the functions of the model's includes keep their
  names. A call name built from an enum placeholder (`uvmirror_$direction`)
  is renamed when the global defines the name each value expands to; when
  the values expand to functions of both the global and an include
  (`blend_$blend_type` of a Blend with a formula), the call becomes the
  bare placeholder and each value the whole function name, renamed or not,
  and the model is refused when the placeholder has another use. A call
  name built from another placeholder is renamed when it starts the name
  of a function of the global.
- Material Maker's `$seed` was an int (`uniform int seed_<node>`) from
  2020-03 until 2021-09, and a float since; a model of that time passes
  `$seed` to an `int` parameter of a function of its global (an inline
  `voronoi` of `00055_stone_brick_wall.ptex`). Such a model takes each
  `$seed` and `$(seed)` as `int($seed)`; erhe's seed of a node imported
  without one is the integer Material Maker derives from its position.
- A model that uses Godot's constants `PI`, `TAU` or `E` without declaring
  them gets an include chunk per constant (`mm_godot_<name>`), so a
  composition defines each once.
- The renames read code only: the identifier scan skips `//` and `/* */`
  comments, the function-definition scan reads the text with its comments
  blanked, and a control-flow word (`if`, `for`, `return`, ...) is never a
  function name.
- The clipboard carries the descriptors of the copied nodes; a paste with a
  different descriptor under a name a live node of the target uses is
  refused. The paste rebuilds the target's table from its live nodes, so an
  entry whose nodes are all deleted blocks nothing; a node made by type
  name resolves a live node's descriptor before the table's.
- MCP: `texture_graph_clipboard {action: copy|paste, node_ids, position}`;
  `get_graph_textures` lists `embedded_descriptors`.
- An embedded node has no registered properties, so Node Properties draws
  its parameters through the unregistered-parameters path and they take no
  expression ("Parameter expressions").
- A generic inline shader keeps its template ("Ports that grow");
  `descriptor` is its arity 1 expansion.

### Embedded groups

A Graph Texture owns group assets as it owns embedded descriptors
(`graph_editor/embedded_group.{hpp,cpp}`, `Embedded_group_table`). An
entry is a name and an asset in the format of "Groups"; its group nodes
have the name as their type, as a library group's nodes have the library
name.

The table, its nesting guard and its limits are independent of the graph
kind. What they need to know of the texture graph they ask an
`Embedded_group_lookup`, which `Embedded_descriptor_table` implements: the
graph kind named in refusals, the prefix of the entry names, the graph's
descriptor of a name and the names of an asset's own descriptors.
`texture_graph/texture_embedded_group.{hpp,cpp}` holds the texture side:
`read_embedded_tables()`, the `mm_group_` name of an asset and the texture
graph's limits.

- The graph JSON lists the entries the live nodes use, and the entries
  those nest, under `groups` (`{name, asset}`); USD carries the same text
  as `erhe:graph:groups`. The factory resolves a type name in the
  descriptor table, then in the group table, then in the registered types.
- A group node of an entry holds the entry (`shared_ptr`) and loads its
  asset through `load_asset()` under the key `embedded:<name>`. It saves
  `interface` and its parameter values and no `path`; a load whose asset
  has other pins than the saved `interface` keeps the saved pins, as a
  library group does. Every instance of one entry shares the entry's asset.
- An asset carries no `groups` of its own: the types its nodes name resolve
  in the graph's table, at every nesting level, and its nodes may also be
  of the graph's descriptors (its own `descriptors` win). The graph writes
  the descriptors its groups' nodes use with its own.
- `make_embedded_group_name()` names an asset `mm_group_<hash>`, the first
  16 hex digits of the XXH3-128 of its JSON text, so identical assets
  share one entry.
- Refused, failing the graph load: a name that is no identifier
  (`[A-Za-z_][A-Za-z0-9_]*`, at most 256 bytes) or that a descriptor of the
  graph holds, one name with two assets, an asset that is no version 1
  graph with a `nodes` array or that holds `groups`, an entry that contains
  itself directly or through other entries, nesting deeper than
  `texture_group_max_depth` (8, checked before descending), over 20000
  entries, a graph whose nodes and their groups' nodes at every nesting
  level exceed `texture_graph_max_instantiated_nodes` (200000; counted
  from the table by `count_instantiated_nodes()` before any subgraph is
  built, also for a paste). An asset that is
  well formed but fails to load leaves its nodes failed, as in "Groups".
  A USD node graph whose descriptor or group table is refused becomes no
  asset, as the JSON load fails.
- Writing the graph JSON, USD or the clipboard refuses two different
  entries under one name (the save logs the graph and leaves it out; the
  group asset document's `Save` reports it).
- The nesting guard key of an embedded asset names its table's entry as
  well as its name, so an equal name in another table (a path group's
  file) is no false "contains itself".
- The clipboard carries the entries of the copied group nodes and the
  descriptors those use; a paste with a different asset under a name a live
  node of the target uses, or with an entry named as a descriptor of the
  target, is refused.
- MCP: `get_graph_textures` lists `embedded_groups`; the node listing's
  `group.asset` is `embedded:<name>`.

**Editing an embedded group.** `Open Group Asset` on an embedded group node
opens its entry in the Texture Graph window as a `Texture_group_document`
whose `owner` (a `weak_ptr`) is the Graph Texture holding the entry and
whose `embedded` is the entry (`open_embedded_texture_group_document()`).
The asset reads with its nesting guard key on the stack and its nodes
resolve in the entries the group names; `share_owner_tables()` then gives
the document's graph the owner's descriptors and the owner's other entries,
so the palette and a paste resolve them as in the owner. A group node inside
the open asset opens as an entry of the same owner; an embedded group of an
open group asset file is edited with that file.

- `Save` (the toolbar, or `texture_graph_group_asset` `save` with no
  path) writes the asset back into the owner's table
  (`save_embedded_group_asset()`). The written asset holds no `groups`, and
  of its `descriptors` only those the owner's table does not hold equal.
  The edited asset becomes a new entry named by its content
  (`make_embedded_group_entry()`, `mm_group_<hash>`), validated as a graph
  load validates entries; an unchanged asset is the held entry and the save
  does nothing.
- The entry name stays a content hash: `replace_embedded_group()` replaces
  the old entry in the table by the new one, and every entry that nests
  it, directly or through others, takes the new name in its asset and is
  renamed by its own new hash. A later import of the same `.ptex` names
  the original asset and so never collides with the edited entry; the old
  entries stay unchanged for the nodes, undo records and clipboard copies
  that hold them, under their old names, so a graph never holds two
  different entries under one name. A save that would exceed
  `texture_graph_max_instantiated_nodes` is refused.
- Each group node of the owner whose entry was replaced takes the
  replacement (`Texture_group_node::replace_embedded_group()`): its type
  becomes the new name and its asset reloads as after a file save, keeping
  its own parameter values; a refused reload leaves the node with its
  previous entry. Only the owner's nodes reload, since an entry name is
  unique within one graph's table; another Graph Texture holding an equal
  entry keeps it. "Last save" and the tool's `reloads` list the nodes.
- The save is not an undo step of the owning graph, as a file save is
  not: the document's own edits are undoable, and saving the asset again
  after undoing them restores the instances. Undo records keep resolving,
  since the nodes are updated in place and the replaced entries stay
  valid; so an undo that brings back a node deleted before the save brings
  it back with the old asset.
- A save whose opened entry is no longer in the owner's table is refused
  with a message to reopen the asset: another document's save replaced it
  (one of the same entry, or of an entry it nests), or a rebuild of the
  table dropped it as unused. Its instances, if any, hold the newer
  entry, so the save would reload none.
- A paste or Ungroup inside the document rebuilds its graph's tables from
  its live nodes and then takes the owner's entries again
  (`share_owner_tables()`), so the palette keeps offering them.
- `Save As...` (`save_as`) writes the asset as a group file, with the
  entries and descriptors it uses as its own `groups` and `descriptors`; the
  document is that file's from then on.
- The document closes when its owner's scene closes and when the owner is
  removed from its content library: `Editor`'s close-scene and
  items-removed handlers call `close_group_asset()` for a window whose
  `get_group_document_owner()` is affected, so the document never writes
  into a closed scene's table.

### Ports that grow

A generic node of Material Maker (a `.mmg` whose port or parameter name ends
in `#`) repeats a set of ports and parameters per index up to its
`generic_size`. erhe keeps the template once and gives each node an arity.

- Template: the registered descriptor holds the `#` names and the `#for`
  ... `#end` blocks as `mmg_convert.py --descriptor` writes them;
  `erhe::texgen::expand_generic()` makes the descriptor of an arity
  (`doc/erhe/texgen.md` "Ports that grow"). The generic types are `blend`,
  `color_pick`, `normal_blend2`, `sdboolean_v`, `sdsmoothboolean_v`,
  `sdtranslate`, `sdrotate`, `sdscale`, `sdscalexy`, `mwf_mix` and
  `mwf_mix_maps`; a new node has arity 1, whose descriptor is the one these
  types had before.
- Bound: an arity is 1 to `max_generic_arity` (16), lowered per type to the
  largest arity whose pins fit `erhe::graph::max_pin_count` (32 per side):
  `blend` and `normal_blend2` 15, `mwf_mix` 6, the others 16 (`texture_node_max_arity()`). The
  largest `generic_size` in Material Maker's examples is 4 and in the 200
  stored site materials 9 (an inline shader; `blend2` and `sdboolean_v`
  reach 8).
- Expansion: the registry expands each generic type at every arity at
  startup (`get_texture_node_generic_info()`), and registers the properties
  of each arity as an owner type of its own; `get_texture_node_descriptor()`
  and the palette give arity 1. A node of an embedded descriptor expands its
  `Embedded_descriptor::generic_template` when its arity changes; the
  embedded names are checked at arity 1 and 16.
- Node state: `Texture_descriptor_node` holds the arity and the descriptor
  of it. `set_arity()` rebuilds the pins and parameters; a parameter both
  arities have keeps its value and its expression, a new one takes the
  template's default ("Parameter expressions").
- Undo: `Texture_graph_arity_operation` (`set_node_arity()` of the window)
  removes the node's links, sets the arity, and connects again each link
  whose pin the new arity keeps, at its new slot
  (`Generic_range::map_slot()`); undo restores the arity, the parameter
  values and every link.
- Serialization: the node's parameters hold `arity` when it is not 1; a
  graph load, a paste and a USD load apply it before the links. An `arity`
  in `texture_graph_set_parameter` other than the node's is refused.
- UI and MCP: Node Properties shows an "Arity" row for a generic node, run
  out of the ImGui iteration; `texture_graph_set_arity {node_id, arity}`;
  `get_texture_graph` reports `arity` and `max_arity` per generic node and
  `texture_graph_list_node_types` `max_arity` per generic type.

### Parameter expressions

A parameter of a texture graph node can be driven by an expression of
`erhe::property` (`doc/erhe/property.md` "Expression": a tinyexpr formula
with `{[object/]property}` references). The float, color, enum, bool and
size parameters and the seed of a registered node type are dependency
properties bridged onto the node's `Parameter_value`
(`texture_graph_properties.cpp`), so `set_expression` on one writes each
evaluated value into the node through the bridge, which marks the node
dirty when the value changed (`mark_dirty_by_property_write()`); a change
of a value it references re-evaluates it through the property system's
dependent lists, at the change, so one edit of `{seed}` evaluates each
expression reading it once. Material Maker's
formulas drive floats; the other kinds take expressions as any property
does (a color one formula or four, an enum result within its table). The
parameters of an embedded descriptor, and gradient, curve and point-list
parameters, are no properties and take none.

References (`texture_graph_expressions.{hpp,cpp}`):

| Text | Names |
|---|---|
| `{<parameter>}` | a parameter of the node itself |
| `{seed}` | the node's seed (a seeded type) |
| `{../<name>}` | the exposed parameter `<name>` of the group node whose subgraph holds the node |

`Texture_graph_node::resolve_expression_object("..")` is the enclosing
group (`set_enclosing_group()`), and
`Texture_group_node::resolve_expression_source(<name>)` hands out a
`Texture_group_parameter_source`, one per exposed parameter, whose
computed float `value` the group sets at each value change
(`set_parameter_value()`), which re-evaluates the expressions reading it.
A number reads as itself, a bool as 0 or 1 and a configuration as its
index; a parameter whose value is no number (a color) is no source. A
group asset edited on its own has no enclosing group, so its `{../...}`
references stay unresolved until it is saved and its instances reload.

- Loading. The sources are rebuilt with the subgraph (a load, a reload
  after `Save`, a file reload). An inner node reads its expressions with
  the asset, before the group takes the subgraph, so a group reference is
  unresolved then and the parameter holds its saved value;
  `commit_asset()` sets the enclosing group, the sources and their values,
  then calls `resolve_expressions()` on every inner node and logs each
  inner expression whose error remains. Releasing the sources leaves the
  references that read them unresolved; nothing dangles.
- Linked parameters. A linked parameter or a configuration does not write
  a target that an expression drives (`has_parameter_expression()`): the
  expression wins.
- Storage. The node's parameters JSON holds `expressions`
  (`{parameter: text}`) next to the values, which hold the last evaluated
  values; graph JSON, group assets, USD (the `expressions` attribute holds
  the object's JSON text, as any nested parameter), the clipboard and the
  parameter undo operation carry it. `read_parameters()` writes the values,
  then installs each named text (evaluating over the value); a value
  given without an expression for its parameter, or an expression of null
  or empty text, leaves the parameter undriven with its value. An embedded
  descriptor refuses a parameter named `expressions`, and a linked
  parameter refuses it as a target.
- Errors. A syntax error, a parameter without a property or a text that
  references its own target is refused by `refuse_parameters()` and
  nothing changes; at a graph load `set_expression` logs it and the
  parameter keeps its value. An unresolved reference or a failed
  evaluation keeps the expression and the last value; the Node Properties
  row and the MCP node listing show the error, and the log names it once
  per load.
- Editing. Node Properties edits the expression in the parameter's row as
  for any property, one `Property_set_operation`; the canvas widget of a
  driven parameter is disabled and its tooltip shows the expression and
  its error.
- Ungroup. The copies keep their expressions, with each `{../<name>}`
  replaced by the group's value of `<name>` in parentheses
  (`2 * {../scaleX}` becomes `2 * (0.2)`,
  `bake_enclosing_group_references()`); an expression that references a
  parameter without a number is dropped and the parameter keeps its value.
- Arity. Each arity is an owner type of its own, so `set_arity()` clears
  the node's expressions, rebuilds the parameters and installs the
  expressions again by parameter name; one of a parameter the new arity
  lacks stays in `Texture_graph_arity_operation`'s saved parameters, so
  undo restores it.
- MCP. `texture_graph_set_expression {node_id, parameter, expression}`
  (null or empty clears; one undo step) on a node of the current graph;
  the node listing reports `expressions` (`{parameter: {expression,
  value, error}}`) and a group's entry `inner_expressions`.

### Graph time

`$time` reads the `time` of the Graph Texture (`Graph_texture::time_property`,
a float property, default 0). Every composition passes it to the composer
(`texture_graph_compose_options(dag)`, the dag's `time` taken from
`Texture_graph_node::get_graph_time()`), which declares the uniform
`elapsed_time` in the `params` block of a program that reads `$time` and
holds the value there, so a change of `time` uploads a new value and builds
no program. A group's inner nodes read the time of the outermost Graph
Texture, through their enclosing groups.

- Change. A write of `time` (an effective change only) marks the nodes
  whose last render composed a program reading `$time`
  (`Shader_code::reads_time()`, noted by `render_dag()`, the material
  output and the iteration loop; `Texture_graph_node::reads_time()`) dirty,
  in the groups' subgraphs too; an iteration zone whose init read `$time`
  notes it at every render of a run that spans frames, since only the
  run's first render composes the init; the nodes downstream follow through the
  evaluation. A graph whose programs do not read `$time` renders nothing
  on the change.
- Saving. The graph JSON holds `time` when it is not 0
  (`write_graph_time_json()`); USD writes it as the float `erhe:graph:time`
  on the `NodeGraph` prim (`doc/erhe/usd_node_graphs.md`).
- Editing. The Texture Graph window's Time row writes the value at each
  drag step and records one `Property_set_operation` when the drag ends;
  the Properties window lists the row for a selected Graph Texture.
- MCP. `get_graph_textures` reports `time`; `set_item_property` with
  `property` `time` on the Graph Texture's id sets it as one undo step.
  `get_texture_graph` reports each output node's `bake_serial`, which grows
  at each render of its bakes.

### Material Maker import

`import_material_maker_graph()` (`material_maker_import.{hpp,cpp}`) turns a
`.ptex` into the version 1 graph JSON plus a report; it reads no editor
state, and library groups arrive through
`Material_maker_import_options::find_library_group`. The plan is
`doc/plans/material_maker_import.md`.

- A node maps through its type map row, else by identity onto the
  descriptor or library group of the same name, unless that erhe type is
  ported from a `.mmg` of another name (the type map's ported list): such
  a node is left out as `unported`. Parameters convert by the erhe
  parameter's kind; a `"$name"` value takes the remote's value. A float or
  size is kept as Material Maker stored it, also outside erhe's slider
  range. A value the importer cannot take (a formula it does not
  translate, an enum index with no counterpart, a value of the wrong form
  or not finite) keeps erhe's default and is listed as an approximate entry
  naming the parameter; a key that is no parameter of the erhe type gets a
  note. Formulas: "Parameter formulas" below.
- The import window's `Groups` combo (Keep, default; Flatten) and the MCP argument `groups` (`keep` default, `flatten`; another value is refused) of `texture_graph_import_material_maker` set `Material_maker_import_options::groups`.
- A `fill` link to or from an `f`, `rgb` or `rgba` pin gets `fill_to_rgba`
  or `rgba_to_fill`. Material Maker's buffer becomes erhe's buffer: the
  input pin follows the producer's type and the output is `rgba`. A
  reroute that carries `fill` or `sdf2d` becomes a direct link.
- `Material_maker_import_options::groups` decides what an inline graph
  becomes: `keep` (the default) or `flatten`
  (`doc/plans/material_maker_import_groups.md`).
- `flatten_material_maker_graph()` flattens inline graphs into one level:
  inner nodes are named by their group path (`G/H/node`), and links
  through `gen_inputs`, `gen_outputs` and portal pairs (matched by `link`
  within one graph) become direct links. An unlinked group input or portal
  leaves the consumer's input unlinked. Flatten mode flattens every inline
  graph; keep mode the ones it does not keep. A `linked_control` writes its
  value to its linked widgets at every level (`gen_remote.gd`
  `set_parameter()`), the graph's parameter for a widget of
  `gen_parameters`, so flatten and keep agree; the kept graph being
  converted takes them through its group parameters instead.
- Keep mode makes each kept inline graph an embedded group ("Embedded
  groups") and one group node of it, innermost graphs first. The asset
  holds the inner nodes, converted as in the root, one `group_input` per
  `gen_inputs` port and one `group_output` per `gen_outputs` port (the
  port's name, `order` the port index), the graph's `label`
  (`Graph` when absent) and the widgets of its `gen_parameters` remote as
  `parameters`. A pin takes the type of the value that crosses it, as
  Material Maker converts nothing at a port: a `group_output` its inner
  producer's, a `group_input` the type the instance links in (an unlinked
  input the declared type), so a kept graph converts again for each set
  of input types its instances link, and only the assets the graph uses
  are written. A widget's value is the graph's parameter, else the
  remote's, else the widget's `default` (`gen_remote.gd`). Other remotes
  of a graph are internal: their `linked_control` and `config_control`
  values are written to their targets in the asset, their named
  parameters resolve `"$<name>"` as when flattened, and none is exposed.
  A
  `named_parameter` is a linked parameter of `kind: float` with the
  widget's `default` and its `min` / `max` widened to take the default and
  the instance's value, targeting the inner parameters whose value is
  `"$<name>"` (a named parameter with no target is kept); a
  `linked_control` targets its `linked_widgets`; a `config_control` is a
  configuration (labels in key order, `default` the remote's index, else
  0). A `switch`'s `source` and a buffer's or iteration zone's `size`,
  `f32`, `filter`, `mipmap` (and `iterations`, `shrink`) take
  configuration values converted as the importer converts them (`size`
  to pixels, `f32` to a format); as linked targets `size` takes the map
  `pow2` and `f32` the map `f32_format`, after the targets without a map,
  and a parameter whose targets all carry one states `kind` (`size` with
  `min` 7 and `max` 11, or `bool`) with the remote's value as `default`;
  `filter` is no linked target. A widget named `seed` is reported as an
  approximate entry: the group node's seed is no parameter. A target holds the
  default, so instances of one graph share an asset; the group node holds
  the instance's values. A `"$<name>"` read through a type map value map is
  no target and keeps the instance's value, with a note. An inner group
  node whose value is `"$<name>"` of the enclosing graph is a target, so
  nesting links level by level. Inline shaders of a kept graph go into the
  root's `descriptors`; library groups stay library group nodes. The
  group's effective seed is added to the inner unlocked seeds, as when
  flattened; the group node has no seed.
- A graph is flattened instead, with a note naming it and the reason, when
  it holds (at any depth) a node of the geometry graph or a material node,
  when a node of it is upstream of a node of the geometry graph (a
  revolution's or extrusion's profile),
  when a portal of its own pairs with a portal outside it, when a port has
  a type a group pin lacks or a port list exceeds 32, when its widgets
  repeat a name or use `path`, `interface` or `arity`, or when its kept
  groups would nest deeper than `texture_group_max_depth`, counting the
  nesting the library groups among its nodes add at load. A link into a
  `gen_outputs` port beyond its first is ignored, as when flattened.
- A group node of an embedded group shows its asset's `label` as its
  title.
- Parameter formulas (`doc/plans/material_maker_import_groups.md` G9,
  `material_maker_expression.{hpp,cpp}`). A float parameter holding text
  Material Maker does not read as a number is a formula, GLSL in Material
  Maker (`gen_shader.gd` `process_parameters()`):
  - Without `$uv` or `$time` it becomes a parameter expression of the node
    ("Parameter expressions"), constants included (`"1.0/16.0"` stays
    `1.0 / 16.0`); the node's parameters JSON holds the expression and its
    value at import. `$<name>` reads the node's own float parameter as
    `{<name>}` (its erhe name after a type map rename), `$seed` the node's
    seed as `{seed}` (its value for a type without one), and a named value
    of the enclosing graph as `{../<name>}` when it is a named parameter of
    the kept graph being converted, else as its number (a flattened graph,
    the root), following a `"$<name>"` value up one level per step.
  - `$rnd(a, b)` and `$rndi(a, b)` are rewritten as `replace_rnd()` and
    `replace_rndi()` do (`material_maker_replace_rnd()`: the offset of the
    first position of a call text for every identical call, `rnd_offset`
    17 per float parameter of the model, `replace_rndi()`'s offset outside
    `sin()`) and become `rnd(a, b, {seed} + <offset>)` / `rndi(...)` with
    the offset written as the double of its float value, so the value is
    Material Maker's bit for bit (`doc/erhe/property.md` "Expression"); a
    negative `replace_rndi()` offset (`$seed+-<number>`) is taken exactly
    too. A known difference: a node mapped through a type map row counts
    its float parameters in the erhe descriptor's order, so where that
    order differs from the Material Maker model's, `rnd_offset` and with
    it the value differ from Material Maker's.
  - Functions map onto erhe's: `fract` -> `frac`, `mix` / `lerp` ->
    `lerp`, `radians` / `deg_to_rad` -> `rad`, `degrees` / `rad_to_deg` ->
    `deg`, `log` -> `ln`, `atan(y, x)` -> `atan2`, `mod` / `fposmod` ->
    `x - y * floor(x / y)`, `fmod` -> `%`, `log2`, `exp2`, `inversesqrt`,
    `trunc`, `int` and `float` as formulas of erhe's, and `abs acos asin
    atan atan2 ceil cos cosh exp floor pow sin sinh sqrt tan tanh min max
    clamp step smoothstep sign round` as they are; `PI` -> `pi`, `TAU` ->
    `2 * pi`. Comparisons, `&&`, `||`, `!` and `?:` become `lt le gt ge eq
    ne and or not select`. A subexpression of integer literals under `+ -
    * / %` and unary `-` or `+` is an int in GLSL: its division is written
    as the int quotient, truncated toward zero (`-1/2` is 0, `2*3/4` and
    `(1+1)/2` are 1).
  - A formula with `$uv` or `$time` varies per pixel or per frame and
    stays GLSL: the node becomes an embedded descriptor `mm_expr_<hash>`
    of its model (`make_shader_model_json()` of a registered descriptor)
    with every use of the parameter replaced by `(<formula>)`, its other
    formulas too, `$rnd` rewritten as above and `$uv`, `$time` and `$seed`
    left to the composer (`$time` reads the Graph Texture's `time`, "Graph
    time"). A `$<name>`
    of an enclosing graph becomes a float
    parameter `<name>` of the descriptor, a target of the kept group's
    linked parameter or holding the value. An inline shader takes every
    formula into its GLSL this way, since an embedded descriptor's
    parameters take no expression. Formulas reading each other substitute
    until none is left; a text growing past
    `embedded_descriptor_max_glsl_bytes` on the way is refused and its
    formulas are reported as not translated.
  - A formula on a kept group node's parameter takes its value when it
    reads only numbers; a formula on a parameter of a library group, of a
    value-mapped parameter, of an `erhe::sdf` node, of a group
    configuration value, one with an unmapped function, a member or
    swizzle, or a `$<name>` naming nothing is not translated: the
    approximate entry names the node and the parameter and carries the
    formula as `expression`. A formula on a parameter of another kind
    converts as any value does.
- A node's seed is its own plus its enclosing graphs', root included, up to
  a `seed_locked` one (`gen_base.gd` `get_seed()`). A `"$name"` parameter
  takes the value of the enclosing graph's named parameter, following a
  value that is itself `"$name"` up one level per step.
- A node's `generic_size` is the arity of its erhe node ("Ports that
  grow"), for descriptors and embedded descriptors, written as the `arity`
  parameter above 1; Material Maker's port index is the erhe pin slot of
  the expansion. A size above the type's largest arity is left out with
  reason `generic_arity`, a size above 1 on a type without generic ports
  as `unported`, and a size that is not an integer of at least 1 as
  `malformed`.
- `switch` becomes one erhe switch per output, typed by its producers, all
  sharing one `source`. `iterate_buffer` becomes an iteration zone
  (`iterate_begin` / `iterate_end`). A formula as its `iterations` takes
  its value at import, as `gen_base.gd` `calculate_float_parameter()`
  reads it once: the enclosing graphs' named values substituted, then
  evaluated; one reading anything else (`$rnd`, `$seed`, a kept group's
  parameter) is not translated and the zone runs 5.
- `texture_graph_import_material_maker {path, scene_name, name,
  attribution}` (MCP) and the Texture Graph window's "Import Material Maker
  Graph..." toolbar button import a `.ptex` into a new Graph Texture as one
  undo entry (`import_material_maker_file()`); nodes keep the Material Maker
  positions, and the report is logged, returned and shown in the Material
  Maker Import window. A graph's `attribution` {name, author, license, url}
  is saved in its graph JSON, shown in the window, and written as
  `<base>_attribution.txt` by `texture_graph_export_material`.
  The window and the Asset Browser's `.ptex` row verbs ("Import as
  Material", "Import as Graph Texture") reach the import by queueing
  `Material_maker_import_message {path, scene_root, material, assign_mesh,
  assign_primitive}` on `App_message_bus` (an empty scene is the active
  scene); `Material_maker_import_window` is its one subscriber, imports in
  the bus pump with the name and attribution of the file's manifest record
  (`find_material_maker_manifest_record()`), and shows itself after every
  import: a refusal as "Not imported: <reason>", else the Graph Texture,
  the Material, the assignment and the report, drawn with
  `erhe::imgui::recorded_text()`. The log holds the same summary under
  `log_graph_editor`.
  `material` (`none`, the default, or `create`) with `create` adds a
  Material named as the Graph Texture (numbered when taken) to the same
  undo entry, inserted before the Graph Texture, and names it in the first
  material node's `material` parameter with `assign` on; a graph without a
  material node creates none and the report notes it. The reply carries
  `material {name, id}` or null. `assign_to` {node, primitive} (a mesh
  node by name or id; a primitive index or `"all"`) with a created Material
  appends the assignment of the Material to the mesh primitives to the same
  undo entry, so undo restores the former material; the reply's `assigned`
  says whether it ran. Without a created Material the target is ignored
  and the report notes it; an unknown node or an out-of-range primitive is
  refused with nothing imported.
  A `.ptex` row of the Asset Browser dropped on a viewport imports into
  that viewport's scene with a Material, assigned to the primitive under
  the pointer at the drop (unassigned over no mesh); dropped on any row of
  a scene's hierarchy window it imports into that scene with a Material
  and no assignment. Both queue `Material_maker_import_message`; the
  import runs in the message bus pump.
- An inline shader node imports as an embedded descriptor ("Embedded
  descriptors") named `mm_inline_<hash>`, the first 16 hex digits of the
  XXH3-128 hash of its source (`shader_model` and `parameters`); identical
  models share one name in every graph, so a paste between imported graphs
  merges. A refused model is left out with reason
  `inline_shader` and the refusal as detail; inline material nodes stay
  left out. A file with over 20000 nodes (inline graphs included), over
  16 MiB, or JSON nested over 256 levels deep is refused. A
  channel whose program includes an inline node that fails to compile
  fails to export; channels without that node render.
- 3D SDF nodes import into a Graph Mesh named `<name> SDF`, added with the
  Graph Texture in one undo entry (not placed in the scene). The type map's
  geometry rows (`GEOMETRY_TYPES` in `mmg_convert.py`) map `sdf3d_*` onto
  `erhe::sdf` with the `.mmg` defaults and the deviations of the plan's S13
  (boolean operand swap, revolution / extrusion axis, capsule radii, hash
  rows approximate). `raymarching` becomes an `sdf_render` in the texture
  graph (`flip_v` off) and an `sdf_function_output` of the same name in the
  Graph Mesh. An `sdcircle`, `sdbox` or `sdngon` profile of a revolution or
  extrusion is copied as `sdf2d_*`; another profile leaves the node out with
  reason `profile`. Color values become ids: 0 stays 0, the first seven
  other distinct values take 1 - 7 in ascending order, a further value
  shares the nearest id and is reported, and `sdf_render`'s
  `color_index_<id>` returns the original value. A geometry value outside
  erhe's range is clamped and reported. `tex3d_*` nodes and inline shaders
  with a 3D pin are left out with reason `3d`.
- The report's `node_count` and `link_count` count the root graph;
  `group_count` counts the kept inline graphs and `group_asset_count` the
  distinct assets.
- The report lists left-out nodes (with the inputs they fed; a node whose
  name an earlier node or inline graph has is left out as `malformed`),
  left-out links (cycle, duplicate input, dangling end, incompatible
  pins; a repeat of a link, same ends and ports, is dropped without an
  entry), the
  approximate entries (type map rows used, parameter values not taken),
  and notes. The import is complete when no node, link or parameter value
  is left out. The editor log gets a summary line and the first 20
  entries.

### Parity export

`scripts/material_maker_parity.py` compares erhe's output with Material
Maker's, node by node, for one `.ptex`:

- The importer records on each node of the root graph the Material Maker
  node it renders (`Graph_node_source`: the flattened node path, its type,
  and the Material Maker output port of each output slot, -1 for none).
  The graph JSON stores it as the node entry's `source`;
  `get_texture_graph` reports it and the node context menu's "Copy Path"
  appends it. A group asset records none, so equal groups stay one shared
  asset. A USD scene file does not carry it.
- The script imports the file into a running editor with groups flattened,
  so every Material Maker node is a root node, and renders each recorded
  output slot with `texture_graph_export_png` into `<out>/erhe`, with a
  `manifest.json`. Its `glsl_path` writes beside each image the fragment
  shader as compiled, preceded by its uniform values in decimal and
  hexfloat (`<key>.<port>.glsl`); the report links it and Material
  Maker's shader of the same name.
- Material Maker writes the same layout with
  `material_maker --export-nodes <file.ptex> -o <dir> --size <n>` (the
  Material Maker fork): `<node path with / as __>.<port>.png` and a
  `manifest.json` whose `outputs` entries hold `node`, `type`, `port`,
  `value_type`, `file`, `seed` (the seed the shader reads) and
  `parameters` (after expressions). The script takes that directory
  (`--mm-dir`) or runs the command (`--mm-command`).
- Pairs match by node path and port. A pair matches when at most
  `--max-over` (1%) of its texels differ by more than `--tolerance` (0.03);
  the report also gives the mean and maximum difference, the mean on a
  64 x 64 downsample, and the mean against the vertically flipped image (an
  orientation mistake). A mismatch none of whose upstream nodes mismatch
  is a root mismatch; the others are inherited from it.
- `<out>/report.html` lists the roots first, each with the Material Maker
  image, the erhe image, the difference (x4), the two seeds and the
  parameters whose values differ.

---

## Verification Strategy

- **Unit tests**: `erhe_graph_tests` (the shared graph core),
  `erhe_texgen_tests` (pure string logic: every substitution rule, conversion
  insertion, global dedup, inline vs function input forms, unconnected-input
  defaults, and golden composed sources) and the composed-shader GPU tests in
  `erhe_graphics_tests` (headless Vulkan: compile, render 8x8, assert pixels,
  including a parameter-UBO case that proves a value edit needs no recompile).
  Run via ctest or the executable directly from a `build_tests*` tree, per the
  `doc/testing.md`.
- **Headless end-to-end**: `scripts/texture_graph_smoke_test.py --editor <path>`
  launches its own headless editor (`doc/testing.md` "Verify scripts"; `--port <n>`
  drives an editor someone else launched instead) and runs over the in-editor
  MCP server, including `texture_graph_export_png` pixel assertions and
  `capture_screenshot` visual checks. Its "all node types" checks compare with
  `texture_graph_list_node_types`; `NODE_SPECS` holds the pins and default
  parameters of the nodes it listed before the descriptor nodes and gains no row.
- **Per-node checks**: `scripts/texture_graph_node_verify.py --editor <path>`
  launches its own headless editor (`doc/testing.md` "Verify scripts"), lists
  the node types with the MCP tool `texture_graph_list_node_types`, fails
  when its `self_check_failures` is not empty or a library group is not
  `loaded`, and checks every descriptor node and library group (whose
  reference entries live under the asset's `stem`), or those of
  `--only-stem <stem>[,...]` / `--only-nodes <type>[,...]`:
  0. each standard source variant in use spans the value range (minimum at
     most 0.1, maximum at least 0.9, standard deviation at least 0.15) and a
     tenth of its texels step by more than 0.15 to the next texel, so a
     filter linked to it has detail and edges to act on. The sources are
     `perlin` for `f` and `perlin_color` for `rgb` and `rgba`, one octave;
     variant k has its own seed and a scale of 16 to 32, and the k-th input
     of a type links to variant k. `sdcircle` for `sdf2d` and the fill
     output of `bricks` for `fill` take part once those exist, and until
     then an input of such a type fails check 2 naming the missing source;
  1. the node alone, each output exported at 64 x 64: the export succeeds,
     the export's `count_nonfinite` finds no NaN or infinite value (a second
     render into a float target, tested on the CPU: a shader compiler may
     assume finite values and remove a test in the shader), and
     the image is not one constant unless every input's default expression
     (from the list tool) is constant, that is, reads no `$uv` other than
     through another input (`$in($uv)`), or the node
     is in `CONSTANT_BY_DEFINITION` (`uniform`, `uniform_greyscale`);
  2. the connected state: the node's `CONNECTED_PARAMETERS` are set first
     (for example `mesh` Shape = Input, a nonzero bevel for the digit
     nodes, without which the input does not reach the image). Each input
     linked alone to its source changes some output, and each output is
     changed by some input; then every input is linked at once, each to its
     own variant, and every output exports finite with a standard deviation
     of at least 2 / 255 in some channel (rounding around one constant stays
     below 0.5 / 255). An image changes when some channel moves by more
     than 2 LSB, so a rounding difference does not count;
  3. from the connected state, each enum value, each bool state, each
     float at the list tool's minimum and maximum and at 30 % of its range
     (an angle or a shift repeats the state at its extremes, not there), and
     each color and size parameter at its extremes (all channels 0 and 1
     for a color), one at a time at 18 x 18 (no noise scale divides it, so
     texel centers do not all fall on noise cell centers): every output
     exports finite (a value whose GLSL does not compile fails here, since
     `texture_graph_export_png` answers a failed compile with the
     compiler's message); an enum gives at least two distinct images, and
     every value for one in `ENUM_ALL_DISTINCT` (the switches); the values
     of a float, color or size parameter and the connected state are not
     all one image, except for a parameter an input default expression
     reads (`$name`), which cannot reach the image with the input linked;
  4. a seeded node's image changes after a reseed in the connected state;
  5. the mean and standard deviation per channel of the check 1, check 2
     and check 3 images match `scripts/texture_graph_reference/<stem>.json`
     within 0.05, and the 4 x 4 block averages of the check 1 and check 2
     images within 0.08, which catches a flipped image (new nodes have seed
     0, so seeded nodes render the same every run on one driver; a driver
     that contracts the hashes' dot products differently renders seeded
     nodes differently, `doc/erhe/texgen.md` "Key Types"). The file carries
     `"format": 3` and per node a `default`, for a node with inputs a
     `connected` entry per output, and a `sweep` entry per sweep state; a
     missing entry, an entry for a node the list does not report under the
     stem, or another format fails the check. `--record` writes the entries
     of the nodes it ran instead and drops the entries of nodes the stem no
     longer has.

  The exceptions to checks 2 - 4 are per node (`INPUT_SAME_OK`,
  `OUTPUT_SAME_OK`, `FLAT_OK`, `ENUM_SAME_OK`, `EXTREME_SAME_OK`,
  `NONFINITE_OK` for a sweep state whose non-finite values Material Maker
  has too, `RESEED_SAME_OK`), each with its reason, and a table entry
  naming a node type the list does not report fails; a listed case that holds without
  the exception fails, so the lists hold only what they must.
  `--sheet` writes `logs/texture_graph_nodes/<stem>.png`, per node output a
  row of 128 x 128 cells in registration order: the check 1 render, the
  check 2 render, then each sweep state (a row wraps at 16 cells), with
  `<stem>.txt` naming the node, output and state of each cell. Since most
  filters render a constant with their inputs unconnected, the connected
  cell is the one that shows what a filter does.
  The script prints one line per failed check and the summary
  `nodes=<n> checks=<n> pass=<n> fail=<n>`.
- **Compile failures are results**: `Texture_renderer` builds a composed
  program under an `erhe::graphics::Shader_error_capture`
  (`doc/erhe/graphics.md` "Shader errors"), so a source that does not
  compile leaves the node's previous image and its message in the program
  cache instead of stopping the editor. The cache key covers the uniform and
  sampler lists with the text: two compositions of equal text whose uniform
  lists differ build different UBO layouts.
- **Descriptor self-check**: `check_texture_node_descriptors()` composes every
  descriptor standalone at `Texture_graph_window` construction and logs
  "Texture graph: all N node descriptors compose cleanly" - the cheapest
  confirmation that a newly added descriptor's GLSL substitutes and assembles.
  The inputs `Node_descriptor::input_needs_sampler_source()` names get a
  sampler source linked; the others compose their default expressions.
  `texture_graph_list_node_types` returns its failures as
  `self_check_failures`, and the per-node checks fail on any.
  The check also reports a function name that two different texts among the
  `global`s, the include chunks and the common library define at brace
  depth 0, since globals are de-duplicated by exact text.

---

## Key Files Reference

Material Maker (reference, paths relative to `<material-maker>`):

- `addons/material_maker/engine/nodes/gen_base.gd` - ShaderCode + helpers
- `addons/material_maker/engine/nodes/gen_shader.gd` - composition +
  substitution (`_get_shader_code`, `replace_variables`, `replace_input`,
  `process_parameters`)
- `addons/material_maker/engine/pipeline/compute_shader.gd` +
  `engine/nodes/buffer_compute.tres` - final shader assembly template
- `addons/material_maker/nodes/io_types.mmt` - type system
- `addons/material_maker/nodes/{perlin,blend,colorize,shape,material}.mmg` -
  representative node definitions
- `addons/material_maker/types/{gradient,curve}.gd` - widget codegen
- `addons/material_maker/engine/nodes/gen_buffer.gd` - buffer semantics

erhe (existing infrastructure):

- `src/erhe/graph/erhe_graph/{graph,node,pin,link}.hpp` - shared graph core
- `src/editor/geometry_graph/*` - the editor-level pattern being mirrored
- `src/erhe/graphics/erhe_graphics/{shader_stages,spirv_cache}.hpp` - shader
  from string + cache
- `src/editor/content_library/brdf_slice.cpp` - single-pass RTT into ImGui
- `src/editor/rendergraph/post_processing.cpp` - chained fullscreen passes
- `src/erhe/graphics/test/gpu_test_fixture.{hpp,cpp}` - headless GPU fixture
  (`draw_fullscreen_triangle`, `read_texture_rgba8`)
- `src/erhe/primitive/erhe_primitive/material.hpp` - texture samplers on
  materials
- `src/erhe/graphics/erhe_graphics/image_writer.hpp` - PNG export

erhe (this feature):

- `src/erhe/texgen/` + `src/erhe/texgen/test/` - codegen core
  (`doc/erhe/texgen.md`)
- `src/editor/texture_graph/` - editor integration
- `scripts/texture_graph_smoke_test.py` - headless verification
- `scripts/texture_graph_node_verify.py` - per-node checks; their reference
  statistics in `scripts/texture_graph_reference/`
- `scripts/mmg_convert.py` - `.mmg` to descriptor C++, include chunks and
  library group assets ("Porting a Material Maker node", "Library groups")
- `res/editor/texture_graph/library/` - the library group assets

## Known gaps

Measured against Material Maker at the pinned commit ("Porting a Material
Maker node") with `mmg_convert.py --diff` and `--check` over every
descriptor. Every 2D entry of `material_maker/library/base.json` has an
erhe node except those "Scope" leaves out and these:

- On-preview controls. A Material Maker parameter can carry a `control`, a
  handle dragged on the node's preview (`P1.x`, `Radius1.r`, `Angle1.a`,
  `Scale1.x`): the centers, radii, angles and scales of `rotate`, `scale`,
  `swirl`, `spherize`, `magnify`, `gradient`, `spiral_gradient`,
  `directional_warp` and `sixteen_segment`. erhe edits them as parameter
  rows only.
- Descriptions: the inputs' `shortdesc` and the nodes' and parameters'
  `longdesc` (Material Maker's tooltips) are not carried.
- `splines` has no linked points (`point_groups`), and a locked seed
  (`seed_locked`) is not carried.
- Defaults and ranges of the early hand-written ports differ from the
  values a new Material Maker node starts with (the `.mmg`'s instance
  block): `uniform` color (MM `(0, 0.416, 1)`), `sine_wave` amplitude 0.5
  and frequency 1 (MM 0.25, 4), `arc_pavement` rows, mortar and bevel (MM
  12, 0.05, 0.2), `profile` style, width and gradient (MM style 1, width
  0.01), `skew` amount (MM -0.175), `swirl` angle 0 in -720 - 720 (MM 360
  in -360 - 360), `magnify` scale 1 and center range +-1 (MM 1.98, +-0.5),
  `warp` amount and eps (MM 0.1, 0.1), `refract` 1 (MM 1.2), `color_noise`
  size 4 (MM 9), `noise_white` size range 2 - 12 (MM 4 - 13), `palettize`
  size 8 from 1 (MM 16 from 0), `tones_step` width 1 (MM 0.1), `tones`
  out-black alpha 1 (MM 0), `convert_colorspace` colorspace HSV (MM RGB),
  `remap` min 0 (MM -1).
- Pin types: `palettize` takes and gives `rgba` where Material Maker's are
  `rgb`; `greyscale` takes `rgba`; `ensure_greyscale` and `ensure_rgba` are
  re-purposed as conversion bridges ("Pin types and conversions").
- Two seeded nodes on KosmicKrisp: `skewed_bricks` (output 4) and
  `clouds_noise2_tiler_3` (`n_scale` at a non-integer value) differ from
  Metal beyond the check 5 tolerance. Their hash arguments come from a
  division, `fract` or `mod` in the node code, which KosmicKrisp rounds
  differently from Metal before the hash. With the hashes as Material
  Maker's text (`doc/erhe/texgen.md`), more seeded nodes may differ between
  drivers that contract the hash differently.
- In "Future work": `text`, `custom`, `pixels`, `pixels_smooth`,
  `autostop` and a library group's own seed.

## Future work

- `autostop` of an iteration zone: it needs the largest difference of two
  iterations read back from the GPU. Until then `fill2`, `fill_from_colors`
  and `sd_mask_to_sdf` run all 50 iterations.
- The nodes left out: `text` (a string rasterized into a texture),
  `custom`, `pixels`, `pixels_smooth`, and `voronoi_triangle` ("Shard FBM").
- "Group selected nodes" as one undoable step in the window.
- A library group's own seed: Material Maker adds the compound's seed to
  every unlocked inner seed, so reseeding an instance varies it; the
  converter writes the inner seeds and a group node has no seed.
- Import of Material Maker graphs (`.ptex`) in the editor, from a file and
  from materialmaker.org: `doc/plans/material_maker_import.md`.
- Material Maker inline graphs imported as group nodes, embedded group
  assets, `Ungroup`: `doc/plans/material_maker_import_groups.md`.
- Animated textures: driving a Graph Texture's `time` every frame
  (`doc/plans/material_maker_import_groups.md` Q5).
- `.ptex` files as rows of the Asset Browser, imported with a Material
  from the context menu or by a drag:
  `doc/plans/material_maker_asset_browser.md`.
- Edit cost: a drag upstream of an iteration zone restarts its run each
  frame, so a zone beyond the per-frame texel budget shows its last
  completed result until the drag stops (a zone within the budget still
  re-runs every iteration each frame); a lattice resize resamples at every
  drag step.
- A nested zone renders its whole run inside one step of its outer zone,
  so a large nested zone still records all its iterations into one
  frame's command buffer ("Iteration").
- A failed pipeline of one target format marks the whole program invalid.

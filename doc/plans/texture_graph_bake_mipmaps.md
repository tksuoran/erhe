# Texture graph bakes with mip levels

Status: proposed

A texture graph's live bakes, the textures a Material samples in the
editor, have one level and are sampled without mipmaps. A tiling material
from a graph (the Material Maker imports: brick, stone, wood, metal)
shimmers and aliases at a distance and on grazing faces. This blocks the
user's windowed test of `doc/plans/level_kit_texcoords.md` (D3), which
puts those materials on kit pieces. The export already writes the full
mip chain; only the editor's bound bakes lack it.

## Where the code stands

- `Texture_material_output_node::baked_sampler_state()`
  (`src/editor/texture_graph/nodes/texture_material_output_node.cpp`, the
  comment "the bake has one level") gives every baked slot a linear sampler
  with `Sampler_mipmap_mode::not_mipmapped`.
- `texture_output_node.cpp` sets the same sampler on the base color slot an
  `output` node binds.
- `bake_compression.cpp` encodes the bound compressed bake with
  `Bake_levels::level_0` (`max_level_count` 1) and uploads it with
  `.generate_mipmaps = false`.
- `src/editor/assets/scene_export.cpp` writes prepared Texture items with
  `Bake_levels::mip_chain` and `get_texture_level_count()` levels.
- `Texture_renderer` (`texture_renderer.cpp`) already allocates a mip chain
  and runs `Blit_command_encoder::generate_mipmaps()` after a render for a
  buffer or iteration target with `Texture_target_mipmap::generated`; its
  samplers come in mipmapped and not mipmapped variants.
- `doc/editor/texture_graph.md` "Material output", "Buffer node" and
  "Color encoding" describe the bakes and the buffer mip option.

## Work

1. Uncompressed bakes (the `output` and `material_output` targets) are
   allocated with the full mip chain and get their levels generated after
   each render, as the buffer node's `mipmap` option does. A bake of an
   sRGB format is reduced so its levels are right in linear light (check
   what `generate_mipmaps()` does for an sRGB target on each backend).
2. Compressed bakes encode `Bake_levels::mip_chain`, as the export does,
   so the bound bake and the export carry the same levels.
3. The baked-slot samplers (`baked_sampler_state()`, the output node's base
   color sampler) use linear mipmapping; check whether the material sampler
   state carries anisotropy and give the bakes the editor's usual value.
4. The re-render path keeps working: a parameter edit re-renders the bake
   and regenerates its levels; a size change re-creates the texture with the
   new level count.
5. Docs: `doc/editor/texture_graph.md` states the bake's mip chain and
   sampler; this plan's line leaves `doc/plans/open_items.md` when done.

## Verification

- Build `editor` and the texture graph tests; run the suites of the files
  touched (`--gtest_filter` on the texture graph and bake compression
  suites), not the whole executables.
- `scripts/texture_graph_node_verify.py` (or its relevant `--only-` group)
  and the Material Maker import checks, against a scratch working directory
  or with the user's `config/editor/*.json` backed up and restored.
- A render of a kit piece with an imported Material Maker material
  (`render_scene_image`) at a distance and at a grazing angle, before and
  after: no shimmer; the `shader_debug` texcoord view unchanged.
- The gallery scene `res/editor/scenes/level_kit_gallery.glb` (local,
  gitignored; `scripts/level_kit_gallery.py` rebuilds it in a running
  editor, `doc/editor/level_tools.md` "Shape gallery") is a convenient place
  to look.

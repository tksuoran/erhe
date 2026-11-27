# Transparent shadows: remaining work

Status: in progress

Extends [../erhe/shadows.md](../erhe/shadows.md) "Transparent shadows",
which describes what is built: the tint color and tint depth maps beside
each shadow map, the caster classes, the transmittance per blending mode,
the receiver lookup and the shadow map cache rule. The feature is the
graphics preset field `shadow_tint`, off in every committed preset.

## Verification open

- **Metal.** The per-attachment blend state
  (`metal_render_pipeline.cpp`) and the feature are not built or run on
  macOS. Run `Gpu_test.multiple_render_targets_independent_blend`,
  `Shadow_tint_gpu_test.*`, `scripts/leaf_material_verify.py` and
  `scripts/shadow_tint_verify.py` on the Metal and the MoltenVK builds.
- **The two numpy scripts.** `scripts/shadow_verify.py` and
  `scripts/shadow_map_cache_check.py` (the gates of the shadow path with
  the tint maps off, and of the cache) need numpy; run both on a machine
  that has it, and add a tint group to `shadow_map_cache_check.py` (a
  moved leaf, an edited transmission, the preset switch).
- **OpenGL editor.** On OpenGL (Mesa radeonsi)
  `Gpu_test.multiple_render_targets_independent_blend` and
  `Shadow_tint_gpu_test.*` pass. The two editor scripts are not run there:
  the OpenGL editor does not start on that driver
  (`open_items.md` "Graphics backends and frame pacing"). Run them on an
  OpenGL driver the editor starts on.
- **Point cubes in the GPU tests.** The shadow GPU test fixture has
  directional and spot lights only; the cubes' tint maps are covered by
  the point group of `scripts/shadow_tint_verify.py` (the editor's
  draw-list path). Add a point light kind to the fixture, then the
  `Shadow_tint_gpu_test` cases for it.
- **Windows.** Build and run the same checks on the Windows machine (D3D
  is not a backend; this covers the NVIDIA and AMD Vulkan and OpenGL
  drivers).

## Not built

- **Debug views.** The tint color and tint depth layers in the shadow map
  debug view (the depth visualization node shows the depth map only), and
  the tint draw count per pass in `get_scene_lights`.
- **Devices without R32F blending.** `is_shadow_tint_supported()` turns
  the feature off there. The article's single RGBA16F map (depth in
  alpha, one blend state) is the fallback to build if such a device
  matters.

## For the user to decide

1. The default of `shadow_tint` in the committed desktop presets
   (`config/editor/graphics_presets.json`), after a windowed review. It
   adds 8 bytes per shadow map texel (32 MB for 4 layers of 1024 x 1024,
   25 MB for 2 cubes of 512) and one more draw per pass.
2. `transmission` materials (glTF `alphaMode` OPAQUE with
   KHR_materials_transmission) are occluders. Recommended: make them tint
   casters (`T = base color * transmission`) in the plan that adds
   transmission shading, so the shadow and the surface change together.

## Later

- **Stacks deeper than two.** A tint caster inside a stack is shaded by
  the casters behind it too ("Transparent shadows" limits). Exact shading
  needs transmittance as a function of depth (deep or moment opacity
  maps), a different technique.
- **Ray traced paths.** The shadow rays of `erhe_ray_hit.glsl` (lightmap
  bake, DDGI) treat every hit as an occluder. Apply
  `erhe_shadow_tint_transmittance()` there with the ray query leaf work
  of [leaf_material.md](leaf_material.md) "Other renderers", so baked and
  real-time shadows agree.
- **Textured transmission.** The leaf model reads no texture of its own
  ([leaf_material.md](leaf_material.md) "Textures"); the tint caster
  takes the transmission and its color from the material constants. When
  the leaf model gains the transmission textures, the tint caster reads
  them through the same code.

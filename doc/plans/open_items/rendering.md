# Open items: Rendering: shadows, materials, culling, level of detail

Status: in progress

One topic of `doc/plans/open_items.md`, which states the rules of the list.

Read first: `doc/erhe/scene_renderer.md`; shadows: `doc/erhe/shadows.md` and
`memory-bank/topics/shadows.md`; culling: `doc/plans/culling.md`,
`doc/plans/occlusion_culling.md`.

## An agent can close

- GPU error and stall after closing scenes, on an NVIDIA GPU (Vulkan, headless
  too): create two scenes, each with a mesh and a shadow casting point light,
  close both, create a third one like them, save it, load the file. The kernel
  log has Xid 13 "3D WIDTH ZT Violation" (a depth attachment narrower than what
  is rendered into it) and the editor stops replying; the validation layer
  reports nothing. The keying cases of `mcp_server_tests.cpp` use lights
  without shadows because of this stall. Restore shadows in those cases with
  the fix. Start with the size of the point light cube or 2D shadow maps
  across scenes (`shadow_render_node.cpp`, `shadow_renderer.cpp`).
- GPU memory of terrain scenes: `scripts/terrain_verify.py` in one editor goes
  up to 9 GB, and on a 12 GB card the editor ends with
  `VK_ERROR_OUT_OF_DEVICE_MEMORY` before the last groups (`--only-uv`,
  `--only-macro`, `--only-wetness` pass alone). One editor with one such scene
  takes over 4 GB at times. Find what holds it (the shadow maps and the vertex
  pools of closed scenes first), and let a failed image allocation not end the
  editor.
- GPU memory of several open scenes: each scene with a viewport takes about 2 GB
  at the default quality (shadow, tint and cube maps about 700 MB, then the
  multisampled viewport images and the mesh pools); four in
  `skeleton_editing_verify.py` reach 8 GB. Free the images of a hidden viewport.
- Metal: `scripts/rc_texel_verify.py` fails (779, 184, 7695 and 2491 texels
  differ) where Vulkan passes: radiance cascades or their readback.
- `--headless` with OpenGL (the user, 2026-12-27): an editor that runs, renders
  and answers `capture_screenshot` and `render_scene_image` without a window or
  a display, as with Vulkan and Metal. `Context_window::open()` refuses it
  (`sdl_window.cpp`), since the context comes from a window. Linux: the
  `offscreen` video driver of SDL, which is in our build, makes a context
  through EGL; an own framebuffer takes the place of the default one
  (`gl_swapchain.cpp`), and the shared contexts of the worker threads need the
  same driver. Windows: SDL has no such driver there; a hidden window is the
  candidate. Done when `ctest -L editor` and a verify script pass headless on
  OpenGL, and the CI job runs the GPU tests with it on Mesa.
- OpenGL, NVIDIA on Linux: `erhe_scene_renderer_gpu_tests` ends in SIGSEGV in
  about one of eight runs, on the main thread in code that the driver
  generated, in the first case of `Lights/Shadow_light_gpu_test`. Run the whole
  suite or `GTEST_TOTAL_SHARDS=3 GTEST_SHARD_INDEX=1` under gdb; that suite
  alone does not show it. Released programs use Vulkan and Metal.
- Projections no reader guards (`doc/erhe/property_inventory.md`, the camera
  and light rows): a far plane at or before the near one, a frustum with equal
  sides, and the shadow projection of a spot light with `range` <= 0.04 or
  `outer_spot_angle` at pi, its UI maximum. Each is reachable from the
  Properties window and by a curve; read in the code, not run.
- Solid wireframe over an optimized fill: the overlay draws the original
  variant's exact positions, the fill the quantized optimized ones, with no
  bias, so parts of the lines can be covered (seen in the geometry graph node
  previews, which build no optimized variant now). The viewport style and
  `brush_preview_edge_lines` share the path; read in the code, not run.
- Shadow robustness review issues 2 and 4 - 11
  (`doc/reference/shadow_robustness_review_2026_09_29.md`); Metal runs and G7
  profiling (`doc/plans/shadow_robustness.md`).
- Shadow lines at triangle creases under the default `receiver_plane`
  bias with `pcf_4x4` and `cull_back`: 1 px dark lines on the edges
  between lit triangles that meet at an angle (a noise terrain's 1 m
  triangles near the camera, the facet edges of a low-poly torus). They
  are in the shadow visibility term, fade with `shadow_bias`
  `normal_offset` and vanish with `shadow_cull_mode` `cull_front`. The
  receiver plane extrapolated across an edge is compared against the
  neighbour triangle's depth; the mode needs a crease term
  (`doc/erhe/shadows.md`, the receiver plane taps). Solved on terrain
  (`doc/plans/terrain.md` G10, user, 2026-11-29) by a preset
  combination (user, 2026-11-29):
  `shadow_bias` `normal_offset` in place of slope scaled "hides most
  issues", and with it a shadow depth bias constant of 1 and slope of -1
  "removes remaining aliasing". The crease term stays open for the
  default mode.
- Radiance cascades remaining work and the change-driven refit for both
  probe producers (`doc/plans/radiance_cascades.md` "Remaining work",
  `doc/plans/ddgi.md`).
- **23.** Leaf material follow-ups (textures, baked translucency, ray query
  path, USD): `doc/plans/leaf_material.md`.
- **2.** LOD follow-ups: `doc/plans/lod_gpu_selection.md` step 6 "Results" and
  "Later"; shadow culling in `doc/plans/occlusion_culling.md` "Open".
- Survivor tracking is purpose-wide; color passes on the CPU path patch
  records per pass; a selected node makes the draw lists change every frame;
  the draws scene runs as one job.
- `cull: none` doubles the occlusion pass's fragments.
- Debug line anti-aliasing: joined polylines, content wide lines, a Metal run
  (`doc/plans/debug_renderer_anti_aliasing.md`).
- Window transparency: ImGui draws the viewport image with straight-alpha
  blending over premultiplied content, so partly transparent viewport pixels
  (a Clear Color alpha between 0 and 1, anti-aliased edges against it) come
  out darker than intended; the sky colors' alpha channel carries the falloff
  powers, so the sky itself cannot be transparent
  (`doc/erhe/window.md` "Window transparency").
- fp16: the first render after a variant switch is an outlier in the chains.
- Shader fp16 open questions (`doc/plans/shader_fp16.md`): P1 roughness in
  fp32, sharp metal silhouette pixels, R3 for spot and point lights.
- The id renderer's region-scan readback sometimes returns 0 entries
  (`gate_id.py` JSON varies run to run).

- `Shader_variant_paths.frame_builds_missing_generic_key_specialized` (`erhe_scene_renderer_gpu_tests`) fails in half of the runs or
  more on Windows, Release (10 of 12): `get_counts().generic` is 1 right after the frame. Likely the background build registers the
  generic shader before the test reads the count. Make the test hold the executor, or find that the frame does build it.

## Needs another platform or hardware

- **27.** Transparent shadows (tinted light through leaf materials, cutouts and
  glass): built and verified on Vulkan, on in the desktop presets; the
  Metal and Windows runs
  (`doc/plans/transparent_shadows.md` "Verification open").
- KosmicKrisp: 3 - 8 pixel 1-LSB differences in selected image cases.
- GL and Metal are not run for the record indexing and GPU shadow command
  paths.
- Metal counts overdraw per sample under MSAA
  (`doc/plans/overdraw_visualization.md`).
- Overdraw visualization: Metal, GL and the mode-off gates are unverified
  (`doc/plans/overdraw_visualization.md`).

## Needs the user

- **4.** Raster occlusion culling, user decisions first: the step 5 second draw,
  fill cost at the Bistro bench camera, headset per-eye culling
  (`doc/plans/occlusion_culling.md` "Build order" and "Open").
- User decisions: occlusion culling on by default; the step 5 second draw;
  the fill cost of large near boxes (screen-size threshold or hierarchical
  Z); an occlusion view for the headset's union frustum view.
- **22.** Detail blend weight (height blended per vertex weight): every step
  is built. The user's windowed test ("User test") and rulings ("Open")
  of `doc/plans/detail_blend_weight_implementation.md`, then the push.
- **34.** HDR and wide-gamut window output: HDR on Linux Wayland needs the
  user's three decisions (`doc/plans/hdr_output.md` "Verification",
  "Open decisions"); then S11 (OpenXR mirror, after `doc/plans/xr.md`
  "Desktop mirror").
- Content edge lines on the vertex-shader ribbon (`content_line_ribbon.vert`,
  `doc/erhe/scene_renderer.md`): the skinned variant (a posed skinned mesh's
  edge lines follow the pose) and the multiview variant in the headset have
  not run.
- Viewport review: light visualization (spot cylinder, directional light at
  the vanishing point, light picking); the headset runtime of these is
  untested.
- LOD window interactive pass; LOD testing in the headset.

## On hold

- **9.** Prepared scene phantom shadow (Intel ANV ring-mode indirect draws;
  user deferred the minimal repro, start only when asked):
  `doc/plans/prepared_scene_shadow_phantom.md`.

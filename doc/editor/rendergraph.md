# rendergraph/

Stability: stable

## Purpose

Editor-specific render graph nodes that extend `erhe::rendergraph` for shadow mapping, scene rendering, and post-processing.

## Key Types

- **`Shadow_render_node`** -- Rendergraph node that renders shadow maps for a `Scene_view`. Owns a depth texture and `Light_projections`. Called during rendergraph execution to render shadow passes via `erhe::scene_renderer::Shadow_renderer`. Can be reconfigured at runtime (resolution, light count, depth bits). Runs only while its `Scene_view` consumer (or the depth visualization node) is active (`doc/erhe/rendergraph.md` "Active Nodes"): a hidden Viewport window disables its `Viewport_scene_view`, the shadow node is skipped and has no frame result for those frames. Resolves the scene's light set before the shadow passes; when the scene's light layer is empty and `Graphics_settings::headlight_when_unlit` is on it resolves its own one-light set instead (`resolve_headlight`): one white directional light along this view's camera axis, casting no shadow, the way usdview lights a stage that authors no light. The headlight is owned by the render node and is no scene item - it is in no hierarchy, no save and no undo - and because it lives per node, one scene shown in two viewports gets one headlight per viewport. Its only per-frame cost is writing the camera transform onto it, and only while the scene stays unlit.

- **`Post_processing`** -- Manages the post-processing pipeline (bloom with downsample/upsample passes and tonemapping). Creates shader programs and render pipeline states. Factory method `create_node()` creates `Post_processing_node` instances.

- **`Post_processing_node`** -- A `Rendergraph_node` that applies bloom and tonemapping to a rendered scene texture. Manages downsample/upsample texture pyramids with configurable mip levels; the pyramid is (re)built by `update_size()` at the start of `execute_rendergraph_node`, in the render phase, after the producer node sized the input texture for the frame, so the pyramid's textures, render passes and GPU timers are created, replaced and dropped by the render phase only (the old pyramid is released at the end of `Rendergraph::execute` through `defer_resource`). The parameters the Post Processing window edits are the node's live `Post_processing_parameters` (`parameters`, main thread: tonemap luminance max and alpha, low-pass count, upsample radius, the mix weight curve coefficients and the per-level weights); `prepare_rendergraph_node` copies them into the frame's slot (`Prepared_frame_values`) and the render phase uploads that copy (`update_parameters`, `get_render_parameters`). The per-level weights apply when the window sized them for the pyramid the render phase built (from the published pyramid layout); otherwise the render phase derives them from the curve (`compute_post_processing_weights`), so a resize never resizes a vector the window edits. Connected between `Viewport_scene_view` (producer) and `Viewport_window` (consumer). The level 0 upsample texture (the post-processed image, `get_producer_output_texture()`) also carries transfer-source usage, so it can be read back.

- **`Scene_image_capture`**, **`Scene_image_view`**, **`Scene_image_readback_node`** (`src/editor/scene/scene_image_capture.hpp`) -- the offscreen scene render behind the MCP tool `render_scene_image`; see "Scene image capture" below.

## Viewport windows and scenes

`Scene_views` owns the viewport windows, their `Viewport_scene_view`s and the
nodes of each view's chain (shadow, post-processing, overlay, overdraw). It
keeps these rules:

- A viewport that shows a scene has a `Shadow_render_node`; an empty one has
  none. `Viewport_scene_view::set_scene_root()` calls
  `Scene_views::update_shadow_node()` at every bind and unbind, and
  `create_viewport_scene_view()` calls it for a new view, so no code that
  binds a scene handles the node itself. A new node takes the graphics preset
  in effect; a preset change reaches the nodes that exist.
- Creating the node records into the frame's upload command buffer. A bind in
  the ImGui phase (the Scene and Camera dialog) has none: it queues the update
  with `Imgui_windows::queue()`, which runs at the start of the next prepare
  phase, before that frame's shadow and view preparation.
- A closing scene takes its viewport windows with it
  (`close_viewports_of_scene()`, called by the scene close and by the undo of
  Open scene): its four views end, and the windows that showed it and every
  other empty window are destroyed with their views and nodes. Windows of
  other open scenes stay as they are.
- One viewport window always remains. When no window of the desktop window
  host shows a scene, one empty window stays: a visible one before a hidden
  one, then the lowest slot. The next scene opened is shown in it. It keeps
  its view and post-processing textures.
- A window's close button hides the window; the window keeps its scene, and
  its shadow node with it.
- A destroyed window leaves the saved window state, so a restart restores the
  windows that were open at exit only. A restored window is empty until a
  scene binds to it. A new window takes the lowest free slot and with it the
  dock place the layout has for that slot.
- A destroyed view's settings entry keeps its visual style for the next view
  of the same name and forgets its scene and camera
  (`Scene_view::close_settings()`). Live views have distinct settings keys:
  `create_viewport_scene_view()` numbers a name that is in use.

Destruction happens in the prepare phase, outside ImGui iteration. The nodes
leave the rendergraph at once and are destroyed when no frame in flight names
them; their textures go through the device's deferred release.
`destroy_viewport_scene_view()` broadcasts the destroyed view
(`Hover_scene_view_message::destroyed_scene_view`), and whoever keeps a
`Scene_view` pointer drops it there.

MCP `get_viewports` reports `has_shadow_node` per window.
`mcp_server_tests` checks the rules
(`scene_close_closes_its_viewports_and_keeps_one_empty_without_shadow_node`).

## Scene image capture

`render_scene_image` renders a scene through an explicit camera into render
targets owned by the request, so the image does not depend on any
`Viewport_window` or ImGui window existing, being visible, focused, hovered or
sized. Agents verify scene content with it and keep `capture_screenshot` for
the editor UI.

- Chain: `Scene_image_capture` builds `Shadow_render_node` ->
  `Scene_image_view` -> `Post_processing_node` -> `Scene_image_readback_node`
  in the rendergraph, the same nodes and the same wiring `Scene_views`
  gives a viewport, minus the overlay node and the ImGui host consumer.
  Under `--no-post-processing` the post-processing node is left out and the
  png is the HDR scene color, as viewports then show it. The linear output
  reads the scene color itself, so its chain has no post-processing node.
  The overdraw output puts an `Overdraw_node` in place of the
  post-processing node, and the view counts its content passes' fragments
  as a viewport in an overdraw mode does, the shader cost mode included
  (`doc/plans/overdraw_visualization.md` O6, `doc/plans/shader_cost.md`
  B2); the reply carries the counts of that frame
  (`Overdraw_view_state::collect()`). A capture renders one
  frame, so occlusion culling, which tests against the previous frame of the
  same view, culls nothing in it.
- `Scene_image_view` renders once: a later frame of the chain (frame
  pipelining runs the chain one more frame before the prepare phase sees the
  readback recorded) renders nothing.
- LOD levels (`lod_nodes`): the view asks its scene's `Draw_list_scene` for
  a LOD level capture of the named meshes' entries in the frame it renders
  in (`request_lod_level_capture()` with that frame, from its first enabled
  `prepare_composition()`); an earlier frame skips the request and a later one
  drops it. The reply waits for the capture to complete (the frame's GPU
  levels read back under `on_demand`) and refuses a capture of another frame
  than the rendered one. The capture's view is new, so its levels start
  without hysteresis history: a capture renders the threshold levels of its
  camera, the same on every call.
- `Scene_image_view` is a window-less sibling of `Viewport_scene_view`
  (`Scene_view` + `Texture_rendergraph_node`, HDR `format_16_vec4_float`
  color, or `format_32_vec4_float` for `color_format: "rgba32f"`,
  `d32_sfloat_s8_uint` depth, the requested MSAA sample count). Its
  `execute_rendergraph_node()` ensures the atmosphere LUTs and calls
  `App_rendering::render_viewport_main(context, false)` with
  `Render_context::content = Render_content::scene_only`: no ID pass, no tools,
  no renderables, no debug renderer or text, no overlay passes, and
  `Composer::render()` skips the composition passes marked
  `Composition_pass_kind::editor_aid` (grid, selection outline, ghost edge
  lines, brush preview, solid bones). Its viewport config is the default one
  a new viewport starts from (`Scene_views::get_viewport_config_data()`)
  with edge lines, centroids and corner points off, solid wireframe as the
  request's `solid_wireframe` (default off), and the selected style equal to
  the unselected one. Nothing about the view persists
  (no settings store). The shadow fit gets its aspect ratio from
  `Scene_view::get_camera_viewport()`, which it overrides. Its Debug
  Visualization settings are the defaults with `navigation_mesh`,
  `navigation_span_tops` and `navigation_mesh_depth_bias` set from the
  request (`navigation_mesh`, default `off`; `navigation_span_tops`, default
  false; `navigation_depth_bias`, default the setting's default),
  which the navigation passes read (`doc/editor/navigation.md` "Visualization"). The edge-line passes the
  view draws get their feed as a viewport's do: `prepare_composition()`
  prepares it (`App_rendering::prepare_wide_line_feed()`, which feeds only
  the passes the render's content draws and whose activation predicate
  holds) and `execute_rendergraph_node()` queues it on
  `Content_wide_line_renderer` around its render pass; with the style rows
  off that is the navigation mesh borders alone.
- Timing: `Scene_image_view` brackets its forward render pass with an
  explicit-range `erhe::graphics::Gpu_timer` owned by the `Mcp_server`
  (`render_scene_image forward pass`), which outlives each capture because
  the result lands frames after the readback; the MCP tool `get_gpu_timers`
  reads it (the cost gate G7 of `doc/erhe/shadows.md` "Shadow verification").
- Explicit camera (`camera`): a standalone `erhe::scene::Camera` (perspective,
  vertical fov) owned by the view, placed with `erhe::math::create_look_at`,
  with the given exposure and shadow range. `camera_node` uses a scene camera
  as is.
- Lifetime: the `Mcp_server` holds the one `Scene_image_capture` of the
  pending request. The first MCP pass builds the chain and defers the
  request; the next `Rendergraph::execute()` runs the chain, and
  `Scene_image_readback_node` copies the chosen texture (the post-processed
  image for png, the view's resolved HDR color for linear, the heat map for
  overdraw) into a host-visible
  buffer and records the frame index; the prepare phase of the next frame
  disables the chain's nodes (`Scene_image_capture::prepare_chain`, from the
  readback node's `prepare_rendergraph_node` hook in
  `Rendergraph::prepare_frame`), so later frames skip them; later passes
  poll `Device::is_frame_completed()`, convert the half (or fp32) floats, write the file
  and destroy the capture, which unregisters the nodes and hands the shadow
  node back through `App_rendering::destroy_shadow_node()`. Nothing is cached
  between requests, so the tool costs nothing per frame when unused. When the
  server drops the request (expired), it clears the capture's request and
  `Mcp_server::release_abandoned_scene_image_capture()` destroys the capture
  right away, or, while its copy is still in flight, on the first MCP pass
  after that frame retires. `batch` refuses the tool before any sub-call runs,
  so no chain is built for a call that cannot defer. A second request waits
  (defers) while another request's capture is pending.
- Files: png is the post-processed image sRGB-encoded on the CPU (IEC
  61966-2-1, what the sRGB swapchain does; measured within 1 level of the
  viewport's own pixels). linear is a portable float map (`.pfm`: `PF`
  header, width height, scale `-1.0` = little-endian, RGB float32, rows
  bottom to top) of the scene color before post-processing, camera exposure
  applied; the reply adds min / max / mean Rec. 709 luminance.
- Debug modes: `shader_debug` selects a `Shader_debug` variant for the
  view's content passes. A debug override replaces the lit color after the
  exposure and output-range clamp, so the linear file holds its values
  unscaled, at the precision of the color target: fp16 by default (a
  relative step of 2^-11, about 1 mm at 1 m from the origin), fp32 with
  `color_format: "rgba32f"` (linear output only; the png chain is fp16
  throughout, so the tool refuses rgba32f with png). The request checks that
  the device supports `format_32_vec4_float` as a blendable color attachment
  and, when `msaa_samples` > 1, at that sample count, and fails otherwise.
  `world_position` (36) writes the fragment world position, the receiver
  position of each pixel; MSAA resolve averages positions across
  silhouettes, so `msaa_samples: 0` gives exact per-pixel receivers.
  Measured on the Cornell floor seen top-down (512 x 512, msaa 0): fp32
  receiver error against the analytic ray-floor hit 1.9e-6 m at the origin,
  8e-5 m with the scene 1 km out, 1.8e-3 m at 10 km; fp16 1.4e-3 m at the
  origin, 0.7 m at 1 km.
- Background marker: a linear render with a debug mode (`shader_debug` not
  0) marks the pixels no surface covers, so a debug value never reads as a
  valid one there (world position (0, 0, 0), or the sky color). The view
  renders with `Render_content::scene_surfaces`, which also skips the
  `Composition_pass_kind::background` passes (the sky); the color target
  clears to (0, 0, 0, 0) and every surface writes alpha > 0, so the
  readback sets the RGB of alpha-0 pixels to NaN and the reply reports
  `background: {marker: "nan", pixel_count}`. The luminance statistics
  leave marked pixels out (null when every pixel is marked). With MSAA a
  silhouette pixel partly covered keeps its resolved (averaged) value.
  Linear renders without a debug mode and png renders keep the sky.
  `shadow_visibility` (30) shows the light named by `shadow_debug_light`
  (light name or id): `Scene_image_view::execute_rendergraph_node()` resolves
  it to its light slot through the light set its own shadow pass just built
  (`Light_projections::get_light_projection_transforms_for_light_id()`), passes
  the slot as `Render_context::shadow_debug_light_index`, and the reply
  reports it as `shadow_debug_light.light_index` (null when the light got no
  slot). Without it the slot is 0, as for viewports.
- Shadow projections: at the same point `Scene_image_view` copies what its
  shadow pass put into `Light_projections` (`copy_shadow_projections()`:
  a copy, since the slot entries name lights by raw pointer and the reply is
  built frames later), and the reply carries it, so texel-space distances use
  the matrices the forward pass sampled with (the directional fit depends on
  the render's own camera). `shadow_maps`: `map_width`, `map_height`,
  `map_format`, `depth_bits`, `technique` (`depth` | `distance`),
  `cube_size`, `cube_format`, `reverse_depth`, `depth_range`.
  `shadow_lights`: one entry per shadow-mapped light, `{name, id, type
  (directional | spot | point), slot (light block index), position,
  resolution [w, h]}` plus, for directional and spot, `layer` (2D shadow map
  array layer), `texture_from_world` and `clip_from_world`, and, for point,
  `cube_index` (array layers `6 * cube_index` to `6 * cube_index + 5`).
  Matrices are row-major: `rows[r]` dotted with `(x, y, z, 1)` gives output
  component `r`; after the divide by w, `texture_from_world` gives the
  shadow map uv (origin at the first texel row as stored, the device's
  framebuffer origin) and the depth in `depth_range`, reversed when
  `reverse_depth`. `position` is the shadow camera origin, for a point light
  the centre its cube stores radial world distances from (the shader
  compares `length(p - position)`; the cube has no near / far).
- Determinism: with a static field (ambient) repeated renders are pixel
  identical; with DDGI the field's per-update random rays make them differ by
  at most one 8-bit level while it is converged.

## Public API / Integration Points

- `Shadow_render_node::get_light_projections(frame_index)` -- the light projection matrices the
  node's execute produced for the frame being rendered (render phase; verified), one
  `Shadow_frame_result` per frame in flight. `execute_rendergraph_node` clears its frame's
  projections before anything can return, so a frame in which the node bails (no scene root, no
  camera, no content mesh, no shadow map texture) hands the forward pass
  (`Composition_pass` -> `Light_buffer::update`) an empty set. The result's slot entries name their
  lights through copies inside the result (and its view camera and fit settings likewise), never
  the scene's light set, so a result stays valid while later frames resolve new sets or a scene
  closes. `get_frame_result(App_context::last_rendered_frame_index)` is the main thread's read of
  the last rendered frame's result (`doc/editor/editor.md` "Frame phases and the render thread").
- `Shadow_render_node::request_configuration()` -- change shadow map settings at runtime (main thread); `prepare()` copies the request into the frame's slot in M2 and the render phase applies it with `reconfigure()` at the start of the node's execute
- `Post_processing::create_node()` -- factory for post-processing nodes
- `Post_processing_node::viewport_toolbar()` -- per-viewport bloom/tonemap settings

## Dependencies

- erhe::rendergraph, erhe::graphics, erhe::scene_renderer
- editor: App_context, Programs

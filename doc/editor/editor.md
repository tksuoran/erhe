# Editor Application

Stability: mostly stable

## Purpose

The editor is the main application built on the erhe C++ graphics engine. It provides a 3D scene editor with ImGui-based UI, supporting mesh creation, geometry operations (Catmull-Clark, Conway operators, CSG), physics simulation (Jolt), brush-based mesh placement, transform tools, and optional OpenXR headset support.

## Entry Point and Initialization Flow

- **Entry**: `main.cpp` calls `editor::run_editor()`.
- **`run_editor()`** (in `editor.cpp`):
  1. Initializes log sinks and all library-level logging.
  2. Initializes sleep, physics, and Geogram systems.
  3. Optionally initializes RenderDoc frame capture.
  4. Constructs the `Editor` object (a local class in `editor.cpp`).
  5. Calls `editor.run()` to enter the main loop.

- **`Editor` constructor**:
  1. Loads per-library configs from the `config/editor/` directory (e.g. `config/editor/erhe_graphics.json`).
  2. Creates the foreground and the background executor ("Worker executors").
  3. Creates no-dependency subsystems: `Commands`, `App_message_bus`, `App_settings`, `Input_state`, `Time`.
  4. Creates the OS window and `erhe::graphics::Device`.
  5. Optionally creates OpenXR headset.
  6. Creates GPU subsystems: `Programs`, `Imgui_renderer`, `Debug_renderer`, `Text_renderer`, `Forward_renderer`, `Shadow_renderer`, `Mesh_memory`, `Rendergraph`, `Thumbnails`, `Icon_set`, `Post_processing`, `Id_renderer`.
  7. Creates editor subsystems: `Selection`, `Operation_stack`, `Tools`, `Fly_camera_tool`, transform tools (`Move_tool`, `Rotate_tool`, `Scale_tool`, `Transform_tool`), `Brush_tool`, `Create`, `Physics_tool`, `Paint_tool`, `Material_paint_tool`, `Hover_tool`, `Grid_tool`, `Hud`, `Hotbar`.
  8. Creates all ImGui windows.
  9. Creates a default `Scene_root` and `Scene_builder` to populate it.
  10. Fills the `App_context` struct with pointers to all subsystems.

- **Main loop** (`Editor::run()`): see "Frame phases and the render thread".

### Frame phases and the render thread

The editor renders on a render thread while the main thread runs window
input, the simulation and the OpenXR frame wait. Each frame is three phases,
named in source comments and in `erhe::utility::Thread_roles`
(`doc/erhe/utility.md`):

| Phase | Function | Thread | `Frame_phase` |
|---|---|---|---|
| M1 overlap | `frame_overlap_phase()` | main | `m1_overlap` |
| M2 prepare | `frame_prepare_phase()` | main | `m2_prepare` |
| M3 ImGui | `frame_imgui_phase()` | main | `m3_imgui` |
| R render | `frame_render_phase()` | render role: the render thread, or the main thread in inline mode | `r_render` |

Two schedules decide where the main thread joins R
(`threading.frame_pipelining`, "Mode" below). Pipelined (the default with a
dedicated render thread, and the ImGui overlap): the main thread prepares
frame N+1 while R renders frame N, and waits for R(N) only inside the kick of
N+1, which joins N before it hands over N+1:

```
main:   | M1(N+1) | M2(N+1) | kick: join R(N) | M3(N+1) | publish | M1(N+2) | M2(N+2) | kick: join R(N+1) |
render: | R(N): scene ... ImGui hosts, submit |         R(N+1): scene ... wait | ImGui hosts, submit |  R(N+2)
```

Serial (pipelining off): M1 of the next frame still overlaps R, but the
main thread joins R(N) at the end of M1(N+1), before M2(N+1):

```
main:   | M2(N) | kick | M3(N) | publish | start(N+1), poll_events, M1(N+1) | join R(N) | M2(N+1) | kick |
render: |              R(N): scene ...        | wait | ImGui hosts, submit |   idle   | R(N+1)
```

With pipelining a frame is no longer the sum M1 + M2 + R: the main thread's
own work (M1 + M2 + M3) and R overlap, and the kick blocks only while R(N) is
unfinished (the queue has depth one: at most one frame rendering and one
being prepared). The device frame bracket allows the two open frames: M2(N+1)
acquires the frame slot of N+1 (`Device::acquire_frame_slot`) while R(N)
records into the slot of N; the acquire's timeline wait retires frame N-1,
the slot's previous user, which the kick of N joined. From
`Device::wait_for_frame_start` in M1 on, the main role's
`Device::get_frame_index()` is the frame it prepares.

The device entry points both phases reach (resource creation and
destruction, ring buffer ranges, completion handlers, submits, frame ids)
are safe when M2 and R overlap; `doc/erhe/graphics.md` "Thread safety" lists
each one and its guard.

M1 and M3 run concurrently with R in both schedules; M2 does with
pipelining. Every value R reads that a main-thread phase writes is a copy
made for R's frame ("R reads per-frame copies only" below), so the main
phases edit the live state while R renders. The results R produces for the
main thread are read one frame late ("What R writes for the main thread").
M3 draws the editor windows while R renders the
same frame's scene: the windows read the live editor state they own and the
copies M2 made (render settings, light, joint and per-view snapshots), and
R's ImGui host rendergraph nodes, at the end of the rendergraph, wait for
the draw data M3 publishes (`Render_thread::publish_draw_data` /
`wait_for_draw_data`, through `Imgui_renderer::set_draw_data_wait`). What
they draw is the per-frame copy M3 made of each context's draw data and
texture requests (`doc/erhe/imgui.md` "Threading"), never the live ImGui
context, and the wait is slot-exact: R(N) returns when frame N itself was
published, and verifies no later frame overwrote its entry. A
scene edit made in a window during frame N is picked up by M2 of frame
N+1. Without the overlap (`threading.imgui_overlap` off, or no dedicated
render thread) M3 runs before the kick and the frame is serial.

**`run()`.** Each iteration classifies the window activity
(`classify_frame_activity()`, `Frame_activity`: `hidden` while the session is
locked, while an unfocused window is fullscreen, or with `power_save` while
the window is not visible; `unfocused` with `power_save` while it is not
focused; always `active` under OpenXR; the MCP tool
`set_frame_activity_override` replaces the window state for checks; a
change of activity requests the frame rate cap of the pacer,
`on_frame_activity_changed()`), runs the
frame start (`start_frame()`: `Device::wait_for_frame_start()`
and the frame pacing steps of M1, so the pacing wait precedes the poll),
polls window events with the wait time that activity implies (`hidden_fps`;
`unfocused_fps` where the pacer does not hold the cap; the wait is stamped as the frame record's event wait, an
involuntary wait the pacer does not read as load), marks the queued input
events for dispatch and calls
`frame()`. The poll is the only one per frame and the last thing before the
frame, so the input M2 dispatches is the newest; a frame started before a
poll that ran no frame is kept for the next iteration (on Android a paused
activity sleeps 50 ms instead of running a frame). `quit_after_frames` ends
the loop after that many frames. When the loop ends, `run()` joins the last
kicked frame and flushes the settings. The live-resize redraw callback calls
`frame()` too, except while a frame is in progress (`m_in_tick`); the first
of its frames takes the frame start `run()` made before the poll, the later
ones make their own.

**`frame()`** runs M1, then (serial) joins the frame kicked by the previous
`frame()`, runs M2, then kicks R and runs M3 (the ImGui overlap) or runs M3
and kicks R, publishing M3's draw data either way. With pipelining the kick
(`kick_frame()`) joins the previous frame first: it waits for R(N)
(`Render_thread::join()`), accounts its `Frame_result` (`on_frame_joined()`)
and only then hands over N+1 (`Render_thread::kick()`), so what the join
reads (the GPU timers, the frame log store) is never touched by a running R.
There is nothing to join on the first frame; when the joined frame reports
`no_swapchain`, `frame()` sleeps 50 ms so the loop does not spin on a surface
that is not ready. The join wait, measured by `Render_thread::join()`, is
stamped into the time record of the frame being prepared as its `join_wait`
pair, an involuntary wait inside the CPU slot
(`doc/frame_pacing/inputs.md` 3.2). At the join, `on_frame_joined()` adds R's
timings into the phase timing, publishes the joined frame's device frame id
as `App_context::last_rendered_frame_index` (below) and the sky LUT readiness
R reported, and hands the frame's log entries (the frame store both threads
logged into) to the Frame log window (`Frame_log_window::on_frame_end`), so
the window reads main-thread state only. With pipelining all of this
happens right before the kick of the next frame, one frame later than the
serial join at the end of M1: M2 of N+1 sees N-1 as the last rendered frame
(N in the serial schedule), M3 of N+1 sees N when it runs after the kick
(the ImGui overlap) and N-1 when it runs before it.

**What R writes for the main thread.** Results the render phase produces
and the main thread reads are per frame in flight
(`renderers/render_frame_results.hpp`, `Render_frame_results<T>`): R writes
the slot of the frame it renders (the role-keyed `Device::get_frame_index()`),
stamped with that frame, and the main thread (M2, M3, MCP) reads the result
of the last rendered frame, `App_context::last_rendered_frame_index`, the
newest frame it joined; a result for a frame in which the owner did not
render is absent (null), never an older frame's. The main thread never
reads the slot R is writing: without frame pipelining it reads frame N
after joining R(N), and M3 under the ImGui overlap reads N - 1 while R(N)
runs; with pipelining M2 of N + 1 reads N - 1 while R(N) runs, and M3 of
N + 1 reads N after the kick (ImGui overlap) or N - 1 before it. Each reader states that
it sees the last rendered frame. Code that runs in both phases (the
renderables and `Debug_visualizations`: the viewports record them in M2,
the headset in R) picks the frame with `App_context::get_results_frame_index()`:
the last rendered frame in a main-thread phase, its own frame in R, whose
producers ran earlier in the frame. `Render_frame_results::write` asserts
the render thread. The results:

- `Shadow_render_node`: `Shadow_frame_result` (the light projections, the
  draw-list shadow statistics, the execute's CPU time). The projections are
  self-contained: their light pointers, view camera and fit settings point
  at copies inside the result, not at the scene's light set slot or the
  view's camera snapshot, which a later M2 rewrites. R reads its own
  frame's (`get_light_projections(frame_index)`, through
  `Scene_view::get_light_projections()`: the composition passes, the ray
  tracer, the depth visualization node, the scene image capture); the
  main thread `get_frame_result(last_rendered_frame_index)`
  (`Debug_visualizations`' light and shadow fit lines in M2, the MCP light,
  shadow fit and composition pass queries).
- `Composition_pass`: `Composition_pass_stats` (the outcome, scene view,
  mesh and draw-list counts and CPU time of the frame's most recent render
  call), recorded only by calls in the render phase; the MCP
  `get_composition_passes` reads the last rendered frame's.
- `Ddgi_renderer::Rendered_state` (whether DDGI is active, the fitted
  grid, the atlas sizes, its resolutions, the measured cost and the newest
  decoded probe state readback) and `Radiance_cascades_renderer::
  Rendered_state` (whether it is active, the layout, the field parameters,
  the texture memory, fit count, cost, applied merge mode, atlas preview
  size and the newest decoded probe overlay copy), published at the end of
  each tick: the probe overlays (M2), the DDGI and Radiance Cascades windows
  and the MCP indirect diffuse stats read the last rendered frame's. Large
  vectors are copied into a slot only when a newer readback was decoded.
- `Ray_trace_renderer::Rendered_output` (the output size and instance
  count of the frame's trace), read by the Ray Trace window and the MCP
  `set_ray_trace` result.
- CPU time totals keep running in R; a reset from the main thread
  (`reset_composition_pass_stats`) takes the last rendered frame's totals as
  the baseline the reported totals subtract.
- Small values travel in `Frame_result`: `Sky_renderer`'s LUT readiness,
  which gates the lightmap bake's sky term in M2 (the LUT textures are
  created once by the constructor; R records their contents).

**M1** writes nothing R reads; what R needs from it travels in the packet.
In order:

1. The frame start, when `run()` has not made it before its poll
   (`start_frame()`): `Device::wait_for_frame_start()`, the pacing half of
   the device frame start (in the position of `xrWaitFrame`); the packet
   gets the device frame id. Then the frame pacing steps (`frame_start_pacing()`: observer
   tick, FR2 release gate, tier S slop servo, FR4 display advance; the FR3
   target and holdback deadline go into the packet, and so does the FR5
   present-wait id when pacing is enforced (it reads the main-thread
   `Frame_activity`) and the decision is for this frame, -1 otherwise;
   `doc/frame_pacing/requirements.md` "Frame phases") and the Frame Pacing
   window's collection. With `editor.frame_pacing` at debug, each frame logs
   the frame id the display advance was computed for next to the frame id it
   is applied to; they are equal.
2. `Time::prepare_update` with that display advance; the packet gets the
   frame number and host time.
3. OpenXR: `Headset_view::wait_frame()` (`xrWaitFrame`; skipped when the
   previous M2's event poll failed). The `Frame_timing` goes into the packet;
   a failed wait sleeps 250 ms.
4. `App_scenes::before_physics_simulation_steps` (the node -> body writes
   the transform observers queued since the previous frame, plus the
   kinematic physical re-targets; `Node_physics_system::apply_pending_node_poses`,
   or `place_pending_bodies` for a scene that does not simulate),
   then one `update_physics_simulation_fixed_step` per fixed step of
   `Time::for_each_fixed_step`. Both hold
   `Scene_root::get_physics_step_mutex()`; R code that reads body state (the
   physics debug visualization, the drag point body display) takes the same
   mutex. Body activation changes the steps report are queued by
   `Node_physics_system` for M2.

**M2**, in order:

0. The upload command buffer opens (`current_command_buffer`), the shared
   empty material set publishes its copy for the frame (passes with no
   material source bind it, the previews below among them), then the
   operations the windows and menus deferred out of the previous frame's
   ImGui iteration run (`Imgui_windows::flush_queue`;
   `doc/editor/coding_rules.md` "ImGui-time work").
1. Dispatch the input events the last `poll_events` queued, once per poll (a
   live-resize redraw frame, run from inside `poll_events`, finds them
   dispatched already); a resize event raises the resize request; on Android
   a new native window recreates the surface (with pipelining, after
   joining the outstanding frame: the swapchain is R's).
2. `Device::acquire_frame_slot(frame_id)` with the packet's device frame id
   (the resource half: timeline wait and pool resets for the slot). In the
   serial schedule R of the previous frame has ended, so this is the only
   open frame; with pipelining R(N) may still record frame N in the other
   slot.
3. `should_render` goes into the packet: false while the window is hidden.
   M2 touches neither the swapchain nor the frame command buffer; both
   belong to R.
4. The upload command buffer is allocated from the main upload slot (thread
   slot 1), begun, and published as `App_context::current_command_buffer`
   until the end of M2. It records on hidden frames too (deferred hotbar
   init, MCP edits, operations).
5. `Scene_commit_queue::flush`, `Asset_manager::tick`,
   `Texture_file_loader::tick`.
6. Transform animations, `App_scenes::update_scene_animations` (by the routed
   display advance when there is one, the wall-clock frame duration otherwise),
   `Fly_camera_tool::on_frame_begin`, the viewport pointer update (desktop).
7. OpenXR: `Headset_view::poll_events()` (`xrPollEvent`; the session state
   transitions it applies are read by R), then, when the wait succeeded,
   `Headset_view::update_actions(timing)` (`xrSyncActions`, hand tracking,
   view pose, XR input events); a failure sleeps 250 ms.
   The headset's `Scene_view::Render_view` of the frame (scene root and
   root camera; neither while the headset is not homed in a scene) is
   copied later, by `Headset_view::prepare_render_view()` right after the
   scenes' render settings snapshot, every frame; the headset's
   `Shadow_render_node` and `render_headset()` read it in R.
8. The node-writing fixed steps over the same step list
   (`Headset_view::update_fixed_step`, `Headset_travel_tool::update_fixed_step`,
   `Fly_camera_tool::update_fixed_step`),
   then `App_scenes::after_physics_simulation_steps` (pause / resume edge,
   queued body activations, body write-back), then under OpenXR
   `Headset_view::update_poses()`: the root camera (eye frustum, cull
   planes, PVS query box), the controller hover ray and the controller
   nodes from the camera root the fixed steps just moved. The render phase
   poses the eye cameras from the same camera root, so everything the
   frame shows agrees with the eyes; posing before the fixed steps made
   the controllers and the hotbar trail the eyes by one frame while
   moving.
9. ImGui events, `Commands::tick`, `Mcp_server::process_queued_requests`,
   network update, hotbar rebuild (the slots the windows requested in the
   previous M3; the windows themselves draw in M3, below); on rendered
   frames `Thumbnails::update`, which
   renders the material and brush previews the windows requested into the
   upload command buffer (the ImGui hosts sample them after the GPU edge);
   hover info.
10. `Operation_stack::update`, geometry graph and texture graph evaluation,
    closed editor windows, `Asset_manager::flush_pending_removals`,
    `App_message_bus::update`, async task purge, scene-close leak watches,
    `Fly_camera_tool::on_frame_end`.
11. The lightmap commit work (`lightmap_commit_phase()`): the partition
    commit (`Lightmap_partitioner::update`), the Lightmap window's deferred
    requests (`Lightmap_window::update`) and the streamer reload after an
    offline bake (`doc/editor/lightmap_baking.md` section 3a "Frame phases").
12. The resize request and window size go into the packet.
13. Layout nodes, scene view and headset transforms, hotbar placement,
    display color rebuilds, `App_scenes::flush_curve_changes` (whose
    subscribers regenerate curve-driven meshes such as stairs layouts), draw
    mode proxy rebuilds, `App_scenes::flush_draw_lists`, then
    `Mesh_memory::flush` and `Mesh_memory::begin_draw_prepare`: every mesh
    built so far in the frame has its upload recorded before any step below
    prepares draws (`doc/erhe/mesh_memory.md` "Upload order").
    Rendered frames: `Scene_views::prepare_render`, every
    viewport's `Viewport_scene_view::prepare_render`: it fills the view's
    render state copy of the frame (`Viewport_render_state`,
    `scene/viewport_render_state.hpp`: scene root and camera as strong
    references, viewport, shader debug, hover flag, pointer position, pick
    probe, the Debug Visualizations shadow texel toggle and
    `Weight_display`'s joint weight ramp inputs) and the `Scene_view`
    render view copy of the frame (`Scene_view::Render_view`: scene root,
    camera, shadow fit override camera, viewport config and camera
    viewport; `get_render_scene_root()`, `get_render_camera()` as
    `erhe::scene::Camera_snapshot`, `get_render_config()`), then the
    `render_scene_view` message, `Tools::render_viewport_tools` and
    `App_rendering::render_viewport_renderables` (the CPU phase, no
    encoder) record the view's lines and labels into one debug / text
    renderer frame slot, which the render state names, and the grid tool
    records the view's grid into it (`Viewport_scene_view::record_grid`;
    the grid composition pass draws each view's own grid). Both copies
    exist once per frame in flight, indexed by the role-keyed
    `Device::get_frame_index()`: the prepare phase fills the copy of the
    frame it prepares, the render phase reads the copy of the frame it
    renders (`Viewport_scene_view::get_render_state(frame_index)`; the
    `Scene_view` getters key by the calling role's frame; both verify that
    the frame copied the view). The render state also carries the view node's enabled flag
    as the prepare phase saw it: the composition is prepared, and the render
    phase renders the view, only when it was enabled then (the Viewport
    window sets the flag while it draws, after the prepare phase; step 15's
    `Rendergraph::prepare_frame` copies it for the rendergraph). `Scene_image_view` copies its camera at the request and
    publishes that copy, with the frame's scene root, in its
    `prepare_composition`; the headset copies its render view in its own
    render phase update. The render phase reads the copies: its
    `Render_context::camera` is null, `camera_snapshot` is the copy,
    `Render_context::scene_root` is the copy's scene root (R reads no
    `Scene_view::get_scene_root()`) and `Render_context::render_state` the
    viewport's render state; the tools' CPU phase has both. The tools
    therefore see this frame's transforms, hover and selection, and the
    debug visualizations that read a shadow node's light projections see
    the previous frame's. Then material set updates: every scene root's
    forward and draw-list set updates once, written or clean, which
    publishes the buffer copy and texture heap the render phase of this
    frame binds (`doc/erhe/draw_list_material_set.md` D9).
    Before the tools record: the render settings snapshot. `Render_settings`
    (`renderers/render_settings.hpp`, `App_context::render_settings`) copies
    the editor settings sections and graphics settings the render phase
    reads (sky, shadow frustum fit, selection outline, render style
    appearances, debug visualizations style, DDGI, radiance cascades and
    ray trace configs, content edge lines, exclude unlit, indirect diffuse source, the graphics
    preset, use draw lists, headlight when unlit, sky enabled) into the
    copy of the frame being prepared: `Render_settings_frames` (owned by
    `Editor`) holds one copy per frame in flight. `App_context::
    render_settings` (`Render_settings_access`) resolves to the calling
    role's copy at each access: the dedicated render thread reads the copy
    of the frame it renders (role-keyed `Device::get_frame_index()`,
    verified to be the frame that filled it), the main thread the latest
    snapshot (M1 and M2 before the snapshot the previous frame's, M2 after
    it and M3 this frame's; in inline mode R runs on the main thread right
    after its own M2, so the latest is its frame's). The DDGI, radiance
    cascades and ray trace renderers fetch their config sections through it
    at each use and keep no reference into a copy. Every scene
    root copies its own settings into its `Scene_render_settings`
    (`App_scenes::snapshot_render_settings`), which also copies the scene
    facts the render phase reads: the ambient light, whether the light and
    content layers are empty (the shadow node's headlight and early-out
    decisions), the sky's sun direction from the last directional light
    (`Sky_renderer::resolve_sun_direction`), the trace camera, the resolved
    light set (`erhe::scene_renderer::Light_set::resolve` under the
    preset's light count limits, every slot an `erhe::scene::Light_snapshot`
    refreshed each frame) and the posed joints of the scene's skins
    (`erhe::scene_renderer::Joint_poses`; the capture assigns each skin's
    joint slot). Each of the three is one copy per frame in flight, filled
    for the frame being prepared and read by the frame index
    (`Scene_root::get_render_settings(frame_index)`,
    `get_light_set(frame_index)`, `get_render_joint_poses(frame_index)`,
    each verifying that frame filled it): the main thread passes the
    prepare frame (role-keyed `Device::get_frame_index()`), R its render
    frame, so the prepare phase of the next frame never writes what R
    reads. Every frame's light set has its own layout state: a light hook
    (register / unregister / `on_light_changed`, any thread) bumps the
    root's invalidation serial under a mutex, and each set re-resolves its
    layout at its own frame's resolve when the serial moved. The preview
    roots, which the frame loop does not prepare, make the same copies at
    their render entry (`Scene_root::snapshot_preview_render_settings`).
    Beside the snapshot, in this order, each scene root
    gathers the shadow frustum fit's caster and receiver bounds of its
    content layer into the draw list scene's slot for the frame
    (`Scene_root::prepare_shadow_bounds`, under `item_host_mutex`;
    `Draw_list_scene::prepare_shadow_bounds`) and publishes its draw lists
    into the frame's slot (`Scene_root::publish_draw_lists`, under
    `item_host_mutex`; `Draw_list_scene::publish`: the skinned records take
    the joint slots the capture just assigned, then the lists that changed
    since the slot's last publish are copied). The render phase reads the
    copies only (the DDGI, radiance cascades and ray trace renderers fetch
    their config sections from the frame's copy at each use, the content
    wide-line renderer takes the edge-line tent settings from it in
    `set_view_params`; the light projections, light buffer, shadow passes and
    joint buffer read the snapshots, the draw-list shadow path the bounds
    slot, the draw-list draws the published lists), so a window's edit of a live setting,
    light or joint reaches the render phase at the next snapshot, and the
    ImGui phase of step 11g may run while the render phase reads them.
    After every viewport's `prepare_render`, `Id_renderer::begin_frame`
    hands the region scan the tools requested to the prepare frame
    (`has_frame_scan`); step 15 puts it into one view's prepared id pass,
    and the render phase reads it from there. Preview roots outside
    `App_scenes` resolve their light set at their own render entry, and the
    headset still captures its joint poses in R after its own transform
    update (the headset records against poses located in R).
    After the thumbnails, the requests the windows made at ImGui time are
    served: `Material_preview::update` renders the Properties preview,
    `Brdf_slice::update` and `Depth_visualization_window::update` apply
    material, enabled and connections to their render graph nodes and
    request the node's size for the frame
    (`Texture_rendergraph_node::request_size`, one request per frame in
    flight). `prepare_render` copies the view's content render target size
    and MSAA sample count into the frame's `Viewport_render_state`, and
    every shadow node copies its requested configuration, with the render
    settings copy's shadow technique, into the frame's slot
    (`App_rendering::prepare_shadow_render_nodes` ->
    `Shadow_render_node::prepare`; a graphics preset change requests a new
    configuration through `Shadow_render_node::request_configuration`).
    M2 decides, R applies: every resizable GPU object R uses is created,
    replaced and dropped by R only, at the start of the owning node's
    execute - the view's content and overlay render targets
    (`Render_target::reconfigure` / `update`,
    `update_overlay_render_target`) from the frame's render state, the
    BRDF slice and depth visualization targets
    (`Texture_rendergraph_node::apply_requested_size`), the shadow maps and
    their render passes (`reconfigure` with the frame command buffer for
    the layout transitions), and each post-processing pyramid from its
    input texture, which the producer node sized earlier in the same R
    (`Post_processing_node::update_size`; the old pyramid is released at
    the end of `Rendergraph::execute` through `defer_resource`). A window
    that shows such a texture in ImGui passes the node itself as the
    texture reference, resolved when the ImGui host renders in R; the
    ImGui phase does not read these textures.
14. Rendered frames: the lightmap plan (`lightmap_prepare_phase()`): paused
    change detection, `Lightmap_baker::prepare_tick` (into the tick slot of
    the frame being prepared) or the streamer's residency, tile uploads and
    mapping writes, and the lightmap binding
    (`App_rendering::set_lightmap_texture`). Every frame, after it, the
    binding is copied into the packet (`Frame_packet::lightmap_texture`),
    and so is the Ray Trace window's switch
    (`Frame_packet::ray_trace_enabled`).
15. Rendered frames, the last step that reads the scene: the composition of
    every view that draws the composer in R
    (`App_rendering::prepare_composition`: each viewport and each live
    `Scene_image_view`, under its scene root's `item_host_mutex`). For
    every composition pass the view draws, `Composition_pass::prepare`
    evaluates the gating (`enabled`, the `is_enabled` predicate, the view's
    render style, the wide-line and draw-list routing, the primitive
    settings, with the selection outline pulse at the packet's host time)
    and, for a pass on the bucket path, `Forward_renderer::prepare` buckets
    its meshes and writes their complete primitive records and draw
    commands (`erhe::scene_renderer::Render_bucket_snapshot`); the sky
    pass parameters for the view's scene are set first
    (`App_rendering::update_sky_parameters`), and the grid and sky
    parameters are copied with the pass. The result goes into the view's
    `Composer_frame_slots` slot of the frame in flight, together with the
    view's id pass when the view renders one (hovered, a region scan
    pending since `Id_renderer::begin_frame`, or a pick probe armed;
    `App_rendering::prepare_id` -> `Id_renderer::prepare`: records, draw
    commands, the id range table and the region scan; the first view that
    prepares an id pass claims the scan with `Id_renderer::take_frame_scan`,
    so the scan is drawn once per frame, and R gates the scan on the
    prepared pass's `scan`, never on the renderer) and the edge-line feed of the view's
    wide-line passes (`Viewport_scene_view::prepare_wide_line_feed`: the
    selection outline, edge line, translucent outline and ghost edge line
    passes, gated as they draw, each mesh through
    `Content_wide_line_renderer::prepare_mesh` into the slot's
    `Content_wide_line_feed`; R queues it with `add_feed`, runs the compute
    pre-pass and draws). Then every shadow node prepares its
    bucket path casters when the draw-list gate is off
    (`Shadow_render_node::prepare_casters` -> `Shadow_renderer::prepare`,
    into the node's slot of the frame in flight; the pass variant bits are
    ORed in per pass in R). It runs last
    because the records carry the forward material set slots
    (`update_material_sets`), the lightmap uv transforms (step 14) and
    every transform, flag and mesh this M2 changed. R draws the slot
    (`Composer::render` with `Render_context::composer_prepared`, which
    verifies the slot's frame): it reads no pass gating state and, on the
    bucket path, no `Mesh`, `Node`, `Primitive` or `Material`; it applies
    only the environment shader-key axes it owns (light counts, shadow
    axes, multiview count, DDGI). The previews, which render in M2, and
    the headset, which renders in R (`doc/editor/render_thread.md` section 2.2),
    prepare each pass where they render (`Composition_pass::render_immediate`;
    the headset's pick pass, `Id_renderer::render_immediate`).
    Then, still on rendered frames, `Rendergraph::prepare_frame`
    (`doc/erhe/rendergraph.md`): every enabled node's
    `prepare_rendergraph_node` hook copies what its execute reads into the
    node's slot of the frame (`Post_processing_node`: the
    `Post_processing_parameters` the Post Processing window edits;
    `Brdf_slice_rendergraph_node`: the material and the Properties window's
    phi / incident phi, and its own material set's sync, record write and
    publish, with the material's slot; `Scene_image_readback_node`:
    disables the capture chain once a render phase recorded its readback,
    which with pipelining the prepare phase may learn one frame late, so the
    chain runs once more and that frame's readback node records nothing),
    then the node list (in execution order) is copied into the frame's
    slot and every node's active flag (enabled, and feeding an active
    consumer or none; `doc/erhe/rendergraph.md` "Active Nodes") and
    connections into its record of the frame. `Rendergraph::execute` runs
    the nodes of its frame's slot active in their records, without the graph mutex; an
    enable or disable from the ImGui phase (the Viewport window,
    `Quad_view::set_visible`), a new node or connection reaches the next
    frame, and a node released while a frame not yet rendered names it is
    destroyed once that frame is rendered (`doc/erhe/rendergraph.md` "Node
    lifetime"); its release hook (`Rendergraph_node::on_released`) removes
    it at once from the registries a prepare or ImGui phase iterates (an
    `Imgui_host` from `Imgui_renderer`'s hosts, a `Scene_image_view` from
    `App_rendering`'s views). The slots are `Prepared_frame_values<T>`
    (`renderers/prepared_frame_values.hpp`), the M2 -> R counterpart of
    `Render_frame_results`.
16. Every frame, hidden ones included, when the device supports ray
    queries: each scene root's `Ray_trace_scene` is brought up to date and
    published into the frame's slot
    (`App_scenes::prepare_ray_trace_scenes` ->
    `Scene_root::prepare_ray_trace_scene`, under `item_host_mutex`; see
    [`raytrace.md`](raytrace.md) "Ray_trace_scene"). It follows
    `update_material_sets` because the instance records carry forward set
    slots. R's ray trace, DDGI and radiance cascades consumers read only the
    slot.
17. `Mesh_memory::end_draw_prepare`; the upload command buffer ends and
    `current_command_buffer` is reset to null.

`frame()` then sets the main phase to `none` and kicks R (with pipelining
the kick first joins R of the previous frame).

**M3**, in order: `Hover_tool::reset_item_tree_hover`, then
`Imgui_windows::begin_frame` (with the packet's device frame index),
`draw_imgui_windows` and `end_frame` for every host (which copies each
host's draw data into the slot of that device frame,
`Imgui_host::copy_draw_data`), then the editor settings autosave. Windows
that show textures R creates or replaces pass a reference R resolves
(`Rendergraph_node`, `Post_processing_node_texture_reference`, the Render
Graph window's per-output references, and `Render_texture_reference`
(`renderers/render_texture_reference.hpp`) for the DDGI atlases, the
radiance cascades atlas preview and the ray trace output) and size them
from what R published last (`Post_processing_node::get_pyramid_info`, the
size a reference resolved last, the DDGI and radiance cascades
`Rendered_state` and `Ray_trace_renderer::Rendered_output`), a
one-frame-late copy. The Lightmap Texture window and the Properties
window's texture preview show textures the main thread creates (the baker's
atlas and G-buffer in M2, content library textures), which R reaches only
through the copies M2 makes for it (the lightmap tick slot, the packet's
atlas binding), so they pass the texture itself. `current_command_buffer` is null and
`Thread_roles::assert_command_recording_allowed` refuses the main thread in
this phase, so a window that still records GPU work aborts instead of racing
R; the deferral rules are in `doc/editor/coding_rules.md` "ImGui-time work".

**R**, in order:

1. OpenXR: `Headset_view::begin_frame(timing)` (`xrBeginFrame` with the
   packet's `Frame_timing`). The frame command buffer comes from the render
   slot (thread slot 2); the render role's device frame is the packet's,
   which R verifies. The FR5 present-wait clamp (`present_wait_clamp()`,
   `Device::wait_for_displayed_frame` with the packet's present-wait id),
   then, unless the window is hidden or OpenXR owns the display,
   `wait_for_swapchain` on the frame command buffer. Both run here because
   `VkSwapchainKHR` is host-synchronized in `vkWaitForPresentKHR`,
   `vkAcquireNextImageKHR` and `vkQueuePresentKHR`, and R owns the
   swapchain. A failed wait (no swapchain image: an Android surface between
   background and foreground) makes the frame a non-rendered one: no
   acquire, rendergraph or present; the uploads and the frame command
   buffer are still submitted device-only, the frame slots released and
   the device frame ended, and the `Frame_result` reports `no_swapchain`.
   Then `Device::set_present_target_time` with the
   packet's FR3 target and holdback deadline, so the device fields the
   present path reads are written by R only.
2. RenderDoc capture start (when requested).
3. The frame command buffer begins; the upload command buffer gets a GPU edge
   to it (`signal_gpu_completion_to` / `wait_for_gpu_completion_signal`) and
   is submitted first, device-only. Under OpenXR the frame command buffer is
   the one `Xr_session::render_frame*()` chains its view command buffers
   after, so the edge covers them too.
4. The render-phase host time is published from the packet
   (`App_context::render_phase_host_system_time_ns`, read by the selection
   outline pulse), then the shader monitor update. Before the frame command
   buffer is taken, the packet's lightmap binding and ray trace switch go
   to their renderers (`Forward_renderer::set_lightmap_texture`,
   `Ray_trace_renderer::set_render_enabled`).
5. Desktop: `begin_swapchain` (acquire).
6. `apply_frame_settings()` of the DDGI and radiance cascades renderers:
   the source selection and the merge mode of the frame's
   `Render_settings` copy are applied to the render-phase state (a producer
   deselected since the previous frame releases its textures; the change
   reaches R only as the frame's copy, so each compares it with what the
   previous frame applied). Then the radiance cascades and DDGI ticks,
   publication of the indirect
   diffuse field, the irradiance query, the recording of the lightmap tick
   slot M2 filled for this frame (`Lightmap_baker::record_tick`).
7. `Rendergraph::execute`: viewports (the debug renderer compute of the
   slots recorded in M2, the scene, the renderables' encoder phase, the
   slot's lines and text), shadow nodes, ImGui hosts (each waits for M3's
   draw data first, `draw_data_wait` in the phase log, runs the queued
   ImGui texture requests and draws its copy of the frame; the window host's
   swapchain render pass was sized from the packet's window size right
   after `begin_swapchain`) and the headset node,
   which records its own tools in R, renders the views, submits their
   command buffers and calls `xrEndFrame`. Then `Debug_renderer::release_frames`
   and `Text_renderer::release_frames` release the frame being rendered:
   both renderers keep their slots and prints once per frame in flight,
   keyed by the role-keyed `Device::get_frame_index()`, so the prepare
   phase of the next frame records into another copy.
8. `Imgui_renderer::next_frame`, `Headset_view::end_frame` (action change
   flags), `Id_renderer::next_frame`.
9. The frame command buffer ends and is submitted (with the implicit present
   on the desktop); under OpenXR `render_frame*()` has submitted it already.
10. `Device::end_frame(frame_id)` with the packet's device frame id; a
    failure aborts (`ERHE_VERIFY`) on the thread
    running R.
11. RenderDoc capture end, "Main loop: completed frame N" for frames 1 to
    12 (`log_startup`; run scripts wait for frame 12), and at frame 12 the
    `Startup builds: ...` line (`doc/erhe/graphics.md` "Build statistics").
    The frame log entries are taken at the join (above), not here.

R records into the frame command buffer, which it passes explicitly
(the DDGI / radiance cascades ticks, `Lightmap_baker::record_tick`, the
rendergraph). It does not read
`App_context::current_command_buffer`, which belongs to the main thread
(the upload command buffer during M2, null otherwise; M1 asserts null).

**The handoff** is `Render_thread` (`render_thread.hpp`). `Frame_packet` is
fixed-size, owned by `Editor` and rewritten each frame: frame number,
device frame id, FR4 display advance, FR3 target and holdback deadline, FR5
present-wait id, host times, the fixed-step dt sum, the OpenXR
`Frame_timing`, the upload command buffer, `should_render`, the
`Frame_begin_info` (resize request), the window size, the lightmap
atlas binding, which R hands to the forward renderer
(`Forward_renderer::set_lightmap_texture`) before it takes its frame command
buffer, and the ray trace switch (`Ray_trace_renderer::set_render_enabled`).
`kick()` copies it, so the next frame rewrites the editor's copy while
R renders. The `Frame_result` of a frame comes back at its join, from
`join()` (serial: at the end of M1; pipelining: right before the next
`kick()`; both after the frame loop): the device frame id R
rendered, R's duration, its
`wait_for_swapchain` and `begin_swapchain` times, its draw data wait, the
handoff latencies (kick to R's start; the later of R's end and the start of
the main thread's wait to the join), the join wait's begin and end,
`no_swapchain` and the sky LUT readiness. One mutex and three
condition variables carry the handoff (kick, done, draw data published). An exception in R is logged on `editor.frame` with the frame
number and rethrown on the render thread.

**Mode.** `threading.render_thread` in the editor settings picks the mode at
startup: `dedicated_thread` (the default) runs R on a thread owned by
`Render_thread`, which publishes itself as the render role before the
constructor returns and is named "Render thread" in Tracy;
`inline_main_thread` runs R on the main thread inside `kick()`, and the join
returns at once. `ERHE_RENDER_THREAD=0|1` overrides the setting (0 inline, 1
dedicated). The OpenGL and null graphics backends always run inline. The
startup log names the mode and its source ("Render thread mode: ..."); the
mode is fixed for the session. `threading.imgui_overlap` (default on;
`ERHE_IMGUI_OVERLAP=0|1` overrides it) runs M3 after the kick with a
dedicated render thread; the startup log names it ("ImGui overlap: ...").
`threading.frame_pipelining` (default on; `ERHE_FRAME_PIPELINING=0|1`
overrides it) selects the pipelined schedule; it is forced off without a
dedicated render thread (the OpenGL and null backends, or
`inline_main_thread`) and with an OpenXR headset, whose path still prepares
and renders its views in R from live state (`doc/editor/render_thread.md`
section 2.2); the startup log names it ("Frame pipelining: ..."). Off keeps the
serial schedule for bisecting. The XR view command buffers come from the
render slot (`Xr_session::set_command_buffer_thread_slot`, set at the end of
the constructor; the init pump before it records on slot 0).

**R reads per-frame copies only.** Every value R reads that a main-thread
phase writes reaches it as a copy made for its frame: a `Frame_packet`
field, a per-frame-in-flight slot keyed by the role-keyed
`Device::get_frame_index()` (`Render_settings_frames`,
`Viewport_render_state`, `Scene_view::Render_view`, the scene root's
render settings, light set and joint poses, the draw list, bucket, shadow
bounds, ray trace scene, lightmap tick and composer slots, the debug and
text renderer frames, the rendergraph nodes' enabled flags and
`Prepared_frame_values` slots), or a value R itself owns. The main thread
therefore edits these live, in any of its phases, and the edit reaches the
next frame the prepare phase copies: the editor settings
(`Editor_settings_config`: render styles, debug visualizations style,
content edge lines, DDGI / radiance cascades / ray trace configs, the
indirect diffuse source, the radiance cascades merge mode), the graphics
settings, scenes, lights, cameras and materials (through the M2
snapshots and publishes), a rendergraph node's enabled flag
(`Rendergraph_node::set_enabled`), the post-processing parameters, the
BRDF slice angles and material, the ray trace switch, the lightmap
sampling mode (`Render_settings::lightmap_bicubic_sampling`, copied into the
`Indirect_light_binding` the forward passes read at the start of R), the scene the
indirect diffuse ticks run on (`Frame_packet::indirect_diffuse_scene_root`,
from `App_scenes::get_single_scene_root`), the rendergraph's node list and
connections, the debug renderer's line bias
margin and anti-aliasing (copied at the first `begin_frame` of a device
frame), and the requests the render phase takes under a mutex
(`Ddgi_renderer::request_probe_states`,
`Radiance_cascades_renderer::request_preview`). `Id_renderer::
covers_all_meshes` is fixed at construction. Still read live from R:
the headset path, which prepares and renders in R
(`Composition_pass::render_immediate` with the live `Material_set` slot
table and pass predicates, the tool recording, the hover entries; a
debug renderer frame the headset claims in R copies the live line
settings there).

**MCP diagnostics that read R's output** hand the request to R and read the
answer R recorded once its frame has retired on the GPU, across MCP passes
(the request defers until then); the request state each shares with R is
under a mutex, since with pipelining R records while M2 runs the MCP
requests: `render_scene_image` (`Scene_image_readback_node` owns the
readback buffer and the record of what R copied, with the view's shadow
results of that frame; a node retired after its capture was abandoned
touches nothing destroyed), `set_ray_trace` `save_path`
(`Ray_trace_renderer::request_output_readback`, recorded after the
rendergraph by `record_output_readback`), the irradiance and reference
queries (`Ddgi_renderer`) and the radiance cascades texel copy. Their
argument checks read the last rendered frame's `Rendered_state`, not the
renderers' live state. `capture_screenshot` reads the composited image of
the newest frame that has ended (`Device_impl::is_frame_ended`; headless:
the emulated swapchain records which frame composited which image;
windowed: an armed capture is collected only after its frame ended, and no
capture is re-armed while one waits to be collected).

**Whole-image id capture** (`get_visible_entries`; `scene/scene_id_capture.*`)
is the exact from-point visibility oracle of [pvs.md](pvs.md): the
set of mesh primitives with at least one pixel in the id image of an explicit
camera pose. A request creates one `Scene_id_capture_node`, a rendergraph
node with no links that owns its id color (`format_8_vec4_unorm`, cleared to
id 0) and depth targets of the request's size, its render pass, the camera
copy taken at the request, one `Id_pass_prepared` per frame in flight and the
record. While nothing is recorded, its prepare hook (M2) fills the frame's
slot through `Id_renderer::prepare` (all meshes of the content layer, or also
the rendertarget and bone layers with `scene_only` false; no region scan)
under the scene's `item_host_mutex`, and once a record exists it disables
itself. Its execute (R) draws the frame's prepared pass over the whole
target through `Id_renderer::render_image` (the caller's render pass, full
viewport and scissor, no pick readback) and records the copy of the whole
color target with the pass's id range table, once. The main thread decodes
the image when that frame has retired: each pixel's 32-bit id resolves
through the copied range table to (mesh, primitive), counted per entry. The
capture uses neither the viewport windows nor the pick framebuffer and
region scan of `Id_renderer`, so the same pose returns the same set every
time (`scripts/visible_entries_check.py` is the gate). A capture that is
complete can be re-armed with another camera (`Scene_id_capture::rearm`):
the record returns to rendering under the node's mutex, the node is enabled
again and its targets and frame slots are reused; the PVS sampled bake
(`Pvs_baker`) cycles its captures that way.

**Thread ownership asserts** (`Thread_roles`, no-ops until the roles are set):
the render thread in `r_render` for `Rendergraph::execute`,
`Draw_list_scene::draw_color` / `draw_shadow` / `get_shadow_bounds`,
`Imgui_renderer::render_draw_data`, `Headset_view::render_headset`,
`Xr_session::begin_frame` / `render_frame*` / `end_frame` and
`Lightmap_baker::record_tick`; the main thread in
`m2_prepare` (or outside a frame) for `Draw_list_scene::flush_pending` /
`prepare_shadow_bounds`,
`Imgui_windows::begin_frame`, `Operation_stack::update`,
`App_message_bus::update`, `Scene_root::set_physics_simulation_running` /
`apply_queued_body_activations` / `after_physics_simulation_steps`,
`Lightmap_partitioner::update` / `commit_prepare`, `Lightmap_window::update`,
`Lightmap_baker::prepare_tick` / `monitor_paused_scene` / `publish_regions`
and `Lightmap_streamer::update` / `reapply_regions` (and its mapping writes);
the main
thread in `m1_overlap` (or outside a frame) for `Xr_session::wait_frame`; and
no command buffer on the main thread in `m1_overlap`
(`Device::get_command_buffer`). The main thread sets the main phase at the
edges of M1 and M2; `frame_render_phase()` sets the render phase from the
thread that runs it.

**Phase timing.** Every 60 frames `editor.frame` logs `Phase timing (us/frame,
avg of 60 frames)`, averages per frame of: `M1`; `frame_start_wait`
(`Device::wait_for_frame_start` plus the frame pacing steps and their
waits, run by `start_frame()` before `run()`'s poll, so outside M1 unless
`frame()` makes its own frame start); `M2`, which includes `slot_acquire`
(`Device::acquire_frame_slot` alone) and is the sum of six consecutive terms
(`start`: input dispatch and slot acquire; `upload`: scene commit flush and the asset and texture file load
ticks; `sim`: animations, pointer, OpenXR poll and actions, node fixed steps
and physics write-back; `imgui`: ImGui events, commands, MCP, network, ImGui
windows and settings autosave; `update`: hover, operations, graphs, message
bus and lightmap commit; `scene`: mesh memory flush, layout, transforms,
hotbar, draw list flush, material sets and lightmap prepare); `R`; `swapchain`
(`wait_for_swapchain` plus `begin_swapchain`, both in R); `join_wait`, the
main thread's time blocked joining R of the previous frame (in `join()` at
the end of M1, or inside the kick with pipelining; R minus `join_wait` is
the part of R that overlapped the main thread); `handoff`, the kick and join
latencies; and `full tick`, from the start of the frame start
(`frame_start_wait`) through `run()`'s `poll_events` wait to the end of
`frame()` (the kick, or M3 after it with the ImGui overlap): the main loop
period; and `workers fg` / `bg`, the busy workers of the foreground and the
background executor ("Worker executors"), sampled once per tick at its end
and averaged. With pipelining the R terms of a line belong to the frames joined
in that interval, one frame behind the main thread's terms. The
`poll_events` wait is in no term but the full tick.

**Benchmark mode.** With `--benchmark <file>` (`Benchmark_driver`,
`src/editor/benchmark_driver.{hpp,cpp}`) the end of `frame()` also hands
the frame's phase terms (the per-frame deltas of the accumulators above)
and its wall time to the driver, `start_frame()` takes the frame's
simulation advance from the driver instead of the pacer, and M1 sets the
headset's head pose from the driver's camera path before `xrWaitFrame`;
the 60-frame log line is unchanged. The mode, its phases, determinism
rules and report are specified in `doc/plans/quest_performance.md`
"Benchmark mode"; running it on the Quest is in `doc/agents/quest.md`
"Benchmark runs". A benchmark run compiles optimized SPIR-V
(`Graphics_config::spirv_optimization`, doc/erhe/graphics.md "SPIR-V
optimization") unless `ERHE_SPIRV_OPTIMIZATION=0` turns it off.

**Shader variant browser.** `--shader-variant-browser <directory>` records
every shader program the session compiles into an HTML browser in that
directory (doc/erhe/graphics.md "Shader variant browser"): open
`<directory>/index.html`. A recording session records every variant the
session uses, from the `spirv_cache/` records of cached programs and by
compiling the others: open the scenes whose costs you want before quitting. After the run,
`py -3 scripts/shader_analytics.py <directory>` adds Arm Mali Offline
Compiler cycle, register, occupancy and spill reports and PowerVR
profiling compiler cycle, instruction and register reports per variant to
the same pages (doc/erhe/graphics.md "Mali analytics", "PowerVR
analytics").

Recording into a directory clears what an earlier recording left there
(analytics included), so run `scripts/shader_analytics.py` after each
recording run; program ids are stable across sessions. The shader cost
overdraw modes do not need a recording: a desktop editor analyzes every
program it builds in the background (doc/editor/shader_analytics.md;
`--no-shader-analytics` turns it off, the Android behavior).
`--shader-analytics <directory>` additionally loads a recording's
`analytics.js` at startup, read before a recording into the same
directory clears it.

The Shader Variants window (`Shader_variants_window`, developer menu) shows
the same browser inside the editor: it reads a browser directory -
`variants/manifest.json`, the per stage sources and modules, `analytics.js`
and `fragments.js` - by default the one this session records into; another
recorded directory opens from the path field (Session returns to the
session's). In a session that records nothing, the window shows this
session's programs from their SPIR-V cache records with the path field
empty, and analyzes them itself: selecting a program analyzes it, Analyze
all analyzes every program (`doc/editor/shader_analytics.md` "Session
programs"). The table has the HTML index's columns, variant key slots,
analytics and fragments column groups, summary line, all-words filter and
sorting (the `#` column is the recording order; the program pane names the
stable id); selecting a row shows the program pane with its stage sizes and
the Shader key, Sources, SPIR-V before / after optimization and per core
analytics tabs (the active tab stays across programs; Both / Table / Program
collapse the panes). Above the column headers a group row labels each run
of adjacent columns of one analytics core ("Mali G310",
"PowerVR BXM-8-256") or of the fragments group, following column order and
horizontal scrolling; right-clicking it opens a checkbox per vendor (all on
by default, for the session) that hides or shows every column of that
vendor, its fragments estimate columns included. Both header rows and the
`#`, Program, Path, State and Variant key columns stay frozen. A counts line
names the shader variant path in effect and the variant cache's counts, and
Path and State show, for a program of the cache, the shader its entry draws
with and the entry's state (`generic` / `built` for a generic shader, `-` for
any other program); both are read from the cache as they are drawn
(`doc/erhe/shader_variants.md` "Observation"). The SPIR-V disassembly is made from the `.spv` files
when a program is selected; included files are read from their paths then.
The window reloads its directory when the report records a program
(`Shader_variant_report::set_add_callback()`), when `capture_fragment_invocations`
writes `fragments.js` there, and on Reload (after `scripts/shader_analytics.py`).

**Watchdog and shutdown.** The main-loop stall watchdog
(`doc/agents/debugging.md` "Main-loop stall watchdog") watches while
`m_in_tick` is set: from M1 start to the end of `frame()`, the kick's wait
for R included. It keeps the main and render roles' phases apart, so with
pipelining it names main in M2(N+1) and render in R(N). `~Editor` stops the watchdog,
joins a frame still outstanding (`run()` left by an exception), calls
`Render_thread::stop()` (which ends the dedicated thread), and only then
quiesces the GPU (`wait_idle()`) and destroys the parts.

## Key Subsystems and Interactions

### App_context (Service Locator)

`App_context` is a plain struct of raw pointers to all major subsystems. It is filled after construction and passed by reference to subsystems that need cross-cutting access. This is the central wiring mechanism -- subsystems do not hold direct references to each other at construction time but look them up through `App_context`.

### App_message_bus (Event System)

`App_message_bus` holds typed `erhe::message_bus::Message_bus` instances for decoupled communication. Messages include:
- `Selection_message` -- selection changed
- `Hover_scene_view_message` -- pointer entered/left a scene view
- `Hover_mesh_message` -- pointer hovers over a mesh
- `Graphics_settings_message` -- graphics preset changed
- `Node_touched_message` -- a node's transform was modified
- `Load_scene_file_message` -- scene lifecycle
- `Tool_select_message` -- active tool changed
- `Render_scene_view_message` -- scene view rendering requested

Messages can be synchronous (`sync_only`), queued (`queue_only`), or both. Queued messages are flushed once per frame via `App_message_bus::update()`.

### Scene (`scene/`)

`Scene_root` owns an `erhe::scene::Scene`, physics world, raytrace scene, mesh layers, and a `Content_library`. Multiple `Scene_root` instances are managed by `App_scenes`. `Scene_view` is the abstract base for anything that looks at a scene (camera + hover state). `Viewport_scene_view` is the concrete implementation that renders into the render graph.

### Operations (`operations/`)

Undo/redo system. `Operation` is the abstract base with `execute()` and `undo()`. `Operation_stack` queues operations and executes them during `update()`. Concrete operations include geometry operations (Catmull-Clark, Conway operators, CSG), item insert/remove, transform changes, and material changes. `Mesh_operation` is the base for geometry-modifying operations.

### Tools (`tools/`)

`Tool` extends `Command_host` with priority-based activation, viewport rendering, and tool properties. `Tools` manages the collection and priority system. The currently active ("priority") tool gets highest input priority. Tools include:
- `Fly_camera_tool` -- camera navigation (WASD + mouse)
- `Selection_tool` -- click-to-select
- `Brush_tool` -- place brushes on surfaces
- `Physics_tool` -- drag physics objects
- `Transform_tool` -- gizmo-based translate/rotate/scale (delegates to `Move_tool`, `Rotate_tool`, `Scale_tool`)
- `Paint_tool`, `Material_paint_tool` -- vertex/material painting
- `Hover_tool` -- displays hover information
- `Create` -- create new primitives (sphere, box, torus, cone)
- `Grid_tool` -- configurable grid display

### Rendergraph (`rendergraph/`)

Editor-specific render graph nodes:
- `Viewport_scene_view` -- renders scene content (also a `Texture_rendergraph_node`)
- `Shadow_render_node` -- renders shadow maps
- `Post_processing_node` -- bloom/tonemap post-processing

### Renderers (`renderers/`)

- `Programs` -- loads and manages all shader programs and debug visualization variants
- `Mesh_memory` -- GPU buffer allocation for vertex/index data
- `Id_renderer` -- GPU-based object picking via ID buffer
- `Composer` -- composites multiple render passes for final output

### Content Library (`content_library/`)

`Content_library` is a tree structure (`Content_library_node` extends `Hierarchy`) that organizes materials, brushes, animations, skins, and textures. Each scene has its own content library. Supports drag-and-drop in the UI.

### Windows (`windows/`)

`Dependency_property_rows` (`windows/dependency_property_rows.*`) draws the registered erhe::property properties of the inspected item(s) inside the Properties window: one widget per property type shaped by the property's `Property_ui` metadata, mixed-value display for multi-selection, "Reset to default", Copy / Paste Properties (the bag lives in `Clipboard`, with the name of the item it came from), Paste Properties as Style / Clear Style (the item's style layer, doc/erhe/property_system.md D25, through `Style_set_operation`), and undo through `Property_set_operation` / `Property_set_apply_operation` - one operation per completed drag. `App_context::on_item_property_changed` maps a property's consequence flags to editor actions (draw-list rebuild, asset dirtying) after every such write. A `Property_ui::logarithmic` slider draws with `ImGuiSliderFlags_Logarithmic` (light range / intensity, camera near / far, D20). A property driven by an expression (D22) shows its formula text in place of the widget (`=` label prefix, red frame and tooltip while it cannot be evaluated; commit on Enter or deactivation), and the context menu offers "Edit as expression" / "Remove expression". Migrated items whose rows come from here: `Material` (section 4.1), `Node` transform (4.2), `Light` (4.3, `light_properties` keeps only the derived flux, blackbody and zero-range rows; light-set re-resolve is the Light property callback, not the row) and `Camera` (4.4, `camera_properties` is gone). See doc/erhe/property_system.md D11-D12.

ImGui window implementations:
- `Viewport_window` -- hosts a `Viewport_scene_view` in an ImGui window
- `Viewport_context_menu` -- a right click in a viewport opens the Hierarchy row menu for the selection or the hovered item (`doc/editor/windows.md` "Viewport context menu")
- `Properties` -- inspects selected item properties (camera, light, mesh, material, etc.)
- `Settings_window` -- application settings
- `Item_tree_window` -- tree view of scene hierarchy or content library. A row's context menu holds the item callbacks (`add_item_context_menu_callback`) and the clipboard / rename / delete entries; the empty area's menu holds only the root callbacks (`add_root_context_menu_callback`; the Hierarchy registers Create, under the scene root) and Paste when the root is a prim, and does not open when it would be empty (Asset Browser)
- `Viewport_config_window`, `Scene_view_config_window` -- viewport settings

### Config (`config/`)

Per-library configuration structs are loaded from individual JSON files in `config/editor/` (e.g. `config/editor/erhe_graphics.json`, `config/editor/window.json`). Configuration structs are code-generated (via `erhe_codegen`) into `config/generated/`. Where the editor reads and writes its files: `doc/editor/config.md` "Files".

### Additional Subsystems

- `brushes/` -- `Brush` (parametric shape template) and `Brush_tool` (places brushes)
- `physics/` -- `Physics_tool` (drag/push/pull), `Physics_window` (settings UI), collision shape generation
- `create/` -- `Create` tool and shape generators (box, cone, torus, UV sphere)
- `parsers/` -- glTF, Wavefront OBJ, Geogram, and JSON polyhedra importers
- `assets/` -- `Asset_manager` (identity, ownership, registry: `doc/editor/asset_manager.md`) and the asynchronous load tasks (`doc/editor/async_asset_loading.md`)
- `graphics/` -- `Icon_set` (icon atlas), `Thumbnails` (material/brush previews; a slot observes the item's properties and re-renders when one changes, `doc/erhe/property_system.md` D21), gradients
- `transform/` -- Transform gizmo system (`Transform_tool` + `Move_tool`, `Rotate_tool`, `Scale_tool`)
- `xr/` -- OpenXR headset view, hand tracking, controller visualization
- `grid/` -- Grid display and snapping
- `preview/` -- Material and brush preview renderers
- `animation/` -- Animation timeline / curve graph editor (Animation_window), playback per scene (Scene_animation), keying
  - Keyframing (`animation_keying.hpp`): described under "Keyframing" below.
  - The Animation window's timeline strip (between the transport row and the curve editor) scrubs the playhead of the scene the window shows, has editable start / end time fields, and draws key markers whose source is chosen by the "Marks" combo: selected objects (default), active animation, or the channels shown in the curve editor.
  - Keying toolbar: the Autokey mode combo (`Autokey_mode` off / modified / all, one mode for the editor, held by `Animation_window` for the session, tinted red while armed), T / R / S path toggles, "+ Key" and "- Key" for the active scene's selected nodes at the current time. "+ Key" in a scene that has no edit target ("Keyframing" below) creates an animation in its content library and targets it, in the same undo compound.
  - Autokey: `Transform_tool::record_transform_operation()` hands the changed transform components of the edited nodes to `make_autokey_operation()` and joins the operation it returns to the transform's `Compound_operation`, so one undo reverts both ("Keyframing" below).
- `developer/` -- Developer-only windows (clipboard, commands, composer, rendergraph, etc.)
- `experiments/` -- Experimental features (gradient editor, network, sheet)
- Mesh modeling (experimental; `tools/mesh_component_selection_tool.*`, `transform/mesh_component_transform.*`) -- the modal topology tools in a mesh component mode (loop cut): preview, topology step, chained slide, one undo entry. Described in `doc/editor/mesh_modeling.md`; component selection in `doc/editor/mesh_component_selection.md`
- Potentially visible sets (mothballed, UI in developer mode only; `renderers/pvs_*`, `windows/pvs_window.*`, `mcp/mcp_server_pvs.cpp`) -- offline per-cell visibility bake with the disocclusion buffer method, stored as the PVS item of the scene's editor asset (a Scene item names it in `ERHE_pvs`; a scene file carries none) and read by the culling classification of the viewports. Described in `doc/editor/pvs.md`
- Light Mixer (experimental; `windows/light_mixer_window.*`) -- one table row per light of the active scene: mute and solo (transient editor flags read through `erhe::scene_renderer::Light_filter`), intensity, color, range and spot cone angles, undoable like Properties edits. Described in `doc/editor/light_mixer.md`
- Mesh level of detail (experimental; `windows/lod_window.*`, `mcp/mcp_server_lod.cpp`) -- the LOD window: LOD chain generation for the selected meshes, the chain table with object space and pixel errors, and a forced level slider writing the `Lod` properties. Described in `doc/editor/lod.md`
- Game (experimental; `game/`, `mcp/mcp_server_game.cpp`) -- characters on nodes stepped by a controller over `erhe::physics::ICharacter` (`doc/editor/character_controller.md`), and play with a player: its input, the follow camera and the collection game's round (`doc/editor/game.md`); the level that proves them is `doc/editor/character_test_level.md`
- Lightmap baking (experimental; `renderers/lightmap_*`) -- progressive GPU lightmap baker built on Vulkan ray query: automatic lightmap UV unwrap, world-space tile partitioning with per-tile atlases, denoise and seam handling, tiles streamed from disk. Described in `doc/editor/lightmap_baking.md`; the atlas viewer in `doc/editor/lightmap_texture_viewer.md`

## Component Construction Rules

`App_context` is a plain struct of raw pointers, all initially null. Components are constructed in dependency order by the `Editor` constructor. `App_context&` is passed to component constructors, but **component constructors must only store the reference - they must NOT access any `App_context` member pointers**. The pointers are populated later in `fill_app_context()` after all components exist.

This means:
- Constructor bodies must not read `m_context.selection`, `m_context.move_tool`, etc.
- Constructor bodies must not check `if (m_context.xxx != nullptr)` - these are always null during construction
- Cross-component wiring that requires other components to exist must happen after `fill_app_context()`, not in constructors

Components that need references to sibling components should receive them as explicit constructor parameters (not via `App_context`). For example, `Transform_tool` receives `Move_tool&`, `Rotate_tool&`, `Scale_tool&` directly - these are constructed immediately before it in the same task block.

## Important Patterns

### Dependency Injection via App_context

All subsystems receive `App_context&` and look up sibling subsystems through it. This avoids circular constructor dependencies but means subsystems are loosely typed -- null checks are important when accessing context members at runtime (after construction).

### Command System

Input handling uses `erhe::commands::Commands`. Tools register `Command` objects (e.g., `Brush_insert_command`) and bind them to keys, mouse buttons, or XR controller inputs. Commands have `try_ready()` (check preconditions) and `try_call()` (execute). `Command_host` priority determines which commands are active when multiple tools compete for the same input.

### Async Operations

Geometry operations can run asynchronously on the foreground executor. `async_for_nodes_with_mesh()` in `items.cpp` manages a global map of per-item async tasks, chaining dependent operations. `App_context::pending_async_ops` and `running_async_ops` are atomic counters displayed in the status bar.

The status bar (`Window_imgui_host::set_status_bar_callback`, a child of the root window under the dockspace) insets its content horizontally by one bar height, because the bottom corners of a macOS window are rounded and clip glyphs at the edges. Its frame time is `Time::get_frame_time_average_ms`, an exponential moving average of the host frame duration whose weight follows the elapsed time (`1 - exp(-dt / 0.25 s)`), so it settles within about a second at any frame rate.

### Worker executors

The `Editor` constructor makes two Taskflow executors with
`erhe::task::make_executor()` (`doc/erhe/task.md`):

| Executor | Thread name | Priority | Width (read at startup) |
|---|---|---|---|
| foreground | `Worker <i>` | normal | `threading.thread_count` (default 8) |
| background | `Bg worker <i>` | lowered (nice 10 on Linux) | `threading.background_thread_count` (default 4) |

A width of 0 or less is one worker per hardware thread. The foreground
executor runs the work the user waits for and the work of startup; the
background executor runs work nobody waits for. `App_context` publishes them
as `foreground_executor`, `background_executor` and `executors` (an
`erhe::task::Executors`); there is no member named `executor`, so every use
site names the executor it spawns onto, and a class that holds a
`tf::Executor&` is given its executor by the code that constructs it. These
run on the background executor, each given it by `Editor`:

| Site | Work |
|---|---|
| `Brush_geometry_queue` | tier 2 brush geometry preparation (`doc/editor/brushes.md` G5) |
| `Scene_payload_release` | freeing a closed scene's mesh payload (`doc/editor/scene.md`) |
| `Shader_analytics_service`, `Shader_session_programs` | offline compiler analysis and SPIR-V module statistics (`doc/editor/shader_analytics.md`) |
| `Shader_variant_service` | the background builds of specialized shader variants (`doc/erhe/shader_variants.md` "Editor wiring") |
| `Asset_browser` | the directory walk and the glTF content peek (`doc/editor/asset_browser_scan.md`) |
| `Kit_thumbnails` | the Level Kit window's shape thumbnail builds (`doc/editor/level_tools.md` "Shape thumbnails") |
| `Bake_encode_jobs` | the block encodes of the texture graph bakes, one job per slot (`doc/editor/graph_texture.md` "Encode jobs"); not an owner of `get_async_status` `background`: `texture_encodes` counts them and `idle` waits for them |
| `Ray_trace_renderer`, `Ddgi_renderer`, `Radiance_cascades_renderer`, `Lightmap_baker` | their program builds, which a first use joins (`doc/editor/prewarm.md` "Background renderer programs"); not an owner of `get_async_status` `background` |

The streaming sites choose at each spawn: `App_context::get_streaming_executor()`
(main thread, asserted) returns the foreground executor while
`is_scene_load_in_flight()` and the background executor otherwise, so
streaming requested while a scene loads runs with the load and later
streaming runs lowered:

| Site | Work |
|---|---|
| `Texture_file_loader` | image file decode for previews and imports (`doc/editor/content_library.md`) |
| `Lightmap_streamer` | lightmap tile file reads (`doc/editor/lightmap_baking.md` "Streaming") |
| `erhe::scene_renderer::Pvs_page_streamer` | PVS page reads; `make_draw_list_scene_dependencies()` hands each `Draw_list_scene` a function that returns `get_streaming_executor()` (`doc/erhe/draw_list_renderer.md` Q6) |

None of the three spawns from inside a task: the PVS read task drains its
queue and never re-spawns, so no background worker spawns onto the
foreground executor.

Every other site runs on the foreground executor
(`doc/plans/worker_executors.md` "Executor assignment" lists the sites that
are still to move). None of the background sites changes scene state. The
`erhe::raytrace` task spawner spawns onto `executors->get_inherited()`, the
executor of the work that requests the build.

A background worker that spawns onto the foreground executor aborts (the
check of `Worker_priority::lowered` executors, `doc/erhe/task.md` "Two executors"). The
Debug GL context task guard (`task_guard.hpp`) observes both executors.

`Executor_status` (`executor_status.{hpp,cpp}`, owned by `Editor`, published
as `App_context::executor_status`) reports the executors and the owners of
background work, read when asked: MCP `get_executor_status` and
`get_async_status` `background` / `background_idle`
(`doc/agents/mcp_server_usage.md`), and the "Workers" section at the top of
the Frame Pacing window. Per executor it reports the worker count, the
requested priority, the workers on which it was applied and the distinct
priorities read back (`erhe::task::get_worker_priority_report()`, read
once at startup), the busy workers (`num_workers() - num_waiters()`) and
the running task graphs. An owner of background work registers for its
lifetime with one member, a `Background_work_owner`
(`background_work.hpp`) that names it and returns its `{queued, running,
ready}` counts; `background_idle` is true when every owner reports 0 for
all three. The owners are `brush_geometry` (`Brush_geometry_queue`: its
pending requests and its tasks in flight), `scene_payload_release`,
`shader_analytics`, `shader_session_programs`, `asset_browser` (each
described in the document of the site above), `kit_thumbnails`
(`Kit_thumbnails`: the shape builds pending, the build tasks in flight and
the finished builds not yet rendered), `texture_file_loader`
(decode tasks queued and running, finished decodes not yet published),
`lightmap_streamer` (the tile read queued or running, a finished read not
yet uploaded), `terrain_texture_coordinates` (texture coordinate solves
queued, running, or solved and not yet taken by the main thread,
`doc/editor/terrain.md` "Texture coordinates"), `shader_variants`
(`Shader_variant_service`: the queued and building specialized variants, and
the built ones waiting for the frame boundary that publishes them) and `pvs_page_streamer` (registered by `App_scenes`: the page
streamers of the open scenes summed, from
`Draw_list_scene::get_pvs_page_streamer_counts()`). The queued and running
counts of a task-spawning owner come from a shared
`Background_task_counter` (`background_work.hpp`). An owner describes its
own work whichever executor or thread runs it. Background work stays out of
`idle` and `App_context::is_scene_load_in_flight()`; the encode jobs of the
texture graph bakes are no owner and are part of `idle`
(`App_context::is_idle()`).

Shutdown stops the owners of pending background work (the shader analytics
service, which waits for its running jobs; `Brush_geometry_queue`;
`Kit_thumbnails`, which drops its finished builds on the main thread; the
texture graph baker's encode jobs (`Texture_graph_baker::stop_encode_jobs()`:
the encodes that run finish, those no worker has started never run); the
shader session programs; `Terrain_texture_map_jobs`, which cancels its
solves; `Shader_variant_service`, which empties the shader variant build queue
and waits for the running builds), waits for the foreground executor and then the background
executor (a foreground task may spawn background work, never the reverse),
waits for `Scene_payload_release`, clears `Item_async_task_guard` and
`Scene_commit_queue` and destroys both executors.

### Background apply meter

`Background_apply_meter` (`background_apply_meter.{hpp,cpp}`, owned by
`Editor`, published as `App_context::background_apply_meter`; main thread
only) measures the main-thread time a frame spends applying the results of
background work. An owner applies its ready items inside a
`Background_apply_meter::Scope` that names it; the scope adds its
`steady_clock` duration to the frame's total and to the owner's entry (a
fixed array of eight entries, so a frame allocates nothing). The scopes are
the texture file loader's publish of a finished decode (texture creation and
upload recording), the lightmap streamer's upload of a finished tile read
(staging copy, submit and wait) and `Kit_thumbnails::update()`'s taking and
rendering of finished thumbnail builds.

`end_frame()` runs once per tick at its end, beside the "Phase timing"
accumulation: when the frame's total exceeds
`threading.background_apply_soft_limit_ms` (default 2.0, read at each
`end_frame()`, so an edit takes effect at once) it logs a `log_frame`
warning with the total, the limit and each owner's milliseconds, at most
once per second of wall time; then the next frame's total starts at zero.
The limit is soft: the meter defers nothing, and an owner applies every
ready item on the frame it finds it.

### Outside thread pools

Libraries the editor calls keep thread pools of their own, outside the
executors, which the executors' priorities do not reach. On Linux and
Android a new thread inherits the nice value and the name of the thread
that creates it, and an unprivileged thread cannot raise its priority
again, so a pool whose threads outlive the call that creates them is
started from the main thread: `start_outside_thread_pools()`
(`thread_pools.{hpp,cpp}`) runs in the `Editor` constructor before the
executors are made, before any background task. It starts:

- the raytrace build pool (`erhe::raytrace::start_thread_pool()`,
  `doc/erhe/raytrace.md` "Build thread pool"), shared by every BVH build of
  the process;
- every oneTBB worker, in builds that have oneTBB (Linux, and OpenVDB
  builds): oneTBB launches a worker on demand from the thread that asks for
  it and keeps it for the process, and its pool serves every caller
  (libstdc++ parallel algorithms in geogram, OpenVDB). One task per thread,
  each held until all have arrived, launches them all; the log names the
  count ("Thread pools: N oneTBB workers started").

Their threads therefore run at normal priority, also when background work
uses them. The other pools are safe as they are:

| Pool | Created by | Lifetime | Priority |
|---|---|---|---|
| geogram `parallel_for` on Linux: OpenMP (libgomp) | the calling thread, at its first parallel region | per calling thread: reused only by that thread's later regions | the caller's, which is the priority of the work |
| Jolt `JobSystemThreadPool` (named `Worker <i>` by Jolt) | the thread that constructs a `Scene_root` (its physics world) | the scene's | the constructing thread's: a `Scene_root` is constructed on the main thread or a foreground worker, never by background work |
| cpp-httplib (MCP server) | the MCP server thread, started from the main thread | the session | normal |
| Tracy, the Vulkan driver | the main thread, at startup | the session | normal |

On Windows a new thread starts at normal priority whatever its creator's.

### Clock

`Time` (`time.{hpp,cpp}`) is the editor's clock. `Time::prepare_update`, once
per frame in M1, reads the host clock and derives the frame's times from it:

- The host clock gives the frame start (`get_frame_start_time_ns`) and the
  frame duration (`get_host_system_last_frame_duration_ns`). ImGui's
  `io.DeltaTime` is the frame's own duration and `erhe::commands` ticks with
  the frame's start time in every time mode, also in paused and manual mode
  and with the window hidden, where no simulation step runs. The timestamps
  of MCP-injected input events, transform animations, thumbnails, the HUD
  long press and the knife tool's double click follow the host clock too.
- The frame advance (`get_frame_advance_ns`) is what the simulation and
  animation playback run on: the display advance the frame pacer or the
  benchmark driver supplies, else the host frame duration.
- The simulation clock runs fixed steps of 1/240 s from the frame advance
  (capped at 25 ms) in `Time_mode::wall_clock`; `paused` and `manual` freeze it
  except for the advances `advance_time` queues, and a hidden window pauses
  it.
- By default the host clock is the wall clock (`std::chrono::steady_clock`).
  With `ERHE_DETERMINISTIC_CLOCK=1` (`is_deterministic_clock()`,
  `ai_driver.hpp`) it is the deterministic clock: each frame starts exactly
  `Time::c_deterministic_frame_duration_ns` (four 1/240 s steps, 1/60 s)
  after the previous one, and that duration is also the frame advance - a
  display advance of the pacer or the benchmark driver is ignored. ImGui
  sees the same delta every frame, and a frame of the running simulation
  (`wall_clock` mode, window shown) runs exactly four steps. Headless tests
  and verify scripts run on it (`doc/testing.md` "Verify scripts");
  interactive sessions, benchmarks and other runs that measure wall time do
  not (a benchmark started with it would run on the fixed step, not on its
  camera path's display timing).

What still reads the wall clock does so to measure or to budget work, not as
editor time: profiling and phase timing, log durations, per-frame load and
scan time budgets (`Frame_load_budget`, the asset browser walk), MCP request
expiry, the scene id's creation timestamp, and the windowed builds' window
system (SDL event timestamps and the session lock probe, the debug fly camera
input synthesizer and its path recording).

### Power save

The editor renders at a reduced rate while its window does not need the full
one. Each main loop iteration classifies the window (`Frame_activity`):

- `active`: focused and visible; full rate.
- `unfocused`: visible without input focus; at most `unfocused_fps` (30).
- `hidden`: minimized, occluded or otherwise not visible, the session
  locked, or an unfocused fullscreen window; at most `hidden_fps` (10), with
  no rendering and the simulation paused.

The settings are `power_save` (on by default), `unfocused_fps` and
`hidden_fps` in `config/editor/window.json`, shown in the Settings window
under Startup Configuration; they take effect at the next start. `power_save` off keeps the window `active` while unfocused
or not visible; the locked session and the unfocused fullscreen window stay
`hidden` regardless, since their presents cannot reach the display. The
environment variable `ERHE_DISABLE_POWER_SAVE=1` turns power save off for one
run without touching the file: a windowed editor a script launches in the
background is unfocused, and each script decides whether it wants the
reduced rate (`doc/testing.md` "Verify scripts").
`ERHE_FRAME_PACING_ENFORCE=0|1` overrides `frame_pacing_enforce` of
`erhe_graphics.json` in the same way: with 0 the pacer only observes and
frames follow each other as fast as the present mode lets them. OpenXR runs are never
reduced (the desktop window only mirrors the headset).

Who holds the unfocused rate depends on the frame pacer
(`doc/frame_pacing/capability_tiers.md` section 3):

- Frame pacing enforced on tier W or M: the pacer holds the rate as its
  cadence, `ceil(refresh rate / unfocused_fps)` refresh periods per frame,
  at most 8 (`doc/frame_pacing/behavior.md` scenario 9b). At 60 Hz the
  default is 30 fps; at 120 Hz 4 periods, 30 fps; at 144 Hz 5 periods,
  28.8 fps; a lower `unfocused_fps` than the refresh rate / 8 gives the
  refresh rate / 8. Input events do not raise the rate. When focus returns,
  the pacer returns at once to the cadence it held before.
- Elsewhere (tier S, OpenGL and the other tier OFF paths,
  `frame_pacing_enforce` off, the first presents while the display refresh
  is calibrated): the main loop's timed wait for window events holds the
  rate, so it limits the idle rate only - any input event, such as the mouse
  moving over the window, ends the wait early.

The hidden rate is always the timed wait. The wait is recorded in the
frame time record as an involuntary wait (`event_wait_begin` /
`event_wait_end`), so the pacer does not read it as load.
`get_frame_pacing_status` reports `frame_activity` and `rate_cap` (the fps
requested of the pacer, its refresh periods, and whether the pacer holds
it); `set_frame_activity_override` sets the activity for checks
(`scripts/frame_pacing_live_gate.py --power-save-cycle`, `doc/testing.md`
"Frame pacing live gate").

### Initialization Order

Initialization is serial: `Editor::Editor()` constructs the parts in 25 named steps (`ERHE_INIT_STEP_BEGIN("<name>")` / `ERHE_INIT_STEP_END`), each a profile scope and a line on the init status display. Restoring parallel construction is planned (`doc/plans/parallel_editor_init.md`). Under OpenXR with a startup scene (`--scene`), the init status display stays up after init as the headset's loading screen, reading `Loading "<file name>"`: `Headset_view::set_loading_screen()` takes it over, and while the headset has no scene the render phase renders its frame (`Init_status_display::render_xr_multiview()`: transparent projection, the text on the world-placed quad) instead of an empty one; homing the headset in the opened scene releases it once the frames in flight completed. A failed load of the file turns it into `Could not load "<file name>"` with the load's error, received from `Asset_load_failed_message` (`doc/editor/async_asset_loading.md` "Failed loads"); when no load is in flight 30 frames in and the headset still has no scene, it reports that no scene was opened.

### Physics Integration

Each `Scene_root` owns a physics world and a `Node_physics_system`. A node carries a rigid body through the `Node_physics.*` values of the node itself (`doc/erhe/property_system.md` section 4.26); the system owns the body, the collision shape and the world registration (`doc/editor/scene.md`). Physics callbacks (`IWorld::set_on_body_activated` / `set_on_body_deactivated`) set `no_transform_update` flags to let physics drive transforms for active bodies; `Node_physics_system::on_body_activation` queues the changes reported during the simulation steps (M1) and `Scene_root::apply_queued_body_activations` applies them in M2 ("Frame phases and the render thread"). The owner pointer on a rigid body names the system's `Node_physics_entry`. A scene simulates while it plays and stands still otherwise (`doc/editor/physics.md` "Play").

### Brush Placement

`Brush` is a parametric shape template (geometry + collision shape + density). `Brush::make_instance(Instance_create_info)` creates a scene node with mesh, material, and optional physics body at a pre-scaled geometry. The `place_brush_in_scene()` free function (in `brushes/brush.hpp`) wraps `make_instance()` with undo support and `set_brush_placement()`, which records the brush, facet and corner as values of the instance node itself. Both `Brush_tool` (interactive surface-aligned placement) and the MCP server (programmatic placement by position) call this shared function.

### Scene playback

Every scene has its own animation playback, `Scene_animation` (`animation/scene_animation.*`), a member of its `Scene_root` beside `Scene_play`. The two are independent: "play", "stop" and "revert" of a scene name the physics play (`doc/editor/physics.md` "Play"), and neither changes the other. Any number of scenes play at once, and each plays, pauses and stops alone.

- It holds its source, the state (`Playback_state::stopped`, `paused` or `playing`), the playhead and the speed. The source (`Playback_source`) is one animation alone, the preview of the Animation window, or the sequence that `Scene.sequence` names ("Sequences"). `set_source()` stops the scene first and puts the playhead on the start of the new source; `set_animation()` makes the animation the source. The transport is the same for both.
- The preview uses the animation's playback bounds and the scene's preview loop mode. Setting another animation clamps the playhead to that animation's range. A sequence starts at zero, ends at its own end and has its own `loop` property.
- It shows the pose through an `erhe::scene::Animation_evaluator` that is given the arrangement of the sequence, or the animation as one clip (`doc/erhe/scene.md` "Animation evaluator"). Another source, every change of the arrangement and every `on_animation_edited()` of an animation the source plays build its lanes again, so a removed channel and the target of a closed scene leave no pose behind. The applied frames, `show_pose()` and the stop all go through it; the key marks read the channels of the edit target themselves.
- Stopped means that every target shows the value it authored. Seeking a stopped scene pauses it at that time: the targets show the pose. `stop()` rewinds and drops the animated layer (`doc/erhe/scene.md` "Animation playback"). A scene that plays once pauses on the last frame, or on the first one when the speed is negative.
- M2 hands every open scene the frame advance once per frame (`App_scenes::update_scene_animations()`, "Frame phases and the render thread"), whatever window is visible. A scene that plays advances and applies; a scene that does not applies once after something asked for it (a seek, another animation, an edit) and does nothing on any other frame. A scene save holds every playback.
- A frame adds its advance times the speed, rounded to a nanosecond, to a 64-bit nanosecond count, and a loop keeps the overshoot, so the same number of frames from the same start ends on the same playhead and the same sampled bits. `Playback_time` (`animation/playback_time.hpp`) holds the nanoseconds and the `float` seconds that samplers, UI and MCP read. A seek and an end of the range keep the float they were set to, which a nanosecond does not tell apart from its neighbors below 1/64 s, so a playhead set to a key or to the start of a clip is exactly there until it moves.
- Every applied frame and every stop sends `Animation_update_message`, so the gizmo follows its node.
- The functions that act on an item ask the playback of the item's own scene, `find_scene_animation()`: keying, the key marks, the adoption of a pose. `find_playback_of()` finds the scene whose source plays a given animation, and `on_animation_edited()` is what every edit of an animation, its undo and its redo call: it reaches that scene's playback and the Animation window. `stop_playback_targeting()` stops each scene whose source drives one of the nodes; the bone pose edits and Reset Bones call it first.
- An animation belongs to the scene that holds it, while a pasted one keeps its targets, which may be items of another scene. When a scene closes, its playback gives the targets that stay their authored values back (`App_scenes::release_scene_animations()`); the playback of a scene that stays loses the targets that closed (`Asset_manager::on_close_scene()`) and plays on. An animation that leaves the editor leaves the playback (`Items_removed_message`).

### Sequences

An `erhe::scene::Animation_sequence` (`doc/erhe/scene.md` "Animation sequence") arranges the animations of a scene as clips on tracks. It is an item of the scene's content library under `Sequences`: the Hierarchy's Create menu makes one ("Sequence"), and it is renamed, copied, pasted and deleted like any resource. A scene may hold any number and names the one it plays in `Scene.sequence`, a row of the scene's Properties; the first sequence made in a scene without one is named in the same undo entry.

- The Properties window shows the clips of a selected sequence as sub-objects, whose rows edit live: a drag moves the pose of a paused scene at every step, and stops at the last place the sequence accepts. For the sequence its scene names, `Play Sequence` chooses the source and `Takes Keys` of a clip the edit clip ("Keyframing"). The Timeline window shows the sequence a scene names ("Timeline window").
- Every other edit of the tracks and clips is a `Sequence_edit_operation` (`doc/editor/operations.md` "Sequence edits"), which the Timeline window and MCP `sequence_edit` make; `get_scene_sequence` reads the tracks, clips, lanes and the playback.
- `Scene_animation` follows `Scene.sequence` through an observer and the arrangement through the callback of the sequence, so an undo, a script and an expression reach the pose as a row does. When the scene names no sequence any more, the preview is the source and the scene is stopped.
- A sequence places animations of its own scene only. A paste or a move that would break that is refused, and so is a clip property that names an animation of another scene.
- A glTF and a USD scene file carry the sequences and the one the scene names; what a USD file loses of the animations is in `doc/editor/scene_serialization.md` "USD-backed scenes".

### Animation window and playback

The window has one target animation, and its transport drives the scene that holds it ("Scene playback"), which it names beside the animation combo. Choosing a target makes it the animation its scene plays: another source of the same scene is stopped, and every other scene plays on as it was. The animation of the edit clip is the exception: the window shows it while the sequence stays the source. Clearing the target takes the animation out of its scene's preview.

While the sequence is the source the transport, the time field and the strip are in the time of the sequence, and its loop and range are not edited here. The curve canvas has its playhead, and Insert Key its time, in the time of the target: at the time of the edit clip, and none outside it. A scrub on the ruler of the canvas seeks the sequence to where the edit clip plays that time, in its first repeat, and stops at the ends of the clip. The strip marks no keys and the key steps do nothing, since keys are in the time of the animation. Without a target the transport drives the scene of the hovered viewport, else of the last hovered one, else the active scene.

`Animation_window` (`animation/animation_window.*`) is the UI: an animation combo, which lists the animations by scene, transport (seek to start / end, play / pause, stop, loop, the time and frame fields, the magnet of the scrubs ("Frames"), and previous / next key, which step to the nearest key time among the strip's marker source; Blender's defaults Down / Up arrow do the same while the window is focused) and keying toolbars (Create Key / Delete Key for the selected nodes with T / R / S toggles; Create Key refuses a node with a rigid body, a character or a pickup and one above them, and offers to remove the bodies, `doc/editor/physics.md` "Animation and physics on one node"; it makes an animation when the scene has no edit target, and keying the injected default camera clears its `session_only` flag so the camera and its animation are saved), a timeline strip that scrubs and shows key markers (of selected objects, the whole animation, or the shown channels), a channel list (name filter, per-component visibility, All / None / Animated, context menu selecting the target node; a label names the target and the property qualified by its owner, `Lamp Light.color`, cached and rebuilt when the channels or an item name change; components are named by the property's presentation, `r g b a` for a color and `x y z w` otherwise, and a scalar is a leaf row), and a curve canvas. The time axis of the canvas and of the strip is `Time_axis` (`animation/time_axis.*`): the visible range, time to pixel and back, pan, zoom around the cursor, framing, ticks, the playhead marker and the scrub, which it returns as a time. The canvas pans (MMB / RMB drag), zooms around the cursor (wheel; Ctrl zooms time only, Alt value only), frames all (Home), selects keys (click, Ctrl-click toggle, box), drags keys in time and value (Shift locks the drag to time, Shift+Alt to value; both read live, so they can be toggled mid-drag), inserts a key with Ctrl+click near a curve, inserts keys at the current time on the channels of the selected keys (or on every shown channel) with the curves' own values via Insert Key / the I key (Blender's default; the animation does not change until a key is edited) and deletes selected keys with Delete / X. A channel row's context menu sets its sampler's interpolation (Step / Linear / Cubic Spline; a bool, int, enumeration or integer vector channel holds the previous key, is drawn as steps and is offered Step alone; converting to cubic keeps every key value and gives each key the smooth Catmull-Rom tangent, converting away drops the tangents) and resets a cubic curve's tangents with Smooth Tangents. A selected key of a cubic curve shows Blender-style tangent handles reaching a third of the way to the neighbor keys; dragging a handle sets the slope (value per second) of both tangents, or of that side alone with Alt held. New channels use the default interpolation for the property type (`doc/erhe/scene.md` "Animation playback").

A key or tangent drag previews the change as a live edit. Release records the change as one undo entry. Escape restores the original curve. While the drag is in progress, physics play and MCP target changes are refused (`doc/editor/operations.md` "Channel and key edits").

The Properties window's animation section has an "Open in Animation Window" button. MCP tools: `get_scene_animations`, `set_animation_target`, `animation_playback`, `animation_edit_keyframe`, `animation_set_interpolation`, `animation_set_tangents`, `animation_create_key`, `animation_delete_key`. The Hermite segment and the Catmull-Rom slope are `erhe::math::hermite()` / `catmull_rom_slope()`, shared with the texture graph's curve widget.

### Timeline window

`Timeline_window` (`animation/timeline_window.*`) shows the sequence of one scene as clips on tracks and is the transport of that scene. The scene is that of the hovered viewport, else of the last hovered one, else the active scene (`pick_playback_scene()`, which the Animation window asks when it has no target); the toolbar names it and its sequence. For a scene without a sequence the window has the button that makes one, with a first track.

Shrink the dock below the height of the toolbar, ruler and one track to show just the full-width ruler. Scrub, pan, zoom and Home still work. The selection stays with the sequence, and Delete leaves the hidden clips alone. Expanding the dock restores the tracks and inspector at the current time range.

- Transport: to start, play / pause, stop, to end, the time field, the frame field and the scrub on the ruler ("Frames"). Each but pause and stop makes the sequence what the scene plays; while the scene previews an animation instead the window says so, shows no playhead and everything but Stop works. The speed is the scene's, the loop and the frame rate are the sequence's properties, and the autokey mode is the editor's. The controls both windows have are in `animation/transport_controls.*`.
- Track headers: the name, which a double-click edits (Enter or a click elsewhere takes it, Escape and an empty name leave it), and `M`, which mutes the track. A right click on a header offers Rename, Mute and Remove Track, which takes the clips of the track along. `+ Track` adds one. A track has no lock: the Edit lock of the sequence covers all its tracks and clips.
- Canvas: one row per track and one box per clip. Lines in the box mark where a repeat ends, arrows to the left a clip that plays in reverse; a muted clip, or one on a muted track, is gray, one without an animation red and named "(missing)". A hatched gap is one a clip holds its pose in: it leans like `\` behind a clip with `after` hold and like `/` in front of one with `before` hold, where no clip before it holds on. The spans come from the lanes (`doc/erhe/scene.md` "Animation sequence") and are drawn up to the neighbor on the row. Darkened is what the sequence does not play.
- The wheel zooms around the cursor, a middle or right drag pans, Home or the toolbar button frames the whole sequence. Over the headers the wheel scrolls the rows.
- A click selects a clip, Ctrl toggles one, a drag from an empty place selects what its box touches, and a click there selects none. The window keeps a selection and a visible range per sequence, so moving the pointer over another scene's viewport loses neither. A structural edit, its undo and its redo move the selected indices as they move the edit clip (`Timeline_window::on_clips_changed()`).
- A change of the selection decides which clip takes the keys ("Keyframing"), marked with an orange diamond and bar where the selection is a white outline: the selected clip when it is one; of several the one that took them before, else none; none when none is selected. The edit clip goes first and then the target of the Animation window, which shows the animation of the edit clip. While the scene previews an animation a click only selects, since the preview refuses the choice; the control that makes the sequence the source then asks the selection, and with nothing selected the clip chosen before goes on.
- Clips are dragged by their body and by their edges, and animations are dropped in ("Dragging clips"). A right click on a clip without movement selects it and opens its menu: Split at Playhead, disabled with the reason where the clip cannot be cut, and for all selected clips Mute, the holds before and after, and Delete. The Delete key removes the selected clips while the window has the focus and no text field is active; `Selection::is_scene_edit_focus()` is then false, so the key reaches neither the selected nodes nor the curve points behind the window.
- A double-click makes the sequence the source and the clip the edit clip, and opens its animation in the Animation window, whose ruler is then in the time of the clip.
- Beside the canvas, below it in a narrow window, are the properties of the one selected clip, the rows of the Properties window (`Dependency_property_rows::add_sub_object_rows()`).
- While a scene plays physics the transport, the selection and the view work; the edit controls and the menu entries are disabled with the refusal, as they are with the reason for a locked sequence, and no gesture that edits starts: the first move of the drag puts the refusal in the status bar. The key entries of a Properties row (Insert Key, Remove Key, Remove Channel) and the Animation window's key buttons and key drags are refused alike ("Keyframing").

The labels, the order on the rows and the hold spans are cached. `Animation_sequence_edited_message` (sent by the scene's `Scene_animation` for each change of its sequence) and `on_animation_edited()` mark them stale, and the item mutation serial tells a rename. `scripts/animation_verify.py --only-timeline` checks the window, `--only-timeline-edit` the gestures, `--only-timeline-frames` the frames and `--only-physics-gate` the window and the keys during a physics play.

#### Dragging clips

| Gesture | Result |
|---|---|
| drag the body of a clip | it moves in time and between the tracks; pressed on one of several selected clips, all of them move together |
| Ctrl-drag the body | copies of the same clips move, the originals stay |
| drag an edge | trims: the clip gets shorter or longer there, and what is left of it plays at the time it played before |
| Alt-drag an edge | changes `speed`; the source range, the repeats and the other edge stay |
| hold Ctrl during a drag | inverts the snapping; in a Ctrl-drag of a body, once Ctrl was up and is pressed again |
| Escape during a drag | gives the sequence and the selection back; the rest of the drag does nothing |
| drop an animation from the Hierarchy or a reference row on a track | a clip of its keyed range starts under the pointer; below the tracks on a new track; on the window of a scene without a sequence in a new sequence |

- The modifiers are read at the press, and a press without a drag is a click, resolved at the release.
- A trim of a clip that plays forward moves `source_in` with the start and `source_out` with the end; of a reversed clip the start moves `source_out` and the end `source_in`, since those play there. It stops at the first and the last key of the animation and at one frame of length. The end of a repeated clip changes how often it repeats, and below one repeat cuts the source range. Its start moves by whole repeats, since a clip begins with the first pose of its source, and freely in the last repeat.
- A time snaps within 8 pixels to the edges of the clips that stay, to zero, to the playhead when it does not move and, for the end of a repeated clip, to whole repeats; a yellow line marks it. Without one of these it goes to a frame of `frame_rate` within 4 pixels. For a move every edge of the moved clips snaps to the former and the start of the grabbed clip to the latter. The magnet button of the toolbar turns snapping off.
- Where the sequence refuses the clip it stops at the nearest place that is free on that track; the clip in the way gets a red outline and the status bar the refusal. The library finds these places (`doc/erhe/scene.md` "Clip edits").
- The pointer shows a hand over a body, with a plus while Ctrl is down, and a double arrow over an edge, which is marked white for a trim and violet for a speed. An edge is 6 pixels wide; a clip too narrow for two of them and a body is all body, with its edges just outside of it. Beside the dragged clip its start and end are shown, and its speed or repeats when the drag changes them.
- Each step changes the sequence itself, so the pose of a paused scene, the inspector and the lanes show it at once (`Timeline_drag`, `animation/timeline_drag.*`). The release is one undo entry, none when the clips are where they were. Meanwhile the drag is the live edit of the undo stack (`doc/editor/operations.md` "Sequence edits"), and the window keeps its scene when the pointer crosses the viewport of another one. A window that is closed or covered by another tab gives the drag up.

### Frames

`animation/frame_time.*` is the one place that turns times into frames of a frame rate: frame = time * frame_rate, shown as the nearest whole frame, and the time of frame n is n / frame_rate computed in double and then made a float, so stepping from frame to frame never drifts, also at 23.976 fps. A time that is not on a frame is shown as `f ~12`.

- The frame rate is the `frame_rate` property of the sequence (default 30). The Animation window uses the rate of the sequence of its scene whatever its source is, and the default of the property for a scene that has none.
- The Timeline window has a frame field and a frame rate field beside the time field. A frame typed or dragged seeks to the time of that frame; the rate is one undo entry per edit and is disabled during a physics play. The Animation window has a frame field beside its time field.
- The scrub on the ruler of the Timeline, on the ruler of the curve canvas and on the strip of the Animation window seeks to a frame while the magnet button of the window is on; Ctrl inverts it while scrubbing. The two windows have a magnet of their own, on by default. The time field and the frame field do not snap.
- A key dragged in the curve canvas lands on a frame under the magnet of the Animation window, Ctrl inverting it: the pressed key is snapped and the other selected keys keep their distance to it. Shift and Shift+Alt lock the drag to time or to value as before.
- The readouts of a clip drag and a drop show the start and end in frames beside the seconds.

### Keyframing

`animation/animation_keying.hpp` is the one place that makes and removes keys, for "+ Key" and "- Key" of the Animation window, the rows of the Properties window, autokey and MCP `animation_create_key` / `animation_delete_key`. A `Keying_request` is an item of any kind (a node, a light, a camera, a material, the scene) and the properties to key. `insert_keys()` writes a key of each property at a time and makes the missing channels; `make_delete_keys_operation()` removes the keys at a time from the channels of the requested properties, or from every channel of an item whose request names none. A key covers the whole property, never one component.

The keys are made when their undo entry runs, by an `Animation_structure_operation` (`doc/editor/operations.md` "Channel and key edits"); the call reads the values, the time and the edit target, and changes nothing. An entry queued inside the ImGui iteration runs in the next frame, and the key marks, the edit target and the target of the window follow then; MCP runs it at once (`Key_entry::immediate`), since its reply tells what was made.

`get_keying_refusal()` asks every question before anything changes, and one refused property refuses the whole call. The entry asks again when it runs, since an entry before it may have changed the answer, and is then refused whole:

- the animation is locked;
- the items are not all in one scene (`is_item_of_scene()`), since they go into one animation, that of the first item's scene;
- the item is locked, or a part of a sealed prefab instance, a terrain or a locked kit layout (`get_item_edit_refusal()`);
- the property takes no channel (`erhe::scene::get_animation_refusal()`, `doc/erhe/scene.md` "Animation playback");
- the node is physics-bound, or above a node that is when the property moves it (`doc/editor/physics.md` "Animation and physics on one node");
- the property has an expression (`doc/editor/operations.md` "Animation or expression");
- the animation is placed by clips of a sequence, and the new channel would make two overlapping clips drive one property; the text names both clips.

A refused "+ Key" shows the reason in a popup and the status bar, a row's Insert Key is disabled with it as the tooltip, and MCP replies it.

The edit target of an item is that of its own scene, `Scene_animation::get_edit_animation()`, and the playhead is that scene's ("Scene playback"), whatever the Animation window shows. In the preview it is the animation that plays, and the key goes to the time of the playhead. With the sequence as source it is the animation of the edit clip, `set_edit_clip()`, and keys, the removal of keys, the key marks and autokey work at the clip's own time, `get_edit_time()`:

- A key past the end of the clip extends the clip with it, in the same undo entry, when the clip ends at the last key of its animation, runs forward and plays once, and when the sequence accepts the longer clip. Any other time outside the clip is refused, for the removal of a key as well. So repeated "+ Key" grows the clip the first one made.
- Without an edit clip a key makes a new animation, places it in a clip at the playhead on a track of its own, and chooses that clip, in one undo entry.
- The edit clip is chosen while the sequence is the source, by the selection of the Timeline window ("Timeline window"), `Takes Keys` in the Properties window or MCP `animation_playback`; the preview refuses the choice with a text and keeps the clip chosen before.
- The edit clip is no part of the undo stack. It follows the clips that an edit, an undo or a redo of the sequence takes out or puts back before it, and is gone with its own clip.

"+ Key" and "- Key" turn the window to the animation they changed. `insert_keys()` serves "+ Key", a row's Insert Key and MCP `animation_create_key` as one undo entry. The row can name an existing or new animation explicitly (`doc/editor/properties_window.md` "Keying"). The entry holds any animation it creates and any rigid bodies the user chose to remove (`get_insert_key_offer()`, `doc/editor/physics.md` "Animation and physics on one node"). A new animation is also the window's target. The undo of the entry that made it leaves its scene without an edit target, and its redo sets none. Removing keys or channels from items of several scenes is one entry. `make_remove_channels_operation()` takes whole channels out.

The value of a key is the effective value, what the row and the viewport show:

- while a pose is shown, a key takes the pose. An edit under the pose writes the authored value, which the pose covers, so it is not what a key takes until the pose is gone;
- after a stop the layer is gone and a key takes the authored value, or the inherited, styled or default value the item reads;
- an edit that adopted the pose ("Adopting a pose") leaves no layer over what it edited, so the key that follows it takes the edited value.

A new key shows the pose at the playhead, also after a stop (`Pose_after_edit::sample`). The undo of a key that made a channel takes the applied value off the property, so an item without a channel holds no pose.

Autokey is `make_autokey_operation()`: a finished edit hands it the edited items with their changed properties while the items hold the edited values, and adds the returned operation to its own undo entry. It keys at the playhead into the edit target of each item: the changed properties in `Autokey_mode::modified_paths`, a node's translation, rotation and scale as well in `all_paths`, nothing in a scene without an edit target. The edit stands whatever the funnel says: a property that takes no key is left out, with a notice in the status bar, and so are all keys of a scene when the entry runs and they cannot be made any more.

#### Adopting a pose

Selecting, scrubbing and hovering change no authored value. An edit of a property that shows the pose of a paused scene starts from that pose and has to show: it adopts the pose, which drops the animated layer of the properties it edits, and of no other. The next seek, play or key edit samples the clip again.

- `can_adopt_playback_pose()` is the one rule of when: the animation of the item's own scene does not play, and no scene plays physics. An animation that plays in another scene changes nothing. Otherwise the edit writes the authored value under the pose, which stays. An expression is kept: a property that has one is not adopted.
- The adoption is part of the edit's undo entry. `Pose_adoption` (`animation/pose_adoption.hpp`) names the item and the properties; its `drop()` runs with the execute and the redo, its `show()` with the undo, after the authored values are back. `show()` samples the clip at the playhead for those properties alone (`Scene_animation::show_pose()`), and does nothing once the scene is stopped, so after a stop neither undo nor redo leaves a layer behind.
- An edit that is given up, refused, or ends at the pose it began with gives the authored value and the pose back the same way.

Who adopts what:

- a Properties row its own property (`doc/editor/properties_window.md` "Keying"); its entry starts with a `Pose_adoption_operation`;
- the Transform tool, the MCP `ik_drag` and a kit connector join the transform components the edit changed (`doc/editor/transform.md` "Edits at a pose");
- MCP `set_node_transform` the supplied components in local space, all three in world space;
- every other `Node_transform_operation` (Reset Transform, an alignment, a bone edit) the whole transform at its first execute, which also replaces the pose its maker read by the authored transform as what the undo restores;
- the fly camera's own motion the whole transform of its camera, and the orthographic zoom the width and the height. Both work outside the undo history. During playback the controller applies the translation and rotation increments to the authored transform beneath the pose;
- MCP `set_item_property` nothing (`doc/agents/mcp_server_usage.md` "animation_create_key, animation_delete_key").

`scripts/animation_verify.py --only-adoption` and `Mcp_test.animation_ik_drag_at_a_paused_pose_adopts_and_gives_back` check it.

#### Key marks

`Scene_animation::get_key_mark()` says what the edit target of the scene holds of a property of an item at the playhead: a key, a channel without a key there, or nothing. It reads `Key_mark_cache` (`animation/key_mark_cache.hpp`), one per scene, which the playback marks stale where the change is made: the index of the channels when the edit target or its channels or keys change (`set_animation()`, `on_animation_edited()`, which every keying edit, undo and redo calls, and `Asset_manager` when the scene of a target closes), the marks when the playhead moves. A mark is looked up again when it is next asked for, and a steady frame only reads.

### Scene Serialization

Scenes persist as single erhe-authored glTF files (`.glb`; `ERHE_scene` in `extensionsUsed` marks the file): one `export_gltf()` call carries render content, physics (KHR_physics_rigid_bodies), prefab external-asset references, texture sources, animations, and the editor-domain `ERHE_*` extension payloads (`parsers/gltf.hpp` `begin_scene_save_gltf` / `open_scene_gltf`; full reference `doc/editor/scene_serialization.md`, design record `doc/editor/gltf_scene_roundtrip.md`). Collision shape types (box, sphere, cylinder, capsule, compound) are persisted and recreated faithfully on load rather than degrading to convex hulls.

### Asynchronous asset loading

A glTF load is an `Asset_load_task` owned by `Asset_manager` and advanced a
bounded amount from `Asset_manager::tick()`, called in M2 ("Frame phases and
the render thread") right after `Scene_commit_queue::flush()`. Scan, parse and `Buffer_mesh` build run on
workers; texture residency is spread over frames under `Frame_load_budget`;
vertex/index bytes go through a second, budget-drained `Mesh_memory` transfer
queue and publish is gated on its watermark. Converted entry points: erhe-scene
open, foreign-glTF open, import-into-scene, and prefab template load
(`assets/asset_load_task.hpp`, `assets/gltf_load_task.hpp`). Master switch
`Load_config::async_gltf_load`, default on; with it off every path falls back
to the original blocking code, which is kept for comparison. Full reference:
`doc/editor/async_asset_loading.md`, design history `doc/editor/async_asset_loading_design.md`.

`Asset_manager::get_or_load_container()` and `Prefab_library`'s nested
external-asset resolution are the parts that are still synchronous.

### Item Locking and Tagging

Items have three lock flags (in `Item_flags`):
- `lock_viewport_selection` (bit 7) - prevents viewport click-to-select
- `lock_viewport_transform` (bit 8) - prevents viewport gizmo transform
- `lock_edit` (bit 25) - prevents deletion and property editing; `Selection::delete_selection()` skips locked items; Properties window disables editing when set

Items also support arbitrary string tags via `add_tag()`, `remove_tag()`, `has_tag()`, `get_tags()`. Tags and lock state are exposed in MCP node query responses and can be set via `lock_items`, `unlock_items`, `add_tags`, `remove_tags` MCP tools. The Properties window shows lock toggles at the top of each item.

### Content Library Drag-and-Drop

Content library items can be dragged between libraries (e.g., materials from one scene to another). Cross-library drops perform a copy via `Material` copy constructor + `Item_insert_remove_operation`. Same-library drags are ignored. Materials can also be dropped onto scene nodes to assign them to mesh primitives.

### MCP Server (`mcp/`)

The editor embeds an MCP (Model Context Protocol) server on `127.0.0.1:3743` for external tool integration. It exposes:

- **Query tools**: `list_scenes`, `get_scene_nodes`, `get_node_details`, `get_scene_cameras`, `get_scene_lights`, `get_scene_materials`, `get_material_details`, `get_scene_brushes`, `get_brush_geometry_states`, `get_selection`, `get_physics_items`
- **Action tools**: `select_items` (by ID), `place_brush` (by brush ID + position), `request_brush_geometry` (tier 2 brush geometry preparation, doc/editor/brushes.md G3), `physics_play`, `physics_stop`, `resolve_physics_conflict`, `lock_items`, `unlock_items`, `add_tags`, `remove_tags`
- **Physics tools**: `create_physics_body` / `edit_physics_body` (the `Node_physics.*` values of a node), `create_joint` / `edit_joint` (the `Joint` prim below a node), `create_physics_material` / `edit_physics_material`, `create_collision_filter` / `edit_collision_filter`, `create_physics_joint_settings` / `edit_physics_joint_settings` (shared content-library items), `wake_physics_bodies`; `get_node_details` reports the body under `physics`
- **Property tools**: `get_item_properties` / `set_item_property` - the generic erhe::property view of any item (registered properties with value, source, default, enum labels, expression text and error; undoable writes of a value or an `expression` formula through `Property_set_operation`; an object property (a material texture slot, a primitive's material) is written by name or `reference_id`, and `sub_object` addresses a property sub-object such as a mesh primitive listed under `sub_objects` - doc/erhe/property_system.md D28, D29; the item reports `sealed` and `style`), `set_item_style` / `clear_item_style` (the style layer, D25, through `Style_set_operation`). See doc/erhe/property_system.md D13, D22, D25.
- **Animation tools**: `animation_playback` (transport, target, `autokey` mode `off` / `modified` / `all`), `animation_edit_keyframe`, `animation_create_key` / `animation_delete_key` (key or unkey `properties` of `items` at a time through `insert_keys()` / `make_delete_keys_operation()`, "Keyframing" above; create-key creates and targets an animation when none is targeted; named items resolve in `scene_name` when given, and a name found in several open scenes is an error)
- **Editor commands**: All registered `Command` objects (undo, redo, delete, etc.)

The HTTP server (cpp-httplib) runs on a background thread. All requests are queued to the main thread via `std::promise`/`std::future` for thread safety. `process_queued_requests()` is called once per frame in M2 ("Frame phases and the render thread"). `GET /health` answers 503 until that first call and 200 from then on, so a client that waits for 200 never sends a `tools/call` the main loop cannot answer within the 5 s request timeout. The listening socket sets `SO_EXCLUSIVEADDRUSE` (Windows) / `SO_REUSEADDR` only (POSIX) so a second editor's bind on the port fails and its port scan moves on, instead of two editors sharing one port. See `doc/agents/mcp_server_usage.md` for full API reference with curl examples.

## The manual

`doc/editor_manual.md` is the source of `doc/manual.html`, one file with its pictures inside, which a package has beside
`res/` and `config/`. Its reader has downloaded the editor and has not seen the source: the text names what is on the
screen, and no class, file of the source or script. `src/editor/README.txt` is the short text in the top directory of the
archive; it says how to start and where the manual is, and repeats nothing else of it.

Help > Manual gives the file to the browser of the system (`Manual`, `manual.hpp`,
`erhe::window::open_file_in_browser()`). The file is looked for once, at the start. Without it, as in a build tree, the
item is disabled and its tooltip says why. A run without a user (headless, `ERHE_AI_DRIVER`, `ERHE_AUTOMATED_TEST`) counts
the request, logs the URL and starts no browser; `manual` of `get_server_info` reports both.

`python3 scripts/editor_manual.py [--editor <program>] [--output <file>] [--work <directory>] [--wiki <clone>]` makes the page in about two
minutes. It needs pandoc and Pillow, and an editor of the same commit. What the source may hold is that of
`doc/power_deluxe.md` "The manual"; `scripts/manual_common.py` checks and converts both texts. The script plays the first
session and the other steps of the text over MCP in headless editors, two at a time (1.2 - 1.5 GB of GPU memory each),
each with a directory of its own that has the resources of a package and the committed configuration. It fails when:

- a step does not do what the text says; with `--work`, `runs/<editor>/failure.png` shows the moment;
- a bold name of the text was not shown as a window or an item of `get_imgui_windows` / `get_imgui_items` in any run. Plain
  text, headings, tooltips and the icons of the hotbar are not recorded there, so the text writes those without bold;
- a `<kbd>` key is not bound, or a row of the key table has other keys than the default bindings of
  `list_input_bindings`. `LISTED_COMMANDS` names the commands that need a row; the Input Bindings window has them all;
- the page is larger than 8 MiB.

The browser does not resample the pictures: a script in the page (`SCRIPT` of `scripts/manual_common.py`, for the manual of
power_deluxe too) shows each at a whole number of screen pixels per picture pixel. A picture can have several forms, taken at
other scales of the interface (`get_forms()`): the page shows the one with the largest ratio that the screen has, at
`devicePixelRatio` divided by that ratio and rounded down. The pictures of the editor have one form, for a ratio of 1, so
they have a scale of 1 below a ratio of 2. The ratio is not the scaling of the display alone: the zoom of the page counts, and Firefox
adds the text size of Windows. A picture that is wider than the window is shrunk and its caption says so; a click shows it
in full with a scroll bar. Without JavaScript and in print the style alone sizes them.

The pictures are taken in a window of 1840 x 1040 pixels, which fits 1:1 into a browser on a screen of 1920 pixels, with a UI
Font Size of 25 (`WINDOW_SIZE`, `UI_SETTINGS`). That is what an editor with a size of 20 shows on a display with a scale of
125 %: a window multiplies its interface by the scale of the display, and a headless editor has none. The side windows are
wider than in the default layout where a picture has them (`WIDE_LAYOUT`).

The page of the wiki (`--wiki`) has the pictures of the HTML file, in one form. GitHub shrinks those that are wider than its column of 896 pixels, which
the wiki pages of power_deluxe avoid with pictures of their own (`doc/power_deluxe.md` "The manual").

The pictures show the graphics driver of the machine; those of a release come from lavapipe. No check compares pixels.
The release workflow makes the manual for all packages (`doc/building.md` "Releases"), and the nightly workflow makes it
once on Linux (`doc/testing.md` "What runs when").

## Dependencies

- erhe libraries: commands, graphics, imgui, renderer, rendergraph, scene, scene_renderer, physics, raytrace, geometry, primitive, item, window, log, verify, configuration, file, gltf, math, time, profile, message_bus, graph, ui, xr
- External: Taskflow, ImGui, GLM, Geogram, spdlog/fmt, simdjson, Jolt (physics), SDL/GLFW, OpenXR, cpp-httplib, nlohmann/json

## Future work

- Parallel part construction: `doc/plans/parallel_editor_init.md`
- Later chapters of the user manual: `doc/plans/editor_manual.md`
- Animation channel and sequence proposals in `doc/plans/animation.md`
- Keyframing and timeline: `doc/plans/animation_keyframing.md`
- Dope sheet and curve editor: `doc/plans/timeline_editor.md`
- Simple game, character controller and play state: `doc/plans/simple_game.md`
- Render thread: headset verification, upload job queue and OpenGL, Metal audit: `doc/editor/render_thread.md` "Future work"

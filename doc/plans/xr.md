# XR: outstanding work

Status: proposed

Extends `doc/quest.md`, `doc/erhe/xr_controller_render_model.md`, `doc/editor/prewarm.md`
and `doc/erhe/multiview.md`.

## Controller render models

- **`XR_EXT_interaction_render_model` + `XR_EXT_render_model`** are the right
  long-term API (the cross-vendor pair, ratified June 2025), and the vendored
  OpenXR SDK already carries the headers, but no runtime in reach implements
  them: neither the Quest on-device runtime nor Meta's PC Link runtime
  enumerates them. Add them behind the same controller-model-provider seam
  `XR_FB_render_model` uses once runtimes ship it. The pair adds change
  events, per-node animation states and cross-vendor coverage; enumeration
  only returns models after the first `xrSyncActions`.
- **Battery indicator quad.** The quad is hidden at load because no controller
  battery level is available to third-party apps: the ratified
  `XR_EXT_interaction_profile_battery_state_display` is absent from the
  runtime's enumerated extensions and from its hidden-pending-manifest log
  lines, and `XR_FBX1_touch_controller_extras` is gated to first-party apps.
  Re-check after OS updates. Headset battery is available through Android
  `BatteryManager` (sticky `ACTION_BATTERY_CHANGED`, no permission) if showing
  headset charge on the controller is acceptable. Once a source exists, remap
  the quad's `TEXCOORD_0` from the full four-cell atlas to the level bucket's
  cell and rebuild the 4-vertex renderable when the bucket changes (rare,
  cheap).
- **Native compressed texture output.** The KTX2 / BasisU transcode produces
  RGBA today; transcoding straight to ASTC or BC7 would keep the controller
  textures compressed on the GPU.

## Small defects to check and fix

Found in passing on the Quest (2026-10-24); confirm each on the current
code before fixing it.

- MCP `request_renderdoc_capture` (`doc/agents/quest_renderdoc_capture.md`)
  is built but has never been exercised on the device: take one capture
  through it.
- The "ID Render color" texture (`id_renderer.cpp`) is transitioned to
  `TRANSFER_SRC_OPTIMAL` with a write access mask; a transfer source needs
  the read mask.
- The right trigger's right-click mapping uses a threshold above 0 with no
  hysteresis: give it press and release thresholds as
  `headset_travel_tool.cpp` has.
- `Hover_entry::mask` is filled with `Raytrace_node_mask` bits while its
  consumers test the `Hover_entry::*_bit` constants: use one vocabulary.
- `Headset_view::is_head_attached_ray_mode()` has no callers: use it or
  remove it.
- The controller render model's `laser_begin` joint could replace the
  hand-authored ray origin.

## Prewarm

- **Pipeline-count reporting in the shadow log line.** It reports the node
  count, not the number of `vkCreateGraphicsPipelines` calls, which is
  `sum_over_nodes(render_passes.size())`.
- **Foveated / quad-view view counts.** The orchestrator sources view counts
  from `Xr_session::get_view_count()`. A Quest configuration that adds
  quad-view (4) or a foveated rendering path needs the prewarm to cover it.
- **Disabled composition passes are prewarmed** (one extra shader compile per
  unique `(key, view_count)`). Harmless today; gate it if a future build wires
  many disabled passes to feature flags.
- **Startup cost.** On Quest the prewarm is the largest single phase of
  startup. Reducing the variant set it walks is the lever.

## Multiview

- **View counts beyond stereo.** The infrastructure scales past two views but
  nothing exercises it; the capability gate requires exactly two views. A view
  configuration with more views (quad view) needs the gate widened and the
  per-eye fallback kept for the cases it still rejects.

## Desktop mirror

With `OpenXR_mirror`, `Headset_view` (`src/editor/xr/headset_view.cpp`) copies
the first eye's render pass into the window's swapchain render pass with
`Blit_command_encoder::blit_framebuffer`, centring and cropping by the size
difference. OpenGL and Metal implement the swapchain destination (Metal
blits into the frame's drawable texture); Vulkan implements offscreen render
passes only (`vkCmdBlitImage`, covered by `Blit_framebuffer_test` on
MoltenVK and KosmicKrisp) and logs an error for a swapchain render pass,
whose image the swapchain acquires and layout-tracks. Remaining on Vulkan:
blit into the acquired window image of the frame - after `begin_swapchain`,
from the swapchain's tracked layout to `TRANSFER_DST_OPTIMAL` and back to
the layout the mirror render pass begins from - and verify the mirror with a
headset. A blit applies no output transfer, so mirror mode keeps the window
swapchain SDR with hardware sRGB encode (`Surface_create_info::shader_output_transfer`
off); `doc/plans/hdr_output.md` S11 replaces the blit by a pass that applies
the transfer.

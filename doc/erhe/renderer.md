# erhe_renderer

Stability: stable

## Purpose
GPU rendering utilities for debug visualization and text overlay in 3D viewports. Provides a debug line/shape renderer (compute-shader wide-line expansion plus a direct vertex-buffer path for triangles and thin lines), a 2D text renderer for in-viewport labels, a texture fullscreen renderer, and draw indirect buffer management for batched mesh rendering.

## Key Types
- `Debug_renderer` -- Central coordinator for debug line/shape rendering. Manages a stack of views, dispatches compute shaders to expand lines into triangles, and renders the results.
- `Primitive_renderer` -- Immediate-mode draw API obtained from `Debug_renderer::get()`. Provides `add_lines()`, `add_cube()`, `add_sphere()`, `add_uv_sphere()` (the faceted edges of `erhe::geometry::shapes::make_sphere()`), `add_cone()`, `add_capsule()`, `add_torus()`, `add_bone()` etc.
- `Debug_renderer_bucket` -- Groups draw calls by pipeline config (primitive type, stencil, visibility). Internally manages GPU ring buffers.
- `Debug_renderer_config` -- Selects primitive type, stencil reference, visible/hidden draw flags, and x-ray mode (hidden pass blends at full strength instead of the dim constant factor) for a bucket.
- `Text_renderer` -- Renders 2D text at 3D positions using a font atlas texture. Uses `erhe::ui::Font` for glyph layout.
- `View` -- Camera view data (clip_from_world matrix, viewport rect, FOV sides, pixel scale).

## Public API
- `Debug_renderer::get(config)` returns a `Primitive_renderer` for a given config.
- Frame slots: one device frame draws several views, and a view's lines may
  be recorded on one thread before another draws them. `begin_frame(viewport,
  views)` opens a slot for one view set and returns its id; `get()` records
  into the open slot; `compute()` expands every recorded draw not expanded
  yet (whichever slot it belongs to; a draw is expanded once); `render(encoder,
  render_pass, viewport, multiview, frame_slot)` draws one slot;
  `release_frames()` releases every slot's ring buffer ranges once per device
  frame, after the last `render()`, and resets the slot ids to 0. A slot that
  was recorded but never rendered is released all the same.
- Frames in flight: the recording state (the slots and their views, the view
  stack, every bucket's draws, the text prints and the current text slot) is
  kept once per device frame in flight
  (`Device::get_number_of_frames_in_flight()`, sized at construction), and
  every entry point works on the frame of the role-keyed
  `Device::get_frame_index()`. The main thread records into the frame it
  prepares while the render thread expands, draws and releases the frame it
  renders, and slot ids count from 0 within each device frame. The first
  recording of a device frame claims its entry, verifies that the frame
  which used it before released it, and copies the live line settings
  (`set_line_bias_margin`, `set_anti_aliasing`, written by the main thread)
  into it; `get_line_bias_margin()` / `get_anti_aliasing()` return the
  calling role's frame copy, which the buckets write to the view UBO, so a
  setting change applies from the next device frame recorded after it; `render()` verifies that the slot was
  opened in the calling role's frame. `compute()`, `render()` and
  `release_frames()` assert the render thread and the `r_render` phase
  (no-ops in programs that set no roles). A bucket that `get()` creates
  while the render role iterates the buckets is guarded by a mutex; the
  render role iterates the buckets that existed when it started.
- `Text_renderer::set_frame_slot(slot)` tags the prints that follow (the
  caller passes the debug renderer's slot, so a view's text and lines travel
  together); `print(position, color, text)` queues text (8-bit RGBA);
  `render(encoder, render_pass, viewport, multiview, frame_slot,
  color_scale)` draws and releases one slot's prints, with the text colors
  multiplied by `color_scale` (the SDR white level on an scRGB swapchain,
  1.0 otherwise); `release_frames()` drops the prints never drawn. The slot
  restarts at 0 in each device frame. A program
  with one view (the init pump, power_deluxe) prints into slot 0 and renders it.
- The constructor's `outline_ratio` (default 0, none) draws the text with a
  black outline of that fraction of the font size, which the layout leaves
  out; the editor uses one logical pixel at the default size.
- `Text_renderer::font_size()` is in framebuffer pixels. The editor passes the
  `font_size` of `config/editor/text_renderer.json`, which is in logical
  pixels, multiplied by the window's `Context_window::get_scale_factor()`
  (unscaled in a headset session, whose views share the font).
  `set_font_size(command_buffer, font_size)` makes the font again when the
  window's scale changes. Each device frame holds the font its first print
  found, so a frame the render thread still draws keeps its own. Code that
  places text spaces it by `font_size()` and `measure()`.

## Dependencies

The library has two targets. `erhe::text_renderer` holds `Text_renderer` and the loggers, and
links neither `erhe::scene` nor, through it, Geogram; a program that needs nothing else of
the library links it alone (power_deluxe). `erhe::renderer` holds the rest and links `erhe::text_renderer`, so its users
have both. The includes are `erhe_renderer/...` for both.

- erhe::graphics (Device, Ring_buffer_client, Shader_stages, Pipeline, Texture)
- erhe::scene (Camera, Transform -- for sphere/cone rendering)
- erhe::primitive
- erhe::ui (Font for text rendering)
- erhe::math (Viewport)
- erhe::dataformat (Vertex_format)
- erhe::verify
- glm, etl

## Notes
- Debug rendering has two paths, selected per bucket from its config (compute shaders are required on every backend, so there is no capability fallback):
  1. **Compute shader** (wide lines): lines stored as SSBO data, expanded to triangles by compute shader, rendered as GL_TRIANGLES.
  2. **Direct** (triangles, thin lines): vertices drawn straight from the vertex buffer with the primitive's own topology.
- `Debug_renderer_config::primitive_type` is `line` (the default) or `triangle`; any other type fails an `ERHE_VERIFY` when its bucket is created. There is no point primitive.
- Debug lines write no depth, except in a bucket with
  `Debug_renderer_config::write_depth`: its visible pass's core draw writes
  depth (the fringe and the hidden pass do not), so a compositor that depth
  tests layers against the frame's depth sees the lines. The headset's
  controller ray to a tool or rendertarget uses it
  (`doc/editor/tools.md` "Headset controller ray").
- Buckets use `etl::vector` (fixed capacity) so that element addresses remain stable.
- `Primitive_renderer` is move-only; obtain one per frame per config.
- `Primitive_renderer::set_minor_lines(Minor_lines::skip)` makes the shape
  helpers (`add_sphere`, `add_uv_sphere`, `add_cone`, `add_capsule`, `add_torus`) emit only
  their self-visible, major-style lines and skip the minor-style parts behind
  the shape's own silhouette (default `draw`).
- `Primitive_renderer::set_minor_line_renderer(other)` routes those
  minor-style lines through `other`'s bucket (only the bucket is kept, so
  `other` may go out of scope). With that bucket one stencil reference below
  the renderer's own, the major-style lines win every pixel they share with
  a minor-style line whatever order the helper emits them in; in a single
  bucket the first fringe to land on a pixel keeps it ("Line anti-aliasing"
  below), so a self-occluded segment emitted first cuts the visible outline
  at their shared pixels. The Create window previews use references 2 and
  1 (`Create_shape::get_line_renderer`).

## Compositor quads

A quad that an OpenXR compositor draws over the frame is not in the frame's depth. `View::world_from_clip_quads` names
such quads, and what a bucket with `Debug_renderer_config::clip_by_quads` draws is discarded behind them, in each view
and in both passes, x-ray buckets included (`erhe_clip_quads.glsl`). Only such a bucket in a multiview pass uses the shader
variants with that discard (`ERHE_CLIP_BY_QUADS`), so the other lines and triangles keep their early depth test. The CPU makes one matrix for each view and quad
that maps window coordinates to the place on the quad and to the quad's depth. The quads are not drawn into the frame's
depth: the compositor tests them against that depth, and a surface at the quad itself would hide parts of the quad.
Set `write_depth` for what shall show before a quad.

## Line widths
`Primitive_renderer::set_thickness(t)` sets the width of the wide lines that
follow (the compute path; thin lines are one pixel):
- **Negative** `t`: a constant screen-space width of `-t` logical pixels. It is
  multiplied by `View::pixel_scale` (physical pixels per logical pixel of the
  render target: the window display scale for a desktop viewport, 1.0 for a
  headset eye) to get framebuffer pixels, and does not depend on the viewport
  size, the projection or the field of view. `set_thickness(-4)` with pixel
  scale 1.5 draws a line 6 framebuffer pixels wide.
- **Positive** `t`: a distance-scaled width, a size in the world; its pixel
  width grows with the viewport like other projected geometry.

`Primitive_renderer::add_lines(transform, color, width0, width1, lines, normals)` gives each
end of the lines a width of its own, both negative or both positive; the width changes
linearly between them. An end of width 0 narrows to a point, without a cap: an anti-aliased
line fades out over the length where it is thinner than a pixel. It needs a wide line bucket.
The outline of a line whose ends differ in width - also of a distance-scaled one whose ends
differ in distance - is the hull of its two round caps, so one seen along its axis is the
wider cap. The fragment shader computes it (`get_tapered_line()`); the ribbon's sides are the
common tangents of the caps, or a rectangle when the half width changes by more than half the
length.

`Primitive_renderer::add_dots(color, dots)` draws filled circles that face the viewer, each
with a diameter of its own in the same units (`Dot`), from two vertices each: the line
shaders draw a line without a length as its round caps. It needs a wide line bucket.

`Debug_renderer::view_from_camera()` takes the pixel scale; the editor passes
the window's `Context_window::get_scale_factor()`. `erhe_renderer_gpu_tests`
(`src/erhe/renderer/test/`) draws lines through `Debug_renderer` into
offscreen targets and checks the exact pixel width across viewport sizes,
fields of view, orthographic projection and pixel scales, and the
anti-aliased edge profiles below.

## Line anti-aliasing

`Debug_renderer::set_anti_aliasing(Anti_aliasing)` selects the edge treatment
of the wide lines (default `on`; the editor exposes it as "Anti-aliased
Lines" in the Debug Visualizations Style section of the Settings window and
applies it at startup and on the edit). It takes effect from the next
device frame whose recording starts after the call (frames in flight,
above).

- **On**: analytic coverage. In framebuffer pixels, with `h` the half width
  and `d` the distance of the fragment centre from the segment (round caps;
  for a tapered line `h` plus the signed distance to its outline),
  the geometric half width is `hg = max(h, 0.5)`, the compute shader builds
  the ribbon `hg + 0.5` wide on each side and at each end (a one-pixel
  fringe), and the fragment shader outputs premultiplied color scaled by
  `coverage = clamp(hg + 0.5 - d, 0, 1) * min(1, 2h)`. The coverage
  integrated across the line equals the width for every width: a line
  thinner than a pixel keeps a one-pixel footprint and fades by alpha
  instead of flickering between pixel centres. Zero-coverage fragments are
  discarded. The hidden pass draws the same coverage at the bucket's dim
  factor (0.1, 1.0 for x-ray) from its own fragment shader variant
  (`ERHE_DEBUG_LINE_HIDDEN`), blending premultiplied like the visible pass.
  Each pass is two draws of the same triangle range: the core draw keeps
  the fully covered fragments, the fringe draw (`ERHE_DEBUG_LINE_FRINGE`)
  the partial ones. A line thinner than a pixel is fringe only.
- **Off**: the ribbon is exactly the line width and its rasterized edge is
  the line edge (binary, smooth only under MSAA); the round caps are cut by
  the distance test.

Stencil inside a bucket: the core draw compares `greater_or_equal` (the last
fully covered fragment wins, so translucent lines of one bucket blend where
they overlap; the selection minor lines and the shadow-fit visualizations use
alpha below 1), the fringe draw compares `greater` (the first partial
fragment wins a pixel and none draws over a core pixel). Overlapping fringes
therefore never blend twice: the round caps at a polyline joint and a line
drawn twice render exactly as one line. Where the fringes of two different
lines cross, the pixel shows the first line's coverage rather than the
union. Draw order per bucket is hidden core, hidden fringe, visible core,
visible fringe. Across buckets a higher stencil reference still wins
regardless of draw order. With anti-aliasing off there are no partial
fragments and each pass is one draw. The direct tier (thin one-pixel lines,
filled triangles) is unchanged.

Cost: `erhe_renderer_gpu_tests --gtest_filter=*aa_cost*` reports the
render-pass GPU time of 2000 random wide lines at 1920 x 1080 with
anti-aliasing off and on (the second draw re-rasterizes the ribbons); the
accepted cost of the anti-aliased path is about 1.7x the binary path on the
first machine measured (Vulkan and OpenGL, integrated GPU) and 2.0x on an
Apple M4 Pro (Metal). The test is a regression tripwire, not a benchmark: GPU
contention or a clock ramp moves a single run's ratio by tens of percent, so
it fails only when a mode produced no measurement or the ratio exceeds 3.0
(`c_max_cost_ratio`). The off, on and ratio values are logged to
`logs/log.txt` and recorded as the test properties `off_ms`, `on_ms` and
`cost_ratio`.

## Future work

- [plans/debug_renderer_anti_aliasing.md](../plans/debug_renderer_anti_aliasing.md) - joined polylines for the shape outlines, content wide lines, Metal run.

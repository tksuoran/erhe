# Metal Graphics Backend

Stability: mostly stable

> This Metal backend was substantially created by Claude (Anthropic),
> with architectural guidance and review from Timo Suoranta.

## Overview

The Metal backend implements the `erhe::graphics` abstraction layer using Apple's Metal API via the `metal-cpp` C++ wrapper. It provides feature parity with the OpenGL backend for core rendering on macOS.

### Build Configuration

Select Metal backend via configure script:
```bash
scripts/configure_xcode_metal.sh
cmake --build build_xcode_metal --target editor --config Debug
```

CMake option: `ERHE_GRAPHICS_API=metal`, which defines `ERHE_GRAPHICS_API_METAL`. The Metal 4 backend (`ERHE_GRAPHICS_API=metal4`, `doc/erhe/metal4_backend.md`) defines it too, plus `ERHE_GRAPHICS_API_METAL4`. The metal-cpp headers are fetched via CPM from `bkaradzic/metal-cpp`.

## Architecture

### File Structure

All Metal-specific code lives in `src/erhe/graphics/erhe_graphics/metal/`:

| File | Purpose |
|------|---------|
| `metal_device.cpp/hpp` | MTLDevice creation, format properties, device info |
| `metal_command_buffer.cpp/hpp` | `Command_buffer_impl` owning a real `MTL::CommandBuffer` (begin/commit, completion handlers) |
| `metal_buffer.cpp/hpp` | MTLBuffer with StorageModeShared (persistent mapping) |
| `metal_texture.cpp/hpp` | MTLTexture creation, texture views for array slices |
| `metal_sampler.cpp/hpp` | MTLSamplerState with argument buffer support |
| `metal_render_pass.cpp/hpp` | MTLRenderPassDescriptor, encoder lifecycle, static binding map |
| `metal_render_pipeline.cpp/hpp` | Up-front render pipeline objects (mirror of the Vulkan `Render_pipeline`) |
| `metal_compute_pipeline.cpp/hpp` | Up-front compute pipeline objects (mirror of the Vulkan `Compute_pipeline`) |
| `metal_render_command_encoder.cpp/hpp` | Pipeline state, depth/stencil, draw calls, multi-draw-indirect |
| `metal_compute_command_encoder.cpp/hpp` | Compute dispatch (wide lines, storage-image LUT generation) |
| `metal_blit_command_encoder.cpp/hpp` | Buffer-to-texture copies |
| `metal_command_encoder.cpp/hpp` | UBO/SSBO buffer binding with identity index mapping |
| `metal_bind_group_layout.cpp/hpp` | Bind group layout (referenced by the binding-map machinery below) |
| `metal_shader_stages.cpp/hpp` | Binding map types (UBO/SSBO Metal index lookups) |
| `metal_shader_stages_prototype.cpp` | GLSL-to-SPIRV-to-MSL compilation, explicit resource bindings |
| `metal_texture_heap.cpp/hpp` | Argument buffer for texture arrays (sampler heap) |
| `metal_vertex_input_state.cpp/hpp` | Vertex descriptor setup |
| `metal_pixel_format_table.cpp/hpp` | Pixel format conversion table |
| `metal_helpers.cpp/hpp` | Enum conversion utilities |
| `metal_debug.cpp` | Debug labels |
| `metal_scoped_debug_group.cpp/hpp` | Scoped debug groups (pushDebugGroup/popDebugGroup) |
| `metal_gpu_timer.cpp/hpp` | `Gpu_timer` backend: counter sample buffer pool, per-command-buffer timestamp records |
| `metal_surface.hpp/mm` | CAMetalLayer integration with SDL |
| `metal_swapchain.cpp/hpp` | Swapchain with app-managed depth texture |
| `metal_implementation.mm` | metal-cpp implementation defines |
| `metal_error_handler.mm` | Objective-C error handler registration |

Note: the explicit `Command_buffer` API is fully implemented on Metal --
`Command_buffer_impl` owns a real `MTL::CommandBuffer` (this supersedes the
earlier migration note that described it as a stub).

### Shader Compilation Pipeline

GLSL source -> glslang (GLSL to SPIR-V) -> SPIRV-Cross (SPIR-V to MSL)

Compiled SPIR-V binaries are cached on disk under `<exe>/spirv_cache/`,
keyed by a hash of the final GLSL source (after preamble injection and
define expansion). Subsequent runs read from the cache instead of
re-invoking glslang.

Key SPIRV-Cross options:
- MSL version 3.2 (Metal 3 / `GPUFamilyMetal3` is required at runtime;
  MSL 3.2 needs macOS 15 or later)
- `argument_buffers = true`, Tier 2
- `force_active_argument_buffer_resources = true`
- Descriptor set 0: discrete (UBOs/SSBOs as individual `[[buffer(N)]]`,
  plus dedicated samplers as `[[texture(N)]]`/`[[sampler(N)]]`)
- Descriptor set 7: argument buffer for texture-heap sampled images

### Precise arithmetic

GLSL `precise` (SPIR-V `NoContraction`, used for the view-relative and
light-relative positions of the shadow lookups) reaches MSL as calls to
SPIRV-Cross helpers (`spvFAdd`, `spvFSub`, `spvFMul` and the matrix
forms). From MSL 3.2 the SPIRV-Cross fork pinned in `CMakeLists.txt`
emits them as ordinary inlinable functions whose bodies start with
`#pragma metal fp math_mode(safe)` and `#pragma metal fp contract(off)`,
which keeps each operation exact. Below MSL 3.2, and in upstream
SPIRV-Cross, the helpers are declared `[[clang::optnone]]`: Apple's
compiler cannot inline them, and on Bistro (43 lights, M4 Pro) the
forward pass costs about four times as much as with the inlined helpers.
MoltenVK compiles the Vulkan backend's shaders with its own bundled
SPIRV-Cross and has the optnone cost until it ships the change.

### Explicit Metal Buffer Index Layout

All Metal buffer indices are explicitly assigned during SPIRV-Cross compilation via `add_msl_resource_binding()`, eliminating runtime remapping:

```
Index 0-12:  UBOs/SSBOs (= GLSL binding number, identity mapping; 9 is the
             scene renderer's light shading records, 10 its light cluster
             lists, 11 its hot shadowed light records, 12 its world-space
             shadow transforms)
Index 13:    Acceleration structure (ray queries)
Index 14:    Texture argument buffer
Index 15:    Fragment argument buffer (fragment functions' dedicated
             samplers; a layout with one verifies no UBO/SSBO binding is 15)
Index 16+:   Vertex attributes (vertex_buffer_index_offset)
```

The Metal backends bind no push constants: a shader that declares a
`push_constant` block fails to compile (SPIRV-Cross would give it an
automatic index that collides with the identity-mapped ones). The GLSL
preamble does not define `ERHE_DRAW_ID` on Metal; draws name their records
by `first_instance` (`doc/erhe/graphics.md` "Draw records").

### Two Sampler Binding Paths: Texture Heap vs. Dedicated Bindings

Sampled images take one of two completely different routes through the
Metal backend, distinguished by the `is_texture_heap` flag on each
`Bind_group_layout_binding` entry of type `combined_image_sampler`. The
caller sets the flag when declaring the binding; `Bind_group_layout_impl`
mirrors every binding into a private `Shader_resource` of type `samplers`
(the synthesized "default uniform block"), and the Metal shader-stages
prototype reads that block to classify each sampled image it finds in the
SPIR-V binary.

**Path A -- Texture-heap samplers** (`is_texture_heap = true`).

These are bindless / argument-buffer samplers like `s_textures[64]` for
material texture arrays, `s_texture_array` for the imgui sampler2DArray, or
the implicit `s_texture` array that `gl_bind_group_layout.cpp` /
`metal_bind_group_layout.cpp` append when a caller does not declare one
explicitly. They live in descriptor set 7 (an argument buffer at
`[[buffer(14)]]`) with deterministic `[[id(N)]]` values, and are populated
via `Texture_heap::allocate(texture, sampler)` + `Texture_heap::bind()`.

Layout formula (the texture heap and the shader emitter compute the same
result from the matching sampler declarations in the layout's default
uniform block, sorted by GLSL binding):

```
For each is_texture_heap sampler with array_size S:
  texture_id = running_offset
  sampler_id = running_offset + S
  running_offset += 2 * S
```

The classification is **explicit**, not derived from `array_size > 1` --
that historical heuristic mis-classified scalar dedicated samplers and
arrays of size 1.

**Path B -- Dedicated samplers** (`is_texture_heap = false`).

These are named samplers like `s_shadow_compare`, `s_input`, `s_depth`, or
`s_tex0/1/2`. In vertex and compute functions they stay in discrete set 0
with explicit `[[texture(N)]]/[[sampler(N)]]` indices; fragment functions
read them from the layout's fragment argument buffer (below). The host side
binds them via:

```cpp
encoder.set_sampled_image(/*binding_point=*/0, *texture, *sampler);
```

The shader-stages prototype pins every dedicated sampler of the vertex and
compute functions to `[[texture(N)]]` with N = its GLSL binding
(`binding_point + bind_group_layout->get_sampler_binding_offset()`, which
mirrors how SPIRV-Cross numbers them after the buffer bindings) and
`[[sampler(M)]]` with M = the layout's compact dedicated-sampler slot, and
every dedicated sampler of a fragment function to its fragment argument
buffer entry (below). A texture-heap sampler used in a vertex function
fails compilation (the heap is bound for the fragment and compute stages
only). `set_sampled_image` binds the texture and sampler to the render
stages the binding's `stage_flags` declare: `setVertexTexture` /
`setVertexSamplerState` at the same N and M for `Shader_stage_flags::vertex`
(e.g. `s_shadow_no_compare`, which `shadow_debug.vert` samples), the
fragment argument buffer table for `fragment`, both for both. A binding
with neither stage is a configuration error (VERIFY). Only the dedicated
samplers a stage other than fragment reads get a compact slot, so the
16-slot limit of `[[sampler(M)]]` (VERIFY at layout creation) counts those
alone; a fragment-only sampler lives in the fragment argument buffer and
any number of them fit (the texture graph samples one buffer texture per
sampler, over 20 in some imported Material Maker graphs). A vertex or
compute function that uses a fragment-only sampler fails compilation.

**Fragment argument buffer.** A render pipeline that executes indirect
command buffers (`Indirect_count_draw_support::enabled`, "Multi-Draw
Indirect") must not have a fragment function with directly bound textures
or samplers, so no fragment function has any: `Bind_group_layout_impl`
collects the dedicated samplers whose `stage_flags` include the fragment
stage, in ascending GLSL binding, as the entries of one Tier 2 argument
buffer (descriptor set 6, `[[buffer(15)]]`; entry k has its texture at
`[[id(2k)]]` and its sampler at `[[id(2k + 1)]]`) with an
`MTL::ArgumentEncoder` built from the same ids and texture types. The
shader-stages prototype pins every such sampler of a fragment function to
its entry and fails the compile unless the function declares every entry
(the layout's samplers are all declared in every shader and
`force_active_argument_buffer_resources` keeps the unused ones, so the
buffer layout is the same in every fragment function of the layout). On the
host, `set_sampled_image` stores the fragment half of a binding in the
active render pass's table (`Render_pass_impl::set_fragment_argument()`;
another layout starts the table over), and every draw first calls
`Render_pass_impl::flush_fragment_arguments()`, which, when the table
changed, encodes it into a fresh ring buffer range, binds the range at
`[[buffer(15)]]` of the fragment stage, makes its textures resident
(`useResource(Read | Sample, Fragment)`) and releases the range (the ring
keeps it until the frame retired). A binding read by both stages (for
example `s_shadow_no_compare`, which `shadow_debug.vert` samples) is bound
both ways by the same `set_sampled_image` call, so the two paths always see
the same texture and sampler. The answer to "do comparison samplers work
from an argument buffer on Apple GPUs" is yes (M4 Pro): every
`Sampler_comparison_test` case samples its depth texture through the
fragment argument buffer, and `Sampler_comparison_test.
less_or_equal_indirect_count_draw_pipeline` creates its pipeline with
`Indirect_count_draw_support::enabled`, which the direct bindings made
Metal refuse.

`set_sampled_image` reads the `Sampler_aspect` (`color` / `depth` /
`stencil`) from the matching `combined_image_sampler` entry in the active
`Bind_group_layout`. The aspect is not strictly needed on Metal (the
texture object encodes the format), but it has to match what the bind
group layout declared so the cross-backend path matches Vulkan.

Renderers using the dedicated-sampler path: `Light_buffer` (shadow maps),
`post_processing` (`s_input`/`s_downsample`/`s_upsample`), `text_renderer`
(`s_texture`, optional `s_vertex_data`), `imgui_renderer`
(`s_texture_array`).

### Texture Heap

The texture heap manages Path A samplers through Metal argument buffers.

- Constructor takes a `Bind_group_layout*` and reads
  `bind_group_layout->get_default_uniform_block()` to discover the
  texture-heap samplers. Iterates only the members with
  `get_is_texture_heap() == true` when computing argument buffer slot
  layout. Dedicated samplers are skipped -- they are bound via
  `set_sampled_image` instead.
- Argument buffer uses ring buffer allocation (fresh region per encode, no
  aliasing across render passes). A ring buffer range stays valid only
  through the frame that allocated it, so the argument buffer is encoded
  again in every frame that binds the heap, not only when its slots change.
- `allocate(texture, sampler)` returns a material index into the
  texture-heap sampler's array; the shader reads this index from the
  material UBO and samples via `s_textures[index]` / equivalent.
- `allocate()` also takes the Metal texture and sampler handles of the slot.
  `bind()` and the argument buffer encode may run on the render thread after
  the main thread destroyed a `Texture` the heap names; the Metal object lives
  until the frames in flight complete, the `Texture` does not, so they never
  read the `Texture` again (`metal4_texture_heap` does the same).
- `bind()` encodes when the slots changed or the current argument buffer
  was encoded in an earlier frame, then calls `setFragmentBuffer` +
  `useResource(Read | Sample)` for the fragment stage only (a vertex
  function cannot use the heap, see "Path B" above).
  Buffers (`set_buffer`) are bound to both render stages.
- No pipeline change detection or re-encoding -- layout is fixed at
  construction.
- Material textures occupy `[0, used_slot_count)` in the argument buffer.
  There are no "reserved slots" for named samplers anymore -- dedicated
  samplers (shadow, post-process inputs, etc.) live in discrete set 0 and
  never consume argument-buffer slots.

### Block compressed formats

`get_format_properties()` reads the generated table
(`metal_pixel_format_table.cpp`, `scripts/metal_format_tables/generate.py`)
for the GPU family the device resolves, Apple families before Mac2. The table
holds ASTC LDR rows, filterable in every Apple family and absent in Mac2. BC is
not read from the table: it is filterable where
`MTL::Device::supportsBCTextureCompression()` is true (read once at device
init, which includes the Apple7 and Apple8 Macs the table lacks) and
unsupported otherwise. The M4 Pro reports BC and ASTC 4x4 on Metal and Metal 4,
so the texture graph can compress its bakes in either family
(`doc/editor/graph_texture.md` "Bake format"). BC7 and ASTC 4x4 blocks come
from the compute encoder (`doc/erhe/graphics.md` "Compute block encoder"),
those of BC5 and BC4 and of ASTC with alpha from the CPU encoders; they are uploaded with the blit
copies, which derive the pitches of a block compressed copy. Test: `erhe_graphics_gpu_tests`
`Gpu_test.device_caps_block_formats_upload_and_sample`.

### Coordinate Conventions

| Property | Metal | OpenGL (with clip control) | Vulkan |
|----------|-------|---------------------------|--------|
| NDC Y direction | Up | Up | Down |
| NDC depth range | [0, 1] | [0, 1] | [0, 1] |
| Framebuffer origin | Top-left | Bottom-left | Top-left |
| Texture origin | Top-left | Bottom-left | Top-left |
| Viewport Y transform | `(1 - y_ndc) * h/2 + oy` | `(y_ndc + 1) * h/2 + oy` | `(y_ndc + 1) * h/2 + oy` |
| Clip space Y flip needed | No | No | Depends |

Metal's viewport transform uses `window_y = (1 - y_ndc) * height/2 + originY`, which maps positive NDC Y to the top of the screen despite the top-left framebuffer origin. This means **no projection Y-flip is needed** for Metal -- the standard OpenGL-convention projection matrix works directly.

The `erhe::math::Coordinate_conventions` class bundles all convention parameters and is passed through the rendering pipeline as a single value:

```cpp
class Coordinate_conventions
{
public:
    Depth_range        native_depth_range;  // [0,1] or [-1,1]
    Framebuffer_origin framebuffer_origin;  // top-left or bottom-left
    Texture_origin     texture_origin;      // top-left or bottom-left
    Clip_space_y_flip  clip_space_y_flip;   // disabled for OpenGL and Metal
};
```

`Clip_space_y_flip` replaces the previous `Ndc_y_direction` enum. It directly answers the question "does the projection need to negate Y?" rather than requiring the application to derive this from framebuffer origin and NDC direction. For Metal, it is `disabled` because the viewport transform handles the Y mapping.

Convention-dependent adjustments in the codebase:

- **Projection matrix**: negates Y column when `clip_space_y_flip == enabled` (currently no backend needs this)
- **Winding order**: `Rasterization_state::with_winding_flip_if()` compensates for the winding reversal caused by projection Y-flip
- **Screen-space math**: `unproject()` and `project_to_screen_space()` negate the Y scale term for `Framebuffer_origin::top_left` to match the viewport transform inverse
- **Mouse input**: `get_viewport_from_window()` flips Y only for `bottom_left` framebuffer origin
- **Shadow maps**: `texture_from_clip` matrix accounts for framebuffer origin
- **Text renderer**: applies `y_scale` based on framebuffer origin for glyph orientation
- **Wide line compute shaders**: `vp_y_sign` uniform adjusts screen-space coordinates for fragment shader `gl_FragCoord` matching
- **ImGui renderer**: `get_rtt_uv0()`/`get_rtt_uv1()` flip UVs for render-to-texture based on texture origin

### Texture Clear

Metal's `clear_texture` for color textures uses `MTL::Texture::replaceRegion()` (shared/managed storage) or a staging buffer blit via `MTL::BlitCommandEncoder` (private storage). This avoids requiring `MTLTextureUsageRenderTarget` on textures that are only sampled. Depth/stencil clears use a render pass with `MTLLoadActionClear`.

### Stencil Support

Metal `DepthStencilDescriptor` configures front/back face stencil operations,
compare functions, read/write masks. Stencil reference values set on the
render command encoder via `setStencilFrontReferenceValue` /
`setStencilBackReferenceValue`.

`Device::choose_depth_stencil_format()` honours
`format_flag_require_stencil` and returns `format_d32_sfloat_s8_uint` when
the caller asks for a packed depth+stencil format. The
`Render_pipeline_create_info::set_format_from_render_pass()` swapchain
branch picks up the stencil format from `desc.stencil_attachment` when set.
Leaving it `Invalid` there is what Metal pipeline validation flags as a
stencil format mismatch.

### MSAA Depth/Stencil Resolve

Metal supports resolving the depth and stencil aspects of an MSAA texture
into a single-sample texture via `MTLMultisampleDepthResolveFilter` /
`MTLMultisampleStencilResolveFilter`. The `erhe::graphics::Resolve_mode`
enum (`sample_zero` / `average` / `min` / `max`) maps to these filters.

### Swapchain

The Metal swapchain provides only a color texture (from CAMetalLayer's
`nextDrawable`) and no depth-stencil texture (`has_depth()` is false); the
swapchain render pass composites the window without depth.

Windowed resize needs no backend code: SDL's Metal view sets the layer's
`drawableSize` from the view's backing size on every resize
(`SDL_cocoametalview.m`, `updateDrawableSize`), the swapchain render pass
takes its size from the frame's drawable texture, and the editor sizes its
render targets from the window size the frame packet carries. Verified
interactively (windowed Debug editor, tier S): drag-resizing larger, smaller
and in quick succession, moving between a 2x external display and the 2x
built-in one (the display refresh resolver re-fed on each move), and
switching the external display between 2x and 1x modes under the running
editor - the viewports and ImGui filled the window at the right scale
throughout and `capture_screenshot` returned each new size. The headless
window never changes size (as with Vulkan's `Emulated_swapchain_impl`), so
the emulated ring is created once.

`Swapchain_impl` serves windowed and headless runs. In a windowed run
the context window hands out an SDL Metal view, `Surface_impl` owns the
`CAMetalLayer`, and each frame draws into a layer drawable which
`Device_impl::submit_command_buffers` hands to `presentDrawable`.

In a headless run (`Window_mode::headless`) there is no layer (`Surface_impl::is_headless()`),
and the swapchain renders into an emulated backbuffer instead: a ring of three
offscreen `MTL::Texture` color targets in the layer format
(`BGRA8Unorm_sRGB`, render target + shader read, private storage), sized from
`Context_window::get_width/get_height` and created once at construction.
`begin_frame` advances the ring index, `get_current_color_texture` hands the
current ring texture to the swapchain render pass exactly where the drawable
texture goes, no drawable is acquired so nothing is presented, and frame pacing
is the device's own completion tracking. This mirrors the Vulkan backend's
`Emulated_swapchain_impl`. The editor's `--headless` selects it; the requirements and the
verification list live in [`metal-headless.md`](metal_headless.md).

Screenshot capture (`Device::capture_last_frame`) differs accordingly. Windowed,
a drawable cannot be read after presentation, so capture is armed
(`Device::request_frame_capture`) and the swapchain render pass epilogue blits
the composited drawable into a persistent shared buffer on the frame's own
command buffer; an 8-bit layer is copied and an EDR (`RGBA16Float`) layer is
clamped to SDR white (1.0) and sRGB encoded. Headless, the ring textures stay owned and readable, so
`request_frame_capture` is a no-op and `capture_last_frame` blits the ring
texture of the newest composited frame that has ended (frame pipelining may
have the render thread compositing the next one) on a fresh command buffer
and waits for it, returning the frame synchronously on the first call.

### Frame pacing

`Device_impl::init_frame_pacing` (constructor tail, after the surface) feeds
the window-side display refresh source to `Display_refresh_resolver` (the
display the window is on, re-fed on `register_display_changed_callback`)
and ends the resolver's init calibration with `skip_calibration`: the
calibration is a Vulkan swapchain feature, and a resolver left calibrating
keeps the pacer actuators idle. The window display mode is the only refresh
source on Metal.

The tier (`doc/frame_pacing/capability_tiers.md`) resolves to M (full
pacing, the editor's tier W path) for `auto` and `w`, to S (slop servo) for
`s`, and to OFF for `off`, headless (no layer) and `force_disable_vsync`.
`Surface_impl::apply_frame_pacing_tier` gives tiers M and S a display-synced
layer with three drawables. Two drawables, the analogue of the Vulkan tier S
minimum image count, halve the windowed cadence: on a 120 Hz display the
editor ran at 60 Hz with the servo idle, because the compositor holds the
displayed drawable until the next one replaces it.

Presentation, in `Device_impl::submit_command_buffers` for the command buffer
that carries the drawable:

- `Present_feedback` (shared with the drawable's presented handler, which
  Metal runs on its own thread, possibly after the device is gone):
  `presentedTime` becomes the frame record's `achieved_present_time`, and
  `wait_for_displayed_frame` (the FR5 present wait) waits on its condition
  variable until the frame's handler has run. A `presentedTime` of 0 (the
  compositor showed no frame of an occluded window, or the display sleeps)
  gives no feedback; 30 in a row are logged.
- `presentDrawable:atTime:` with the frame's target present time
  (`set_present_target_time`) minus the calibrated request offset (below),
  or a quarter period without a calibration. The C15 holdback deadline is
  ignored: targets are honored, and the presenting commit also carries the
  frame's GPU work.
- The completion handler writes `gpu_frame_begin` / `gpu_frame_end` from
  `GPUStartTime` / `GPUEndTime`.
- `Device::is_present_target_time_honored` is true in tier M, so the editor
  gives the pacer an estimated deadline offset
  (`doc/frame_pacing/algorithm.md` section 3.3).

Tier M runs the present calibration (`Device_impl::run_present_calibration`,
`metal_device_present_calibration.cpp`; the backend-neutral algorithm,
shared with the Vulkan `VK_GOOGLE_display_timing` path, is
`present_calibration_runner.cpp`) at the end of `init_frame_pacing`,
before the application's first frame, because the compositor's timing
depends on the display mode. It first measures the GPU pre-warm kernel's
rate (below), which does not depend on the compositor, so a calibration
that stops early still enables the pre-warm. Then clear-only drawables on
the window's layer:

1. Grid: plain presents until 30 consecutive ones are displayed (bounded at
   2 s; the main run loop is serviced between them through
   `Surface_impl::service_main_run_loop`, since a window ordered on screen
   during init is composited only once a Core Animation commit runs) give
   the period and the grid.
2. Request window: probes complete 3.5 periods ahead and request at the
   target minus 0 ... 2.5 T in T/4 steps, three passes; the request offset
   is the middle of the longest run of offsets whose probes displayed on
   target in the majority of passes. The compositor displays stretches of
   probes a refresh late at any offset (on the Dell at 120 Hz whole passes
   shifted by one, at the start of the stream and in its middle): requiring
   every pass on target found no offset in 4 of 10 launches.
3. Deadline: probes request at that offset and commit 0.5 ... 3 T before
   the target in T/8 steps, then twice more around the split; the deadline
   is the completion margin (target minus `GPUEndTime`) that best separates
   late from on-target probes, plus 1 ms. A coarse pass in which every
   displayed probe is late is most likely a pass the compositor displayed a
   refresh late as a whole (MoltenVK on the ProMotion panel, 1 launch in
   10; the request window phase had displayed this offset on target with
   3.5 T of margin), so it is left out of the fit and measured again, up to
   three passes.

The probes run as a steady stream, one every second vsync, so a probe a
refresh off does not take its neighbour's slot; probes presented one at a
time, each after its predecessor's display, met a compositor returning
from idle and displayed late at any margin. A batch whose commit margin
reaches past that spacing spreads its probes further (`floor(margin / T) +
1` vsyncs), so no probe is committed before its predecessor's target: two
probes queued together displayed late again from ~1.9 T of margin on (the
Dell at 120 Hz), samples the one-split deadline fit then read as
"everything late". The result
(`erhe::graphics::Present_calibration`, `Device::get_present_calibration`)
sets the request offset, and the editor gives the pacer the deadline as its
initial deadline offset and floor, with the estimate ceiling half a period
above (`erhe::frame_pacing::Deadline_offset_setup`; used while the refresh
period matches the calibrated one). It is logged
(`erhe.graphics.display_refresh`) and reported with every probe by MCP
`get_frame_pacing_status` `present_calibration`. Without feedback (an
occluded window) or without an on-target request offset it logs why and tier M keeps the quarter period and the
estimator's 2.5 ms start.

A valid result is cached per display, display mode, OS build, GPU and present
path, and a later start on the same combination adopts it instead of running
the probes (the pre-warm rate is measured every start, and logged on its own
line); a display, mode or fullscreen change adopts the calibration of the new
key (this session's, else the cached entry) or clears it
(`doc/erhe/graphics.md` "Present calibration cache").

Tier M also starts the clock monitor (`Clock_monitor`,
`clock_monitor_apple.mm`). macOS has no public API for GPU or CPU clocks;
the monitor resolves the private IOReport framework with `dlopen` - "GPU
Stats" / "GPU Performance States" channel GPUPH (OFF and P1 ... P15) and
"CPU Stats" / "CPU Core Performance States" channels PCPU<cluster><core>0
(DOWN, IDLE and 19 voltage/performance states), residency per state - and
reads the DVFS tables of the `pmgr` IORegistry entry (`voltage-states9`
for the GPU in Hz, 338-1578 MHz on the M4 Pro; `voltage-states5-sram` and
`voltage-states13-sram` for the two P-core clusters in kHz, 1260-4512
MHz). A sample costs 0.15-0.25 ms (up to 1.7 ms), so a sampler thread
takes it, woken by each presenting command buffer's completion handler;
it writes `gpu_clock_ratio` and `cpu_clock_ratio` (average active clock
since the previous sample over the maximum; for the CPU, residency-weighted
over the P-cores, where the user-interactive main and render threads run)
and then the frame's GPU bracket, which the frame pacer's upshift test
uses (`doc/frame_pacing/algorithm.md` deviation 19). Measured on the Dell
at 120 Hz: at N=1 the GPU runs at 1470-1540 MHz (78-81 % busy) and the
P-cores at 92-97 % of their maximum; at N=2 the GPU at 1020-1160 MHz
median with dips to ~650 MHz (55 % busy) and the P-cores at ~53 %; the
work (stage time times clock ratio) stays the same (GPU ~5.0 ms, CPU
1.1-1.2 ms in Debug). Without IOReport, or with a state table that does
not match its DVFS table, the monitor logs why and reports 0 for that
part.

Tier M also creates the GPU pre-warm (`Gpu_prewarm`,
`metal_gpu_prewarm.cpp`): an ALU-only kernel (FMA loop over 65536
threads, one never-taken write) in its own command buffer after the
presenting one, ordered after it by an `MTLEvent` so it runs in the idle
gap (unordered it overlapped the frame and stretched its span). The frame
pacer requests it per frame (`Schedule_decision::prewarm_seconds`, handed
over by `Device::set_present_prewarm`) before an upshift; the iteration
count follows the kernel's measured duration per iteration, which the
present calibration seeds (`prewarm_seconds_per_iteration`) and the
editor's pre-warm depends on alone (not on the calibration's validity). The fill is
learned by the pacer (`doc/frame_pacing/algorithm.md` deviation 20): with
clear-only frames the governor ignores even 8 ms of the kernel per frame.

The window source also reports how the window's display presents
(`erhe::graphics::Display_presentation`, `Surface_impl::query_display_presentation`):
the `NSScreen` `minimumRefreshInterval` / `maximumRefreshInterval` of the
window's screen and whether the window is fullscreen. A screen whose
interval range is not a single value is a variable refresh rate display
(Adaptive-Sync, ProMotion); driven fullscreen it shows each drawable at its
`presentDrawable:atTime:` target, or when the drawable is ready if later,
with no compositor grid, so the presentation is `variable_refresh` with the
range. A window on the same display presents through the compositor's fixed
grid (measured on a 48-120 Hz panel: 8.344 ms windowed), so a windowed
presentation is `fixed_grid`. The report also carries the screen's
`displayUpdateGranularity` (`update_granularity`; 4.167 ms on the built-in
ProMotion panel), which the pacer uses as described in
`doc/frame_pacing/algorithm.md` deviation 26. It is re-read with the window period on a
display change, a mode change and entering or leaving fullscreen (the
window's display changed callback, which also fires on
`SDL_EVENT_WINDOW_ENTER_FULLSCREEN` / `LEAVE_FULLSCREEN`), logged on each
change (`erhe.graphics.display_refresh`, "display presentation: variable
refresh (fullscreen; display refresh interval 8.333 ... 41.667 ms = 24.0 ...
120.0 Hz, update granularity 4.167 ms)" on the ProMotion panel), reported by MCP
`get_frame_pacing_status` `display_refresh.presentation` and
`update_granularity_ms`, and handed to the resolver's presentation
callback (what the editor does with it: `doc/frame_pacing/inputs.md`
"Display kind"). The SDL fullscreen state is taken as direct to display:
what puts the compositor back in the path of a fullscreen window - an
overlay window, a non-opaque layer, the menu bar revealed - is not detected.
The Vulkan backend (MoltenVK, KosmicKrisp) reports `fixed_grid`.

The device logs the machine's thermal state at init and on every change
(`erhe::graphics::get_thermal_state`, `NSProcessInfo.thermalState`); MCP
`get_frame_pacing_status` reports it as `thermal_state`, and the live gate
prints it per run.

Measured on the built-in panel of an M4 Pro (Debug, default scene):

| display mode | request window | request offset | deadline | duration |
|---|---|---|---|---|
| fixed 60 Hz | 0 ... 0.75 T (1.0 T: a refresh early) | 0.38-0.5 T | 17.6-17.8 ms (1.06 T) | 2.9 s |
| ProMotion 120 Hz | 1.0 ... 1.75 T (0.75 T: a refresh late) | 1.38 T | 17.3-17.9 ms (2.1 T) | 1.5 s |
| Dell U2725QE 120 Hz (HiDPI 1920x720, backing 3840x1440) | 0 or 0.25 ... 0.75 T (1.0 T: a refresh early) | 0.38-0.5 T | 9.2-9.3 ms (1.11 T); some late probes at 10-22 ms margins | 1.5 s |

A ProMotion panel is the fixed-rate compositor with one more period of
pipeline. With the fixed quarter-period request every ProMotion frame
displayed a refresh late and the pacer locked at N=2 with about 80 ms
release to display; calibrated, 270 of 272 frames display on target at
35 ms, and with the cadence-scoped predictive downshift and the FIFO
anchor (`doc/frame_pacing/algorithm.md` deviations 17 and 18) tier M holds
N=1 at 27-29 ms (live gate in `doc/plans/frame_pacing_metal.md`).

Measured with a probe (Debug windowed editor, M4 Pro, external 120 Hz
display; the answers are in `doc/plans/metal_backend.md` item 5):
`steady_clock` and `CACurrentMediaTime` measured the same clock (offset
0.04 us) - but only until the first system sleep: `CACurrentMediaTime`
(`mach_absolute_time`) stops during sleep and `steady_clock` does not, so
after a night's sleep every target lay hours ahead and no tier M drawable
was displayed. `Frame_time_recorder::now()` therefore reads
`mach_absolute_time` on Apple, and Metal host times go into the records
unconverted; `presentedTime` lies on the
refresh grid (deltas 8.344 ms, p5 to p95 within 1 us, against the 8.333 ms
the window display mode reports); the presented handler runs 0.48 ms after
`presentedTime`, off the main thread; a presenting command buffer completes
at its GPU end, 16 ms before its drawable is displayed; targets are honored
windowed with `displaySyncEnabled` YES and NO (a 2T target step gives a
16.685 ms cadence). The windowed compositor needs a drawable about one
refresh period plus 1.5 ms before its vsync: with frames finishing 7 to 9 ms
before the target, 70 to 86 % displayed one refresh late, at 16 ms or more
none did. The pacer's fixed 2.5 ms deadline offset made 40 % of the frames
two refreshes long. With the estimated offset (claim C22), same build and
scene, 3 x 120 frames after 15 s:

| configuration | achieved cadence median / p95 | two-refresh frames | release to display median / p95 | learned offset |
|---|---|---|---|---|
| tier M, estimated offset | 8.34 / 8.34 ms | 1 of 348 | 19.8 / 25.9 ms | 9.19 ms |
| tier M, estimated, `ERHE_RENDER_THREAD=0` | - | 0 of 348 | 19.6 / 20.3 ms | 8.61 ms |
| tier M, estimated, second run | - | 219 of 273 (N=2) | 25.4 / 27.8 ms | 12.44 ms |
| tier M, estimated, `ERHE_FRAME_PIPELINING=0` | - | 273 of 273 (N=2) | 27.0 / 28.2 ms | 9.26 ms |
| tier S | 8.34 / 8.34 ms | 0 of 345 | 29.6 / 33.1 ms | - |

At N=2 the GPU clocks down and the presenting command buffer's span grows
(p95 7.6 ms, 11.6 ms without pipelining, against 6.0 ms at N=1; on the
ProMotion panel p90 9-10.7 ms with spans beyond T). The pacer judges each
cadence by the stage times measured at it (claims C23 and C24), so a
startup downshift to N=2 returns to N=1.

The records the tier S servo reads (`doc/frame_pacing/inputs.md` 3.2):

- `acquire_begin` / `acquire_end`: around `wait_for_presented_frame_slot` and
  `nextDrawable` in `Command_buffer_impl::begin_swapchain`, where
  presentation backpressure blocks.
- `fence_wait_duration`: the wait for frame `frame_id - N` in
  `acquire_frame_slot`.
- `present_request_time` / `present_return_time`: around the commit of the
  command buffer that carries `presentDrawable` (it does not block).
- `cpu_slot_end`: in `end_frame`, as in the Vulkan backend.

Tier S measured on the windowed Debug editor, 120 Hz display, default scene:

| configuration | loop median | servo sleep | `nextDrawable` wait |
|---|---|---|---|
| tier OFF (3 drawables) | 8.34 ms | 0 | 6.9 ms |
| tier S, 2 drawables, servo idle | 16.65 ms | 0 | 14.2 ms |
| tier S, 3 drawables | 8.58 ms | 7.2 ms | 5.6 ms |

With three drawables the sleep runs at its clamp (period - headroom) while
about 5.6 ms of drawable wait remains: the third drawable is queue depth
the servo cannot remove without presentation feedback. Frame pipelining on
or off measures the same.

### Framebuffer blit

`Blit_command_encoder::blit_framebuffer` copies with `copyFromTexture` when
the two color attachments share a pixel format. Otherwise Metal copies
would reinterpret the bytes, so the blit draws instead: a full-screen
triangle over the destination rectangle (viewport and scissor), reading a
2D view of the source subresource with `texture2d::read` at the fragment
position plus the origin offset, through a pipeline whose color attachment
converts to the destination format. The MSL source is compiled at runtime
once and its pipelines are cached per destination pixel format
(`Device_impl::get_blit_framebuffer_pipeline`); this suits normalized and
float formats. A swapchain render pass blits into the frame's drawable (or
emulated ring) texture, so it must come after `begin_swapchain`.

### Multi-Draw Indirect

Metal has no multi-draw indirect call. `multi_draw_indexed_primitives_indirect`
loops on the CPU over the draw count and issues one indirect
`drawIndexedPrimitives` per command, which reads that command's parameters
(index count, first index, base vertex, instance count, base instance) from the
indirect buffer on the GPU. Records are named by `Record_indexing::first_instance`
(`gl_InstanceIndex`, MSL `[[instance_id]]`, includes the base instance), so
`use_base_instance` is set. Nothing else changes between the draws: no
per-draw value is bound.

The GPU-read draw count (`use_draw_indirect_count`, `doc/erhe/graphics.md`
"Indirect count draws") goes through an indirect command buffer (ICB), since
an ICB command cannot itself be an indirect draw and Metal (3 or 4) has no
count draw:

- `Device_impl` compiles the kernel `erhe_encode_indexed_indirect_count_draws`
  from raw MSL at construction (`metal_indirect_count_draws.cpp`; SPIR-V
  cannot express `command_buffer`) and reports `use_draw_indirect_count` only
  when the library and pipeline build.
- `Compute_command_encoder::prepare_indexed_indirect_count_draws` writes its
  own range of the slot's table buffer (shared storage, used linearly through
  the frame, since the CPU writes all of a frame's tables before the GPU runs
  any: the ICB's `gpuResourceID`, the index buffers' `gpuAddress` and index
  size, the jobs) and dispatches the kernel
  over a (slot, job) grid with `dispatchThreads`, after `useResource(icb,
  Write)`. Thread (s, j) encodes command `command_offset + s` into the ICB
  entry of the same index with `render_command::draw_indexed_primitives`
  (index pointer advanced by `first_index`, base vertex, instance count, base
  instance) when `s` is below the job's count; thread (0, j) writes the job's
  `{location, length}` execution range. Entries past a count are never
  executed - the range excludes them - so they need no `reset()`.
- `Render_command_encoder::multi_draw_indexed_primitives_indirect_count(set,
  job)` verifies the bound pipeline supports indirect command buffers, calls
  `useResource` on the job's index buffer (read, vertex stage) and on the
  ICB once each per MTL render encoder (the encoder remembers the last ones
  made resident) and calls
  `executeCommandsInBuffer(icb, range_buffer, job * 8)`.
- The ICB (`drawIndexed`, `inheritPipelineState`, `inheritBuffers`, bind
  counts 0, private storage), the range buffer (private) and the table buffer
  exist per frame-in-flight slot of each `Indirect_count_draws` and are
  reused by every prepare of the frame (the ICB and range buffer sized to
  the largest set, the table buffer to a frame's sets); they grow to
  their high-water mark (the ICB in steps of 1024 commands, the others in
  powers of two; logged at info) and are released through completion
  handlers.
- The commands inherit the encoder's pipeline, depth stencil, cull, winding
  and fill state (the macOS 26 `inherit*` properties default to true) and
  every buffer binding, `setVertexBytes` ones included (measured); records
  are named by `first_instance`, which reaches `[[instance_id]]`.
- A pipeline an ICB executes needs `supportIndirectCommandBuffers`, which
  Metal refuses for a fragment shader with directly bound textures or samplers
  ("Fragment shader cannot be used with indirect command buffers"); the
  fragment argument buffer ("Two Sampler Binding Paths") leaves no fragment
  function with any. It is opt-in per pipeline
  (`Base_render_pipeline_create_info::indirect_count_draws`, or per variant
  through `Base_render_pipeline::get_pipeline_for()`); without it Metal
  validation aborts at `executeCommandsInBuffer`. Only a `Render_pipeline` (`set_render_pipeline`)
  can carry it: the `Render_pipeline_state` path
  (`set_render_pipeline_state`) builds its pipeline state objects without
  it.
- Ordering: every compute encoder waits on the command buffer's
  inter-encoder fence at its start and updates it at its end; every render
  pass waits on it at the vertex and fragment stages and updates it after
  the fragment stage. A prepare after a render pass therefore starts after
  that pass's fragment work (its kernel cannot overwrite the ICB or range
  buffer under the previous set's draws), and the next render pass starts its
  vertex work after the kernel. The ICB and the range buffer are tracked
  resources besides (`useResource` write in the kernel's encoder, read in
  the render encoder; the range buffer bound in both), so Metal's hazard
  tracking orders the same accesses. `Draw_indirect_test.
  draw_indexed_indirect_count_set_per_pass` draws two sets rebased to the same
  ICB entries in two render passes and fails if either pass reads the other
  set's commands.
- Limits (M4 Pro, macOS 27): an ICB of `drawIndexed` commands takes about 692
  bytes per command whatever is inherited (968 without inherited pipeline);
  `newIndirectCommandBuffer` succeeds up to 4194304 commands (2.9 GB) and
  crashes inside the driver at 8388608; a single 1048576-command range
  executes correctly under Metal validation. Size producers' command ranges
  with the 692 bytes per command per frame in flight in mind: the GPU
  culling prepares one set per shadow pass, which keeps Bistro's ICB at 5120
  commands (3.6 MB) per frame in flight (doc/erhe/draw_list_renderer.md "GPU
  command generation").

### GPU timers

Apple GPUs sample timestamps only at stage boundaries
(`MTL::CounterSamplingPointAtStageBoundary`; draw, dispatch and blit
boundaries are unsupported), so a timestamp is taken at the start or the end
of an encoder through the `sampleBufferAttachments` of the pass descriptor the
encoder is created from. While any `Gpu_timer` exists, every render pass
(start of vertex, end of fragment) and every compute encoder (start and end
of encoder) samples both boundaries into the command buffer's chunk of a
`MTL::CounterSampleBuffer` owned by `Gpu_timer_sample_pool` on `Device_impl`.
A sample buffer holds at most 32 KiB (4096 timestamps); the pool splits each
into chunks of 256 samples, one chunk per command buffer, and adds buffers on
demand up to eight.

A timer's `begin` resolves to the start of the encoder open on the command
buffer, or, with none open, the start of the next sampled encoder; its `end`
to the end of the open encoder, or, with none open, the end of the last
sampled encoder that ended. A render-pass bound timer is therefore exact.
An explicit range measures the whole encoders it brackets, so ranges inside
one compute encoder all read that encoder's time: code that times passes
separately gives each timed pass its own encoder (`Ddgi_renderer` blend and
relocate). An encoder without work samples nothing (reads 0); its timer keeps
its previous result.

`Device_impl::submit_command_buffers` hands the command buffer's records to a
completion handler, which resolves the chunk (`resolveCounterRange`) on a
Metal dispatch thread, stores each duration into its timer (looked up by
serial in the pool's registry, so a timer destroyed meanwhile is skipped) and
returns the chunk. GPU ticks convert to nanoseconds by the ratio of
`MTL::Device::sampleTimestamps` CPU and GPU deltas since the pool was created
(1:1 on Apple silicon).

In a Tracy build (`ERHE_PROFILE_LIBRARY=tracy`) the pool also owns a Tracy
GPU context ("erhe Metal queue"), and `erhe::graphics::Scoped_gpu_zone` is a
Tracy GPU zone recorded as one more record on the command buffer: its begin
and end resolve to encoder boundaries by the rules above, encoders are
sampled while a Tracy profiler is connected (`TRACY_ON_DEMAND`) even with no
`Gpu_timer`, and the completion handler sends the two samples as the zone's
GPU times. A zone whose samples the GPU did not write (no sampled encoder
inside it, an encoder without work, no free sample chunk or chunk space,
its command buffer dropped without submit) still gets both times, zero
length at the command buffer's latest resolved sample or at the resolve
time, so Tracy closes it; with the command buffer's record array full the
zone records nothing. A zone ends before its command buffer's submit. The
context follows `tracy/TracyMetal.hmm`: GPU times are raw ticks with a
period of 1 ns.

### Deferred GPU Resource Destruction

Metal resources (buffers, textures, samplers, render pipelines, depth-stencil
states, argument encoders, etc.) may still be referenced by command buffers
that have not finished executing on the GPU. The Metal backend uses the
same `add_completion_handler()` pattern as the Vulkan backend: destructors
capture handles by value into a lambda and defer release until the device
shuts down. Releasing a resource that an in-flight command buffer still
references is what this prevents - it shows up as intermittent shutdown
crashes.

### Thread safety

The dedicated render thread and frame pipelining (`doc/editor/render_thread.md`)
run M2 of frame N+1 on the main thread while the render thread records,
submits, presents and ends frame N. Every Metal `Device_impl` entry point
both roles reach has the guards of `doc/erhe/graphics.md` "Thread safety":
a mutex held only for bookkeeping (none across a GPU wait), a split per
frame or command buffer, or one owning role. Metal's `MTL::Device`,
`MTL::CommandQueue` creation calls and `commit` are thread-safe; a command
buffer and its encoders are recorded by one thread.

| Entry point | Members touched | Guard |
|---|---|---|
| `acquire_frame_slot` (main, M2) | `m_prepare_frame_id` (write), `m_render_frame_id` (read), the slot's state; waits for frame `frame_id - N` on the GPU | `m_frame_id_mutex`; `m_completion_mutex` + `m_command_buffer_completed` for the wait (no lock held across it otherwise); asserts the main thread |
| `begin_frame`, `end_frame` (render, R) | the slot's state, `m_render_frame_id` (write) | asserts the render thread; the slot turns idle and the id advances together under `m_frame_id_mutex` (the render role reads its own id unlocked) |
| frame retirement (`end_frame`; `wait_idle`) | `m_frame_command_buffer_counts`, `m_latest_completed_frame`; ring buffer pool; completion handlers; the retired frames' `Command_buffer`s | `m_completion_run_mutex` (one retiring thread); `m_completion_mutex`; the pool's mutex; `m_completion_handler_mutex`, released while handlers run; `m_per_thread_mutex`. `wait_idle` retires only the frames that had ended before its wait (bound read before the wait) |
| command buffer completion handlers (Metal dispatch threads) | per-frame completed counts; presented-frame count; GPU timer results | `m_completion_mutex`; `m_presented_frames_mutex` (+ condition variable); `Gpu_timer_sample_pool::m_mutex` |
| `get_frame_index`, `is_frame_ended`, `is_frame_completed` (any) | frame ids; `m_latest_completed_frame` | role-keyed as Vulkan; `m_frame_id_mutex`; `m_completion_mutex` |
| `add_completion_handler` (any) | `m_completion_handlers` | `m_completion_handler_mutex`; stamped with the calling role's frame |
| `get_command_buffer` (both) | `m_per_thread_command_buffers` | `m_per_thread_mutex`; a fresh `MTL::CommandBuffer` per call. The wrapper is destroyed when its frame retires, so a worker thread, whose recording no frame waits for, constructs and owns its `Command_buffer` instead (`doc/erhe/graphics.md` "Compute block encoder") |
| `submit_command_buffers`, `submit_command_buffer_and_wait` (both) | the cbs' sync registrations; the presented-frame count; per-frame committed counts | per command buffer; `m_presented_frames_mutex`; `m_completion_mutex`. Queue order follows commit order across threads |
| encoders (`Render_pass_impl`, `Compute_command_encoder_impl`) | the active render pass / compute encoder | `thread_local` trackers (`s_active_render_pass`, `s_active_encoder`); per command buffer state |
| `allocate_ring_buffer_entry`, `Ring_buffer_client::acquire` | `Ring_buffer_pool` | the pool's mutex and per-role lists (`doc/erhe/ring_buffer_memory.md`) |
| `Texture_heap` bind | the heap's argument encoder and argument buffer | one role per heap (per-frame material set heaps; text, ImGui and texel renderer heaps bind in R) |
| `Gpu_timer` create, record, resolve, destroy | sample chunks, timer registry, calibration; the timer's result | `Gpu_timer_sample_pool::m_mutex` ("GPU timers"); records per command buffer; `Gpu_timer_impl::m_result_mutex` |
| swapchain (`begin_swapchain`, drawable, present) | `Swapchain_impl` drawable and emulated ring index | render role only |
| `capture_last_frame` / `request_frame_capture` (main) | windowed: the capture request, buffer and carrying cb; headless: the composited frame list | `m_capture_mutex`; `m_composited_mutex`. Headless reads the newest composited frame that has ended |
| pipeline states, depth-stencil states, samplers, textures, buffers | new Metal objects | created per call (no backend caches); destruction deferred with `add_completion_handler` |
| `get_info`, format queries | device properties | written during construction only |

Lock order, outermost first: `m_completion_run_mutex`, the ring buffer pool's
mutex, a ring buffer's mutex, then the leaves (`m_completion_mutex`,
`m_completion_handler_mutex`, `m_frame_id_mutex`, `m_per_thread_mutex`,
`m_presented_frames_mutex`, `m_capture_mutex`, `m_composited_mutex` before
`m_frame_id_mutex`, `Gpu_timer_sample_pool::m_mutex` before
`Gpu_timer_impl::m_result_mutex`).

`acquire_frame_slot(frame_id)` waits, before taking `m_frame_id_mutex`,
until every command buffer committed for frame `frame_id - N` has completed
on the GPU (the per-frame counts the completion handlers maintain, with
`m_command_buffer_completed`), as the Vulkan timeline wait does. That frame
has ended, so all its command buffers are committed. This is what bounds
the CPU's lead over a GPU-bound frame when no drawable is presented
(headless): a headless Bistro load without it grew the ring buffer pool to
138 buffers (579 MB), with it to 15 (63 MB).

### Autorelease pools and object lifetime

- An autorelease pool is a per-thread stack: it drains on the thread that
  opened it, in reverse order. A pool therefore never spans a device frame
  (acquired in M2 on the main thread, ended in R on the render thread);
  `Scoped_transient_object_pool` opens one per call or loop iteration.
- A command buffer still in an autorelease pool keeps its queue slot (64 by
  default) until it deallocates: command buffers are created inside a local
  pool and retained explicitly, as are encoders and drawables.
- Resources reached through an argument buffer are not retained by the
  command buffer. A stale or freed entry faults the GPU's page tables; no
  validation message names it.

### Diagnosing GPU faults

- A failed command buffer logs "Metal command buffer '<label>' of frame N
  failed: ..." (`metal_command_buffer.cpp`).
- After two GPU faults Metal ignores every later submission
  (`kIOGPUCommandBufferCallbackErrorSubmissionsIgnored`): rendering is dead
  without further errors, `capture_screenshot` times out and
  `render_scene_image` returns an empty image. Restart the editor; read
  the first fault, not the later symptoms.
- To find the faulting encoder, create the command buffers temporarily from
  an `MTL::CommandBufferDescriptor` with
  `setErrorOptions(MTL::CommandBufferErrorOptionEncoderExecutionStatus)`
  and log the error's `description()`: it lists each encoder as Faulted,
  Affected or Completed.
- `MTL_DEBUG_LAYER` and `MTL_SHADER_VALIDATION` change the timing and can
  hide a timing-dependent fault (a fault in 10 of 15 runs did not occur in
  10 runs with them on). Reproduce with a fresh editor per run (`ctest -R`
  on the failing tests, run again); `ctest --repeat` breaks the fixtures.

## Future work

- [plans/metal_backend.md](../plans/metal_backend.md): swapchain resize, a display-time pacing tier, GPU-read draw count

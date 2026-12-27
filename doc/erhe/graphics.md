# erhe_graphics

Stability: stable

## Purpose
Vulkan-style abstraction over OpenGL, Vulkan, and Metal. Provides
GPU resource management, render pipeline state, shader compilation, command encoding,
ring buffers, texture/sampler management, render passes, and a device abstraction that
hides the underlying graphics API behind a pimpl pattern.

## Header dependencies

`device.hpp` is included by every consumer of the library, so it carries
only what its declarations need by value: `enums.hpp`, `ring_buffer_range.hpp`,
`erhe_math/coordinate_conventions.hpp` (the `Device_info` conventions, without
`math_util.hpp` and glm) and `erhe_utility/debug_label.hpp`. `Graphics_config`,
`Surface_create_info`, `Shader_monitor`, `Shader_source_cache`, `Spirv_cache`
and `erhe::frame_pacing::Frame_time_recorder` are forward-declared; the
`Device` owns the last three through `unique_ptr` for that reason (the
`Shader_monitor` is a by-value member of each backend's `Device_impl`). A translation
unit that uses one of them includes its header. `texture.hpp` is the one
interface header whose cost is structural: `Texture` is an `erhe::Item`, so
the header brings `erhe_item/item.hpp` and the property system with it; code
that only passes a `Texture` by pointer or `shared_ptr`, or implements
`Texture_reference`, forward-declares it or includes `texture_reference.hpp`.
No header outside `src/erhe/graphics/` includes a backend header
(`erhe_graphics/vulkan/`, `gl/`, `metal/`, `metal4/`, `null/`).

## Interface and backend targets

`src/erhe/graphics/CMakeLists.txt` builds the library as two targets:

- `erhe_graphics_interface`, an object library holding every public header
  and each translation unit that includes no backend header (`enums.cpp`,
  `shader_resource.cpp`, the ring buffers, the image loaders and writers,
  the `state/` types, `spirv_cache.cpp`, ...). Its dependencies are the
  neutral ones only: no volk, VMA, `erhe::gl`, metal-cpp or SPIRV-Cross. A
  backend include added to one of its sources fails to compile on the
  OpenGL, Vulkan and Metal backends, because the backend header's own
  includes are not on its path; that is the check that keeps the interface
  neutral.
- `erhe_graphics` (`erhe::graphics`), the backend target: the selected
  backend directory plus the translation units of the interface classes that
  include a backend header, which are the pimpl bridges (`device.cpp`,
  `buffer.cpp`, `texture.cpp`, `render_pass.cpp`, ...), `native_format.cpp`,
  `shader_stages_create_info.cpp` (GL extension preamble),
  `scoped_transient_object_pool.cpp` (Metal autorelease pool),
  `state/vertex_input_state.cpp` and `glsl_to_spirv.cpp` (takes the backend's
  `Shader_stages_prototype_impl`). It archives the interface objects, so
  consumers link `erhe::graphics` only and no target links the interface
  directly.

The placement rule for a new file: a header, or a translation unit that
includes only `erhe_graphics/*.hpp` and neutral dependencies, goes to the
interface target; a translation unit that includes
`erhe_graphics/<backend>/`, `erhe_gl/`, volk, metal-cpp or
`vulkan_external_creators.hpp` goes to the backend target.

The split does not change what a backend-only edit rebuilds: before it,
touching `vulkan/vulkan_device.cpp` recompiled one object and touching
`vulkan/vulkan_device.hpp` the 26 objects inside the library that include it,
then the archive and the executables, and no consumer library recompiled
(measured on the Linux Vulkan Debug tree); the include diet above is what
keeps consumers out of backend headers. The CI `Windows (VS 2026 /
headless)` job builds the editor and the test targets with
`ERHE_GRAPHICS_API=none`, so the interface compiles against the null backend
on every push.

The null backend (`erhe_graphics/null/`, `ERHE_GRAPHICS_API=none`) is
compile-only: it exists so that the interface and its consumers build without
a graphics API, and it is not a runtime backend. Its device returns empty ring
buffer ranges and records nothing, so nothing that renders runs on it; the
editor built with it logs a critical message on `editor.startup` and exits with
a failure status before it creates a device. A headless run uses the Vulkan or
Metal backend with `ERHE_WINDOW_LIBRARY=none` (see `Notes`).

## Key Types
- `Device` -- Central graphics device. Creates command encoders, manages ring buffers, queries capabilities, handles frame lifecycle (`wait_for_frame_start`/`acquire_frame_slot`/`wait_frame`/`end_frame`).
- `Device_info` -- GPU capability queries: GLSL version, limits, feature flags (bindless textures, sparse textures, persistent buffers, compute shaders, multi-draw indirect). `texture_heap_path` selects which of the four sampler-binding strategies the backend uses (see below).
- `Buffer` -- GPU buffer (vertex, index, uniform, storage, etc.) with mapping and flush operations. Uses pimpl for backend. Pure GPU resource wrapper - allocation is handled externally by `Free_list_allocator` (in `erhe::buffer`).
- `Texture` -- GPU texture (1D/2D/3D/cube) with mipmap, MSAA, sparse, and array layer support. It is a typed prim (`erhe::Typed`, `doc/erhe/item.md` "Prim classes") with the fixed `typeName` token `Texture`, so a texture a loader registers as scene content can be parented in a prim tree; a render target, shadow map or other device-internal texture is the same class and is never placed in one.
- `Texture_create_info::make_view(device, source, base_level, base_layer)` -- A create info for a texture view of `source` starting at the given level and layer: extents of the source at `base_level`, level and layer counts of what remains past the bases, so the view's own `get_width()` / `get_level_count()` describe exactly the subresources it covers. The caller sets `usage_mask` (and `type` for a single-layer view of an array).
- `Texture_reference` / `Texture_reference_user` (`texture_reference.hpp`) -- The interface a class resolving to a texture implements (`Texture` itself, a render graph node, a texture graph output) and the interface of a holder that must learn when the resolved texture changes (a material slot). The header forward-declares `Texture`, so a class deriving from either includes it, not `texture.hpp`.
- `Image_loader` (`image_loader_wuffs.hpp`) -- Decodes PNG / JPEG (wuffs), KTX2 and DDS images to a texture's levels: `open()` reads the header into `Image_info`, `load()` decodes the pixels. Malformed or unsupported input (truncated data, bad checksums, a layout outside the image file limits below, unknown formats) is a handled failure: `open()` / `load()` return false and log a warning on `erhe.graphics.texture`, and the caller drops the texture. `probe_prefix()` reads the `Image_info` from the first bytes of a file (`Image_prefix_result`: `complete`, `needs_more` when the header - or for KTX2 / DDS the data `open()` checks - ends past them, not logged; `malformed`, logged once) and leaves nothing open. Tests: `erhe_graphics_tests` `Image_loader_malformed.*`, `Image_prefix_probe.*`.
- Image file limits (`image_file_limits.hpp`) -- What the header of an image file may state: `get_image_file_layout_error(layout, max_extent)` accepts one 2D image (one layer, one face, depth 1) of 1..`max_extent` texels each way with at most the levels of its full mip chain, and gives the text of the refusal otherwise. A KTX2 or DDS file has up to `max_texture_file_extent` (16384): the maximum of the Basis Universal transcoder, and the largest 2D texture that many GPUs support. A PNG or JPEG file has up to `max_pixel_file_extent` (65535), since a glTF import can halve it until it fits (`doc/erhe/gltf.md`). Whoever makes a texture of an image compares it with `Device_info::max_texture_size` through `get_texture_extent_error(info, max_texture_size)` and reports the text, which has both sizes, with the name of the image: glTF after the reduction, the USD, draw mode card and texture file loads before they allocate the pixels. `encode_image_to_basis_ktx2()` refuses what a KTX2 file cannot hold. The KTX2 container checks it before it reads the level index, and the DDS loader before the header goes to `dds_image`; a DDS file must also hold every byte of its levels, and a level of a Basis Universal file may inflate to at most 16 bytes for each 4x4 block. `get_image_byte_count(info)` is the size of the buffer that `load()` fills, 0 for an `Image_info` that does not fit the limits; whoever allocates pixels for an image takes the size from it. `load()` compares the buffer with the size again before it writes. Tests: `Image_file_limits.*`.
- `Sampler` -- Texture sampler with filtering, addressing, LOD, and anisotropy settings.
- `Shader_stages` -- Compiled and linked shader program. Created from `Shader_stages_prototype`.
- `Shader_stages_create_info` -- Describes shader sources, defines, interface blocks, vertex format, fragment outputs, and the active `Bind_group_layout`. The layout's synthesized default uniform block supplies the sampler declarations that get injected into the shader preamble -- callers do not pass a `Shader_resource` for samplers directly.
- `Shader_resource` -- Describes GLSL resources (uniform/storage blocks, struct types, samplers). Generates GLSL source strings for injection into shaders, eliminating need for reflection. When used for the sampler-declaration block, ownership belongs to `Bind_group_layout` -- application code only sees the type for buffer interface blocks.
- `Bind_group_layout` -- Describes the full set of resources a pipeline reads: buffer bindings (uniform / storage), combined image samplers (dedicated and texture-heap), and the GLSL sampler declarations that ship with them. See "Bind group layout" below.
- `Texture_heap` -- Runtime sampler-array / argument-buffer / descriptor-indexing container for material textures. See "Texture heap" below.
- `Render_pipeline_state` -- Complete render pipeline: shader, vertex input, rasterization, depth/stencil, color blend, multisample, viewport, scissor states.
- `Render_pipeline` / `Base_render_pipeline` -- Compiled pipeline objects. `create_render_pipeline()` builds one up-front; `Base_render_pipeline` defers creation to first use and caches variants keyed by `(shader_stages and their reload serial, vertex_input, vertex_format, render-pass format)`. `create_pipeline_like(create_info, stages)` returns, creating it when missing, the variant of another variant's create info with other shader stages: the object `get_pipeline_for()` then finds for the same arguments.
- `IRender_pipeline_observer` -- Registered with `Device::add_render_pipeline_observer()`. `on_render_pipeline_created()` is called once for each variant a `Base_render_pipeline` stores, on the creating thread; `on_base_render_pipeline_destroyed()` when a `Base_render_pipeline` is destroyed, or moved from or onto (observers know it by address). A draw that finds its variant calls nothing. Calls run without a device or pipeline lock, so an observer may create pipelines, and may wait for a thread that does; `remove_render_pipeline_observer()` returns after the calls already running have finished and is called from outside an observer.
- `Render_pass_format` / `make_render_pass_format()` -- The attachment formats of a render pass as values (color count and formats, depth, stencil, sample count, view mask, fragment density map presence); it outlives the pass, so a worker thread can hold it. `Render_pipeline_create_info::set_format_from_render_pass()` derives its fields through it.
- `Base_render_pipeline::find_pipeline_for(format, shader_stages, vertex_input, vertex_format, Front_face_flip)` -- Returns the cached variant, or null; creates nothing. `get_pipeline_for()` with the same arguments creates a missing variant. Both hash like the `Render_pass_descriptor` overload of `get_pipeline_for()`, which derives its format through `make_render_pass_format()` and returns the same variant for the same key. The variant map is guarded by a mutex: any thread may call either; a variant is created outside the lock, so two threads creating one key leave one variant and the loser's is destroyed. A lookup hashes the key in place (no create info is copied), so a hit allocates nothing.
- `Render_pipeline_variant_arguments` -- The arguments of the `Render_pass_descriptor` overload of `get_pipeline_for()` as one value (`Front_face_flip`, `Face_culling` in place of its two bools), comparable with `==`. `find_pipeline_for(arguments)` returns the variant or null and `get_pipeline_for(arguments)` creates it when missing; the bool overload forwards to the latter. A caller collects the arguments of the variants it misses and creates them on several threads (`Draw_list_scene`, `doc/erhe/draw_list_renderer.md` "First-draw pipelines").
- `Base_render_pipeline_create_info::color_blend_attachments` -- A blend state per color attachment: a non-null entry replaces `color_blend` for that attachment (blend factors, equations and write mask; the blend constant stays `color_blend`'s). `get_pipeline_for()` takes the same array per call. Needs `Device_info::independent_blend`: the Vulkan `independentBlend` feature, always true on OpenGL (per draw buffer state) and Metal.
- `Render_pass` -- Framebuffer configuration with color/depth/stencil attachments and load/store actions. Attachment descriptors carry `usage_before` / `usage_after` so backends can derive image layout transitions and subpass dependencies without per-texture layout tracking.
- `Render_command_encoder` -- Records draw commands: set pipeline, bind buffers, bind sampled images via `set_sampled_image()`, draw primitives (including multi-draw indirect).
- `Gpu_timer` -- GPU wall-clock timer; `last_result()` returns the latest completed measurement in nanoseconds, one or two frames after it was recorded; `last_result_with_frame_id()` returns it with the device frame id of the command buffer that recorded it (`Gpu_timer_result`, frame id 0 before the first result), so a reader keyed by frame can tell a pass that did not run in that frame (its result stays the older one). `all_gpu_timers()` lists every live timer (the Performance window plots them); `for_each_gpu_timer(callback)` walks them under the registry lock, allocation-free, so no timer is destroyed during the walk (the callback must not create or destroy timers). Constructed with a `Render_pass`, it times that pass from `Render_pass::start_render_pass` to `end_render_pass`. Constructed with a `Device`, it times an explicit range of one `Command_buffer` that the caller brackets with `begin()` / `end()` or the RAII `Scoped_gpu_timer` -- the form used around compute dispatches. The timestamps are taken after all previously recorded work completes, so consecutive ranges partition the wall time: a range whose work overlaps its predecessor's and finishes first reads close to 0, and the sum of consecutive ranges is exact. Timers nest: explicit ranges may enclose each other and timed render passes, and one pass may carry several timers (OpenGL records a `GL_TIMESTAMP` query pair per range). Vulkan, OpenGL and Metal measure (Metal at encoder boundaries, `doc/erhe/metal_backend.md` "GPU timers"); the null backend reads 0.
- `Ring_buffer` -- Circular GPU buffer for streaming per-frame data with fence-based synchronization.
- `Shader_monitor` -- Watches shader source files and hot-reloads programs when files change. `add(create_info, program)` watches `program->get_dependencies()`; a program whose build failed has its stage files and their includes watched too. `add_watch(dependencies, callback)` registers a change watch without a program: `update_once_per_frame()` calls the callback once when any of the files changed, after it has rebuilt the changed programs; `remove_watch()` takes the returned id, and `note_reads(dependencies)` adds the reads of a later build of watched files ("Shader monitor baselines"). While the monitor is not running (disabled, or Android) nothing is registered. A default-constructed monitor has no device and takes watches only.
- `Shader_source_cache` -- Text of shader source files by path, owned by the `Device` (`get_shader_source_cache()`). `Glsl_file_loader` reads every source and include through it, `preload(directory)` fills it for a whole shader directory before the first program is built (`Program_interface` does this for its `shader_paths`), and an entry is used only while the file keeps the write time it was read at, so an edited file is read again whether or not `Shader_monitor` watches it yet.
- `Fragment_outputs` -- Describes fragment shader output declarations.
- `Surface` / `Swapchain` -- Window surface and swapchain management.

## Public API
- `Device device(surface_create_info)` -- Create the graphics device.
- `device.make_render_command_encoder()` -- Get a command encoder for drawing.
- `device.allocate_ring_buffer_entry(target, usage, size)` -- Allocate from ring buffer.
- `device.allocate_upload_staging(target, size, capacity)` / `device.get_upload_staging_usage()` -- Host-visible staging for uploads that may wait a frame, capped at `capacity` (an empty range means retry next frame); `command_buffer.try_upload_to_buffer(buffer, offset, data, size, capacity)` is `upload_to_buffer` staged through it (doc/erhe/ring_buffer_memory.md "Upload staging cap").
- `device.create_render_pipeline(Render_pipeline_create_info)` -- Up-front pipeline creation.
- `Buffer(device, create_info)` / `Texture(device, create_info)` -- Create GPU resources.
- `Buffer::get_memory_statistics()` / `Texture::get_memory_statistics()` / `Texture::get_estimated_byte_count()` / `Device::get_memory_budget()` -- Memory accounting: the live buffers' capacity by creation usage (mutex-guarded process-wide counters), the textures' estimated bytes, and the driver budget with the backend allocator's block and allocation bytes (Vulkan: VMA over every allocator; with VK_EXT_memory_budget `device_local_usage` is the driver's figure for the whole process). `Device_debug_state::ring_buffer_capacity_bytes` is the ring buffer pool's total capacity.
- `Bind_group_layout(device, create_info)` -- Create a descriptor layout plus synthesized sampler declarations.
- `Shader_stages(device, prototype)` -- Create shader program from compiled prototype.
- `Texture_heap(device, fallback_texture, fallback_sampler, bind_group_layout)` -- Create a material-texture heap bound to a layout.
- `Scoped_render_pass(render_pass, command_buffer, render_pass_before, render_pass_after)` -- RAII render pass begin/end recorded into `command_buffer`; the optional neighbouring passes refine the synchronization between passes.
- `Scoped_debug_group(command_buffer, label)` / `Scoped_queue_debug_group(device, label)` -- RAII debug label region; the label (`std::string_view`, literal or `Debug_label`) is read during construction only and copied onto the stack (`Debug_label_buffer`, truncated at 255 characters), so a caller may format per-draw labels into a reused buffer without heap allocation.
- `Gpu_timer(render_pass, label)` / `Gpu_timer(device, label)` + `Scoped_gpu_timer(timer, command_buffer)` -- GPU timing of a render pass or of an explicit command buffer range. A render pass's timers write their timestamps just outside the pass (before it begins, after it ends): KosmicKrisp returns the same value for every timestamp written inside one render pass.
- `Command_buffer::texture_barrier(texture, [range,] usage_before, usage_after[, scope])` / `buffer_barrier(buffer, usage_before, usage_after[, scope])` -- Explicit per-resource barrier between two accesses (see "Resource barriers").
- `Render_command_encoder::set_render_pipeline()` / `set_bind_group_layout()` / `set_sampled_image(binding_point, texture, sampler)` / `draw_indexed_primitives()` -- Issue draw calls.

## Frame lifecycle

A device frame is bracketed by its frame start and `Device::end_frame()`.
The frame start has two halves, `Device::wait_for_frame_start()` and
`Device::acquire_frame_slot(frame_id)`; `Device::wait_frame()` calls both,
for callers that run the whole frame on one thread (`src/example`,
`src/hello_swap`, `src/hextiles`, the GPU tests, the editor's init pump).
In between, callers obtain one or more
`Command_buffer` instances from `Device::get_command_buffer(thread_slot)`,
optionally engage the window swapchain via
`Command_buffer::wait_for_swapchain` + `Command_buffer::begin_swapchain`,
record into them, and submit through `Device::submit_command_buffers`.

Frames carry ids (starting at 1) and frame F uses the frame-in-flight slot
`F % N`, N = `get_number_of_frames_in_flight()` (2 on Vulkan and the null
backend, 3 on OpenGL and Metal). A frame is open from its
`acquire_frame_slot()` to its `end_frame()`, and up to N frames may be open
at once: frame F+1 may be acquired while F is still recording. The order
rule: frames are acquired and ended strictly in id order, so the open
frames are always a consecutive run from the oldest open frame (the render
frame, the one `end_frame()` ends next) to the newest acquired frame (the
prepare frame). Each slot keeps its own state (idle, waited, recording), so
slot A may be recording on one thread while slot B is waited on another.

`Device::get_frame_index()` returns the frame of the CALLING ROLE
(`erhe::utility::Thread_roles`, `doc/erhe/utility.md`): the render role (a
dedicated render thread) gets the render frame; every other caller - the
main thread, worker threads, programs that never set the roles - gets the
prepare frame while it is open, otherwise the next frame to be acquired.
With one frame open the two are the same frame. Everything keyed on the
frame index - ring-buffer entries, completion handlers, deferred
destruction, the frame time records and command buffers - therefore lands
in the frame the calling role works on: the main thread touches only the
slot of the frame it prepares, the render thread only the slot of the frame
it renders. `get_command_buffer` verifies this at the allocation site.

The display refresh period the frame pacer runs on
(`get_display_refresh_duration_seconds()`) is resolved by the device's
`Display_refresh_resolver` (`display_refresh_resolver.hpp`,
`get_display_refresh_resolver()` / `get_display_refresh_report()`) from the
window's display mode, the backend's swapchain timing query and an init
calibration on a dedicated swapchain; `doc/frame_pacing/inputs.md` section
3.1 states the sources and the decision, and the graphics config keys
`display_refresh_source` / `display_refresh_override_hz` choose the deciding
source or an explicit rate. The resolver applies its decision to the frame
time recorder, from which the pacing observer reads it.

The contract for each entry point:

- `wait_for_frame_start() -> uint64_t` -- the pacing half: advance the
  device's started-frame counter and return the id of the frame it starts,
  open that frame's time record (CPU slot begin, `doc/erhe/frame_pacing.md`),
  and on Vulkan refresh the GPU clock calibration and harvest completed GPU
  frame brackets. It reads no state `end_frame()` writes, so it may run while
  another thread is still submitting and ending the previous frame. Only the
  thread that starts frames advances the counter.
- `acquire_frame_slot(frame_id)` -- the resource half. Verifies that
  `frame_id` was started, that it follows the newest acquired frame, and
  that at most N frames are then open (its slot is idle). It then paces
  the per-(frame_in_flight, thread_slot) command pools of the slot on the
  device's timeline semaphore: for a frame that re-enters a slot
  (`frame_id > N`) it waits until the timeline reports value
  `frame_id - N`, then `vkResetCommandPool`s every per-thread pool for that
  slot. Each freed `Command_buffer` recycles its implicit fence + binary
  semaphore back into `Device_sync_pool`. Only that slot is touched: the
  command buffers of an older frame that is still open stay valid.
- `wait_frame()` -- `wait_for_frame_start()` then `acquire_frame_slot()`.
- `get_command_buffer(thread_slot)` -- allocate a fresh primary cb
  from the per-thread pool of the calling role's frame slot. Vulkan
  verifies (fatal otherwise) that the calling role's frame is open:
  its slot is waited or recording and held by that frame. The cb carries
  the frame id (`Command_buffer::get_frame_id()`); its timestamps, GPU
  timer queries and submit are keyed on it. The wrapper carries an
  implicit fence + binary semaphore, never exposed, used by the four
  synchronization methods. A GPU-to-GPU edge is
  `producer.signal_gpu_completion_to(consumer)` (when the producer's
  GPU work completes, signal the consumer's semaphore) paired with
  `consumer.wait_for_gpu_completion_signal()` (before the consumer's
  GPU work starts, wait on its own semaphore); the primitive is the
  consumer's, so one producer fans out to N consumers. A GPU-to-CPU
  edge is `producer.signal_cpu_completion()` (the producer's submit
  signals its own fence) paired with
  `consumer.wait_for_cpu_completion_of(producer)` (block the CPU
  before the consumer's submit until the producer's fence is
  signaled). Lifetime is tied to the next pool reset for this slot.
  It first calls `erhe::utility::Thread_roles::assert_command_recording_allowed()`,
  which is fatal when the main thread obtains a command buffer while its
  frame phase is `m1_overlap` (`doc/erhe/utility.md`).
- `Command_buffer::wait_for_swapchain(out_frame_state)` /
  `begin_swapchain(info, out_frame_state)` -- wait on the next
  swapchain image to be acquirable, then acquire it and bind the
  per-slot acquire / present semaphores to this cb. The swapchain's
  per-slot state is the slot of this cb's frame id. The cb tracks
  the swapchain it engaged so the submit can attach the right
  semaphores and drive the implicit present. The swapchain has one
  state machine and one acquired image, and `VkSwapchainKHR` is
  host-synchronized, so one thread drives it: the swapchain wait, the
  acquire, the submit that presents and the present wait
  (`Device::wait_for_displayed_frame`).
- `Command_buffer::begin()` / `end()` -- bracket recording
  (`vkBeginCommandBuffer` / `vkEndCommandBuffer` on Vulkan). One cb
  per render pass is the recommended pattern.
- `submit_command_buffers(span)` -- submit. Every cb of one submit belongs
  to the same frame (verified on Vulkan); that frame keys the submit's
  frame time record and present target. Walks each cb,
  performs CPU-side `vkWaitForFences` for any
  `wait_for_cpu_completion_of(producer)` registered, splices the wait/signal
  semaphores into a single `VkSubmitInfo2`, runs `vkQueueSubmit2`,
  and finally drives `vkQueuePresentKHR` / `swap_buffers` /
  `presentDrawable` on every swapchain whose cb engaged it via
  `begin_swapchain`. Implicit present is the rule: there is no
  separate `Device::present` call.
- `submit_command_buffer_and_wait(command_buffer)` -- submit one cb and block
  until the GPU is done with it, callable in the middle of a frame. Returns
  `Submit_status`: `failed` when the cb ended with a GPU error (Metal and
  Metal 4, which also log it) or was never begun; what it was to write is then
  undefined. Vulkan stops the program on a lost device, and OpenGL reports no
  outcome, so both return `completed`.
- `end_frame(frame_id)` -- **end the oldest open frame. That is the entire
  contract.** Verifies that `frame_id` is the oldest open frame. Does not
  submit, does not present. Mechanically it signals the device timeline
  semaphore at `frame_id` in a `vkQueueSubmit2` that carries at most the
  device-owned frame-end command buffer (the GPU frame bracket end, when the
  frame's presenting submit did not already carry it;
  `doc/erhe/vulkan_backend.md` "Frame
  lifecycle and command buffers"), so `acquire_frame_slot` of frame
  `frame_id + N` can consume that value, and makes the next frame the
  oldest open one. `end_frame()` without an argument ends the oldest open
  frame, for callers that run the whole frame on one thread. The legacy
  `end_frame(Frame_end_info)` overload is identical to `end_frame()` -- the
  argument is ignored, kept only for migration.

There is no `Device::present()`. Present is implicit in
`submit_command_buffers`; if you didn't run `begin_swapchain` on a
cb, no swapchain was engaged and nothing is presented.

A frame's bracket may span two threads: the frame start and the first
command buffers on one thread (the main role), the remaining recording, the
submits and `end_frame()` on another (the render role), and with two frames
open the main role prepares frame N+1 while the render role renders frame N.
The device entry points both roles reach are safe under that overlap; the
next section lists them. `set_present_target_time()` is called by the thread
that submits the frame. Each thread records from its own thread slot, so no
per-thread command pool is used from two threads.

The editor (`doc/editor/editor.md` "Frame phases and the render thread")
calls `wait_for_frame_start()` on the main thread at the start of M1, while
the render thread may still run R of the previous frame,
`acquire_frame_slot(frame_id)` on the main thread in M2, and
`end_frame(frame_id)` of the packet's frame on the render thread in R; it
opens one frame at a time. The swapchain belongs to the render thread: the
present wait, `wait_for_swapchain`, `begin_swapchain` and the presenting
submit all run in R. It uses the thread slots this way:

| Slot | Thread and use |
|---|---|
| 0 | Main thread: the init pump and loading screen, `erhe::gltf` image transfers (`Image_transfer`) |
| 1 | Main thread, M2: the upload command buffer |
| 2 | Render thread, R: the frame command buffer (allocated, swapchain-engaged, recorded and submitted in R) and the XR view command buffers |
| 6 | Lightmap bake and lightmap streamer helper command buffers |
| 7 | Synchronous readback and export command buffers (ray trace readback, mesh component readback, texture graph export) |

`src/example`, `src/hello_swap` and `src/hextiles` run the whole bracket on
one thread.

## Device refusal

The constructor of `Device` throws `Device_refused` when the graphics device can
not be used: no driver, no suitable graphics card, or a card without something
that erhe needs. `get_reasons()` has every reason that was found, not the first
one alone, and `what()` all of them in one line. The device has then logged the
reasons at `critical` level, shown them in a message box where a person started
the program (`doc/erhe/window.md` "Start failures"), and released what it had
made, so the window is still usable and a program can go on with another graphics
API. hextiles, bfxr, example and hello_swap end with exit code 1; the editor
ends as for every exception of its initialization. The Vulkan backend throws it
(`doc/erhe/vulkan_backend.md` "Version and requirements"); the other backends
never do.

## Thread safety

With frame pipelining (`doc/editor/render_thread.md` section 2.1) the main role
runs M2 of frame N+1 - uploads into the upload command buffer, texture and
buffer creation and destruction, ring buffer ranges, standalone submits with
`wait_idle()` - while the render role records, submits, presents and ends
frame N. Every Vulkan `Device_impl` member both roles reach has one of three
guards: a mutex, held only for the bookkeeping (the queue mutex is the one
lock held across a Vulkan call, because Vulkan requires the queue to be
externally synchronized for the whole submit, present or wait idle); a split
per frame-in-flight slot, where each role touches only the slot of its own
frame and a slot changes hands only through `acquire_frame_slot()` after the
frame that held it ended (ordered by the caller's handoff); or one owning
role. The roles are `erhe::utility::Thread_roles` (`doc/erhe/utility.md`);
the role asserts are no-ops while the roles are unset (init, tests,
examples). The table is the Vulkan backend's; the OpenGL and null backends
render inline (one thread); the Metal backend's table is in
`doc/erhe/metal_backend.md` "Thread safety".

| Entry point | Members touched | Guard |
|---|---|---|
| `wait_for_frame_start` (main, M1) | frame time records; GPU clock calibration; frame bracket query pools, frame ids and gap flags | recorder lock; `m_time_calibration_mutex`; the brackets of ended frames only (`m_render_frame_id` read under `m_frame_id_mutex`), which the render role no longer writes |
| `acquire_frame_slot` (main, M2) | `m_prepare_frame_id` (write), `m_render_frame_id` (read); the slot's state, command pools, frame-end pool, frame bracket flag, descriptor pools; GPU timer fired flags, reset flags, results | `m_frame_id_mutex`; per slot; the mutex of `Vulkan_descriptor_set_allocator` for the pool reset; `m_gpu_timer_mutex` (results stored with it held). Asserts the main thread |
| `begin_frame`, `end_frame` (render, R) | the render frame's slot state, frame-end command buffer, frame bracket flag; `m_render_frame_id` (write); the graphics queue | asserts the render thread; per slot; `m_frame_id_mutex` for the write (the render role reads its own id unlocked); `m_queue_mutex` for the timeline submit |
| frame completion (`end_frame`, `wait_idle`) | `m_latest_completed_frame`; the ring buffer pool; the completion handler list | `m_completion_run_mutex` (one completing thread at a time); `m_frame_id_mutex`; the pool's mutex; `m_completion_handler_mutex`, released while the handlers run |
| `get_frame_index` (any) | render role: `m_render_frame_id`; others: both frame ids | render role: its own member, unlocked; others: `m_frame_id_mutex` |
| `is_frame_completed` (any) | `m_latest_completed_frame` | `m_frame_id_mutex` |
| `add_completion_handler` (any: texture, buffer, sampler, pipeline, ring buffer destruction) | `m_completion_handlers` | `m_completion_handler_mutex`; the handler runs when the calling role's current frame completes, or with the next completion when that frame completed before the handler was in the list |
| `Texture_impl::get_vk_image_view` (both) | the texture's image view cache | `m_cached_image_views_mutex`, a leaf, held across `vkCreateImageView` so that a view is made once |
| `get_command_buffer` (both) | the calling role's slot state (read) and command pool of the thread slot; the implicit semaphore and fence | per slot and per thread slot (one recording thread per thread slot of a frame: the caller's contract); `Device_sync_pool::m_mutex` |
| command buffer destruction (the slot's pool reset in `acquire_frame_slot`; the render role's swapchain) | `Device_sync_pool` free lists | `Device_sync_pool::m_mutex` |
| `submit_command_buffers`, `submit_command_buffer_and_wait` (both) | the graphics queue; the present target and holdback (presenting submits only); frame time records | `m_queue_mutex` around `vkQueueSubmit2`, not across the fence wait; render role only for the presenting branch; recorder lock |
| `wait_idle` (main in M2 for standalone readbacks, shutdown) | every queue; the ended frames' completion | `m_queue_mutex` across `vkDeviceWaitIdle`; completes only frames that ended before the wait; drains the remaining handlers only when no frame is open |
| `allocate_ring_buffer_entry`, `Ring_buffer_client::acquire` (any) | `Ring_buffer_pool` buffer lists; each `Ring_buffer`'s allocation state | the pool's mutex and a buffer list per role (`doc/erhe/ring_buffer_memory.md` "Roles and threads"); `Ring_buffer::m_mutex` |
| `Ring_buffer_range` release (any, including completion handlers) | the buffer's sync entries | `Ring_buffer::m_mutex` |
| texture, buffer, sampler creation | VMA allocation; debug label of the new handle | VMA is internally synchronized; the handle is not shared yet |
| `make_render_command_encoder` and recording | the active render pass; descriptor counters | per command buffer (`Command_buffer::get_active_render_pass`, `Command_buffer_impl`); one thread records a command buffer |
| descriptor sets of draws and dispatches (no push descriptors) | the descriptor pools of the command buffer's frame; the bindings of the command buffer | per slot, with the mutex of `Vulkan_descriptor_set_allocator`; per command buffer |
| pipeline and compatible render pass caches | `m_pipeline_map`, `m_compatible_render_pass_map` | `m_pipeline_map_mutex`, `m_compatible_render_pass_mutex` |
| `Gpu_timer` create, record, read, destroy | slot free list, timer pointers, fired and reset flags; the timer's result | `m_gpu_timer_mutex`; the query slice is the recording command buffer's frame slot; `Gpu_timer_impl::m_result_mutex`; the destructor unhooks the timer at once and releases the slot when the frame current at the destruction completes |
| swapchain (`wait_for_swapchain`, `begin_swapchain`, present, present wait, recreation) and `m_device_submit_history` | `Swapchain_impl` state; the slot's submit fence | render role only ("Frame lifecycle"); `m_queue_mutex` around `vkQueuePresentKHR` and the recreation's `vkDeviceWaitIdle` |
| `set_present_target_time` | `m_present_target_*` | render role only (asserted) |
| `capture_last_frame` (MCP, main) | the emulated swapchain image and its readback submit | `m_queue_mutex` for the submit and the device wait; the image content is ordered only by the caller's handoff |
| queue debug labels (`Scoped_queue_debug_group`) | the graphics queue | `m_queue_mutex` per call |
| present calibration (`get_present_request_offset` in the presenting thread; `refresh_present_calibration_for_display` on a display change, main; MCP and Settings readers) | `Present_calibration_store` state | `Present_calibration_store::m_mutex`; getters return copies |
| shader monitor, shader source cache, SPIR-V cache | watch list; source cache; cache files | `Shader_monitor::m_mutex`; `Shader_source_cache::m_mutex`; the SPIR-V cache keeps no in-memory state |
| `get_info`, `get_buffer_alignment`, format queries, capabilities | device properties | written during construction only |
| `get_memory_budget` | VMA heap budgets | VMA is internally synchronized |

Lock order, outermost first: `m_completion_run_mutex`, the ring buffer pool's
mutex, a ring buffer's mutex, then the leaves (`m_completion_handler_mutex`,
`m_frame_id_mutex`, `Device_sync_pool::m_mutex`, `Vulkan_descriptor_set_allocator::m_mutex`,
`m_gpu_timer_mutex` before `Gpu_timer_impl::m_result_mutex`). No bookkeeping
mutex is held across a GPU wait or a queue call.

## Resource barriers

`Command_buffer::texture_barrier(texture, range, usage_before, usage_after,
scope)` and `Command_buffer::buffer_barrier(buffer, usage_before,
usage_after, scope)` state one dependency of one resource. The call orders
the resource's accesses of `usage_before`, recorded earlier in this command
buffer (or, with `Barrier_scope::earlier_submissions`, in work submitted to
the queue before this command buffer, possibly recorded by another thread),
before its accesses of `usage_after` recorded after the call, and makes the
earlier writes visible to them. For a texture it also performs the layout
transition the usage pair implies on a backend with image layouts. Nothing
is inferred: the backends keep no per-resource hazard state to compensate (two
threads record at once, so no backend can know the submission order), and a
missing barrier is an application bug. The application states the
dependencies, with these calls or with the broad declarations below.

- Usages are `Image_usage_flag_bit_mask` bits for a texture (the vocabulary of
  `Render_pass_attachment_descriptor::usage_before` / `usage_after`) and
  `Buffer_usage_flag_bit_mask` bits for a buffer (`vertex`, `index`,
  `indirect`, `uniform`, `storage_read`, `storage_write`, `transfer_src`,
  `transfer_dst`, `host_read`, `host_write`,
  `acceleration_structure_build_input`, `acceleration_structure_read`,
  `acceleration_structure_write`; distinct from `Buffer_usage`, which declares
  at creation what a buffer may be used for). Both masks have the same
  shape: `invalid` is the empty mask, `none` is bit 1, the stage qualifiers
  share their bit positions.
- `none` means the resource was never accessed (a fresh texture); it stands
  alone and only as `usage_before`. A texture whose contents are dropped but
  that earlier work did access - a target the previous frame sampled, a
  swapchain image after its acquire - names that access and adds the
  `discard` modifier (`sampled | fragment_shader | discard`,
  `present | discard`): the earlier accesses are still ordered, and the
  layout transition starts from `UNDEFINED`. `discard` is for
  `usage_before` only. `present` as `usage_before` is the acquire of a
  swapchain image: Vulkan orders it at the stage the acquire semaphore wait
  is submitted with (`COLOR_ATTACHMENT_OUTPUT`).
- Shader accesses name their stages with the qualifier bits
  `vertex_shader`, `fragment_shader` and `compute_shader` of the same mask:
  `storage_write | compute_shader` -> `sampled | fragment_shader`. Without a
  qualifier a side's shader accesses (texture `sampled`, `storage`,
  `input_attachment`; buffer `uniform`, `storage_*`,
  `acceleration_structure_read`) cover every shader stage. `indirect` takes
  no qualifier: argument reads cover draws and dispatches on every
  backend. The qualifiers
  ride in the usage mask rather than in a separate stage argument so that
  each side of a call reads as one value, and a render graph pin can carry
  one such value per access. Texture creation ignores them. A render pass
  attachment's `usage_before` / `usage_after` name the stages that read a
  sampled color target: every stage that reads it, so `sampled |
  fragment_shader` for a target only fragment shaders sample, with
  `compute_shader` added when a compute shader samples it too. Metal 4 and
  Vulkan order the pass's begin and end barriers by them.
- `Barrier_scope::command_buffer` (the overloads without a scope) is the
  common case. `earlier_submissions` is for a producer in another command
  buffer; it also covers earlier work of the same command buffer.
- `range` (`Texture_subresource_range`, default: the whole texture) selects
  mip levels and array layers relative to the texture; `remaining` as a count
  extends to the last level / layer.
- Outside of a render pass only. `Command_buffer` verifies each side: at
  least one access, nothing but access and modifier bits, a stage qualifier
  only with a shader access of the same side, `none` and `discard` only on
  `usage_before`; `user_synchronized` (a render pass descriptor modifier) and
  `transient_attachment` (a creation flag) are no barrier usage.

The baseline every backend honours is what the application already
declares: each render pass attachment's `usage_before` / `usage_after` (the
pass's begin and end barriers; `user_synchronized` leaves the end to the
caller), `memory_barrier(Memory_barrier_mask)` (every earlier write before
the accesses the mask names), `transition_texture_layout` /
`cmd_texture_barrier`, and the transfers the backends record themselves
(uploads, clears, blits, mipmaps), which order their output for its
consumers, a later transfer into the same resource among them. A backend
with neither hazard tracking nor layouts (Metal 4) maps these to stage
barriers at the level of explicitness Vulkan needs
(`doc/erhe/metal4_backend.md` "Encoders and barriers").
`texture_barrier` / `buffer_barrier` narrow the baseline: one resource, the
two accesses of one dependency. `doc/plans/resource_barriers.md` lists where
they replace the broad forms.

| Backend | `texture_barrier` / `buffer_barrier` |
|---|---|
| Vulkan | One `vkCmdPipelineBarrier2` with `VkImageMemoryBarrier2`s (per run of levels sharing their old layout, per layer; `oldLayout` / `newLayout` implied by the usages: `none` and `discard` -> `UNDEFINED`, `sampled` -> `SHADER_READ_ONLY` or `DEPTH_STENCIL_READ_ONLY`, `storage` and mixed usages -> `GENERAL`) or one `VkBufferMemoryBarrier2` over the whole buffer. Source scope: the stages of `usage_before` with their write accesses (`present`: `COLOR_ATTACHMENT_OUTPUT`, no access); destination: the stages and accesses of `usage_after`. Both scopes record the same barrier: a pipeline barrier's first scope includes everything submitted earlier to the queue. The tracked layout is a consistency check (`doc/erhe/vulkan_backend.md` "Image layout tracking"). A device without `synchronization2` gets the same barrier through `vkCmdPipelineBarrier` (`doc/erhe/vulkan_backend.md` "Without synchronization2") |
| OpenGL | `glMemoryBarrier` with the bits of `usage_after` (`sampled` -> `TEXTURE_FETCH`, `storage` -> `SHADER_IMAGE_ACCESS`, buffer `vertex` -> `VERTEX_ATTRIB_ARRAY`, `indirect` -> `COMMAND`, `storage_*` -> `SHADER_STORAGE` and so on). OpenGL has no layouts and runs one context in issue order, so range and scope do not matter |
| Metal | Nothing to record: hazard tracking inside a command buffer, the per-command-buffer inter-encoder fence and queue order already serialize every access (`doc/erhe/metal_backend.md`) |
| Metal 4 | A stage barrier (MTL4 has no per-resource barriers): the stages of the two usages are merged into the command buffer's pending barrier, which the next encoder encodes as a consumer barrier for itself (`barrierAfterQueueStages`) and a producer barrier for every later encoder and commit (`barrierAfterStages`); with a compute encoder open it is encoded inside it at once; one still pending when the command buffer ends is encoded in an empty encoder (`doc/erhe/metal4_backend.md` "Encoders and barriers") |

## Bind group layout

`Bind_group_layout` is the single source of truth for the descriptor / binding
layout of a shader program. It is constructed from a `Bind_group_layout_create_info`
that lists every resource the shaders reference:

```cpp
Bind_group_layout_binding {
    uint32_t       binding_point;
    Binding_type   type;              // uniform_buffer | storage_buffer | combined_image_sampler |
                                      // storage_image | acceleration_structure
    uint32_t       descriptor_count;

    // combined_image_sampler / storage_image
    Sampler_aspect   sampler_aspect;    // color / depth / stencil
    std::string_view name;              // e.g. "s_shadow_compare"
    Glsl_type        glsl_type;         // e.g. sampler_2d_array_shadow
    std::string_view image_format;      // storage_image only, e.g. "rgba16f"
    bool             is_texture_heap;   // true for bindless / sampler-array / argument-buffer
    uint32_t         array_size;        // array length when is_texture_heap, else 0
    const Sampler*   immutable_sampler; // optional; Vulkan immutable sampler (MoltenVK comparison samplers)

    uint32_t         stage_flags;       // Shader_stage_flags; mandatory on Vulkan (none is an error)
};
```

The backend-specific `Bind_group_layout_impl` constructor consumes this list and
does two things:

1. Builds the host-side descriptor layout (VkDescriptorSetLayout + VkPipelineLayout
   on Vulkan, argument-encoder slot plan on Metal, texture-unit offset tracking on
   GL). The `sampler_binding_offset` is computed from the buffer bindings so the
   sampler namespace does not collide with buffers (Vulkan / Metal).
2. Synthesizes a private `Shader_resource` of type `samplers` -- the "default
   uniform block" -- by mirroring every `combined_image_sampler` binding into
   `Shader_resource::add_sampler()`. The block is exposed via
   `Bind_group_layout::get_default_uniform_block()` and consumed by:
   - the shader source emitter in `shader_stages_create_info.cpp`, which injects
     `uniform sampler2D s_foo;` declarations into the GLSL preamble;
   - the Metal shader-stages prototype, which classifies each sampler as
     texture-heap or dedicated via `Shader_resource::get_is_texture_heap()` and
     routes it to the argument buffer or discrete set 0 accordingly;
   - the OpenGL `<4.30` fallback, which uses the `Shader_resource` member list
     to call `glUniform1i()` for each sampler when `layout(binding = N)` is not
     available.

Application code does not construct or mutate this block directly. Adding a
`combined_image_sampler` binding is the only way to declare a sampler in a
shader; the name / type / is_texture_heap information lives on the binding.

On the GL sampler-array and Metal argument-buffer paths, if no binding is
marked `is_texture_heap=true` and no binding is already named `s_texture`,
the impl appends an implicit `s_texture` array sized to the leftover texture
units. This is a convenience for callers (scene renderer, hextiles) that
just want "all leftover units available for material textures". Callers that
use a custom name or size (imgui's `s_textures`, rendering_test cells)
declare an explicit texture-heap binding and the implicit add is skipped.

## Texture heap

`Texture_heap` is the runtime allocation pool for material textures. It has one
of five backend strategies, selected at device init via `Device_info::texture_heap_path`:

| Path | How the shader samples | Where the handle comes from |
|---|---|---|
| `opengl_bindless_textures` | `sampler2D(handle)` inline | 64-bit bindless handle returned by `allocate()` and made resident by `bind()` |
| `opengl_sampler_array` | `s_texture[index]` array | Index returned by `allocate()` is an offset into the uniform sampler array |
| `vulkan_descriptor_indexing` | `erhe_texture_heap[index]` | Index into a descriptor-indexing array at set 1, binding 0 |
| `vulkan_sampler_array` | `erhe_texture_heap[index]` | Index into an array of `Device_info::texture_heap_size` samplers at set 1, binding 0, on a device without descriptor indexing |
| `metal_argument_buffer` | `s_texture[index]` array (in MSL argument buffer) | Index into the argument buffer at `[[buffer(14)]]` |

The public API is backend-neutral:

```cpp
Texture_heap heap{device, fallback_texture, fallback_sampler, &bind_group_layout};
heap.reset_heap(command_buffer);
uint64_t handle = heap.allocate(texture, sampler);
heap.bind(render_encoder);    // or a Compute_command_encoder; makes handles resident /
                              // updates descriptors / encodes arg buffer
heap.unbind(command_buffer);  // releases residency / clears bindings
```

`reset_heap()` starts an independent per-pass snapshot: several passes recorded
into the same frame (multiple scene viewports, shadow, imgui, ...) each get
slot state of their own, because recorded draws consume the heap contents only
at submit/execution time. Metal achieves this by encoding each pass's argument
buffer into a fresh ring-buffer range; Vulkan by acquiring a per-pass
`VkDescriptorSet` (recycled via `Device_impl::is_frame_completed()`, so a set
is only rewritten once the GPU has retired the frame that used it). GL needs
neither: bindless handles are stable per texture, and the sampler-array path
binds units at record time in an in-order API. Regressing this to a single
mutable table makes the last-recorded pass's textures win for every pass of
the frame (wrong textures whenever two viewports show different scenes).

The `Bind_group_layout*` parameter is how each backend derives its runtime
state without the caller having to know the layout details:

- **GL sampler-array** reads `get_texture_heap_base_unit()` / `get_texture_heap_unit_count()`
  from the layout impl to know where the heap's texture-unit range begins. When
  a caller declares an explicit texture-heap `combined_image_sampler` binding,
  the base unit and count come from *that binding's* `binding_point` and
  `array_size`. Otherwise they come from "one past the last dedicated sampler"
  and "whatever is left in `max_per_stage_descriptor_samplers`".
- **GL bindless** ignores the offset; handles are opaque 64-bit values.
- **Vulkan** (both paths) writes into its own descriptor pools and ignores the
  layout parameter; `bind()` takes the pipeline layout from the encoder.
- **Metal argument buffer** reads `bind_group_layout->get_default_uniform_block()`
  to find the texture-heap sampler declaration and compute argument-buffer slot
  IDs. Dedicated samplers in the same layout go to discrete set 0 instead.

Handles returned from `allocate()` are written into the material UBO and
sampled in the shader via the helper macros in `erhe_texture.glsl`, which
wrap the four backend-specific expressions.

## Set_sampled_image vs. texture heap

There are two ways a shader can end up reading a texture, and the choice is
made per `combined_image_sampler` binding:

- **Dedicated sampler** (`is_texture_heap = false`). The caller binds the
  texture per draw via `encoder.set_sampled_image(binding_point, texture, sampler)`.
  On Vulkan it becomes `vkCmdPushDescriptorSetKHR`, or a binding of the
  descriptor set of the next draw; on Metal it becomes
  `setVertexTexture`/`setVertexSamplerState` for the vertex stage and an
  entry of the layout's fragment argument buffer for the fragment stage
  (`doc/erhe/metal_backend.md` "Two Sampler Binding Paths"); on GL it becomes
  `glBindTextureUnit`/`glBindSampler`. Used for resources that change per-draw
  and are not in a heap: shadow maps (`s_shadow_compare`, `s_shadow_no_compare`),
  post-processing chains (`s_input`, `s_downsample`, `s_upsample`),
  text-renderer font (`s_texture`), etc.
- **Texture-heap sampler** (`is_texture_heap = true`). The caller drives the
  backing store through a `Texture_heap`. The shader indexes into the
  heap-visible sampler array; the handle/index is stored in the material UBO.
  Used for material texture arrays that change per-object rather than per-draw.

`Render_command_encoder::set_sampled_image()` reads the `Sampler_aspect` of
the matching binding to pick the correct image view aspect (`color` /
`depth` / `stencil`) -- a sampling view must commit to a single aspect per
VUID-VkDescriptorImageInfo-imageView-01976.

## Draw records: ERHE_DRAW_ID and ERHE_PRIMITIVE_INDEX

A multi-draw's per-draw data lives in a record array the shader indexes
(`erhe::scene_renderer`'s `primitive.primitives[]`, the ImGui renderer's
`draw.draw_parameters[]`). The GLSL preamble (`Shader_stages_create_info::
final_source()`) defines two names for the index:

- `ERHE_DRAW_ID` is the command's position in its multi-draw: `gl_DrawID`
  (`gl_DrawIDARB` with `GL_ARB_shader_draw_parameters`) where multi-draw
  indirect is native; a per-draw push constant on Vulkan without
  `multiDrawIndirect` + `shaderDrawParameters` and on MoltenVK (vertex and
  compute stages only); a `uniform int` on GL with emulated multi-draw (set
  per command when the program uses it; the commands of a program that does
  not are drawn all the same). Metal does not define it: it has no
  `gl_DrawID`, its backends bind no push constants, and its draws name their
  records by `first_instance` only. A device defines it exactly when one of
  `Device_info::use_multi_draw_indirect_core`, `use_multi_draw_indirect_arb`
  or `emulate_multi_draw_indirect` is set.
- `ERHE_PRIMITIVE_INDEX` is the record index, chosen once at device init as
  `Device_info::record_indexing`:
  - `Record_indexing::first_instance`: the instance index that carries the
    command's `first_instance` (instance count is 1): `gl_InstanceIndex` on
    Vulkan, native and emulated multi-draw alike (the emulation still issues
    one `vkCmdDrawIndexedIndirect` per command; MoltenVK lowers it to Metal's
    `instance_id`, which includes the base instance);
    `gl_BaseInstance + gl_InstanceID` on GL with GLSL 4.60, else
    `gl_BaseInstanceARB + gl_InstanceID`. Vulkan takes it when
    `drawIndirectFirstInstance` is enabled (`use_base_instance`), GL when it
    has base instance (4.2 / `ARB_base_instance`) and the shader built-in
    (GLSL 4.60 / `ARB_shader_draw_parameters`). Metal takes it always: each
    command is an indirect `drawIndexedPrimitives` that reads its base
    instance, and SPIRV-Cross lowers `gl_InstanceIndex` to `[[instance_id]]`,
    which includes it; the Metal preamble verifies the choice.
  - `Record_indexing::draw_position`: `ERHE_DRAW_ID`, and every command's
    `first_instance` stays 0. The null device, and Vulkan / GL devices
    without the capabilities above.

Both record arrays above are indexed by `ERHE_PRIMITIVE_INDEX`, and their
commands carry `first_instance` only under `Record_indexing::first_instance`;
outside the GPU tests (`Draw_indirect_test`, which colors by
`ERHE_PRIMITIVE_INDEX` where `ERHE_DRAW_ID` is not defined) no shader reads
`ERHE_DRAW_ID`.
A command can then name any record of the bound range, so passes that draw
different subsets of the same records can share one upload
(`doc/erhe/draw_list_renderer.md` "Record upload"). The device logs its choice
at startup (`Record indexing (ERHE_PRIMITIVE_INDEX): ...`).

## Storage blocks in vertex shaders

A vertex shader reads storage blocks and writes none. A Vulkan device without
`vertexPipelineStoresAndAtomics` (Mali-G52, Mali-G715) takes a vertex shader only when
each storage block that it declares is `readonly`, also a block that `main()` does not
use (`VUID-RuntimeSpirv-NonWritable-06341`; the validation layer reports a used block
only). So a block that a vertex shader reads is created with
`Block_create_info::readonly`, and `final_source()` and `make_portable_program_source()`
leave the other storage blocks of `interface_blocks` out of every stage but the fragment
and the compute shader (`Interface_block_selection`), on every backend. A vertex shader
that uses a block created without `readonly` does not compile. The declaration cannot
be `readonly` in one stage alone: glslang refuses to link a program whose stages declare
a block with different memory qualifiers.

The blocks that a fragment shader writes, `overdraw_count`, `pvs_layered` and
`occlusion_result`, are the ones left out; they need
`Device_info::fragment_stores_and_atomics`.

## Shader half and 8-bit types

`Device_info::shader_float16`, `shader_int8` and the 16-bit storage flags
(`storage_buffer_16bit_access`, `uniform_and_storage_buffer_16bit_access`,
`storage_push_constant_16`, `storage_input_output_16`) are backend-neutral
fields; the Vulkan and Metal preambles emit, for each flag that is set, the
GLSL extension directive with `: require`
(`GL_EXT_shader_explicit_arithmetic_types_float16`,
`..._int8`, `GL_EXT_shader_16bit_storage`) and the define
`ERHE_HAS_SHADER_FLOAT16`, `ERHE_HAS_SHADER_INT8`,
`ERHE_HAS_STORAGE_BUFFER_16BIT_ACCESS`,
`ERHE_HAS_UNIFORM_AND_STORAGE_BUFFER_16BIT_ACCESS`,
`ERHE_HAS_STORAGE_PUSH_CONSTANT_16` or `ERHE_HAS_STORAGE_INPUT_OUTPUT_16`
(one emitter, `write_shader_type_extensions()` in
`shader_stages_create_info.cpp`). `res/shaders/erhe_half.glsl` maps `half`
and `half_vec*` to the fp16 types under `ERHE_HAS_SHADER_FLOAT16` and to
`float` otherwise.

- **Vulkan** sets each flag from the device feature it enabled
  (`VkPhysicalDeviceShaderFloat16Int8Features`, the Vulkan 1.1 16-bit
  storage features).
- **Metal** (both backends) sets `shader_float16`, `shader_int8` and the
  buffer and stage input / output 16-bit flags: SPIRV-Cross lowers the
  SPIR-V Float16 and Int8 types to MSL `half` and `char` in arithmetic,
  device and constant buffers and `[[stage_in]]` / outputs, which every
  Apple GPU runs natively. `storage_push_constant_16` stays false: the Metal
  backends bind no push constants.
- **OpenGL** and the null device leave them false.

The fp16 float controls (`shader_denorm_flush_to_zero_float16`,
`shader_denorm_preserve_float16`, `shader_rounding_mode_rte_float16`,
`shader_rounding_mode_rtz_float16`) are backend-neutral too: Vulkan reports
`VkPhysicalDeviceFloatControlsProperties` (what may be selected; the
driver default can still flush), Metal reports its fixed behavior (fp16
denormals preserved, round to nearest even, under both MSL math modes).

## Draw count from the GPU

`Render_command_encoder::multi_draw_indexed_primitives_indirect_count(
primitive_type, index_type, indirect_offset, count_buffer, count_offset,
max_draw_count, stride)` is the multi-draw of
`multi_draw_indexed_primitives_indirect()` (the commands at
`indirect_offset` of the bound `Buffer_target::draw_indirect` buffer) whose
draw count the GPU reads from `count_buffer` at `count_offset` (one
`uint32_t`, 4-byte aligned), clamped to `max_draw_count`, so a compute pass
can write both the commands and their count (`doc/plans/culling.md` phase
6). It needs `Device_info::use_draw_indirect_count`: Vulkan enables
`VK_KHR_draw_indirect_count` when the device has it (enabling the extension
enables the `drawIndirectCount` feature it was promoted to in 1.2; the 1.2
feature struct cannot sit in the create chain next to the promoted
per-extension structs the device enables) and reports the capability on the
native multi-draw path only (the emulation issues one draw per command and
cannot read a GPU count); GL reports it from 4.6 (`glMultiDrawElementsIndirectCount`,
the count read from the `GL_PARAMETER_BUFFER` binding; the `erhe::gl`
loader takes the core entry point only); Metal reports it when the encoding
kernel below compiles at device init, and fails fatally in this overload;
the null device reports false and fails fatally if called. A count written by
a shader reaches the
draw after a `Memory_barrier_mask::command_barrier_bit` barrier (Vulkan
draw-indirect stage, indirect-command-read access; GL
`GL_COMMAND_BARRIER_BIT`, which covers the parameter buffer). The device
logs the capability at startup (`Draw indirect count: ...`).

### Indirect count draws

The form every backend with `use_draw_indirect_count` draws (Metal has no
other): a producer writes, per job, up to `max_draw_count`
`Draw_indexed_primitives_indirect_command`s at the job's `command_offset` in
a command buffer and their number into a count buffer, then declares a set of
them with `Compute_command_encoder::
prepare_indexed_indirect_count_draws(draws, prepare_info)` and draws job `j`
of the set with `Render_command_encoder::
multi_draw_indexed_primitives_indirect_count(set, j)` inside a later render
pass, after the pass has set the pipeline, vertex buffers and bindings. A
frame may prepare any number of sets, typically one per render pass just
before it (no render encoder open).

- `Indirect_count_draws(device, debug_label)` is persistent (one per
  producer): it keeps one slot per frame in flight, selected by
  `prepare_info.frame_index % get_number_of_frames_in_flight()` (frame
  indices do not decrease). Each prepare replaces the slot's state and gets
  the next sequence number; the returned `Indirect_count_draw_set` names the
  slot and the sequence number, and the draw verifies the set is the most
  recent prepare, so a set is drawn before the next prepare on the same
  `Indirect_count_draws`.
- `Indirect_count_draws_prepare_info`: the primitive type; the index buffers
  (`Indirect_count_index_buffer`: buffer, 16- or 32-bit index type; a job
  names one by index, so jobs of one prepare may draw from different
  buffers); the command buffer and the byte offset of command 0 (stride 20
  bytes); the count buffer, its byte offset and the byte stride between jobs'
  counts (one `uint32_t` read per job, clamped to `max_draw_count`); the jobs
  (`Indirect_count_draw_job`: `command_offset` in commands, `max_draw_count`,
  `index_buffer`), whose command ranges do not overlap.
- The producer's writes are ordered before the prepare's encoder as before any
  later pass: a separate compute encoder after a memory barrier.
- Vulkan and OpenGL: the prepare records the parameters; the draw binds the
  job's index buffer and the command buffer and issues the count draw above.
- Metal: the prepare dispatches a kernel in the given encoder (which leaves
  no erhe compute pipeline bound) that encodes each job's commands into an
  indirect command buffer and writes the job's execution range; the draw
  executes that range (`doc/erhe/metal_backend.md` "Multi-Draw Indirect").
  Shaders name their records by `first_instance`
  (`Record_indexing::first_instance`, "Draw records" above).
  The pipeline must be created with
  `Base_render_pipeline_create_info::indirect_count_draws =
  Indirect_count_draw_support::enabled` (or its variant requested through
  `Base_render_pipeline::get_pipeline_for(..., indirect_count_draws)`).
  Metal rejects that for a fragment shader with directly bound textures or
  samplers; the Metal backends bind none to fragment functions (dedicated
  samplers go through the fragment argument buffer, texture heap samplers
  through the heap's), so every render pipeline qualifies. The other
  backends ignore the field.

## Shader includes

`Glsl_file_loader` expands the `#include "..."` lines of a shader source,
and `Glsl_includer` serves them to glslang on Vulkan and Metal; both
resolve an include with `resolve_glsl_include()`, so both read the same
file. The name, as written, is tried under the primary directory, then
under each of `extra_include_paths` in order. A file shader's primary
directory is the directory of its top file, for nested includes too (an
include is not resolved relative to the file that includes it); the top
file itself is its path, or else its file name under an extra include
path. A shader given as a source string goes through the same expansion in
`Shader_stages_create_info::final_source()`
(`Glsl_file_loader::process_string_includes`), on every backend; its
primary directory is empty, so its includes resolve as given (relative to
the working directory) and then against `extra_include_paths`; a string
without includes is emitted unchanged. An `#include <...>` line is never
expanded by the loader: it is left to the compiler's preprocessor, so it
may only sit in a group the preprocessor skips (as the C-only includes of
`PNanoVDB.h` do). The loader expands includes without evaluating `#if`.

## Shader monitor baselines

A change is a file whose write time differs from the baseline the
`Shader_monitor` holds for it. The baseline is the write time a build read the
file at, not the time at registration, so a save between the two is reported.
Every build records it in its `Shader_dependency` list
(`Shader_stages::get_dependencies()`), taken before each read; a file read
more than once in a build keeps the first read's time.

Builds of one file register in any order. The first registration sets the
baseline to its read time. A later one (`add()`, `add_watch()`,
`note_reads()`) whose read time differs from the file's current write time is
out of date and replaces the baseline, so the file is reported as changed to
everything it is watched for, up to date users included. A later one that is up
to date keeps the baseline, so a change not yet handled stays detected. The
times are compared for equality alone: a save may move a write time backwards
(a restored file). When `update_once_per_frame()` handles a change, the new
baseline is the write time from before the rebuilds.

## SPIR-V debug info

`Glslang_shader_stages` picks the SPIR-V debug info before it compiles
(`glsl_to_spirv.cpp`, `get_spirv_options()`):

- Android builds compile with no debug info (`generateDebugInfo` and the
  non-semantic debug info off).
- Elsewhere the modules carry `OpLine` / `OpSource` debug info, and
  non-semantic debug info (`NonSemantic.Shader.DebugInfo.100` with the
  source, which RenderDoc uses for source-level shader debugging) where the
  module's consumer accepts it. glslang declares
  `SPV_KHR_relaxed_extended_instruction` in a large shader's module when its
  non-semantic debug info needs forward references, and a Vulkan device
  accepts that module only with the `VK_KHR_shader_relaxed_extended_instruction`
  feature enabled (`Device_info::shader_relaxed_extended_instruction`). So
  Vulkan emits non-semantic debug info only on a device with that feature,
  Metal (SPIRV-Cross, the flag false) never, and OpenGL always (the driver
  compiles the GLSL; the SPIR-V feeds only the reports).

The choice is part of the `Spirv_cache` key, so a module cached under one
choice is never loaded under the other.

## SPIR-V optimization

`Graphics_config::spirv_optimization` (default off; always on on Android,
where the editor turns it on at startup) runs the SPIRV-Tools
optimizer on every shader stage that `Glslang_shader_stages` compiles
(`glsl_to_spirv.cpp`, `optimize_spirv()`): spirv-opt's performance passes
(`Optimizer::RegisterPerformancePasses(true)`) with the entry point interface
preserved, because the stages of a program are optimized one at a time and
none may drop an input, output or resource the other side declares. The
non-semantic debug info stays in the module, so a GPU profiler still maps
shader samples to source lines. The optimized module is validated for the
target environment; when the optimizer fails or its output does not
validate, an error names the stage and the unoptimized module is used.
glslang's own `SpvOptions::validate` pass is off.

Optimized modules are cached in the `Spirv_cache` under a key that also folds
in the SPIRV-Tools version, so a process with the setting off never loads an
optimized module and a SPIRV-Tools update recompiles them. The setting is read
when a stage is compiled; changing it requires a restart.

It is meant for profiling runs, where the measured shaders should be the
optimized ones: the editor's `--benchmark` mode turns it on (the Quest
benchmark runs), and the desktop profiling scripts (`bistro_frame_bench.py`,
`render_thread_bench.py`, `nsight_graphics.py`) set the editor's
`ERHE_SPIRV_OPTIMIZATION=1|0` environment override, on by default
(`--spirv-optimization off` for an A/B run). SPIRV-Tools and SPIRV-Headers are
CPM dependencies pinned to the commits glslang's `known_good.json` names
(glslang is built with `ENABLE_OPT`). `optimize_spirv()`
(`shader_variant_report.hpp`) runs the same optimizer on any module, on any
thread.

Measured when it was added (2026-10-27, RTX 5070 laptop): the default scene's
157 programs went from 638k to 496k SPIR-V instructions, while the ray query,
DDGI and radiance cascades trace compute shaders grew 1.5 - 1.8x (their GPU
cost is unmeasured); the Bistro GPU frame span went from 7.84 ms to 7.70 /
7.45 ms.

## Portable programs

A program whose SPIR-V is compiled on one machine and used on another, so
that the other does not compile it (the texture graph programs of a prepared
asset, `doc/editor/prepared_assets.md` "Graph programs").

- `make_portable_program_source()` writes each stage of a
  `Shader_stages_create_info` as text that no device decides: `final_source()`
  holds what `Device_info` reports (workarounds, the draw id, the shader types),
  the portable source the interface blocks, the fragment outputs, the sampler
  declarations and the stage's inline source alone. A stage that names anything
  else does not compile.
- `Portable_program_source::get_hash()` hashes that text with the compile
  settings and the glslang and SPIRV-Tools versions, with hashes that are equal
  on every platform. Equal hashes mean equal modules.
- `compile_portable_program()` compiles it: no debug info and no names, the
  optimizer on, whatever the build and `spirv_optimization` say. The modules are
  kept in the `Spirv_cache`.
- `Shader_stages_create_info::stage_modules` takes the modules; the stages are
  then not compiled. Vulkan 1.3 alone uses them (`uses_stage_modules()`): the
  modules are SPIR-V 1.6, which a lower version does not take, and the Metal
  backends find a module's resources by the names it lacks. A shader variant
  browser recording compiles too, since it shows the sources.

## SPIR-V cache records

With `Graphics_config::spirv_cache_records` on (`auto`: on except on
Android; `on`, `off`), every stage `Glslang_shader_stages::link_program()`
compiles stores, beside its `Spirv_cache` entry and under the same key, the
`Spirv_cache_record` shader analysis reads: the top-level file name, the
source as glslang parsed it (`#version`, the preamble include, the file),
the synthesized preamble, the files the stage's parse included (its own,
not its program's: programs share cached stages, such as one vertex shader
under several post-processing programs), and the unoptimized module when
the cached module is the optimized one. With
`spirv_optimization` off nothing more is stored: the optimized module is
`optimize_spirv()` of the cached one. Files: `<key>.record.json` (written
last, so a record names only files that exist), the texts as
content-addressed blobs `blobs/<fnv64>.glsl` (a program's top-level file is
shared by all its variants), `<key>.unoptimized.spv`. A default editor
session's sources add about 47 KB per stage beside about 160 KB per module.

With records on a cache entry without its record is not a hit: the stage
compiles once and its entry gains a record, so an existing cache fills in
during one session. `Shader_program_module::cache_key` names the entry of
each module a program observer sees, so the observer reads the record later
(`Spirv_cache::get_record()`).

## Named define values

An enum-valued define names its value in the generated source.
`Shader_stages_create_info::define_constants` lists, per such define, its
`Shader_define_constants`: the constants that name its values and whether
the value is one of them (`Define_constants_kind::value`) or a bit mask of
them (`bit_mask`). `final_source()` emits each define that has an entry as
its constants followed by the define as the constant expression of its
value, with the number in a comment:

    #define ERHE_BXDF_MODEL_UNLIT 0
    ...
    #define ERHE_BXDF_MODEL_ANISOTROPIC_BRDF 2
    ...
    #define ERHE_BXDF_MODEL ERHE_BXDF_MODEL_ANISOTROPIC_BRDF // 2
    #define ERHE_FP16_PATHS (ERHE_FP16_PATH_MATERIAL | ERHE_FP16_PATH_BRDF) // 3

A constant shared by several defines (the `ERHE_TEXGEN_MODE_*` family of the
seven texgen axes) is emitted once. `get_define_value_expression()` gives the
expression; a value no constant names (and a non-numeric value) is emitted as
it stands. `defines` keeps the numbers, so program identity, the shader
variant browser key and every reader of the define list are unchanged.

The shader key provides the constants: `Shader_key::get_define_constants()`
(`erhe::scene_renderer`) builds them from the C++ enumerations behind the int
axes (`Bxdf_model`, `Material_blending_mode`, `Shader_debug`, `Texgen_mode`,
`Normalmap_encoding`, `Detail_blend_noise_space`, `Specular_anti_aliasing`, `Overdraw_count`, the
`Fp16_path` bits; the shadow filter kernel widths 0 / 2 / 4 / 6, bias and
technique values), with the GLSL names the shaders compare against. The
shader files keep their own definitions of those constants for the programs
built without a shader key; GLSL accepts a redefinition with the same value
and rejects one with a different value ("Macro redefined; different
substitutions"), so the two cannot drift apart silently. Count and size axes
(`LIGHT_COUNT_*`, `SHADOW_DEPTH_BITS`, `SHADER_MULTIVIEW_COUNT`) stay numbers.

## Build statistics

`Device::get_build_statistics()` returns the shader and pipeline build work
since device creation as a `Build_statistics`: five `Build_counter`s, each a
count and a time summed over all threads (so the times of parallel work add up
to more than wall time). `Device` owns the `Build_statistics_accumulator` the
backends report to (`build_statistics.hpp`); it is mutex protected.

| Counter | Counts | Time |
|---|---|---|
| `spirv_compile` | stages whose SPIR-V module glslang generated | all glslang work: parse, link, code generation, optimization and the cache write; a parse counts even when the stage's module then comes from the cache |
| `spirv_cache_hit` | stages whose module came from `spirv_cache/` | source assembly, key and file read |
| `shader_object` | `VkShaderModule`s (Vulkan); `MTL4` stage functions (Metal 4) | `vkCreateShaderModule`; SPIR-V to MSL translation and library compile |
| `render_pipeline` | successfully created `VkPipeline`s / `MTL::RenderPipelineState`s, graphics only | the creation call (Metal 4: the archive probe included) |
| `compute_pipeline` | successfully created compute `VkPipeline`s / `MTL::ComputePipelineState`s | the creation call (Metal 4: the archive probe included) |

The SPIR-V counters are filled on every backend that compiles with glslang.
`shader_object` and `render_pipeline` are filled by Vulkan and Metal 4 and
stay 0 on the others; `compute_pipeline` is filled by Vulkan, Metal and
Metal 4. The editor logs the statistics at main-loop frame 12,
with the wall time of `prewarm_all()`, as `Startup builds: ...`
(`log_startup`), and again in the same form as `Session builds: ...` when the
main loop ends, which covers a scene a startup script loads after frame 12.

## Shader errors

A shader that fails to compile or link, and a pipeline the backend cannot
create, reach `Device::shader_error()`, which calls the function
`Device::set_shader_error_callback()` installed; the editor's callback stops
the editor, since an engine shader that does not build is a bug. A source
whose failure is a result for its caller - the editor's texture graph composes
its fragment shaders from user-built graphs - is built while a
`Shader_error_capture` is alive on the building thread: the errors that thread
reports to that device go into the capture (`get_errors()`) instead of the
callback, and the prototype or pipeline reports itself invalid as usual.
Captures nest; each covers the thread that constructed it only.

On every backend a failure of a program shows up while it is built: the
prototype (compile and link), the `Shader_stages` (on Vulkan,
`vkCreateShaderModule()`) or the `Render_pipeline` (the pipeline state object,
created by its constructor). Binding a `Render_pipeline` with
`set_render_pipeline()` creates nothing, so a capture around the build covers
the program. `set_render_pipeline_state()` instead creates its pipeline at the
first draw that uses it (Vulkan, Metal, Metal 4) and reports a failure there,
on the drawing thread; a program whose failure is a result builds a
`Render_pipeline`.

## Persistent pipeline data

`Device::has_persistent_pipeline_data()` is true when device creation loaded
pipeline data an earlier run persisted: on Vulkan, the pipeline cache file
accepted as initial data (`doc/erhe/vulkan_backend.md` "Pipeline cache
persistence"); on Metal 4, an opened pipeline archive
(`doc/erhe/metal4_backend.md` "Pipeline archive"). OpenGL (the driver's cache
is not observable), Metal and the null backend report false.

## Shader program observer

`Device::set_shader_program_observer()` installs one function called for
every program built from SPIR-V - compiled by `Glslang_shader_stages` or
served whole from the `Spirv_cache` - on the building thread, with the
program's create info and per stage the module the device uses
(`Shader_program_module`). The editor's background shader analytics use it
(doc/editor/shader_analytics.md).

## Shader variant browser

`Graphics_config::shader_variant_browser_directory` (empty: off; the editor
sets it from `--shader-variant-browser <directory>`) makes `Device` own a
`Shader_variant_report` (`shader_variant_report.hpp`) that records every
program `Glslang_shader_stages::link_program()` compiles, at the time it is
compiled: per stage the top-level source as parsed, the synthesized
`erhe_preamble.glsl`, the unoptimized SPIR-V and the SPIR-V after the
optimizer of "SPIR-V optimization" (which runs for the report whether or not
`spirv_optimization` is on; the module the device uses follows that setting).
While the report exists a `Spirv_cache` entry is read only when it carries
its record ("SPIR-V cache records"), and the program is recorded from the
records; every other program compiles, so every program the session uses is
recorded. A recording starts fresh:
the report's constructor removes the directory's `variants/`, `index.html`,
`analytics.js` and `fragments.js` of an earlier recording.

A program's id `<id>` is stable across sessions: 16 hex digits of the
64-bit FNV-1a hash of its key, the JSON `[name, variant defines]` that
`fragments.js` also matches by (an id colliding with another program's gets
`_<index>` appended, with an error log). Its index is the recording order
(the `#` column); a program compiled again in the session replaces its
record and keeps its index.

Each recorded program writes `variants/<id>.html` (per stage sizes and five
tabs: the program's identity - every define with its value, then the
`ERHE_ATTRIBUTE_<name>` and `ERHE_VERTEX_*_ENCODING` defines its vertex
format contributes (`Shader_stages_create_info::get_variant_defines()`;
two programs of one shader key and different vertex formats are different
programs) - and, for an
enum-valued define, the name of its value ("Named define values"; also in
the index's key tooltips and the manifest's `define_value_names`), the sources including
the included files, the SPIR-V disassembly before optimization and after it,
and, when `analytics.js` is present, one tab per analyzed core, such as
"Mali G310" and "PowerVR BXM-8-256", from "Mali analytics" and
"PowerVR analytics" below; the active tab is
remembered across program pages)
and the raw modules `variants/<id>_<stage>.spv` / `<id>_<stage>_optimized.spv`
and sources `variants/<id>_<stage>.glsl` (the top-level source as parsed) /
`<id>_<stage>_preamble.glsl`,
and rewrites `index.html`: a sortable, filterable table of every program
recorded so far (program name, variant key, stages, SPIR-V bytes and
instruction counts before and after optimization) that shows the selected
program's page beside it. The buttons on the bar between the two panes
collapse either pane so the other takes the window (never both; selecting a
row shows a collapsed page pane again; the state is remembered). The variant key column has one fixed-width slot
per define axis that varies among the programs of one name, in the order
the axes first appear, so the parts align down the table; a slot shows the
axis's compact code (a table in the page for the known axes, `Sk` for
`ERHE_USE_SKINNING`, `vN` for `ERHE_USE_VERTEX_VARYING_NORMAL`, `B2` for
`ERHE_BXDF_MODEL=2`; the initials of the words for any other; a boolean
axis shows the code alone, a numeric one the code and the value) or a dot,
its tooltip the full define, and the cell's tooltip the whole key, every
define included (an
axis every variant of a program sets the same way is configuration and
shows there only). The filter matches the full defines too. Only the table rows stay in
memory. Recording runs on whichever thread compiles; `add()` takes the
report's mutex.

Each `add()` also rewrites `variants/manifest.json` (schema
`erhe_shader_variants` 2; schema 1 had numeric ids, the recording order): a `tools` block naming what produced the modules
(`Shader_variant_report_tools`: the graphics API, the glslang and SPIRV-Tools
versions, the optimizer's target environment, whether
`spirv_optimization` was on, the `Device_info` texture heap path and size)
and, per program, its id (a string), index, name, every define, and per stage the type, the
entry point (`main`), the specialization constants (none; erhe sets none)
and the two module file names with their sizes and instruction counts, the
top-level source name (`main_name`) and the two source file names; per
program also the included files (`includes`, paths as the includer resolved
them). The manifest is the input of the analytics pass and of the editor's
Shader Variants window (doc/editor/editor.md "Shader variant browser").
`set_add_callback()` names a function `add()` calls at its end, on the
compiling thread under the report's mutex.

When `<directory>/fragments.js` is present (written by the MCP tool
`capture_fragment_invocations`, `doc/plans/shader_cost.md` A), `index.html`
adds a Fragments column group: per program the fragment shader invocations
of the captured frame and their share of the frame, and per analytics
column group the estimate of the frame's work of the variant - the
fragments times the fragment (or compute) `Main` cost after optimization
(Mali and PowerVR cycles) - with the estimate's share; the bar
names the captured frame and how much of its invocations the recorded
programs cover. Each program page names its fragments. Programs are matched
by name and variant defines (`JSON.stringify([name, defines])`), so a
capture matches a browser recorded by another session with the same
variants.

### Mali analytics

`py -3 scripts/shader_analytics.py <directory> [--core <name>] [--malioc <path>] [--powervr <path>] [--jobs N] [--force] [--check]`
runs the offline compiler of each `--core`: `Mali-<name>` cores the Arm
Mali Offline Compiler (this section), `PowerVR-<GPU>` cores the
Imagination PowerVR profiling compiler ("PowerVR analytics"). Without
`--core` every compiler found contributes its default core. For Mali it runs the Arm Mali Offline Compiler (`malioc`; found through `--malioc`, the
`ERHE_MALIOC` path list (executables or directories), or `PATH`; its install location is per
machine) on every stage module of the manifest, before and after the
optimizer, and keeps each raw JSON report as
`variants/<id>_<stage>[_optimized].<core>.malioc.json` (the compiler's
`performance` or `error` report plus an `erhe` block: core, compiler version,
command line, exit code). A report newer than its module with the same core
and compiler version is reused unless `--force`. A failed compile is a result
too: `Unsupported capability (<n>)` is resolved to the SPIR-V capability
name, and a compiler crash is recorded as an error naming the signal.
`--check` verifies the sidecar covers every stage of the manifest.

The pass writes `<directory>/analytics.js`
(`window.erhe_shader_analytics`, schema `erhe_shader_analytics` 2): per
core (its block names its `compiler`, `malioc` or `powervr`; `default_cores`
names the first core of each compiler), per program id, per stage, a
`before` and an `after` summary; for a Mali core with the compiler's variants (`Main`; `Position` and `Varying` for vertex shaders:
work and uniform registers, thread occupancy, stack, spill and alloca bytes,
16-bit arithmetic share, and the total, shortest-path and longest-path
cycles per pipeline with the bound pipelines), the shader properties
(uniform computation, side effects, coverage, late ZS test and update,
color buffer reads), the vertex attribute streams, warnings and notes. A
script element is the one way a page opened from disk reads a sibling
file, so the sidecar is JavaScript. When it is present, `index.html` adds
a column group per compiler, each from that compiler's default core, the
headers prefixed with the core (`G310`, `BXM-8-256`). The Mali group: the fragment or
compute `Main` total cycles before and after optimization with the bound
pipelines, the vertex `Position` and `Varying` cycles after, the maximum
work registers and the minimum occupancy over the stages, the spill bytes,
and flags (`spill`, `late-zs`, `coverage`, `side-effects`, `uniform-comp`,
`error`) that the filter box matches; the summary line adds the sum of the
`Main` cycles. Each program page's tab of a Mali core shows, per
stage, a before / after / delta table per compiler variant, the properties,
the attribute streams, warnings and the command line, or the error.

The default core is Mali-G310, the weakest core whose compiler accepts
erhe's modules as the device uses them. A sweep of 862 cached Vulkan modules
(2026-10-29, compiler 2026.5.0): every Bifrost core (Mali-G31 to Mali-G76)
rejects the 532 modules that declare `RuntimeDescriptorArray` (the
texture heap of `Texture_heap_path::vulkan_descriptor_indexing`) and the 12
ray-query modules; every Valhall core (Mali-G310 to Mali-G710) accepts all
but the ray-query modules (`RayQueryKHR`, a path erhe disables on devices
without ray query) and one module that crashes the compiler (the ImGui
renderer's vertex shader, which samples the texture heap and a sampler
array; signal 11 on every core); Mali-G620 and Mali-G1 accept the ray-query
modules too but reject the modules carrying
`SPV_KHR_relaxed_extended_instruction` (non-semantic debug info, which
erhe leaves out on devices lacking the feature; "SPIR-V debug info"). Bifrost cores
can analyze the modules of a run with `ERHE_VULKAN_DISABLE=descriptorIndexing`,
which declare an array of fixed size. The compiler takes, for a
SPIR-V module, only the API, the stage and entry point (detected from the
module), the core and `-S` specialization constants; defines are already
baked in and API-side pipeline state (depth write, alpha to coverage,
sampler filtering) is not modeled, so the cycle counts are a static
estimate per shader (Arm Mali Offline Compiler User Guide 2.7 - 2.9).

Future work: [plans/vulkan_texture_heap_sampler_array.md](../plans/vulkan_texture_heap_sampler_array.md)
(what else the backend needs on Bifrost drivers).

### PowerVR analytics

For `PowerVR-<GPU>` cores (default `PowerVR-BXM-8-256`)
`scripts/shader_analytics.py` runs the Imagination PowerVR profiling compiler
(`ProfilingCompilerCLIWrapper` of the PowerVR SDK, with its per-core compiler
libraries `libspvcompiler_sdk.<BVNC>.so` in the same directory; found
through `--powervr`, the `ERHE_POWERVR` path list, or `PATH`; its install
location is per machine) on every stage module, before and after the
optimizer, like the Mali pass. The compiler names a core by its BVNC; the
GPU name resolves to it through the BVNC list `ProfilingCompilerCLIWrapper
-h` prints (`35.3.408.101: Series B BXM-8-256, MediaTek Dimensity 930`), and
`PowerVR-<BVNC>` names one directly (a few Series 6 GPU names list several
BVNCs). A core is usable only when the SDK holds its SPIR-V compiler library.
The wrapper has no version option: the version is the DDK build the library
embeds (`rogueddk MAIN@6451761`). It detects the stage from the module's
entry point and takes no entry point name or specialization constants. It
writes its report into its working directory as `<module file name>.json`,
so each invocation runs in its own temporary directory; the exit code is 1
when the compile fails, with the error on stdout (`ERROR: Compiler failed
with unknown error.` for every rejected module), and a malformed module
crashes it (SIGABRT). Each raw report is kept as
`variants/<id>_<stage>[_optimized].<core>.powervr.json` (the compiler's
`information`, per shader variant (`Main`) its `counters` and its USC
`disassembly`, plus an `erhe` block: core, BVNC, compiler version, module,
command line, exit code, and the compiler's text on failure). The report's
`information.type` reads `vertex` for every stage and is not used. The
compiler is not deterministic on vertex modules: the same module compiled
again reports one instruction more or fewer (with the cycle, pre-feedback
cost and output register counts) in 16 of 20 vertex modules over 8 runs,
while fragment and compute modules repeat exactly; `Memory Used HWM` (the
compiler's own memory) varies on every stage.

Per stage the sidecar keeps, per variant, every counter under its long name
(cycle count, instruction count, temporary, input and output registers,
USC utilisation, maximum parallel instances, sample and iterate counts,
register bank reads, writes and clashes, pre- and post-feedback phase
costs) and the cycles, instructions, temporary registers, samples and USC
utilisation for the index. The cycle count (`uNaiveCycleCount`) is a
straight-line count: a loop body counts once whatever its trip count (a
fragment shader whose loop runs a uniform count of iterations: 511 cycles,
against 472 for the same body run once). The index column group: the
fragment (or compute) cycles before and after, its instructions and samples
after, the vertex cycles after, the maximum temporary registers and minimum
USC utilisation over the stages, and the `error` flag; the summary line adds
the sum of the fragment and compute cycles. The program page shows, per
stage, a before / after / delta table of every counter.

The default core is BXM-8-256, of the SPIR-V compiler libraries the
profiling compiler ships (22.87.104.18 GE8320, 24.50.208.504 GM9445 and
35.3.408.101 BXM-8-256) the one that accepts erhe's modules as the device
uses them. A sweep of 3146 cached Vulkan modules (2026-11-04, build
MAIN@6451761): BXM-8-256 (Volcanic) accepts all but the 34 ray-query
modules; GM9445 (Rogue) also rejects the 1862 modules that declare
`RuntimeDescriptorArray` (the Vulkan texture heap), as Mali Bifrost does
(GE8320 compiles a trivial shader and rejects the texture heap `standard`
fragment shader too; not swept).

## Swapchain composite alpha
The Vulkan swapchain uses `VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR` unless the window was created with `framebuffer_transparency` (`doc/erhe/window.md` "Window transparency"). Then it uses the first mode the surface supports out of `PRE_MULTIPLIED`, `POST_MULTIPLIED` and `INHERIT`. If the surface reports only `OPAQUE`, it keeps that, and whether the window shows through is up to the driver: the NVIDIA X11 driver reports only `OPAQUE` but still passes through the alpha of a depth-32 window. The choice and the supported set are logged once per change (`Surface_impl::choose_composite_alpha()`).

## Surface output transfer

Shaders that write the window swapchain output linear Rec.709 with 1.0 at SDR
white. `Device::get_surface_output_transfer()` says how the final pass maps
that to the swapchain:

| `Output_transfer` | Swapchain | Final pass |
| :--- | :--- | :--- |
| `hardware_srgb` | `_SRGB` format, `srgb_nonlinear` | writes linear; the hardware encodes |
| `shader_srgb` | `_UNORM` format, `srgb_nonlinear` | applies the sRGB encode in the shader |
| `extended_linear` | float format, `extended_srgb_linear` (scRGB, 1.0 is 80 nits; on Metal EDR 1.0 is SDR white) | multiplies by the SDR white level (`erhe::window::Window_hdr_state`) |
| `pq` | 10-bit `_UNORM` format, `hdr10_st2084` | multiplies by the SDR white level in units of 10000 nits, converts Rec.709 to Rec.2020 and applies the PQ (SMPTE ST 2084) encode |

`Surface::get_color_space()` reports the colorspace (`Surface_color_space`)
and `Device::get_surface_color_format()` the swapchain format. The OpenGL
swapchain reads the default framebuffer the driver created
(`GL_FRAMEBUFFER_ATTACHMENT_COMPONENT_TYPE` and `_RED_SIZE` of
`GL_BACK_LEFT`) and logs it ("Default framebuffer: ..."): a float one is
`format_16_vec4_float` with `extended_srgb_linear` (Windows composites it
as scRGB), a deeper than 8-bit
normalized one is `format_packed1010102_vec4_unorm` with `srgb_nonlinear`
and no sRGB encode, and an 8-bit one is `format_8_vec4_srgb` with
`srgb_nonlinear` (`GL_FRAMEBUFFER_SRGB` enabled). The pixel format is fixed
at window creation; the SDL window requests a float framebuffer only for
`Window_configuration::prefer_high_dynamic_range` with HDR on at the
primary display, and 8-bit sRGB capable otherwise (`doc/erhe/window.md`).
The AMD Windows driver fixes how a float framebuffer is presented when the
window is created: one created with HDR on stays scRGB after HDR is
switched off, one created with HDR off shows its values as sRGB-encoded
(too dark). Requesting float only with HDR on keeps to the first case. Without a surface, and for a
swapchain format of `format_undefined` (the null backend), the transfer is
`hardware_srgb`. Every pass that writes the window swapchain applies the
transfer; the editor's startup status display encodes its clear color and
its text color on the CPU, and in `extended_linear` draws white text with
the SDR white level as the `Text_renderer::render()` color scale.

The Vulkan surface scores each (format, colorspace) pair
(`Surface_impl::get_surface_format_score()`):

- Only formats that round-trip through `erhe::dataformat::Format` are
  candidates, since pipelines take the swapchain format from it. The 10-bit
  formats are `format_packed1010102_vec4_unorm` (`A2B10G10R10_UNORM_PACK32`,
  red in the low bits) and `format_packed1010102_vec4_bgra_unorm`
  (`A2R10G10B10_UNORM_PACK32`). A pair scoring 0 is never selected; when no
  pair scores above 0 the surface logs an error.
- `_SRGB` with `srgb_nonlinear` is a full candidate. An 8-bit `_UNORM` with
  `srgb_nonlinear` is a full candidate when
  `Surface_create_info::shader_output_transfer` is set (the application's
  final pass applies the transfer) and a last resort otherwise; hardware
  encode wins a tie.
- scRGB (a float format with `extended_srgb_linear`) needs
  `shader_output_transfer`; with
  `Surface_create_info::prefer_high_dynamic_range` set it wins over every
  SDR pair.
- The 10-bit pairs come after all of the above: a 10-bit `_UNORM` format
  with `srgb_nonlinear`, and with `hdr10_st2084` (above the SDR one when HDR
  is preferred). Their transfer runs in the shader before blending, so
  blending runs on encoded values and anti-aliased and translucent UI
  comes out darker than on the `_SRGB` and scRGB pairs. They are selected
  only when the surface offers nothing else;
  `Window_configuration::color_bit_depth` does not pick the Vulkan format.
- Other colorspaces (Display P3, BT.2020 linear) are a last resort.

`Surface::request_dynamic_range(Dynamic_range)` (any thread) changes the
preference at run time: at the next frame begin the Vulkan swapchain
re-queries the surface formats, which change with the display's HDR mode,
re-chooses, and is recreated when the pair changed. Render passes of the
swapchain bake its format, so their owners recreate them when
`Device::get_surface_color_format()` differs from the format they were built
for (`erhe::imgui::Window_imgui_host`); pipelines key on the format and
follow. The other backends ignore the request.

With `VK_EXT_hdr_metadata`, an `extended_srgb_linear` or `hdr10_st2084`
swapchain gets `VkHdrMetadataEXT` at every (re)initialization: Rec.709
primaries and D65 white (the content gamut), maximum luminance and maximum
content light level at the display peak (SDR white level times HDR
headroom), maximum frame average light level at SDR white.

The Metal backends choose at creation: with `prefer_high_dynamic_range` and
`shader_output_transfer` the `CAMetalLayer` is `RGBA16Float` with
`wantsExtendedDynamicRangeContent` and `kCGColorSpaceExtendedLinearSRGB`
(`extended_srgb_linear`, swapchain format `format_16_vec4_float`), and
`BGRA8Unorm_sRGB` otherwise.

Screenshot readback (`Device::capture_last_frame`) returns sRGB encoded
RGBA8. On Vulkan 8-bit and 10-bit `srgb_nonlinear` content is copied;
`extended_srgb_linear` (`R16G16B16A16_SFLOAT`) and `hdr10_st2084` are
divided by the SDR white level the frame was captured with, clamped to SDR
white and encoded. On Metal an 8-bit layer is copied and an EDR
(`RGBA16Float`) layer, where SDR white is 1.0, is clamped and encoded the
same way. The conversions shared by the backends are in
`erhe_graphics/readback_conversion.hpp`.

The selected format and colorspace are logged at `info`. The editor logs the
transfer at startup ("Window output transfer"). Future work:
[plans/hdr_output.md](../plans/hdr_output.md).

## Present calibration cache

The present calibration (`present_calibration.hpp`; the probes are described
in `doc/erhe/metal_backend.md` "Frame pacing") takes 2 - 3 s of device init
on a presentation path that honors target present times: Metal and Metal 4
tier M, and Vulkan tier W through `VK_GOOGLE_display_timing` (MoltenVK). Its
result depends on the display, its mode, the compositor and the present path,
so a run reuses the result an earlier run measured on the same combination
(`present_calibration_cache.hpp`, `Present_calibration_store`, owned by
`Device`).

**Key** (`Present_calibration_key`), from OS APIs only
(`query_present_calibration_key`, `present_calibration_key_apple.mm`, shared
by the three backends; the window system's display name is stored as a
label and never compared):

- the window's `NSScreen` display (`NSScreenNumber`): `CGDisplayVendorNumber`,
  `CGDisplayModelNumber`, `CGDisplaySerialNumber`;
- `CGDisplayCopyDisplayMode`: pixel width and height, refresh rate, IO flags;
- `NSScreen`: `backingScaleFactor`, `minimumRefreshInterval`,
  `maximumRefreshInterval`, `displayUpdateGranularity`,
  `maximumFramesPerSecond`;
- the window mode (windowed or fullscreen) at the time of the measurement;
- the OS version (`NSProcessInfo operatingSystemVersion`) and build
  (`kern.osversion`);
- the GPU name (`MTLDevice name`; `VkPhysicalDeviceProperties::deviceName`
  on Vulkan, the same name under MoltenVK);
- the present path: `metal`, `metal4`, `moltenvk_display_timing` (or
  `vulkan_display_timing` for another driver);
- `c_present_calibration_version`, bumped on any change to the runner's
  constants or phases or to a backend's probe configuration (layer pixel
  format, drawable / swapchain image count, display sync, queue depth).

Elsewhere (no Apple query) there is no key and the probes run every start.

**File**: `cache/present_calibration/<hash>.json` under the working
directory, the hash being FNV-1a 64 of the key's canonical JSON text. It
holds the key fields in clear (compared field by field on read: an entry
whose fields differ is a miss that names the first differing field), the
display label, the calibration (validity, status, period, request offset and
window, deadline offset and every probe sample; floats as hexfloat strings),
the measurement time (Unix seconds and UTC) and the writing build
(`erhe::version`). It is written atomically (temporary file, then rename).
The GPU pre-warm kernel rate is not cached: it is a GPU clock property,
measured every start before the cache lookup.

**Use**: at device init the backend calls `Device::begin_present_calibration`
with the window, its GPU name and its present path; a valid entry for the key
is adopted (`present calibration: cached <file>, measured <UTC>, <N> days
old`) and the probes are skipped; otherwise the probes run and
`Device::finish_present_calibration` writes a valid result. Reads are
disabled (the probes always run, and the entry is rewritten) by the graphics
config field `present_calibration_cache` = false or the environment variable
`ERHE_PRESENT_CALIBRATION_CACHE=0`. The GPU tests run with frame pacing tier
off, so they never calibrate or touch the cache. `Device::get_present_calibration_state`
reports the calibration with its source (`measured`, `cached` or `none`),
the key and the file name (MCP `get_frame_pacing_status`
`present_calibration`).

**Invalidation**:

- A changed key is a miss. At run time the window's display-changed
  callback (display move, mode change, fullscreen enter and leave) calls
  `Device::refresh_present_calibration_for_display`: a changed key adopts
  the cached entry for the new key, or clears the calibration (the pacer
  then uses its defaults, as it does when the refresh period moves by more
  than 1 %) and logs that the next start calibrates for that display. The
  probes do not run at run time. The session's own calibrations are kept
  in memory per key and looked up first, whatever the read setting, so a
  window that returns to a display it was calibrated on in this session gets
  that calibration back. Either way the backend hands the
  presentation to the editor again (`Display_refresh_resolver::notify_presentation`),
  which re-seeds the pacer (`apply_display_presentation`).
- Stale-low (the compositor became slower than the entry): the pacer's
  deadline estimate held at the calibrated ceiling (the deadline offset
  plus half a period, within `deadline_ceiling_tolerance`, 0.1 ms, since the
  estimate decays slowly between raises) for
  `Frame_pacer_tunables::deadline_ceiling_sustain_samples` (240) consecutive
  deadline samples
  (`Frame_pacer::is_deadline_offset_ceiling_sustained`) makes the frame
  pacing observer call its deadline ceiling callback once per pacer; the
  editor deletes the entry (`Device::remove_present_calibration_cache_entry`)
  and the running session keeps the estimate.
- Stale-high (the compositor became faster) is not observable from the
  feedback; there is no age limit. The entry's age is logged at every start,
  and MCP `recalibrate_present` and the Settings window's "Re-measure at
  Next Start" button delete the entry so the next start measures.
- The editor uses the calibration only while the resolved refresh period is
  within 1 % of the calibrated period (`Frame_pacing_observer`).
- The window mode is part of the key and a fullscreen key never falls back
  to the windowed entry: the compositor's request window differs between
  them (MoltenVK fullscreen 0 - 0.75 T against 1.0 - 1.75 T windowed,
  `doc/plans/frame_pacing_adaptive_sync.md` "Verification"). A run-time
  fullscreen toggle without a fullscreen entry runs on the pacer defaults
  (a quarter period request offset, the 2.5 ms deadline start) until a start
  in fullscreen calibrates it; a launch straight into fullscreen may
  calibrate while the Space animation runs.
- No key, so no caching: a window without a screen, a display without
  identity (vendor and model 0: virtual, Sidecar and AirPlay displays) or
  without a readable display mode.

## Texture properties

`Texture_properties` (`erhe_graphics/texture_properties.hpp`) are the
authoring properties of a source texture that its conversion reads
(`doc/plans/prepared_assets.md` R4.2, R4.3): `transfer_function` (sRGB or
linear), `normal_encoding` (not a normal map, three component, two
component), `generate_mipmaps` and the edge wrap modes `wrap_u` / `wrap_v`.
`Texture` registers each as a value property in the "Texture" group
(`transfer_function_property`, ...), so the Properties window shows them and
MCP `set_item_property` edits them; `get_texture_properties()` /
`set_texture_properties()` read and write all five. A loader sets them on
the textures it creates: the glTF parse from the file or from the uses
(`doc/erhe/gltf.md` "Texture properties"), a standalone image file from its
decoded format. `derive_texture_properties()` is the derivation from uses: the
first use decides (base color, emissive and other color slots sRGB; every
other slot linear; a normal slot three component), and the later uses that
would decide otherwise are counted. Tests: `erhe_graphics_tests`
`Texture_properties.*`.

What reads them: the glTF decode takes the transfer function for the color
space of the decoded format and skips mipmap generation when
`generate_mipmaps` is off; `transcode_ktx2_basis_to_raw_blocks()` takes the
color space and, through `Ktx2_normal_layout` (`Image_loader_ktx2::set_normal_layout()`),
the two component layout instead of detecting it. An edit takes effect at
the next load or conversion; the loaded texture is not converted again.
The Basis Universal encoder (below) reads all five.

## Basis Universal encoder

`encode_image_to_basis_ktx2()` (`erhe_graphics/basis_encoder.hpp`) turns a
PNG / JPEG image into a Basis Universal KTX2 file: the editor's Basis texture
items (`doc/editor/prepared_assets.md` "Export"). It decodes the image with
`Image_loader` to RGBA8 with alpha premultiplied - the pixels a load of the
image uploads - and encodes UASTC LDR 4x4 with basisu's `basis_compressor`,
single threaded (the caller runs one encode per image in parallel), Zstandard
supercompressed. The texture properties decide the rest: the transfer
function the perceptual metrics, mip filtering and KTX2 transfer function;
`generate_mipmaps` the mip chain (basisu's default kaiser filter), wrapping
at the edges unless both wrap modes clamp; a three component normal map has
its mip normals renormalized, a two component one is stored X in RGB, Y in A
with the `--normal-mode` marker (`is_ktx2_two_component_normal()`), the layout
`transcode_ktx2_basis_to_raw_blocks()` reads. `Basis_encode_settings` holds
the UASTC pack level (default 2, basisu's default) and the Zstandard level
(default 6). The output is deterministic. A KTX2 input is refused.

The encoder sources come from the same download-only `basis_universal`
package as the transcoder and are compiled into the interface target with
`ERHE_BASIS_ENCODER` (default `ON`, forced `OFF` on Android: the device never
encodes), scalar (no SSE 4.1, OpenCL or astcenc inside basisu). Without it
`basis_encoder_none.cpp` is compiled: `is_basis_encoder_available()` is false,
`get_basis_encoder_version()` empty and the encode returns nothing (logged).
Tests: `erhe_graphics_tests` `Basis_encoder.*`.

## GPU block compressor

`Block_compressor` (`erhe_graphics/block_compressor.hpp`) encodes one level
to block bytes on the GPU. The target is an `erhe::dataformat::Format` the
backend's encoder writes, the effort `fast` or `high`:

| Backend | Implementation | `can_encode()` |
|---|---|---|
| Vulkan | `vulkan/vulkan_block_compressor.cpp` over mango's Vulkan codec | BC1, BC3, BC4, BC5, BC6H (unsigned), BC7 and ASTC 4x4, the only ASTC footprint `erhe::dataformat` names; no SNORM format |
| Metal, Metal 4 | `compute_block_compressor.cpp`, "Compute block encoder" below | BC7 and ASTC 4x4 (UNORM and sRGB), BC5 and BC4 (UNORM): every format of the bakes and of the glTF reduction |
| OpenGL, none | a stub: `is_available()` is false, `compress()` returns `unavailable` | nothing |

The effort changes nothing for BC7. For BC5 (R and G) and BC4 (R) `high` adds
one refinement pass of the block endpoints. For ASTC it picks the kernel, the same one on every backend: `fast`
is a single plane encoder, `high` searches one and two planes and partitions.
Neither writes alpha: a direct `compress()` of a source with alpha succeeds
and its blocks are opaque (`high` ignores the alpha, `fast` lets it steer the
color fit), so a caller that needs alpha encodes on the CPU, as
`reduce_rgba8_image()` does.

`can_encode()` false means "no GPU encoder of this format", not "cannot
compress": every caller keeps the CPU encoders of "Image reduction"
(`reduce_rgba8_image()` chooses per chain), so the texture graph bakes and the
glTF load-time reduction compress on every backend. The source is one of:

- RGBA8 host pixels, encoded as stored codes: the target format names their
  color space, so sRGB data reaches an sRGB target this way.
- A `Texture` level of layer 0: a 2D, single sample texture with sampled
  usage, an uncompressed UNORM, SNORM or float color format (not sRGB, whose
  sampling would hand the encoder linear values; not integer or scaled), and
  on Vulkan the level tracked in `SHADER_READ_ONLY_OPTIMAL` (the Metal
  backends track no layout, so a level never written is encoded as it is).
  Any extent is accepted;
  partial edge blocks are encoded. The tracked layout advances when a
  barrier is recorded, not when it is submitted, and nothing records which
  command buffers wrote a texture, so the caller keeps this contract:
  `compress()` runs on the thread that recorded the writes (or one ordered
  after it by a handoff), after the command buffer holding them was
  submitted (`submit_command_buffers()` / `submit_command_buffer_and_wait()`
  returned, or the frame that recorded them ended), and no other thread
  records commands for the texture until `compress()` returns. On Vulkan
  mango records no barrier for the source, so the barrier that ends the writes
  also covers compute shader reads (`sampled` without a stage qualifier, or
  with `compute_shader`); the compute encoder records its own.

A refused source returns `invalid_source`, a format the encoder cannot
write `unsupported_format`, each with a logged warning; the checks every
backend shares are in `block_compression_validation.cpp`. `compress()` blocks
until the GPU has finished, runs on any thread, and calls are serialized.
Shaders are compiled on the first encode that needs them. The compressor is
destroyed before its `Device`.

On Vulkan the compressor owns one `mango::vulkan::Allocator` adopting the
device's `VmaAllocator` and one `mango::vulkan::TextureCompressor` on the
graphics queue, whose submits take `get_queue_mutex()` for the
`vkQueueSubmit` only; `compress()` waits for its fence.

Plan: `doc/plans/mango_texture_compression.md`,
`doc/plans/metal_block_compression.md`. Tests: `erhe_graphics_gpu_tests`
`Block_compressor*`; `DISABLED_quality_beside_the_cpu` and
`DISABLED_chain_timing` log PSNR and wall time.

### Compute block encoder

`compute_block_compressor.cpp` runs mango's GLSL kernels
(`mango/image/block_kernels.hpp` and `astc_kernels.hpp`, the target
`mango-image`) through `erhe::graphics` compute. `c_kernels` lists them: the
formats and the effort a kernel serves, the rows of one upload, and for a
kernel that encodes an image in one dispatch its source and the name and the
extra members of its parameter block with their value per effort; such a kernel
is one more entry. ASTC
`high` is the kernel of several passes ("ASTC High" below).

- Interface of a one dispatch kernel: the body is compiled unchanged behind declarations erhe
  generates. The parameters (a push constant block in mango) are a uniform
  block of the same instance name at binding 0, the blocks a storage block at
  binding 1 (the define `blocks` names its array), `uSrc` a dedicated sampler.
- Pixels go into a `format_8_vec4_unorm` texture through a host-visible
  buffer, in bands of 1024 rows (256 for ASTC `high`), one submit each. The texture and the buffers
  are kept between encodes and only grow, so the bands bound what a large
  image leaves allocated.
- The body fetches level 0, so a source level above 0 is read through a
  texture view that starts at it.
- A kernel that does not build is the result `failed` of every encode that
  needs it (`Shader_error_capture`), and the caller's CPU encoder takes over.
- The command buffer is a `Command_buffer` the encode constructs and owns. One
  from `Device::get_command_buffer()` belongs to the device frame current at
  its allocation and is destroyed when that frame retires, which can happen
  while a worker thread still records or submits it. The commit is counted to
  the frame current at `begin()`, so `acquire_frame_slot()` of a later frame
  may wait for an encode in flight. Where that frame retired before the
  commit, Metal counts the commit to no frame and Metal 4 to the oldest frame
  not retired yet; either way the encode's own wait keeps what it uses alive.
- The encode takes no part in the frame model: its buffers, texture and
  command buffer are its own, and the device entry points it calls are those
  worker threads call beside the render phase. The main thread may therefore
  encode in any frame phase.
- A texture source is read behind a `texture_barrier` with
  `Barrier_scope::earlier_submissions` after every kind of write, so the
  barrier of the writer need not name compute reads.
- An encode the GPU does not complete (`Submit_status::failed`) is the result
  `failed`, without blocks.

#### BC5 and BC4

The blocks of both Metal backends equal KosmicKrisp's, and the encoder is
closer to the source than the CPU's (`DISABLED_quality_beside_the_cpu`, PSNR
of level 0 in dB; `DISABLED_chain_timing`, a 2048 chain on Metal in Release):

| | GPU `high` | CPU |
|---|---|---|
| BC5, normal, 128 | 43.7 | 43.2 |
| BC5, detail (noise), 128 | 42.2 | 41.9 |
| BC5, normal, 1024 | 63.8 | 55.9 |
| BC4, normal, 128 | 42.8 | 42.2 |
| BC4, detail (noise), 128 | 42.3 | 41.9 |
| BC4, normal, 1024 | 61.0 | 55.2 |
| BC5 chain, 2048 | 18 ms | 82 ms |
| BC4 chain, 2048 | 17 ms | 47 ms |

#### ASTC High

`getAstcHighPlan()` gives the buffer sizes, the chunks and the workgroup
counts of an image; erhe runs footprint 4x4 at effort 0, what mango's Vulkan
codec runs for `High`.

- Passes: setup, sweep, rank, refine and select. Effort 0 keeps one candidate
  per block, so the plan skips scan and scatter, and only the passes it
  dispatches are built.
- Interface: a pass is compiled from mango's preamble, defines, storage buffer
  declarations (bindings 1 to 7, 9 and 10) and body, all unchanged; erhe
  generates the parameter block `u` as a uniform block at binding 8 and
  `uSrc`.
- Buffers: the constant tables (864 KB) are made once, with the pipelines. The
  buffers the passes hand to each other are ranges of one scratch buffer of
  about 420 bytes per block, kept between encodes. A band of 256 rows bounds
  it to 28 MB for a 4096 wide image and costs about 9 % of a 4096 chain's time
  against bands of 1024 rows (111 MB).
- Chunks: each band has a plan of its own, one chunk at every texture width.
  A texture source is one submit over the whole level, where the plan splits
  an image of more than 639104 blocks (256 MB of scratch) into chunks that
  reuse the buffers.
- Barriers: a `memory_barrier()` stands between all dispatches, those of the
  next chunk included.
- `Graphics_config::spirv_optimization` is for every shader of the device, so
  these kernels follow it. With it on (`--benchmark`, or set by the user) the
  blocks stay the same and an encode takes longer: a 2048 chain 72 ms against
  37 ms, the pipelines 1.9 s against 1.2 s. The SPIR-V optimizer's output
  is slower code for these kernels on the M4 Pro.

The first encode builds the five pipelines: 1.2 s cold, 0.04 s once the
system's shader cache has them. It holds the compressor's mutex, so it delays
other encodes and no frame: the bakes' encode jobs, the bake store task, an
Export and the glTF decodes call from workers. The callers that encode on the
main thread already block it for the encode: the compress command, which runs
a job no worker has taken yet, and an inline glTF decode.

Measured on the M4 Pro, Release, a chain of the two channel bump field
(`DISABLED_chain_timing`, wall time with the CPU mip filter, upload and
readback; the CPU is `medium_dual_plane`):

| Chain (ms) | Metal | Metal 4 | CPU, one thread |
|---|---|---|---|
| 1024 | 12 | 13 | 1258 |
| 2048 | 37 | 38 | 4158 |
| 4096 | 127 | 127 | 11804 |

PSNR of level 0 (dB), the same on Metal, Metal 4 and KosmicKrisp for `high`:

| Image | GPU `fast` | GPU `high` | CPU config of the bakes |
|---|---|---|---|
| color, 128 | 42.3 | 46.9 | 45.8 (`medium`) |
| detail (noise), 128 | 40.5 | 42.5 | 43.5 (`medium`) |
| normal, 128 | 31.9 | 48.4 | 42.7 (`medium_dual_plane`) |
| normal, 2048 | 53.4 | 61.0 | 59.3 (`medium_dual_plane`) |

## Zstandard

`zstd_codec.hpp`: `zstd_compress(data, level)` and `zstd_decompress(frame,
out)` handle one Zstandard frame in memory, with the zstd that Basis
Universal brings. Both run on any thread; an inflate to any other size than
`out` fails. A frame holds a checksum of its data, so a damaged one fails too.

## Image reduction

`reduce_rgba8_image()` (`erhe_graphics/image_encoder.hpp`) turns a
single-level RGBA8 image into a downscaled and, with an encode format, block
encoded mip chain (BC7, BC5, BC4 or ASTC 4x4, `doc/plans/memory_budget.md`
step 6; BC5 and BC4 serve the texture graph bakes of
doc/editor/graph_texture.md); `max_level_count` stops the chain
after that many levels.
The levels are halved on the CPU: each level from the one above, kept in
float, with sRGB RGB in linear light and alpha linear, clamped to [0, 1].
`Image_reduction::mip_filtering` picks the filter and the edge mode of each
axis (`Mip_edge::clamp`, the default; `wrap` for a tiling texture, so a wide
filter reads across the tile edge; `mirror`). `Mip_filter::box`, the default,
is a 2x2 average on even sizes, from basis_universal's resampler (its
contributor lists, `Resampler::make_clist()`, applied to all four channels at
once), which reads past an edge by the axis' edge mode itself.
`Mip_filter::lanczos` is LANCIR (`avir::CLancIR`, `a` = `Mip_filtering::lobes`),
sharper levels with more ringing, for the texture graph bakes of
`doc/editor/graph_texture.md`. LANCIR replicates the edge texel, so the level
is resized from a padded copy whose 8-texel margin holds what the axis' edge
mode reads past the edge (it covers 4 lobes at a 2x reduction), with the
resizing step and start offset placing the kernel on the unpadded level; a
level narrower than the margin is read several times over. Odd sizes are
resampled to `max(1, size / 2)` with fractional coverage.

### Filters

`Mip_filter::kaiser` and `Mip_filter::mitchell` are a scalar separable kernel
path (`next_level_kernel()`): per axis and destination texel, the weights of
the kernel stretched by the reduction factor, normalized to sum one, sources
through the edge mode, in scratch the resampler keeps. Kaiser is
`sinc(x) * I0(alpha * sqrt(1 - (x / lobes)^2)) / I0(alpha)` for `|x| < lobes`,
with `Mip_filtering::kaiser_alpha`; Mitchell is B = C = 1/3 with support 2 and
no parameter. `lobes` (2 to 4, default 3) is half the width of lanczos and
kaiser; `kaiser_alpha` (0 to 16, default 4, near basis_universal's 4.12) is
higher for softer levels. Both are clamped. The kernel path costs about
1.08x (mitchell), 1.3x (kaiser, 3 lobes) and 1.4x (lanczos, 3 lobes) of box
on a 2048 chain in Release; the narrower support outweighs LANCIR's
vectorization.

A 1-D kernel model of a 2x reduction (numpy; "tilt" is the false slope beside
a 45 degree crease after normalization; pass and alias are the gains at 0.5
and 1.25 of Nyquist):

| Filter | Overshoot | Tilt | Pass | Alias |
|---|---|---|---|---|
| box | 0 | 0 | 0.92 | 0.56 |
| lanczos, 3 lobes | 8.2 % | 3.2 deg | 1.01 | 0.12 |
| kaiser, 3 lobes, alpha 4.12 | 7.7 % | 3.0 deg | 1.00 | 0.12 |
| lanczos, 2 lobes | 5.1 % | 2.0 deg | 0.94 | 0.22 |
| mitchell | 1.9 % | 0.8 deg | 0.84 | 0.17 |

The lobe count decides the result, the window barely does: fewer lobes ring
less and alias more, and aliased normals sparkle under a highlight. Box never
over- or undershoots, so it suits packed data channels; a wide sinc gives the
sharpest color and the lowest alias gain, at the price of ringing (clamped)
and, on normals, a few degrees of tilt beside hard creases.

### Image content

`Mip_filtering::content` says what the channels mean (`srgb` must be false for
a unit vector mode):

- `Mip_content::color`: independent channels.
- `Mip_content::unit_vector_xyz`: a unit vector biased by 0.5 (`n = 2 * v - 1`),
  X, Y, Z in R, G, B. Every level is normalized.
- `Mip_content::unit_vector_xy`: the same vector written X in R, Y in G, B zero,
  A one, with `Z >= 0` (a negative `Z` is set to 0 and X, Y normalized again).

A level of a normal map is filtered as the three channels and normalized
because a two-channel level is correct only as the X and Y of a unit vector: a
filtered X and Y drop the length lost in Z, the shader's `Z = sqrt(1 - X^2 -
Y^2)` then leans the normal toward +Z and bumps flatten with distance. The
constructor normalizes level 0; `next_level()` filters as for color and keeps
the filtered, shortened vectors in `m_level`, so a level is
`normalize(filter^n(level 0))` and the normalization does not compound;
`write_rgba8()` normalizes each texel and, in the xy mode, drops Z. A texel
shorter than `2 / 255` is written as the flat normal (128, 128). The
normalization lives here, not in an editor pass over 8-bit levels, which would
normalize quantized, shortened vectors.

### Normal variance into roughness

A normalized level keeps the mean direction and loses the spread of the
normals under the texel, and a highlight on that mean sparkles.
`Image_reduction::roughness_widening` (`Mip_roughness_widening`, also the
last parameter of `make_rgba8_mip_chain()`) widens one channel of the levels
below 0, a roughness, by that spread. `unit_vectors` is the RGBA8 level 0 of
the image's size holding a biased XYZ normal map, with `vector_xy_scale` (the
material's normal scale), `channel` (that holds roughness), `roughness_factor`
and `strength`; an empty `unit_vectors` is no widening.

The mean of the level 0 normals under a texel comes from a second chain: a
box `Mip_resampler` over them, stepped with the image's chain, its shortened
`m_level` read as the mean. It is box whatever the image's filter, since
negative Lanczos weights make a length meaningless; it costs one more float
RGBA chain per encode. Per texel, with `g` the filtered roughness:

```
r      = length(mean normal)
kappa  = (3r - r^3) / (1 - r^2)          // vMF concentration estimated from r; nothing added at r = 1
alpha  = (factor * g)^2                  // the shader's roughness to alpha
alpha' = min(1, sqrt(alpha^2 + strength / kappa))
g'     = min(1, sqrt(alpha') / factor)   // g' = g when factor is 0
```

The normals are decoded with X and Y multiplied by the normal scale and
normalized, as the shader does. `1 / kappa` is the variance of a von
Mises-Fisher lobe fitted to the normals under the texel, added to the squared
alpha: the baked specular anti-aliasing of Frostbite and Unreal. The widening
is applied in `write_rgba8()` to the written level only, so it does not
compound; level 0 has `r = 1` and keeps its bytes, and `g'` is at least `g`
(the byte only grows) and at most 1. A texel with `1 - r` below
`c_no_spread` (`image_encoder.cpp`, 1e-6) counts as having no spread: float
rounding leaves the mean of equal normals up to 1.8e-7 short, while two 8-bit
normals one code apart are 7.7e-6 short and do widen. The quantization of an
8-bit normal map therefore reads as a small spread: a smooth curved surface
gains a code or two at roughness 0.1, and up to about 13 codes at roughness 0.

Not taken: Toksvig reads the length of unnormalized three-channel levels at
run time, which BC5 and normalized levels exclude; LEAN (mean slope and
second moments, two textures and a slope-space normal path) and CLEAN (one
isotropic moment) need a second texture and sampler per material. The baked
widening stores nothing new and the shader does nothing. The glTF load-time
reduction and the prepared assets' basis_universal levels filter normal maps
without normalizing or widening.

### Encoding

`make_rgba8_mip_chain()` returns the RGBA8 levels without encoding them. Given a `Block_compressor` that can encode the target format, each
level is encoded on the GPU from host pixels with the `high` effort, sRGB
codes going to the sRGB target unchanged; ASTC sources with alpha below one
stay on the CPU encoders, since the
GPU ASTC encoders write no alpha (t0rakka/mango#69). A failed GPU encode is
logged and the CPU encodes the rest of the chain. Without a compressor, or
one that cannot encode the format, every level is encoded on the CPU, on any
backend and on the calling thread.

The four CPU encoders: BC7 (`bc7e_scalar`, ultrafast), BC5 and BC4
(`basisu::bc_spmd::encode_bc5()` / `encode_bc4()`, scalar, high quality; BC5
is two BC4 blocks) and ASTC 4x4 (astc-encoder). The 4 x 4 blocks are gathered
with the edge clamp. `Image_reduction::cpu_astc_effort` (`Cpu_astc_effort`)
picks the astc-encoder config:

- `fast`: preset fastest, the default and the glTF load-time reduction's.
- `medium`: preset medium.
- `medium_dual_plane`: preset medium with `tune_db_limit` of the very thorough
  preset and `tune_2plane_early_out_limit_correlation` 0.99. Every preset can
  write dual plane blocks, but a block whose single plane result meets the
  quality target (medium: 52.9 dB) never looks for one, and a smooth two
  channel image meets it; the changed values remove that early out. The
  config is for the two channel images (X and Y, or metallic and roughness,
  in R and G with the identity swizzle, which the texture graph bakes use);
  `ASTCENC_FLG_MAP_NORMAL` sets weights for another layout (X in RGB, Y in
  alpha) and is not used.

Measured on the M4 Pro, one thread, one chain of a two channel bump field
(R and G; `Image_encoder.DISABLED_encode_timing`, run with
`--gtest_also_run_disabled_tests`); Debug has the encoder target optimized:

| Chain (ms) | 1024 Debug | 1024 Release | 2048 Debug | 2048 Release | PSNR 2048 (dB) |
|---|---|---|---|---|---|
| BC7 ultrafast | 178 | 63 | 639 | 136 | - |
| BC5 | 144 | 22 | 569 | 79 | 61.1 |
| BC4 | 133 | 11 | 530 | 46 | 59.4 |
| ASTC `fast` | 179 | 68 | 658 | 214 | 53.2 |
| ASTC `medium` | 372 | 257 | 1079 | 627 | 54.4 |
| ASTC `medium_dual_plane` | 1371 | 1236 | 4612 | 4075 | 59.3 |

The dual plane share of the ASTC blocks at 2048 is 0 (`fast`), 0.07
(`medium`) and 0.79 (`medium_dual_plane`). On the denser 128 x 128 normal
image of the tests `medium` and `medium_dual_plane` both reach 42.7 dB with a
share of 0.94, and astc-encoder reaches 44.7 dB at most at any preset, so the
CPU floor of the tests is 42 dB against the GPU `high` encoder's 45 dB.

The encoder sources (astc-encoder and basis_universal's BC7, BC4 and BC5
encoders, with the resampler) are the static library `erhe_graphics_encoders`,
compiled with optimization in Debug (`-O2`; MSVC keeps its Debug flags): an
unoptimized ASTC encode of one 2048 chain took 372 s. The glTF decode workers
call it with `Gltf_device_options::block_compressor`, concurrently;
`compress()` serializes them. The two encoders write different bytes of the
same format and size, so a cached reduction (`erhe_gltf`
`image_reduction_cache`) is valid whichever encoder made it; a texture graph
bake's key names its scene's encoder choice instead
(`doc/editor/graph_texture.md` "Bake format"). `out_encoder` reports which
encoder wrote the levels (`Block_encoder`). Tests:
`erhe_graphics_tests` `Image_encoder.*` (CPU; the BC5, BC4 and ASTC dual plane chains, the wrap, odd-size and Lanczos
cases - one halving against the kernel, and the plateaus of a step edge - the
kernel filters, the unit vector modes and the widening), `erhe_graphics_gpu_tests`
`Block_compressor_test.reduction_*` (GPU).

## Dependencies
- **erhe libraries (interface target, public):** `erhe::circular_ring_buffer`, `erhe::dataformat`, `erhe::frame_pacing`, `erhe::item`, `erhe::math`
- **erhe libraries (backend target):** `erhe::window` (public; the surface and swapchain backends), `erhe::gl` (private, OpenGL backend only)
- **erhe libraries (both targets, private):** `erhe::defer`, `erhe::file`, `erhe::hash`, `erhe::log`, `erhe::profile`, `erhe::time`, `erhe::utility`, `erhe::verify`
- **erhe libraries (interface target, private):** `erhe::version` and `erhe::window` (the present calibration cache)
- **External:** avir (header-only, MIT; `lancir.h`, the Lanczos resampler of "Image reduction", included by `image_encoder.cpp` alone), glm, fmt, mango (`mango-core`, fetched with CPM from the fork `tksuoran/mango`, branch `erhe`: upstream plus the fixes not merged upstream yet; static, no optional libraries or image formats, no vendored ASTC; the Vulkan codec target `mango-vulkan-codec` is built on the Vulkan API, and the backend target links `mango-image`, the kernels of "Compute block encoder", on Metal and Metal 4), concurrentqueue, nlohmann_json (private) and glslang (with `ERHE_SPIRV`) on the interface target; SPIRV-Tools (private, with `ERHE_SPIRV`; the optimizer) on the backend target; volk and VMA (Vulkan), metal-cpp and SPIRV-Cross (Metal) on the backend target, selected at CMake time

## Notes
- All major types use the pimpl pattern (`*_impl` classes) to isolate backend-specific code. Backend implementations live in `gl/` (OpenGL), `vulkan/` (Vulkan), `metal/` (Metal), `metal4/` (Metal 4, `doc/erhe/metal4_backend.md`), and `null/` (compile-only, "Interface and backend targets").
- `ERHE_WINDOW_LIBRARY=none` is a separate axis from the graphics API: the Vulkan and Metal backends both run surfaceless, rendering into an emulated swapchain of offscreen images (`vulkan/vulkan_emulated_swapchain.*`, the ring inside `metal/metal_swapchain.*`) that `Device::capture_last_frame` reads back synchronously.
- The OpenGL backend requires OpenGL 4.5 with direct state access (DSA) as a hard minimum; device creation fails on older contexts, and there are no non-DSA or GL 4.1 fallback paths.
- `Shader_resource` is used to programmatically build GLSL interface declarations from C++, keeping shader sources and C++ code in sync without reflection. For sampler declarations it is an implementation detail of `Bind_group_layout`.
- `Reloadable_shader_stages` combines `Shader_stages_create_info` with a live `Shader_stages` for hot-reload via `Shader_monitor`.
- Enums in `enums.hpp` mirror Vulkan concepts (Buffer_target, Texture_type, Memory_usage, Texture_heap_path, Resolve_mode, etc.) to keep the API backend-neutral.
- The `Graphics_config` type is generated (see `generated/graphics_config.hpp`).
- See `doc/erhe/vulkan_backend.md` and `doc/erhe/metal_backend.md` for backend-specific design notes.

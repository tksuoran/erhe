# Vulkan Graphics Backend

Stability: stable

> This Vulkan backend was substantially created by Claude (Anthropic),
> with architectural guidance and review from Timo Suoranta.

## Overview

The Vulkan backend implements the `erhe::graphics` abstraction layer on top of
Vulkan 1.3. It is feature-complete: the `editor`, `example`, `hello_swap` and
`hextiles` executables run on it, and it is the backend used for the
OpenXR / Quest path. It targets desktop drivers (AMD, NVIDIA, Intel), MoltenVK
and KosmicKrisp on macOS, and Android / Quest mobile drivers. It runs cleanly
under `VK_LAYER_KHRONOS_validation` with core, synchronization, and
best-practices checks enabled.

All Vulkan-specific code lives in `src/erhe/graphics/erhe_graphics/vulkan/` and
is hidden behind the shared pimpl-based public API (`device.hpp`, `buffer.hpp`,
`texture.hpp`, `render_command_encoder.hpp`, ...). No public header is
Vulkan-specific; the backend is selected at configure time.

This document describes the current design. For the API surface shared across
all backends, see `doc/erhe/graphics.md`; for the Metal backend see
`doc/erhe/metal_backend.md`.

### Build configuration

Select the Vulkan backend via the configure script:

```bat
scripts\configure_vs2026_vulkan.bat
```

CMake option `ERHE_GRAPHICS_API=vulkan` defines `ERHE_GRAPHICS_API_VULKAN` and
forces `ERHE_SPIRV=ON` (the backend always needs glslang for GLSL-to-SPIR-V).
Vulkan entry points are loaded through `volk`; device memory is managed by VMA
(Vulkan Memory Allocator); the portability-subset structs are made visible by
the `VK_ENABLE_BETA_EXTENSIONS` private compile definition on the
`erhe_graphics` target.

## File structure

| File | Purpose |
|------|---------|
| `vulkan_device.cpp/.hpp` | `Device_impl`: queues, frame lifecycle, per-thread command pools, pipeline + compatible-render-pass caches, GPU timer pool, deferred-destruction completion handlers, descriptor/pipeline infrastructure |
| `vulkan_device_init.cpp` | Instance + device creation, layer/extension selection, feature query + enable, VMA setup, `Device_info` population, descriptor-set-layout and pipeline-cache creation |
| `vulkan_device_debug.cpp` | Debug report / debug utils messenger callbacks, `set_debug_label()` |
| `vulkan_device_sync_pool.cpp/.hpp` | `Device_sync_pool`: cross-session pool of reusable `VkFence` / `VkSemaphore` handles |
| `vulkan_command_buffer.cpp/.hpp` | `Command_buffer_impl`: `VkCommandBuffer` wrapper, begin/end, swapchain engage, wait/signal registration, upload / clear / barrier recording |
| `vulkan_command_encoder.cpp/.hpp` | Encoder base: `set_buffer()` |
| `vulkan_render_command_encoder.cpp/.hpp` | Graphics pipeline-state hashing + creation, draw calls, viewport/scissor, `set_buffer` / `set_sampled_image`, multi-draw-indirect |
| `vulkan_compute_command_encoder.cpp/.hpp` | Compute pipeline + `vkCmdDispatch` |
| `vulkan_blit_command_encoder.cpp/.hpp` | Buffer/texture copies, `vkCmdBlitImage`, mipmap generation, `vkCmdFillBuffer` |
| `vulkan_render_pass.cpp/.hpp` | `vkCreateRenderPass2` for swapchain + off-screen passes, MSAA color/depth/stencil resolve, framebuffer, inter-pass and post-pass barriers |
| `vulkan_render_pipeline.cpp/.hpp` | Up-front graphics `VkPipeline` (`Render_pipeline`) |
| `vulkan_compute_pipeline.cpp/.hpp` | Up-front compute `VkPipeline` (`Compute_pipeline`) |
| `vulkan_shader_stages.cpp/.hpp` | `VkShaderModule` creation, prototype build-state machine |
| `vulkan_shader_stages_prototype.cpp` | GLSL-to-SPIR-V via glslang, on-disk SPIR-V cache |
| `vulkan_bind_group_layout.cpp/.hpp` | Per-program `VkDescriptorSetLayout` + `VkPipelineLayout`, sampler metadata, synthesized default uniform block |
| `vulkan_texture.cpp/.hpp` | VMA-backed `VkImage`, cached `VkImageView`s, layout tracking, texture views |
| `vulkan_texture_heap.cpp/.hpp` | Material textures in one array at set 1, with or without descriptor indexing |
| `vulkan_buffer.cpp/.hpp` | VMA-backed `VkBuffer`, persistent mapping |
| `vulkan_sampler.cpp/.hpp` | `VkSampler` |
| `vulkan_surface.cpp/.hpp` | `VkSurfaceKHR`, surface-format / present-mode scoring, swapchain create-info |
| `vulkan_swapchain.cpp/.hpp` | `VkSwapchainKHR`, per-frame acquire/present semaphores, app-managed depth image, present history, recreation, armed screenshot capture (`request_capture` / `record_capture` / `read_back_capture`) |
| `vulkan_emulated_swapchain.cpp/.hpp` | Surfaceless offscreen "swapchain" for headless runs (`Window_mode::headless`), backs the headless path of `Device::capture_last_frame()` |
| `vulkan_vertex_input_state.cpp/.hpp` | Vertex attribute / binding descriptions |
| `vulkan_gpu_timer.cpp/.hpp` | Timestamp queries against the device query pool |
| `vulkan_scoped_debug_group.cpp/.hpp` | Debug labels and scoped debug groups via `VK_EXT_debug_utils` |
| `vulkan_helpers.cpp/.hpp` | Enum/format conversions, stage/access mapping, canonical subpass dependencies, layout helpers |
| `vma_usage.cpp` | VMA implementation translation unit |
| `vulkan_metal_layer_mac.hpp/.mm` | `CAMetalLayer` bridge for MoltenVK on macOS |

## Device initialization

`Device_impl` is constructed from a `Surface_create_info`, a `Graphics_config`,
and an optional `Vulkan_external_creators` (the OpenXR hook, see
[OpenXR and multiview](#openxr-and-multiview)). Initialization
(`vulkan_device_init.cpp`) proceeds:

1. The version settings are read ("Version and requirements" below), then
   `volkInitialize()` and instance layer + extension enumeration.
2. `vkCreateInstance` with the maximum setting as `apiVersion`. The validation
   layer is enabled only when `Graphics_config::vulkan.vulkan_validation_layers`
   is set and RenderDoc capture is not active.
3. Physical-device selection (`choose_physical_device`), scored by type and
   queue-family suitability; the version in use follows from the device.
4. Property + feature queries via `vkGetPhysicalDeviceProperties2` /
   `vkGetPhysicalDeviceFeatures2` (driver properties, depth/stencil resolve
   properties, multiview properties, portability subset, descriptor indexing
   properties, maintenance3 properties, 16-bit storage, float16/int8, timeline semaphore, Vulkan 1.1 / 1.3 features),
   then the requirement check, which can refuse the device.
5. `vkCreateDevice` with a single graphics queue (plus a present queue when a
   surface exists).
6. VMA allocator creation (`vmaImportVulkanFunctionsFromVolk`).
7. Per-(frame-in-flight, thread-slot) command pools, the frame-end timeline
   semaphore, the `Device_sync_pool`, the pipeline cache (seeded from its
   file, "Pipeline cache persistence" below), descriptor set layouts, and
   the GPU timer query pool.

### Version and requirements

The version in use (`Device_info::vulkan_api_version`) is the lower of two:
the setting `vulkan.max_api_version` (`1.1`, `1.2` or `1.3`, the default) and
the device's version. The setting is new in version 3 of the
`vulkan` section, so a file that has it also has `"_version": 3` there. The log has them and the loader's version:
"Vulkan version in use = 1.3 (maximum setting 1.3, device 1.4, loader 1.4)".

The loader's version does not lower it. `VkApplicationInfo::apiVersion` is the
highest version that the program is designed to use, which is the setting. From
version 1.1 on, a loader accepts every value there, and lets a device be used with
a version above its own; its version bounds the commands of the instance alone,
and the backend calls none that is newer than 1.1. So a device of Vulkan 1.3
behind the 1.1 loader of an old Android is used as 1.3. A loader of version 1.0
can refuse the instance (`VK_ERROR_INCOMPATIBLE_DRIVER`) and has no feature
queries, so it is refused before `vkCreateInstance`, with the reason
(`check_vulkan_loader()`).

The version in use decides:

- **The structs that are chained.** Vulkan 1.3 has its feature struct, 1.2 the
  one of 1.1 and descriptor indexing. On 1.1 the 16-bit storage, multiview and
  draw parameter features have a struct each, and what 1.2 made core comes from
  extensions that are enabled when the device has them:
  `VK_KHR_timeline_semaphore`, `VK_KHR_create_renderpass2`,
  `VK_KHR_depth_stencil_resolve`, `VK_KHR_driver_properties`,
  `VK_KHR_shader_float_controls`, `VK_KHR_shader_float16_int8` and
  `VK_EXT_host_query_reset`. The core names of their commands are then set to
  the extension's (`use_extension_commands_as_core()`), so the backend calls
  `vkCreateRenderPass2` and `vkWaitSemaphores` on every version.
- **The optional features.** `synchronization2` is used from Vulkan 1.3 on
  ([Without synchronization2](#without-synchronization2) otherwise), and
  descriptor indexing and ray queries from 1.2 on. A device of a lower version
  that has them as an extension is treated as one without them, so each version
  has one path.
- **The SPIR-V target** ("Shaders" below).

Two environment variables make a new driver behave like an old one:

| Variable | Value |
|---|---|
| `ERHE_VULKAN_MAX_API_VERSION` | replaces the setting `vulkan.max_api_version` |
| `ERHE_VULKAN_DISABLE` | a comma separated list of features that then read as missing: `synchronization2`, `descriptorIndexing`, `pushDescriptor`, `shaderClipDistance`, `multiDrawIndirect`, `vertexPipelineStoresAndAtomics`, `hostQueryReset`, `calibratedTimestamps`; the name of the extension works too where it is one (`VK_KHR_synchronization2`). `floor` is all of them |

A value that neither variable has is an error that ends the start: a typing
mistake would otherwise test the normal path.

`vulkan_device_requirements.cpp` holds the choice of the version, the names and
the table of requirements, without a device, so `erhe_graphics_tests` covers
them. `check_vulkan_requirements()` returns every missing requirement. No feature
of `ERHE_VULKAN_DISABLE` is one, so `floor` starts every program. When there is one, `Device_impl::refuse()`
logs the list, destroys what the constructor made (surface, debug messenger,
instance) and throws `Device_refused` (`doc/erhe/graphics.md` "Device refusal").
A missing driver, a failed `vkCreateInstance` or `vkCreateDevice` and a surface
without a present queue take the same way.

[doc/reference/tb328xu_vulkan.md](../reference/tb328xu_vulkan.md) has the report
and the profile of a Vulkan 1.1 tablet.

### Required features

A device without one of these is refused. A fallback for a feature removes its
row here and in `c_requirements` (`vulkan_device_requirements.cpp`).

| Feature | Where it is used |
|---------|------------------|
| Vulkan 1.1 | The feature and property queries (`vkGetPhysicalDeviceFeatures2`) |
| `timelineSemaphore` | Frame-end timeline semaphore + `vkWaitSemaphores` frame pacing |
| `VK_KHR_create_renderpass2` (core in 1.2) | Every render pass |
| `shaderSampledImageArrayDynamicIndexing` | The texture heap is indexed by a record field |

### Optional features the backend uses

Enabled only when the physical device advertises them; each is exercised by a
concrete `erhe_graphics` code path.

| Feature | Where it is used |
|---------|------------------|
| `multiDrawIndirect` + `shaderDrawParameters` | Selects native `vkCmdDrawIndexedIndirect` (drawcount > 1, `gl_DrawID`) vs. the per-draw push-constant emulation; emulation is forced on MoltenVK |
| `runtimeDescriptorArray`, `descriptorBindingPartiallyBound`, `descriptorBindingVariableDescriptorCount`, `descriptorBindingSampledImageUpdateAfterBind` | All four together select the descriptor indexing path of the texture heap; without one of them it is a sampler array ([Texture heap](#texture-heap-bindless)) |
| `synchronization2` (Vulkan 1.3) | Barriers and submits are recorded as they are described; without it they are lowered ([Without synchronization2](#without-synchronization2)) |
| `VK_KHR_push_descriptor` | The encoders push each binding of set 0; without it they make descriptor sets ([Without push descriptors](#without-push-descriptors)) |
| `shaderClipDistance` | `ERHE_HAS_CLIP_DISTANCE` and `Device_info::use_clip_distance`: the ImGui vertex shader clips; without it the ImGui renderer sets scissors ([imgui.md](imgui.md) "Clipping") |
| `samplerAnisotropy` | `VkSampler` `anisotropyEnable` when `Sampler_create_info::max_anisotropy > 1` (`vulkan_sampler.cpp`) |
| `depthClamp` | Pipeline `depthClampEnable` from `Rasterization_state::depth_clamp_enable` |
| `multiview` (Vulkan 1.1) | Non-zero `viewMask` on off-screen render passes and matching pipelines (see [OpenXR and multiview](#openxr-and-multiview)) |

### Features enabled but not used by the backend

Device init also enables, when advertised, features that no `erhe_graphics` code
path depends on. They are listed here so the device-init code is not mistaken for
evidence of use:

- `geometryShader`, `sampleRateShading`, `shaderCullDistance`, `shaderInt64`,
  `shaderDemoteToHelperInvocation`, and `shaderStorageImageMultisample` are
  copied from the device's advertised feature set so that SPIR-V modules which
  declare the matching capability pass `vkCreateShaderModule`
  (`VUID-VkShaderModuleCreateInfo-pCode-08740`). The shaders that declare those
  capabilities are authored in the applications -- or, for
  `shaderStorageImageMultisample`, in the OpenXR runtime's injected compositor
  shaders (per the in-tree comment) -- not in `erhe_graphics`.
- `shaderFloat16` / `shaderInt8` and the 16-bit-storage features are enabled when
  present and surfaced through `Device_info`; the library itself does not branch
  on them.
- `dynamicRendering` (Vulkan 1.3) is enabled when present but unused: the backend
  renders exclusively through `VkRenderPass` / `vkCmdBeginRenderPass2` and never
  calls `vkCmdBeginRendering`.

The Vulkan 1.1 features struct (new in Vulkan 1.2) subsumes the granular 16-bit-storage and multiview
structs, so from 1.2 on only that struct is chained at device creation (per
`VUID-VkDeviceCreateInfo-pNext-02829`).

Note: device init currently enables most features by copying the value the
device reported (`set_*.feature = query_*.feature`) instead of requesting only
the minimal set the engine requires -- the `VkPhysicalDeviceDescriptorIndexingFeatures`
block, for example, copies all of its fields when the backend depends on just
four. This is convenient but not ideal: it enables features the backend does not
use (above), widens the apparent dependency surface, and can let a shader that
accidentally relies on a capability run on hardware where it happens to be
available while failing `vkCreateShaderModule` elsewhere. The intended direction
is to enable only strictly-required features and fail explicitly when one is
missing. See `doc/plans/vulkan_backend.md`, "Enable only the device features the backend uses".

`vertexPipelineStoresAndAtomics` is enabled when present, and nothing needs it:
vertex shaders declare only `readonly` storage blocks
([graphics.md](graphics.md) "Storage blocks in vertex shaders").

### Device_info

`Device_info` is populated from `VkPhysicalDeviceLimits`. `uint32_t` limits are
capped at `INT_MAX` before being stored in signed fields (drivers report
`UINT32_MAX` for "unlimited"). Notable settings:

- `texture_heap_path`: `vulkan_descriptor_indexing` or `vulkan_sampler_array`
  ([Texture heap](#texture-heap-bindless))
- `use_binary_shaders = true`, `glsl_version = 460`
- `use_clear_texture`, `use_texture_view`, `use_persistent_buffers` all true
- Coordinate conventions: depth range `zero_to_one`, framebuffer origin
  `top_left`, no clip-space Y flip, texture origin `top_left`
- Depth/stencil resolve modes from
  `VkPhysicalDeviceDepthStencilResolveProperties` (defaulting to
  `SAMPLE_ZERO` when a driver reports none)

### Portability subset (MoltenVK)

When `VK_KHR_portability_subset` is advertised, its feature and property structs
are queried and stored, and `vkCreateDevice` enables every portability feature
the device reports (a portability-subset device treats a feature it was not
created with as unsupported). Only MoltenVK advertises the extension;
KosmicKrisp does not. `Device_info::use_constant_alpha_color_blend_factors`
mirrors `constantAlphaColorBlendFactors`. When it is not advertised the device is treated as fully
featured: every portability feature flag is forced to `VK_TRUE` and properties
are set to non-constraining defaults (e.g. `minVertexInputBindingStrideAlignment = 1`),
so call sites can read these structs unconditionally. MoltenVK also forces the
multi-draw-indirect emulation path because MSL has no `gl_DrawID` equivalent.

## Frame lifecycle and command buffers

The device frame is bracketed by `Device::wait_frame()` (or its two halves,
`wait_for_frame_start()` and `acquire_frame_slot(frame_id)`,
`doc/erhe/graphics.md` "Frame lifecycle") and `Device::end_frame(frame_id)`.
Between them, callers obtain `Command_buffer` instances, record into them,
and submit through `Device::submit_command_buffers()`. There is no
`Device::present()`: present is implicit in submit.

`Device_impl` keeps two frame ids: `m_render_frame_id`, the oldest open
frame (the next one `end_frame` ends; when no frame is open, the next one to
be acquired), advanced only by `update_frame_completion`, and
`m_prepare_frame_id`, the newest frame `acquire_frame_slot` acquired. While
frames are open, `m_render_frame_id <= m_prepare_frame_id <
m_render_frame_id + 2`. Each frame-in-flight slot has its own
`Device_frame_slot` {state, frame id}; `set_state(frame_id, state, site)` is
the single transition point. `get_frame_index()` is role-keyed (the render
role gets `m_render_frame_id`, every other caller the prepare frame, or the
next frame while none is open). The swapchains do not use it: they index
their per-slot state by the frame id of the command buffer that drives them
(`Device_impl::get_frame_slot_index(frame_id)`).

- **`wait_for_frame_start()`** -- refreshes the GPU clock calibration and the
  host time domain offsets (every 120 frames) and harvests completed GPU frame
  brackets into the frame time records. It reads no frame id or slot state,
  so it may run while another thread ends the previous frame; the calibration
  state it writes is shared with the present-timing conversions under a mutex.
- **`acquire_frame_slot(frame_id)`** -- verifies the order rule (`frame_id`
  is `m_prepare_frame_id + 1`, at most two frames open, the slot is idle),
  host-resets the frame's bracket query pair (keyed on `frame_id`) and paces
  the slot's per-(frame-in-flight, thread-slot) command pools against the
  device timeline semaphore. For a frame that re-enters a slot it waits
  until the timeline reports `frame_id - frames_in_flight`, then resets
  every per-thread pool for that slot (freeing the `Command_buffer`s that
  were allocated from it and recycling their implicit fence + semaphore back
  into `Device_sync_pool`) and the slot's frame-end pool. GPU timer results
  for the slot's previous use are read here, the slot's GPU timer slice
  is marked for reset and the slot's descriptor pools (no push descriptors)
  are reset.
- **`get_command_buffer(thread_slot)`** -- takes the slot of the calling
  role's frame, verifies (`ERHE_FATAL` otherwise) that the slot is waited or
  recording and held by that frame, allocates a primary `VkCommandBuffer`
  from the slot's pool, wraps it in a `Command_buffer` owned by the pool,
  stamps the frame id into it (`Command_buffer_impl::get_frame_id()`), and
  binds an implicit fence + binary semaphore from the sync pool. The caller
  must `begin()` it before recording. `begin()` resets the GPU timer slice
  and records the frame bracket begin of the cb's frame; GPU timer queries
  and the `pre_submit_wait` fence-wait record also use the cb's frame.
- **`Command_buffer::wait_for_swapchain` / `begin_swapchain`** -- wait for the
  next swapchain image, acquire it, and bind the per-slot acquire/present
  semaphores to this command buffer. Both pass the command buffer's frame id
  to the swapchain.
- **`submit_command_buffers(span)`** -- verifies every cb belongs to the same
  frame and keys the frame time record and the present target / holdback
  on it; performs any CPU-side
  `vkWaitForFences` for registered `wait_for_cpu_completion_of`
  dependencies, splices all wait/signal semaphores into one
  `VkSubmitInfo2`, appends the device-owned frame-end command buffer (the
  frame bracket end timestamp) when a command buffer engaged a swapchain,
  brackets the frame's GPU idle gap (a gap-begin timestamp command buffer
  appended to the frame's first non-presenting submit, a gap-end one
  prepended to its presenting submit; `doc/frame_pacing/inputs.md`
  section 3.3),
  runs `vkQueueSubmit2`, then drives `vkQueuePresentKHR` for every swapchain
  a command buffer engaged via `begin_swapchain`. The bracket end rides on
  the presenting submit because the present-request holdback and
  `vkQueuePresentKHR` that follow block the thread before `end_frame` runs;
  a bracket end queued after them would read that wait back as GPU time and
  the frame pacer would raise its cadence to fit its own holdback.
- **`end_frame(frame_id)`** -- verifies `frame_id == m_render_frame_id` and
  that its slot is open, then signals the device timeline semaphore at
  `frame_id` via a `vkQueueSubmit2` that carries only the device-owned
  frame-end command buffer (the frame bracket end timestamp, when the
  bracket is running and no presenting submit of the frame carried it: hidden
  ticks, OpenXR frames; no command buffer otherwise), advances
  `m_render_frame_id` and returns the slot to idle. It submits no caller
  command buffer and does not present. `end_frame()` ends
  `m_render_frame_id`.

Where no command buffer is at hand (texture and buffer deferred
destruction, completion handlers, ring buffer ranges), the code uses the
role-keyed `get_frame_index()`. The state the main role and the render role
share while two frames are open is listed in `doc/erhe/graphics.md`
"Thread safety".

The backend keeps `s_number_of_frames_in_flight = 2` frames in flight across
`s_number_of_thread_slots = 8` thread slots. Command pools are created with
`VK_COMMAND_POOL_CREATE_TRANSIENT_BIT` and reset wholesale (never per buffer).
`Command_buffer_impl` synchronization is recorded as
`signal_gpu_completion_to` / `wait_for_gpu_completion_signal` /
`signal_cpu_completion` / `wait_for_cpu_completion_of` and collected into a
`Vulkan_submit_info` at submit time.

## Descriptor and binding model

The authoritative descriptor layout for each shader program is its
`Bind_group_layout`. `Bind_group_layout_impl` (`vulkan_bind_group_layout.cpp`)
builds, from the program's `Bind_group_layout_create_info`:

- a `VkDescriptorSetLayout` for set 0 (uniform buffers, storage buffers, and
  dedicated combined image samplers);
- a `VkPipelineLayout` with set 0 = the layout above and set 1 = the device's
  texture-heap layout (`Device_impl::get_texture_set_layout()`);
- a `sampler_binding_offset` computed from the highest buffer binding so the
  sampler binding namespace does not collide with buffers;
- a synthesized private `Shader_resource` "default uniform block" that mirrors
  the combined-image-sampler bindings into GLSL `uniform sampler...` declarations
  (consumed by the shader-source emitter).

GLSL `layout(binding = N)` maps to set 0, binding N.

Two ways a shader reads a texture, chosen per `combined_image_sampler` binding:

- **Dedicated sampler** (`is_texture_heap = false`). Bound per draw via
  `Render_command_encoder::set_sampled_image(binding_point, texture, sampler)`,
  which issues `vkCmdPushDescriptorSetKHR` (or see
  [Without push descriptors](#without-push-descriptors)). The binding's `Sampler_aspect` (color / depth / stencil)
  selects the image-view aspect, satisfying
  `VUID-VkDescriptorImageInfo-imageView-01976`. Used for shadow maps
  (`s_shadow_compare`), post-processing chains (`s_input`, `s_downsample`,
  `s_upsample`), the text-renderer font, etc.
- **Texture-heap sampler** (`is_texture_heap = true`). Backed by a
  `Texture_heap`; the shader indexes `erhe_texture_heap[index]` with a handle
  stored in the material UBO. Used for material texture arrays.

Buffers are bound via `set_buffer(target, buffer, offset, length, index)`, also
through push descriptors. `draw_indirect` buffers are
stored for the later indirect draw.

Immutable comparison samplers: a binding may be marked immutable, in which case
its sampler is baked into the descriptor set layout via `pImmutableSamplers`.
Encoders then write `VK_NULL_HANDLE` for the descriptor's sampler field, which
MoltenVK requires for comparison samplers
(`VUID-VkDescriptorImageInfo-mutableComparisonSamplers-04450`).

### Without push descriptors

A device without `VK_KHR_push_descriptor` (or with
`ERHE_VULKAN_DISABLE=pushDescriptor`) binds set 0 with descriptor sets. The encoders
have the same interface and every kind of binding works: uniform and storage buffers,
dedicated samplers (also immutable ones), storage images and acceleration structures.

- **Collecting.** `Vulkan_descriptor_bindings` (`vulkan_descriptor_bindings.cpp`) keeps
  what the encoders bind, one for graphics and one for compute in each
  `Command_buffer_impl`. It is state of the command buffer and not of the encoder, as
  pushed descriptors are.
- **One set per draw state.** `prepare()` runs before every draw and dispatch. When a
  binding changed since the last set it allocates a set of the encoder's
  `Bind_group_layout`, writes every bound resource and binds it. The same resource bound
  again is no change. A set is never written after it was bound, and a set is used only by
  the command buffer that made it.
- **What survives.** The bindings survive a pipeline change. With another set 0 layout they
  are kept until something is bound for that layout, and they do not count for it. A
  layout is set before anything is bound for it, on both paths.
- **A missing binding.** A draw or dispatch whose program uses a binding that nothing is
  bound to is skipped, with an error in the log and a device message that name the layout
  and the binding. A resource of a type that the layout does not have at that binding is
  not bound, with an error. A program may leave the bindings unset that it only declares:
  passes that share a large layout do. `get_used_set_0_bindings()`
  (`vulkan_descriptor_usage.cpp`) reads from the SPIR-V which ones it uses, when the
  modules are made. With push descriptors only the validation layer reports this.
- **Life.** `Vulkan_descriptor_set_allocator` has a list of pools for each frame in flight,
  256 sets each, and adds one when the last is full. `acquire_frame_slot` resets the pools
  of its slot after the timeline wait, so a set lives as long as the command buffers of its
  frame, and the resources in it do too: they are destroyed when the frame that destroyed
  them completes. A steady state creates nothing. A mutex guards the pools, since worker
  threads record command buffers of one frame.
- **No dynamic offsets.** A new offset into a ring buffer is a new set. A frame of hextiles
  makes 18 sets, and 30 with the most windows open: one for each draw. Dynamic descriptors
  would leave about 10, since the length of the ImGui draw parameters, and with it the
  descriptor, differs in each draw list. Vulkan guarantees 8 dynamic uniform buffers and 4
  dynamic storage buffers in a pipeline layout (Mali-G52 has 32 of each), fewer than the
  storage buffers of the scene renderer's layouts, so they would need this path besides.

### Texture heap (bindless)

`Texture_heap_impl` (`vulkan_texture_heap.cpp`) is an array of combined image
samplers at set 1, whose layout the device creates (`create_texture_heap_set_layout()`).
`choose_texture_heap_path()` selects one of two paths, and the log names it with its
size and the limits that the size comes from. Shaders index `erhe_texture_heap[]` on
both, under the define `ERHE_TEXTURE_HEAP_VULKAN`.
`allocate(texture, sampler)` writes the descriptor and returns its array index
as an opaque handle, or `invalid_texture_handle` when the heap is full, which it logs
once; `bind()` binds the set against the pipeline layout of the encoder.
Each `reset_heap()` takes a set that no frame in flight uses. The heap is color-only:
depth/stencil samplers go through the dedicated `set_sampled_image` path. The
descriptor pools are destroyed via deferred completion handlers.

#### Descriptor indexing

The path of every device that has the four descriptor indexing features. The
device creates `m_texture_set_layout` as a single binding of
`get_texture_heap_size()` combined image samplers with `PARTIALLY_BOUND |
UPDATE_AFTER_BIND | VARIABLE_DESCRIPTOR_COUNT`: `max_texture_heap_size`
(`texture_heap.hpp`: 4096, 1024 on Android) bounded by `maxPerSetDescriptors`
(MoltenVK: 1212), published as `Device_info::texture_heap_size` and logged at
device init with the limits it was derived from. The update-after-bind
sampler and resource limits are not a bound (spec minimum 500000). Each heap
caps its `max_textures` to that size and allocates its sets with a variable
count of it, raised to the device's
`get_texture_heap_variable_count_minimum()`: at device init a probe allocates
one set with variable count 1, and a driver that refuses it (Adreno on Quest 3
returns `VK_ERROR_OUT_OF_POOL_MEMORY` for every variable count below half the
layout width, whatever the pool holds) gets every heap set allocated at the
full layout width. Pools hold `s_sets_per_pool` sets of that variable count.

#### Sampler array

The path without descriptor indexing, `Texture_heap_path::vulkan_sampler_array`;
`ERHE_VULKAN_DISABLE=descriptorIndexing` forces it.

- **Size.** The array and the dedicated samplers of a pipeline layout share the
  device's sampler limits. `choose_sampler_array_budget()` takes the lowest of
  `maxPerStageDescriptorSamplers`, `maxPerStageDescriptorSampledImages`, half of
  `maxPerStageResources` and the two limits for all sets of a pipeline layout,
  leaves 16 of it (at most half) to dedicated samplers, and bounds the rest by
  `max_texture_heap_size` and `maxPerSetDescriptors`. A limit of 128 gives 112 slots.
- **Too small.** A `Bind_group_layout` with the heap whose dedicated samplers do not
  fit, and a `Texture_heap` that asks for more slots than there are, throw
  `std::runtime_error` and report the numbers as a device message. The default
  `max_textures` asks for what there is.
- **Every descriptor is written.** The layout has no binding flags, so each set is as
  wide as the array and has the fallback texture in every slot that no texture took.
- **A bound set is not written.** `allocate()` after `bind()` moves the heap to another
  set with the same slots, and the next draw needs a `bind()`. The ImGui renderer does
  this for each draw list that brings a new texture.
- **The index is dynamically uniform**: the same for every fragment of a draw. The device
  enables `shaderSampledImageArrayDynamicIndexing` and nothing more. Each draw of an
  indirect draw is a draw of its own here, so an index that comes from a uniform block or
  from the draw's record (`ERHE_PRIMITIVE_INDEX`, one instance per draw) is right: hextiles,
  `Text_renderer`, ImGui and the raster passes of the scene renderer. An index that comes
  from a ray or a march hit differs inside a draw or dispatch and is not covered:
  `ray_trace.comp`, `ddgi_trace.comp`, `ddgi_reference.comp`, `rc_trace.comp` and
  `rc_visibility.comp` (through `erhe_ray_hit.glsl`, all of them with ray queries) and
  `standard.frag` with `ERHE_VARIANT_SDF_RAYMARCH`.

## Pipelines

There are two ways to obtain a graphics `VkPipeline`:

- **Up-front** (`Render_pipeline`, `vulkan_render_pipeline.cpp`). Created from a
  `Render_pipeline_create_info` that carries the render-pass format fields
  (color formats, depth/stencil format, sample count, bind group layout). Bound
  with `Render_command_encoder::set_render_pipeline()`. `Base_render_pipeline`
  defers creation to first use and caches variants keyed by
  `(shader_stages, vertex_input, vertex_format, render-pass format)`.
- **Draw-time** (`set_render_pipeline_state()` in
  `vulkan_render_command_encoder.cpp`). Builds a `VkGraphicsPipelineCreateInfo`
  from the `Render_pipeline_state`, hashes it (the hash includes
  `stencil_front` / `stencil_back` so stencil-only differences do not alias),
  and looks it up in the device pipeline map before creating against the
  `VkPipelineCache`.

Pipelines need a render pass for format compatibility, not the actual in-use
pass. `Device_impl::get_or_create_compatible_render_pass()` creates lightweight
`VkRenderPass` objects keyed by a format tuple (and view mask) for this purpose;
they are cached and destroyed with the device. The in-use render pass and the
compatibility render pass produce identical subpass dependency arrays (see
[Render passes](#render-passes)).

Pipeline notes:
- `primitiveRestartEnable` is forced false for list topologies (erhe presets set
  it true, which is fine for OpenGL but invalid for non-strip/fan topologies on
  Vulkan, `VUID-...-topology-06252`).
- `rasterizationSamples` is taken from the active render pass sample count.
- Color blend `attachmentCount` is taken from the render pass color attachment
  count (shadow passes have zero color attachments).

Compute pipelines (`Compute_pipeline`, `vulkan_compute_pipeline.cpp`, and
`set_compute_pipeline_state()`) are created from the compute shader module and
the bind group layout's pipeline layout, then bound with `vkCmdBindPipeline`.

Multi-draw-indirect: native `vkCmdDrawIndexedIndirect` with `drawcount > 1` and
the `gl_DrawID` built-in when `multiDrawIndirect` + `shaderDrawParameters` are
both available (and not MoltenVK); otherwise a per-draw loop that pushes the
draw ID through a push constant.

## Render passes

`Render_pass_impl` (`vulkan_render_pass.cpp`) always uses `vkCreateRenderPass2`.
A pass is either a swapchain pass (`m_swapchain != nullptr`) or an off-screen
pass.

**Attachments.** `Load_action` maps to `VkAttachmentLoadOp`, `Store_action` to
`VkAttachmentStoreOp`. The attachment descriptor's `layout_before` /
`layout_after` map to `initialLayout` / `finalLayout` (via
`to_vk_image_layout`); `usage_before` / `usage_after` drive the barriers
below. When the subresources of an off-screen attachment are still
`VK_IMAGE_LAYOUT_UNDEFINED` and the load action is not `Load`, the pass advertises `UNDEFINED` as the initial layout so it
drives its own discarding transition instead of a wasteful pre-transition. A
`Load` with `UNDEFINED` is never emitted (`VUID-VkAttachmentDescription2-format-06699`).

**Clear values.** `clearValueCount` is non-zero only when at least one
attachment has a `Clear` load action, avoiding the best-practices
"clear-values-not-needed" warning.

**MSAA.** Multisampled color and depth/stencil attachments coerce their
load/store ops to `DONT_CARE` (so samples can stay in tile / lazy memory on
tiler GPUs) unless the caller explicitly asked to preserve the samples
(`Store` / `Store_and_multisample_resolve`).

**Resolve.** Color resolve targets are emitted as resolve attachment references.
Depth/stencil resolve uses `VkSubpassDescriptionDepthStencilResolve` chained into
the subpass description, with `Resolve_mode` mapped to the Vulkan resolve-mode
bit. The resolve target's `finalLayout` carries the caller's intended
post-pass layout so the next pass can sample it without an explicit barrier.

**Subpass dependencies.** Both swapchain and off-screen passes use
`make_canonical_subpass_dependencies2()`, which depends only on whether color
and/or depth attachments are present. This guarantees the in-use pass and the
pipeline's compatibility render pass produce byte-identical dependency arrays
(the validation layer compares these element-by-element as part of render-pass
compatibility).

**Framebuffers.** Off-screen passes own a `VkFramebuffer` built from
single-mip-level image views of the attachment textures. Swapchain passes
lazily acquire the per-image framebuffer from `Swapchain_impl`
(`acquire_swapchain_framebuffer`), keyed by the render pass.

The render pass and framebuffer are destroyed via deferred completion handlers.

## Synchronization

The backend runs all rendering on a single graphics queue and does not stall the
CPU between passes (there is no per-pass `vkQueueWaitIdle`). Cross-submission
ordering on the single queue (Vulkan spec 7.1: a pipeline barrier in a later
submission creates a dependency against earlier commands in submission order)
combined with explicit barriers provides correctness:

- **Layout transitions** are driven by the `VkRenderPass` `initialLayout` /
  `finalLayout` on each attachment.
- **Inter-pass barrier** (`compute_inter_pass_barrier`, emitted as a
  `VkMemoryBarrier2` via `vkCmdPipelineBarrier2` before `vkCmdBeginRenderPass2`
  on off-screen passes). Its source stages/access come from each
  attachment's `usage_before`, mapped as `Command_buffer::texture_barrier`
  maps a `usage_before` (`image_usage_to_vk_barrier_scope`); its destination
  always includes `FRAGMENT_SHADER + SHADER_READ` (any pass may sample
  descriptor-bound textures not listed as attachments) plus color/depth
  stages for the attachments present.
- **Post-pass barrier** (`compute_post_render_pass_barrier`, emitted after
  `vkCmdEndRenderPass2`). Makes attachment writes visible to the stages of
  each attachment's `usage_after`, mapped as `texture_barrier` maps a
  `usage_after` (`COMPUTE_SHADER` for `sampled | compute_shader`, every shader
  stage for an unqualified `sampled`), which the subpass `0 -> EXTERNAL`
  dependency alone does not cover. Skipped for attachments whose
  `usage_after` carries the `user_synchronized` bit.
- **Upload barrier.** `Command_buffer::upload_to_buffer` follows each
  `vkCmdCopyBuffer` with a range-scoped `VkBufferMemoryBarrier2` whose
  destination stage/access is derived from the destination buffer's own
  `Buffer_usage` (`buffer_usage_to_vk_stage_access`), so an upload chains exactly
  to the stages the buffer is used by (vertex input, storage, indirect, uniform)
  rather than a conservative `ALL_COMMANDS`. The destination scope always adds
  `COPY` / `TRANSFER_WRITE`: every `VkBuffer` is created with
  `TRANSFER_DST`, whatever its `Buffer_usage` names, so the next copy into the
  buffer (a second edit of one vertex before a `Mesh_memory` flush, or the
  next frame's upload) is ordered after this one.

Ring-buffer host-coherent writes are made visible to the device by
`vkQueueSubmit`. Compute dispatches and immediate-command uploads use separate
synchronous submit+wait paths, so they are not covered by the inter-pass barrier.

### Without synchronization2

The backend describes every barrier and submit in the synchronization2 form
(`VkDependencyInfo`, `VkSubmitInfo2`) and calls `vkCmdPipelineBarrier2` and
`vkQueueSubmit2`. On a device without the feature (below Vulkan 1.3, or with
`ERHE_VULKAN_DISABLE=synchronization2`) the device constructor calls
`use_lowered_synchronization2()`, which points these two commands of volk at the
lowering in `vulkan_synchronization2_lowering.cpp`; that is the one place
that decides, and the startup log names the form in use ("Vulkan barriers and
submits: ..."). The other synchronization2 commands (events, timestamps) are not
used; they are null on such a device. The code that writes timestamps, the frame
capture, the calibrations and `mango-vulkan-codec` use the Vulkan 1.0 commands on
every device.

| synchronization2 | Lowered to |
|---|---|
| stages `COPY`, `RESOLVE`, `BLIT`, `CLEAR` | `TRANSFER` |
| stages `INDEX_INPUT`, `VERTEX_ATTRIBUTE_INPUT` | `VERTEX_INPUT` |
| stage `PRE_RASTERIZATION_SHADERS` | `VERTEX_SHADER`, and `GEOMETRY_SHADER` when that feature is on (the stage of a feature that is off is invalid; the device enables no tessellation or mesh shaders) |
| stage `NONE` | `TOP_OF_PIPE` as a source, `BOTTOM_OF_PIPE` as a destination and as the stage of a wait |
| access `SHADER_SAMPLED_READ`, `SHADER_STORAGE_READ` | `SHADER_READ` |
| access `SHADER_STORAGE_WRITE` | `SHADER_WRITE` |
| the stage of a semaphore signal | dropped: `vkQueueSubmit` signals after all stages |
| `VkSemaphoreSubmitInfo::value` | `VkTimelineSemaphoreSubmitInfo`, for every submit; the value of a binary semaphore is ignored |

Stages and accesses that both forms have keep their value. A bit with no other form
(video, micromaps, ...), the layouts `ATTACHMENT_OPTIMAL` and `READ_ONLY_OPTIMAL`, a
`pNext` chain and a device mask end the program: new code that needs one adds its
lowering.

`vkCmdPipelineBarrier` has one pair of stage masks for all of its barriers, so a
dependency becomes one command per different pair of (lowered) stage masks. The
barriers of a dependency are not ordered among each other, so separate commands
are correct in any order; they add only the order between two of them that share a
stage. One command with the union of the masks would also be correct, and it
would make every destination wait for every source: "color output before
fragment" beside "copy before vertex" becomes "color output before vertex". A tile
based GPU (Mali) runs the vertex work of a pass while the fragment work of the
pass before it is running, and such a barrier ends that overlap. The cost of
the split is one more command per further pair. Every dependency of the backend has
one pair, except a layout transition of a texture whose levels are in different
layouts.

What stays wider than synchronization2 on such a device is within one stage: a
copy also waits for a clear, and an index fetch for a vertex fetch. The lowering
never joins vertex and fragment work that the caller kept apart.

The lowering uses fixed arrays: a list with more than 16 barriers of a kind becomes
more commands, and a submit has at most 64 command buffers and 16 waits and 16
signals.

### Render pass order checks

`Scoped_render_pass` (and `Render_pass::start_render_pass` / `end_render_pass`)
accept optional `render_pass_before` / `render_pass_after` arguments. In the
current implementation these are used only for a debug-build consistency check:
`end_render_pass` warns when a shared attachment texture's `usage_after` here
does not match `usage_before` in the declared successor. The runtime barrier is
the same regardless; the arguments leave room for deriving narrower
per-attachment barriers later.

`start_render_pass` asserts that no other render pass is currently active,
catching nested-pass wiring bugs early.

### Image layout tracking

Layouts are tracked per subresource. `Image_layout_state`
(`vulkan_texture.hpp`) holds the current `VkImageLayout` of every (level,
layer) of one `VkImage`; the texture that creates or wraps the image owns it
through a `shared_ptr`, and every texture view of the image shares it, so a
transition recorded through a view is seen through the source and the other
views. `Texture_impl` addresses it with an `Image_subresource_range` relative
to itself (a view adds its base level / layer). A view's extents and its
level and layer counts are exactly those of the image subresources it
covers: `Texture_create_info::make_view(device, source, base_level,
base_layer)` builds them from the source's level `base_level`, and the
`Texture_impl` constructor verifies them against the image, so
`get_all_subresources()` and `get_width()` of a view are exact (the mipmap
chain of `generate_mipmaps` on a view is sized from them):

- `transition_layout(cb, range, new_layout)` records one
  `VkImageMemoryBarrier2` per run of levels sharing their old layout, per
  layer (a single barrier when the whole range shares one layout), skips
  subresources already in `new_layout`, and derives each barrier's source and
  destination scopes from the old and new layouts. `transition_layout(cb,
  new_layout)` covers the whole texture.
- `set_layout(range, layout)` records a layout applied by other means without
  a barrier: `end_render_pass` records each attachment's `finalLayout` for
  exactly the level and layers its framebuffer view covers.
- Every barrier's `oldLayout` is the tracked layout, never a blanket
  `UNDEFINED`, so a region copy into a subresource keeps the texels outside
  the region. The blit encoder's copies move only the copied subresource;
  a copy source returns to its tracked layout afterwards.
  `Command_buffer::clear_texture` clears and transitions the texture's own
  subresources (`get_all_subresources()`), so clearing a view leaves the
  rest of the image, and its tracked layouts, alone. A depth or stencil
  texture ends in `DEPTH_STENCIL_READ_ONLY_OPTIMAL`; a colour texture ends in
  `SHADER_READ_ONLY_OPTIMAL` when its image has sampled or input attachment
  usage (`Texture_impl::get_vk_image_usage()`, a view reporting its image's)
  and in `GENERAL` otherwise (a storage-only image).

A render pass decides each attachment's `initialLayout` when it is built
(UNDEFINED when the attachment's subresources are all still UNDEFINED and the
load action is not `Load`) and, in `start_render_pass`, transitions the
attachment's subresources to any non-UNDEFINED `initialLayout`. Resolve
attachment views honor `resolve_level` / `resolve_layer`. The depth/stencil
resolve target's `finalLayout`, and the layout `end_render_pass` records for
it, is the `layout_after` of the attachment that drives the resolve
(`Render_pass_impl::get_depth_stencil_resolve_driver`: the depth attachment
when it resolves, else the stencil attachment), so a stencil-only resolve
tracks its target like a depth resolve does. Optional layout-transition
tracing can be logged to `logs/vulkan.txt`.

`Command_buffer::texture_barrier` (`doc/erhe/graphics.md` "Resource
barriers") names both layouts itself: `oldLayout` comes from `usage_before`
and `newLayout` from `usage_after` (`image_usage_to_vk_barrier_layout`), and
`Texture_impl::record_usage_barrier` sets the tracked layout of the range to
`newLayout` afterwards. For this path the tracked layout is a consistency
check, not an input: a subresource tracked in the `usage_before` layout, or
already in `newLayout` (a backend-internal transition such as a blit
encoder copy's or a render pass `finalLayout` got there first), is
expected and gets the barrier as stated (source access included); any other
tracked layout logs a `log_texture` warning - once per image
(`Image_layout_state::claim_mismatch_report`) - naming the texture, the
first such subresource and its layout: a missing chain. The barrier then
names the tracked layout as `oldLayout` so it stays valid. `none` or the
`discard` modifier in `usage_before` drops the contents (`oldLayout =
UNDEFINED`) and checks nothing. The tracked state exists for the
transitions the backend still derives (`transition_layout`, blits, render
pass layouts); it goes once every transition is explicit
(`doc/plans/resource_barriers.md`).

## Resources

**Buffers** (`vulkan_buffer.cpp`). VMA-backed `VkBuffer`. `Buffer_usage` maps to
`VkBufferUsageFlags`; the usage is retained for the upload barrier. Persistently
mapped, host-coherent memory is used where requested. A buffer whose required
or preferred memory properties include `host_read` (a readback the CPU reads)
also prefers `VK_MEMORY_PROPERTY_HOST_CACHED_BIT`: VMA otherwise takes the first
host-visible type, which on NVIDIA is uncached (write-combined) memory, where
CPU reads cost orders of magnitude more. Measured on the Bistro PVS bake
(512x512 id readbacks decoded on the CPU, RTX 5070 laptop): the decode was 89%
of the main thread and 54 ms of a 64 ms frame; cached memory took the bake from
34 to 198 captures/s.

**Textures** (`vulkan_texture.cpp`). VMA-backed `VkImage`. Image views are cached
per `(aspect, base_layer, layer_count, base_level, level_count)` tuple;
framebuffer attachments request single-level views, and sampling views commit to
a single aspect. Texture views share the source image's `VkImage` and add their
own base layer / level offset; the `m_is_view` flag prevents the view from
destroying the shared image. The image view type auto-selects array variants
only when the caller requests them explicitly.

**Samplers** (`vulkan_sampler.cpp`). `VkSampler` from `VkSamplerCreateInfo`;
filter, mipmap mode, address modes, compare op, LOD range, and anisotropy come
from `Sampler_create_info`.

**Ring buffers** (`erhe_graphics/ring_buffer.cpp`). The Vulkan backend uses the
backend-agnostic `Ring_buffer`: a single host-coherent VMA buffer (via
`vulkan_buffer.cpp`) written through a moving cursor. The position / wrap-count
bookkeeping (including `frame_completed` reclamation of bytes once the GPU has
consumed the owning frame) lives in
`erhe::circular_ring_buffer::Circular_ring_buffer_algorithm`
(`src/erhe/circular_ring_buffer/`), which has no GPU dependency and is unit
tested in isolation. This is the streaming path for per-frame camera / light /
material / post-processing parameter data.

### Memory blocks

VMA places buffers and images in blocks of device memory. The setting `vulkan.memory_block_size_mib` (new in version 4 of the
`vulkan` section) is the largest size of a block; 0, the default, leaves it to VMA: 256 MiB on a large heap, with smaller first
blocks. VMA also keeps one empty block, so a program that needs 90 MiB can hold more than twice that. A small size
reserves little that is not used, at the price of more calls to the driver; an allocation of more than half a block gets memory of
its own. `Device::get_memory_budget()` tells the bytes in blocks and the bytes handed out.

## Shaders

`Shader_stages_prototype_impl` (`vulkan_shader_stages_prototype.cpp`) compiles
GLSL to SPIR-V with glslang (`glsl_to_spirv.cpp`, shared with the OpenGL and
Metal backends). Compiled binaries are cached on disk under
`<cwd>/spirv_cache/` (`Spirv_cache`, `spirv_cache.cpp`), keyed by the stage,
the final GLSL source (after preamble injection and define expansion) and a
hash of every glslang setting that changes the output for the same source:
the `SpvOptions`, the parse and link message masks, the client / target
environment and the linked glslang version. The client and target environment
follow the Vulkan version in use (`spirv_target.cpp`): SPIR-V 1.6 on 1.3, 1.5 on
1.2 and 1.3 on 1.1; the optimizer and the validator take theirs from the version
in the module's header. `glsl_to_spirv.cpp` keeps the other
settings at file scope and computes the hashes once per process, so a settings
change or a glslang bump changes the key by itself; nothing is bumped by
hand. `Spirv_cache::put` writes a temporary file and renames it over the
entry, so a crash mid-write never leaves a partial `.spv` in the directory;
the temporary file's name carries the process and the thread, so two
threads storing one key write separate files. Each `Device` holds one
`glslang::InitializeProcess()` reference from before its backend is
created until after it is destroyed (glslang counts the references under
its own mutex), so the built-in symbol tables live in glslang's process
pool, shared by every compiling thread, and several devices in one
process share them.
The build-state machine (`init -> shader_compilation_started ->
program_link_started -> ready`) returns early when a stage is already
complete, so re-running compile/link is idempotent.

### Pipeline cache persistence

Every `vkCreateGraphicsPipelines` / `vkCreateComputePipelines` call goes
through the device's one `VkPipelineCache`, and that cache is persisted
across runs (`vulkan_pipeline_cache_file.hpp`): device init reads
`<cwd>/pipeline_cache/vk_<vendorID>_<deviceID>_<pipelineCacheUUID>.bin` and
passes it as the cache's initial data, and `Pipeline_cache_writer`
(`vulkan_pipeline_cache_writer.hpp`) writes `vkGetPipelineCacheData` back to
that file (temporary file + rename). Every created pipeline notifies the
writer; its thread writes 1 s after the last one, or 5 s after the first one
the file may lack, and the device's destruction writes what is pending. The
writes do not depend on an orderly exit, which the Quest, where the system
ends the process, does not have. A cache of the size of the file is not
written: every pipeline came from it. The
file name and the `VkPipelineCacheHeaderVersionOne` check in
`read_pipeline_cache_file` keep the data of one device + driver build apart
from every other, so a machine with several Vulkan devices keeps one file
each and a driver update (new `pipelineCacheUUID`) starts a fresh file. With
a warm file the first-frame pipeline compilation that dominates start-up on
tile-based mobile drivers (Adreno on Quest) becomes a cache lookup. The
read / write functions and the writer take no Vulkan handles and are covered by
`erhe_graphics_tests` (`test_pipeline_cache_file.cpp`,
`test_pipeline_cache_writer.cpp`); `Spirv_cache` is
covered there too (`test_spirv_cache.cpp`). The Metal 4 backend's
equivalent is its pipeline archive (`doc/erhe/metal4_backend.md` "Pipeline
archive"); the Metal 3 backend has none
(`doc/plans/audit_2026_09_30_followups.md`).

`Shader_stages_impl` (`vulkan_shader_stages.cpp`) calls `vkCreateShaderModule`
for each stage's SPIR-V and exposes `get_vertex_module()` /
`get_fragment_module()` / `get_compute_module()` for pipeline creation. Shader
modules are needed only during pipeline creation, so they are destroyed
immediately in `destroy_modules()` rather than deferred. The associated
`Bind_group_layout` is reachable through the impl.

GLSL authoring conventions for Vulkan paths use `ERHE_VULKAN_DESCRIPTOR_INDEXING`
guards and the `erhe_texture.glsl` sampling macros, plus a push-constant block
for the emulated draw ID.

## Blit, compute, GPU timers, debug groups

**Blit** (`vulkan_blit_command_encoder.cpp`). Buffer-to-texture
(`vkCmdCopyBufferToImage`), texture-to-texture (`vkCmdCopyImage`),
texture-to-buffer (`vkCmdCopyImageToBuffer`), framebuffer blit
(`vkCmdBlitImage`), buffer fill (`vkCmdFillBuffer`), buffer-to-buffer copy, and
mipmap generation (a blit chain transitioning each level). All paths insert the
required layout transitions. `VkBufferImageCopy::bufferRowLength` /
`bufferImageHeight` are in texels / rows (computed from the format size), not
bytes.

**Compute** (`vulkan_compute_command_encoder.cpp`). Records into the supplied
`Command_buffer`; the caller provides a command buffer already in the recording
state. `set_compute_pipeline_state` / `set_compute_pipeline` bind the pipeline,
`set_buffer` pushes descriptors for the compute bind point, `dispatch_compute`
issues `vkCmdDispatch`.

**GPU timers** (`vulkan_gpu_timer.cpp`). A single device `VkQueryPool` sized for
`s_max_gpu_timers (128) * 2 * frames_in_flight` timestamps. Each `Gpu_timer_impl`
claims a slot, and its destructor retires it: the timer is unhooked at once
and the slot is released when the frame current at the destruction
completes, so timestamps a frame in flight already recorded never reach a
timer given the slot later; `write_begin_timestamp` / `write_end_timestamp` record
`vkCmdWriteTimestamp` at `VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT`, from the render
pass hooks or from `Gpu_timer::begin` / `end` for an explicit range. The per-slice reset is recorded by the first
`Command_buffer::begin` of each frame, and results are read in `acquire_frame_slot` after
the timeline-semaphore wait guarantees the slice has completed. GPU timers are
disabled when the queue reports `timestampValidBits == 0`.

**Debug groups** (`vulkan_scoped_debug_group.cpp`).
`vkCmdBeginDebugUtilsLabelEXT` / `vkCmdEndDebugUtilsLabelEXT` and object debug
labels via `VK_EXT_debug_utils`. Enabled when the debug-utils messenger is
created, so RenderDoc and the validation layer show named markers.

## Surface and swapchain

`Surface_impl` (`vulkan_surface.cpp`) owns the `VkSurfaceKHR` and scores surface
formats and present modes. Format scoring evaluates the (format, color space)
pair together, as `doc/erhe/graphics.md` "Surface output transfer" states.

`Swapchain_impl` (`vulkan_swapchain.cpp`) owns the `VkSwapchainKHR`, per-image
views and framebuffers, an app-managed depth image (format chosen via
`Device_impl::choose_depth_stencil_format`, recreated on resize), per-frame
acquire/present semaphores recycled through `Device_sync_pool`,
and a present-history queue for safe cleanup of present semaphores and old
swapchains. It supports `VK_KHR_swapchain_maintenance1` /
`VK_EXT_swapchain_maintenance1` and FIFO-latest-ready present modes when
available; the instance enables `VK_EXT_surface_maintenance1` whenever it is
offered, also beside `VK_KHR_surface_maintenance1`, because the EXT swapchain
extension (the one Mesa offers) requires it. Swapchain recreation on
`VK_SUBOPTIMAL_KHR` / `VK_ERROR_OUT_OF_DATE_KHR` is handled in `present()`, a
resize request or a pending `Surface::request_dynamic_range()` at the next
frame begin. After every (re)initialization an HDR swapchain gets its
`VK_EXT_hdr_metadata` (`Swapchain_impl::update_hdr_metadata`,
`doc/erhe/graphics.md` "Surface output transfer").

Every frame entry point of `Swapchain_impl` takes the frame id of the
command buffer that drives it (`Command_buffer_impl::get_frame_id()`), and
the per-slot state (`m_submit_history`, the device's per-slot fence and
command pool) is the slot of that id (`get_slot_index(frame_id)`).
`setup_frame` installs the slot fence and `update_frame_completion`
(`end_frame`) attaches it to the frame's final submit, so it signals also
for a frame whose acquire failed and that presented nothing. The entry
points:
`wait_frame` (from `wait_for_swapchain`), `begin_frame` and the acquire
(from `begin_swapchain`), the semaphores `collect_synchronization` splices
into the submit, `acquire_swapchain_framebuffer` and `record_capture` (from
the swapchain render pass), and `present` (from
`Device_impl::submit_command_buffers`), with the present history entry, the
present id (frame id + 1), the present target and the present timing
calibration it keys. `init_present_timing` /
`query_swapchain_timing_properties` feed the device's
`Display_refresh_resolver` the swapchain's `refreshDuration` /
`refreshInterval`, re-queried when `poll_present_timing` sees the timing
properties counter change. Without `VK_EXT_present_timing`, tier W runs on
`VK_GOOGLE_display_timing` where the platform's presentation clock is
converted (Apple: MoltenVK reports and takes `mach_absolute_time`
nanoseconds, the frame time recorder's clock): `present_image` chains
`VkPresentTimesInfoGOOGLE` (present id = frame id + 1, the target requested
the calibrated request offset early, a quarter refresh period without a
calibration) and `poll_display_timing` writes `actualPresentTime` into the
frame records. This path runs the present calibration of the Metal backend
(`doc/erhe/metal_backend.md` "Frame pacing"; the algorithm is
`present_calibration_runner.cpp`, shared by both backends) at device init,
after the display refresh calibration, in
`Device_impl::run_present_calibration`
(`vulkan_device_present_calibration.cpp`): a dedicated clear-only plain-FIFO
swapchain with the application swapchain's image count presents the probes
with `desiredPresentTime` = the request time, reads the displayed times back
through `vkGetPastPresentationTimingGOOGLE` (MoltenVK records every present
once, `actualPresentTime` 0 when not displayed) and the GPU ends from a
timestamp after the clear, converted with the calibrated timestamps; the
main run loop is serviced between the grid presents
(`vulkan_metal_layer_mac.mm`). It runs where `is_present_target_time_honored`
holds - tier W without `VK_EXT_present_timing` but with the display timing
capability, which is Apple-only because the timing clock is converted on
Apple only - so drivers with `VK_EXT_present_timing` (Windows, Linux) and
KosmicKrisp (tier S) do not run it. The result is logged
(`erhe.graphics.display_refresh`), reported by MCP `get_frame_pacing_status`
`present_calibration`, and seeds the pacer's deadline offset as on Metal
(`Device::get_present_calibration`). A valid result is cached under the
present path `moltenvk_display_timing`, and a later start on the same
display, mode, OS build and GPU adopts it instead of creating the probe
swapchain; a display, mode or fullscreen change adopts the calibration of
the new key (this session's, else the cached entry) or clears it (`doc/erhe/graphics.md` "Present
calibration cache"). Measured results:
`doc/plans/frame_pacing_adaptive_sync.md` "Verification". On Apple, tier W also runs the `Clock_monitor`
(`clock_monitor_apple.hpp`), which takes the frame bracket results and
writes them with the frame's GPU and CPU clock ratios. The display refresh
init calibration itself runs
on its own clear-only swapchain inside device init
(`Device_impl::run_display_refresh_calibration`), before this swapchain's
`VkSwapchainKHR` exists. `wait_frame` records the frame id of the open
swapchain frame and the later entry points verify it, so one frame drives
the swapchain from its wait to its present. `read_back_capture`, called by
the main thread, ages the capture against the main role's
`get_frame_index()`. `Emulated_swapchain_impl::wait_frame` takes the frame
id the same way.

`Surface_impl::recreate_for_new_window()` tears down the `VkSwapchainKHR` and
`VkSurfaceKHR` and rebuilds over a freshly bound native window while keeping the
C++ `Swapchain` object alive, so cached `Swapchain*` pointers (in
`Render_pass_impl`, ImGui hosts) stay valid. This is used on Android when a new
`ANativeWindow` arrives on foreground and the previous surface was lost.

### Headless / surfaceless: the emulated swapchain

A headless run (`Window_mode::headless`, the editor's `--headless`) has no
`VkSurfaceKHR` and no presentation engine: `Context_window::has_vulkan_surface()`
is false. `Emulated_swapchain_impl`
(`vulkan_emulated_swapchain.cpp/.hpp`, owned by `Surface_impl`) stands in for
the real WSI swapchain: it allocates a small ring of offscreen color images
(plus optional depth) with `VK_IMAGE_USAGE_TRANSFER_SRC_BIT`, and the swapchain
render pass leaves them in `TRANSFER_SRC_OPTIMAL`. There is no acquire/present:
image reuse is made safe by single-queue submission order, the render pass
EXTERNAL dependency and the CLEAR (discard) load op; frame pacing comes entirely
from the device timeline semaphore (`Device_impl::acquire_frame_slot`), so no
acquire/present semaphores exist. `Render_pass_impl` and
`vulkan_command_buffer.cpp` branch to it wherever they would touch the real
swapchain.

`Emulated_swapchain_impl::read_back_last_frame()` copies the most recently
composited color image back to host memory as RGBA8 (synchronous, drains the
GPU) and backs the headless path of `Device_impl::capture_last_frame()`
-- the `capture_screenshot` path used by the in-editor MCP server.

The windowed (real WSI) build captures with an arm-then-collect protocol
instead, because a presented swapchain image is owned by the presentation
engine and must not be read: `Device::request_frame_capture()` arms a one-shot
capture on `Swapchain_impl`; the next swapchain render pass epilogue
(`Render_pass_impl::end_render_pass`) records a copy of the freshly composited
image into a persistent staging buffer inside the frame's own command buffer
(`record_capture`: PRESENT_SRC -> TRANSFER_SRC -> PRESENT_SRC round trip,
before the present executes); a later `capture_last_frame()` call collects the
pixels (`read_back_capture`: drains the GPU, converts to sRGB encoded
RGBA8 with `convert_readback_to_rgba8`, rejects captures older than a couple
of frames). The conversion covers 8-bit and 10-bit `SRGB_NONLINEAR`,
`R16G16B16A16_SFLOAT` scRGB and 10-bit HDR10; it divides HDR content by the
SDR white level recorded with the capture. The swapchain is created with
`VK_IMAGE_USAGE_TRANSFER_SRC_BIT` when
`VkSurfaceCapabilitiesKHR::supportedUsageFlags` allows it; without that (or
with another format and colorspace pair, `get_readback_pixel_size()` 0)
capture reports unsupported. The MCP
server bridges the one-frame gap by deferring the `capture_screenshot`
request to the next frame's `process_queued_requests()` pass
(`m_deferred_requests` in `mcp_server.hpp`).

The class is a deliberately self-contained sibling of `Swapchain_impl` (some
image-view / framebuffer / depth helper code is duplicated on purpose; the real
WSI path is left untouched).

## Deferred resource destruction

GPU resources may still be referenced by in-flight command buffers when their
owning C++ object is destroyed. Such objects (`Buffer`, `Texture`, `Sampler`,
`Bind_group_layout`, `Texture_heap`, `Surface`, `Render_pass`, render and compute
pipelines) capture their Vulkan handles by value into a lambda and defer
destruction via `Device_impl::add_completion_handler()`. Handlers run from
`frame_completed()` / `~Device_impl()` after the relevant GPU work has completed
(`~Device_impl` calls `vkDeviceWaitIdle` first). A handler is stamped with the
calling role's frame and runs on the thread that completes that frame (the
render role's `end_frame`, or `wait_idle`), outside the handler list's lock,
so it may destroy objects that add handlers. `wait_idle()` completes the
frames that ended before its device wait; the handlers of a frame still open
stay queued (that frame may still be recording), and only with no frame open
does it drain the rest.

```cpp
Foo_impl::~Foo_impl() noexcept
{
    const VkFoo vk_foo = m_vk_foo;
    m_vk_foo = VK_NULL_HANDLE;
    m_device_impl.add_completion_handler(
        [vk_foo](Device_impl& device_impl) {
            if (vk_foo != VK_NULL_HANDLE) {
                vkDestroyFoo(device_impl.get_vulkan_device(), vk_foo, nullptr);
            }
        }
    );
}
```

Immediate destruction is safe only for handles that are not referenced after the
recording call that consumed them (e.g. `VkShaderModule`, only needed during
pipeline creation) or where the owner drains the GPU itself
(`~Swapchain_impl` uses fence-based frame-in-flight tracking; the swapchain
destructor and `~Device_impl` call `vkDeviceWaitIdle`).

## OpenXR and multiview

`Vulkan_external_creators` (`vulkan_external_creators.hpp`) lets `erhe::xr` wrap
Vulkan creation via `XR_KHR_vulkan_enable2`. When the hooks are set, the backend
forwards its fully populated create-infos to `xrCreateVulkanInstanceKHR`,
`xrGetVulkanGraphicsDevice2KHR`, and `xrCreateVulkanDeviceKHR` (so the runtime can
inject HMD-required extensions and features); when empty it uses the direct
`vkCreateInstance` / `vkCreateDevice` path.

Off-screen render passes support `VK_KHR_multiview` (core in Vulkan 1.1) through
a non-zero `view_mask` on the render pass descriptor. The subpass `viewMask` is
set, and framebuffer image views span enough array layers to cover the highest
set view bit. `Device_info` exposes `multiview`, `max_multiview_view_count`, and
`max_multiview_instance_index`. Swapchain passes do not support multiview (the
swapchain image is a plain 2D color attachment); the OpenXR layered swapchain
target uses the off-screen path. Multiview is the Vulkan-only stereo path -- the
OpenGL `GL_OVR_multiview2` route is out of scope.

## Logging and debugging

- The validation layer is gated by `Graphics_config::vulkan.vulkan_validation_layers`
  (config key `vulkan_validation_layers` in `config/editor/erhe_graphics.json`).
  When enabled it turns on core, synchronization (submit-time), and
  best-practices checks. Validation messages flow through the device message
  callback; in the editor, errors become `ERHE_FATAL` aborts.
  `Graphics_config::vulkan.vulkan_gpu_assisted_validation` (config key
  `vulkan_gpu_assisted_validation`, config version 2) replaces the
  synchronization checks with GPU-assisted validation for the run.
- Resource and address traces at `debug` level, off by default in
  `config/editor/logging.json`: `erhe.graphics.texture` and
  `erhe.graphics.buffer` log every image / buffer creation, destruction and
  deferred free with the `VkImage` / `VkBuffer` handle and the
  `VkDeviceMemory` handle, offset and size; `erhe.graphics.render_pass` logs
  every off-screen render pass creation with its `VkRenderPass` and
  `VkFramebuffer` handles and each attachment's image, layer and level;
  `erhe.graphics.debug` logs every GPU virtual address bind and unbind
  (`[VA] bind|unbind <begin>..<end> size=... <object handles>`) through
  `VK_EXT_device_address_binding_report` when the device supports it. Together
  they turn a device fault report's address into the object that owned it
  and when it was freed (`doc/agents/debugging.md` "GPU faults").
- Messages from the Crash Diagnostic Layer (message id name `CDL`) are kept at
  warning severity, so the editor does not abort before the layer has written
  its dump.
- High-volume sync/descriptor traces (`[RP_BEGIN]`, `[BARRIER]`, `[IMG_BARRIER]`,
  ...) are compiled out by default and gated behind `ERHE_LOG_VULKAN` (the
  `ERHE_VULKAN_SYNC_TRACE` / `ERHE_VULKAN_DESC_TRACE` / `ERHE_VULKAN_SYNC_LOG`
  macros in `graphics_log.hpp`). Enable the define to write the per-draw
  layout/sync/descriptor history to `logs/vulkan.txt`.
- Backend-specific logs go to `logs/vulkan.txt`; on Android / Quest the same lines
  flow through `adb logcat` under the `erhe` tag.
- On macOS, `Graphics_config::vulkan.use_kosmickrisp` points the loader at the
  KosmicKrisp ICD instead of MoltenVK (auto-detecting the LunarG SDK when
  `VULKAN_SDK` is not set in the GUI launch environment).

## Future work

- [Vulkan backend known issues](../plans/vulkan_backend.md) - rounding the
  ID-buffer edge-line end caps in the fragment shader.
- [plans/vulkan_texture_heap_sampler_array.md](../plans/vulkan_texture_heap_sampler_array.md):
  a bounded sampler array heap path and the other feature fallbacks a
  Bifrost (Mali-G52) driver needs.

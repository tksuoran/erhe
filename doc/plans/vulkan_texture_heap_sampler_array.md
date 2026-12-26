# Vulkan texture heap without descriptor indexing (Bifrost: Mali-G52)

Status: in progress

The Vulkan texture heap has a path for drivers without descriptor indexing: a
bounded combined image sampler array at set 1, written in full
(`doc/erhe/vulkan_backend.md` "Texture heap"). This plan is about what else
Mali-G52 (Bifrost) needs, the first target, whose drivers also lack other
features the Vulkan backend requires; it lists those gaps with the fallback
each needs, so that "erhe runs on Mali-G52" is one piece of work.

Build order steps 1 - 5 are built once, as units K1 - K6 of
[hextiles_android.md](hextiles_android.md) "Steps", lane K, with hextiles as the first program checked.
What those units do not have stays here: `imageCubeArray`, `demote`, the editor's device run
(step 6), non-uniform indices ("Open") and the paging. Built: the version choice, the feature
queries and the refusal of a device (K1, `doc/erhe/vulkan_backend.md` "Version and
requirements"), and the heap path with its selection (K2).

## Goals

- The Vulkan backend starts and renders on a Mali-G52 driver: no
  descriptor indexing, Vulkan 1.1 or 1.2, no `synchronization2`.
- The new heap path is selected by the device's features and can be forced
  on any device, so it is verified on desktop with the image gates before a
  Bifrost device is in hand.
- Scenes whose material textures fit the heap render identically on both
  Vulkan heap paths. A scene that exceeds the heap ends the editor today
  (`Material_buffer` verifies each handle) after the warning that the heap is
  full; the paging follow-up is for these scenes.

## Facts established (2026-10-29)

- **Mali-G52 driver** (vulkan.gpuinfo.org report 15490, driver 25.1.0,
  API 1.2.131, Linux arm64; Android devices in recent crash reports run
  1.1.131): `runtimeDescriptorArray`, `descriptorBindingPartiallyBound`
  and `descriptorIndexing` false, `VK_EXT_descriptor_indexing` absent,
  `shaderSampledImageArrayDynamicIndexing` true. Limits:
  `maxPerStageDescriptorSamplers` 128, `maxPerStageDescriptorSampledImages`
  256, `maxDescriptorSetSamplers` 768, `maxDescriptorSetSampledImages`
  1536, `maxPerSetDescriptors` 65536, `maxBoundDescriptorSets` 4.
  Present: `VK_KHR_timeline_semaphore` (feature true), `VK_KHR_maintenance3`,
  `VK_KHR_shader_draw_parameters` (true), `VK_KHR_multiview` (true),
  `VK_EXT_host_query_reset` (true), `VK_KHR_create_renderpass2`,
  `VK_KHR_buffer_device_address`, `VK_KHR_16bit_storage`. Absent:
  `VK_KHR_synchronization2`, `VK_KHR_push_descriptor`,
  `VK_KHR_draw_indirect_count`, `VK_KHR_dynamic_rendering`. Features false:
  `shaderClipDistance`, `vertexPipelineStoresAndAtomics`,
  `multiDrawIndirect`, `drawIndirectCount`; `fragmentStoresAndAtomics`
  true.
- **What the Vulkan device is refused for**
  (`doc/erhe/vulkan_backend.md` "Required features"):
  `synchronization2` (Vulkan 1.3 feature); `VK_KHR_push_descriptor`; on
  desktop also `shaderClipDistance` and `vertexPipelineStoresAndAtomics`
  (warnings on Android, where Mali-G715 lacks them too).
- **Push descriptors have no working fallback**: without
  `VK_KHR_push_descriptor`, `set_sampled_image()` asserts, and
  `set_buffer()` binds a new set with one binding per call, so a second
  buffer replaces the first (`vulkan_render_command_encoder.cpp`).
- **What already has a fallback**: multi-draw indirect (a
  per-draw loop with the draw id in a push constant), draw indirect count
  (`Device_info::use_draw_indirect_count` false keeps the CPU command path),
  ray query (`Device_info::use_ray_query`), clip distance in shader source
  (`ERHE_HAS_CLIP_DISTANCE`), non-semantic debug info that needs
  `SPV_KHR_relaxed_extended_instruction` (recompiled without it).
- **The OpenGL sampler array path** (`gl_texture_heap.cpp`,
  `Texture_heap_path::opengl_sampler_array`) is the precedent: a unit range
  of `max_per_stage_descriptor_samplers` minus the dedicated samplers,
  filled with the fallback texture, `allocate()` returning the slot or
  `invalid_texture_handle` when the range is full (the shader then samples
  white, `sample_texture()` in `erhe_texture.glsl`).
- **The modules work with a bounded array.** With the heap declared as a
  bounded `OpTypeArray`, 72 of 74 texture-heap modules from a local cache
  compile on Mali-G52 in the Mali Offline Compiler (the two others use ray
  query).
- **Heap demand**: the material set keeps persistent heaps, one per written copy
  (`doc/erhe/draw_list_material_set.md` D9); Bistro references 343
  material textures, above the 128 samplers per stage a Mali-G52 allows,
  before the dedicated samplers (shadow maps, lightmap, DDGI) are counted.
- **Other capabilities erhe modules declare**: `SampledCubeArray` (782 of
  862 modules; `imageCubeArray` feature), `DemoteToHelperInvocation` (22;
  `VK_EXT_shader_demote_to_helper_invocation`, listed by the offline
  compiler for Mali-G52), `PhysicalStorageBufferAddresses` (10; ray tracing
  only). The device feature values of the first two on Mali-G52 are
  unverified.

## Design

### 1. `Texture_heap_path::vulkan_sampler_array`

Built: `doc/erhe/vulkan_backend.md` "Sampler array".

### 2. Path selection and the override

Built: `doc/erhe/vulkan_backend.md` "Texture heap" (`choose_texture_heap_path()`) and
"Version and requirements" (`ERHE_VULKAN_DISABLE=descriptorIndexing`).

### 3. The other Mali-G52 gaps

Each is its own commit, smallest first:

- **API version** (built): `doc/erhe/vulkan_backend.md` "Version and requirements".
- **Push descriptors**: one descriptor set per draw state, allocated from the
  pipeline's `Bind_group_layout` and written once before the draw.
- **`synchronization2`**: the backend records `vkCmdPipelineBarrier2` (8
  sites) and submits with `vkQueueSubmit2` (2 sites). Without the feature
  or `VK_KHR_synchronization2`, a barrier helper lowers the
  `VkDependencyInfo` to `vkCmdPipelineBarrier` (stage and access masks
  mapped from their 64-bit forms) and the submit to `vkQueueSubmit` with
  `VkTimelineSemaphoreSubmitInfo`. `Device_info::use_synchronization2`
  names the path; the requirement row goes.
- **`shaderClipDistance`**: the ImGui vertex shader clips with
  `gl_ClipDistance` alone: the scissor the renderer sets is the whole frame.
  Without the feature it clips with a scissor per ImGui command, rotated
  with the surface transform. The refusal goes and the gate is the existing
  `ERHE_HAS_CLIP_DISTANCE`.
- **`vertexPipelineStoresAndAtomics`**: find the vertex-stage buffer
  stores (an audit of `res/shaders/*.vert` and the generated preambles);
  each either moves to a compute or fragment stage or is gated off. The
  requirement row goes once no vertex stage stores.
- **`imageCubeArray`** and **`shaderDemoteToHelperInvocation`**: query and
  gate as the other `ERHE_HAS_*` features are (`shader_stages_create_info.cpp`):
  the cube array sampler declarations compile only when the feature is on,
  and `demote` falls back to `discard`.

### 4. Paging (follow-up, not in this plan's build order)

A Mali-G52 shades at most 128 samplers per stage, so Bistro does not fit
one heap set. The options, to be decided when the base path works on a
device: split each draw list into batches by the heap page their materials
use, with the page part of the command key so GPU-generated commands keep
batches intact; or put same-size, same-format material textures into 2D
array textures so one sampler serves many materials. Both change the draw
list renderer and `Material_set`, so they are a separate plan.

## Build order

1. **Heap path**: built.
2. **Path selection**: built.
3. **API version and feature queries**: built. The checks without a device are
   `ERHE_VULKAN_MAX_API_VERSION=1.1` and `ERHE_VULKAN_DISABLE=floor`.
4. **`synchronization2` lowering**. Verify: forced off on desktop
   (`ERHE_VULKAN_DISABLE=synchronization2`), gates identical, validation clean
   with synchronization validation on.
5. **Clip distance, vertex stores, cube array, demote**. Verify each under
   the profiles layer with the feature off.
6. **Device run**: a Mali-G52 board or phone; the editor starts, the
   default scene renders, the shader variant browser records the modules,
   and `scripts/shader_analytics.py --core Mali-G52` reports them without
   capability errors.

## Open

- Indices that differ inside one draw or dispatch are not covered by the sampler
  array: the SDF raymarch variant of `standard.frag`, and the compute shaders that
  include `erhe_ray_hit.glsl`, which need ray queries besides. The editor needs a
  loop over the values (or a refusal of those features) on this path.
- How other Android Mali-G52 drivers differ from the one of
  [tb328xu_vulkan.md](../reference/tb328xu_vulkan.md) (1.1.191).
- Paging (section 4) is required for Bistro-class scenes on Mali-G52 and
  is left to its own plan.
- `maxBoundDescriptorSets` is 4 on Mali-G52; the backend uses sets 0 and 1
  today, and any set the lowering adds stays within that.

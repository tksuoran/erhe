# Shader workarounds and capability defines

Stability: stable

## Policy

Shaders must NOT branch on the graphics API (Vulkan / Metal / OpenGL). We do not
emit an `ERHE_TARGET_VULKAN` / `ERHE_TARGET_METAL` / `ERHE_TARGET_OPENGL` style
macro, and shader code must never assume a backend.

Instead, shaders branch on the concrete *capability* or *driver workaround* they
need. There are two kinds of shader-visible defines:

- **Capability / feature defines** - emitted when the device supports (or
  requires) a particular feature. Existing examples emitted by
  `Shader_stages_create_info::final_source()`: `ERHE_HAS_CLIP_DISTANCE`,
  `ERHE_MULTIVIEW`, `ERHE_GLSL_VERSION`, the `ERHE_TEXTURE_HEAP_*` family.

- **Workaround defines** - emitted when a specific driver mishandles a
  spec-valid construct, so the shader must take an alternate path. These are
  named `WORKAROUND_<description-of-the-limitation>`. The `WORKAROUND_` prefix
  means "the named thing is broken on this device; take the workaround path."

The rationale: the same backend (e.g. Vulkan) runs on many drivers with
different bugs. Keying shader behavior on the *driver-detected limitation* rather
than the API keeps the correct path on conformant drivers and isolates the
workaround to the devices that actually need it.

## Mechanism

1. **Detect** the limitation at device init and store a flag on `Device_info`
   (`src/erhe/graphics/erhe_graphics/device.hpp`). Detection is usually by driver
   ID (see the `is_kosmickrisp` check in `vulkan_device_init.cpp`). The flag defaults to `false`, so backends and drivers that
   do not need the workaround are unaffected.

2. **Emit** the define into every shader's prelude from that flag, in
   `Shader_stages_create_info::final_source()`
   (`src/erhe/graphics/erhe_graphics/shader_stages_create_info.cpp`):

   ```cpp
   if (graphics_device.get_info().workaround_no_compute_storage_image_read) {
       sb << "#define WORKAROUND_NO_COMPUTE_STORAGE_IMAGE_READ 1\n";
   }
   ```

   Because the define is part of the generated source, it is automatically part
   of the shader variant (and of the SPIR-V cache key derived from that source).

3. **Branch** in the shader on `#if defined(WORKAROUND_...)`.

4. **Match** any C++ resource setup that must agree with the shader path off the
   *same* `Device_info` flag - never re-detect it independently. For example a
   bind group layout whose binding type differs between the normal and workaround
   paths must read the flag so the descriptor types match what the compiled
   shader expects.

## Naming

`WORKAROUND_<UPPER_SNAKE_CASE_LIMITATION>`. Name the *limitation*, not the
driver, so a second driver with the same bug can reuse the define. Document the
driver(s) currently known to need it in the `Device_info` field comment and at
the detection site.

A workaround is enabled only on the driver known to need it; every other
driver keeps the spec path (AGENTS.md "Driver workarounds are gated on the
driver"). A workaround with no shader side is a `Device_info` flag alone, with
no define.

## Current workarounds

### `Device_info::workaround_unrolled_runtime_array_index_out_of_bounds` (pragma, no define)

- **Limitation**: the NVIDIA OpenGL driver (595.x on Linux, RTX 5070 Laptop)
  fails to link a one-iteration loop that indexes a runtime-sized SSBO array at
  an index that folds to a nonzero constant, with `C1068: array index out of
  bounds` (reported at an unrelated line). Minimal form:
  `for (uint i = 0u; i < 1u; ++i) { c += light_array.lights[1u + i].a; }`.
  `standard.frag` hits it in the light loops when a light category has one light
  after a non-empty one.
- **Device flag**: set in `gl_device.cpp` for `Vendor::Nvidia` (GL_VENDOR
  "NVIDIA Corporation"; Mesa drivers report another vendor string).
- **Shader side**: `Shader_stages_create_info::final_source()` emits
  `#pragma optionNV(unroll none)` after `#version`, so the driver does not
  unroll loops in any shader; there is no `WORKAROUND_*` define because no
  shader code branches on it.

### `Device_info::workaround_no_varying_component_aliasing` (`WORKAROUND_NO_VARYING_COMPONENT_ALIASING`)

- **Limitation**: the NVIDIA OpenGL driver (620.x on Linux, RTX 5070 Laptop)
  fails to link a program whose stages pass two flat varyings at one location
  through component qualifiers (`layout(location = 7) flat out uint a;` and
  `layout(location = 7, component = 1) flat out uvec2 b;`), with "Type
  mismatch between variables ... matched by location". The generic forms of
  `standard.vert` / `standard.frag` pass `v_primitive_axes` beside
  `v_material_index` this way. Mesa (zink) links the same sources.
- **Device flag**: set in `gl_device.cpp` for `Vendor::Nvidia`.
- **Shader side**: the generic forms declare one `flat uvec3
  v_material_index_and_primitive_axes` at location 7 and name its `x` and
  `yz` `v_material_index` and `v_primitive_axes` with macros; every other
  driver keeps the two component-qualified varyings.
- **Reproduce**: start the OpenGL editor on `generic_then_specialized` without
  the flag; about half of the generic shaders fail to link and draw the error
  shader until their specialized variants publish.

### `Device_info::workaround_view_mipmap_generation_ignores_view_min_level` (C++ only)

- **Limitation**: the AMD OpenGL driver on Windows (Radeon 890M, driver
  32.0.32015.7029) ignores `TEXTURE_VIEW_MIN_LEVEL` in
  `glGenerateTextureMipmap()` on a texture view: it builds the view's levels
  from level 0 of the underlying storage, overwriting levels outside the view.
- **Device flag**: set in `gl_device.cpp` for `Vendor::Amd` on Windows (Mesa
  radeonsi on Linux also reports vendor "AMD" and is not affected).
- **C++ side**: `Blit_command_encoder::generate_mipmaps()` on a view builds the
  chain with one linear `glBlitNamedFramebuffer` per level and layer
  (`gl_blit_command_encoder.cpp`); textures that are not views, and every other
  driver, use `glGenerateTextureMipmap()`.
- **Tests**: `Gpu_test.generate_mipmaps_on_level_view` and
  `generate_mipmaps_on_array_layer_view_ignores_stale_scissor` fail on the
  affected driver without the flag.
- **Remove when**: the AMD Windows driver honours the view's min level.

### `Device_info::workaround_no_swapchain_present_scaling` (C++ only)

- **Limitation**: the NVIDIA Vulkan driver on Linux X11 (595.99.02, RTX 5070
  Laptop) fails inside `vkQueuePresentKHR` when a swapchain created with
  `VkSwapchainPresentScalingCreateInfoKHR` is presented after the window
  resized: it reports "Failed to initialize scaled swapchain images (-2)"
  through the debug messenger (an error, so the editor stops). The validation
  layer reports nothing for the same calls.
- **Device flag**: set in `vulkan_device_init.cpp` for
  `VK_DRIVER_ID_NVIDIA_PROPRIETARY` on Linux.
- **C++ side**: `Surface_impl::update_swapchain()` (`vulkan_surface.cpp`)
  leaves the present scaling create info out of the swapchain chain; a present
  after a resize returns out of date / suboptimal and the swapchain is
  recreated at the surface's `currentExtent`. Every other driver keeps present
  scaling.
- **Reproduce**: drag-resize the windowed editor's window on the affected
  driver without the flag; the error follows within a few seconds.
- **Remove when**: the NVIDIA Linux driver presents scaled swapchains without
  the error.

### `Device_info::workaround_debug_group_message_length_limit` (C++ only)

- **Limitation**: the NVIDIA OpenGL driver returns `GL_INVALID_VALUE` from
  `glPushDebugGroup` when the message is not shorter than
  `GL_MAX_DEBUG_MESSAGE_LENGTH`, also for a null-terminated message
  (https://developer.nvidia.com/bugs/6216668).
- **Device flag**: set in `gl_device.cpp` for `Vendor::Nvidia`.
- **C++ side**: `gl_scoped_debug_group.cpp` passes a length below the limit, so
  a long group name is cut.
- **Remove when**: the driver accepts the message.

### `Device_info::workaround_program_binding_lost_at_render_pass` (C++ only)

- **Limitation**: with the NVIDIA OpenGL driver the program has to be bound
  again after a render pass starts (https://developer.nvidia.com/bugs/5799090).
- **Device flag**: set in `gl_device.cpp` for `Vendor::Nvidia`.
- **C++ side**: `Render_pass_impl` (`gl_render_pass.cpp`) resets the shader
  stages state tracker when a pass starts, so the first draw binds its program
  again.
- **Remove when**: the bug is fixed.

### `Device_info::workaround_no_bindless_textures` (C++ only)

- **Limitation**: `GL_ARB_bindless_texture` is not used on the Intel OpenGL
  driver, although it reports the extension. The failure and the driver version
  are not recorded; the check dates from 2023.
- **Device flag**: set in `gl_device.cpp` for `Vendor::Intel`.
- **C++ side**: `Device_info::texture_heap_path` is `opengl_sampler_array`.
- **Remove when**: a run on an Intel OpenGL driver with bindless textures
  renders correctly.

### `Device_info::workaround_no_present_scaling_aspect_ratio_stretch` (C++ only)

- **Limitation**: `VK_PRESENT_SCALING_ASPECT_RATIO_STRETCH_BIT_KHR` does not
  work with the AMD Vulkan driver on Windows, although the surface reports it.
- **Device flag**: set in `vulkan_device_init.cpp` for `Vendor::Amd` on Windows.
- **C++ side**: `Surface_impl::update_swapchain()` (`vulkan_surface.cpp`) takes
  the next supported scaling (stretch, then one to one).

### `Device_info::workaround_device_address_memory_faults_under_capture` (C++ only)

- **Limitation**: with RenderDoc's capture layer in use, the AMD Vulkan driver
  on Windows faults on a GPU address after memory was allocated with
  `VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT`, which acceleration structures need.
- **Device flag**: set at physical device selection
  (`Device_impl::is_ray_tracing_blocked_by_capture_layer()`,
  `vulkan_device.cpp`) for AMD on Windows when `renderdoc_capture_support` is on
  and the device offers acceleration structures.
- **C++ side**: the ray tracing extensions stay off;
  `Device_info::ray_query_disabled_by_capture_layer` tells the user interface
  why.

### `Device_info::workaround_no_shader_draw_index` (C++ only)

- **Limitation**: MoltenVK reports `shaderDrawParameters`, but the Metal Shading
  Language has no draw index, so a shader that reads `gl_DrawID` does not
  compile.
- **Device flag**: set in `vulkan_device_init.cpp` for `VK_DRIVER_ID_MOLTENVK`.
- **C++ side**: `Device_info::emulate_multi_draw_indirect` is set: every draw is
  issued alone, with its index in a push constant.

### `WORKAROUND_NO_COMPUTE_STORAGE_IMAGE_READ`

- **Limitation**: Mesa KosmicKrisp (Vulkan-on-Metal, `VK_DRIVER_ID_MESA_KOSMICKRISP`)
  rejects `OpImageRead` from a storage image (`imageLoad` on a `uniform image2D`)
  at `vkCreateComputePipelines` with `VK_ERROR_INVALID_SHADER_NV`, even though the
  SPIR-V is spec-valid (`spirv-val` passes) and the same driver accepts
  `OpImageWrite`.
- **Device flag**: `Device_info::workaround_no_compute_storage_image_read`,
  set in `vulkan_device_init.cpp`.
- **Shader path**: read the source image as a `sampler2D` via `texelFetch`
  (`OpImageFetch`, which the driver accepts) instead of `imageLoad`. `texelFetch`
  is an unfiltered single-texel read, so the values are identical.
- **C++ side**: the consuming bind group binds the source as a
  `combined_image_sampler` (and the image is transitioned to
  `shader_read_only_optimal` before the dispatch) instead of a `storage_image`.
- **User**: `res/editor/shaders/sky_multiscatter_lut.comp` reading the sky
  transmittance LUT (`src/editor/renderers/sky_renderer.cpp`). The compute
  encoder gained `set_sampled_image()` for this (real on Vulkan; no-op on the
  other backends, which keep the storage-image path).
- **Remove when**: KosmicKrisp accepts storage-image reads in compute; then the
  detection in `vulkan_device_init.cpp` can be dropped and the `#else` /
  storage-image path becomes unconditional again.

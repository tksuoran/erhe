# HDR and wide-gamut window output

Status: in progress

The window's swapchain colorspace, the display's HDR state and the steps that
write the swapchain agree on one output encoding. Extends
`doc/erhe/graphics.md` "Surface output transfer", `doc/erhe/window.md`
"HDR state", `doc/erhe/imgui.md` "Output transfer",
`doc/editor/post_processing.md` "Output peak" and `doc/erhe/dataformat.md`
(the 10-bit formats).

## Requirements

- R1. The shader output of every pass that writes the window swapchain is
  linear Rec.709 where 1.0 is SDR white. The output stage maps it to what the
  swapchain holds: hardware sRGB encode (`_SRGB` format), shader sRGB encode
  (`_UNORM` format with `SRGB_NONLINEAR`), a scale by the SDR white level
  (`_SFLOAT` format with `EXTENDED_SRGB_LINEAR`, where 1.0 is 80 nits), or a
  Rec.2020 conversion and PQ encode (10-bit `_UNORM` with `HDR10_ST2084`).
- R2. The surface's colorspace, color format and the output encoding are
  public (`erhe::graphics::Surface::get_color_space()`,
  `erhe::graphics::Device::get_surface_color_format()`,
  `erhe::graphics::Device::get_surface_output_transfer()`).
- R3. A `_UNORM` swapchain with `SRGB_NONLINEAR`, and every HDR pair, is
  selected only for an application whose final pass applies the transfer
  (`Surface_create_info::shader_output_transfer`); the configured color bit
  depth picks between 8-bit sRGB and 10-bit UNORM. Only formats that
  round-trip through `erhe::dataformat::Format` are candidates, because
  pipelines take the swapchain format from it; both 10-bit channel orders
  have a `Format`.
- R4. The window reports its HDR state (`Window_hdr_state`: HDR enabled, SDR
  white level, HDR headroom) and calls a callback when it changes
  (`SDL_EVENT_WINDOW_HDR_STATE_CHANGED`).
- R5. The editor prefers an HDR swapchain when `window.json`
  `prefer_high_dynamic_range` is set and the window's display has HDR
  enabled, at startup and when the HDR state changes
  (`Surface::request_dynamic_range()`).
- R6. The post-processing tonemap of a viewport shown in the window maps to
  the display's peak relative to SDR white (the HDR headroom) when the
  swapchain is HDR (extended linear or PQ), and to 1.0 otherwise; image
  captures and viewports shown in a `Rendertarget_imgui_host` map to 1.0.
- R7. `Window_configuration::color_bit_depth` after window creation is the
  effective depth on OpenGL (read back from the SDL context; 8 with GLFW,
  whose context is always 8-bit sRGB capable) and the requested
  depth on the other backends, where the graphics backend picks the swapchain
  format.

## Steps

- S1 (done). Window HDR state, the HDR state callback, R7.
- S2 (done). `Surface_color_space`, `Output_transfer`, R2, R3; the OpenGL
  swapchain reports a 10-bit format when the context has 10 bits.
- S3 (done). ImGui output stage: `Imgui_output_transfer` in the draw block;
  `Window_imgui_host` derives it from the device and the window HDR state.
- S4 (done). Editor: `prefer_high_dynamic_range` in `window.json`,
  `shader_output_transfer` when the window is the only swapchain writer (no
  OpenXR mirror), the HDR callback passes the HDR headroom to
  post-processing and requests the dynamic range (S6), the startup status
  display encodes its clear and text colors.
- S5 (done). Post-processing output peak (R6).
- S6 (done). Run-time swapchain format switch: `Surface::request_dynamic_range()`;
  the Vulkan swapchain re-queries the formats and is recreated at the next
  frame begin; `Window_imgui_host` recreates its render pass on a format
  change.
- S7 (written, not compiled). Metal: `RGBA16Float` with
  `wantsExtendedDynamicRangeContent` and the extended linear sRGB colorspace
  on `CAMetalLayer` (both Metal backends), reported through
  `Surface::get_color_space()`; chosen at creation only. Build and run on a
  macOS machine.
- S8 (done). HDR10: `HDR10_ST2084` with the PQ encode and the Rec.709 to
  Rec.2020 conversion, `Output_transfer::pq`.
- S9 (done). `VK_EXT_hdr_metadata` for HDR swapchains.
- S10 (done). Vulkan screenshot readback of scRGB and HDR10 swapchains.
  Metal captures 8-bit layers only.
- S11. The OpenXR mirror window writes the swapchain with a blit, which
  applies no output transfer, so mirror mode keeps `shader_output_transfer`
  off. Depends on `doc/plans/xr.md` "Desktop mirror" (under OpenXR the
  Vulkan editor does not acquire the window swapchain): replace the blit by
  a fullscreen pass that samples the eye texture and applies the transfer,
  then enable `shader_output_transfer` in mirror mode. Needs a headset.
- S12 (done). `format_packed1010102_vec4_bgra_unorm`
  (`A2R10G10B10_UNORM_PACK32`); `format_packed1010102_vec4_unorm` maps to
  `A2B10G10R10_UNORM_PACK32` on Vulkan, as on OpenGL and Metal.

## Verification

State: on Linux X11 (Ubuntu 24.04, depth-24 root window, NVIDIA) the surface
offers only 8-bit SDR pairs; the windowed Vulkan Debug editor with the
validation layer selects `B8G8R8A8_SRGB` / `hardware_srgb`, reports HDR
disabled (white level 1, headroom 1, tonemap peak 1) and logs no validation
error. A build whose scoring was temporarily biased to `B8G8R8A8_UNORM`
selects `shader_srgb`; its `capture_screenshot` matches the `_SRGB` run in
the viewport and in mean brightness (within 1/255), differing only on
anti-aliased UI text edges (blending on encoded values). The OpenGL tree
compiles `erhe_graphics`, `erhe_window` and `erhe_imgui`. S6 - S10 and S12
are built and pass the SDR run (Intel Arc, Mesa: `B8G8R8A8_SRGB`,
`VK_EXT_hdr_metadata` enabled, no validation error); their HDR paths need a display stack that
offers HDR formats (Windows with HDR on, or Wayland with color management)
and are open, as is everything of S7.

- Build `editor` (Vulkan Debug) and the OpenGL tree's `erhe_graphics`,
  `erhe_imgui` and `erhe_window` objects.
- Run the editor windowed with the validation layer: the log names the
  selected surface format, colorspace and output transfer; no validation
  errors.
- `color_bit_depth: 10` on Vulkan selects a 10-bit UNORM format with shader
  encode where the surface offers one; the UI matches the 8-bit sRGB run.
- On a display with HDR enabled and `prefer_high_dynamic_range: true`: the
  scRGB pair (or HDR10 where only that is offered) is selected, the log
  shows "HDR metadata", the UI brightness matches the SDR run, highlights in
  a bright scene exceed SDR white and `capture_screenshot` matches the SDR
  run.
- Toggling HDR in the OS while the editor runs switches the swapchain
  ("Surface dynamic range request", a new selected format) without
  validation errors, and the viewport tonemap follows.
- A viewport moved into a `Rendertarget_imgui_host` tonemaps to 1.0.
- macOS (S7): with an EDR capable display the layer is `RGBA16Float`
  ("Metal layer: RGBA16Float, extended linear sRGB (EDR)").

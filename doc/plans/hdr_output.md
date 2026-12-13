# HDR and wide-gamut window output

Status: in progress
Harness: none stated; the session that resumes this plan assigns the coding model of each unit (`doc/agents/orchestration_harness.md`).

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
  (`Surface_create_info::shader_output_transfer`). 10-bit pairs (SDR and
  HDR10) come after every 8-bit and scRGB pair, because their transfer runs
  before blending (user decision 2026-12-02). Only formats that
  round-trip through `erhe::dataformat::Format` are candidates, because
  pipelines take the swapchain format from it; both 10-bit channel orders
  have a `Format`.
- R4. The window reports its HDR state (`Window_hdr_state`: HDR enabled, SDR
  white level, HDR headroom, OS SDR white level, potential headroom, whether
  the white level is absolute) and calls a callback when it
  changes (`SDL_EVENT_WINDOW_HDR_STATE_CHANGED`,
  `set_hdr_reference_white_nits()`).
- R8. With HDR enabled, SDR white is the editor's reference white
  (`window.json` `hdr_reference_white_nits`, default 203 nits, ITU-R
  BT.2408), editable live in the Settings window; 0 follows the OS SDR white
  level (user decision 2026-12-02: both behaviors, the erhe value as the
  default). macOS always follows the OS SDR white level, because EDR
  values are relative to it and not nit counts; the Settings window shows
  the value disabled there, with the reason as tooltip. The "Window HDR
  State" row below it shows the current and the potential headroom.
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
  depth on the other backends. The OpenGL SDL window requests a float
  framebuffer when `Window_configuration::prefer_high_dynamic_range` is set
  and the primary display has HDR on, else 8-bit sRGB capable.

## Steps

- S1 (done). Window HDR state, the HDR state callback, R7.
- S2 (done). `Surface_color_space`, `Output_transfer`, R2, R3; the OpenGL
  swapchain reports the format and colorspace of the default framebuffer
  the driver created (a float one is scRGB).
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
- S7 (done). Metal: `RGBA16Float` with
  `wantsExtendedDynamicRangeContent` and the extended linear sRGB colorspace
  on `CAMetalLayer` (both Metal backends), reported through
  `Surface::get_color_space()`; chosen at creation only. Screenshot readback
  of the `RGBA16Float` layer.
- S8 (done). HDR10: `HDR10_ST2084` with the PQ encode and the Rec.709 to
  Rec.2020 conversion, `Output_transfer::pq`.
- S9 (done). `VK_EXT_hdr_metadata` for HDR swapchains.
- S10 (done). Vulkan screenshot readback of scRGB and HDR10 swapchains.
- S11. The OpenXR mirror window writes the swapchain with a blit, which
  applies no output transfer, so mirror mode keeps `shader_output_transfer`
  off. Depends on `doc/plans/xr.md` "Desktop mirror" (under OpenXR the
  Vulkan editor does not acquire the window swapchain): replace the blit by
  a fullscreen pass that samples the eye texture and applies the transfer,
  then enable `shader_output_transfer` in mirror mode. Needs a headset.
- S12 (done). `format_packed1010102_vec4_bgra_unorm`
  (`A2R10G10B10_UNORM_PACK32`); `format_packed1010102_vec4_unorm` maps to
  `A2B10G10R10_UNORM_PACK32` on Vulkan, as on OpenGL and Metal.
- S14 (done). OpenGL pixel format from the HDR preference (R7): float only
  with HDR on at creation, which the AMD Windows driver keeps as scRGB when
  HDR is switched off later.
- S13 (done). Reference white (R8) applied in the window's HDR state, so
  ImGui, the tonemap headroom, the startup display, the HDR metadata and the
  screenshot readback all use it.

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
offers HDR formats (Windows with HDR on, or Wayland with color management).

On Windows 11 with HDR on (AMD, Dell U2725QE, SDR white level 2.25, HDR
headroom 3.6) the windowed Vulkan Debug editor with the validation layer
logs no validation error (BestPractices warnings only) in these runs:

- `color_bit_depth: 8`: `R8G8B8A8_SRGB` / `hardware_srgb`.
- `color_bit_depth: 10`: `A2B10G10R10_UNORM_PACK32` + `SRGB_NONLINEAR` /
  `shader_srgb`.
- `prefer_high_dynamic_range: true`: `R16G16B16A16_SFLOAT` +
  `EXTENDED_SRGB_LINEAR` / `extended_linear`, "HDR metadata: SDR white 180
  nits, peak 648.5 nits"; its `capture_screenshot` matches the 8-bit run in
  the UI (mean difference 0.004 / 255) and in the viewport.
- Toggling HDR in the OS while the HDR run is up switches to the 10-bit
  `SRGB_NONLINEAR` pair ("Surface dynamic range request: standard") and
  back to scRGB ("high", new HDR metadata), each frame encoded correctly.

The windowed OpenGL Debug editor on the same machine: `color_bit_depth: 10`
gets a float default framebuffer from the AMD driver ("Default framebuffer:
red 16 bits, float"), reported as `format_16_vec4_float` /
`extended_srgb_linear` / `extended_linear`; the user sees HDR on the
display, the UI matches the Vulkan 8-bit run (mean difference 0.04 / 255),
and the OS HDR toggle moves the tonemap headroom (1, then 3.5).
`color_bit_depth: 8` gets `format_8_vec4_srgb` / `hardware_srgb`. No GL
error in either run.

The 10-bit `shader_srgb` UI differed from the 8-bit and scRGB runs on
anti-aliased text (mean 2.4 / 255 over the UI), because ImGui blends on
encoded values on a `_UNORM` target; 10-bit pairs now come last (R3), and
`color_bit_depth: 10` selects `R8G8B8A8_SRGB`. Open: HDR on Linux (below),
HDR10 (selected only where nothing else is offered) and the
`Rendertarget_imgui_host` tonemap.

On macOS (Apple M4 Pro, built-in Liquid Retina XDR display) the windowed
Metal 4 and Metal 3 Debug editors with `prefer_high_dynamic_range: true` log
"Metal layer: RGBA16Float, extended linear sRGB (EDR)" and the
`extended_linear` output transfer. SDL reports the screen's EDR headroom,
which macOS raises from 1.2 to 16 over about a second once the EDR layer is
shown; the HDR state callback fires at each step and the viewport tonemap
peak follows it. `capture_screenshot` of the EDR runs matches the Metal 4
SDR run (`BGRA8Unorm_sRGB`, `hardware_srgb`, tonemap peak 1.0) in mean
brightness within 0.1/255, in the UI and in the viewport, with 0.2% of the
viewport pixels differing by more than 2/255. The HDR highlights themselves
are judged on the display; the capture clamps them to SDR white. The HDR
state line reports the potential headroom ("HDR headroom 5.093777
(potential 16)").

On Linux with HDR on (Ubuntu 26.04, GNOME 50 Wayland, Mesa 26.0 radeonsi /
RADV, Radeon 890M, Dell 27", SDL with its Wayland driver, Release trees
`build_ninja_linux` and `build_ninja_linux_vulkan`) neither backend
outputs HDR:

- The window reports "HDR enabled, SDR white level 2.5375, HDR headroom
  49.26". SDL's Wayland driver takes the headroom from the luminance range
  of the compositor's preferred image description (10000 nits over the 203
  nit reference, the PQ signal range) and ignores its target luminance, so
  the headroom is not the display's peak and the tonemap compresses almost
  nothing. The first log line of a run has also shown "OS 1.775".
- OpenGL, `prefer_high_dynamic_range: false`: `format_8_vec4_srgb` /
  `hardware_srgb`, the picture is right, no GL error.
- OpenGL, `prefer_high_dynamic_range: true`: "Default framebuffer: red 16
  bits, float", `format_16_vec4_float` / `extended_linear`, no GL error,
  and `capture_screenshot` matches the 8-bit run in the UI (mean
  difference 0.003 / 255). On the display the UI is too dark (user,
  2026-12-02): Mesa's Wayland EGL has float configs but no scRGB or PQ
  colorspace extension (`EGL_KHR_gl_colorspace` only), and SDL reads the
  compositor's color information without setting an image description on
  the window, so the compositor shows the linear values as sRGB encoded.
- Vulkan, `prefer_high_dynamic_range: true`: `B8G8R8A8_SRGB` /
  `SRGB_NONLINEAR` / `hardware_srgb`, an SDR picture. The Wayland surface
  offers no `EXTENDED_SRGB_LINEAR` pair. It offers `R16G16B16A16_SFLOAT`,
  both 10-bit formats and both 8-bit formats, each with `SRGB_NONLINEAR`,
  `BT709_LINEAR`, `BT709_NONLINEAR`, `BT2020_LINEAR`, `DISPLAY_P3_LINEAR`,
  `DISPLAY_P3_NONLINEAR`, `HDR10_ST2084` and `PASS_THROUGH`. The 10-bit
  HDR10 pair scores below every 8-bit pair (R3), and the float pairs with
  `BT709_LINEAR` and `HDR10_ST2084` have no output transfer.
- Mutter's `wp_color_manager_v1` (version 2) supports parametric image
  descriptions, `set_primaries`, `set_tf_power`, `set_luminances`, the
  named transfers gamma 2.2, bt1886, `ext_linear`, sRGB and `st2084_pq`,
  and the sRGB and BT.2020 primaries; it does not advertise
  `windows_scrgb`.

Open decisions (user):

- Vulkan on Wayland: add `R16G16B16A16_SFLOAT` + `BT709_LINEAR` as an HDR
  pair (linear Rec.709 in a float buffer). To verify first: which value
  Mesa and the compositor show as SDR white there (expected 1.0, where
  scRGB has the SDR white level), and what `capture_screenshot` reads back.
- OpenGL on Wayland: either `erhe::window` attaches an scRGB image
  description (sRGB primaries, `ext_linear`, luminances) to the SDL
  window's `wl_surface` through `wp_color_management_v1`, or the OpenGL
  window on Linux stays 8-bit sRGB (a float framebuffer is requested only
  where the platform presents it as scRGB).
- The headroom on Wayland: read the display's peak from the image
  description's target luminance (the same protocol) in place of SDL's
  value, for both backends.

- Build `editor` (Vulkan Debug) and the OpenGL tree's `erhe_graphics`,
  `erhe_imgui` and `erhe_window` objects.
- Run the editor windowed with the validation layer: the log names the
  selected surface format, colorspace and output transfer; no validation
  errors.
- `color_bit_depth: 10` on Vulkan still selects the 8-bit `_SRGB` pair.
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
  ("Metal layer: RGBA16Float, extended linear sRGB (EDR)"), and
  `capture_screenshot` matches the SDR run.

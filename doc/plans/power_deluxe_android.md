# Power Deluxe on Android tablets

Status: in progress

Extends `doc/power_deluxe.md` (the game) and `doc/android.md` (the Android build, which
packages the editor for Quest today). Power Deluxe gets an Android package for tablets with a
touch interface; phones are outside the first version and iOS follows later ("iOS").
What is built is named in "Steps".

Where to read: "Rulings" and "Open decisions" first, "Graphics" for the recommendation,
"Touch interface drafts" for the pictures to draw, "Steps" and "Harness" for the work.
"Inventory" holds the evidence and is needed only to check a statement.

## Rulings

- U1 (user, 2026-12-26): tablets first, iOS later; the touch interface is prototyped on
  desktop; the user sees a few draft pictures of touch interface alternatives before any
  interface code is written.
- U2 (user, 2026-12-26, "ok to raise low spec to this device"): the minimum target is the
  attached tablet ("Floor"). It replaces the earlier floor of OpenGL ES 3.0 and
  Vulkan 1.0. Going lower later costs, for ES 3.0, storage-buffer-free paths of the ImGui
  and text renderers and constant-index samplers, and for Vulkan 1.0 `VkRenderPass`
  version 1, fences in place of timeline semaphores and SPIR-V 1.0.
- U3 (user, 2026-12-26): the graphics work is a subset of `erhe::graphics` that is
  sufficient for power_deluxe; its form is worked out in "Graphics".
- U4 (user, 2026-12-26, after the drafts A - D): the interface has a button for a move in
  each of the six directions and buttons for the previous and the next unit, and it shows
  unit information such as hit points and move points.

- U5 (user, 2026-12-26): the interface is draft I ("Third round") with the orders O5. This
  settles D1.
- U6 (user, 2026-12-26, "ok" to these defaults): Vulkan alone in the first version (D2),
  Android 10, API 29, or newer (D4), arm64 only (D5), an APK for sideloading first (D6), no
  map editor and no type editors (D8), landscape only (D9). "We can keep type editors out
  of scope."
- U7 (user, 2026-12-26, after playing draft I on the tablet): no More button and no command
  behind one. The commands of a unit stand around the direction buttons, with a wider gap
  between the two groups than inside them. Skip stands between Previous and Next, and
  these two get smaller. This replaces the commands row of "Third round" and the Skip in
  the center of O5.
- U8 (user, 2026-12-26): End Turn stands in the top bar, at its right end, and the panel
  gets its height.
- U9 (user, 2026-12-26): "Use hexagonal shape for all buttons, add color coding as
  keyboard / help manual used". The directions are the inner ring of a honeycomb and the
  commands its outer ring of twelve places, further out (U7); buttons that are wider than
  high are hexagons stretched in width. The colors are those of the groups in the Help
  window, so a possible move is yellow and not green as in O5; an attack stays red and a
  blocked direction grey.
- U10 (user, 2026-12-26, after playing the panel of U7 - U9: "The UI is pretty good now"):
  the buttons that build show the terrain hex that they make, a bit dimmed; the direction
  buttons show the terrain of their hex, dimmed, with the arrow moved inwards so that it
  points at the hex; End Turn stands at the top left and not at the right (this replaces
  the place of U8); the middle column of the products is offset by half a cell, and Skip
  is offset upwards, so that both follow a hex pattern.
  Added the same day: "direction buttons should also show the units the target has, if
  enemy the button shall have red coloring", also when the enemy can not be attacked now.
- U11 (user, 2026-12-26): "Move the command buttons up so the move buttons are closer to
  center of the side panel"; End Turn stands in the bottom left corner of the side panel
  (this replaces its place in U8 and U10).
- U12 (user, 2026-12-26, after playing on a phone): "The move buttons needs to be bigger"; End Turn gets
  smaller so that it fits in the corner while Field touches the bottom of the display; no top bar, the map
  has that area with the menu button on top of it, and turn, player and technology are on the Game tab;
  the tabs and Prev, Skip and Next are more compact (40 dp, below the 48 dp of the other buttons); the
  products have background colors by move type. It replaces the sizes of U7 to U11.
- U13 (user, 2026-12-27): Prev and Next of the units include the cities that are idle; a city can pause for
  1, 2 or 3 turns to be repaired, without losing the progress of its product (rule R29 in
  `doc/power_deluxe.md`); a tap on the unit in the middle of the move buttons centers the map on it; the
  largest zoom shows the height of 6 hexes.
- U14 (user, 2026-12-27): the attack and defense values are not shown in the side panel, where they did not
  fit; the buttons Units and Cities stand to the left of the tabs, "so that the side panel sort of expands
  to left only on the top button row", and no longer on the Game tab.
- U15 (user, 2026-12-27): "Make the next / prev buttons always iterate through units only, and cities whish
  are done with product/pause", also on the City tab; the Units and Cities tables have Back in the line of
  their headers, so that no height is wasted; the Cities table changes the product and the pause in the row.
- U16 (user, 2026-12-27): "I dont see a way to copy / shate invitation on the android app": every lobby has
  Copy Invitation and Share Invitation, and the clipboard works on Android.
- U17 (user, 2026-12-27): "When city is captured, it should show the city page, where production can be
  selected": the City tab opens when the selected unit becomes the city.
- U18 (user, 2026-12-27): the move buttons are "tinted to orange red when target hex has a change to cause
  terraim damage, abd purple when it would risk unit loss due to out of fuel"; after a look at it: "Apply color
  to putline and arrow", so the terrain keeps its colors.
- U19 (user, 2026-12-27, after the tablet had lost its Wi-Fi): "Game should probably show a dialog or message
  when there is no network connection": Join Game and the Disconnected question say it.
- U20 (approved by the user, 2026-12-27): hosting goes on in the background, with a notification.
- U21 (user, 2026-12-27): "Can we add scan for hosts in lan?": Join Game lists the open lobbies of the network.
- U22 (user, 2026-12-27): "Support portrait layout and rotation, side panel becomes bottom panel. Also add slight
  haptic feedback for ui buttons". It replaces "landscape only" (D9).
- U23 (user, 2026-12-27): the "thin black text" on yellow buttons "can be a bit hard to read": it is semibold. That was "still not visible enough": these buttons are "darker amber" with "light yellow" text.
- U24 (user, 2026-12-27): on an upright phone the "bottom pane needs to be less tall", with a "more compact" info area and lower tabs; the "bottom right corner shall not be used as it is hard to reach with thumb", so Skip is "left from Hide". And "try some other colors" for End Turn: the user had a sheet of eight and chose cyan (U25).
- U25 (user, 2026-12-27): "cyan buttons with white / light cyan text"; in portrait End Turn is in the "top right corner" of the display, "over map like hamburger menu", and Skip in the "bottom left corner" of the panel, in place of left of Hide.
- U26 (user, 2026-12-27): "The unit info area must not have scrolling" (upright phone): what does not fit is behind a button that goes through the units of the hex, one that stops a move, and the whole panel for the choice of Load.
- U27 (user, 2026-12-27): Settings "should have vibration enable/disable and strength"; on the tablet "both duration and strength could be less", on the phone none was noticed: its touch feedback is off in the system. The vibration is that of a game, which this does not turn off: "in-app setting will be enough for users", so the page needs no hint and no way to the settings of the device.
- U28 (user, 2026-12-27): End Turn over the map has the "same size as hamburger menu button", and both are "higher up closer to display corners". Next "really visits cities that complete production", also when the product goes on; Skip and Prev "the same".
- U29 (user, 2026-12-27, after trying both devices): End Turn "needs more consistent location": it is "right of the hamburger menu button in all layouts". This replaces the places of U11 and U25. The corner buttons, the vibration, Next / Skip / Prev and hosting in the background are "ok".
- U30 (user, 2026-12-27): Join Game "has confusing ui, 3 buttons: Connect, Join, Rejoin". The user approved one list of games with Join for all, and the fields behind Enter Address.
- U31 (user, 2026-12-27): the notice of the recap "covers map area with a message box. Instead show the reports page in side/bottom panel".
- U32 (user, 2026-12-27): "The report message texts should not have background nor rectangle."
- U33 (user, 2026-12-27): portrait has "only command buttons that apply to unit": those that are not possible now have none. No command is "straight to left or right" of the middle of the move buttons, where Prev and Next are, nor "straight up or down" from it; commands are "above new prev and next buttons". It replaces the place of Skip of U25: it is below Prev.
- U34 (user, 2026-12-27): in portrait the buttons are "neighbors to move buttons" and balanced "to all available slots": Sentry beside a move button, Disband on the right, Go To and Demolish down and "towards center", in the notches.
- U35 (user, 2026-12-27), portrait: "no buttons more up than move north", none "more down than disband"; Road at the north east of the move button north east, Disband at the south east of the place that Road had, Skip two places south west of the move button south west. Disband has a "red outline and dark red background". It replaces the places of U34 that differ.
- U36 (user, 2026-12-27), portrait: Skip, Go To, Demolish and Disband are "aligned vertically", in one row. "Fill free slots closer to move buttons before using slots further away (skip and disband have fixed slots)."
- U37 (user, 2026-12-27), portrait: the slots beside the north and south buttons are placed "so that the corners join neatly", and those further away align with them.
- U38 (user, 2026-12-27), in all layouts: Sentry and Go To have fixed slots, "sentry nw from move nw, goto sw from sw", and Disband is at the "bottom right of the panel". Go To leaves the row of U36.
- U39 (user, 2026-12-27): "Try to keep different layouts similar button locations where possible." The panel at the right has Skip in the lower left corner, and each command at the side and height that it has on an upright screen; it still shows those that are not possible, in grey.
- U40 (user, 2026-12-27), portrait: Prev is "sw of sentry and same regular hexagon shape", Next is its mirror image, and the buttons keep their "locations, minimizing moving them around". Each command has one fixed place, Plain and Field those that Prev and Next had. It replaces the free slots of U36.
- U41 (user, 2026-12-27), in all layouts: "Place Capture between sentry and go to". Plain shares that place in portrait and has the old one of Capture in the ring.
- U42 (user, 2026-12-29): "Change APK Unique Package Name / applicationId to
  com.neuresten.hextiles. Ensure Target API Level, it should be at least Android 16 / API level 36.
  Ensure APK debuggable is false in release build. Ensure versionCode and versionName are set."
  This settles the application id of D10.
- U43 (user, 2026-12-29): the earlier name conflicts with an app of the Play store; "Rename
  hextiles to power_deluxe, app name "Power Deluxe". Change all references".
- U44 (user, 2026-12-29): "On Android, there shall be no message functionality, no sending, no
  receiving, nothing about messages in UI or in manual. When player turn starts, show a dialog that
  user has to confirm "Your turn" "Ok", before showing any reports."
- U45 (user, 2026-12-29): "On android, disable user names, the player names shall be hard coded to
  the color (white, yellow, red, blue)." The seats have the colors of their units, which are white,
  yellow, blue and red in this order.
- U46 (user, 2026-12-29): "The your turn dialog should state which turn it is, and it should summarize
  reports that follow: How many units were attacked, lost, and produced, how many enemy units were
  seen for each player".
- U47 (user, 2026-12-30): "In portrait layout the disabled buttons are not shown at all". A portrait
  screen shows them in grey too.

## Floor

The reference device is a Lenovo TB328XU: Android 12 (API 31), arm64-v8a, 3.6 GB,
Mali-G52 (driver r34p0), 1200 x 1920 pixels at density 240, which is 1280 x 800 dp in
landscape with 1.5 pixels per dp, ten touch points.

| | Floor | The device reports |
|---|---|---|
| OpenGL ES | 3.2 core | 3.2; `GL_EXT_buffer_storage`, `GL_EXT_disjoint_timer_query`, `GL_EXT_sRGB_write_control`; EGL: `EGL_KHR_gl_colorspace`, `EGL_KHR_surfaceless_context`. Absent: `GL_EXT_clip_cull_distance`, `GL_EXT_clip_control`, `GL_EXT_multi_draw_indirect`, `GL_EXT_base_instance` |
| Vulkan | 1.1 core | 1.1.191; `VK_KHR_timeline_semaphore`, `VK_KHR_create_renderpass2`, `VK_EXT_host_query_reset`, `VK_KHR_shader_draw_parameters`. Absent: `VK_KHR_synchronization2`, `VK_EXT_descriptor_indexing`, `VK_KHR_push_descriptor`, `VK_KHR_draw_indirect_count`, `VK_KHR_dynamic_rendering` |
| Vulkan features | | true: `shaderSampledImageArrayDynamicIndexing`, `fullDrawIndexUint32`, `drawIndirectFirstInstance`, `fragmentStoresAndAtomics`. false: `shaderClipDistance`, `multiDrawIndirect`, `vertexPipelineStoresAndAtomics` |
| Vulkan limits | | `maxImageDimension2D` 16384, `maxPerStageDescriptorSamplers` 128, `maxPerStageDescriptorStorageBuffers` 35, `maxBoundDescriptorSets` 4 |

The floor is the core version plus the extensions of "Graphics" G3 marked "required".
An extension the device has is used only as G3 says, and G3 says what happens on a
device of the same versions that lacks it. A run on this tablet shows that the floor
works; the desktop checks of G5 give the faster loop and catch use of anything above it.

## Open decisions

D1, D2, D4, D5, D6, D8 (the editors) and D9 are settled by U5 and U6; their text is kept for the
reasons. D3 waits for the E steps. D7, D10, D11 and the rest of D8 were not put to the user one by
one: the work uses the recommendations, and the user may change them.

- D1. Which touch interface alternative ("Touch interface drafts", E - I; A - D predate U4) and which way to
  give orders (O1 - O5, which can be combined with any layout). Gates the U steps. Settled:
  I with O5 (U5).
- D2. Whether the first version ships both graphics APIs. The tablet runs both.
  Recommendation: Vulkan alone first, ES 3.2 as the second phase (the E steps), because
  the Vulkan path already has the Android surface, rotation and life cycle code, runs
  headless (so `power_deluxe_verify.py` covers it) and can be developed on the Mac, and its
  missing pieces are a plan that exists (`vulkan_texture_heap_sampler_array.md`); the ES
  path has none of the four. What ES adds is reach: of all active Android devices 94.6 %
  report ES 3.2 and 87.3 % Vulkan 1.1 or higher (Android distribution dashboard, data of
  November 2025), and a second driver when a device's Vulkan driver is bad.
- D3. With both APIs in one package: which is the default on a device that has both.
  Recommendation: Vulkan, falling back to ES when the Vulkan device is refused (G4), with
  a setting to force either.
- D4. Minimum Android version. Recommendation: API 29 (Android 10, the first release
  whose new devices must have Vulkan 1.1), checked on API 31 only. Needs step P1 either
  way: the build is API 33 today because of Geogram, above the tablet.
- D5. ABIs. Recommendation: `arm64-v8a` only, `x86_64` added in debug builds for the
  emulator. `armeabi-v7a` costs a vcpkg triplet for OpenSSL and a 32-bit test device.
- D6. Distribution. Recommendation: an APK for sideloading attached to the GitHub
  release first; Google Play later. Play needs target API 36 (required for new apps since
  2026-08-31), a release key, an app bundle, and at target API 37 the run-time permission
  `ACCESS_LOCAL_NETWORK` for every game in a local network.
- D7. A host whose app goes to the background keeps the game running with a foreground
  service (approved 2026-12-27; `doc/power_deluxe.md` "In the background").
- D8. Left out of the tablet version (recommendation): the map editor and "Map from the
  Map Editor", the map generator window, the type editors, the Developer menu, docking,
  the Battle Oracle matrix (the odds of an attack stay), "Open to the Internet" by UPnP
  or NAT-PMP (manual forwarding stays), observing and the Replay window. Kept: hosting
  with bots, joining, continuing, messages, recap, settings.
- D9. Orientation. Landscape only at first; since ruling U22 both.
- D10. Application id and name: `com.neuresten.power_deluxe` (U42, U43), "Power Deluxe".
- D11. `doc/plans/vulkan_texture_heap_sampler_array.md` plans the same Vulkan work for
  the editor on Mali-G52. Recommendation: the K steps here are its build order steps
  1 - 5, done once, with power_deluxe as the first program checked; that plan is updated by
  step K1 and keeps the editor's device run and the paging.

## Graphics

### G1. The form: capability paths in the existing backends

Recommendation: the subset is a closed list of capabilities that `Device_info` reports
and that the two existing backends fall back from, selected at run time by the device,
with no new library and no new backend directory. For Vulkan this is the `vulkan`
backend with five fallbacks (G2). For ES 3.2 it is the `gl` backend built against an
ES 3.2 function set, with direct state access emulated below it (G2).

Reasons, from the source:

- A separate library with the interface of `erhe::graphics` has to carry what power_deluxe
  reaches through `erhe::imgui`, `erhe::renderer` and `erhe::rendergraph`: 24 backend
  classes (`null/` is 2,957 lines of stubs for them) and a front end of 26,000 lines that
  those libraries compile against. A second implementation of that is a fork to maintain.
- A forked `vulkan10`-style backend would copy the parts that are already right on
  Android and took device time to get right: surface re-creation, pre-rotation,
  `VK_ERROR_SURFACE_LOST_KHR` (`vulkan_surface.cpp`, `vulkan_swapchain.cpp`).
- At this floor the gaps are short lists (G2). Power Deluxe uses no compute, geometry
  shader, depth, MSAA, mipmap or cube map ("Inventory"), so nothing else is touched.
- Every fallback is chosen by a device feature and can be forced on a desktop driver, so
  the editor and the desktop programs keep their paths and the new ones are tested
  without the tablet (G5).
- The Vulkan fallbacks are wanted anyway (D11).

Rejected for ES: a new `gles/` backend forked from `null/`. It would repeat most of
`gl/` (13,800 lines), since ES 3.2 has storage buffers, compute, base vertex, debug
output and indirect draws in core; what it lacks is direct state access, and that is
one layer (G2 "ES").

### G2. The gaps and how each closes

Vulkan (`src/erhe/graphics/erhe_graphics/vulkan/`):

| Gap on the floor | Today | Closed by |
|---|---|---|
| Instance and VMA ask for 1.3; 1.2 and 1.3 feature structs are chained always; glslang targets Vulkan 1.3, SPIR-V 1.6 (`vulkan_device_init.cpp:448,1749,1788,1983`, `glsl_to_spirv.cpp:101-109`) | no version check | K1: version = min(config maximum, device), with a loader of 1.1 or newer; structs by version, extension structs below 1.2; SPIR-V 1.3 for a 1.1 device; a refused device is a result with reasons, not an abort (G4 needs it) |
| No descriptor indexing: three features abort (`vulkan_device_init.cpp:1723-1729`) | abort | K2: `Texture_heap_path::vulkan_sampler_array`, a bounded sampler array written in full, as designed in `vulkan_texture_heap_sampler_array.md` "Design" 1 - 2. Power Deluxe needs 2 (tiles), 3 (zoom), 1 (text) slots and ImGui already starts a new batch when the heap is full (`imgui_renderer.cpp:1476-1522`) |
| No `synchronization2` (`vulkan_device_init.cpp:1445`; 8 `vkCmdPipelineBarrier2`, 2 `vkQueueSubmit2`) | abort | K3: lowering to `vkCmdPipelineBarrier` and `vkQueueSubmit` with `VkTimelineSemaphoreSubmitInfo` |
| No `multiDrawIndirect` | a loop of indirect draws with the draw id in a push constant (`vulkan_render_command_encoder.cpp:883-901`) | nothing; the check of K7 covers it |

ES (`src/erhe/graphics/erhe_graphics/gl/`, `src/erhe/gl/`, `src/erhe/window/`):

| Gap on the floor | Today | Closed by |
|---|---|---|
| No direct state access (about 137 call sites, `glCreate*`, `glNamed*`, `glTexture*`, `glVertexArray*`) | OpenGL 4.5 is asserted (`gl_device.cpp:253`) | E2: `generate_sources.py` emits the ES 3.2 function set (`gl.xml` has it; the filter is at `:356-368`) and, for that build only, the direct state access functions implemented over bind-to-edit on targets that drawing does not use (buffers on `GL_COPY_WRITE_BUFFER`, textures on a reserved unit, the vertex array and framebuffer restored). The backend's call sites stay as they are |
| SDL is built with `SDL_OPENGLES OFF` (`CMakeLists.txt:909`); the window asks for a desktop core context (`sdl_window.cpp:909-954`) | no ES context | E2: build option, ES 3.2 context |
| `#version N core`, no `precision`, implicit int to uint conversions (`shader_stages_create_info.cpp:257`, `text.vert:19-21`) | desktop GLSL | E3: `#version 320 es` with default precisions; ESSL 3.20 has `layout(binding)`, locations on varyings, storage blocks, `unpackUnorm4x8` and sampler arrays indexed as today |
| No `glClipControl` | called always (`gl_device.cpp:761`) | E3: the conventions report a lower-left origin, which power_deluxe handles (`zoom_renderer.cpp:209`, `map_window.cpp:957`), and a depth range of -1 to 1, which nothing of power_deluxe tests against |
| No multi-draw indirect, no base instance, no `glGetBufferSubData` | the emulation reads the commands back and draws with a base instance (`gl_render_command_encoder.cpp:244-290`) | E3: the commands are kept on the CPU side and the record index is a uniform (`Record_indexing::draw_position`) |
| No bindless textures, no `glBindTextures` | sampler array path exists (`gl_texture_heap.cpp:341`) | E3: a loop of binds |
| No `gl_ClipDistance` | as Vulkan | K5 |
| Persistent mapping is an extension | chosen by `use_persistent_buffers`; the path without it exists (`ring_buffer.cpp:75-83`) | nothing new |
| Storage blocks in vertex and fragment shaders: the plan believes ES 3.2 guarantees none outside compute (not confirmed) | used by text and ImGui | E3 reads the two limits at device creation and refuses the ES device with the reason when they are too low; the tablet's values are read in E2 |
| sRGB window framebuffer | `GL_FRAMEBUFFER_SRGB` (`gl_device.cpp:798`) | E3: `EGL_KHR_gl_colorspace`; without it the last pass encodes in the fragment shader and blends encoded values |
| No context without a window (`sdl_window.cpp:718-722`); no rebuild after a lost context (`gl_device.cpp:1465`) | Vulkan and Metal only | E4: headless on a hidden window with the emulated swapchain; E5: everything that owns GPU objects is created again |
| The map has not run on OpenGL since it is drawn in two passes (`doc/plans/open_items/power_deluxe.md`) | unknown | E1, first |

### G3. Extensions

| Extension | At the floor | Use | Without it |
|---|---|---|---|
| `VK_KHR_swapchain`, `VK_KHR_surface`, `VK_KHR_android_surface` | required by Android | presentation | no Vulkan |
| `VK_KHR_timeline_semaphore` | extension (core 1.2), required | frame synchronization | the Vulkan device is refused (G4) |
| `VK_KHR_create_renderpass2` | extension (core 1.2), required | every render pass | refused |
| feature `shaderSampledImageArrayDynamicIndexing` | optional 1.0 feature, required | the sampler array heap | refused |
| `VK_KHR_maintenance1`, `*2` queries | core 1.1 | negative viewport, feature queries | - |
| `VK_KHR_synchronization2`, `VK_EXT_descriptor_indexing`, `VK_KHR_push_descriptor`, features `shaderClipDistance`, `multiDrawIndirect` | optional | the paths of today | the fallbacks of G2 |
| `VK_EXT_host_query_reset`, calibrated timestamps | optional | GPU times in the Performance window | no GPU times |
| `GL_KHR_debug`, base vertex, storage buffers, indirect draws | core ES 3.2 | labels, ImGui draws | - |
| `GL_EXT_buffer_storage` | optional | persistently mapped ring buffers | the copy path |
| `GL_EXT_disjoint_timer_query` | optional | GPU times | no GPU times |
| `EGL_KHR_gl_colorspace` | optional | sRGB window framebuffer | shader encoding (G2) |
| `EGL_KHR_surfaceless_context` | not used | | |

Every optional row has a switch that turns it off on a driver that has it (G5).

### G4. Selection

- Build time: `ERHE_GRAPHICS_API` keeps its values. `vulkan` covers the floor by the
  run-time paths. ES is `opengl` with a new option `ERHE_OPENGL_ES=ON`, which selects the
  ES function set, the emulation layer and the ES context; it is OFF everywhere except
  the power_deluxe ES builds, so no desktop build compiles a changed line outside the
  `#if` branches of E3. Two backends can not be linked into one binary: they define the
  same class names and the front end picks one header set (`buffer.cpp:4-15`).
- Run time, inside Vulkan: K1 chooses the paths from the device and logs each with the
  feature it came from.
- Run time, Vulkan or ES (only with D2 = both): the package holds two shared libraries,
  the same program built twice. The activity names the one to load before any native
  code runs (`ErheActivity.getLibraries()`): the forced one of the setting, else Vulkan
  when the package manager reports `android.hardware.vulkan.version` 1.1 or higher, else
  ES. A Vulkan start that K1 refuses writes the reasons to a file and restarts the
  activity, which then loads ES and shows the reasons in Settings. The file is removed
  when the version of the system changes.

### G5. Checks before a device

| Check | What it shows | Where |
|---|---|---|
| `vulkan.max_api_version` 1.1 (config, environment `ERHE_VULKAN_MAX_API_VERSION`) with the validation layer | a use of 1.2 or 1.3 without its extension is a validation error (seen in K1 for a descriptor set layout flag) | Mac (KosmicKrisp), Linux (lavapipe, CI) |
| `ERHE_VULKAN_DISABLE=<list>` over the optional rows of G3, with the floor's list as the named set `floor` | every fallback of G2 runs on a full driver | same |
| `scripts/power_deluxe_verify.py --only-zoom --only-tileset --only-game` with the two settings above | the map is right through the fallbacks (the zoom group computes every pixel) | same |
| `VK_LAYER_KHRONOS_profiles` with a profile made from the tablet's report | the device as the application sees it; with `doc/reference/tb328xu_vulkan_profile.json` it reports Vulkan 1.1 and gives the reasons that the tablet would give | Mac, Linux |
| An ES 3.2 context on Mesa; the wrappers hold only ES 3.2 core and the G3 extensions, and `#version 320 es` rejects anything else in a shader | use above ES 3.2 does not compile; ES 3.2 is the newest ES, so a driver can not return a higher one | Linux |
| `ERHE_GL_DISABLE=<list>` over the optional ES rows | the paths without the extensions | Linux |

The Mac has no ES 3.2 loop (OpenGL is not built on Apple; ANGLE's ES level on Metal was
not checked), so ES work runs on the Linux machine and on the tablet.

## Android package

The Gradle project, the program files and the application option are built
(`doc/android.md` "The application", "Power Deluxe package"). Left:

- With both APIs in the package (D2), the manifest names `android.hardware.vulkan.version`
  and `glEsVersion` 0x00030002 as not required.
- Life cycle: `Context_window` already reports pause and a dirty swapchain
  (`sdl_window.cpp:360-376`); power_deluxe calls none of it. On pause: stop drawing and the
  sound device, keep the sockets. On resume: `recreate_surface_for_new_window()`, start
  the sound, and rejoin when the connection died. A hosted game is recorded as it runs,
  so a killed process continues from Continue Game. `SDL_EVENT_TERMINATING` and
  `SDL_EVENT_LOW_MEMORY` are handled nowhere; power_deluxe flushes its stores on the first.
- Power: active frames are drawn at the display rate today. On a battery the map is
  drawn on input, animation, a network event or a change of the view, and the loop waits
  in `poll_events()` otherwise (the mechanism of "Frame rate and power saving").
- Network: `erhe::net` has its Android branch; `port_mapping.*` is excluded there while
  `power_deluxe_net` includes it (`internet_port.hpp:3`), so Android gets a mapper that
  reports "not available". `get_local_addresses()` is compiled for Android. Even a game
  against bots listens on a socket, on the loopback address.
- Sound: miniaudio is added to the Android build (`src/CMakeLists.txt:52`); never
  compiled there.
- Size (`doc/android.md` "Package size"): 22.5 MB. Can take more off, not decided: a compressed
  library (the APK about 11 MB, more space when installed), a subset of the icon font (0.6 MB),
  SPIR-V compiled at build time in place of glslang and SPIRV-Tools, no Basis transcoder.
  Two libraries with D2 = both add to it.
- Paths of the build machine that OpenSSL holds (`doc/android.md` "Power Deluxe package"):
  a package to publish is built where they may be read, or vcpkg gets a port of OpenSSL
  that leaves them out.
- 16 KB pages: NDK r28 aligns by default, which the project uses.

## Touch

### Input

`erhe::window` has no touch events and the ImGui host feeds no mouse source; SDL turns
the first finger into the left button, which is all that works today. The plan:

- `Input_event` gets finger down, move and up with the finger id and position, and SDL's
  synthetic mouse events are turned off for touch. The ImGui host turns the first finger
  into the ImGui mouse with `ImGuiMouseSource_TouchScreen` and clears the position when
  it lifts, so nothing stays hovered.
- A gesture recognizer (`erhe::window`) makes tap, long press (0.5 s), drag and pinch
  from the fingers that ImGui did not take; the map consumes those.
- Desktop: `power_deluxe --touch` runs the touch interface with the mouse as one finger
  (left button; the right button and the keys do nothing, so a missing touch way shows),
  the wheel as a pinch, and `--tablet 1280x800@1.5` for the window size and scale.
  Real touch screens on Windows and Linux send the same finger events.
- `Script_input` gets tap, long press, drag and pinch steps and `power_deluxe_verify.py` a
  group `--only-touch`; the `view` summary gets the rectangles of the items, so the
  group checks that every item is at least 48 dp.
- Sizes are given in dp: `dp(x)` = x times the display scale times the user's scale.
  The existing `scaled()` is written for a 24 pixel font, which is 16 dp on the tablet.
  The style padding is fixed pixels today (`imgui_renderer.cpp:802-806`) and follows dp.
- Traps to fix on the way: a tap whose down and up arrive in one frame is lost
  (`ConfigInputTrickleEventQueue` is off, `imgui_renderer.cpp:795`); text of 32 bytes or
  more in one event aborts (`sdl_window.cpp:1718`); a text field under the on-screen
  keyboard stays there; ImGui has no scrolling by dragging the content.

### Every action and its touch way

Common to all alternatives; what differs is O (orders), named per alternative below.

| Action | Today | Touch |
|---|---|---|
| Pan | right drag, W A S D | one-finger drag |
| Zoom | wheel, `,` `.` | pinch around its middle; double tap steps to the next whole zoom |
| First zoom | 3 | 4 times the display scale: a hex of 56 x 48 dp, 29 x 16 hexes on the tablet |
| Select hex, unit, city; cycle a stack | left click, again | tap, again |
| Hex info, terrain and fuel risk | hover | long press: a card that stays until the next tap |
| Attack odds | hover an enemy | part of the order (O) before it is sent |
| Move, attack, fire, unload, go-to, cancel | right click by target | O |
| Fire at any hex, demolish | Shift + right click | an order "Fire At" / "Demolish" that arms a target mode, as Demolish does today (`game.cpp:120-124`) |
| Move by direction | U I O J K L and others | six direction buttons (U4, O5) |
| Skip, Sentry, Hide, Dive, Build, Disband, Capture, Load | buttons, keys | buttons of at least 48 dp |
| Next, previous unit | arrow keys, buttons | buttons |
| City product | combo | a grid of products, each with image, name, turns, kept progress |
| Rename a city, messages, names, addresses | text fields | the same with the on-screen keyboard; the field moves above it |
| End Turn and its question | button, modal | button, modal |
| Reports, recap | window | panel or sheet; tap a report to go to its place |
| Grid, marks, health bars and other view options | G, View menu | Settings page |
| Why a button is disabled, what a setting means | tooltip | a line of text under the item; tooltips that only name a key go |
| Numbers of Host Game | drag widgets, Ctrl + click to type | stepper: minus, value, plus |

### Windows

- Kept with the touch style, as full pages in place of floating windows: Menu, Host
  Game, Join Game, Continue Game, Settings, Messages.
- Laid out anew by D1: Game, Selection, Reports, Hex Info (the four of play).
- Reduced: Units and Cities become lists with rows of 56 dp and the columns name, place,
  state (Units) or product, turns (Cities), in place of tables of 13 and 9 columns.
- Replaced: Help (a picture of a keyboard) by a page of the gestures; the menu bar and
  the status line of hints by the Menu and Settings pages.
- Left out: D8.

The desktop interface stays as it is; `Ui_mode` (desktop, touch) chooses at start, by
`--touch`, by the platform, or by the setting.

## Touch interface drafts

The pictures are drawn (2026-12-26) and wait for the user's choice (D1); they are kept
outside the repository. Every alternative is drawn on the tablet's landscape screen,
1280 x 800 dp, full screen without system bars; positions are x, y of the top left
corner. Common to all: targets at least 48 dp with 8 dp between them, body text 16 dp,
titles 20 dp, the map at the first zoom of the table above, a selected unit with yellow
corners, hexes in reach tinted green, attack targets with a red border, as today.

The situation of every picture: turn 12, the player is red. A red Panzer in the middle of
the map with 2 of 3.5 moves left; a blue Infantry on the hex to its north-east and a blue
AntiTank to its south-east; a red city two hexes west that makes Infantry, two turns
left; a red Transport at the coast four hexes south with two Infantry aboard; three unread
reports.

Screens, the same six for each alternative:

1. Start of the turn, nothing selected, the reports unread.
2. The Panzer selected, its reach shown.
3. The attack on the Infantry just before it is sent, with the odds.
4. The city selected, the list of products open.
5. The reports open.
6. The Transport selected, an Infantry aboard chosen, about to unload.

Drawn once, shared by all: Menu, Host Game with its lobby, the End Turn question
"Cities without production". If time is short, screens 2, 3 and 4 of each alternative
are enough for a first choice.

### A. Side panel (nearest to the desktop)

- Top bar 0,0 920 x 56: Menu button 56 x 56; turn, player and technology as text; the
  newest report as one line, tap opens the Reports tab; a count of unread reports.
- Map 0,56 920 x 744.
- Panel 920,0 360 x 800. Tabs 360 x 56: Unit, City, Reports, Game (90 x 56 each).
  Content 360 x 592, scrolls: the Unit tab has the stack as rows of 56 dp and the order
  buttons two in a row (172 x 56); the City tab the product grid two in a row
  (172 x 96); Reports the lines, 56 dp at least; Game the players, Messages, Units,
  Cities, Resign. Footer 360 x 152: the order strip 360 x 72 and a row with Previous
  56 x 56, Next 104 x 56, End Turn 176 x 56.
- Orders O1, "tap and confirm": with an own unit selected a tap on another hex makes it
  the target (white outline, the path as dots), and the order strip shows what would
  happen and its button (344 x 56): "Move, 1 turn", "Attack: win 62 %, lose 21 %",
  "Fire", "Unload", "Go, 3 turns". A second tap on the target or the button sends it.
  A target with own units also shows Select (112 x 56). A tap on the selected hex clears
  the target.
- Strong: least new code (the windows of today in fixed places), everything visible, the
  odds before every attack, hard to send a wrong order. Weak: the map loses 28 % of the
  screen, two taps for each move, the eyes travel between the map and the right edge.

### B. Full map with a bottom sheet, orders by dragging

- Map 0,0 1280 x 800.
- Over the map, top: Menu 56 x 56 at 8,8; status pill 320 x 48 at 72,12 (turn, color,
  technology); report toast 480 x 48 at 400,12 (the newest unread report, tap opens the
  reports in the sheet); Previous 56 x 56 at 968,8, Next 56 x 56 at 1032,8; End Turn
  176 x 56 at 1096,8.
- Sheet at the bottom left, 600 wide, with a handle 600 x 24. Peek, 96 high: image
  64 x 64, name, health, moves, fuel, and four order buttons 96 x 56 with More. Open, 400
  high: all orders three in a row (184 x 56), the stack as rows of 56 dp, or for a city
  the product grid three in a row (184 x 96), or the reports. Nothing selected: the
  sheet is gone.
- Orders O2, "drag from the unit": a drag that starts on the selected unit is an order,
  any other drag pans. While dragging, the path follows the finger and a bubble
  176 x 96, 96 dp above the finger, shows the target hex and "Move, 1 turn" or "Attack:
  win 62 %, lose 21 %". Lifting sends it; lifting on the start hex or on the cancel area
  (96 x 96 at the bottom center, shown while dragging) does not. Within 64 dp of an edge
  the map scrolls.
- Strong: the whole screen is map, one gesture for each order, odds at the finger.
  Weak: a slip of the finger sends an order, far targets need the edge scrolling, the
  finger covers the target, dragging is not discoverable (a first-run hint is needed).

### C. Action bar, orders by verb

- Top bar 0,0 1280 x 48: Menu 48 x 48, turn, player, technology, the newest report as a
  line 600 wide, Messages 48 x 48 with a count.
- Map 0,48 1280 x 664.
- Action bar 0,712 1280 x 88. Left 280 x 88: the selection (image 64 x 64, name, health
  bar, moves), tap opens the details drawer. Middle: up to seven verbs 104 x 72, an
  image of 32 dp over a label, chosen by what is selected: Move, Attack, Fire, Unload,
  Sentry, Skip, More; for a city: Product, Rename. Right: Previous 72 x 72, Next
  72 x 72, End Turn 152 x 72.
- Drawers 400 x 664 over the map: details from the left (stack, all orders), reports
  from the right. Products: a panel 800 x 560 in the middle, a grid four in a row
  (184 x 120).
- Orders O3, "verb, then target": a tap on the map only selects. A verb arms it: the
  bar shows "Move: tap a green hex" and Cancel 152 x 72, the possible targets are
  marked, and every attack target carries its odds as a badge 64 x 28 above the hex. A
  tap on a target sends the order.
- Strong: nothing happens by accident, the odds of all targets at once, the verbs teach
  the game, the nearest to a console strategy game. Weak: two taps and a trip to the
  bottom edge for each move, the bar takes 11 % of the height, many units are slow to
  move.

### D. Popovers on the map

- Map 0,0 1280 x 800.
- Corners: Menu 56 x 56 round at 16,16; status pill 280 x 40 at 88,24; Reports 56 x 56
  round at 1208,16 with a count; selection chip 320 x 72 at 16,712 (image, name, health,
  moves; tap opens a card 360 x 520 above it with the stack and all orders); Previous
  64 x 64 at 936,720, Next 64 x 64 at 1008,720; End Turn 176 x 64 at 1088,720.
- Orders O4, "ask at the hex": a tap on the selected unit opens its orders as up to six
  round buttons of 64 dp on a circle of 96 dp radius around the hex, with More. With a
  unit selected, a tap on another hex opens a list beside that hex, 240 wide with rows
  of 56 dp: "Move here, 1 turn", "Attack: win 62 %", "Fire", "Info", "Select
  Infantry"; a tap on a row sends it, a tap elsewhere closes it. A city opens a card
  360 x 280 beside it with its product and Change, which opens the grid of C.
- Reports: a panel 400 x 720 from the right edge.
- Strong: the whole screen is map, the choices appear where the eyes are, nothing to
  learn. Weak: popovers cover the neighbors of the hex they belong to, two taps for each
  move, cards near the edges need placing rules, the most new code.

### Second round: E - H (U4)

All four have the same parts, placed differently:

- Unit card: image, name, bars with numbers for HP and Moves, place; fuel and ammunition
  for the types that have them. The units of a stack are rows of the card.
- Previous and Next unit buttons.
- Orders O5, "direction buttons": six buttons in the arrangement of the neighbor hexes.
  Green: the unit can enter, a tap moves (or unloads) at once. Red: an enemy, the button
  carries the chance to win; the first tap shows win and lose and marks the hex, a second
  tap on the same button attacks. Grey: blocked. The center is Skip. A pad button is
  88 x 76 dp with 81 dp from center to center. Far targets use Go To, then a tap on the map.
- City, reports and unloading as in the first round (sheet of B, tabs of A, panel of C).

| | Unit card | Directions | Previous, Next | End Turn |
|---|---|---|---|---|
| E. Two thumbs, full map | bottom left 408 x 188, orders in it | bottom right, center 1150,660 | 76 x 76 at 864,712 | top right 176 x 56 |
| F. Side panel 360 wide | top of the panel | panel, center 1100,300, orders below | 168 x 64 at the bottom | 344 x 60 below them |
| G. Console, bar 176 high | bar, 304 x 160 | bar, center 988,680, rises over the map | 72 x 160 on both sides of the card | bar, right, 144 x 160 |
| H. Arrows on the map, full map | bottom 400 x 116 | round 68 dp, 122 dp from the unit, only possible directions | 76 x 116 on both sides of the card | top right 176 x 56 |

E: nearly all map, a move is one tap without moving the hand; the hands hide the lower
corners. F: all of the unit in one column; the map loses 28 %. G: fixed places and the
largest targets; the bar takes 22 % of the height and End Turn is beside the directions.
H: direction and place coincide; the buttons move with the unit and cover hexes two steps
away.

### Third round: I, the side panel in the user's order

The user asked (2026-12-26) for F with this order from the top: unit info, previous and
next unit in the vertical middle of the panel, the direction buttons right below, the
other commands below those. The panel is 920,0 360 x 800 with the tabs of F:

- 56 - 364: unit card, then the units of the stack (rows of 52), or win and lose of an
  attack that waits for its second tap.
- 372 - 428: Previous, Next, 168 x 56 each.
- 435 - 653: direction buttons, center 1100,544, each 82 x 70, 74 dp from center to center.
- 662 - 720: Sentry, Go To, Load, More, 83 x 58 each.
- 732 - 792: End Turn, 344 x 60.
- Changed by U7, U8 and U9: Previous, Skip and Next share one lower row, the commands stand
  around the direction buttons, all in sight, and End Turn is in the top bar.
- City tab: the city and its product above, Previous and Next at the same place, the
  products below them three in a row (109 x 88), scrolling. Reports tab: the list down to
  End Turn.

## iOS

Not planned here. Choices of this plan that keep it open: the whole interface is ImGui
in C++, so it carries over; the gestures come from SDL finger events; files are read as
plain files from a directory (on iOS the bundle is one, no copying); sound and sockets
have no Android code in power_deluxe. iOS would use the `metal` backend, which needs none of
"Graphics" (ES is deprecated there). Android-only by nature: the Gradle project, the
choice of the library, the stamp file. The local network needs a permission there too.

## Inventory

What power_deluxe uses of `erhe::graphics`, with the place; all of it exists at the floor
except the rows of G2.

| Use | Where |
|---|---|
| Objects: `Device`, `Text_renderer`, `Rendergraph`, `Imgui_renderer`, `Tile_renderer`, `Zoom_renderer`, `Unit_icons`; no `Debug_renderer` | `power_deluxe.cpp:693-714` |
| Uniform blocks bound by offset per draw (tile, zoom, text projection) | `tile_renderer.cpp:143-149,1041-1047`, `zoom_renderer.cpp:65-74,251-259`, `text_renderer.cpp:110` |
| Storage blocks: text vertices pulled by `gl_VertexID`, ImGui draw parameters | `text_renderer.cpp:111-126`, `text.vert:19-20`, `imgui_renderer.cpp:226-252` |
| Ring buffers for vertices, indices, indirect commands, uploads | `ring_buffer.cpp:31-83`, `imgui_renderer.cpp:360-380` |
| A static index buffer of 5,000,000 32-bit indices (20 MB), strips with primitive restart | `tile_renderer.cpp:49-54,121-128,198-207` |
| Textures: 2D only (one 2 x 2 array texture as a dummy), one level; `format_8_vec4_srgb`, `format_8_vec4_unorm`, `format_8_scalar_unorm`, `format_8_vec2_unorm`; the largest image is 224 x 1512 | `tile_renderer.cpp:352,844`, `unit_icons.cpp:239-251`, `imgui_renderer.cpp:391-409,1103`, `font.cpp:493` |
| Texture heap: 2, 3, 1 textures and ImGui's images of a draw list | `tile_renderer.cpp:1012-1013`, `zoom_renderer.cpp:26` |
| Uploads through a staging buffer; readback only for `--screenshot` | `tile_renderer.cpp:381`, `power_deluxe.cpp:384-403` |
| Shaders: `tile`, `zoom`, `res/shaders/text`, ImGui's; flat varyings, `texelFetch`, bit unpacking. `line.geom` and `font.*`, `textured.*`, `res/power_deluxe/shaders/text.*` are loaded by nothing | `res/power_deluxe/shaders/`, `imgui_renderer.cpp:61-211` |
| Draws: indexed strips (tiles), lists (zoom, text), multi-draw indirect with 16-bit indices, base vertex and first instance (ImGui) | `tile_renderer.cpp:1049`, `zoom_renderer.cpp:260`, `text_renderer.cpp:492`, `imgui_renderer.cpp:1665-1713` |
| State: premultiplied and alpha-over blending; no depth, stencil, culling or MSAA; viewport and scissor of the whole target | `tile_renderer.cpp:997`, `imgui_renderer.cpp:1445,1459` |
| Three passes a frame, clear and store: map texels, the map window's texture, the swapchain | `map_window.cpp:213-238,899-929`, `window_imgui_host.cpp:84-108` |
| Swapchain: FIFO; pre-rotation on Android | `vulkan_surface.cpp:727,985-1022`, `imgui_renderer.cpp:1404-1427` |
| Per-backend code outside `erhe::graphics`: 44 sites in `erhe::window`, 4 in `erhe::imgui`, 3 in power_deluxe, none in `erhe::renderer`, `erhe::rendergraph`, `erhe::ui` | |

The index buffer is sized for a million quads; K7 sizes it for what a view can hold.

## Steps

Each unit is one commit unless it says otherwise. "Check" is the check of that unit
alone (`AGENTS.md` "When to run the slow test suites"); `verify` is
`scripts/power_deluxe_verify.py` with the named groups, `floor` is the settings of G5 rows 1
and 2. Lanes K, P and T do not share files and can run two at a time in worktrees; E
follows K and D2; U follows T and D1.

A unit that is done leaves its table. Done: P1, P2, P3, P5 (`doc/android.md` "The application",
"Power Deluxe package", "Package size"), K1 - K6, R1, K7 but for the tablet
(`doc/erhe/vulkan_backend.md` "Version and requirements", "Texture heap", "Without
synchronization2", "Without push descriptors", `doc/erhe/imgui.md` "Clipping",
`doc/erhe/graphics.md` "Storage blocks in vertex shaders"), T1 - T5
(`doc/erhe/window.md` "Fingers", "Gestures", `doc/erhe/imgui.md` "Fingers", `doc/power_deluxe.md` for `--touch` and `--tablet` and "The map under fingers", "Touch style", "Icons of the map"), U1 (`doc/power_deluxe.md` "Touch interface"), U6 (`doc/power_deluxe.md` "Pages"), U2 and U3 with the rulings U7 - U9 (`doc/power_deluxe.md` "Orders by touch", "Commands of a unit"), U5 (`doc/power_deluxe.md` "Reports, messages and the end of a game"), U4 (`doc/power_deluxe.md` "The City tab"), U7 (`doc/power_deluxe.md` "Pages"), U9 with the ruling U10.

The editors stay in the program and the touch interface does not show them (U1, U6): leaving
them out of the build would need `Map_editor` split first, since `Host_window` takes the
host's map from it. Power Deluxe draws nothing with `Text_renderer` (only `Map_editor::render()`
prints, and nothing calls it), so K6 matters for ImGui.

Lane P: package (the first device contact, so first)

| Unit | Work | Files to start from | Check | Needs |
|---|---|---|---|---|
| P4 | What is left on the tablet; the rest passed there on 2026-12-26 (Home and back ten times, the screen off and on, the notification shade, Back, the on-screen keyboard, 40 s away, ended by the system and continued, turned by 180 degrees, the refusal box, sound, another display size ends the program as expected, 40 frames in 15 s on an idle page). Left: split screen, and a client on another device that is away for 15 min and rejoins | - | the list | a second device |

Lane K: Vulkan at the floor

| Unit | Work | Files to start from | Check | Needs |
|---|---|---|---|---|
| K7 | A game against a bot to its end on the tablet, played by the user, with no error in the log; the CI step has not run yet (`doc/testing.md` "The Vulkan floor"). Measured there in a release build: a drag of the map 16.9 ms for a frame at every zoom (60 Hz), with single frames of 34 ms right after a change of the zoom; Host Game opens within 51 ms | - | the user's word | - |

Lane T: touch input (independent of D1)

| Unit | Work | Files to start from | Check | Needs |
|---|---|---|---|---|

Lane E: ES 3.2 (with D2 = both; else after the first version)

| Unit | Work | Files to start from | Check | Needs |
|---|---|---|---|---|
| E1 | Power Deluxe on desktop OpenGL again | `zoom_renderer.cpp`, `zoom.frag`, `gl/` | on Linux or Windows: the map equals the Vulkan screenshot of the same script within the limit of `--only-tileset` | - |
| E2 | `ERHE_OPENGL_ES`: the ES 3.2 function set, direct state access below the backend, SDL with ES, an ES 3.2 context; the tablet's storage block limits read and written into "Floor" | `src/erhe/gl/generate_sources.py`, `CMakeLists.txt:909`, `sdl_window.cpp:909-954` | `hello_swap` shows its frame on Mesa ES 3.2 | E1 |
| E3 | The backend's ES branches (G2 "ES" rows 3 - 9), `ERHE_GL_DISABLE` | `gl_device.cpp`, `gl_render_command_encoder.cpp`, `gl_texture_heap.cpp`, `shader_stages_create_info.cpp` | power_deluxe shows the menu and a map on Mesa ES 3.2, the debug callback silent | E2, K5 |
| E4 | Headless on a hidden window; `verify` on ES | `sdl_window.cpp:718-722`, `gl_device.cpp:836` | `verify --only-zoom --only-tileset --only-game` on Mesa ES 3.2, with and without the optional extensions | E3 |
| E5 | Android: ES build of the package, surface and context loss | `android-power_deluxe/`, `gl_device.cpp:1465`, `power_deluxe.cpp:693-714` | on the tablet: a game against a bot; Home and back ten times | E4, P4 |
| E6 | Two libraries, the choice in the activity, the fallback, the setting | `ErheActivity.java` (through the SDL fork), `android-power_deluxe/` | on the tablet: each forced API starts; a refusal injected with a name that `ERHE_VULKAN_DISABLE` does not have (no feature of the list refuses a device) ends in ES with the reason shown | E5, D3 |

Lane U: interface (after D1; the list is cut again by the chosen alternative)

| Unit | Work | Check | Needs |
|---|---|---|---|
| U8 | Final pass: the four power_deluxe test programs, the whole `verify`, `ctest -L "gpu|editor"` for the backend changes, `check_doc_links.py`; the documents: `doc/power_deluxe.md` "Future work" and touch sections, `doc/power_deluxe_manual.md`, `doc/erhe/graphics.md`, `doc/erhe/vulkan_backend.md`, `doc/erhe/window.md`, `doc/android.md`, `CHANGELOG.md`; then the user plays on the tablet | all pass | all |

A unit that changes the public interface of an `erhe::*` library adds its `CHANGELOG.md`
line and its document's statement in the same commit. `doc/plans/open_items/power_deluxe.md`
gets its pointer to this plan with the first commit.

## Harness

The orchestrator is the interactive session on Opus; it writes one brief per unit,
reviews every diff and commits (`doc/agents/orchestration_harness.md`).

| Units | Coder | Why |
|---|---|---|
| P1, P2, P4 | `opus` | build structure, ownership across the life cycle |
| P3, P5 | `sonnet` | specified scripts and measurements |
| K1 - K5 | `opus` | backend paths |
| K6, K7 | `sonnet` | named blocks, a gate of named commands |
| T1, T2 | `opus` | event model, gesture state machine |
| T3, T4 | `sonnet` | the table of "Every action" and dp sizes are the specification |
| E1 - E6 | `opus` | backend and platform paths |
| U1, U2 | `opus` | layout structure, the order model |
| U3 - U7 | `sonnet` | each view is specified by the chosen draft |
| U8 | orchestrator | |

Fable reviews at medium effort, five times, each on the diff since the last review:

1. After K1 - K3 and P1 - P2: the version and refusal design, the heap, the package
   structure, before the rest builds on them.
2. After K4 - K7 and P3 - P4, before the first game on the tablet.
3. After T1 - T4: the event and gesture model, before the interface uses it.
4. After E1 - E4 (when E runs): the emulation layer and the ES branches, before Android.
5. After U1 - U7, before U8.

Token use: scouts on `haiku` or `sonnet` answer location questions before a brief; a
brief copies the unit's row and names its check, not the suites; device output is read
through `scripts/power_deluxe_android.py`, which returns the awaited log line or a
screenshot path, never a whole logcat; the two-coder limit of the harness holds for the
lanes. The Linux machine runs the E checks; a coder there is briefed with the same rows.

## Not confirmed

- The minimum numbers of vertex and fragment storage blocks in ES 3.2, and the tablet's
  values; which ES version ANGLE offers on Metal; that SDL gives an ES 3.2 context and a
  hidden-window context on Mesa.
- That power_deluxe, miniaudio and the `mobile` flavor of the editor compile with the NDK
  today; that the on-screen keyboard appears (`doc/plans/android.md` says it does not).
- Whether the loopback address is outside the local network permission of API 37.
- How many devices with ES 3.2 lack Vulkan 1.1: the two shares of D2 are separate
  counts. How good the Vulkan 1.1 drivers of that age are; the tablet is one sample.
- The size of the package.

Confirmed from primary sources on 2026-12-26: the shares of D2 and the Vulkan version
that each Android release requires (Android developer and source documentation), the
target API and local network rules of D6, 16 KB pages with NDK r28, the 48 dp target
size, SDL's minimum API 21 and its event for a lost context, base vertex as core ES 3.2.

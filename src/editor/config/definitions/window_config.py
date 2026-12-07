from erhe_codegen import *

struct("Window_config",
    reflect=True,
    version=1,
    short_desc="",
    long_desc="",
    developer=False,
    fields=[
        field(
            "show",
            Bool,
            added_in=1,
            default="true",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "fullscreen",
            Bool,
            added_in=1,
            default="false",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "exclusive_fullscreen",
            Bool,
            added_in=1,
            default="false",
            short_desc="Exclusive Fullscreen",
            long_desc="Request exclusive fullscreen mode (Windows Vulkan, VK_EXT_full_screen_exclusive, application controlled). Used only when fullscreen is also true; ignored otherwise and on platforms/drivers without the extension. Bypasses DWM composition, which changes presentation timing behavior - useful for frame pacing testing (windowed vs fullscreen comparison).",
            visible=True,
            developer=False
        ),
        field(
            "refreshrate",
            Float,
            added_in=1,
            default="0.0f",
            short_desc="Fullscreen Refresh Rate",
            long_desc="Requested display refresh rate in Hz for fullscreen mode (0 = keep the desktop default). Used only when fullscreen is true. The closest available fullscreen mode at the desktop resolution is selected; the available modes and rates are listed in the log at window creation (frame pacing testing: pick e.g. 23.976, 60 or 120 Hz without touching OS display settings).",
            visible=True,
            developer=False
        ),
        field(
            "use_transparency",
            Bool,
            added_in=1,
            default="false",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "gl_major",
            Int,
            added_in=1,
            default="4",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "gl_minor",
            Int,
            added_in=1,
            default="6",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "size",
            IVec2,
            added_in=1,
            default="1920, 1080",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "color_bit_depth",
            Int,
            added_in=1,
            default="8",
            short_desc="Color Bit Depth",
            long_desc="Requested bits per color channel of the window framebuffer. Vulkan selects a 10-bit swapchain only when the surface offers no 8-bit sRGB or scRGB format, since its sRGB or PQ encode runs before blending. OpenGL requests 8-bit sRGB, or a float framebuffer when HDR is preferred and on.",
            visible=True,
            developer=False
        ),
        field(
            "prefer_high_dynamic_range",
            Bool,
            added_in=1,
            default="false",
            short_desc="Prefer HDR Output",
            long_desc="Select an extended linear (scRGB) 16-bit float swapchain when the display the window opens on has HDR enabled. Viewport highlights then reach the display's HDR headroom; the UI and the viewport up to 1.0 render at the HDR reference white.",
            visible=True,
            developer=False
        ),
        field(
            "hdr_reference_white_nits",
            Float,
            added_in=1,
            default="203.0f",
            short_desc="HDR Reference White (nits)",
            long_desc="With HDR enabled, the brightness in nits that SDR white (the UI, and viewport values up to 1.0) renders at; viewport highlights reach up to the display peak above it. 203 nits is the ITU-R BT.2408 reference white. 0 follows the OS SDR white level (Windows: SDR content brightness). macOS always follows the OS SDR white level.",
            visible=True,
            developer=False
        ),
        field(
            "high_pixel_density",
            Bool,
            added_in=1,
            default="true",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "use_finish",
            Bool,
            added_in=1,
            default="false",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "use_sleep",
            Bool,
            added_in=1,
            default="false",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "sleep_margin",
            Float,
            added_in=1,
            default="0.0f",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "swap_interval",
            Int,
            added_in=1,
            default="0",
            short_desc="",
            long_desc="",
            visible=True,
            developer=False
        ),
        field(
            "enable_joystick",
            Bool,
            added_in=1,
            default="false",
            short_desc="Enable joystick / gamepad input",
            long_desc="Initializes the SDL joystick and gamepad subsystems (3D mouse, gamepads). Adds about one second to startup on Windows: SDL's GameInput backend blocks that long in GameInputInitialize.",
            visible=True,
            developer=False
        ),
        field(
            "power_save",
            Bool,
            added_in=1,
            default="true",
            short_desc="Power Save",
            long_desc="Render at a reduced frequency when the window is unfocused or not visible, and pause the simulation while not visible (doc/editor/editor.md Power save). The environment variable ERHE_DISABLE_POWER_SAVE=1 turns it off for a run.",
            visible=True,
            developer=False
        ),
        field(
            "unfocused_fps",
            Int,
            added_in=1,
            default="30",
            short_desc="Unfocused FPS",
            long_desc="Frame rate cap while the window is visible but does not have input focus (power_save only). With frame pacing enforced on tier W or M the pacer holds this rate as its cadence (whole refresh periods, at most 8 per frame); elsewhere a timed wait for window events holds it, which any input event ends early.",
            visible=True,
            developer=False
        ),
        field(
            "hidden_fps",
            Int,
            added_in=1,
            default="10",
            short_desc="Hidden FPS",
            long_desc="Frame rate cap while the window is not visible (minimized, occluded or hidden); rendering and simulation are skipped (power_save only)",
            visible=True,
            developer=False
        ),
    ],
)

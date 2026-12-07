from erhe_codegen import *

struct("Graphics_config",
    reflect=True,
    version=7,
    short_desc="Graphics Settings",
    long_desc="",
    developer=False,
    fields=[
        field(
            "initial_clear",
            Bool,
            added_in=1,
            default="true",
            short_desc="Initial Clear",
            long_desc="Submit few empty frames during Startup",
            visible=True,
            developer=False
        ),
        field(
            "renderdoc_capture_support",
            Bool,
            added_in=1,
            default="false",
            short_desc="Enable RenderDoc Capture Support",
            long_desc="Enables RenderDoc Capture Support. Disables use of OpenGL Bindless Textures. Only meaningful for debugging.",
            visible=True,
            developer=False
        ),
        field(
            "renderdoc_library_path_override_enable",
            Bool,
            added_in=1,
            default="false",
            short_desc="Enable RenderDoc Library Path Override",
            long_desc="When enabled, loads the RenderDoc capture library from renderdoc_library_path_override instead of the system-installed one. Kept separate from the path so the path can stay configured while the override is toggled on and off. Has no effect unless renderdoc_capture_support is also enabled. Only meaningful for debugging.",
            visible=True,
            developer=False
        ),
        field(
            "renderdoc_library_path_override",
            String,
            added_in=1,
            default='""',
            short_desc="RenderDoc Library Path Override",
            long_desc="Path to the RenderDoc capture library to load when renderdoc_library_path_override_enable is true (e.g. an experimental RenderDoc fork) instead of the system-installed one. On Vulkan, the parent directory is added to the loader's implicit layer search path (VK_ADD_IMPLICIT_LAYER_PATH) and the system RenderDoc capture layers are disabled so the override is the one that gets used. Only meaningful for debugging.",
            visible=True,
            developer=False
        ),
        field(
            "shader_monitor_enabled",
            Bool,
            added_in=1,
            default="true",
            short_desc="Enable Shader Monitor",
            long_desc="Enables Shader Monitor, allowing Shader Hot-reloading. Only meaningful for debugging.",
            visible=True,
            developer=False
        ),
        field(
            "force_disable_vsync",
            Bool,
            added_in=1,
            default="false",
            short_desc="Force Disable VSync",
            long_desc="Forces immediate presentation (no vsync) when supported. On Vulkan this maps to VK_PRESENT_MODE_IMMEDIATE_KHR. Intended for accurate performance measurements.",
            visible=True,
            developer=False
        ),
        field(
            "force_disable_reverse_depth",
            Bool,
            added_in=1,
            default="false",
            short_desc="Force Disable Reverse Z",
            long_desc="When false, reverse-Z (near=1.0, far=0.0) is used whenever the graphics API supports it (native [0,1] clip depth -- Vulkan/Metal always, OpenGL only with glClipControl), for better depth precision. When true, reverse-Z is never used regardless of API support. The effective choice is derived once at device init and queried via erhe::graphics::Device::get_reverse_depth(); it is baked into pipeline depth state, projection matrices and shadow comparison samplers, so all callers must use that single value.",
            visible=True,
            developer=False
        ),
        field(
            "use_draw_list_renderer",
            Bool,
            added_in=1,
            default="false",
            short_desc="Use Draw List Renderer",
            long_desc="Default renderer for new viewports: true selects Draw_list_renderer, false selects Forward_renderer. Each viewport can override this at runtime via Scene View Config.",
            visible=True,
            developer=False
        ),
        field(
            "frame_pacing_enforce",
            Bool,
            added_in=1,
            default="true",
            short_desc="Enforce Frame Pacing Decisions",
            long_desc="When true, the frame pacer's decisions are enforced where the integration supports it; currently the present-wait clamp (FR5): before per-frame work the CPU blocks until the frame from Q*+1 frames ago has been displayed, bounding presented-image queueing and input latency. When false the pacer runs in observer mode only (computes and logs, enforces nothing) - the kill switch required by the frame pacing implementation plan. Observer mode throttles nothing: on tier W the swapchain presents FIFO_LATEST_READY, which drops superseded images, so the editor renders as fast as it can, and the power save rate cap falls back to the event wait. For a vsync-throttled editor without the pacer set frame_pacing_tier to s. Effective only on capability tier W (Vulkan present id/wait/timing all available); otherwise pacing is off regardless.",
            visible=True,
            developer=False
        ),
        field(
            "frame_pacing_present_holdback",
            Bool,
            added_in=1,
            default="true",
            short_desc="Hold Present Requests to the Pacer Target",
            long_desc="Mitigation for presentation engines that accept but do not honor target present times (measured on NVIDIA 596.83, see doc/reference/nvidia_present_timing_driver_report.md): delay each frame's vkQueuePresentKHR until one refresh period before the pacer's target present time, so the earliest feasible vsync IS the target (claim C15). No effect when frame_pacing_enforce is false or no target is scheduled. Disable for A/B measurements of the mitigation itself.",
            visible=True,
            developer=False
        ),
        field(
            "frame_pacing_tier",
            String,
            added_in=1,
            default='"auto"',
            short_desc="Frame Pacing Capability Tier",
            long_desc="Which frame pacing method to use (doc/frame_pacing/capability_tiers.md). 'auto' resolves the best available tier: W (full pacer; needs present id + wait + timing + calibrated timestamps, Vulkan) else S (slop-servo fallback; needs only plain-FIFO backpressure). 'w' forces tier W (downgrades with a warning if the capabilities are missing), 's' forces the slop-servo fallback, 'off' disables pacing. The resolved tier owns the swapchain configuration: tier W selects fifo_latest_ready, tier S selects plain FIFO with minimum image count (the servo needs backpressure; on latest_ready superseded images drop instead of blocking and the servo winds to nothing, claim C21a). Change requires restart (the swapchain is created from the resolved tier).",
            visible=True,
            developer=False
        ),
        field(
            "display_refresh_source",
            String,
            added_in=2,
            default='"auto"',
            short_desc="Display Refresh Period Source",
            long_desc="Which source the frame pacer's display refresh period comes from (erhe::graphics::Display_refresh_resolver; every source is logged under erhe.graphics.display_refresh). 'auto' weighs them: the init calibration (a dedicated swapchain at device init measures the presentation engine's vblank cadence) confirms or vetoes the window's display mode and the VK_EXT_present_timing refreshDuration query, and the window mode wins over a query disagreeing with it when the calibration could not decide. 'window' forces the current mode of the display the window is on, 'vulkan' the swapchain timing query, 'calibration' the measured cadence (each falls back to 'auto' with a warning when that source is unavailable), 'override' uses display_refresh_override_hz.",
            visible=True,
            developer=False
        ),
        field(
            "display_refresh_override_hz",
            Float,
            added_in=2,
            default="0.0f",
            short_desc="Display Refresh Override (Hz)",
            long_desc="The display refresh rate the frame pacer runs on when display_refresh_source is 'override', in Hz (e.g. 120.0). Ignored for the other sources; 0 or less with 'override' falls back to 'auto' with a warning.",
            visible=True,
            developer=False
        ),
        field(
            "present_calibration_cache",
            Bool,
            added_in=3,
            default="true",
            short_desc="Reuse Cached Present Calibration",
            long_desc="Reuse the present calibration (the probe run at device init on a presentation path that honors target present times: Metal tier M, Vulkan VK_GOOGLE_display_timing) measured by an earlier run on the same display, display mode, OS build, GPU and present path, instead of running the probes again (doc/erhe/graphics.md 'Present calibration cache'). Entries live in cache/present_calibration/ under the working directory. false always measures and rewrites the entry; the environment variable ERHE_PRESENT_CALIBRATION_CACHE=0 does the same. Change requires restart.",
            visible=True,
            developer=False
        ),
        field(
            "spirv_optimization",
            Bool,
            added_in=4,
            default="false",
            short_desc="Optimize SPIR-V (profiling)",
            long_desc="Run the SPIRV-Tools optimizer's performance passes on every shader stage after glslang (the shader interface and the non-semantic debug info are kept, so GPU profilers still map samples to source lines; an optimized module that fails validation is logged and the unoptimized one is used). For profiling runs: the editor's --benchmark mode turns it on, the editor always turns it on on Android, and the environment variable ERHE_SPIRV_OPTIMIZATION=1|0 overrides the file. Optimized and unoptimized SPIR-V are cached under different keys. Change requires restart.",
            visible=True,
            developer=False
        ),
        field(
            "shader_variant_browser_directory",
            String,
            added_in=5,
            default='""',
            short_desc="Shader Variant Browser Directory",
            long_desc="When not empty, every shader program compiled from GLSL in this process is recorded into an HTML shader variant browser in this directory (doc/erhe/graphics.md 'Shader variant browser'): index.html lists each program's variant key with its SPIR-V size and instruction count before and after the SPIRV-Tools optimizer, and each program's page shows its sources and both SPIR-V disassemblies. The recording reads only SPIR-V cache entries that carry their record (spirv_cache_records) and compiles every other program, so every program the process uses is recorded. The editor's --shader-variant-browser <directory> option sets it. Change requires restart.",
            visible=True,
            developer=False
        ),
        field(
            "spirv_cache_records",
            String,
            added_in=6,
            default='"auto"',
            short_desc="SPIR-V Cache Records",
            long_desc="Keep beside each SPIR-V cache entry what shader analysis needs (doc/erhe/graphics.md 'SPIR-V cache records'): the stage's sources as parsed, its preamble, its includes and, when the cached module is the optimized one, the unoptimized module. 'auto' is on except on Android, 'on' and 'off' force it. With records on, a cached entry without a record compiles once to gain one. Change requires restart.",
            visible=True,
            developer=False
        ),
        field(
            "material_record_half",
            String,
            added_in=7,
            default='"auto"',
            short_desc="Half Material Records",
            long_desc="Store the material records' float fields as 16-bit floats (doc/erhe/scene_renderer.md 'Material records'): 'auto' is on for Android and off elsewhere, 'on' and 'off' force it; a device without 16-bit storage buffer access and shader float16 keeps the 32-bit layout. Change requires restart.",
            visible=True,
            developer=False
        ),
        field("opengl", StructRef("Opengl_config"), added_in=1),
        field("vulkan", StructRef("Vulkan_config"), added_in=1),
        field("metal",  StructRef("Metal_config"),  added_in=1),
    ],
)

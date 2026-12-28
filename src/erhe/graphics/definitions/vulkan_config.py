from erhe_codegen import *

struct("Vulkan_config",
    reflect=True,
    version=4,
    short_desc="Vulkan-specific Graphics Settings",
    long_desc="Debug overrides for the Vulkan backend.",
    developer=False,
    fields=[
        field(
            "disable_ray_tracing",
            Bool,
            added_in=1,
            default="false",
            short_desc="Disable Vulkan Ray Tracing",
            long_desc="Skips enabling VK_KHR_acceleration_structure / VK_KHR_ray_query / VK_KHR_deferred_host_operations / VK_KHR_ray_tracing_position_fetch on the Vulkan device, so Device_info::use_ray_query stays false and every GPU ray tracing consumer (ray trace renderer, lightmap baker) reports unsupported. Workaround for drivers whose ray tracing implementation is broken (e.g. crashes observed on AMD integrated graphics). Change requires restart.",
            visible=True,
            developer=False
        ),
        field(
            "vulkan_validation_layers",
            Bool,
            added_in=1,
            default="true",
            short_desc="Enable Vulkan Validation Layers",
            long_desc="Enables Vulkan validation layers (VK_LAYER_KHRONOS_validation). Only meaningful for Vulkan backend.",
            visible=True,
            developer=False
        ),
        field(
            "vulkan_gpu_assisted_validation",
            Bool,
            added_in=2,
            default="false",
            short_desc="Enable GPU-assisted validation",
            long_desc="With the validation layers enabled, instruments shaders for GPU-assisted validation (VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT: out-of-bounds descriptor and buffer-device-address accesses, invalid indirect draw parameters) in place of synchronization validation. Turns a GPU page fault into a named binding. Slow; for diagnosing VK_ERROR_DEVICE_LOST. Only meaningful for Vulkan backend.",
            visible=True,
            developer=False
        ),
        field(
            "use_kosmickrisp",
            Bool,
            added_in=1,
            default="false",
            short_desc="Use KosmicKrisp Vulkan driver (macOS)",
            long_desc="On macOS, point VK_DRIVER_FILES at $VULKAN_SDK/share/vulkan/icd.d/libkosmickrisp_icd.json so the Vulkan loader uses the KosmicKrisp ICD (Vulkan-on-Metal, Apple Silicon + macOS 26+) instead of MoltenVK. No effect on other platforms.",
            visible=True,
            developer=False
        ),
        field(
            "use_moltenvk",
            Bool,
            added_in=1,
            default="false",
            short_desc="Use MoltenVK Vulkan driver (macOS)",
            long_desc="On macOS, point VK_DRIVER_FILES at MoltenVK_icd.json (preferring the Vulkan SDK, falling back to /usr/local/share/vulkan/icd.d) so the Vulkan loader uses the MoltenVK ICD. Useful when KosmicKrisp is also installed, since the loader would otherwise enumerate both and may pick KosmicKrisp. Takes precedence over use_kosmickrisp. No effect on other platforms.",
            visible=True,
            developer=False
        ),
        field(
            "max_api_version",
            String,
            added_in=3,
            default='"1.3"',
            short_desc="Highest Vulkan version to use",
            long_desc="1.1, 1.2 or 1.3. The version in use is the lower of this and the device's. A lower value shows on a new driver what the program does on an old one. The environment variable ERHE_VULKAN_MAX_API_VERSION overrides it. Change requires restart.",
            visible=True,
            developer=False
        ),
        field(
            "memory_block_size_mib",
            Int,
            added_in=4,
            default="0",
            short_desc="Size of the Vulkan memory blocks (MiB)",
            long_desc="Buffers and textures are placed in blocks of device memory of at most this size. A smaller size reserves less memory that is not used and makes more allocations; more than half of it gets an allocation of its own. 0 is the choice of the allocator, 256 MiB. Change requires restart.",
            visible=True,
            developer=False
        ),
    ],
)

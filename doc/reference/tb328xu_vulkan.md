# Vulkan report of the Lenovo TB328XU tablet

Status: reference

What the Vulkan driver of the reference device of `doc/plans/power_deluxe_android.md` "Floor"
reports: Android 12, Mali-G52, driver r34p0, Vulkan 1.1.191. Read on 2026-12-26.

| File | Content |
|---|---|
| `doc/reference/tb328xu_vulkan_report.json` | the output of `adb shell cmd gpu vkjson`, with numbers written as integers. The three UUIDs are removed (`deviceUUID`, `driverUUID`, `pipelineCacheUUID`); it holds no serial number and no name of a person |
| `doc/reference/tb328xu_vulkan_profile.json` | the profile `VP_ERHE_tb328xu` for the Vulkan profiles layer, made from the report |

The report names no features of extensions beyond `VK_KHR_shader_float16_int8` and
`VK_KHR_variable_pointers`. The profile adds `timelineSemaphore` and `hostQueryReset`, which a
driver with these extensions must support. It leaves out `minMemoryMapAlignment`, which says
nothing about the device's abilities.

With the layer of the Vulkan SDK the profile makes a desktop driver answer as the tablet does
(seen with KosmicKrisp and SDK 1.4.370):

```
VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_profiles
VK_KHRONOS_PROFILES_PROFILE_DIRS=<your clone>/doc/reference
VK_KHRONOS_PROFILES_PROFILE_NAME=VP_ERHE_tb328xu
VK_KHRONOS_PROFILES_SIMULATE_CAPABILITIES=SIMULATE_API_VERSION_BIT,SIMULATE_FEATURES_BIT,SIMULATE_PROPERTIES_BIT,SIMULATE_EXTENSIONS_BIT,SIMULATE_FORMATS_BIT
```

A program then sees Vulkan 1.1, no `VK_KHR_push_descriptor`, no `shaderClipDistance` and no
`vertexPipelineStoresAndAtomics`. The layer warns about each format feature that the desktop
driver lacks (`VK_KHRONOS_PROFILES_DEBUG_REPORTS=DEBUG_REPORT_ERROR_BIT` hides the warnings).

The simulated limits do not change what the driver below needs: the tablet's
`minUniformBufferOffsetAlignment` of 16 is less than the 64 of KosmicKrisp, so a program that
renders on it with the validation layer gets an error for a uniform buffer offset. A copy of the
profile with 64 in that place renders clean. `scripts/power_deluxe_verify.py --tablet-profile` makes that copy and
sets the variables above ([testing.md](../testing.md) "The Vulkan floor").

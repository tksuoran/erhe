// VK_ENABLE_BETA_EXTENSIONS is set as a PRIVATE compile definition for the
// erhe_graphics target (see CMakeLists.txt) so the portability-subset structs
// are visible everywhere in this library, not just in this translation unit.
#include "erhe_graphics/vulkan/vulkan_device.hpp"
#include "erhe_file/file.hpp"
#include "erhe_graphics/vulkan/vulkan_fragment_invocation_capture.hpp"
#if defined(__APPLE__)
#   include "erhe_graphics/clock_monitor_apple.hpp"
#endif
#include "erhe_graphics/vulkan/vulkan_device_sync_pool.hpp"
#include "erhe_graphics/vulkan/vulkan_helpers.hpp"
#include "erhe_graphics/vulkan/vulkan_scoped_debug_group.hpp"
#include "erhe_graphics/vulkan/vulkan_surface.hpp"
#include "erhe_graphics/vulkan/vulkan_synchronization2_lowering.hpp"
#include "erhe_graphics/vulkan/vulkan_texture_heap.hpp"   // max_texture_heap_size
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/display_refresh_resolver.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/vulkan_external_creators.hpp"

#include "erhe_utility/env.hpp"
#include "erhe_window/renderdoc_capture.hpp"
#include "erhe_window/start_failure.hpp"
#include "erhe_window/window.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>

#include <cstring>
#include <algorithm>
#include <string_view>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <string>
#include <vector>

namespace erhe::graphics {

// ERHE_VULKAN_MAX_API_VERSION and ERHE_VULKAN_DISABLE (doc/erhe/vulkan_backend.md "Version and requirements")
[[nodiscard]] auto read_vulkan_version_settings(const Graphics_config& graphics_config) -> Vulkan_version_settings
{
    const char* const max_api_version = std::getenv("ERHE_VULKAN_MAX_API_VERSION");
    const char* const disable_list    = std::getenv("ERHE_VULKAN_DISABLE");
    const bool        is_overridden   = (max_api_version != nullptr) && (max_api_version[0] != '\0');
    return parse_vulkan_version_settings(
        Vulkan_version_setting_texts{
            .max_api_version_source = is_overridden ? "ERHE_VULKAN_MAX_API_VERSION" : "The graphics setting vulkan.max_api_version",
            .max_api_version        = is_overridden ? std::string_view{max_api_version} : std::string_view{graphics_config.vulkan.max_api_version},
            .disable_list           = (disable_list != nullptr) ? std::string_view{disable_list} : std::string_view{}
        }
    );
}

// Below Vulkan 1.2 the backend's core names of promoted commands are the extension's commands.
void use_extension_commands_as_core()
{
    vkCreateRenderPass2        = vkCreateRenderPass2KHR;
    vkCmdBeginRenderPass2      = vkCmdBeginRenderPass2KHR;
    vkCmdNextSubpass2          = vkCmdNextSubpass2KHR;
    vkCmdEndRenderPass2        = vkCmdEndRenderPass2KHR;
    vkWaitSemaphores           = vkWaitSemaphoresKHR;
    vkSignalSemaphore          = vkSignalSemaphoreKHR;
    vkGetSemaphoreCounterValue = vkGetSemaphoreCounterValueKHR;
    vkResetQueryPool           = vkResetQueryPoolEXT;
}

#if defined(ERHE_OS_ANDROID)
constexpr Vertex_feature_policy c_vertex_feature_policy = Vertex_feature_policy::warn;
#else
constexpr Vertex_feature_policy c_vertex_feature_policy = Vertex_feature_policy::require;
#endif

[[nodiscard]] auto get_vendor(const uint32_t vendor_id) -> Vendor
{
    switch (vendor_id) {
        case 0x00001002u: return Vendor::Amd;
        default: return Vendor::Unknown;
    }
}

auto Device_impl_debug_report_callback(
    VkDebugReportFlagsEXT      flags,
    VkDebugReportObjectTypeEXT object_type,
    uint64_t                   object,
    size_t                     location,
    int32_t                    message_code,
    const char*                layer_prefix,
    const char*                message,
    void*                      user_data
) -> VkBool32;

[[nodiscard]] auto Device_impl_debug_utils_messenger_callback(
    VkDebugUtilsMessageSeverityFlagBitsEXT      message_severity,
    VkDebugUtilsMessageTypeFlagsEXT             message_types,
    const VkDebugUtilsMessengerCallbackDataEXT* callback_data,
    void*                                       user_data
) -> VkBool32;

void set_env_or_warn(const char* key, const char* value)
{
    if (!erhe::utility::set_env(key, value)) {
        log_context->warn("Setting {}={} environment variable failed.", key, value);
    }
}

#if defined(ERHE_OS_MACOS)
// Parse a dotted version string like "1.4.341.0" into integer components.
// Returns an empty vector if any component is not a non-negative integer.
auto parse_version_components(const std::string& name) -> std::vector<int>
{
    std::vector<int> parts;
    std::stringstream ss(name);
    std::string token;
    while (std::getline(ss, token, '.')) {
        if (token.empty()) {
            return {};
        }
        for (char c : token) {
            if (c < '0' || c > '9') {
                return {};
            }
        }
        try {
            parts.push_back(std::stoi(token));
        } catch (...) {
            return {};
        }
    }
    return parts;
}

// Locate the macOS subdirectory of the highest-versioned LunarG Vulkan SDK install
// (e.g. $HOME/VulkanSDK/1.4.341.0/macOS). Used when VULKAN_SDK is not set in the
// environment -- which is normal for GUI-launched apps (Xcode/Finder/Dock) on macOS,
// since they do not inherit the shell's environment.
// Returns an empty string if no SDK is found.
auto find_vulkan_sdk_macos_dir() -> std::string
{
    const char* home = std::getenv("HOME");
    if ((home == nullptr) || (home[0] == '\0')) {
        return {};
    }
    std::error_code ec;
    const std::filesystem::path root = std::filesystem::path(home) / "VulkanSDK";
    if (!std::filesystem::is_directory(root, ec)) {
        return {};
    }
    std::vector<std::pair<std::vector<int>, std::filesystem::path>> candidates;
    for (const std::filesystem::directory_entry& entry : erhe::file::list_directory(root, ec)) {
        if (!entry.is_directory(ec)) {
            continue;
        }
        const std::filesystem::path macos_dir = entry.path() / "macOS";
        if (!std::filesystem::is_directory(macos_dir, ec)) {
            continue;
        }
        std::vector<int> version = parse_version_components(entry.path().filename().string());
        if (version.empty()) {
            continue;
        }
        candidates.emplace_back(std::move(version), macos_dir);
    }
    if (candidates.empty()) {
        return {};
    }
    std::sort(
        candidates.begin(), candidates.end(),
        [](const auto& a, const auto& b) { return a.first < b.first; }
    );
    return candidates.back().second.string();
}
#endif

// Collects validation layer settings, then materializes the VkLayerSettingEXT array in finalize().
// After finalize() the internal vectors are not modified, so the addresses handed to Vulkan via
// VkLayerSettingEXT::pValues remain valid for the lifetime of this object.
class Validation_layer_settings
{
public:
    static constexpr const char* c_layer_name = "VK_LAYER_KHRONOS_validation";

    void add_bool(const char* key, const bool value)
    {
        Entry entry{};
        entry.key        = key;
        entry.kind       = Kind::bool_value;
        entry.bool_value = value ? VK_TRUE : VK_FALSE;
        m_entries.push_back(std::move(entry));
    }

    void add_string(const char* key, std::string value)
    {
        Entry entry{};
        entry.key          = key;
        entry.kind         = Kind::string_value;
        entry.string_value = std::move(value);
        m_entries.push_back(std::move(entry));
    }

    void finalize()
    {
        const std::size_t entry_count = m_entries.size();
        m_string_c_strs.reserve(entry_count);
        m_settings.reserve(entry_count);
        for (Entry& entry : m_entries) {
            VkLayerSettingEXT setting{
                .pLayerName   = c_layer_name,
                .pSettingName = entry.key,
                .type         = VK_LAYER_SETTING_TYPE_BOOL32_EXT,
                .valueCount   = 1,
                .pValues      = nullptr
            };
            switch (entry.kind) {
                case Kind::bool_value: {
                    setting.type    = VK_LAYER_SETTING_TYPE_BOOL32_EXT;
                    setting.pValues = &entry.bool_value;
                    break;
                }
                case Kind::string_value: {
                    m_string_c_strs.push_back(entry.string_value.c_str());
                    setting.type    = VK_LAYER_SETTING_TYPE_STRING_EXT;
                    setting.pValues = &m_string_c_strs.back();
                    break;
                }
            }
            m_settings.push_back(setting);
        }
    }

    [[nodiscard]] auto get_settings() const -> const std::vector<VkLayerSettingEXT>&
    {
        return m_settings;
    }

private:
    enum class Kind { bool_value, string_value };
    class Entry
    {
    public:
        const char* key          = nullptr;
        Kind        kind         = Kind::bool_value;
        VkBool32    bool_value   = VK_FALSE;
        std::string string_value;
    };

    std::vector<Entry>             m_entries;
    std::vector<const char*>       m_string_c_strs;
    std::vector<VkLayerSettingEXT> m_settings;
};

void Device_impl::refuse(std::unique_ptr<Surface_impl> surface_impl, std::vector<std::string> reasons)
{
    log_context->critical("The Vulkan device is refused, {} reason(s):", reasons.size());
    for (const std::string& reason : reasons) {
        log_context->critical("  - {}", reason);
    }

    if (m_context_window != nullptr) {
        m_context_window->register_display_changed_callback({});
    }
    surface_impl.reset();
    drain_completion_handlers(); // destroys the VkSurfaceKHR
    if (m_vulkan_device != VK_NULL_HANDLE) {
        vkDestroyDevice(m_vulkan_device, nullptr);
        m_vulkan_device = VK_NULL_HANDLE;
    }
    destroy_instance();

    Device_refused refused{std::move(reasons)};
    if (m_context_window != nullptr) {
        // A new driver does not help against a setting of the user.
        const bool is_by_setting = !m_version_settings.errors.empty() || !m_version_settings.disabled.is_empty();
        erhe::window::show_start_failure(
            m_context_window->get_window_configuration(),
            fmt::format("- {}", fmt::join(refused.get_reasons(), "\n- ")),
            is_by_setting ? erhe::window::Start_failure_advice::none : erhe::window::Start_failure_advice::graphics_driver
        );
    }
    throw refused;
}

void Device_impl::create_texture_heap_set_layout()
{
    const bool is_descriptor_indexing = (m_info.texture_heap_path == Texture_heap_path::vulkan_descriptor_indexing);

    const VkDescriptorBindingFlags binding_flags =
        VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT |
        VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT |
        VK_DESCRIPTOR_BINDING_VARIABLE_DESCRIPTOR_COUNT_BIT;

    const VkDescriptorSetLayoutBindingFlagsCreateInfo binding_flags_info{
        .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO,
        .pNext         = nullptr,
        .bindingCount  = 1,
        .pBindingFlags = &binding_flags
    };

    const VkDescriptorSetLayoutBinding binding{
        .binding            = 0,
        .descriptorType     = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount    = m_texture_heap_size,
        // COMPUTE: the ray_trace compute shader samples the heap (VUID-VkComputePipelineCreateInfo-layout-07988).
        .stageFlags         = VK_SHADER_STAGE_FRAGMENT_BIT | VK_SHADER_STAGE_COMPUTE_BIT,
        .pImmutableSamplers = nullptr
    };

    const VkDescriptorSetLayoutCreateInfo layout_create_info{
        .sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .pNext        = is_descriptor_indexing ? &binding_flags_info : nullptr,
        .flags        = is_descriptor_indexing ? static_cast<VkDescriptorSetLayoutCreateFlags>(VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT) : 0,
        .bindingCount = 1,
        .pBindings    = &binding
    };

    VkResult result = vkCreateDescriptorSetLayout(m_vulkan_device, &layout_create_info, nullptr, &m_texture_set_layout);
    if (result != VK_SUCCESS) {
        log_context->warn("Texture heap descriptor set layout creation failed with {} - textures may not work", static_cast<int32_t>(result));
        m_texture_set_layout = VK_NULL_HANDLE;
        return;
    }
    if (!is_descriptor_indexing) {
        return;
    }

    // Probe whether the driver honours small variable descriptor
    // counts. Adreno (Quest 3) returns VK_ERROR_OUT_OF_POOL_MEMORY for
    // any variable count below half the layout width, whatever the
    // pool holds, so a heap capped at a few textures could never get a
    // set; such a driver gets every heap set allocated at the full
    // layout width instead (Texture_heap_impl::allocate_new_set).
    const VkDescriptorPoolSize probe_pool_size{
        .type            = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
        .descriptorCount = 1
    };
    const VkDescriptorPoolCreateInfo probe_pool_create_info{
        .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .pNext         = nullptr,
        .flags         = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT,
        .maxSets       = 1,
        .poolSizeCount = 1,
        .pPoolSizes    = &probe_pool_size
    };
    VkDescriptorPool probe_pool = VK_NULL_HANDLE;
    result = vkCreateDescriptorPool(m_vulkan_device, &probe_pool_create_info, nullptr, &probe_pool);
    if (result != VK_SUCCESS) {
        log_context->warn("Texture heap variable count probe: vkCreateDescriptorPool() failed with {}", static_cast<int32_t>(result));
        return;
    }
    uint32_t probe_count = 1;
    const VkDescriptorSetVariableDescriptorCountAllocateInfo probe_variable_info{
        .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_VARIABLE_DESCRIPTOR_COUNT_ALLOCATE_INFO,
        .pNext              = nullptr,
        .descriptorSetCount = 1,
        .pDescriptorCounts  = &probe_count
    };
    const VkDescriptorSetAllocateInfo probe_allocate_info{
        .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .pNext              = &probe_variable_info,
        .descriptorPool     = probe_pool,
        .descriptorSetCount = 1,
        .pSetLayouts        = &m_texture_set_layout
    };
    VkDescriptorSet probe_set = VK_NULL_HANDLE;
    result = vkAllocateDescriptorSets(m_vulkan_device, &probe_allocate_info, &probe_set);
    if (result == VK_SUCCESS) {
        m_texture_heap_variable_count_minimum = 1;
    } else {
        m_texture_heap_variable_count_minimum = m_texture_heap_size;
        log_context->warn(
            "Driver refused a texture heap set with variable descriptor count 1 ({}); every heap set is allocated {} wide",
            static_cast<int32_t>(result), m_texture_heap_size
        );
    }
    vkDestroyDescriptorPool(m_vulkan_device, probe_pool, nullptr);
}

Device_impl::Device_impl(
    Device&                         device,
    const Surface_create_info&      surface_create_info,
    const Graphics_config&          graphics_config,
    const Vulkan_external_creators* vulkan_external_creators
)
    : m_context_window   {surface_create_info.context_window}
    , m_device           {device}
    , m_graphics_config  {graphics_config}
    , m_shader_monitor   {device}
    , m_version_settings {read_vulkan_version_settings(graphics_config)}
    , m_external_creators{vulkan_external_creators}
{
    if (!m_version_settings.errors.empty()) {
        refuse({}, m_version_settings.errors);
    }
    if (!m_version_settings.disabled.is_empty()) {
        log_context->warn("Turned off by ERHE_VULKAN_DISABLE: {}", to_string(m_version_settings.disabled));
    }

    {
        // Disable nuisance implicit layers, but not when RenderDoc is attached
        // (RenderDoc uses an implicit layer for Vulkan capture)
#if defined(ERHE_OS_WINDOWS)
        const bool renderdoc_attached = (GetModuleHandleA("renderdoc.dll") != nullptr);
        if (!renderdoc_attached) {
            set_env_or_warn("VK_LOADER_LAYERS_DISABLE", "~implicit~");
        }
        set_env_or_warn("DISABLE_LAYER_NV_OPTIMUS_1", "1");
        set_env_or_warn("DISABLE_LAYER_NV_GR2608_1", "1");
        set_env_or_warn("DISABLE_VULKAN_OBS_CAPTURE", "1");
#endif
#if defined(ERHE_OS_MACOS)
        //set_env_or_warn("VK_LOADER_LAYERS_DISABLE", "~implicit~");
        if (graphics_config.vulkan.use_moltenvk) {
            // Force the MoltenVK ICD (Vulkan-on-Metal). Useful when KosmicKrisp is also
            // installed, since the loader would otherwise enumerate both and may pick
            // KosmicKrisp; pinning VK_DRIVER_FILES makes the choice explicit. Prefer the
            // ICD shipped with the Vulkan SDK, falling back to a system-wide install.
            // Must be set before volkInitialize() / vkCreateInstance().
            std::string vulkan_sdk_dir;
            const char* vulkan_sdk_env = std::getenv("VULKAN_SDK");
            if ((vulkan_sdk_env != nullptr) && (vulkan_sdk_env[0] != '\0')) {
                vulkan_sdk_dir = vulkan_sdk_env;
            } else {
                vulkan_sdk_dir = find_vulkan_sdk_macos_dir();
            }
            std::error_code ec;
            std::string     icd_path;
            if (!vulkan_sdk_dir.empty()) {
                const std::string sdk_icd = fmt::format("{}/share/vulkan/icd.d/MoltenVK_icd.json", vulkan_sdk_dir);
                if (std::filesystem::exists(sdk_icd, ec)) {
                    icd_path = sdk_icd;
                }
            }
            if (icd_path.empty()) {
                const std::string system_icd = "/usr/local/share/vulkan/icd.d/MoltenVK_icd.json";
                if (std::filesystem::exists(system_icd, ec)) {
                    icd_path = system_icd;
                }
            }
            if (icd_path.empty()) {
                log_context->warn(
                    "use_moltenvk is enabled but no MoltenVK_icd.json was found "
                    "(checked the Vulkan SDK and /usr/local/share/vulkan/icd.d). Install the LunarG SDK or molten-vk."
                );
            } else {
                log_context->info("MoltenVK selected: VK_DRIVER_FILES={}", icd_path);
                set_env_or_warn("VK_DRIVER_FILES", icd_path.c_str());
            }
            if (graphics_config.vulkan.use_kosmickrisp) {
                log_context->warn("Both use_moltenvk and use_kosmickrisp are enabled; using MoltenVK (use_moltenvk takes precedence).");
            }
        }
        if (graphics_config.vulkan.use_kosmickrisp && !graphics_config.vulkan.use_moltenvk) {
            // KosmicKrisp ICD lives at <vulkan_sdk>/share/vulkan/icd.d/libkosmickrisp_icd.json
            // (LunarG SDK >= 1.4.335). Point the loader at it explicitly so it is used
            // instead of MoltenVK. Must be set before volkInitialize() / vkCreateInstance().
            //
            // VULKAN_SDK is set by the SDK's setup-env.sh and is typically present in a shell
            // that sourced it, but GUI launches on macOS (Xcode, Finder, Dock) do not inherit
            // shell environment, so fall back to scanning $HOME/VulkanSDK/*/macOS.
            std::string vulkan_sdk_dir;
            const char* vulkan_sdk_env = std::getenv("VULKAN_SDK");
            if ((vulkan_sdk_env != nullptr) && (vulkan_sdk_env[0] != '\0')) {
                vulkan_sdk_dir = vulkan_sdk_env;
                log_context->info("KosmicKrisp: using VULKAN_SDK from environment: {}", vulkan_sdk_dir);
            } else {
                vulkan_sdk_dir = find_vulkan_sdk_macos_dir();
                if (!vulkan_sdk_dir.empty()) {
                    log_context->info(
                        "KosmicKrisp: VULKAN_SDK not set in environment; using auto-detected SDK: {}",
                        vulkan_sdk_dir
                    );
                }
            }
            if (vulkan_sdk_dir.empty()) {
                log_context->warn(
                    "use_kosmickrisp is enabled but no Vulkan SDK found. "
                    "Install the LunarG SDK to ~/VulkanSDK/<version>/ or set VULKAN_SDK in the launch environment."
                );
            } else {
                const std::string icd_path = fmt::format("{}/share/vulkan/icd.d/libkosmickrisp_icd.json", vulkan_sdk_dir);
                std::error_code ec;
                if (!std::filesystem::exists(icd_path, ec)) {
                    log_context->warn(
                        "use_kosmickrisp is enabled but {} does not exist. "
                        "KosmicKrisp requires LunarG SDK 1.4.335 or newer.",
                        icd_path
                    );
                } else {
                    log_context->info("KosmicKrisp selected: VK_DRIVER_FILES={}", icd_path);
                    set_env_or_warn("VK_DRIVER_FILES", icd_path.c_str());
                }
            }
        }
#endif
    }

    VkResult result{VK_SUCCESS};

    result = volkInitialize();
    if (result != VK_SUCCESS) {
        refuse({}, { fmt::format("No Vulkan driver is installed: volkInitialize() failed with {} {}", static_cast<int32_t>(result), c_str(result)) });
    }

    m_loader_api_version = volkGetInstanceVersion();
    const uint32_t instance_api_version = choose_vulkan_version(m_version_settings.max_api_version, m_loader_api_version, m_loader_api_version);
    if (instance_api_version < vulkan_version_1_1) {
        refuse({}, check_vulkan_requirements(Vulkan_device_support{ .api_version = instance_api_version }, m_version_settings.disabled, c_vertex_feature_policy).missing);
    }

    uint32_t instance_layer_count{0};
    result = vkEnumerateInstanceLayerProperties(&instance_layer_count, nullptr);
    if (result != VK_SUCCESS) {
        log_context->critical("vkEnumerateInstanceLayerProperties() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        abort();
    }

    // Setup vulkan instance layers
    std::vector<VkLayerProperties> instance_layers(instance_layer_count);
    result = vkEnumerateInstanceLayerProperties(&instance_layer_count, instance_layers.data());
    if (result != VK_SUCCESS) {
        log_context->critical("vkEnumerateInstanceLayerProperties() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        abort();
    }
    for (const VkLayerProperties& layer : instance_layers) {
        log_debug->info(
            "Vulkan Instance Layer: {} spec_version {:08x} implementation_version {:08x} {}",
            layer.layerName,
            layer.specVersion,
            layer.implementationVersion,
            layer.description
        );
    }

    std::vector<const char*> enabled_instance_layers_c_str;
    auto check_layer = [&](const char* name, bool& enable)
    {
        for (const VkLayerProperties& layer : instance_layers) {
            if (strcmp(layer.layerName, name) == 0) {
                enabled_instance_layers_c_str.push_back(name);
                enable = true;
                log_debug->info("  Enabling {}", layer.layerName);
                return;
            }
        }
    };

    // The Khronos validation layer and RenderDoc's capture layer must not both
    // be enabled. renderdoc_capture_support covers the case where capture was
    // configured up front, but it does not cover a RenderDoc that attached
    // itself: on Android the capture layer is injected by the RenderDoc host
    // (see doc/agents/quest_renderdoc_capture.md) while renderdoc_capture_support stays
    // off, precisely so that validation remains available on runs where
    // RenderDoc is absent. Detecting the layer in the loader's own enumeration
    // is what makes the two mutually exclusive however capture was arranged -
    // and the enumeration is already in hand at exactly the point the choice is
    // made, before vkCreateInstance.
    const bool renderdoc_layer_present = std::any_of(
        instance_layers.begin(),
        instance_layers.end(),
        [](const VkLayerProperties& layer) {
            return strcmp(layer.layerName, "VK_LAYER_RENDERDOC_Capture") == 0;
        }
    );
    if (renderdoc_layer_present) {
        log_debug->info("RenderDoc capture layer is present - Vulkan validation layer will not be enabled");
    }
    // Nsight Graphics' Graphics Capture layer (versioned name,
    // VK_LAYER_NV_ngfx_capture_<release>) does not support
    // VK_EXT_present_timing (Present_timing_use).
    const bool nsight_capture_layer_present = std::any_of(
        instance_layers.begin(),
        instance_layers.end(),
        [](const VkLayerProperties& layer) {
            return std::string_view{layer.layerName}.starts_with("VK_LAYER_NV_ngfx_capture");
        }
    );
    if (nsight_capture_layer_present) {
        m_present_timing_use = Present_timing_use::blocked_by_capture_layer;
        log_context->info("Nsight Graphics capture layer is present - VK_EXT_present_timing will not be enabled");
    }

    if (
        graphics_config.vulkan.vulkan_validation_layers &&
        !graphics_config.renderdoc_capture_support &&
        !renderdoc_layer_present
    ) {
        check_layer("VK_LAYER_KHRONOS_validation", m_instance_layers.m_VK_LAYER_KHRONOS_validation);
    }

    //check_layer("VK_LAYER_LUNARG_crash_diagnostic", m_instance_layers.m_VK_LAYER_LUNARG_crash_diagnostic);

    uint32_t instance_extension_count{0};
    result = vkEnumerateInstanceExtensionProperties(nullptr, &instance_extension_count, nullptr);
    if (result != VK_SUCCESS) {
        log_context->critical("vkEnumerateInstanceExtensionProperties() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        abort();
    }
    std::vector<VkExtensionProperties> instance_extensions(instance_extension_count);
    result = vkEnumerateInstanceExtensionProperties(nullptr, &instance_extension_count, instance_extensions.data());
    if (result != VK_SUCCESS) {
        log_context->critical("vkEnumerateInstanceExtensionProperties() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        abort();
    }

    // Create vulkan instance
    const VkApplicationInfo application_info{
        .sType              = VK_STRUCTURE_TYPE_APPLICATION_INFO,
        .pNext              = nullptr,
        .pApplicationName   = "ERHE",
        .applicationVersion = 0,
        .pEngineName        = "ERHE",
        .engineVersion      = 2025012,
        .apiVersion         = instance_api_version
    };

    // Setup vulkan instance extensions

    auto is_instance_extension_advertised = [&](const char* name) -> bool {
        for (const VkExtensionProperties& extension : instance_extensions) {
            if (strcmp(extension.extensionName, name) == 0) {
                return true;
            }
        }
        return false;
    };

    // SDL_Vulkan_GetInstanceExtensions() will request KHR_SURFACE and platform specific required instance extensions.
    // Filter SDL's list against what the loader actually advertises so we don't request an extension that would make
    // vkCreateInstance() fail (the RenderDoc capture layer hides some extensions from vkEnumerateInstanceExtensionProperties).
    // VK_KHR_portability_enumeration is handled separately below: on macOS it must be enabled for MoltenVK even when it
    // is not advertised through the (RenderDoc-filtered) list, so it is intentionally not subject to this filter.
    // Headless (no native window surface): run Vulkan surfaceless with an
    // emulated swapchain. Skip all surface / swapchain instance + device
    // extensions and the present queue.
    const bool headless = (m_context_window == nullptr) || !m_context_window->has_vulkan_surface();

    std::vector<const char*> enabled_instance_extensions_c_str{};
    bool portability_enumeration_enabled = false;
    if (m_context_window != nullptr) {
        const std::vector<std::string>& required_extensions = m_context_window->get_required_vulkan_instance_extensions();
        log_debug->info("SDL_Vulkan_GetInstanceExtensions() returned {} extension(s):", required_extensions.size());
        for (const std::string& extension_name : required_extensions) {
            log_debug->info("  {}", extension_name);
        }
        for (const std::string& extension_name : required_extensions) {
            if (!is_instance_extension_advertised(extension_name.c_str())) {
                log_debug->info("  Skipping SDL-requested extension {} (not advertised by loader)", extension_name);
                continue;
            }
            enabled_instance_extensions_c_str.push_back(extension_name.c_str());
            log_debug->info("  Enabling SDL-requested extension {}", extension_name);
            if (strcmp(extension_name.c_str(), VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME) == 0) {
                portability_enumeration_enabled = true;
            }
        }
    }

#if defined(ERHE_OS_MACOS)
    // MoltenVK is a portability-subset driver: per the Vulkan spec the instance must enable
    // VK_KHR_portability_enumeration and set VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR,
    // otherwise the loader rejects MoltenVK with VK_ERROR_INCOMPATIBLE_DRIVER. The extension is
    // provided by the *loader* (whenever a portability ICD such as MoltenVK is installed), but
    // the RenderDoc capture layer does not re-advertise it through
    // vkEnumerateInstanceExtensionProperties, and current SDL does not include it in its
    // required-extension list either - so the advertised-list filter above never enables it.
    // Enable it explicitly here so MoltenVK works with or without the capture layer. On a
    // native macOS Vulkan driver (e.g. KosmicKrisp) this flag is harmless - it only widens
    // physical-device enumeration to also include portability drivers.
    if (!portability_enumeration_enabled) {
        enabled_instance_extensions_c_str.push_back(VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
        portability_enumeration_enabled = true;
        log_debug->info("  Enabling {} (macOS portability driver requirement)", VK_KHR_PORTABILITY_ENUMERATION_EXTENSION_NAME);
    }
#endif

    auto check_instance_extension = [&](const char* name, bool& enable)
    {
        for (const VkExtensionProperties& extension : instance_extensions) {
            if (strcmp(extension.extensionName, name) == 0) {
                enabled_instance_extensions_c_str.push_back(name);
                enable = true;
                log_debug->info("  Enabling {}", extension.extensionName);
                return;
            }
        }
    };

    for (const VkExtensionProperties& extension : instance_extensions) {
        log_debug->info(
            "Vulkan Instance Extension: {} spec_version {:08x}",
            extension.extensionName,
            extension.specVersion
        );
    }

    // First check extensions that have not been deprecated / promoted to core.
    // Surface-capability / swapchain-colorspace extensions are surface-dependent
    // and must not be requested in headless (surfaceless) mode.
    if (!headless) {
        check_instance_extension(VK_KHR_GET_SURFACE_CAPABILITIES_2_EXTENSION_NAME, m_instance_extensions.m_VK_KHR_get_surface_capabilities2);
        check_instance_extension(VK_KHR_SURFACE_MAINTENANCE_1_EXTENSION_NAME     , m_instance_extensions.m_VK_KHR_surface_maintenance1     );
    }
    check_instance_extension(VK_EXT_DEBUG_UTILS_EXTENSION_NAME               , m_instance_extensions.m_VK_EXT_debug_utils              );
    if (!headless) {
        check_instance_extension(VK_EXT_SWAPCHAIN_COLOR_SPACE_EXTENSION_NAME     , m_instance_extensions.m_VK_EXT_swapchain_colorspace     );
    }

    // Check extensions which are promoted to core or deprecated
    if (application_info.apiVersion < VK_API_VERSION_1_1) {
        check_instance_extension(VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME, m_instance_extensions.m_VK_KHR_get_physical_device_properties2);
    } else {
        // VK_KHR_get_surface_capabilities2 is surface-dependent (not core in 1.1);
        // do not assume it in headless mode.
        if (!headless) {
            m_instance_extensions.m_VK_KHR_get_surface_capabilities2 = true;
        }
        m_instance_extensions.m_VK_KHR_get_physical_device_properties2 = true;
    }

    m_capabilities.m_surface_capabilities2 = m_instance_extensions.m_VK_KHR_get_surface_capabilities2;

    // Also beside the KHR one: VK_EXT_swapchain_maintenance1, which a device
    // without the KHR swapchain extension (Mesa) gets, requires the EXT one.
    if (!headless) {
        check_instance_extension(VK_EXT_SURFACE_MAINTENANCE_1_EXTENSION_NAME, m_instance_extensions.m_VK_EXT_surface_maintenance1);
    }

    if (!m_instance_extensions.m_VK_EXT_debug_utils) {
        check_instance_extension(VK_EXT_DEBUG_REPORT_EXTENSION_NAME, m_instance_extensions.m_VK_EXT_debug_report);
    }

    VkInstanceCreateInfo instance_create_info = {
        .sType                   = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO,
        .pNext                   = nullptr,
        .flags                   = portability_enumeration_enabled ? static_cast<VkInstanceCreateFlags>(VK_INSTANCE_CREATE_ENUMERATE_PORTABILITY_BIT_KHR) : VkInstanceCreateFlags{0},
        .pApplicationInfo        = &application_info,
        .enabledLayerCount       = static_cast<uint32_t>(enabled_instance_layers_c_str.size()),
        .ppEnabledLayerNames     = enabled_instance_layers_c_str.data(),
        .enabledExtensionCount   = static_cast<uint32_t>(enabled_instance_extensions_c_str.size()),
        .ppEnabledExtensionNames = enabled_instance_extensions_c_str.data()
    };

    // https://vulkan.lunarg.com/doc/sdk/1.4.328.1/windows/khronos_validation_layer.html
    // https://vulkan.lunarg.com/doc/view/1.4.328.1/windows/layer_configuration.html
    // https://github.com/KhronosGroup/Vulkan-LoaderAndValidationLayers/blob/master/layers/vk_layer_settings.txt
    Validation_layer_settings                 validation_settings;
    std::vector<VkValidationFeatureEnableEXT> enabled_validation_features;
    VkValidationFeaturesEXT validation_features{
        .sType                          = VK_STRUCTURE_TYPE_VALIDATION_FEATURES_EXT,
        .pNext                          = nullptr,
        .enabledValidationFeatureCount  = 0,
        .pEnabledValidationFeatures     = nullptr,
        .disabledValidationFeatureCount = 0,
        .pDisabledValidationFeatures    = nullptr,
    };
    VkLayerSettingsCreateInfoEXT layer_settings_create_info{
        .sType        = VK_STRUCTURE_TYPE_LAYER_SETTINGS_CREATE_INFO_EXT,
        .pNext        = nullptr,
        .settingCount = 0,
        .pSettings    = nullptr,
    };
    if (m_instance_layers.m_VK_LAYER_KHRONOS_validation) {
        instance_create_info.pNext = &validation_features;
        validation_features.pNext = &layer_settings_create_info;
        enabled_validation_features.push_back(VK_VALIDATION_FEATURE_ENABLE_BEST_PRACTICES_EXT);
        if (graphics_config.vulkan.vulkan_gpu_assisted_validation) {
            // GPU-assisted validation instruments the shaders; it takes the
            // place of synchronization validation for the run (doc/agents/debugging.md).
            enabled_validation_features.push_back(VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_EXT);
            enabled_validation_features.push_back(VK_VALIDATION_FEATURE_ENABLE_GPU_ASSISTED_RESERVE_BINDING_SLOT_EXT);
            log_context->info("Vulkan GPU-assisted validation enabled");
        } else {
            enabled_validation_features.push_back(VK_VALIDATION_FEATURE_ENABLE_SYNCHRONIZATION_VALIDATION_EXT);
        }
        validation_features.enabledValidationFeatureCount = static_cast<uint32_t>(enabled_validation_features.size());
        validation_features.pEnabledValidationFeatures = enabled_validation_features.data();

        validation_settings.add_string("debug_action", "VK_DBG_LAYER_ACTION_CALLBACK");

        validation_settings.add_bool("validate_core",                     true);
        validation_settings.add_bool("check_image_layout",                true);
        validation_settings.add_bool("check_command_buffer",              true);
        validation_settings.add_bool("check_object_in_use",               true);
        validation_settings.add_bool("check_query",                       true);
        validation_settings.add_bool("check_shaders",                     true);
        validation_settings.add_bool("check_shaders_caching",             true);
        validation_settings.add_bool("unique_handles",                    true);
        validation_settings.add_bool("object_lifetime",                   true);
        validation_settings.add_bool("stateless_param",                   true);
        validation_settings.add_bool("thread_safety",                     true);
        if (graphics_config.vulkan.vulkan_gpu_assisted_validation) {
            validation_settings.add_bool("validate_gpu_based",                true);
        } else {
            validation_settings.add_bool("validate_sync",                     true);
            validation_settings.add_bool("syncval_submit_time_validation",    true);
            validation_settings.add_bool("syncval_shader_accesses_heuristic", true);
            validation_settings.add_bool("syncval_message_extra_properties",  true);
        }

        // https://github.com/KhronosGroup/Vulkan-ValidationLayers/issues/11207
        validation_settings.add_bool("validate_best_practices",           true);
        //validation_settings.add_bool("validate_best_practices_amd",       true);
        //validation_settings.add_bool("validate_best_practices_arm",       true);
        //validation_settings.add_bool("validate_best_practices_img",       true);
        //validation_settings.add_bool("validate_best_practices_nvidia",    true);

        validation_settings.finalize();

        layer_settings_create_info.settingCount = static_cast<uint32_t>(validation_settings.get_settings().size());
        layer_settings_create_info.pSettings    = validation_settings.get_settings().data();
    }

    log_context->info(
        "vkCreateInstance() with flags = 0x{:08x}, {} layer(s), {} extension(s):",
        static_cast<uint32_t>(instance_create_info.flags),
        instance_create_info.enabledLayerCount,
        instance_create_info.enabledExtensionCount
    );
    for (uint32_t i = 0; i < instance_create_info.enabledLayerCount; ++i) {
        log_context->info("  layer:     {}", instance_create_info.ppEnabledLayerNames[i]);
    }
    for (uint32_t i = 0; i < instance_create_info.enabledExtensionCount; ++i) {
        log_context->info("  extension: {}", instance_create_info.ppEnabledExtensionNames[i]);
    }

    if ((m_external_creators != nullptr) && static_cast<bool>(m_external_creators->create_instance)) {
        log_context->info("Creating Vulkan instance via external (XR) hook");
        result = m_external_creators->create_instance(&instance_create_info, &m_vulkan_instance);
    } else {
        result = vkCreateInstance(&instance_create_info, nullptr, &m_vulkan_instance);
    }
    if (result != VK_SUCCESS) {
        refuse({}, { fmt::format("vkCreateInstance() failed with {} {}", static_cast<int32_t>(result), c_str(result)) });
    }

    volkLoadInstance(m_vulkan_instance);

    // The Vulkan loader has now loaded any injected RenderDoc capture layer, so
    // this is the earliest point the in-application API can be resolved from it.
    // erhe::window's own attempt ran at window creation, before the instance
    // existed. No-op unless a capture layer was injected.
    erhe::window::try_attach_frame_capture();

    // Create vulkan surface
    std::unique_ptr<Surface_impl> surface_impl{};
    if (m_context_window != nullptr) {
        surface_impl = std::make_unique<Surface_impl>(*this, surface_create_info, headless);

        // The window-side display refresh source: the display the window is
        // on, now and whenever the window moves or that display changes
        // mode (display_refresh_resolver.hpp). The swapchain adds the
        // VK_EXT_present_timing source and the init calibration samples.
        erhe::window::Context_window* const context_window = m_context_window;
        Device* const                       owner_device   = &m_device;
        const auto feed_window_period = [context_window, owner_device]() {
            const std::string display_name = context_window->get_display_name();
            owner_device->get_display_refresh_resolver().set_window_period(
                context_window->get_display_refresh_period_seconds(),
                display_name.c_str(),
                context_window->enumerate_displays().size()
            );
            // The present calibration's cache key follows the display, its
            // mode and the fullscreen state (doc/erhe/graphics.md "Present
            // calibration cache"): a changed key re-seeds the pacer from the
            // cached entry, or clears the calibration.
            if (owner_device->refresh_present_calibration_for_display()) {
                owner_device->get_display_refresh_resolver().notify_presentation();
            }
        };
        feed_window_period();
        m_context_window->register_display_changed_callback(feed_window_period);
    }

    std::vector<const char*> device_extensions_c_str{};
    const bool physical_device_ok = choose_physical_device(surface_impl.get(), device_extensions_c_str);
    if (!physical_device_ok) {
        // NOTE: this is choose_physical_device() failing, NOT vkCreateInstance()
        // (which already succeeded above). The most common cause for the windowed
        // build is that the display is powered off / asleep / disconnected: the
        // window swapchain then has no present-capable queue, every device scores
        // 0, and no physical device is selected. A headless run is immune
        // because it is surfaceless.
        if (!headless) {
            log_context->critical(
                "No suitable Vulkan physical device with a present-capable queue was found for the window "
                "surface. This usually means the display is powered off, asleep, or disconnected (a windowed "
                "swapchain needs a present queue on the surface). Start the editor with --headless, which renders "
                "to an emulated swapchain and needs no display."
            );
        } else {
            log_context->critical("choose_physical_device() failed: no suitable Vulkan physical device was found.");
        }
        refuse(std::move(surface_impl), { "No graphics card with a suitable Vulkan driver was found." });
    }
    if (m_vulkan_api_version < vulkan_version_1_1) {
        refuse(
            std::move(surface_impl),
            check_vulkan_requirements(Vulkan_device_support{ .api_version = m_vulkan_api_version }, m_version_settings.disabled, c_vertex_feature_policy).missing
        );
    }
    const bool is_vulkan_1_2 = (m_vulkan_api_version >= vulkan_version_1_2);
    const bool is_vulkan_1_3 = (m_vulkan_api_version >= vulkan_version_1_3);
    if (!is_vulkan_1_2) {
        use_extension_commands_as_core();
    }

    if (headless) {
        // No present queue exists in headless; alias its family index to the
        // graphics family so the device-frame command pool (created on the
        // present family in ensure_device_frame_command_buffer) lands on the
        // graphics family.
        m_present_queue_family_index = m_graphics_queue_family_index;
    }

    m_memory_properties = VkPhysicalDeviceMemoryProperties2{
        .sType            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2,
        .pNext            = nullptr,
        .memoryProperties = {
            .memoryTypeCount = 0,
            .memoryTypes     = {},
            .memoryHeapCount = 0,
            .memoryHeaps     = {}
        }
    };
    vkGetPhysicalDeviceMemoryProperties2(m_vulkan_physical_device, &m_memory_properties);

    m_depth_stencil_resolve_properties = VkPhysicalDeviceDepthStencilResolveProperties{
        .sType                       = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DEPTH_STENCIL_RESOLVE_PROPERTIES,
        .pNext                       = nullptr,
        .supportedDepthResolveModes  = 0,
        .supportedStencilResolveModes= 0,
        .independentResolveNone      = VK_FALSE,
        .independentResolve          = VK_FALSE
    };
    m_driver_properties = VkPhysicalDeviceDriverProperties{
        .sType              = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DRIVER_PROPERTIES,
        .pNext              = nullptr,
        .driverID           = VK_DRIVER_ID_MAX_ENUM,
        .driverName         = {},
        .driverInfo         = {},
        .conformanceVersion = {},
    };
    // Each query struct is chained when the version in use or an enabled extension has it.
    void* properties_chain = nullptr;
    if (is_vulkan_1_2 || m_device_extensions.m_VK_KHR_depth_stencil_resolve) {
        properties_chain = &m_depth_stencil_resolve_properties;
    }
    // When VK_KHR_portability_subset is supported we chain the properties
    // struct into the property2 query below. When it is NOT supported we
    // leave m_portability_subset_properties at "no constraints" defaults
    // (alignment 1) so call sites can read the value unconditionally.
    m_portability_subset_properties = VkPhysicalDevicePortabilitySubsetPropertiesKHR{
        .sType                                = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PORTABILITY_SUBSET_PROPERTIES_KHR,
        .pNext                                = nullptr,
        .minVertexInputBindingStrideAlignment = 1u
    };
    if (m_device_extensions.m_VK_KHR_portability_subset) {
        m_portability_subset_properties.pNext = properties_chain;
        properties_chain                      = &m_portability_subset_properties;
    }
    // Acceleration structure limits (scratch buffer offset alignment, max
    // instance/primitive counts). Chained only when the extension is present;
    // the conservative 256 default keeps call sites unconditional.
    m_acceleration_structure_properties = VkPhysicalDeviceAccelerationStructurePropertiesKHR{
        .sType                                                      = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR,
        .pNext                                                      = nullptr,
        .maxGeometryCount                                           = 0,
        .maxInstanceCount                                           = 0,
        .maxPrimitiveCount                                          = 0,
        .maxPerStageDescriptorAccelerationStructures                = 0,
        .maxPerStageDescriptorUpdateAfterBindAccelerationStructures = 0,
        .maxDescriptorSetAccelerationStructures                     = 0,
        .maxDescriptorSetUpdateAfterBindAccelerationStructures      = 0,
        .minAccelerationStructureScratchOffsetAlignment             = 256u
    };
    if (m_device_extensions.m_VK_KHR_acceleration_structure) {
        m_acceleration_structure_properties.pNext = properties_chain;
        properties_chain                          = &m_acceleration_structure_properties;
    }
    if (is_vulkan_1_2 || m_device_extensions.m_VK_KHR_driver_properties) {
        m_driver_properties.pNext = properties_chain;
        properties_chain          = &m_driver_properties;
    }
    // VkPhysicalDeviceMultiviewProperties is core in Vulkan 1.1; chain
    // unconditionally on a 1.1+ device. Kept local: spliced into the local
    // physical_device_properties2.pNext, not into the m_driver_properties
    // member, so its address does not outlive this function scope.
    // The descriptor limits that bound the texture heap layout (set 1); read
    // where that layout is sized below. Maintenance3 is core in Vulkan 1.1,
    // descriptor indexing in 1.2 (and used from that version on).
    VkPhysicalDeviceMaintenance3Properties query_maintenance3_properties{};
    query_maintenance3_properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MAINTENANCE_3_PROPERTIES;
    query_maintenance3_properties.pNext = properties_chain;
    properties_chain                    = &query_maintenance3_properties;
    VkPhysicalDeviceDescriptorIndexingProperties query_descriptor_indexing_properties{};
    query_descriptor_indexing_properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_PROPERTIES;
    if (is_vulkan_1_2) {
        query_descriptor_indexing_properties.pNext = properties_chain;
        properties_chain                           = &query_descriptor_indexing_properties;
    }
    // VK_KHR_shader_float_controls, core in Vulkan 1.2 (as descriptor
    // indexing above): the fp16 denormal and rounding behaviour.
    VkPhysicalDeviceFloatControlsProperties query_float_controls_properties{};
    query_float_controls_properties.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FLOAT_CONTROLS_PROPERTIES;
    if (is_vulkan_1_2 || m_device_extensions.m_VK_KHR_shader_float_controls) {
        query_float_controls_properties.pNext = properties_chain;
        properties_chain                      = &query_float_controls_properties;
    }
    VkPhysicalDeviceMultiviewProperties query_multiview_properties{
        .sType                     = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_PROPERTIES,
        .pNext                     = properties_chain,
        .maxMultiviewViewCount     = 0,
        .maxMultiviewInstanceIndex = 0,
    };
    VkPhysicalDeviceProperties2 physical_device_properties2 {
        .sType      = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2,
        .pNext      = &query_multiview_properties,
        .properties = {}
    };
    vkGetPhysicalDeviceProperties2(m_vulkan_physical_device, &physical_device_properties2);
    VkPhysicalDeviceProperties& properties = physical_device_properties2.properties;
    m_pipeline_cache_identity.vendor_id = properties.vendorID;
    m_pipeline_cache_identity.device_id = properties.deviceID;
    static_assert(sizeof(properties.pipelineCacheUUID) == std::tuple_size<decltype(m_pipeline_cache_identity.uuid)>::value);
    std::memcpy(m_pipeline_cache_identity.uuid.data(), properties.pipelineCacheUUID, sizeof(properties.pipelineCacheUUID));
    m_pipeline_cache_path = make_pipeline_cache_path(std::filesystem::path{"pipeline_cache"}, m_pipeline_cache_identity);
    const uint32_t api_version_variant = VK_API_VERSION_VARIANT(properties.apiVersion);
    const uint32_t api_version_major   = VK_API_VERSION_MAJOR  (properties.apiVersion);
    const uint32_t api_version_minor   = VK_API_VERSION_MINOR  (properties.apiVersion);
    const uint32_t api_version_patch   = VK_API_VERSION_PATCH  (properties.apiVersion);
    const VkConformanceVersion& conformance = m_driver_properties.conformanceVersion;
    log_context->info("Vulkan physical device properties:");
    log_context->info("  API version         = {}.{}.{}.{}", api_version_major, api_version_minor, api_version_patch, api_version_variant);
    log_context->info("  Driver ID           = {} ({})",     c_str(m_driver_properties.driverID), static_cast<uint32_t>(m_driver_properties.driverID));
    log_context->info("  Driver name         = {}",          m_driver_properties.driverName);
    log_context->info("  Driver info         = {}",          m_driver_properties.driverInfo);
    log_context->info("  Driver version      = {:08x}",      properties.driverVersion);
    log_context->info("  Driver conformance  = {}",          conformance.major, conformance.minor, conformance.subminor, conformance.patch);
    log_context->info("  Vendor ID           = {:08x}",      properties.vendorID);
    log_context->info("  Device ID           = {:08x}",      properties.deviceID);
    log_context->info("  Device type         = {}",          c_str(properties.deviceType));
    log_context->info("  Device name         = {}",          properties.deviceName);
    log_context->info("  maxMultiviewViewCount     = {}",    query_multiview_properties.maxMultiviewViewCount);
    log_context->info("  maxMultiviewInstanceIndex = {}",    query_multiview_properties.maxMultiviewInstanceIndex);
    // Detach m_portability_subset_properties / m_acceleration_structure_properties
    // from the local property chain so they stay self-contained structs for
    // downstream queries.
    m_portability_subset_properties.pNext     = nullptr;
    m_acceleration_structure_properties.pNext = nullptr;
    if (m_device_extensions.m_VK_KHR_portability_subset) {
        log_context->info("Vulkan portability subset properties:");
        log_context->info(
            "  minVertexInputBindingStrideAlignment = {}",
            m_portability_subset_properties.minVertexInputBindingStrideAlignment
        );
    }

    VkPhysicalDeviceFeatures2 query_device_features{
        .sType    = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext    = nullptr,
        .features = VkPhysicalDeviceFeatures{}
    };
    VkBaseOutStructure* query_features_chain_last = reinterpret_cast<VkBaseOutStructure*>(&query_device_features);

    VkPhysicalDeviceTimelineSemaphoreFeatures query_timeline_semaphore_features = {
        .sType             = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES,
        .pNext             = nullptr,
        .timelineSemaphore = VK_FALSE
    };
    if (is_vulkan_1_2 || m_device_extensions.m_VK_KHR_timeline_semaphore) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_timeline_semaphore_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    VkPhysicalDevicePresentModeFifoLatestReadyFeaturesKHR query_present_mode_fifo_latest_ready_features{
        .sType                      = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_MODE_FIFO_LATEST_READY_FEATURES_KHR,
        .pNext                      = nullptr,
        .presentModeFifoLatestReady = VK_FALSE
    };
    m_capabilities.m_present_mode_fifo_latest_ready =
        m_device_extensions.m_VK_KHR_present_mode_fifo_latest_ready ||
        m_device_extensions.m_VK_EXT_present_mode_fifo_latest_ready;
    if (m_capabilities.m_present_mode_fifo_latest_ready) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_present_mode_fifo_latest_ready_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    // Frame pacing feature queries (implementation plan step P0.1).
    VkPhysicalDevicePresentIdFeaturesKHR query_present_id_features{
        .sType     = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR,
        .pNext     = nullptr,
        .presentId = VK_FALSE
    };
    if (m_device_extensions.m_VK_KHR_present_id) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_present_id_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }
    VkPhysicalDevicePresentWaitFeaturesKHR query_present_wait_features{
        .sType       = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR,
        .pNext       = nullptr,
        .presentWait = VK_FALSE
    };
    if (m_device_extensions.m_VK_KHR_present_wait) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_present_wait_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }
    VkPhysicalDevicePresentId2FeaturesKHR query_present_id2_features{
        .sType      = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR,
        .pNext      = nullptr,
        .presentId2 = VK_FALSE
    };
    if (m_device_extensions.m_VK_KHR_present_id2) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_present_id2_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }
    // Required for SPIR-V with OpExtInstWithForwardRefsKHR (forward references
    // inside glslang's non-semantic shader debug info); see the extension probe
    // in choose_physical_device.
    VkPhysicalDeviceShaderRelaxedExtendedInstructionFeaturesKHR query_shader_relaxed_extended_instruction_features{
        .sType                            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_RELAXED_EXTENDED_INSTRUCTION_FEATURES_KHR,
        .pNext                            = nullptr,
        .shaderRelaxedExtendedInstruction = VK_FALSE
    };
    if (m_device_extensions.m_VK_KHR_shader_relaxed_extended_instruction) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_shader_relaxed_extended_instruction_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }
    // Device fault reporting (VK_KHR_device_fault / VK_EXT_device_fault). Both
    // gate vkGetDeviceFaultReportsKHR / vkGetDeviceFaultInfoEXT behind a
    // deviceFault feature bit that has to be enabled at device creation, so
    // an extension probe alone is not enough - query the feature here and
    // mirror it into the create-time chain below.
    VkPhysicalDeviceFaultFeaturesKHR query_fault_features{
        .sType                         = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_KHR,
        .pNext                         = nullptr,
        .deviceFault                   = VK_FALSE,
        .deviceFaultVendorBinary       = VK_FALSE,
        .deviceFaultReportMasked       = VK_FALSE,
        .deviceFaultDeviceLostOnMasked = VK_FALSE
    };
    if (m_device_extensions.m_VK_KHR_device_fault) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_fault_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }
    VkPhysicalDeviceFaultFeaturesEXT query_fault_features_ext{
        .sType                   = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT,
        .pNext                   = nullptr,
        .deviceFault             = VK_FALSE,
        .deviceFaultVendorBinary = VK_FALSE
    };
    if (m_device_extensions.m_VK_EXT_device_fault) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_fault_features_ext);
        query_features_chain_last        = query_features_chain_last->pNext;
    }
    VkPhysicalDeviceAddressBindingReportFeaturesEXT query_address_binding_report_features{
        .sType                = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT,
        .pNext                = nullptr,
        .reportAddressBinding = VK_FALSE
    };
    if (m_device_extensions.m_VK_EXT_device_address_binding_report) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_address_binding_report_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }
    VkPhysicalDevicePresentWait2FeaturesKHR query_present_wait2_features{
        .sType        = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_2_FEATURES_KHR,
        .pNext        = nullptr,
        .presentWait2 = VK_FALSE
    };
    if (m_device_extensions.m_VK_KHR_present_wait2) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_present_wait2_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }
    VkPhysicalDevicePresentTimingFeaturesEXT query_present_timing_features{
        .sType                 = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT,
        .pNext                 = nullptr,
        .presentTiming         = VK_FALSE,
        .presentAtAbsoluteTime = VK_FALSE,
        .presentAtRelativeTime = VK_FALSE
    };
    if (m_device_extensions.m_VK_EXT_present_timing) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_present_timing_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }
    // Host query reset (core 1.2): backs the frame-bracket query ring
    // (implementation plan step P0.3) - reset from the CPU in acquire_frame_slot
    // without needing a command buffer.
    VkPhysicalDeviceHostQueryResetFeatures query_host_query_reset_features{
        .sType          = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES,
        .pNext          = nullptr,
        .hostQueryReset = VK_FALSE
    };
    if (is_vulkan_1_2 || m_device_extensions.m_VK_EXT_host_query_reset) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_host_query_reset_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    m_capabilities.m_surface_maintenance1 =
        m_instance_extensions.m_VK_KHR_surface_maintenance1 ||
        m_instance_extensions.m_VK_EXT_surface_maintenance1;

    VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT query_swapchain_maintenance_features{
        .sType                 = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT,
        .pNext                 = nullptr,
        .swapchainMaintenance1 = VK_FALSE,
    };
    m_capabilities.m_swapchain_maintenance1 =
        m_device_extensions.m_VK_KHR_swapchain_maintenance1 ||
        m_device_extensions.m_VK_EXT_swapchain_maintenance1;
    if (m_capabilities.m_swapchain_maintenance1) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_swapchain_maintenance_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    VkPhysicalDeviceDescriptorIndexingFeatures query_descriptor_indexing_features{
        .sType                                              = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES,
        .pNext                                              = nullptr,
        .shaderInputAttachmentArrayDynamicIndexing          = VK_FALSE,
        .shaderUniformTexelBufferArrayDynamicIndexing       = VK_FALSE,
        .shaderStorageTexelBufferArrayDynamicIndexing       = VK_FALSE,
        .shaderUniformBufferArrayNonUniformIndexing         = VK_FALSE,
        .shaderSampledImageArrayNonUniformIndexing          = VK_FALSE,
        .shaderStorageBufferArrayNonUniformIndexing         = VK_FALSE,
        .shaderStorageImageArrayNonUniformIndexing          = VK_FALSE,
        .shaderInputAttachmentArrayNonUniformIndexing       = VK_FALSE,
        .shaderUniformTexelBufferArrayNonUniformIndexing    = VK_FALSE,
        .shaderStorageTexelBufferArrayNonUniformIndexing    = VK_FALSE,
        .descriptorBindingUniformBufferUpdateAfterBind      = VK_FALSE,
        .descriptorBindingSampledImageUpdateAfterBind       = VK_FALSE,
        .descriptorBindingStorageImageUpdateAfterBind       = VK_FALSE,
        .descriptorBindingStorageBufferUpdateAfterBind      = VK_FALSE,
        .descriptorBindingUniformTexelBufferUpdateAfterBind = VK_FALSE,
        .descriptorBindingStorageTexelBufferUpdateAfterBind = VK_FALSE,
        .descriptorBindingUpdateUnusedWhilePending          = VK_FALSE,
        .descriptorBindingPartiallyBound                    = VK_FALSE,
        .descriptorBindingVariableDescriptorCount           = VK_FALSE,
        .runtimeDescriptorArray                             = VK_FALSE,
    };
    if (is_vulkan_1_2) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_descriptor_indexing_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    VkPhysicalDeviceVulkan11Features query_vulkan_11_features{
        .sType                              = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES,
        .pNext                              = nullptr,
        .storageBuffer16BitAccess           = VK_FALSE,
        .uniformAndStorageBuffer16BitAccess = VK_FALSE,
        .storagePushConstant16              = VK_FALSE,
        .storageInputOutput16               = VK_FALSE,
        .multiview                          = VK_FALSE,
        .multiviewGeometryShader            = VK_FALSE,
        .multiviewTessellationShader        = VK_FALSE,
        .variablePointersStorageBuffer      = VK_FALSE,
        .variablePointers                   = VK_FALSE,
        .protectedMemory                    = VK_FALSE,
        .samplerYcbcrConversion             = VK_FALSE,
        .shaderDrawParameters               = VK_FALSE,
    };
    // VkPhysicalDeviceVulkan11Features is new in Vulkan 1.2; 1.1 has one struct per feature.
    VkPhysicalDeviceShaderDrawParametersFeatures query_shader_draw_parameters_features{
        .sType                = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_DRAW_PARAMETERS_FEATURES,
        .pNext                = nullptr,
        .shaderDrawParameters = VK_FALSE,
    };
    if (is_vulkan_1_2) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_vulkan_11_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    } else {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_shader_draw_parameters_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    VkPhysicalDeviceVulkan13Features query_vulkan_13_features{
        .sType                                              = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext                                              = nullptr,
        .robustImageAccess                                  = VK_FALSE,
        .inlineUniformBlock                                 = VK_FALSE,
        .descriptorBindingInlineUniformBlockUpdateAfterBind = VK_FALSE,
        .pipelineCreationCacheControl                       = VK_FALSE,
        .privateData                                        = VK_FALSE,
        .shaderDemoteToHelperInvocation                     = VK_FALSE,
        .shaderTerminateInvocation                          = VK_FALSE,
        .subgroupSizeControl                                = VK_FALSE,
        .computeFullSubgroups                               = VK_FALSE,
        .synchronization2                                   = VK_FALSE,
        .textureCompressionASTC_HDR                         = VK_FALSE,
        .shaderZeroInitializeWorkgroupMemory                = VK_FALSE,
        .dynamicRendering                                   = VK_FALSE,
        .shaderIntegerDotProduct                            = VK_FALSE,
        .maintenance4                                       = VK_FALSE,
    };
    if (is_vulkan_1_3) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_vulkan_13_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    // Promoted to core in Vulkan 1.2; the extension struct is still a
    // valid alias of VkPhysicalDeviceVulkan12Features::shaderFloat16 /
    // shaderInt8 on 1.2+ devices.
    VkPhysicalDeviceShaderFloat16Int8Features query_shader_float16_int8_features{
        .sType         = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES,
        .pNext         = nullptr,
        .shaderFloat16 = VK_FALSE,
        .shaderInt8    = VK_FALSE,
    };
    if (is_vulkan_1_2 || m_device_extensions.m_VK_KHR_shader_float16_int8) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_shader_float16_int8_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    // VK_KHR_16bit_storage, promoted to Vulkan 1.1 core. Aliases
    // VkPhysicalDeviceVulkan11Features bits of the same name; safe to
    // chain unconditionally on a 1.1+ device.
    VkPhysicalDevice16BitStorageFeatures query_16bit_storage_features{
        .sType                              = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_16BIT_STORAGE_FEATURES,
        .pNext                              = nullptr,
        .storageBuffer16BitAccess           = VK_FALSE,
        .uniformAndStorageBuffer16BitAccess = VK_FALSE,
        .storagePushConstant16              = VK_FALSE,
        .storageInputOutput16               = VK_FALSE,
    };
    {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_16bit_storage_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    // VK_KHR_multiview, promoted to Vulkan 1.1 core. Aliases
    // VkPhysicalDeviceVulkan11Features bits of the same name; safe to
    // chain unconditionally on a 1.1+ device.
    VkPhysicalDeviceMultiviewFeatures query_multiview_features{
        .sType                        = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MULTIVIEW_FEATURES,
        .pNext                        = nullptr,
        .multiview                    = VK_FALSE,
        .multiviewGeometryShader      = VK_FALSE,
        .multiviewTessellationShader  = VK_FALSE,
    };
    {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_multiview_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    // VK_EXT_fragment_density_map (OpenXR fixed foveated rendering). Unlike the
    // 1.1-core features above this is a non-core extension, so the feature struct
    // is chained only when the device advertises the extension.
    VkPhysicalDeviceFragmentDensityMapFeaturesEXT query_fragment_density_map_features{
        .sType                                 = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT,
        .pNext                                 = nullptr,
        .fragmentDensityMap                    = VK_FALSE,
        .fragmentDensityMapDynamic             = VK_FALSE,
        .fragmentDensityMapNonSubsampledImages = VK_FALSE,
    };
    if (m_device_extensions.m_VK_EXT_fragment_density_map) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_fragment_density_map_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    // GPU ray tracing: VK_KHR_acceleration_structure + VK_KHR_ray_query,
    // plus bufferDeviceAddress (core 1.2; acceleration structure builds
    // consume buffer device addresses). Queried only when the extensions are
    // advertised -- any device advertising VK_KHR_acceleration_structure is
    // 1.1+ and recognizes VkPhysicalDeviceBufferDeviceAddressFeatures.
    const bool has_ray_query_extensions =
        m_device_extensions.m_VK_KHR_acceleration_structure &&
        m_device_extensions.m_VK_KHR_ray_query &&
        m_device_extensions.m_VK_KHR_deferred_host_operations;
    VkPhysicalDeviceAccelerationStructureFeaturesKHR query_acceleration_structure_features{
        .sType                                                 = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
        .pNext                                                 = nullptr,
        .accelerationStructure                                 = VK_FALSE,
        .accelerationStructureCaptureReplay                    = VK_FALSE,
        .accelerationStructureIndirectBuild                    = VK_FALSE,
        .accelerationStructureHostCommands                     = VK_FALSE,
        .descriptorBindingAccelerationStructureUpdateAfterBind = VK_FALSE,
    };
    VkPhysicalDeviceRayQueryFeaturesKHR query_ray_query_features{
        .sType    = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR,
        .pNext    = nullptr,
        .rayQuery = VK_FALSE,
    };
    VkPhysicalDeviceBufferDeviceAddressFeatures query_buffer_device_address_features{
        .sType                            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES,
        .pNext                            = nullptr,
        .bufferDeviceAddress              = VK_FALSE,
        .bufferDeviceAddressCaptureReplay = VK_FALSE,
        .bufferDeviceAddressMultiDevice   = VK_FALSE,
    };
    VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR query_ray_tracing_position_fetch_features{
        .sType                   = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR,
        .pNext                   = nullptr,
        .rayTracingPositionFetch = VK_FALSE,
    };
    if (has_ray_query_extensions) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_acceleration_structure_features);
        query_features_chain_last        = query_features_chain_last->pNext;
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_ray_query_features);
        query_features_chain_last        = query_features_chain_last->pNext;
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_buffer_device_address_features);
        query_features_chain_last        = query_features_chain_last->pNext;
        if (m_device_extensions.m_VK_KHR_ray_tracing_position_fetch) {
            query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&query_ray_tracing_position_fetch_features);
            query_features_chain_last        = query_features_chain_last->pNext;
        }
    }

    // When VK_KHR_portability_subset is NOT advertised the device is fully
    // featured by definition, so we synthesise an all-VK_TRUE struct here.
    // When it IS advertised we chain into the features2 query and the driver
    // overwrites the per-bit defaults below.
    m_portability_subset_features = VkPhysicalDevicePortabilitySubsetFeaturesKHR{
        .sType                                  = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PORTABILITY_SUBSET_FEATURES_KHR,
        .pNext                                  = nullptr,
        .constantAlphaColorBlendFactors         = VK_TRUE,
        .events                                 = VK_TRUE,
        .imageViewFormatReinterpretation        = VK_TRUE,
        .imageViewFormatSwizzle                 = VK_TRUE,
        .imageView2DOn3DImage                   = VK_TRUE,
        .multisampleArrayImage                  = VK_TRUE,
        .mutableComparisonSamplers              = VK_TRUE,
        .pointPolygons                          = VK_TRUE,
        .samplerMipLodBias                      = VK_TRUE,
        .separateStencilMaskRef                 = VK_TRUE,
        .shaderSampleRateInterpolationFunctions = VK_TRUE,
        .tessellationIsolines                   = VK_TRUE,
        .tessellationPointMode                  = VK_TRUE,
        .triangleFans                           = VK_TRUE,
        .vertexAttributeAccessBeyondStride      = VK_TRUE,
    };
    if (m_device_extensions.m_VK_KHR_portability_subset) {
        query_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&m_portability_subset_features);
        query_features_chain_last        = query_features_chain_last->pNext;
    }

    vkGetPhysicalDeviceFeatures2(m_vulkan_physical_device, &query_device_features);
    if (!is_vulkan_1_2) {
        query_vulkan_11_features.shaderDrawParameters = query_shader_draw_parameters_features.shaderDrawParameters;
    }

    // A disabled feature reads as one the device lacks from here on; the two disabled extensions are not enabled at all.
    {
        const Vulkan_optional_feature_set& disabled = m_version_settings.disabled;
        if (disabled.contains(Vulkan_optional_feature::synchronization2)) {
            query_vulkan_13_features.synchronization2 = VK_FALSE;
        }
        if (disabled.contains(Vulkan_optional_feature::descriptor_indexing)) {
            query_descriptor_indexing_features       = VkPhysicalDeviceDescriptorIndexingFeatures{};
            query_descriptor_indexing_features.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES;
        }
        if (disabled.contains(Vulkan_optional_feature::shader_clip_distance)) {
            query_device_features.features.shaderClipDistance = VK_FALSE;
        }
        if (disabled.contains(Vulkan_optional_feature::multi_draw_indirect)) {
            query_device_features.features.multiDrawIndirect = VK_FALSE;
        }
        if (disabled.contains(Vulkan_optional_feature::vertex_pipeline_stores_and_atomics)) {
            query_device_features.features.vertexPipelineStoresAndAtomics = VK_FALSE;
        }
        if (disabled.contains(Vulkan_optional_feature::host_query_reset)) {
            query_host_query_reset_features.hostQueryReset = VK_FALSE;
        }
    }

    // Frame pacing capability tier resolution
    // (doc/frame_pacing/capability_tiers.md section 2). Feature-confirmed:
    // extension presence alone is not enough.
    m_capabilities.m_present_id =
        (query_present_id_features.presentId   == VK_TRUE) ||
        (query_present_id2_features.presentId2 == VK_TRUE);
    m_capabilities.m_present_wait =
        (query_present_wait_features.presentWait   == VK_TRUE) ||
        (query_present_wait2_features.presentWait2 == VK_TRUE);
    m_capabilities.m_present_timing =
        (query_present_timing_features.presentTiming == VK_TRUE) &&
        (query_present_timing_features.presentAtAbsoluteTime == VK_TRUE);
    m_capabilities.m_present_at_absolute_time = query_present_timing_features.presentAtAbsoluteTime == VK_TRUE;
    m_capabilities.m_present_at_relative_time = query_present_timing_features.presentAtRelativeTime == VK_TRUE;
    // Calibrated timestamps need more than the extension: a host time domain
    // the driver advertises AND this platform can read, paired with the
    // device domain. Passing an unadvertised domain is a spec violation
    // (VUID-VkCalibratedTimestampInfoKHR-timeDomain-02354) - MoltenVK and
    // KosmicKrisp offer CLOCK_MONOTONIC_RAW but not CLOCK_MONOTONIC.
    select_calibrated_host_time_domain();
    m_capabilities.m_calibrated_timestamps =
        (m_device_extensions.m_VK_KHR_calibrated_timestamps || m_device_extensions.m_VK_EXT_calibrated_timestamps) &&
        (get_calibrated_host_time_domain() != VK_TIME_DOMAIN_DEVICE_KHR);
    m_host_query_reset = query_host_query_reset_features.hostQueryReset == VK_TRUE;
    // VK_GOOGLE_display_timing has no feature struct; its times are in the
    // platform's presentation clock, which display_timing_to_seconds()
    // (vulkan_swapchain.cpp) converts on Apple only so far.
#if defined(__APPLE__)
    m_capabilities.m_display_timing = m_device_extensions.m_VK_GOOGLE_display_timing;
#endif
    m_capabilities.m_frame_pacing_tier_w =
        m_capabilities.m_present_id   &&
        m_capabilities.m_present_wait &&
        (
            (m_capabilities.m_present_timing && m_capabilities.m_calibrated_timestamps) ||
            m_capabilities.m_display_timing
        );
    log_context->info("Frame pacing capabilities:");
    log_context->info("  present_id            = {}", m_capabilities.m_present_id);
    log_context->info("  present_wait          = {}", m_capabilities.m_present_wait);
    log_context->info("  present_timing        = {}", m_capabilities.m_present_timing);
    log_context->info("  display_timing        = {}", m_capabilities.m_display_timing);
    log_context->info("  calibrated_timestamps = {}", m_capabilities.m_calibrated_timestamps);

    // Tier resolution (P4.2): capabilities + the frame_pacing_tier config.
    // Must happen HERE, before the surface picks its present mode below
    // (use_physical_device -> choose_present_mode): the resolved tier owns
    // that decision - tier W wants fifo_latest_ready + present timing,
    // tier S wants plain FIFO + minimum image count (backpressure for the
    // slop servo, claim C21a).
    {
        const std::string& requested = get_graphics_config().frame_pacing_tier;
        if (requested == "off") {
            m_frame_pacing_tier = Frame_pacing_tier::off;
        } else if (get_graphics_config().force_disable_vsync) {
            // choose_present_mode() then prefers IMMEDIATE, which gives
            // neither tier the presentation backpressure it paces against.
            // The flag asks for unpaced frames, so the tier is OFF even
            // when IMMEDIATE is unavailable or a tier was requested (as on
            // Metal).
            m_frame_pacing_tier = Frame_pacing_tier::off;
            log_context->info("frame pacing: force_disable_vsync leaves no presentation backpressure; tier OFF");
        } else if (requested == "s") {
            m_frame_pacing_tier = Frame_pacing_tier::slop_servo;
        } else if (requested == "w") {
            if (m_capabilities.m_frame_pacing_tier_w) {
                m_frame_pacing_tier = Frame_pacing_tier::full;
            } else {
                log_context->warn("frame_pacing_tier 'w' forced but tier W capabilities are missing; using tier S");
                m_frame_pacing_tier = Frame_pacing_tier::slop_servo;
            }
        } else {
            if (requested != "auto") {
                log_context->warn("frame_pacing_tier '{}' not recognized; using 'auto'", requested);
            }
            // Plain FIFO is mandatory in Vulkan, so tier S is always
            // available as the fallback.
            m_frame_pacing_tier = m_capabilities.m_frame_pacing_tier_w
                ? Frame_pacing_tier::full
                : Frame_pacing_tier::slop_servo;
        }
    }
    log_context->info(
        "  frame pacing tier     = {}",
        (m_frame_pacing_tier == Frame_pacing_tier::full)       ? "W (full pacing)" :
        (m_frame_pacing_tier == Frame_pacing_tier::slop_servo) ? "S (slop-servo fallback)" :
                                                                 "OFF"
    );

    // Detach m_portability_subset_features from the local feature chain so
    // its pNext doesn't dangle after locals here go out of scope.
    m_portability_subset_features.pNext = nullptr;

    if (m_device_extensions.m_VK_KHR_portability_subset) {
        const VkPhysicalDevicePortabilitySubsetFeaturesKHR& p = m_portability_subset_features;
        log_context->info("Vulkan portability subset features:");
        log_context->info("  constantAlphaColorBlendFactors         = {}", p.constantAlphaColorBlendFactors         == VK_TRUE);
        log_context->info("  events                                 = {}", p.events                                 == VK_TRUE);
        log_context->info("  imageViewFormatReinterpretation        = {}", p.imageViewFormatReinterpretation        == VK_TRUE);
        log_context->info("  imageViewFormatSwizzle                 = {}", p.imageViewFormatSwizzle                 == VK_TRUE);
        log_context->info("  imageView2DOn3DImage                   = {}", p.imageView2DOn3DImage                   == VK_TRUE);
        log_context->info("  multisampleArrayImage                  = {}", p.multisampleArrayImage                  == VK_TRUE);
        log_context->info("  mutableComparisonSamplers              = {}", p.mutableComparisonSamplers              == VK_TRUE);
        log_context->info("  pointPolygons                          = {}", p.pointPolygons                          == VK_TRUE);
        log_context->info("  samplerMipLodBias                      = {}", p.samplerMipLodBias                      == VK_TRUE);
        log_context->info("  separateStencilMaskRef                 = {}", p.separateStencilMaskRef                 == VK_TRUE);
        log_context->info("  shaderSampleRateInterpolationFunctions = {}", p.shaderSampleRateInterpolationFunctions == VK_TRUE);
        log_context->info("  tessellationIsolines                   = {}", p.tessellationIsolines                   == VK_TRUE);
        log_context->info("  tessellationPointMode                  = {}", p.tessellationPointMode                  == VK_TRUE);
        log_context->info("  triangleFans                           = {}", p.triangleFans                           == VK_TRUE);
        log_context->info("  vertexAttributeAccessBeyondStride      = {}", p.vertexAttributeAccessBeyondStride      == VK_TRUE);
    }

    bool debug_callback_registered = false;
    if (m_instance_extensions.m_VK_EXT_debug_utils) {
        VkDebugUtilsMessageTypeFlagsEXT message_types =
            VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT    |
            VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        // Address binding events arrive at info severity; the callback logs
        // them at debug level under erhe.graphics.debug and returns.
        VkDebugUtilsMessageSeverityFlagsEXT message_severities =
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT |
            VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT;
        if (m_device_extensions.m_VK_EXT_device_address_binding_report && log_debug->should_log(spdlog::level::debug)) {
            message_types      |= VK_DEBUG_UTILS_MESSAGE_TYPE_DEVICE_ADDRESS_BINDING_BIT_EXT;
            message_severities |= VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT;
        }
        const VkDebugUtilsMessengerCreateInfoEXT debug_utils_messenger_create_info{
            .sType           = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT,
            .pNext           = nullptr,
            .flags           = 0,
            // Verbose/info severities produce a steady stream of driver-
            // side chatter even without validation layers (e.g. MoltenVK
            // emits "Created 3 swapchain images..." on every swapchain
            // recreation, which on live resize fires per frame), so info is
            // only requested for the address binding events above.
            .messageSeverity = message_severities,
            .messageType     = message_types,
            .pfnUserCallback = Device_impl_debug_utils_messenger_callback,
            .pUserData       = static_cast<void*>(this)
        };
        result = vkCreateDebugUtilsMessengerEXT(
            m_vulkan_instance,
            &debug_utils_messenger_create_info,
            nullptr,
            &m_debug_utils_messenger
        );
        if (result == VK_SUCCESS) {
            debug_callback_registered = true;
            Scoped_debug_group_impl::s_enabled = true;
        } else {
            log_context->warn("vkCreateDebugUtilsMessengerEXT() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        }
    }
    if (m_instance_extensions.m_VK_EXT_debug_report && !debug_callback_registered) {
        const VkDebugReportCallbackCreateInfoEXT debug_report_callback_create_info{
            .sType       = VK_STRUCTURE_TYPE_DEBUG_REPORT_CALLBACK_CREATE_INFO_EXT,
            .pNext       = nullptr,
            .flags       =
                VK_DEBUG_REPORT_INFORMATION_BIT_EXT         |
                VK_DEBUG_REPORT_WARNING_BIT_EXT             |
                VK_DEBUG_REPORT_PERFORMANCE_WARNING_BIT_EXT |
                VK_DEBUG_REPORT_ERROR_BIT_EXT               |
                VK_DEBUG_REPORT_DEBUG_BIT_EXT,
            .pfnCallback = Device_impl_debug_report_callback,
            .pUserData   = static_cast<void*>(this),
        };
        result = vkCreateDebugReportCallbackEXT(
            m_vulkan_instance,
            &debug_report_callback_create_info,
            nullptr,
            &m_debug_report_callback
        );
        if (result != VK_SUCCESS) {
            log_context->warn("vkCreateDebugReportCallbackEXT() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        }
    }

    const float queue_priority = 1.0f;
    const VkDeviceQueueCreateInfo queue_create_info = {
        .sType            = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO,
        .pNext            = nullptr,
        .flags            = 0,
        .queueFamilyIndex = m_graphics_queue_family_index,
        .queueCount       = 1,
        .pQueuePriorities = &queue_priority,
    };

    // Validate required features
    const VkPhysicalDeviceFeatures& qf = query_device_features.features;
    {
        const VkPhysicalDeviceDescriptorIndexingFeatures& di = query_descriptor_indexing_features;
        const Vulkan_device_support support{
            .api_version                                 = m_vulkan_api_version,
            .timeline_semaphore                          = (query_timeline_semaphore_features.timelineSemaphore == VK_TRUE),
            .create_renderpass2                          = is_vulkan_1_2 || m_device_extensions.m_VK_KHR_create_renderpass2,
            .shader_sampled_image_array_dynamic_indexing = (qf.shaderSampledImageArrayDynamicIndexing == VK_TRUE),
            .synchronization2                            = (query_vulkan_13_features.synchronization2 == VK_TRUE),
            .runtime_descriptor_array                    = (di.runtimeDescriptorArray == VK_TRUE),
            .descriptor_binding_partially_bound          = (di.descriptorBindingPartiallyBound == VK_TRUE),
            .descriptor_binding_variable_count           = (di.descriptorBindingVariableDescriptorCount == VK_TRUE),
            .sampled_image_update_after_bind             = (di.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE),
            .push_descriptor                             = m_device_extensions.m_VK_KHR_push_descriptor,
            .shader_clip_distance                        = (qf.shaderClipDistance == VK_TRUE),
            .vertex_pipeline_stores_and_atomics          = (qf.vertexPipelineStoresAndAtomics == VK_TRUE)
        };
        const Vulkan_requirements_result requirements = check_vulkan_requirements(support, m_version_settings.disabled, c_vertex_feature_policy);
        for (const std::string& warning : requirements.warnings) {
            log_startup->warn("Vulkan: {}", warning);
        }
        if (!requirements.missing.empty()) {
            refuse(std::move(surface_impl), requirements.missing);
        }
        m_info.texture_heap_path = choose_texture_heap_path(support);
        if (!support.synchronization2) {
            use_lowered_synchronization2((qf.geometryShader == VK_TRUE) ? Geometry_shader_stage::enabled : Geometry_shader_stage::disabled);
        }
        log_startup->info("Vulkan barriers and submits: {}", support.synchronization2 ? "synchronization2" : "Vulkan 1.0 commands (no synchronization2)");
    }

    // Log optional feature availability
    log_startup->info("Vulkan device features:");
    log_startup->info("  vertexPipelineStoresAndAtomics = {}", qf.vertexPipelineStoresAndAtomics == VK_TRUE);
    log_startup->info("  multiDrawIndirect              = {}", qf.multiDrawIndirect  == VK_TRUE);
    log_startup->info("  drawIndirectFirstInstance      = {}", qf.drawIndirectFirstInstance == VK_TRUE);
    log_startup->info("  samplerAnisotropy              = {}", qf.samplerAnisotropy  == VK_TRUE);
    log_startup->info("  independentBlend               = {}", qf.independentBlend   == VK_TRUE);
    log_startup->info("  shaderClipDistance             = {}", qf.shaderClipDistance == VK_TRUE);
    log_startup->info("  shaderCullDistance             = {}", qf.shaderCullDistance == VK_TRUE);
    log_startup->info("  shaderInt64                    = {}", qf.shaderInt64        == VK_TRUE);

    VkPhysicalDeviceFeatures2 set_device_features{
        .sType    = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2,
        .pNext    = nullptr,
        .features = {
            .robustBufferAccess                      = VK_FALSE,
            .fullDrawIndexUint32                     = VK_FALSE,
            // erhe samples cube-map-array textures (e.g. the point-light cube
            // shadow maps) via samplerCubeArray, whose SPIR-V declares the
            // SampledCubeArray capability. That capability requires the
            // imageCubeArray device feature to be enabled, else shaders trip
            // VUID-VkShaderModuleCreateInfo-pCode-08740. Desktop drivers do not
            // enforce it; KosmicKrisp / the validation layer do.
            .imageCubeArray                          = qf.imageCubeArray,
            .independentBlend                        = qf.independentBlend,
            .geometryShader                          = qf.geometryShader,
            .tessellationShader                      = VK_FALSE,
            .sampleRateShading                       = qf.sampleRateShading,
            .dualSrcBlend                            = VK_FALSE,
            .logicOp                                 = VK_FALSE,
            .multiDrawIndirect                       = qf.multiDrawIndirect,
            // A non-zero firstInstance in an indirect draw command requires
            // this feature (VUID-VkDrawIndexedIndirectCommand-firstInstance-00554);
            // Device_info::use_base_instance reports it.
            .drawIndirectFirstInstance               = qf.drawIndirectFirstInstance,
            .depthClamp                              = qf.depthClamp,
            .depthBiasClamp                          = VK_FALSE,
            .fillModeNonSolid                        = VK_FALSE,
            .depthBounds                             = VK_FALSE,
            .wideLines                               = VK_FALSE,
            .largePoints                             = VK_FALSE,
            .alphaToOne                              = VK_FALSE,
            .multiViewport                           = VK_FALSE,
            .samplerAnisotropy                       = qf.samplerAnisotropy,
            .textureCompressionETC2                  = VK_FALSE,
            // ASTC 4x4 sampled images: the KTX2 loader transcodes to ASTC when
            // get_format_properties(format_astc_4x4_srgb) reports support, which
            // comes from the physical device regardless of enabled features, so
            // the feature must be on whenever the device has it.
            .textureCompressionASTC_LDR              = qf.textureCompressionASTC_LDR,
            // BC1..BC7 sampled images (e.g. DDS textures from glTF MSFT_texture_dds)
            .textureCompressionBC                    = qf.textureCompressionBC,
            .occlusionQueryPrecise                   = VK_FALSE,
            .pipelineStatisticsQuery                 = qf.pipelineStatisticsQuery,
            .vertexPipelineStoresAndAtomics          = qf.vertexPipelineStoresAndAtomics,
            // Storage writes and atomics from fragment shaders: the raster
            // occlusion test's visibility bits (Device_info::
            // fragment_stores_and_atomics).
            .fragmentStoresAndAtomics                = qf.fragmentStoresAndAtomics,
            .shaderTessellationAndGeometryPointSize  = VK_FALSE,
            .shaderImageGatherExtended               = VK_FALSE,
            .shaderStorageImageExtendedFormats       = VK_FALSE,
            // OpenXR runtimes (e.g. SteamVR) can inject internal compositor
            // shaders through xrCreateVulkanDeviceKHR that declare the
            // StorageImageMultisample SPIR-V capability. Enable the feature
            // when the physical device supports it so those shaders pass
            // VUID-VkShaderModuleCreateInfo-pCode-08740.
            .shaderStorageImageMultisample           = qf.shaderStorageImageMultisample,
            .shaderStorageImageReadWithoutFormat     = VK_FALSE,
            .shaderStorageImageWriteWithoutFormat    = VK_FALSE,
            .shaderUniformBufferArrayDynamicIndexing = VK_FALSE,
            .shaderSampledImageArrayDynamicIndexing  = qf.shaderSampledImageArrayDynamicIndexing,
            .shaderStorageBufferArrayDynamicIndexing = VK_FALSE,
            .shaderStorageImageArrayDynamicIndexing  = VK_FALSE,
            .shaderClipDistance                      = qf.shaderClipDistance,
            .shaderCullDistance                      = qf.shaderCullDistance,
            .shaderFloat64                           = VK_FALSE,
            .shaderInt64                             = qf.shaderInt64,
            .shaderInt16                             = VK_FALSE,
            .shaderResourceResidency                 = VK_FALSE,
            .shaderResourceMinLod                    = VK_FALSE,
            .sparseBinding                           = VK_FALSE,
            .sparseResidencyBuffer                   = VK_FALSE,
            .sparseResidencyImage2D                  = VK_FALSE,
            .sparseResidencyImage3D                  = VK_FALSE,
            .sparseResidency2Samples                 = VK_FALSE,
            .sparseResidency4Samples                 = VK_FALSE,
            .sparseResidency8Samples                 = VK_FALSE,
            .sparseResidency16Samples                = VK_FALSE,
            .sparseResidencyAliased                  = VK_FALSE,
            .variableMultisampleRate                 = VK_FALSE,
            .inheritedQueries                        = VK_FALSE,
        }
    };
    VkBaseOutStructure* set_features_chain_last = reinterpret_cast<VkBaseOutStructure*>(&set_device_features);

    VkPhysicalDeviceTimelineSemaphoreFeatures set_timeline_semaphore_features = {
        .sType             = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES,
        .pNext             = nullptr,
        .timelineSemaphore = query_timeline_semaphore_features.timelineSemaphore
    };
    {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_timeline_semaphore_features);
        set_features_chain_last        = set_features_chain_last->pNext;
    }

    VkPhysicalDeviceSwapchainMaintenance1FeaturesEXT set_swapchain_maintenance_features{
        .sType                 = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SWAPCHAIN_MAINTENANCE_1_FEATURES_EXT,
        .pNext                 = nullptr,
        .swapchainMaintenance1 = query_swapchain_maintenance_features.swapchainMaintenance1
    };
    if (m_capabilities.m_swapchain_maintenance1) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_swapchain_maintenance_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        if (set_swapchain_maintenance_features.swapchainMaintenance1 == VK_TRUE) {
            log_debug->debug("Enabled feature swapchain maintenance1");
        }
    }
    VkPhysicalDevicePresentModeFifoLatestReadyFeaturesKHR set_present_mode_fifo_latest_ready_features{
        .sType                      = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_MODE_FIFO_LATEST_READY_FEATURES_KHR,
        .pNext                      = nullptr,
        .presentModeFifoLatestReady = query_present_mode_fifo_latest_ready_features.presentModeFifoLatestReady
    };
    if (m_capabilities.m_present_mode_fifo_latest_ready) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_present_mode_fifo_latest_ready_features);
        set_features_chain_last = set_features_chain_last->pNext;
        if (query_present_mode_fifo_latest_ready_features.presentModeFifoLatestReady == VK_TRUE) {
            log_debug->debug("Enabled feature present mode fifo latest ready");
        }
    }

    // Frame pacing feature enables (implementation plan step P0.1): enable
    // exactly what the query reported for each probed extension.
    VkPhysicalDevicePresentIdFeaturesKHR set_present_id_features{
        .sType     = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_FEATURES_KHR,
        .pNext     = nullptr,
        .presentId = query_present_id_features.presentId
    };
    if (m_device_extensions.m_VK_KHR_present_id) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_present_id_features);
        set_features_chain_last        = set_features_chain_last->pNext;
    }
    VkPhysicalDevicePresentWaitFeaturesKHR set_present_wait_features{
        .sType       = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_FEATURES_KHR,
        .pNext       = nullptr,
        .presentWait = query_present_wait_features.presentWait
    };
    if (m_device_extensions.m_VK_KHR_present_wait) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_present_wait_features);
        set_features_chain_last        = set_features_chain_last->pNext;
    }
    VkPhysicalDevicePresentId2FeaturesKHR set_present_id2_features{
        .sType      = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_ID_2_FEATURES_KHR,
        .pNext      = nullptr,
        .presentId2 = query_present_id2_features.presentId2
    };
    if (m_device_extensions.m_VK_KHR_present_id2) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_present_id2_features);
        set_features_chain_last        = set_features_chain_last->pNext;
    }
    VkPhysicalDeviceShaderRelaxedExtendedInstructionFeaturesKHR set_shader_relaxed_extended_instruction_features{
        .sType                            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_RELAXED_EXTENDED_INSTRUCTION_FEATURES_KHR,
        .pNext                            = nullptr,
        .shaderRelaxedExtendedInstruction = query_shader_relaxed_extended_instruction_features.shaderRelaxedExtendedInstruction
    };
    if (m_device_extensions.m_VK_KHR_shader_relaxed_extended_instruction) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_shader_relaxed_extended_instruction_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        if (query_shader_relaxed_extended_instruction_features.shaderRelaxedExtendedInstruction == VK_TRUE) {
            log_debug->debug("Enabled feature shader relaxed extended instruction");
        }
    }
    // deviceFaultVendorBinary stays off: the vendor binary crash dump is an
    // opaque blob that only the vendor's own tooling can read, and enabling it
    // makes the driver retain extra state per submission. The report we log
    // (fault flags, description, fault/instruction addresses, vendor fault
    // codes) needs deviceFault only. The two masked-fault bits are KHR-only
    // opt-ins for non-fatal faults; we want the classic device-lost behavior.
    VkPhysicalDeviceFaultFeaturesKHR set_fault_features{
        .sType                         = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_KHR,
        .pNext                         = nullptr,
        .deviceFault                   = query_fault_features.deviceFault,
        .deviceFaultVendorBinary       = VK_FALSE,
        .deviceFaultReportMasked       = VK_FALSE,
        .deviceFaultDeviceLostOnMasked = VK_FALSE
    };
    if (m_device_extensions.m_VK_KHR_device_fault) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_fault_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        m_device_fault_report_khr = (query_fault_features.deviceFault == VK_TRUE);
    }
    VkPhysicalDeviceFaultFeaturesEXT set_fault_features_ext{
        .sType                   = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FAULT_FEATURES_EXT,
        .pNext                   = nullptr,
        .deviceFault             = query_fault_features_ext.deviceFault,
        .deviceFaultVendorBinary = VK_FALSE
    };
    if (m_device_extensions.m_VK_EXT_device_fault) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_fault_features_ext);
        set_features_chain_last        = set_features_chain_last->pNext;
        m_device_fault_report_ext = (query_fault_features_ext.deviceFault == VK_TRUE);
    }
    log_startup->info("  deviceFault                    = {}", has_device_fault_report());
    VkPhysicalDeviceAddressBindingReportFeaturesEXT set_address_binding_report_features{
        .sType                = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ADDRESS_BINDING_REPORT_FEATURES_EXT,
        .pNext                = nullptr,
        .reportAddressBinding = query_address_binding_report_features.reportAddressBinding
    };
    if (m_device_extensions.m_VK_EXT_device_address_binding_report) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_address_binding_report_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        m_report_address_binding = (query_address_binding_report_features.reportAddressBinding == VK_TRUE);
    }
    log_startup->info("  reportAddressBinding           = {}", m_report_address_binding);
    VkPhysicalDevicePresentWait2FeaturesKHR set_present_wait2_features{
        .sType        = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_WAIT_2_FEATURES_KHR,
        .pNext        = nullptr,
        .presentWait2 = query_present_wait2_features.presentWait2
    };
    if (m_device_extensions.m_VK_KHR_present_wait2) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_present_wait2_features);
        set_features_chain_last        = set_features_chain_last->pNext;
    }
    VkPhysicalDevicePresentTimingFeaturesEXT set_present_timing_features{
        .sType                 = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PRESENT_TIMING_FEATURES_EXT,
        .pNext                 = nullptr,
        .presentTiming         = query_present_timing_features.presentTiming,
        .presentAtAbsoluteTime = query_present_timing_features.presentAtAbsoluteTime,
        .presentAtRelativeTime = query_present_timing_features.presentAtRelativeTime
    };
    if (m_device_extensions.m_VK_EXT_present_timing) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_present_timing_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        if (set_present_timing_features.presentTiming == VK_TRUE) {
            log_debug->debug("Enabled feature present timing");
        }
    }
    VkPhysicalDeviceHostQueryResetFeatures set_host_query_reset_features{
        .sType          = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_HOST_QUERY_RESET_FEATURES,
        .pNext          = nullptr,
        .hostQueryReset = query_host_query_reset_features.hostQueryReset
    };
    if (m_host_query_reset) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_host_query_reset_features);
        set_features_chain_last        = set_features_chain_last->pNext;
    }

    VkPhysicalDeviceDescriptorIndexingFeatures set_descriptor_indexing_features{
        .sType                                              = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES,
        .pNext                                              = nullptr,
        .shaderInputAttachmentArrayDynamicIndexing          = query_descriptor_indexing_features.shaderInputAttachmentArrayDynamicIndexing,
        .shaderUniformTexelBufferArrayDynamicIndexing       = query_descriptor_indexing_features.shaderUniformTexelBufferArrayDynamicIndexing,
        .shaderStorageTexelBufferArrayDynamicIndexing       = query_descriptor_indexing_features.shaderStorageTexelBufferArrayDynamicIndexing,
        .shaderUniformBufferArrayNonUniformIndexing         = query_descriptor_indexing_features.shaderUniformBufferArrayNonUniformIndexing,
        .shaderSampledImageArrayNonUniformIndexing          = query_descriptor_indexing_features.shaderSampledImageArrayNonUniformIndexing,
        .shaderStorageBufferArrayNonUniformIndexing         = query_descriptor_indexing_features.shaderStorageBufferArrayNonUniformIndexing,
        .shaderStorageImageArrayNonUniformIndexing          = query_descriptor_indexing_features.shaderStorageImageArrayNonUniformIndexing,
        .shaderInputAttachmentArrayNonUniformIndexing       = query_descriptor_indexing_features.shaderInputAttachmentArrayNonUniformIndexing,
        .shaderUniformTexelBufferArrayNonUniformIndexing    = query_descriptor_indexing_features.shaderUniformTexelBufferArrayNonUniformIndexing,
        .shaderStorageTexelBufferArrayNonUniformIndexing    = query_descriptor_indexing_features.shaderStorageTexelBufferArrayNonUniformIndexing,
        .descriptorBindingUniformBufferUpdateAfterBind      = query_descriptor_indexing_features.descriptorBindingUniformBufferUpdateAfterBind,
        .descriptorBindingSampledImageUpdateAfterBind       = query_descriptor_indexing_features.descriptorBindingSampledImageUpdateAfterBind,
        .descriptorBindingStorageImageUpdateAfterBind       = query_descriptor_indexing_features.descriptorBindingStorageImageUpdateAfterBind,
        .descriptorBindingStorageBufferUpdateAfterBind      = query_descriptor_indexing_features.descriptorBindingStorageBufferUpdateAfterBind,
        .descriptorBindingUniformTexelBufferUpdateAfterBind = query_descriptor_indexing_features.descriptorBindingUniformTexelBufferUpdateAfterBind,
        .descriptorBindingStorageTexelBufferUpdateAfterBind = query_descriptor_indexing_features.descriptorBindingStorageTexelBufferUpdateAfterBind,
        .descriptorBindingUpdateUnusedWhilePending          = query_descriptor_indexing_features.descriptorBindingUpdateUnusedWhilePending,
        .descriptorBindingPartiallyBound                    = query_descriptor_indexing_features.descriptorBindingPartiallyBound,
        .descriptorBindingVariableDescriptorCount           = query_descriptor_indexing_features.descriptorBindingVariableDescriptorCount,
        .runtimeDescriptorArray                             = query_descriptor_indexing_features.runtimeDescriptorArray,
    };
    if (is_vulkan_1_2) {
        const VkPhysicalDeviceDescriptorIndexingFeatures& di = query_descriptor_indexing_features;
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_descriptor_indexing_features);
        set_features_chain_last        = set_features_chain_last->pNext ;
        log_startup->info("  runtimeDescriptorArray                       = {}", di.runtimeDescriptorArray == VK_TRUE);
        log_startup->info("  descriptorBindingPartiallyBound              = {}", di.descriptorBindingPartiallyBound == VK_TRUE);
        log_startup->info("  descriptorBindingVariableDescriptorCount     = {}", di.descriptorBindingVariableDescriptorCount == VK_TRUE);
        log_startup->info("  descriptorBindingSampledImageUpdateAfterBind = {}", di.descriptorBindingSampledImageUpdateAfterBind == VK_TRUE);
    }

    // VkPhysicalDeviceVulkan11Features subsumes VkPhysicalDevice16BitStorageFeatures
    // and VkPhysicalDeviceMultiviewFeatures (and several other 1.1-promoted
    // feature structs). Per VUID-VkDeviceCreateInfo-pNext-02829, the chain
    // must not include both the 1.1 Features struct AND any of the granular
    // structs it subsumes - the spec disallows aliasing the same feature
    // through two different paths. So we set the 16bit-storage and multiview
    // flags directly on this struct and skip pushing the granular versions
    // onto the chain below.
    VkPhysicalDeviceVulkan11Features set_vulkan_11_features{
        .sType                              = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_1_FEATURES,
        .pNext                              = nullptr,
        .storageBuffer16BitAccess           = query_16bit_storage_features.storageBuffer16BitAccess,
        .uniformAndStorageBuffer16BitAccess = query_16bit_storage_features.uniformAndStorageBuffer16BitAccess,
        .storagePushConstant16              = query_16bit_storage_features.storagePushConstant16,
        .storageInputOutput16               = query_16bit_storage_features.storageInputOutput16,
        .multiview                          = query_multiview_features.multiview,
        .multiviewGeometryShader            = query_multiview_features.multiviewGeometryShader,
        .multiviewTessellationShader        = query_multiview_features.multiviewTessellationShader,
        .variablePointersStorageBuffer      = VK_FALSE,
        .variablePointers                   = VK_FALSE,
        .protectedMemory                    = VK_FALSE,
        .samplerYcbcrConversion             = VK_FALSE,
        .shaderDrawParameters               = query_vulkan_11_features.shaderDrawParameters,
    };
    VkPhysicalDevice16BitStorageFeatures         set_16bit_storage_features         = query_16bit_storage_features;
    VkPhysicalDeviceMultiviewFeatures            set_multiview_features             = query_multiview_features;
    VkPhysicalDeviceShaderDrawParametersFeatures set_shader_draw_parameters_features = query_shader_draw_parameters_features;
    set_16bit_storage_features         .pNext = nullptr;
    set_multiview_features             .pNext = nullptr;
    set_shader_draw_parameters_features.pNext = nullptr;
    {
        if (is_vulkan_1_2) {
            set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_vulkan_11_features);
            set_features_chain_last        = set_features_chain_last->pNext;
        } else {
            set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_16bit_storage_features);
            set_features_chain_last        = set_features_chain_last->pNext;
            set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_multiview_features);
            set_features_chain_last        = set_features_chain_last->pNext;
            set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_shader_draw_parameters_features);
            set_features_chain_last        = set_features_chain_last->pNext;
        }
        if (set_vulkan_11_features.storageBuffer16BitAccess           == VK_TRUE) log_debug->debug("Enabled feature storageBuffer16BitAccess");
        if (set_vulkan_11_features.uniformAndStorageBuffer16BitAccess == VK_TRUE) log_debug->debug("Enabled feature uniformAndStorageBuffer16BitAccess");
        if (set_vulkan_11_features.storagePushConstant16              == VK_TRUE) log_debug->debug("Enabled feature storagePushConstant16");
        if (set_vulkan_11_features.storageInputOutput16               == VK_TRUE) log_debug->debug("Enabled feature storageInputOutput16");
        if (set_vulkan_11_features.multiview                          == VK_TRUE) log_debug->debug("Enabled feature multiview");
        if (set_vulkan_11_features.multiviewGeometryShader            == VK_TRUE) log_debug->debug("Enabled feature multiviewGeometryShader");
        if (set_vulkan_11_features.multiviewTessellationShader        == VK_TRUE) log_debug->debug("Enabled feature multiviewTessellationShader");
        if (set_vulkan_11_features.shaderDrawParameters               == VK_TRUE) log_debug->debug("Enabled feature shaderDrawParameters");
    }

    // A portability-subset device (MoltenVK) treats every portability feature
    // not enabled here as unsupported; enable each one the device reports.
    VkPhysicalDevicePortabilitySubsetFeaturesKHR set_portability_subset_features = m_portability_subset_features;
    set_portability_subset_features.pNext = nullptr;
    if (m_device_extensions.m_VK_KHR_portability_subset) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_portability_subset_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        log_debug->debug("Enabled portability subset features as queried");
    }

    VkPhysicalDeviceVulkan13Features set_vulkan_13_features{
        .sType                                              = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES,
        .pNext                                              = nullptr,
        .robustImageAccess                                  = VK_FALSE,
        .inlineUniformBlock                                 = VK_FALSE,
        .descriptorBindingInlineUniformBlockUpdateAfterBind = VK_FALSE,
        .pipelineCreationCacheControl                       = VK_FALSE,
        .privateData                                        = VK_FALSE,
        .shaderDemoteToHelperInvocation                     = query_vulkan_13_features.shaderDemoteToHelperInvocation,
        .shaderTerminateInvocation                          = VK_FALSE,
        .subgroupSizeControl                                = VK_FALSE,
        .computeFullSubgroups                               = VK_FALSE,
        .synchronization2                                   = query_vulkan_13_features.synchronization2,
        .textureCompressionASTC_HDR                         = VK_FALSE,
        .shaderZeroInitializeWorkgroupMemory                = VK_FALSE,
        .dynamicRendering                                   = query_vulkan_13_features.dynamicRendering,
        .shaderIntegerDotProduct                            = VK_FALSE,
        .maintenance4                                       = VK_FALSE,
    };
    if (is_vulkan_1_3) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_vulkan_13_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        if (set_vulkan_13_features.synchronization2 == VK_TRUE) {
            log_debug->debug("Enabled feature synchronization2");
        }
        if (set_vulkan_13_features.dynamicRendering == VK_TRUE) {
            log_debug->debug("Enabled feature dynamicRendering");
        }
    }

    VkPhysicalDeviceShaderFloat16Int8Features set_shader_float16_int8_features{
        .sType         = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES,
        .pNext         = nullptr,
        .shaderFloat16 = query_shader_float16_int8_features.shaderFloat16,
        .shaderInt8    = query_shader_float16_int8_features.shaderInt8,
    };
    if ((set_shader_float16_int8_features.shaderFloat16 == VK_TRUE) ||
        (set_shader_float16_int8_features.shaderInt8    == VK_TRUE)) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_shader_float16_int8_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        if (set_shader_float16_int8_features.shaderFloat16 == VK_TRUE) {
            log_debug->debug("Enabled feature shaderFloat16");
        }
        if (set_shader_float16_int8_features.shaderInt8 == VK_TRUE) {
            log_debug->debug("Enabled feature shaderInt8");
        }
    }
    log_startup->info("  shaderFloat16                  = {}", query_shader_float16_int8_features.shaderFloat16 == VK_TRUE);
    log_startup->info("  shaderInt8                     = {}", query_shader_float16_int8_features.shaderInt8    == VK_TRUE);

    // VK_EXT_fragment_density_map: enable exactly the bits the device advertised.
    // Only chain it when the extension is present and fragmentDensityMap is
    // supported; enabling an unsupported feature would fail device creation.
    VkPhysicalDeviceFragmentDensityMapFeaturesEXT set_fragment_density_map_features{
        .sType                                 = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FRAGMENT_DENSITY_MAP_FEATURES_EXT,
        .pNext                                 = nullptr,
        .fragmentDensityMap                    = query_fragment_density_map_features.fragmentDensityMap,
        .fragmentDensityMapDynamic             = query_fragment_density_map_features.fragmentDensityMapDynamic,
        .fragmentDensityMapNonSubsampledImages = query_fragment_density_map_features.fragmentDensityMapNonSubsampledImages,
    };
    if (m_device_extensions.m_VK_EXT_fragment_density_map && (set_fragment_density_map_features.fragmentDensityMap == VK_TRUE)) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_fragment_density_map_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        log_debug->debug("Enabled feature fragmentDensityMap");
        if (set_fragment_density_map_features.fragmentDensityMapNonSubsampledImages == VK_TRUE) {
            log_debug->debug("Enabled feature fragmentDensityMapNonSubsampledImages");
        }
    }
    log_startup->info("  fragmentDensityMap                    = {}", query_fragment_density_map_features.fragmentDensityMap                    == VK_TRUE);
    log_startup->info("  fragmentDensityMapDynamic             = {}", query_fragment_density_map_features.fragmentDensityMapDynamic             == VK_TRUE);
    log_startup->info("  fragmentDensityMapNonSubsampledImages = {}", query_fragment_density_map_features.fragmentDensityMapNonSubsampledImages == VK_TRUE);

    // GPU ray tracing: enable exactly the three features the ray-query path
    // needs (acceleration structure builds, ray queries in shaders, buffer
    // device addresses for build inputs and scratch). Optional bits such as
    // host commands and capture replay stay off.
    const bool enable_ray_query =
        has_ray_query_extensions &&
        (query_acceleration_structure_features.accelerationStructure == VK_TRUE) &&
        (query_ray_query_features.rayQuery                           == VK_TRUE) &&
        (query_buffer_device_address_features.bufferDeviceAddress    == VK_TRUE);
    VkPhysicalDeviceAccelerationStructureFeaturesKHR set_acceleration_structure_features{
        .sType                                                 = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR,
        .pNext                                                 = nullptr,
        .accelerationStructure                                 = VK_TRUE,
        .accelerationStructureCaptureReplay                    = VK_FALSE,
        .accelerationStructureIndirectBuild                    = VK_FALSE,
        .accelerationStructureHostCommands                     = VK_FALSE,
        .descriptorBindingAccelerationStructureUpdateAfterBind = VK_FALSE,
    };
    VkPhysicalDeviceRayQueryFeaturesKHR set_ray_query_features{
        .sType    = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR,
        .pNext    = nullptr,
        .rayQuery = VK_TRUE,
    };
    VkPhysicalDeviceBufferDeviceAddressFeatures set_buffer_device_address_features{
        .sType                            = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES,
        .pNext                            = nullptr,
        .bufferDeviceAddress              = VK_TRUE,
        .bufferDeviceAddressCaptureReplay = VK_FALSE,
        .bufferDeviceAddressMultiDevice   = VK_FALSE,
    };
    const bool enable_ray_tracing_position_fetch =
        enable_ray_query &&
        m_device_extensions.m_VK_KHR_ray_tracing_position_fetch &&
        (query_ray_tracing_position_fetch_features.rayTracingPositionFetch == VK_TRUE);
    VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR set_ray_tracing_position_fetch_features{
        .sType                   = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR,
        .pNext                   = nullptr,
        .rayTracingPositionFetch = VK_TRUE,
    };
    if (enable_ray_query) {
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_acceleration_structure_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_ray_query_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_buffer_device_address_features);
        set_features_chain_last        = set_features_chain_last->pNext;
        log_debug->debug("Enabled features accelerationStructure + rayQuery + bufferDeviceAddress");
        if (enable_ray_tracing_position_fetch) {
            set_features_chain_last->pNext = reinterpret_cast<VkBaseOutStructure*>(&set_ray_tracing_position_fetch_features);
            set_features_chain_last        = set_features_chain_last->pNext;
            log_debug->debug("Enabled feature rayTracingPositionFetch");
        }
    }
    log_startup->info("  accelerationStructure          = {}", query_acceleration_structure_features.accelerationStructure           == VK_TRUE);
    log_startup->info("  rayQuery                       = {}", query_ray_query_features.rayQuery                                     == VK_TRUE);
    log_startup->info("  bufferDeviceAddress            = {}", query_buffer_device_address_features.bufferDeviceAddress              == VK_TRUE);
    log_startup->info("  rayTracingPositionFetch        = {}", query_ray_tracing_position_fetch_features.rayTracingPositionFetch     == VK_TRUE);

    // 16bit storage and multiview feature flags are folded into
    // set_vulkan_11_features above; the granular VkPhysicalDevice16BitStorageFeatures
    // and VkPhysicalDeviceMultiviewFeatures structs would alias the same
    // feature bits and trip VUID-VkDeviceCreateInfo-pNext-02829, so we
    // only log the queried availability here for parity with the other
    // feature reports.
    log_startup->info("  storageBuffer16BitAccess           = {}", query_16bit_storage_features.storageBuffer16BitAccess           == VK_TRUE);
    log_startup->info("  uniformAndStorageBuffer16BitAccess = {}", query_16bit_storage_features.uniformAndStorageBuffer16BitAccess == VK_TRUE);
    log_startup->info("  storagePushConstant16              = {}", query_16bit_storage_features.storagePushConstant16              == VK_TRUE);
    log_startup->info("  storageInputOutput16               = {}", query_16bit_storage_features.storageInputOutput16               == VK_TRUE);
    log_startup->info("  multiview                          = {}", query_multiview_features.multiview                   == VK_TRUE);
    log_startup->info("  multiviewGeometryShader            = {}", query_multiview_features.multiviewGeometryShader     == VK_TRUE);
    log_startup->info("  multiviewTessellationShader        = {}", query_multiview_features.multiviewTessellationShader == VK_TRUE);

    const VkDeviceCreateInfo device_create_info = {
        .sType                   = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO,
        .pNext                   = &set_device_features,
        .flags                   = 0,
        .queueCreateInfoCount    = 1,
        .pQueueCreateInfos       = &queue_create_info,
        .enabledLayerCount       = 0,
        .ppEnabledLayerNames     = nullptr,
        .enabledExtensionCount   = static_cast<uint32_t>(device_extensions_c_str.size()),
        .ppEnabledExtensionNames = device_extensions_c_str.data(),
        .pEnabledFeatures        = nullptr
    };
    if ((m_external_creators != nullptr) && static_cast<bool>(m_external_creators->create_device)) {
        log_context->info("Creating Vulkan device via external (XR) hook");
        result = m_external_creators->create_device(m_vulkan_physical_device, &device_create_info, &m_vulkan_device);
    } else {
        result = vkCreateDevice(m_vulkan_physical_device, &device_create_info, nullptr, &m_vulkan_device);
    }
    if (result != VK_SUCCESS) {
        refuse(std::move(surface_impl), { fmt::format("vkCreateDevice() failed with {} {}", static_cast<int32_t>(result), c_str(result)) });
    }

    if (surface_impl && !surface_impl->use_physical_device(m_vulkan_physical_device)) {
        refuse(std::move(surface_impl), { "Vulkan surface is not suitable" });
    }
    m_surface = std::make_unique<Surface>(std::move(surface_impl));

    VmaAllocatorCreateInfo vma_create_info{
        // VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT is deliberately NOT
        // set here. It is allocator-wide: VMA stamps
        // VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT onto every block it allocates
        // (vk_mem_alloc.h, canContainBufferWithDeviceAddress defaults to true
        // for block allocations), so setting it on the main allocator would
        // request device addresses for texture memory and for every plain
        // buffer, none of which ever has its address taken. The separate
        // m_vma_device_address_allocator below carries the flag and serves
        // exactly the buffers that need it; see
        // Device_impl::get_allocator_for_buffer_usage().
        .flags                          =
            // Driver-reported heap budgets for vmaGetHeapBudgets(); the
            // flag is only valid when VK_EXT_memory_budget was enabled on
            // the device (VMA falls back to internal estimates without it).
            (m_device_extensions.m_VK_EXT_memory_budget ? static_cast<VmaAllocatorCreateFlags>(VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT) : VmaAllocatorCreateFlags{0}),
        .physicalDevice                 = m_vulkan_physical_device, // VkPhysicalDevice VMA_NOT_NULL physicalDevice;
        .device                         = m_vulkan_device,          // VkDevice VMA_NOT_NULL device;
        .preferredLargeHeapBlockSize    = 0,
        .pAllocationCallbacks           = nullptr,
        .pDeviceMemoryCallbacks         = nullptr,
        .pHeapSizeLimit                 = nullptr,
        .pVulkanFunctions               = nullptr,
        .instance                       = m_vulkan_instance,
        .vulkanApiVersion               = m_vulkan_api_version,
#if VMA_EXTERNAL_MEMORY
        .pTypeExternalMemoryHandleTypes = nullptr
#endif
    };

    VmaVulkanFunctions vma_vulkan_functions{};
    result = vmaImportVulkanFunctionsFromVolk(&vma_create_info, &vma_vulkan_functions);
    if (result != VK_SUCCESS) {
        log_context->critical("vmaImportVulkanFunctionsFromVolk() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        abort();
    }
    vma_create_info.pVulkanFunctions = &vma_vulkan_functions;

    result = vmaCreateAllocator(&vma_create_info, &m_vma_allocator);
    if (result != VK_SUCCESS) {
        log_context->critical("vmaCreateAllocator() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        abort();
    }

    // Buffers created with Buffer_usage::shader_device_address (ray tracing
    // build inputs / scratch / acceleration structure storage, and the mesh
    // memory vertex+index pools that serve as build input) need their backing
    // memory allocated with VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT. Only this
    // second allocator carries the flag, so only those buffers pay for it.
    // Not created at all when ray tracing is off: no buffer can then carry
    // shader_device_address usage, and get_allocator_for_buffer_usage()
    // falls back to the main allocator.
    if (enable_ray_query) {
        VmaAllocatorCreateInfo device_address_vma_create_info = vma_create_info;
        device_address_vma_create_info.flags |= VMA_ALLOCATOR_CREATE_BUFFER_DEVICE_ADDRESS_BIT;
        result = vmaCreateAllocator(&device_address_vma_create_info, &m_vma_device_address_allocator);
        if (result != VK_SUCCESS) {
            log_context->critical(
                "vmaCreateAllocator() for device address buffers failed with {} {}",
                static_cast<int32_t>(result), c_str(result)
            );
            abort();
        }
        log_startup->info("Created separate VMA allocator for buffer device address allocations");
    }

    vkGetDeviceQueue(m_vulkan_device, m_graphics_queue_family_index, 0, &m_vulkan_graphics_queue);
    if (m_vulkan_graphics_queue == VK_NULL_HANDLE) {
        log_context->critical("vkGetDeviceQueue() returned VK_NULL_HANDLE for graphics queue");
        abort();
    }
    s_device_impl = this;

    if (m_surface && !headless) {
        vkGetDeviceQueue(m_vulkan_device, m_present_queue_family_index, 0, &m_vulkan_present_queue);
        if (m_vulkan_present_queue == VK_NULL_HANDLE) {
            log_context->critical("vkGetDeviceQueue() returned VK_NULL_HANDLE for present queue");
            abort();
        }
    }

    // Create one VkCommandPool per (frame_in_flight_slot, thread_slot)
    // pair, all on the graphics queue family. TRANSIENT_BIT signals the
    // driver that buffers allocated from these pools are short-lived,
    // and we reset each pool wholesale (not per-buffer) when the
    // owning frame-in-flight slot's submit fence completes.
    for (size_t frame_slot = 0; frame_slot < s_number_of_frames_in_flight; ++frame_slot) {
        for (unsigned int thread_slot = 0; thread_slot < s_number_of_thread_slots; ++thread_slot) {
            const VkCommandPoolCreateInfo pool_create_info{
                .sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                .pNext            = nullptr,
                .flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
                .queueFamilyIndex = m_graphics_queue_family_index
            };
            Per_thread_command_pool& pool = m_command_pools[frame_slot][thread_slot];
            const VkResult pool_result = vkCreateCommandPool(m_vulkan_device, &pool_create_info, nullptr, &pool.command_pool);
            if (pool_result != VK_SUCCESS) {
                log_context->critical(
                    "vkCreateCommandPool() failed with {} {} for (frame_slot={}, thread_slot={})",
                    static_cast<int32_t>(pool_result), c_str(pool_result), frame_slot, thread_slot
                );
                abort();
            }
            set_debug_label(
                VK_OBJECT_TYPE_COMMAND_POOL,
                reinterpret_cast<uint64_t>(pool.command_pool),
                fmt::format("Device cb pool (frame_slot={}, thread_slot={})", frame_slot, thread_slot).c_str()
            );
        }

        // The device-internal frame-end pool and its one cb (frame bracket
        // end timestamp, recorded by end_frame).
        const VkCommandPoolCreateInfo frame_end_pool_create_info{
            .sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
            .pNext            = nullptr,
            .flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
            .queueFamilyIndex = m_graphics_queue_family_index
        };
        const VkResult frame_end_pool_result = vkCreateCommandPool(
            m_vulkan_device, &frame_end_pool_create_info, nullptr, &m_frame_end_command_pools[frame_slot]
        );
        if (frame_end_pool_result != VK_SUCCESS) {
            log_context->critical(
                "vkCreateCommandPool() failed with {} {} for frame-end pool (frame_slot={})",
                static_cast<int32_t>(frame_end_pool_result), c_str(frame_end_pool_result), frame_slot
            );
            abort();
        }
        set_debug_label(
            VK_OBJECT_TYPE_COMMAND_POOL,
            reinterpret_cast<uint64_t>(m_frame_end_command_pools[frame_slot]),
            fmt::format("Device frame-end cb pool (frame_slot={})", frame_slot).c_str()
        );
        const VkCommandBufferAllocateInfo frame_end_allocate_info{
            .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .pNext              = nullptr,
            .commandPool        = m_frame_end_command_pools[frame_slot],
            .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 3
        };
        std::array<VkCommandBuffer, 3> frame_end_command_buffers{};
        const VkResult frame_end_cb_result = vkAllocateCommandBuffers(
            m_vulkan_device, &frame_end_allocate_info, frame_end_command_buffers.data()
        );
        m_frame_end_command_buffers      [frame_slot] = frame_end_command_buffers[0];
        m_frame_gap_begin_command_buffers[frame_slot] = frame_end_command_buffers[1];
        m_frame_gap_end_command_buffers  [frame_slot] = frame_end_command_buffers[2];
        if (frame_end_cb_result != VK_SUCCESS) {
            log_context->critical(
                "vkAllocateCommandBuffers() failed with {} {} for frame-end cb (frame_slot={})",
                static_cast<int32_t>(frame_end_cb_result), c_str(frame_end_cb_result), frame_slot
            );
            abort();
        }
        set_debug_label(
            VK_OBJECT_TYPE_COMMAND_BUFFER,
            reinterpret_cast<uint64_t>(m_frame_end_command_buffers[frame_slot]),
            fmt::format("Device frame-end cb (frame_slot={})", frame_slot).c_str()
        );
        set_debug_label(
            VK_OBJECT_TYPE_COMMAND_BUFFER,
            reinterpret_cast<uint64_t>(m_frame_gap_begin_command_buffers[frame_slot]),
            fmt::format("Device frame gap begin cb (frame_slot={})", frame_slot).c_str()
        );
        set_debug_label(
            VK_OBJECT_TYPE_COMMAND_BUFFER,
            reinterpret_cast<uint64_t>(m_frame_gap_end_command_buffers[frame_slot]),
            fmt::format("Device frame gap end cb (frame_slot={})", frame_slot).c_str()
        );
    }

    const VkSemaphoreTypeCreateInfo semaphore_type_create_info{
        .sType         = VK_STRUCTURE_TYPE_SEMAPHORE_TYPE_CREATE_INFO,
        .pNext         = nullptr,
        .semaphoreType = VK_SEMAPHORE_TYPE_TIMELINE,
        .initialValue  = 0
    };

    const VkSemaphoreCreateInfo semaphore_create_info{
        .sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO,
        .pNext = &semaphore_type_create_info,
        .flags = 0
    };

    result = vkCreateSemaphore(m_vulkan_device, &semaphore_create_info, nullptr, &m_vulkan_frame_end_semaphore);
    if (result != VK_SUCCESS) {
        log_context->critical("vkCreateSemaphore() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        abort();
    }

    m_sync_pool = std::make_unique<Device_sync_pool>(*this);

    m_info.vendor                  = get_vendor(properties.vendorID);
    m_info.glsl_version            = 460;
    m_info.vulkan_api_version      = m_vulkan_api_version;
    m_info.vulkan_driver_id        = static_cast<uint32_t>(m_driver_properties.driverID);
    {
        // driverName / driverInfo are fixed-size null-terminated char arrays;
        // drop either field from the title if the driver left it empty.
        const char* const driver_name = m_driver_properties.driverName;
        const char* const driver_info = m_driver_properties.driverInfo;
        const bool has_name = (driver_name[0] != '\0');
        const bool has_info = (driver_info[0] != '\0');
        std::string driver_suffix;
        if (has_name && has_info) {
            driver_suffix = fmt::format(" - {} ({})", driver_name, driver_info);
        } else if (has_name) {
            driver_suffix = fmt::format(" - {}", driver_name);
        } else if (has_info) {
            driver_suffix = fmt::format(" - {}", driver_info);
        }
        m_info.api_info = fmt::format(
            "Vulkan {}.{}.{}{}",
            VK_API_VERSION_MAJOR(m_vulkan_api_version),
            VK_API_VERSION_MINOR(m_vulkan_api_version),
            VK_API_VERSION_PATCH(m_vulkan_api_version),
            driver_suffix
        );
    }
    m_info.use_binary_shaders      = true;
    m_info.use_integer_polygon_ids = true;
    m_info.use_sparse_texture      = false;
    m_info.use_base_instance = (query_device_features.features.drawIndirectFirstInstance == VK_TRUE);
    m_info.independent_blend = (query_device_features.features.independentBlend == VK_TRUE);
    m_info.fragment_stores_and_atomics = (query_device_features.features.fragmentStoresAndAtomics == VK_TRUE);
    log_startup->info("Fragment stores and atomics: {}", m_info.fragment_stores_and_atomics);
    m_info.pipeline_statistics_query = (query_device_features.features.pipelineStatisticsQuery == VK_TRUE) && m_host_query_reset;
    log_startup->info(
        "Pipeline statistics query (fragment invocation capture): {} (pipelineStatisticsQuery {}, hostQueryReset {})",
        m_info.pipeline_statistics_query, (query_device_features.features.pipelineStatisticsQuery == VK_TRUE), m_host_query_reset
    );
    if (m_info.pipeline_statistics_query) {
        m_fragment_invocation_capture = std::make_unique<Fragment_invocation_capture_impl>(*this, m_vulkan_device);
    }
    // gl_InstanceIndex includes the command's firstInstance on the native
    // and the emulated (per-draw vkCmdDrawIndexedIndirect) multi-draw paths
    // alike; MoltenVK lowers it to the Metal instance_id, which includes the
    // base instance.
    m_info.record_indexing = m_info.use_base_instance ? Record_indexing::first_instance : Record_indexing::draw_position;
    log_startup->info("Record indexing (ERHE_PRIMITIVE_INDEX): {}", c_str(m_info.record_indexing));
    const bool has_multi_draw_indirect    = (query_device_features.features.multiDrawIndirect == VK_TRUE);
    const bool has_shader_draw_parameters = (query_vulkan_11_features.shaderDrawParameters == VK_TRUE);
    // MoltenVK advertises shaderDrawParameters = VK_TRUE to stay Vulkan 1.1 conformant, but Metal
    // Shading Language has no equivalent of the SPIR-V DrawIndex built-in, so SPIRV-Cross refuses
    // to translate any shader that uses gl_DrawID ("DrawIndex is not supported in MSL"). Force the
    // push-constant emulation path on MoltenVK regardless of the advertised capability.
    m_info.workaround_no_shader_draw_index = (m_driver_properties.driverID == VK_DRIVER_ID_MOLTENVK);
    if (m_info.workaround_no_shader_draw_index) {
        log_startup->info("Driver workaround (MoltenVK): multi-draw indirect is emulated, shaders cannot read the draw index");
    }
    if (has_multi_draw_indirect && has_shader_draw_parameters && !m_info.workaround_no_shader_draw_index) {
        m_info.use_multi_draw_indirect_core = true;
        m_info.emulate_multi_draw_indirect  = false;
        log_startup->info("Multi Draw Indirect: native Vulkan (multiDrawIndirect + shaderDrawParameters)");
    } else {
        m_info.use_multi_draw_indirect_core = false;
        m_info.emulate_multi_draw_indirect  = true;
        log_startup->info(
            "Multi Draw Indirect: emulation via push constants (multiDrawIndirect={}, shaderDrawParameters={})",
            has_multi_draw_indirect, has_shader_draw_parameters
        );
    }
    // The count variant needs the native multi-draw path (the emulation
    // issues one draw per command and cannot read a GPU-written count).
    m_info.use_draw_indirect_count = m_device_extensions.m_VK_KHR_draw_indirect_count && m_info.use_multi_draw_indirect_core;
    log_startup->info(
        "Draw indirect count: {} (VK_KHR_draw_indirect_count={}, native multi-draw indirect={})",
        m_info.use_draw_indirect_count ? "yes" : "no",
        m_device_extensions.m_VK_KHR_draw_indirect_count,
        m_info.use_multi_draw_indirect_core
    );
    // Mesa KosmicKrisp (Vulkan-on-Metal) rejects OpImageRead from a storage
    // image (imageLoad on a `uniform image2D`) at vkCreateComputePipelines with
    // VK_ERROR_INVALID_SHADER_NV, even though the SPIR-V is valid and the same
    // driver accepts OpImageWrite. Shaders that need to read such an image must
    // sample it instead; see WORKAROUND_NO_COMPUTE_STORAGE_IMAGE_READ.
    const bool is_kosmickrisp = (m_driver_properties.driverID == VK_DRIVER_ID_MESA_KOSMICKRISP);
    m_info.workaround_no_compute_storage_image_read = is_kosmickrisp;
    if (is_kosmickrisp) {
        log_startup->info("Driver workaround (KosmicKrisp): reading storage-image LUTs via sampler in compute (WORKAROUND_NO_COMPUTE_STORAGE_IMAGE_READ)");
    }
#if defined(ERHE_OS_WINDOWS)
    m_info.workaround_no_present_scaling_aspect_ratio_stretch = (m_info.vendor == Vendor::Amd);
    if (m_info.workaround_no_present_scaling_aspect_ratio_stretch) {
        log_startup->info("Driver workaround (AMD Windows): swapchains do not use aspect ratio stretch");
    }
#endif
#if defined(ERHE_OS_LINUX)
    const bool is_nvidia_proprietary = (m_driver_properties.driverID == VK_DRIVER_ID_NVIDIA_PROPRIETARY);
    m_info.workaround_no_swapchain_present_scaling = is_nvidia_proprietary;
    if (is_nvidia_proprietary) {
        log_startup->info("Driver workaround (NVIDIA Linux): swapchains created without present scaling");
    }
#endif
    m_info.use_multi_draw_indirect_arb = false;
    m_info.use_ray_query                    = enable_ray_query;
    m_info.ray_query_disabled_by_capture_layer = m_info.workaround_device_address_memory_faults_under_capture;
    m_info.use_ray_tracing_position_fetch   = enable_ray_tracing_position_fetch;
    log_startup->info(
        "Ray query (GPU ray tracing): {}, position fetch: {}",
        enable_ray_query                 ? "enabled" : "not available",
        enable_ray_tracing_position_fetch ? "enabled" : "not available"
    );
    m_info.use_conservative_rasterization = m_device_extensions.m_VK_EXT_conservative_rasterization;
    log_startup->info(
        "Conservative rasterization: {}",
        m_info.use_conservative_rasterization ? "enabled" : "not available"
    );

    // VK_FORMAT_R16G16B16_SNORM is NOT in Vulkan's mandatory vertex-buffer
    // format table (unlike the 1/2/4-component 16-bit snorm formats), so it has
    // to be queried. Vertex position quantization stores a_position in it; a
    // device without it must keep positions unquantized. Pipeline creation would
    // otherwise be the first thing to notice, and only as undefined behaviour.
    // The block queries both it and its 4-component sibling, which is the format an
    // acceleration structure build falls back to reading the same bytes as.
    {
        VkFormatProperties format_properties{};
        vkGetPhysicalDeviceFormatProperties(m_vulkan_physical_device, VK_FORMAT_R16G16B16_SNORM, &format_properties);
        m_info.use_16_vec3_snorm_vertex_buffer =
            (format_properties.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) == VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT;
        // Acceleration structure build input is a separate feature bit, and the
        // one that decides whether a quantized mesh can be ray traced at all.
        m_info.use_16_vec3_snorm_acceleration_structure_vertex_buffer =
            (format_properties.bufferFeatures & VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR) ==
            VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR;
        log_startup->info(
            "VK_FORMAT_R16G16B16_SNORM as a vertex buffer format: {}, as acceleration structure build input: {}",
            m_info.use_16_vec3_snorm_vertex_buffer ? "supported" : "NOT supported",
            m_info.use_16_vec3_snorm_acceleration_structure_vertex_buffer ? "supported" : "NOT supported"
        );

        // The 4-component sibling IS in Vulkan's mandatory acceleration structure
        // vertex format table. A quantized stream 0 is padded to an 8 (or 16) byte
        // stride, so it can be read as snorm16x4 in place - the AS uses only xyz and
        // ignores w - which lets a quantized mesh feed a BLAS with no separate copy
        // on a device that rejects the 3-component format.
        VkFormatProperties vec4_format_properties{};
        vkGetPhysicalDeviceFormatProperties(m_vulkan_physical_device, VK_FORMAT_R16G16B16A16_SNORM, &vec4_format_properties);
        m_info.use_16_vec4_snorm_acceleration_structure_vertex_buffer =
            (vec4_format_properties.bufferFeatures & VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR) ==
            VK_FORMAT_FEATURE_ACCELERATION_STRUCTURE_VERTEX_BUFFER_BIT_KHR;
        log_startup->info(
            "VK_FORMAT_R16G16B16A16_SNORM as acceleration structure build input: {}",
            m_info.use_16_vec4_snorm_acceleration_structure_vertex_buffer ? "supported" : "NOT supported"
        );
    }

    // VK_FORMAT_R16G16B16_UNORM has the same gap, and the optimized variant
    // stores skinning weights in it (unorm16x3 with an implicit fourth). A
    // device without it keeps the content format's unorm8x4 weights.
    {
        VkFormatProperties format_properties{};
        vkGetPhysicalDeviceFormatProperties(m_vulkan_physical_device, VK_FORMAT_R16G16B16_UNORM, &format_properties);
        m_info.use_16_vec3_unorm_vertex_buffer =
            (format_properties.bufferFeatures & VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT) == VK_FORMAT_FEATURE_VERTEX_BUFFER_BIT;
        log_startup->info(
            "VK_FORMAT_R16G16B16_UNORM as a vertex buffer format: {}",
            m_info.use_16_vec3_unorm_vertex_buffer ? "supported" : "NOT supported"
        );
    }
    m_info.use_clear_texture           = true;
    m_info.use_texture_view            = true;
    m_info.use_persistent_buffers      = true;
    m_info.use_clip_distance           = (qf.shaderClipDistance == VK_TRUE);
    m_info.use_depth_clamp             = (qf.depthClamp         == VK_TRUE);
    m_info.use_constant_alpha_color_blend_factors = (m_portability_subset_features.constantAlphaColorBlendFactors == VK_TRUE);
    m_info.shader_float16              = (set_shader_float16_int8_features.shaderFloat16 == VK_TRUE);
    m_info.shader_int8                 = (set_shader_float16_int8_features.shaderInt8    == VK_TRUE);
    m_info.shader_denorm_flush_to_zero_float16 = (query_float_controls_properties.shaderDenormFlushToZeroFloat16 == VK_TRUE);
    m_info.shader_denorm_preserve_float16      = (query_float_controls_properties.shaderDenormPreserveFloat16    == VK_TRUE);
    m_info.shader_rounding_mode_rte_float16    = (query_float_controls_properties.shaderRoundingModeRTEFloat16   == VK_TRUE);
    m_info.shader_rounding_mode_rtz_float16    = (query_float_controls_properties.shaderRoundingModeRTZFloat16   == VK_TRUE);
    log_startup->info(
        "  float16 controls: denorm flush-to-zero = {}, denorm preserve = {}, RTE = {}, RTZ = {}",
        m_info.shader_denorm_flush_to_zero_float16,
        m_info.shader_denorm_preserve_float16,
        m_info.shader_rounding_mode_rte_float16,
        m_info.shader_rounding_mode_rtz_float16
    );
    m_info.shader_relaxed_extended_instruction =
        m_device_extensions.m_VK_KHR_shader_relaxed_extended_instruction &&
        (set_shader_relaxed_extended_instruction_features.shaderRelaxedExtendedInstruction == VK_TRUE);
    m_info.storage_buffer_16bit_access             = (set_vulkan_11_features.storageBuffer16BitAccess           == VK_TRUE);
    m_info.uniform_and_storage_buffer_16bit_access = (set_vulkan_11_features.uniformAndStorageBuffer16BitAccess == VK_TRUE);
    m_info.storage_push_constant_16                = (set_vulkan_11_features.storagePushConstant16              == VK_TRUE);
    m_info.storage_input_output_16                 = (set_vulkan_11_features.storageInputOutput16               == VK_TRUE);
    m_info.multiview                               = (set_vulkan_11_features.multiview                          == VK_TRUE);
    m_info.multiview_geometry_shader               = (set_vulkan_11_features.multiviewGeometryShader            == VK_TRUE);
    m_info.multiview_tessellation_shader           = (set_vulkan_11_features.multiviewTessellationShader        == VK_TRUE);
    m_info.max_multiview_view_count                = query_multiview_properties.maxMultiviewViewCount;
    m_info.max_multiview_instance_index            = query_multiview_properties.maxMultiviewInstanceIndex;
    // Core (non-subsampled) FFR needs both fragmentDensityMap and
    // fragmentDensityMapNonSubsampledImages; gate the capability on both.
    m_info.fragment_density_map                    = (set_fragment_density_map_features.fragmentDensityMap                    == VK_TRUE) &&
                                                     (set_fragment_density_map_features.fragmentDensityMapNonSubsampledImages == VK_TRUE);

    // Vulkan coordinate conventions
    m_info.coordinate_conventions.native_depth_range = erhe::math::Depth_range::zero_to_one;
    m_info.coordinate_conventions.framebuffer_origin = erhe::math::Framebuffer_origin::top_left;
    m_info.coordinate_conventions.clip_space_y_flip  = erhe::math::Clip_space_y_flip::disabled;
    m_info.coordinate_conventions.texture_origin     = erhe::math::Texture_origin::top_left;

    const VkPhysicalDeviceLimits& limits = properties.limits;

    // Vulkan drivers may report UINT32_MAX for "unlimited" limits;
    // cap to INT_MAX so the int fields in Device_info stay positive.
    auto cap = [](uint32_t value) -> int {
        return static_cast<int>(std::min(value, static_cast<uint32_t>(INT_MAX)));
    };

    m_info.sub_pixel_precision_bits                  = cap(limits.subPixelPrecisionBits);
    m_max_dedicated_image_allocations                = limits.maxMemoryAllocationCount / 8;
    m_info.max_per_stage_descriptor_samplers         = limits.maxPerStageDescriptorSamplers;
    m_info.max_combined_texture_image_units          = cap(limits.maxDescriptorSetSampledImages);
    m_info.max_uniform_block_size                    = cap(limits.maxUniformBufferRange);
    m_info.max_shader_storage_buffer_bindings        = cap(limits.maxPerStageDescriptorStorageBuffers);
    m_info.max_uniform_buffer_bindings               = cap(limits.maxPerStageDescriptorUniformBuffers);
    m_info.max_compute_shader_storage_blocks         = cap(limits.maxPerStageDescriptorStorageBuffers);
    m_info.max_compute_uniform_blocks                = cap(limits.maxPerStageDescriptorUniformBuffers);
    m_info.max_compute_shared_memory_size            = cap(limits.maxComputeSharedMemorySize);
    m_info.max_compute_workgroup_count[0]            = cap(limits.maxComputeWorkGroupCount[0]);
    m_info.max_compute_workgroup_count[1]            = cap(limits.maxComputeWorkGroupCount[1]);
    m_info.max_compute_workgroup_count[2]            = cap(limits.maxComputeWorkGroupCount[2]);
    m_info.max_compute_workgroup_size[0]             = cap(limits.maxComputeWorkGroupSize[0]);
    m_info.max_compute_workgroup_size[1]             = cap(limits.maxComputeWorkGroupSize[1]);
    m_info.max_compute_workgroup_size[2]             = cap(limits.maxComputeWorkGroupSize[2]);
    m_info.max_compute_work_group_invocations        = cap(limits.maxComputeWorkGroupInvocations);
    m_info.max_vertex_shader_storage_blocks          = cap(limits.maxPerStageDescriptorStorageBuffers);
    m_info.max_vertex_uniform_blocks                 = cap(limits.maxPerStageDescriptorUniformBuffers);
    m_info.max_fragment_shader_storage_blocks        = cap(limits.maxPerStageDescriptorStorageBuffers);
    m_info.max_fragment_uniform_blocks               = cap(limits.maxPerStageDescriptorUniformBuffers);
    m_info.max_geometry_shader_storage_blocks        = cap(limits.maxPerStageDescriptorStorageBuffers);
    m_info.max_geometry_uniform_blocks               = cap(limits.maxPerStageDescriptorUniformBuffers);
    m_info.max_tess_control_shader_storage_blocks    = cap(limits.maxPerStageDescriptorStorageBuffers);
    m_info.max_tess_control_uniform_blocks           = cap(limits.maxPerStageDescriptorUniformBuffers);
    m_info.max_tess_evaluation_shader_storage_blocks = cap(limits.maxPerStageDescriptorStorageBuffers);
    m_info.max_tess_evaluation_uniform_blocks        = cap(limits.maxPerStageDescriptorUniformBuffers);
    m_info.max_vertex_attribs                        = cap(limits.maxVertexInputAttributes);
    m_info.max_samples                               = cap(limits.framebufferColorSampleCounts & limits.framebufferDepthSampleCounts);
    m_info.max_color_texture_samples                 = cap(limits.framebufferColorSampleCounts);
    m_info.max_depth_texture_samples                 = cap(limits.framebufferDepthSampleCounts);
    m_info.max_framebuffer_samples                   = cap(limits.framebufferColorSampleCounts);
    m_info.max_integer_samples                       = cap(limits.framebufferColorSampleCounts);
    m_info.max_texture_size                          = cap(limits.maxImageDimension2D);
    m_info.max_3d_texture_size                       = cap(limits.maxImageDimension3D);
    m_info.max_cube_map_texture_size                 = cap(limits.maxImageDimensionCube);
    m_info.max_texture_buffer_size                   = cap(limits.maxTexelBufferElements);
    m_info.max_array_texture_layers                  = cap(limits.maxImageArrayLayers);
    m_info.max_texture_max_anisotropy                = limits.maxSamplerAnisotropy;
    m_info.shader_storage_buffer_offset_alignment    = static_cast<unsigned int>(limits.minStorageBufferOffsetAlignment);
    m_info.uniform_buffer_offset_alignment           = static_cast<unsigned int>(limits.minUniformBufferOffsetAlignment);

    // Translate VkPhysicalDeviceDepthStencilResolveProperties into the
    // backend-agnostic Resolve_mode_flag_bit_mask shape that
    // Render_pass uses to validate user-supplied resolve modes.
    auto vk_resolve_modes_to_erhe = [](VkResolveModeFlags vk_modes) -> uint32_t {
        uint32_t out = 0;
        if ((vk_modes & VK_RESOLVE_MODE_SAMPLE_ZERO_BIT) != 0) out |= Resolve_mode_flag_bit_mask::sample_zero;
        if ((vk_modes & VK_RESOLVE_MODE_AVERAGE_BIT)     != 0) out |= Resolve_mode_flag_bit_mask::average;
        if ((vk_modes & VK_RESOLVE_MODE_MIN_BIT)         != 0) out |= Resolve_mode_flag_bit_mask::min;
        if ((vk_modes & VK_RESOLVE_MODE_MAX_BIT)         != 0) out |= Resolve_mode_flag_bit_mask::max;
        return out;
    };
    m_info.supported_depth_resolve_modes          = vk_resolve_modes_to_erhe(m_depth_stencil_resolve_properties.supportedDepthResolveModes);
    m_info.supported_stencil_resolve_modes        = vk_resolve_modes_to_erhe(m_depth_stencil_resolve_properties.supportedStencilResolveModes);
    m_info.independent_depth_stencil_resolve      = (m_depth_stencil_resolve_properties.independentResolve     == VK_TRUE);
    m_info.independent_depth_stencil_resolve_none = (m_depth_stencil_resolve_properties.independentResolveNone == VK_TRUE);
    // Spec guarantees SAMPLE_ZERO; tolerate buggy/old drivers that report 0.
    if (m_info.supported_depth_resolve_modes == 0) {
        m_info.supported_depth_resolve_modes = Resolve_mode_flag_bit_mask::sample_zero;
    }
    if (m_info.supported_stencil_resolve_modes == 0) {
        m_info.supported_stencil_resolve_modes = Resolve_mode_flag_bit_mask::sample_zero;
    }
    log_context->info(
        "Depth/stencil resolve: depth modes={:#x}, stencil modes={:#x}, independent={}, independent_none={}",
        m_info.supported_depth_resolve_modes,
        m_info.supported_stencil_resolve_modes,
        m_info.independent_depth_stencil_resolve,
        m_info.independent_depth_stencil_resolve_none
    );

    // Create pipeline cache, seeded with the data the previous run of this
    // device + driver wrote (vulkan_pipeline_cache_file.hpp; the header
    // check there keeps another device's or driver build's data out).
    {
        const std::vector<uint8_t> initial_data = read_pipeline_cache_file(m_pipeline_cache_path, m_pipeline_cache_identity);
        VkPipelineCacheCreateInfo pipeline_cache_create_info{
            .sType           = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO,
            .pNext           = nullptr,
            .flags           = 0,
            .initialDataSize = initial_data.size(),
            .pInitialData    = initial_data.empty() ? nullptr : initial_data.data()
        };
        result = vkCreatePipelineCache(m_vulkan_device, &pipeline_cache_create_info, nullptr, &m_pipeline_cache);
        if ((result != VK_SUCCESS) && !initial_data.empty()) {
            // The header matched this device but the driver rejected the
            // payload. Create an empty cache instead, so this run has a
            // cache and the destructor replaces the rejected file.
            log_context->warn(
                "vkCreatePipelineCache() with {} bytes from {} failed with {} {}; starting with an empty cache",
                initial_data.size(), m_pipeline_cache_path.string(), static_cast<int32_t>(result), c_str(result)
            );
            pipeline_cache_create_info.initialDataSize = 0;
            pipeline_cache_create_info.pInitialData    = nullptr;
            result = vkCreatePipelineCache(m_vulkan_device, &pipeline_cache_create_info, nullptr, &m_pipeline_cache);
        }
        if (result != VK_SUCCESS) {
            log_context->error("vkCreatePipelineCache() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        } else {
            log_context->info("Pipeline cache {}: {} bytes of initial data", m_pipeline_cache_path.string(), pipeline_cache_create_info.initialDataSize);
            m_pipeline_cache_file_size = pipeline_cache_create_info.initialDataSize;
            m_pipeline_cache_writer    = std::make_unique<Pipeline_cache_writer>([this]() { write_pipeline_cache(); }, Pipeline_cache_writer::Delays{});
        }
    }

    // Create descriptor set layout and pipeline layout.
    // Use a single set (set 0) with bindings for UBOs, SSBOs, and combined image samplers.
    // GLSL layout(binding = N) maps to set = 0, binding = N.
    {
        static constexpr uint32_t max_bindings = 16;
        std::vector<VkDescriptorSetLayoutBinding> bindings;
        bindings.reserve(max_bindings);

        // Bindings 0..7 for uniform buffers
        for (uint32_t i = 0; i < 8; ++i) {
            bindings.push_back(VkDescriptorSetLayoutBinding{
                .binding            = i,
                .descriptorType     = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
                .descriptorCount    = 1,
                .stageFlags         = VK_SHADER_STAGE_ALL,
                .pImmutableSamplers = nullptr
            });
        }

        // Bindings 8..11 for storage buffers
        for (uint32_t i = 8; i < 12; ++i) {
            bindings.push_back(VkDescriptorSetLayoutBinding{
                .binding            = i,
                .descriptorType     = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
                .descriptorCount    = 1,
                .stageFlags         = VK_SHADER_STAGE_ALL,
                .pImmutableSamplers = nullptr
            });
        }

        // Bindings 12..15 for combined image samplers
        for (uint32_t i = 12; i < 16; ++i) {
            bindings.push_back(VkDescriptorSetLayoutBinding{
                .binding            = i,
                .descriptorType     = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
                .descriptorCount    = 1,
                .stageFlags         = VK_SHADER_STAGE_FRAGMENT_BIT,
                .pImmutableSamplers = nullptr
            });
        }

        VkDescriptorSetLayoutCreateFlags layout_flags = 0;
        if (m_device_extensions.m_VK_KHR_push_descriptor) {
            layout_flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR;
        }

        const VkDescriptorSetLayoutCreateInfo descriptor_set_layout_create_info{
            .sType        = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
            .pNext        = nullptr,
            .flags        = layout_flags,
            .bindingCount = static_cast<uint32_t>(bindings.size()),
            .pBindings    = bindings.data()
        };

        result = vkCreateDescriptorSetLayout(m_vulkan_device, &descriptor_set_layout_create_info, nullptr, &m_descriptor_set_layout);
        if (result != VK_SUCCESS) {
            log_context->critical("vkCreateDescriptorSetLayout() failed with {} {}", static_cast<int32_t>(result), c_str(result));
            abort();
        }

        // Set 1: the texture heap (doc/erhe/vulkan_backend.md "Texture heap")
        const uint32_t max_per_set_descriptors = query_maintenance3_properties.maxPerSetDescriptors;
        if (m_info.texture_heap_path == Texture_heap_path::vulkan_descriptor_indexing) {
            m_texture_heap_size = std::min(max_texture_heap_size, max_per_set_descriptors);
            log_context->info(
                "Texture heap: descriptor indexing, size = {} (max_texture_heap_size = {}, maxPerSetDescriptors = {}, maxPerStageDescriptorUpdateAfterBindSamplers = {})",
                m_texture_heap_size,
                max_texture_heap_size,
                max_per_set_descriptors,
                query_descriptor_indexing_properties.maxPerStageDescriptorUpdateAfterBindSamplers
            );
        } else {
            const Vulkan_sampler_array_budget budget = choose_sampler_array_budget(
                Vulkan_sampler_limits{
                    .per_stage_samplers            = limits.maxPerStageDescriptorSamplers,
                    .per_stage_sampled_images      = limits.maxPerStageDescriptorSampledImages,
                    .per_stage_resources           = limits.maxPerStageResources,
                    .descriptor_set_samplers       = limits.maxDescriptorSetSamplers,
                    .descriptor_set_sampled_images = limits.maxDescriptorSetSampledImages,
                    .per_set_descriptors           = max_per_set_descriptors
                },
                max_texture_heap_size
            );
            m_texture_heap_size                = budget.heap_size;
            m_max_dedicated_samplers_with_heap = budget.dedicated_sampler_count;
            log_context->info(
                "Texture heap: sampler array, since descriptor indexing is missing or turned off; size = {} and {} dedicated samplers "
                "(max_texture_heap_size = {}, maxPerStageDescriptorSamplers = {}, maxPerStageDescriptorSampledImages = {}, "
                "maxPerStageResources = {}, maxDescriptorSetSamplers = {}, maxDescriptorSetSampledImages = {}, maxPerSetDescriptors = {})",
                m_texture_heap_size,
                m_max_dedicated_samplers_with_heap,
                max_texture_heap_size,
                limits.maxPerStageDescriptorSamplers,
                limits.maxPerStageDescriptorSampledImages,
                limits.maxPerStageResources,
                limits.maxDescriptorSetSamplers,
                limits.maxDescriptorSetSampledImages,
                max_per_set_descriptors
            );
        }
        m_info.texture_heap_size = m_texture_heap_size;
        create_texture_heap_set_layout();

        // Create per-frame descriptor pool for fallback binding (when push descriptors unavailable)
        if (!m_device_extensions.m_VK_KHR_push_descriptor) {
            const VkDescriptorPoolSize pool_sizes[] = {
                {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,         256},
                {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,         256},
                {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 256}
            };

            const VkDescriptorPoolCreateInfo pool_create_info{
                .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
                .pNext         = nullptr,
                .flags         = VK_DESCRIPTOR_POOL_CREATE_FREE_DESCRIPTOR_SET_BIT,
                .maxSets       = 256,
                .poolSizeCount = 3,
                .pPoolSizes    = pool_sizes
            };

            // One pool per frame in flight: acquire_frame_slot resets the
            // pool of the slot it acquires, after the timeline wait retired
            // the slot's previous frame.
            for (VkDescriptorPool& pool : m_per_frame_descriptor_pools) {
                result = vkCreateDescriptorPool(m_vulkan_device, &pool_create_info, nullptr, &pool);
                if (result != VK_SUCCESS) {
                    log_context->error("vkCreateDescriptorPool() for fallback pool failed with {}", static_cast<int32_t>(result));
                    pool = VK_NULL_HANDLE;
                }
            }
        }

        log_context->info(
            "Pipeline infrastructure created: push_descriptors={}",
            m_device_extensions.m_VK_KHR_push_descriptor ? "yes" : "no"
        );
    }

    // GPU timer infrastructure: a single VkQueryPool of
    // s_max_gpu_timers * 2 timestamps per frame in flight. Each
    // Gpu_timer_impl is assigned a slot index (0..s_max_gpu_timers-1)
    // when constructed. Per-slice reset is recorded by the first
    // Command_buffer::begin of each frame (driven by m_gpu_timer_reset_pending,
    // see Command_buffer_impl::begin). Results are read from the slice
    // we are about to reuse in Device_impl::acquire_frame_slot, AFTER the
    // timeline-semaphore wait that guarantees the slice has completed.
    {
        // Re-query the graphics queue family's properties to read
        // timestampValidBits. query_device_queue_family_indices already
        // ran during physical-device selection but threw the properties
        // away.
        uint32_t qf_count{0};
        vkGetPhysicalDeviceQueueFamilyProperties(m_vulkan_physical_device, &qf_count, nullptr);
        std::vector<VkQueueFamilyProperties> qf_properties(qf_count);
        vkGetPhysicalDeviceQueueFamilyProperties(m_vulkan_physical_device, &qf_count, qf_properties.data());

        const uint32_t timestamp_valid_bits =
            (m_graphics_queue_family_index < qf_count)
                ? qf_properties[m_graphics_queue_family_index].timestampValidBits
                : 0u;

        m_gpu_timer_timestamp_period = static_cast<double>(limits.timestampPeriod);
        m_gpu_timers_supported       = (timestamp_valid_bits > 0) && (m_gpu_timer_timestamp_period > 0.0);
        m_gpu_timer_valid_mask       = (timestamp_valid_bits >= 64u)
            ? ~static_cast<uint64_t>(0)
            : ((static_cast<uint64_t>(1) << timestamp_valid_bits) - 1u);

        if (!m_gpu_timers_supported) {
            log_startup->info(
                "GPU timers disabled: timestampValidBits={} timestampPeriod={}",
                timestamp_valid_bits, m_gpu_timer_timestamp_period
            );
        } else {
            const uint32_t total_queries = static_cast<uint32_t>(
                s_max_gpu_timers * 2u * s_number_of_frames_in_flight
            );
            const VkQueryPoolCreateInfo query_pool_create_info{
                .sType              = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                .pNext              = nullptr,
                .flags              = 0,
                .queryType          = VK_QUERY_TYPE_TIMESTAMP,
                .queryCount         = total_queries,
                .pipelineStatistics = 0
            };
            const VkResult qp_result = vkCreateQueryPool(
                m_vulkan_device, &query_pool_create_info, nullptr, &m_gpu_timer_query_pool
            );
            if (qp_result != VK_SUCCESS) {
                log_context->warn(
                    "vkCreateQueryPool() for GPU timers failed with {} {}; GPU timers disabled",
                    static_cast<int32_t>(qp_result), c_str(qp_result)
                );
                m_gpu_timer_query_pool = VK_NULL_HANDLE;
                m_gpu_timers_supported = false;
            } else {
                set_debug_label(
                    VK_OBJECT_TYPE_QUERY_POOL,
                    reinterpret_cast<uint64_t>(m_gpu_timer_query_pool),
                    "GPU timer query pool"
                );
                // Vulkan requires queries to be reset before first use.
                // We don't have a CB here, so prime the per-slice reset
                // flag for every frame slot; the first cb of each frame
                // will record vkCmdResetQueryPool for its slice before
                // any timer fires.
                for (bool& pending : m_gpu_timer_reset_pending) {
                    pending = true;
                }
                log_startup->info(
                    "GPU timers enabled: timestampValidBits={} timestampPeriod={} max_timers={}",
                    timestamp_valid_bits, m_gpu_timer_timestamp_period, s_max_gpu_timers
                );
                // Frame-spanning GPU timestamp bracket ring (step P0.3):
                // one two-query pool per slot (vulkan_device.hpp), host
                // reset by acquire_frame_slot when the slot comes round again.
                if (m_host_query_reset) {
                    bool bracket_ok = true;
                    for (std::size_t slot = 0; slot < s_frame_bracket_ring; ++slot) {
                        const VkQueryPoolCreateInfo bracket_pool_create_info{
                            .sType              = VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO,
                            .pNext              = nullptr,
                            .flags              = 0,
                            .queryType          = VK_QUERY_TYPE_TIMESTAMP,
                            .queryCount         = s_frame_bracket_query_count,
                            .pipelineStatistics = 0
                        };
                        const VkResult bracket_result = vkCreateQueryPool(
                            m_vulkan_device, &bracket_pool_create_info, nullptr, &m_frame_bracket_query_pools[slot]
                        );
                        if (bracket_result != VK_SUCCESS) {
                            log_context->warn(
                                "vkCreateQueryPool() for frame bracket slot {} failed with {} {}; frame GPU spans disabled",
                                slot, static_cast<int32_t>(bracket_result), c_str(bracket_result)
                            );
                            m_frame_bracket_query_pools[slot] = VK_NULL_HANDLE;
                            bracket_ok = false;
                            break;
                        }
                        set_debug_label(
                            VK_OBJECT_TYPE_QUERY_POOL,
                            reinterpret_cast<uint64_t>(m_frame_bracket_query_pools[slot]),
                            "Frame bracket query pool"
                        );
                        vkResetQueryPool(m_vulkan_device, m_frame_bracket_query_pools[slot], 0, s_frame_bracket_query_count);
                    }
                    if (bracket_ok) {
                        m_frame_bracket_enabled = true;
                        m_frame_bracket_frame_id.fill(-1);
                        log_startup->info("Frame GPU timestamp bracket enabled (ring of {})", s_frame_bracket_ring);
#if defined(__APPLE__)
                        // Apple GPUs clock down at longer cadences (claim C25):
                        // tier W gives the pacer each frame's clocks.
                        if (m_frame_pacing_tier == Frame_pacing_tier::full) {
                            m_clock_monitor = std::make_shared<Clock_monitor>(m_device.get_frame_time_recorder());
                            if (!m_clock_monitor->is_available()) {
                                m_clock_monitor.reset();
                            }
                        }
#endif
                    } else {
                        for (VkQueryPool& pool : m_frame_bracket_query_pools) {
                            if (pool != VK_NULL_HANDLE) {
                                vkDestroyQueryPool(m_vulkan_device, pool, nullptr);
                                pool = VK_NULL_HANDLE;
                            }
                        }
                    }
                } else {
                    log_startup->info("Frame GPU timestamp bracket disabled: hostQueryReset not supported");
                }
#if defined(ERHE_PROFILE_LIBRARY_TRACY) && defined(TRACY_ENABLE)
                // Tracy GPU (Vulkan) profiling context. Tracy records a
                // calibration into a one-shot command buffer and submits +
                // waits on it internally, so a throwaway transient pool is
                // enough. Created here, where timestamp support is confirmed;
                // the per-frame TracyVkCollect and the shutdown TracyVkDestroy
                // live in vulkan_device.cpp.
                if (m_vulkan_graphics_queue != VK_NULL_HANDLE) {
                    // Tracy's VkCtx constructor begins/submits/waits the cb
                    // MORE than once (its calibration sequence); the second
                    // vkBeginCommandBuffer is an implicit reset, which
                    // requires the pool's RESET_COMMAND_BUFFER bit
                    // (VUID-vkBeginCommandBuffer-commandBuffer-00050).
                    const VkCommandPoolCreateInfo tracy_pool_create_info{
                        .sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
                        .pNext            = nullptr,
                        .flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT | VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT,
                        .queueFamilyIndex = m_graphics_queue_family_index
                    };
                    VkCommandPool tracy_command_pool = VK_NULL_HANDLE;
                    if (vkCreateCommandPool(m_vulkan_device, &tracy_pool_create_info, nullptr, &tracy_command_pool) == VK_SUCCESS) {
                        const VkCommandBufferAllocateInfo tracy_cb_allocate_info{
                            .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
                            .pNext              = nullptr,
                            .commandPool        = tracy_command_pool,
                            .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
                            .commandBufferCount = 1
                        };
                        VkCommandBuffer tracy_command_buffer = VK_NULL_HANDLE;
                        if (vkAllocateCommandBuffers(m_vulkan_device, &tracy_cb_allocate_info, &tracy_command_buffer) == VK_SUCCESS) {
                            m_tracy_vk_ctx = TracyVkContext(
                                m_vulkan_physical_device, m_vulkan_device, m_vulkan_graphics_queue, tracy_command_buffer
                            );
                            static constexpr char tracy_ctx_name[] = "erhe graphics queue";
                            TracyVkContextName(m_tracy_vk_ctx, tracy_ctx_name, static_cast<uint16_t>(sizeof(tracy_ctx_name) - 1));
                            log_startup->info("Tracy Vulkan GPU profiling context created");
                        }
                        // TracyVkContext submitted + waited on tracy_command_buffer
                        // internally, so the transient pool can be freed now.
                        vkDestroyCommandPool(m_vulkan_device, tracy_command_pool, nullptr);
                    }
                }
#endif
            }
        }
    }

    // Display refresh init calibration: a dedicated clear-only swapchain on
    // the window surface, before the application's swapchain exists
    // (Swapchain_impl creates its VkSwapchainKHR at the first frame), so the
    // measured cadence is the display's alone and the real swapchain is
    // created afterwards in its tier's present mode untouched
    // (vulkan_device_display_refresh_calibration.cpp).
    if (!headless && (m_surface != nullptr)) {
        ERHE_PROFILE_SCOPE("Display refresh calibration");
        run_display_refresh_calibration(m_surface->get_impl());
    }
    // Present calibration: where targets are honored (tier W through
    // VK_GOOGLE_display_timing, Apple only), the request offset and the
    // deadline of the compositor depend on the display mode (a ProMotion
    // panel latches a period earlier) and are measured before the first
    // frame, after the display refresh period is known
    // (vulkan_device_present_calibration.cpp).
    if (!headless && (m_surface != nullptr) && is_present_target_time_honored()) {
        ERHE_PROFILE_SCOPE("Present calibration");
        run_present_calibration(m_surface->get_impl());
    }

    // Shader hot-reload. Started here, before any shader stages exist:
    // Shader_monitor::add() registers nothing while the monitor is not
    // running.
    {
        ERHE_PROFILE_SCOPE("Start shader monitor");
        m_shader_monitor.begin(graphics_config.shader_monitor_enabled);
    }
}

}

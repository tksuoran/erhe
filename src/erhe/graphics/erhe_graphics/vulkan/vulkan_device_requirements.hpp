#pragma once

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

// What a Vulkan device needs, without a device (doc/erhe/vulkan_backend.md "Version and requirements").

namespace erhe::graphics {

enum class Texture_heap_path : unsigned int; // device.hpp

// Encoded as VK_API_VERSION_1_x; this header includes no Vulkan header.
constexpr uint32_t vulkan_version_1_0 = (1u << 22) | (0u << 12);
constexpr uint32_t vulkan_version_1_1 = (1u << 22) | (1u << 12);
constexpr uint32_t vulkan_version_1_2 = (1u << 22) | (2u << 12);
constexpr uint32_t vulkan_version_1_3 = (1u << 22) | (3u << 12);

// "1.1" of an encoded version
[[nodiscard]] auto get_vulkan_version_name(uint32_t api_version) -> std::string;

// Features that a device at the floor can lack.
enum class Vulkan_optional_feature : unsigned int {
    synchronization2 = 0,
    descriptor_indexing,
    push_descriptor,
    shader_clip_distance,
    multi_draw_indirect,
    vertex_pipeline_stores_and_atomics,
    host_query_reset,
    calibrated_timestamps
};

class Vulkan_optional_feature_set
{
public:
    void insert(Vulkan_optional_feature feature);

    [[nodiscard]] auto contains(Vulkan_optional_feature feature) const -> bool;
    [[nodiscard]] auto is_empty() const -> bool;

private:
    uint32_t m_bits{0};
};

// Names as ERHE_VULKAN_DISABLE takes them, comma separated
[[nodiscard]] auto to_string(const Vulkan_optional_feature_set& features) -> std::string;

class Vulkan_version_settings
{
public:
    uint32_t                    max_api_version{vulkan_version_1_3};
    Vulkan_optional_feature_set disabled;
    std::vector<std::string>    errors; // one per value that is not understood
};

class Vulkan_version_setting_texts
{
public:
    std::string_view max_api_version_source; // names the setting in an error
    std::string_view max_api_version;
    std::string_view disable_list;
};

[[nodiscard]] auto parse_vulkan_version_settings(const Vulkan_version_setting_texts& texts) -> Vulkan_version_settings;

// The lower one as major.minor, without a patch or a variant
[[nodiscard]] auto choose_vulkan_version(uint32_t max_api_version, uint32_t device_api_version) -> uint32_t;

// Why no instance can be made with this loader; empty from version 1.1 on, whatever the version of the device is
[[nodiscard]] auto check_vulkan_loader(uint32_t loader_api_version) -> std::vector<std::string>;

// What the chosen version, the extensions and the feature query say, with the disabled features taken out.
class Vulkan_device_support
{
public:
    uint32_t api_version                                {vulkan_version_1_0};
    bool     timeline_semaphore                         {false};
    bool     create_renderpass2                         {false};
    bool     shader_sampled_image_array_dynamic_indexing{false};
    bool     synchronization2                           {false};
    bool     runtime_descriptor_array                   {false};
    bool     descriptor_binding_partially_bound         {false};
    bool     descriptor_binding_variable_count          {false};
    bool     sampled_image_update_after_bind            {false};
    bool     push_descriptor                            {false};
    bool     shader_clip_distance                       {false};
    bool     vertex_pipeline_stores_and_atomics         {false};
};

// Whether a device without shaderClipDistance or vertexPipelineStoresAndAtomics starts.
enum class Vertex_feature_policy : unsigned int {
    require = 0,
    warn    = 1 // Android
};

class Vulkan_requirements_result
{
public:
    std::vector<std::string> missing;  // each one refuses the device
    std::vector<std::string> warnings; // missing, and the device starts
};

[[nodiscard]] auto check_vulkan_requirements(
    const Vulkan_device_support&       support,
    const Vulkan_optional_feature_set& disabled,
    Vertex_feature_policy              vertex_feature_policy
) -> Vulkan_requirements_result;

// Descriptor indexing needs all of its four features; without one of them the heap is a sampler array.
[[nodiscard]] auto choose_texture_heap_path(const Vulkan_device_support& support) -> Texture_heap_path;

// Device limits that a sampler array and the dedicated samplers of a pipeline layout share.
class Vulkan_sampler_limits
{
public:
    uint32_t per_stage_samplers           {0};
    uint32_t per_stage_sampled_images     {0};
    uint32_t per_stage_resources          {0};
    uint32_t descriptor_set_samplers      {0}; // all sets of a pipeline layout together
    uint32_t descriptor_set_sampled_images{0}; // all sets of a pipeline layout together
    uint32_t per_set_descriptors          {0};
};

class Vulkan_sampler_array_budget
{
public:
    uint32_t heap_size              {0}; // slots of the array
    uint32_t dedicated_sampler_count{0}; // most dedicated samplers in a bind group layout with the array
};

[[nodiscard]] auto choose_sampler_array_budget(const Vulkan_sampler_limits& limits, uint32_t max_heap_size) -> Vulkan_sampler_array_budget;

} // namespace erhe::graphics

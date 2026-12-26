#include "erhe_graphics/vulkan/vulkan_device_requirements.hpp"
#include "erhe_graphics/device.hpp"

#include "volk.h"

#include <fmt/format.h>

#include <algorithm>
#include <array>
#include <optional>

namespace erhe::graphics {

static_assert(vulkan_version_1_0 == VK_API_VERSION_1_0);
static_assert(vulkan_version_1_1 == VK_API_VERSION_1_1);
static_assert(vulkan_version_1_2 == VK_API_VERSION_1_2);
static_assert(vulkan_version_1_3 == VK_API_VERSION_1_3);

namespace {

class Optional_feature_name
{
public:
    Vulkan_optional_feature feature;
    std::string_view        name;
    std::string_view        extension_name; // also understood; empty: a feature of Vulkan 1.0
};

constexpr std::array<Optional_feature_name, 8> c_optional_feature_names{{
    { Vulkan_optional_feature::synchronization2,                   "synchronization2",               "VK_KHR_synchronization2"      },
    { Vulkan_optional_feature::descriptor_indexing,                "descriptorIndexing",             "VK_EXT_descriptor_indexing"   },
    { Vulkan_optional_feature::push_descriptor,                    "pushDescriptor",                 "VK_KHR_push_descriptor"       },
    { Vulkan_optional_feature::shader_clip_distance,               "shaderClipDistance",             ""                             },
    { Vulkan_optional_feature::multi_draw_indirect,                "multiDrawIndirect",              ""                             },
    { Vulkan_optional_feature::vertex_pipeline_stores_and_atomics, "vertexPipelineStoresAndAtomics", ""                             },
    { Vulkan_optional_feature::host_query_reset,                   "hostQueryReset",                 "VK_EXT_host_query_reset"      },
    { Vulkan_optional_feature::calibrated_timestamps,              "calibratedTimestamps",           "VK_EXT_calibrated_timestamps" }
}};

constexpr uint32_t dedicated_sampler_reserve = 16; // more than any layout with the heap has

constexpr std::string_view c_floor_name = "floor"; // every optional feature

enum class Requirement_kind : unsigned int { always, vertex_feature };

class Requirement
{
public:
    std::string_view                       name;
    bool Vulkan_device_support::*          is_supported;
    uint32_t                               min_api_version; // below it the backend does not use the feature
    std::optional<Vulkan_optional_feature> optional_feature;
    Requirement_kind                       kind;
};

// A fallback for a feature removes its row (doc/erhe/vulkan_backend.md "Required features").
constexpr std::array<Requirement, 7> c_requirements{{
    { "timelineSemaphore",                        &Vulkan_device_support::timeline_semaphore,                          vulkan_version_1_1, {},                                                          Requirement_kind::always         },
    { "VK_KHR_create_renderpass2",                &Vulkan_device_support::create_renderpass2,                          vulkan_version_1_1, {},                                                          Requirement_kind::always         },
    { "shaderSampledImageArrayDynamicIndexing",   &Vulkan_device_support::shader_sampled_image_array_dynamic_indexing, vulkan_version_1_1, {},                                                          Requirement_kind::always         },
    { "synchronization2",                         &Vulkan_device_support::synchronization2,                            vulkan_version_1_3, Vulkan_optional_feature::synchronization2,                   Requirement_kind::always         },
    { "VK_KHR_push_descriptor",                   &Vulkan_device_support::push_descriptor,                             vulkan_version_1_1, Vulkan_optional_feature::push_descriptor,                    Requirement_kind::always         },
    { "shaderClipDistance",                       &Vulkan_device_support::shader_clip_distance,                        vulkan_version_1_1, Vulkan_optional_feature::shader_clip_distance,               Requirement_kind::vertex_feature },
    { "vertexPipelineStoresAndAtomics",           &Vulkan_device_support::vertex_pipeline_stores_and_atomics,          vulkan_version_1_1, Vulkan_optional_feature::vertex_pipeline_stores_and_atomics, Requirement_kind::vertex_feature }
}};

[[nodiscard]] auto trim(std::string_view text) -> std::string_view
{
    const std::size_t begin = text.find_first_not_of(" \t");
    if (begin == std::string_view::npos) {
        return {};
    }
    return text.substr(begin, text.find_last_not_of(" \t") - begin + 1);
}

[[nodiscard]] auto parse_version(const std::string_view text) -> std::optional<uint32_t>
{
    for (const uint32_t version : { vulkan_version_1_1, vulkan_version_1_2, vulkan_version_1_3 }) {
        if (text == get_vulkan_version_name(version)) {
            return version;
        }
    }
    return {};
}

[[nodiscard]] auto get_known_names() -> std::string
{
    std::string names{c_floor_name};
    for (const Optional_feature_name& entry : c_optional_feature_names) {
        names += fmt::format(", {}", entry.name);
    }
    return names;
}

[[nodiscard]] auto insert_named(Vulkan_optional_feature_set& features, const std::string_view name) -> bool
{
    bool is_known = false;
    for (const Optional_feature_name& entry : c_optional_feature_names) {
        if ((name == c_floor_name) || (name == entry.name) || (name == entry.extension_name)) {
            features.insert(entry.feature);
            is_known = true;
        }
    }
    return is_known;
}

} // anonymous namespace

auto get_vulkan_version_name(const uint32_t api_version) -> std::string
{
    return fmt::format("{}.{}", VK_API_VERSION_MAJOR(api_version), VK_API_VERSION_MINOR(api_version));
}

void Vulkan_optional_feature_set::insert(const Vulkan_optional_feature feature)
{
    m_bits = m_bits | (1u << static_cast<unsigned int>(feature));
}

auto Vulkan_optional_feature_set::contains(const Vulkan_optional_feature feature) const -> bool
{
    return (m_bits & (1u << static_cast<unsigned int>(feature))) != 0;
}

auto Vulkan_optional_feature_set::is_empty() const -> bool
{
    return m_bits == 0;
}

auto to_string(const Vulkan_optional_feature_set& features) -> std::string
{
    std::string names;
    for (const Optional_feature_name& entry : c_optional_feature_names) {
        if (features.contains(entry.feature)) {
            names += names.empty() ? "" : ", ";
            names += entry.name;
        }
    }
    return names;
}

auto parse_vulkan_version_settings(const Vulkan_version_setting_texts& texts) -> Vulkan_version_settings
{
    Vulkan_version_settings settings{};

    const std::optional<uint32_t> max_api_version = parse_version(trim(texts.max_api_version));
    if (max_api_version.has_value()) {
        settings.max_api_version = max_api_version.value();
    } else {
        settings.errors.push_back(fmt::format("{} has no value \"{}\": it is 1.1, 1.2 or 1.3", texts.max_api_version_source, texts.max_api_version));
    }

    std::string_view rest = texts.disable_list;
    while (!rest.empty()) {
        const std::size_t      comma = rest.find(',');
        const std::string_view name  = trim(rest.substr(0, comma));
        rest = (comma == std::string_view::npos) ? std::string_view{} : rest.substr(comma + 1);
        if (!name.empty() && !insert_named(settings.disabled, name)) {
            settings.errors.push_back(fmt::format("ERHE_VULKAN_DISABLE has no name \"{}\": the names are {}", name, get_known_names()));
        }
    }
    return settings;
}

auto choose_vulkan_version(const uint32_t max_api_version, const uint32_t loader_api_version, const uint32_t device_api_version) -> uint32_t
{
    const uint32_t version = std::min({max_api_version, loader_api_version, device_api_version});
    return VK_MAKE_API_VERSION(0, VK_API_VERSION_MAJOR(version), VK_API_VERSION_MINOR(version), 0);
}

auto check_vulkan_requirements(
    const Vulkan_device_support&       support,
    const Vulkan_optional_feature_set& disabled,
    const Vertex_feature_policy        vertex_feature_policy
) -> Vulkan_requirements_result
{
    Vulkan_requirements_result result{};
    if (support.api_version < vulkan_version_1_1) {
        // The feature queries are Vulkan 1.1, so nothing else is known.
        result.missing.push_back(fmt::format("Vulkan 1.1 is needed, and {} is available", get_vulkan_version_name(support.api_version)));
        return result;
    }
    for (const Requirement& requirement : c_requirements) {
        if (support.*requirement.is_supported) {
            continue;
        }
        const bool is_disabled = requirement.optional_feature.has_value() && disabled.contains(requirement.optional_feature.value());
        const std::string reason =
            is_disabled                                         ? fmt::format("{} is turned off by ERHE_VULKAN_DISABLE", requirement.name) :
            (support.api_version < requirement.min_api_version) ? fmt::format("{} is used from Vulkan {} on, and the version in use is {}", requirement.name, get_vulkan_version_name(requirement.min_api_version), get_vulkan_version_name(support.api_version)) :
                                                                  fmt::format("{} is not supported by the device", requirement.name);
        const bool is_warning = (requirement.kind == Requirement_kind::vertex_feature) && (vertex_feature_policy == Vertex_feature_policy::warn);
        (is_warning ? result.warnings : result.missing).push_back(reason);
    }
    return result;
}

auto choose_texture_heap_path(const Vulkan_device_support& support) -> Texture_heap_path
{
    const bool has_descriptor_indexing =
        support.runtime_descriptor_array           &&
        support.descriptor_binding_partially_bound &&
        support.descriptor_binding_variable_count  &&
        support.sampled_image_update_after_bind;
    return has_descriptor_indexing ? Texture_heap_path::vulkan_descriptor_indexing : Texture_heap_path::vulkan_sampler_array;
}

auto choose_sampler_array_budget(const Vulkan_sampler_limits& limits, const uint32_t max_heap_size) -> Vulkan_sampler_array_budget
{
    const uint32_t sampler_count = std::min({
        limits.per_stage_samplers,
        limits.per_stage_sampled_images,
        limits.per_stage_resources / 2, // the other half is for buffers, images and attachments
        limits.descriptor_set_samplers,
        limits.descriptor_set_sampled_images
    });
    const uint32_t reserve   = std::min(dedicated_sampler_reserve, sampler_count / 2);
    const uint32_t heap_size = std::min({max_heap_size, sampler_count - reserve, limits.per_set_descriptors});
    return Vulkan_sampler_array_budget{
        .heap_size               = heap_size,
        .dedicated_sampler_count = sampler_count - heap_size
    };
}

} // namespace erhe::graphics

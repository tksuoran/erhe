// The Vulkan version choice, ERHE_VULKAN_DISABLE and the reasons of a refusal; no Vulkan device involved.

#include "erhe_graphics/vulkan/vulkan_device_requirements.hpp"

#include <gtest/gtest.h>

#include <string>
#include <string_view>
#include <vector>

namespace {

using erhe::graphics::Vertex_feature_policy;
using erhe::graphics::Vulkan_device_support;
using erhe::graphics::Vulkan_optional_feature;
using erhe::graphics::Vulkan_optional_feature_set;
using erhe::graphics::Vulkan_requirements_result;
using erhe::graphics::Vulkan_version_settings;
using erhe::graphics::Vulkan_version_setting_texts;
using erhe::graphics::check_vulkan_requirements;
using erhe::graphics::choose_vulkan_version;
using erhe::graphics::parse_vulkan_version_settings;
using erhe::graphics::vulkan_version_1_0;
using erhe::graphics::vulkan_version_1_1;
using erhe::graphics::vulkan_version_1_2;
using erhe::graphics::vulkan_version_1_3;

constexpr uint32_t c_version_1_1_191 = vulkan_version_1_1 | 191u;
constexpr uint32_t c_version_1_4_370 = (1u << 22) | (4u << 12) | 370u;

auto parse(const std::string_view max_api_version, const std::string_view disable_list) -> Vulkan_version_settings
{
    return parse_vulkan_version_settings(
        Vulkan_version_setting_texts{
            .max_api_version_source = "test setting",
            .max_api_version        = max_api_version,
            .disable_list           = disable_list
        }
    );
}

auto make_full_support() -> Vulkan_device_support
{
    return Vulkan_device_support{
        .api_version                                 = vulkan_version_1_3,
        .timeline_semaphore                          = true,
        .create_renderpass2                          = true,
        .shader_sampled_image_array_dynamic_indexing = true,
        .synchronization2                            = true,
        .runtime_descriptor_array                    = true,
        .descriptor_binding_partially_bound          = true,
        .descriptor_binding_variable_count           = true,
        .push_descriptor                             = true,
        .shader_clip_distance                        = true,
        .vertex_pipeline_stores_and_atomics          = true
    };
}

auto count_starting_with(const std::vector<std::string>& reasons, const std::string_view name) -> std::size_t
{
    std::size_t count = 0;
    for (const std::string& reason : reasons) {
        count += reason.starts_with(std::string{name} + " ") ? 1 : 0;
    }
    return count;
}

TEST(Vulkan_version, is_the_lowest_of_the_three)
{
    EXPECT_EQ(choose_vulkan_version(vulkan_version_1_3, c_version_1_4_370, c_version_1_4_370), vulkan_version_1_3);
    EXPECT_EQ(choose_vulkan_version(vulkan_version_1_1, c_version_1_4_370, c_version_1_4_370), vulkan_version_1_1);
    EXPECT_EQ(choose_vulkan_version(vulkan_version_1_3, c_version_1_4_370, c_version_1_1_191), vulkan_version_1_1);
    EXPECT_EQ(choose_vulkan_version(vulkan_version_1_3, vulkan_version_1_2, c_version_1_4_370), vulkan_version_1_2);
    EXPECT_EQ(choose_vulkan_version(vulkan_version_1_3, vulkan_version_1_0, c_version_1_4_370), vulkan_version_1_0);
}

TEST(Vulkan_version, setting_values)
{
    EXPECT_EQ(parse("1.1", "").max_api_version, vulkan_version_1_1);
    EXPECT_EQ(parse(" 1.2 ", "").max_api_version, vulkan_version_1_2);
    EXPECT_EQ(parse("1.3", "").max_api_version, vulkan_version_1_3);
    EXPECT_TRUE(parse("1.3", "").errors.empty());
    for (const std::string_view text : { "", "1.0", "1.4", "1.10", "1.1.0", "vulkan" }) {
        const Vulkan_version_settings settings = parse(text, "");
        ASSERT_EQ(settings.errors.size(), 1u) << text;
        EXPECT_TRUE(settings.errors.front().starts_with("test setting ")) << settings.errors.front();
    }
}

TEST(Vulkan_disable_list, names)
{
    const Vulkan_version_settings settings = parse("1.3", " synchronization2, VK_KHR_push_descriptor ,,multiDrawIndirect,");
    EXPECT_TRUE(settings.errors.empty());
    EXPECT_TRUE (settings.disabled.contains(Vulkan_optional_feature::synchronization2));
    EXPECT_TRUE (settings.disabled.contains(Vulkan_optional_feature::push_descriptor));
    EXPECT_TRUE (settings.disabled.contains(Vulkan_optional_feature::multi_draw_indirect));
    EXPECT_FALSE(settings.disabled.contains(Vulkan_optional_feature::descriptor_indexing));
    EXPECT_EQ(to_string(settings.disabled), "synchronization2, pushDescriptor, multiDrawIndirect");
    EXPECT_TRUE(parse("1.3", "").disabled.is_empty());
}

TEST(Vulkan_disable_list, floor_is_every_name)
{
    EXPECT_EQ(
        to_string(parse("1.3", "floor").disabled),
        "synchronization2, descriptorIndexing, pushDescriptor, shaderClipDistance, multiDrawIndirect, "
        "vertexPipelineStoresAndAtomics, hostQueryReset, calibratedTimestamps"
    );
}

TEST(Vulkan_disable_list, every_unknown_name_is_an_error)
{
    const Vulkan_version_settings settings = parse("9", "synchronisation2,floor,bogus");
    ASSERT_EQ(settings.errors.size(), 3u);
    EXPECT_NE(settings.errors[1].find("\"synchronisation2\""), std::string::npos);
    EXPECT_NE(settings.errors[2].find("\"bogus\""),            std::string::npos);
}

TEST(Vulkan_requirements, full_device_has_no_reason)
{
    const Vulkan_requirements_result result = check_vulkan_requirements(make_full_support(), {}, Vertex_feature_policy::require);
    EXPECT_TRUE(result.missing.empty());
    EXPECT_TRUE(result.warnings.empty());
}

TEST(Vulkan_requirements, every_missing_requirement_is_named)
{
    const Vulkan_device_support      nothing{ .api_version = vulkan_version_1_3 };
    const Vulkan_requirements_result result = check_vulkan_requirements(nothing, {}, Vertex_feature_policy::require);
    EXPECT_EQ(result.missing.size(), 10u);
    for (const std::string_view name : {
        "timelineSemaphore", "VK_KHR_create_renderpass2", "shaderSampledImageArrayDynamicIndexing", "synchronization2",
        "runtimeDescriptorArray", "descriptorBindingPartiallyBound", "descriptorBindingVariableDescriptorCount",
        "VK_KHR_push_descriptor", "shaderClipDistance", "vertexPipelineStoresAndAtomics"
    }) {
        EXPECT_EQ(count_starting_with(result.missing, name), 1u) << name;
    }
}

TEST(Vulkan_requirements, version_below_1_1_is_the_only_reason)
{
    const Vulkan_device_support      old{ .api_version = vulkan_version_1_0 };
    const Vulkan_requirements_result result = check_vulkan_requirements(old, {}, Vertex_feature_policy::require);
    EXPECT_EQ(result.missing, std::vector<std::string>{"Vulkan 1.1 is needed, and 1.0 is available"});
}

// doc/reference/tb328xu_vulkan_profile.json
TEST(Vulkan_requirements, tablet)
{
    const Vulkan_device_support tablet{
        .api_version                                 = choose_vulkan_version(vulkan_version_1_3, c_version_1_4_370, c_version_1_1_191),
        .timeline_semaphore                          = true,
        .create_renderpass2                          = true,
        .shader_sampled_image_array_dynamic_indexing = true
    };
    const Vulkan_requirements_result result = check_vulkan_requirements(tablet, {}, Vertex_feature_policy::warn);
    EXPECT_EQ(
        result.missing,
        (std::vector<std::string>{
            "synchronization2 is used from Vulkan 1.3 on, and the version in use is 1.1",
            "runtimeDescriptorArray is used from Vulkan 1.2 on, and the version in use is 1.1",
            "descriptorBindingPartiallyBound is used from Vulkan 1.2 on, and the version in use is 1.1",
            "descriptorBindingVariableDescriptorCount is used from Vulkan 1.2 on, and the version in use is 1.1",
            "VK_KHR_push_descriptor is not supported by the device"
        })
    );
    EXPECT_EQ(
        result.warnings,
        (std::vector<std::string>{
            "shaderClipDistance is not supported by the device",
            "vertexPipelineStoresAndAtomics is not supported by the device"
        })
    );
}

TEST(Vulkan_requirements, disabled_feature_names_the_variable)
{
    Vulkan_device_support support = make_full_support();
    support.push_descriptor = false;
    Vulkan_optional_feature_set disabled;
    disabled.insert(Vulkan_optional_feature::push_descriptor);
    const Vulkan_requirements_result result = check_vulkan_requirements(support, disabled, Vertex_feature_policy::require);
    EXPECT_EQ(result.missing, std::vector<std::string>{"VK_KHR_push_descriptor is turned off by ERHE_VULKAN_DISABLE"});
}

} // anonymous namespace

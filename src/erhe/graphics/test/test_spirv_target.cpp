// The SPIR-V target of each Vulkan version; no graphics device involved.

#include "erhe_graphics/spirv_target.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <string_view>

namespace {

using erhe::graphics::Spirv_target;
using erhe::graphics::get_vulkan_spirv_target;
using erhe::graphics::get_vulkan_spirv_target_of_module;

class Expected_target
{
public:
    uint32_t         vulkan_api_version;
    unsigned int     spirv_version;
    std::string_view name;
};

constexpr std::array<Expected_target, 4> c_expected{{
    { (1u << 22) | (1u << 12), 0x00010300u, "vulkan1.1" },
    { (1u << 22) | (2u << 12), 0x00010500u, "vulkan1.2" },
    { (1u << 22) | (3u << 12), 0x00010600u, "vulkan1.3" },
    { (1u << 22) | (4u << 12), 0x00010600u, "vulkan1.3" }
}};

TEST(Spirv_target, by_vulkan_version)
{
    for (const Expected_target& expected : c_expected) {
        const Spirv_target target = get_vulkan_spirv_target(expected.vulkan_api_version);
        EXPECT_EQ(static_cast<unsigned int>(target.spirv_version), expected.spirv_version);
        EXPECT_EQ(std::string_view{target.name}, expected.name);
    }
}

TEST(Spirv_target, of_a_module)
{
    for (const Expected_target& expected : c_expected) {
        const std::array<unsigned int, 5> header{0x07230203u, expected.spirv_version, 0u, 1u, 0u};
        EXPECT_EQ(std::string_view{get_vulkan_spirv_target_of_module(header).name}, expected.name);
    }
}

} // anonymous namespace

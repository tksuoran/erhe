#include "erhe_graphics/spirv_target.hpp"

#include "erhe_verify/verify.hpp"

#include <array>

namespace erhe::graphics {

namespace {

class Vulkan_target_row
{
public:
    uint32_t     vulkan_api_version; // the lowest one the target is for
    Spirv_target target;
};

// The highest SPIR-V version that each Vulkan version accepts without an extension, newest first
constexpr std::array<Vulkan_target_row, 3> c_vulkan_targets{{
    {
        (1u << 22) | (3u << 12),
        {
            .client         = glslang::EShClient::EShClientVulkan,
            .client_version = glslang::EShTargetClientVersion::EShTargetVulkan_1_3,
            .spirv_version  = glslang::EShTargetLanguageVersion::EShTargetSpv_1_6,
            .tools_env      = SPV_ENV_VULKAN_1_3,
            .name           = "vulkan1.3"
        }
    },
    {
        (1u << 22) | (2u << 12),
        {
            .client         = glslang::EShClient::EShClientVulkan,
            .client_version = glslang::EShTargetClientVersion::EShTargetVulkan_1_2,
            .spirv_version  = glslang::EShTargetLanguageVersion::EShTargetSpv_1_5,
            .tools_env      = SPV_ENV_VULKAN_1_2,
            .name           = "vulkan1.2"
        }
    },
    {
        (1u << 22) | (1u << 12),
        {
            .client         = glslang::EShClient::EShClientVulkan,
            .client_version = glslang::EShTargetClientVersion::EShTargetVulkan_1_1,
            .spirv_version  = glslang::EShTargetLanguageVersion::EShTargetSpv_1_3,
            .tools_env      = SPV_ENV_VULKAN_1_1,
            .name           = "vulkan1.1"
        }
    }
}};

} // anonymous namespace

auto get_vulkan_spirv_target(const uint32_t vulkan_api_version) -> Spirv_target
{
    for (const Vulkan_target_row& row : c_vulkan_targets) {
        if (vulkan_api_version >= row.vulkan_api_version) {
            return row.target;
        }
    }
    ERHE_FATAL("No SPIR-V target for Vulkan API version %08x", vulkan_api_version);
}

auto get_vulkan_spirv_target_of_module(const std::span<const unsigned int> spirv) -> Spirv_target
{
    ERHE_VERIFY(spirv.size() > 1);
    const unsigned int spirv_version = spirv[1];
    for (const Vulkan_target_row& row : c_vulkan_targets) {
        if (spirv_version >= static_cast<unsigned int>(row.target.spirv_version)) {
            return row.target;
        }
    }
    return c_vulkan_targets.back().target;
}

} // namespace erhe::graphics

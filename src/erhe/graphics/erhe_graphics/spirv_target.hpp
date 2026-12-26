#pragma once

#include "glslang/Public/ShaderLang.h"

#include <spirv-tools/libspirv.h>

#include <cstdint>
#include <span>

namespace erhe::graphics {

// The environment a SPIR-V module is compiled for (doc/erhe/vulkan_backend.md "Shaders").
class Spirv_target
{
public:
    glslang::EShClient                client        {glslang::EShClient::EShClientVulkan};
    glslang::EShTargetClientVersion   client_version{glslang::EShTargetClientVersion::EShTargetVulkan_1_3};
    glslang::EShTargetLanguageVersion spirv_version {glslang::EShTargetLanguageVersion::EShTargetSpv_1_6};
    spv_target_env                    tools_env     {SPV_ENV_VULKAN_1_3};
    const char*                       name          {"vulkan1.3"}; // as spirv-val --target-env takes it
};

// vulkan_api_version is encoded as VK_API_VERSION_1_x, 1.1 or higher.
[[nodiscard]] auto get_vulkan_spirv_target(uint32_t vulkan_api_version) -> Spirv_target;

// The Vulkan target whose SPIR-V version the header of the module names.
[[nodiscard]] auto get_vulkan_spirv_target_of_module(std::span<const unsigned int> spirv) -> Spirv_target;

} // namespace erhe::graphics

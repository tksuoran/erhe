#pragma once

#include "erhe_graphics/vulkan/vulkan_barrier_side.hpp"

#include "volk.h"

#include <cstddef>
#include <optional>

// synchronization2 commands recorded with the commands of Vulkan 1.0
// (doc/erhe/vulkan_backend.md "Without synchronization2").

namespace erhe::graphics {

enum class Geometry_shader_stage : unsigned int {
    disabled = 0,
    enabled  = 1
};

constexpr std::size_t lowered_barrier_batch_capacity      = 16; // of each kind; a longer list becomes more commands
constexpr std::size_t lowered_submit_command_buffer_limit = 64;
constexpr std::size_t lowered_submit_semaphore_limit      = 16; // waits and signals each

// Empty when a bit has no form in Vulkan 1.0 and its extensions
[[nodiscard]] auto lower_pipeline_stages(VkPipelineStageFlags2 stages, Barrier_side side, Geometry_shader_stage geometry_shader_stage) -> std::optional<VkPipelineStageFlags>;
[[nodiscard]] auto lower_access         (VkAccessFlags2 access) -> std::optional<VkAccessFlags>;

// One command per different pair of stage masks
void lower_pipeline_barrier(
    VkCommandBuffer          command_buffer,
    const VkDependencyInfo&  dependency_info,
    Geometry_shader_stage    geometry_shader_stage,
    PFN_vkCmdPipelineBarrier cmd_pipeline_barrier
);

[[nodiscard]] auto lower_queue_submit(
    VkQueue               queue,
    const VkSubmitInfo2&  submit_info,
    VkFence               fence,
    Geometry_shader_stage geometry_shader_stage,
    PFN_vkQueueSubmit     queue_submit
) -> VkResult;

// Points the synchronization2 commands of volk at the lowering, for a device without the feature.
void use_lowered_synchronization2(Geometry_shader_stage geometry_shader_stage);

} // namespace erhe::graphics

#include "erhe_graphics/vulkan/vulkan_synchronization2_lowering.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace {

using erhe::graphics::Barrier_side;
using erhe::graphics::Geometry_shader_stage;
using erhe::graphics::lower_access;
using erhe::graphics::lower_pipeline_barrier;
using erhe::graphics::lower_pipeline_stages;
using erhe::graphics::lower_queue_submit;

// What the lowering passed to vkCmdPipelineBarrier
class Barrier_command
{
public:
    VkCommandBuffer                    command_buffer;
    VkPipelineStageFlags               source;
    VkPipelineStageFlags               destination;
    VkDependencyFlags                  flags;
    std::vector<VkMemoryBarrier>       memory_barriers;
    std::vector<VkBufferMemoryBarrier> buffer_barriers;
    std::vector<VkImageMemoryBarrier>  image_barriers;
};

// What the lowering passed to vkQueueSubmit
class Submit_command
{
public:
    VkQueue                           queue;
    VkFence                           fence;
    std::vector<VkCommandBuffer>      command_buffers;
    std::vector<VkSemaphore>          wait_semaphores;
    std::vector<VkPipelineStageFlags> wait_stages;
    std::vector<uint64_t>             wait_values;
    std::vector<VkSemaphore>          signal_semaphores;
    std::vector<uint64_t>             signal_values;
};

std::vector<Barrier_command> s_barrier_commands;
std::vector<Submit_command>  s_submit_commands;

void VKAPI_CALL record_barrier(
    const VkCommandBuffer              command_buffer,
    const VkPipelineStageFlags         source,
    const VkPipelineStageFlags         destination,
    const VkDependencyFlags            flags,
    const uint32_t                     memory_barrier_count,
    const VkMemoryBarrier* const       memory_barriers,
    const uint32_t                     buffer_barrier_count,
    const VkBufferMemoryBarrier* const buffer_barriers,
    const uint32_t                     image_barrier_count,
    const VkImageMemoryBarrier* const  image_barriers
)
{
    s_barrier_commands.push_back(
        Barrier_command{
            .command_buffer  = command_buffer,
            .source          = source,
            .destination     = destination,
            .flags           = flags,
            .memory_barriers = {memory_barriers, memory_barriers + memory_barrier_count},
            .buffer_barriers = {buffer_barriers, buffer_barriers + buffer_barrier_count},
            .image_barriers  = {image_barriers,  image_barriers  + image_barrier_count}
        }
    );
}

auto VKAPI_CALL record_submit(const VkQueue queue, const uint32_t submit_count, const VkSubmitInfo* const submits, const VkFence fence) -> VkResult
{
    EXPECT_EQ(submit_count, 1u);
    const VkSubmitInfo& submit = submits[0];
    EXPECT_EQ(submit.sType, VK_STRUCTURE_TYPE_SUBMIT_INFO);
    const VkTimelineSemaphoreSubmitInfo& timeline = *static_cast<const VkTimelineSemaphoreSubmitInfo*>(submit.pNext);
    EXPECT_EQ(timeline.sType, VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO);
    EXPECT_EQ(timeline.pNext, nullptr);
    s_submit_commands.push_back(
        Submit_command{
            .queue             = queue,
            .fence             = fence,
            .command_buffers   = {submit.pCommandBuffers,          submit.pCommandBuffers          + submit.commandBufferCount},
            .wait_semaphores   = {submit.pWaitSemaphores,          submit.pWaitSemaphores          + submit.waitSemaphoreCount},
            .wait_stages       = {submit.pWaitDstStageMask,        submit.pWaitDstStageMask        + submit.waitSemaphoreCount},
            .wait_values       = {timeline.pWaitSemaphoreValues,   timeline.pWaitSemaphoreValues   + timeline.waitSemaphoreValueCount},
            .signal_semaphores = {submit.pSignalSemaphores,        submit.pSignalSemaphores        + submit.signalSemaphoreCount},
            .signal_values     = {timeline.pSignalSemaphoreValues, timeline.pSignalSemaphoreValues + timeline.signalSemaphoreValueCount}
        }
    );
    return VK_ERROR_DEVICE_LOST; // shows that the result comes back
}

template <typename Handle>
[[nodiscard]] auto make_handle(const uint64_t value) -> Handle
{
    return (Handle)(value); // a pointer or an integer, by the platform
}

[[nodiscard]] auto make_memory_barrier(
    const VkPipelineStageFlags2 source_stage,
    const VkAccessFlags2        source_access,
    const VkPipelineStageFlags2 destination_stage,
    const VkAccessFlags2        destination_access
) -> VkMemoryBarrier2
{
    return VkMemoryBarrier2{
        .sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER_2,
        .pNext         = nullptr,
        .srcStageMask  = source_stage,
        .srcAccessMask = source_access,
        .dstStageMask  = destination_stage,
        .dstAccessMask = destination_access
    };
}

[[nodiscard]] auto make_buffer_barrier(const VkPipelineStageFlags2 source_stage, const VkPipelineStageFlags2 destination_stage) -> VkBufferMemoryBarrier2
{
    return VkBufferMemoryBarrier2{
        .sType               = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER_2,
        .pNext               = nullptr,
        .srcStageMask        = source_stage,
        .srcAccessMask       = VK_ACCESS_2_TRANSFER_WRITE_BIT,
        .dstStageMask        = destination_stage,
        .dstAccessMask       = VK_ACCESS_2_SHADER_STORAGE_READ_BIT,
        .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .dstQueueFamilyIndex = 3,
        .buffer              = make_handle<VkBuffer>(7),
        .offset              = 256,
        .size                = 512
    };
}

[[nodiscard]] auto make_image_barrier(const VkPipelineStageFlags2 source_stage, const VkPipelineStageFlags2 destination_stage, const uint32_t level) -> VkImageMemoryBarrier2
{
    return VkImageMemoryBarrier2{
        .sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER_2,
        .pNext               = nullptr,
        .srcStageMask        = source_stage,
        .srcAccessMask       = VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT,
        .dstStageMask        = destination_stage,
        .dstAccessMask       = VK_ACCESS_2_SHADER_SAMPLED_READ_BIT,
        .oldLayout           = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
        .newLayout           = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL,
        .srcQueueFamilyIndex = 2,
        .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
        .image               = make_handle<VkImage>(9),
        .subresourceRange    = {
            .aspectMask     = VK_IMAGE_ASPECT_COLOR_BIT,
            .baseMipLevel   = level,
            .levelCount     = 1,
            .baseArrayLayer = 4,
            .layerCount     = 5
        }
    };
}

[[nodiscard]] auto lower(
    const std::vector<VkMemoryBarrier2>&       memory_barriers,
    const std::vector<VkBufferMemoryBarrier2>& buffer_barriers,
    const std::vector<VkImageMemoryBarrier2>&  image_barriers
) -> std::vector<Barrier_command>
{
    const VkDependencyInfo dependency_info{
        .sType                    = VK_STRUCTURE_TYPE_DEPENDENCY_INFO,
        .pNext                    = nullptr,
        .dependencyFlags          = VK_DEPENDENCY_BY_REGION_BIT,
        .memoryBarrierCount       = static_cast<uint32_t>(memory_barriers.size()),
        .pMemoryBarriers          = memory_barriers.data(),
        .bufferMemoryBarrierCount = static_cast<uint32_t>(buffer_barriers.size()),
        .pBufferMemoryBarriers    = buffer_barriers.data(),
        .imageMemoryBarrierCount  = static_cast<uint32_t>(image_barriers.size()),
        .pImageMemoryBarriers     = image_barriers.data()
    };
    s_barrier_commands.clear();
    lower_pipeline_barrier(make_handle<VkCommandBuffer>(5), dependency_info, Geometry_shader_stage::disabled, record_barrier);
    return s_barrier_commands;
}

[[nodiscard]] auto make_semaphore(const uint64_t handle, const uint64_t value, const VkPipelineStageFlags2 stage) -> VkSemaphoreSubmitInfo
{
    return VkSemaphoreSubmitInfo{
        .sType       = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .pNext       = nullptr,
        .semaphore   = make_handle<VkSemaphore>(handle),
        .value       = value,
        .stageMask   = stage,
        .deviceIndex = 0
    };
}

// Every bit of the 64: what it becomes, or that it is an error
TEST(Vulkan_synchronization2_lowering, every_stage_bit)
{
    for (const Barrier_side side : { Barrier_side::source, Barrier_side::destination }) {
        for (uint32_t bit = 0; bit < 64; ++bit) {
            const VkPipelineStageFlags2         stage   = VkPipelineStageFlags2{1} << bit;
            const std::optional<VkPipelineStageFlags> lowered = lower_pipeline_stages(stage, side, Geometry_shader_stage::enabled);
            std::optional<VkPipelineStageFlags> expected;
            switch (stage) {
                case VK_PIPELINE_STAGE_2_COPY_BIT:
                case VK_PIPELINE_STAGE_2_RESOLVE_BIT:
                case VK_PIPELINE_STAGE_2_BLIT_BIT:
                case VK_PIPELINE_STAGE_2_CLEAR_BIT:                      expected = VK_PIPELINE_STAGE_TRANSFER_BIT; break;
                case VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT:
                case VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT:     expected = VK_PIPELINE_STAGE_VERTEX_INPUT_BIT; break;
                case VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT:  expected = VK_PIPELINE_STAGE_VERTEX_SHADER_BIT | VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT; break;
                default:                                                 if (bit <= 25) { expected = VkPipelineStageFlags{1} << bit; } break;
            }
            EXPECT_EQ(lowered, expected) << "bit " << bit;
        }
    }
}

TEST(Vulkan_synchronization2_lowering, every_access_bit)
{
    for (uint32_t bit = 0; bit < 64; ++bit) {
        const VkAccessFlags2         access = VkAccessFlags2{1} << bit;
        std::optional<VkAccessFlags> expected;
        switch (access) {
            case VK_ACCESS_2_SHADER_SAMPLED_READ_BIT:
            case VK_ACCESS_2_SHADER_STORAGE_READ_BIT:  expected = VK_ACCESS_SHADER_READ_BIT;  break;
            case VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT: expected = VK_ACCESS_SHADER_WRITE_BIT; break;
            default:                                   if (bit <= 27) { expected = VkAccessFlags{1} << bit; } break;
        }
        EXPECT_EQ(lower_access(access), expected) << "bit " << bit;
    }
    EXPECT_EQ(lower_access(VK_ACCESS_2_NONE), std::optional<VkAccessFlags>{0u});
}

TEST(Vulkan_synchronization2_lowering, masks)
{
    // No stage is the end of the pipe that waits for nothing, or that nothing waits for.
    EXPECT_EQ(lower_pipeline_stages(VK_PIPELINE_STAGE_2_NONE, Barrier_side::source,      Geometry_shader_stage::enabled).value(), VkPipelineStageFlags{VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT});
    EXPECT_EQ(lower_pipeline_stages(VK_PIPELINE_STAGE_2_NONE, Barrier_side::destination, Geometry_shader_stage::enabled).value(), VkPipelineStageFlags{VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT});

    EXPECT_EQ(
        lower_pipeline_stages(VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT, Barrier_side::source, Geometry_shader_stage::disabled).value(),
        VkPipelineStageFlags{VK_PIPELINE_STAGE_VERTEX_SHADER_BIT}
    );
    EXPECT_EQ(
        lower_pipeline_stages(
            VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT | VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT | VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT,
            Barrier_side::destination, Geometry_shader_stage::disabled
        ).value(),
        VkPipelineStageFlags{VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_VERTEX_INPUT_BIT | VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT}
    );
    EXPECT_EQ(
        lower_access(VK_ACCESS_2_SHADER_SAMPLED_READ_BIT | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT | VK_ACCESS_2_HOST_READ_BIT).value(),
        VkAccessFlags{VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT}
    );

    // One bit without an old form makes the mask an error, whatever is beside it.
    EXPECT_FALSE(lower_pipeline_stages(VK_PIPELINE_STAGE_2_COPY_BIT | VK_PIPELINE_STAGE_2_VIDEO_DECODE_BIT_KHR, Barrier_side::source, Geometry_shader_stage::enabled).has_value());
    EXPECT_FALSE(lower_access(VK_ACCESS_2_SHADER_READ_BIT | VK_ACCESS_2_VIDEO_DECODE_READ_BIT_KHR).has_value());
}

TEST(Vulkan_synchronization2_lowering, barrier_fields)
{
    const std::vector<Barrier_command> commands = lower(
        { make_memory_barrier(VK_PIPELINE_STAGE_2_COPY_BIT, VK_ACCESS_2_TRANSFER_WRITE_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, VK_ACCESS_2_UNIFORM_READ_BIT) },
        { make_buffer_barrier(VK_PIPELINE_STAGE_2_COPY_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT) },
        { make_image_barrier (VK_PIPELINE_STAGE_2_COPY_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT, 6) }
    );
    ASSERT_EQ(commands.size(), 1u);
    const Barrier_command& command = commands.front();
    EXPECT_EQ(command.command_buffer, make_handle<VkCommandBuffer>(5));
    EXPECT_EQ(command.source,         VkPipelineStageFlags{VK_PIPELINE_STAGE_TRANSFER_BIT});
    EXPECT_EQ(command.destination,    VkPipelineStageFlags{VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT});
    EXPECT_EQ(command.flags,          VkDependencyFlags{VK_DEPENDENCY_BY_REGION_BIT});

    ASSERT_EQ(command.memory_barriers.size(), 1u);
    EXPECT_EQ(command.memory_barriers[0].sType,         VK_STRUCTURE_TYPE_MEMORY_BARRIER);
    EXPECT_EQ(command.memory_barriers[0].srcAccessMask, VkAccessFlags{VK_ACCESS_TRANSFER_WRITE_BIT});
    EXPECT_EQ(command.memory_barriers[0].dstAccessMask, VkAccessFlags{VK_ACCESS_UNIFORM_READ_BIT});

    ASSERT_EQ(command.buffer_barriers.size(), 1u);
    const VkBufferMemoryBarrier& buffer = command.buffer_barriers[0];
    EXPECT_EQ(buffer.sType,               VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER);
    EXPECT_EQ(buffer.srcAccessMask,       VkAccessFlags{VK_ACCESS_TRANSFER_WRITE_BIT});
    EXPECT_EQ(buffer.dstAccessMask,       VkAccessFlags{VK_ACCESS_SHADER_READ_BIT});
    EXPECT_EQ(buffer.srcQueueFamilyIndex, VK_QUEUE_FAMILY_IGNORED);
    EXPECT_EQ(buffer.dstQueueFamilyIndex, 3u);
    EXPECT_EQ(buffer.buffer,              make_handle<VkBuffer>(7));
    EXPECT_EQ(buffer.offset,              256u);
    EXPECT_EQ(buffer.size,                512u);

    ASSERT_EQ(command.image_barriers.size(), 1u);
    const VkImageMemoryBarrier& image = command.image_barriers[0];
    EXPECT_EQ(image.sType,                           VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
    EXPECT_EQ(image.srcAccessMask,                   VkAccessFlags{VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT});
    EXPECT_EQ(image.dstAccessMask,                   VkAccessFlags{VK_ACCESS_SHADER_READ_BIT});
    EXPECT_EQ(image.oldLayout,                       VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    EXPECT_EQ(image.newLayout,                       VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    EXPECT_EQ(image.srcQueueFamilyIndex,             2u);
    EXPECT_EQ(image.dstQueueFamilyIndex,             VK_QUEUE_FAMILY_IGNORED);
    EXPECT_EQ(image.image,                           make_handle<VkImage>(9));
    EXPECT_EQ(image.subresourceRange.baseMipLevel,   6u);
    EXPECT_EQ(image.subresourceRange.baseArrayLayer, 4u);
    EXPECT_EQ(image.subresourceRange.layerCount,     5u);
}

// Color output before fragment and copy before vertex must not become color output before vertex.
TEST(Vulkan_synchronization2_lowering, one_command_per_stage_pair)
{
    const std::vector<Barrier_command> commands = lower(
        {
            make_memory_barrier(VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_ACCESS_2_COLOR_ATTACHMENT_WRITE_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, VK_ACCESS_2_SHADER_SAMPLED_READ_BIT),
            make_memory_barrier(VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE, VK_PIPELINE_STAGE_2_NONE, VK_ACCESS_2_NONE)
        },
        {
            make_buffer_barrier(VK_PIPELINE_STAGE_2_COPY_BIT, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT),
            make_buffer_barrier(VK_PIPELINE_STAGE_2_ALL_TRANSFER_BIT, VK_PIPELINE_STAGE_2_VERTEX_SHADER_BIT) // the same after the lowering
        },
        {
            make_image_barrier(VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 0),
            make_image_barrier(VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_COMPUTE_SHADER_BIT,  1),
            make_image_barrier(VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, 2)
        }
    );
    ASSERT_EQ(commands.size(), 4u);

    EXPECT_EQ(commands[0].source,      VkPipelineStageFlags{VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT});
    EXPECT_EQ(commands[0].destination, VkPipelineStageFlags{VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT});
    EXPECT_EQ(commands[0].memory_barriers.size(), 1u);
    EXPECT_EQ(commands[0].buffer_barriers.size(), 0u);
    ASSERT_EQ(commands[0].image_barriers.size(),  2u);
    EXPECT_EQ(commands[0].image_barriers[0].subresourceRange.baseMipLevel, 0u);
    EXPECT_EQ(commands[0].image_barriers[1].subresourceRange.baseMipLevel, 2u);

    EXPECT_EQ(commands[1].source,      VkPipelineStageFlags{VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT});
    EXPECT_EQ(commands[1].destination, VkPipelineStageFlags{VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT});

    EXPECT_EQ(commands[2].source,      VkPipelineStageFlags{VK_PIPELINE_STAGE_TRANSFER_BIT});
    EXPECT_EQ(commands[2].destination, VkPipelineStageFlags{VK_PIPELINE_STAGE_VERTEX_SHADER_BIT});
    EXPECT_EQ(commands[2].memory_barriers.size(), 0u);
    EXPECT_EQ(commands[2].buffer_barriers.size(), 2u);

    EXPECT_EQ(commands[3].destination, VkPipelineStageFlags{VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT});
    ASSERT_EQ(commands[3].image_barriers.size(), 1u);
    EXPECT_EQ(commands[3].image_barriers[0].subresourceRange.baseMipLevel, 1u);
}

TEST(Vulkan_synchronization2_lowering, long_and_empty_lists)
{
    EXPECT_TRUE(lower({}, {}, {}).empty());

    constexpr uint32_t capacity = static_cast<uint32_t>(erhe::graphics::lowered_barrier_batch_capacity);
    std::vector<VkImageMemoryBarrier2> barriers;
    for (uint32_t level = 0; level < ((2 * capacity) + 1); ++level) {
        barriers.push_back(make_image_barrier(VK_PIPELINE_STAGE_2_COPY_BIT, VK_PIPELINE_STAGE_2_FRAGMENT_SHADER_BIT, level));
    }
    const std::vector<Barrier_command> commands = lower({}, {}, barriers);
    ASSERT_EQ(commands.size(), 3u);
    uint32_t level = 0;
    for (const Barrier_command& command : commands) {
        EXPECT_EQ(command.source,      VkPipelineStageFlags{VK_PIPELINE_STAGE_TRANSFER_BIT});
        EXPECT_EQ(command.destination, VkPipelineStageFlags{VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT});
        for (const VkImageMemoryBarrier& barrier : command.image_barriers) {
            EXPECT_EQ(barrier.subresourceRange.baseMipLevel, level++);
        }
    }
    EXPECT_EQ(level, (2 * capacity) + 1);
}

TEST(Vulkan_synchronization2_lowering, submit_with_binary_and_timeline_semaphores)
{
    const std::array<VkCommandBufferSubmitInfo, 2> command_buffers{{
        { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .pNext = nullptr, .commandBuffer = make_handle<VkCommandBuffer>(11), .deviceMask = 0 },
        { .sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO, .pNext = nullptr, .commandBuffer = make_handle<VkCommandBuffer>(12), .deviceMask = 0 }
    }};
    const std::array<VkSemaphoreSubmitInfo, 3> waits{
        make_semaphore(21, 0,  VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT),
        make_semaphore(22, 77, VK_PIPELINE_STAGE_2_COPY_BIT),
        make_semaphore(23, 0,  VK_PIPELINE_STAGE_2_NONE)
    };
    const std::array<VkSemaphoreSubmitInfo, 2> signals{
        make_semaphore(31, 0,          VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT),
        make_semaphore(32, 1ull << 40, VK_PIPELINE_STAGE_2_COLOR_ATTACHMENT_OUTPUT_BIT)
    };
    const VkSubmitInfo2 submit_info{
        .sType                    = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .pNext                    = nullptr,
        .flags                    = 0,
        .waitSemaphoreInfoCount   = static_cast<uint32_t>(waits.size()),
        .pWaitSemaphoreInfos      = waits.data(),
        .commandBufferInfoCount   = static_cast<uint32_t>(command_buffers.size()),
        .pCommandBufferInfos      = command_buffers.data(),
        .signalSemaphoreInfoCount = static_cast<uint32_t>(signals.size()),
        .pSignalSemaphoreInfos    = signals.data()
    };
    s_submit_commands.clear();
    const VkResult result = lower_queue_submit(make_handle<VkQueue>(41), submit_info, make_handle<VkFence>(42), Geometry_shader_stage::disabled, record_submit);
    EXPECT_EQ(result, VK_ERROR_DEVICE_LOST);
    ASSERT_EQ(s_submit_commands.size(), 1u);
    const Submit_command& submit = s_submit_commands.front();
    EXPECT_EQ(submit.queue, make_handle<VkQueue>(41));
    EXPECT_EQ(submit.fence, make_handle<VkFence>(42));
    EXPECT_EQ(submit.command_buffers,   (std::vector<VkCommandBuffer>{make_handle<VkCommandBuffer>(11), make_handle<VkCommandBuffer>(12)}));
    EXPECT_EQ(submit.wait_semaphores,   (std::vector<VkSemaphore>{make_handle<VkSemaphore>(21), make_handle<VkSemaphore>(22), make_handle<VkSemaphore>(23)}));
    EXPECT_EQ(submit.wait_values,       (std::vector<uint64_t>{0, 77, 0}));
    EXPECT_EQ(submit.wait_stages,       (std::vector<VkPipelineStageFlags>{VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT}));
    EXPECT_EQ(submit.signal_semaphores, (std::vector<VkSemaphore>{make_handle<VkSemaphore>(31), make_handle<VkSemaphore>(32)}));
    EXPECT_EQ(submit.signal_values,     (std::vector<uint64_t>{0, 1ull << 40}));
}

// The end of a frame without a command buffer: a timeline signal alone
TEST(Vulkan_synchronization2_lowering, submit_with_a_signal_only)
{
    const VkSemaphoreSubmitInfo signal = make_semaphore(31, 8, VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT);
    const VkSubmitInfo2 submit_info{
        .sType                    = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .pNext                    = nullptr,
        .flags                    = 0,
        .waitSemaphoreInfoCount   = 0,
        .pWaitSemaphoreInfos      = nullptr,
        .commandBufferInfoCount   = 0,
        .pCommandBufferInfos      = nullptr,
        .signalSemaphoreInfoCount = 1,
        .pSignalSemaphoreInfos    = &signal
    };
    s_submit_commands.clear();
    static_cast<void>(lower_queue_submit(make_handle<VkQueue>(41), submit_info, VK_NULL_HANDLE, Geometry_shader_stage::disabled, record_submit));
    ASSERT_EQ(s_submit_commands.size(), 1u);
    const Submit_command& submit = s_submit_commands.front();
    EXPECT_EQ(submit.fence, make_handle<VkFence>(0));
    EXPECT_TRUE(submit.command_buffers.empty());
    EXPECT_TRUE(submit.wait_semaphores.empty());
    EXPECT_EQ(submit.signal_values, std::vector<uint64_t>{8});
}

} // namespace

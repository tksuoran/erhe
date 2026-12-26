#include "erhe_graphics/vulkan/vulkan_synchronization2_lowering.hpp"

#include "erhe_verify/verify.hpp"

#include <array>
#include <cstdint>

namespace erhe::graphics {

namespace {

// The bits that have the same value in VkPipelineStageFlagBits, TOP_OF_PIPE to ACCELERATION_STRUCTURE_BUILD
constexpr VkPipelineStageFlags2 c_common_stages = 0x03ffffffu;

// The bits that have the same value in VkAccessFlagBits, INDIRECT_COMMAND_READ to TRANSFORM_FEEDBACK_COUNTER_WRITE
constexpr VkAccessFlags2 c_common_access = 0x0fffffffu;

static_assert(VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR == VkPipelineStageFlags2{VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR});
static_assert(VK_PIPELINE_STAGE_2_ACCELERATION_STRUCTURE_BUILD_BIT_KHR == ((c_common_stages >> 1) + 1));
static_assert(VK_ACCESS_2_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT     == VkAccessFlags2{VK_ACCESS_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT});
static_assert(VK_ACCESS_2_TRANSFORM_FEEDBACK_COUNTER_WRITE_BIT_EXT     == ((c_common_access >> 1) + 1));

constexpr VkPipelineStageFlags2 c_transfer_stages =
    VK_PIPELINE_STAGE_2_COPY_BIT    |
    VK_PIPELINE_STAGE_2_RESOLVE_BIT |
    VK_PIPELINE_STAGE_2_BLIT_BIT    |
    VK_PIPELINE_STAGE_2_CLEAR_BIT;

constexpr VkPipelineStageFlags2 c_vertex_input_stages =
    VK_PIPELINE_STAGE_2_INDEX_INPUT_BIT |
    VK_PIPELINE_STAGE_2_VERTEX_ATTRIBUTE_INPUT_BIT;

constexpr VkAccessFlags2 c_shader_read_access =
    VK_ACCESS_2_SHADER_SAMPLED_READ_BIT |
    VK_ACCESS_2_SHADER_STORAGE_READ_BIT;

[[nodiscard]] auto require_stages(const VkPipelineStageFlags2 stages, const Barrier_side side, const Geometry_shader_stage geometry_shader_stage) -> VkPipelineStageFlags
{
    const std::optional<VkPipelineStageFlags> lowered = lower_pipeline_stages(stages, side, geometry_shader_stage);
    if (!lowered.has_value()) {
        ERHE_FATAL("pipeline stages 0x%llx need synchronization2", static_cast<unsigned long long>(stages));
    }
    return lowered.value();
}

[[nodiscard]] auto require_access(const VkAccessFlags2 access) -> VkAccessFlags
{
    const std::optional<VkAccessFlags> lowered = lower_access(access);
    if (!lowered.has_value()) {
        ERHE_FATAL("access 0x%llx needs synchronization2", static_cast<unsigned long long>(access));
    }
    return lowered.value();
}

[[nodiscard]] auto require_layout(const VkImageLayout layout) -> VkImageLayout
{
    ERHE_VERIFY((layout != VK_IMAGE_LAYOUT_ATTACHMENT_OPTIMAL) && (layout != VK_IMAGE_LAYOUT_READ_ONLY_OPTIMAL)); // new in synchronization2
    return layout;
}

class Stage_pair
{
public:
    VkPipelineStageFlags source;
    VkPipelineStageFlags destination;

    [[nodiscard]] auto operator==(const Stage_pair&) const -> bool = default;
};

// The barriers of a dependency under one index: memory, then buffer, then image barriers
class Barrier_list
{
public:
    [[nodiscard]] auto get_count() const -> uint32_t
    {
        return dependency_info.memoryBarrierCount + dependency_info.bufferMemoryBarrierCount + dependency_info.imageMemoryBarrierCount;
    }

    [[nodiscard]] auto get_stage_pair(const uint32_t index) const -> Stage_pair
    {
        const uint32_t image_begin = dependency_info.memoryBarrierCount + dependency_info.bufferMemoryBarrierCount;
        if (index < dependency_info.memoryBarrierCount) {
            return make_stage_pair(dependency_info.pMemoryBarriers[index]);
        }
        if (index < image_begin) {
            return make_stage_pair(dependency_info.pBufferMemoryBarriers[index - dependency_info.memoryBarrierCount]);
        }
        return make_stage_pair(dependency_info.pImageMemoryBarriers[index - image_begin]);
    }

    const VkDependencyInfo& dependency_info;
    Geometry_shader_stage   geometry_shader_stage;

private:
    template <typename T>
    [[nodiscard]] auto make_stage_pair(const T& barrier) const -> Stage_pair
    {
        return Stage_pair{
            .source      = require_stages(barrier.srcStageMask, Barrier_side::source,      geometry_shader_stage),
            .destination = require_stages(barrier.dstStageMask, Barrier_side::destination, geometry_shader_stage)
        };
    }
};

// The barriers of one vkCmdPipelineBarrier
class Barrier_batch
{
public:
    Barrier_batch(const VkCommandBuffer command_buffer, const VkDependencyFlags dependency_flags, const PFN_vkCmdPipelineBarrier cmd_pipeline_barrier)
        : m_command_buffer      {command_buffer}
        , m_dependency_flags    {dependency_flags}
        , m_cmd_pipeline_barrier{cmd_pipeline_barrier}
    {
    }

    void begin(const Stage_pair& stages)
    {
        m_stages = stages;
    }

    void add(const VkMemoryBarrier2& barrier)
    {
        ERHE_VERIFY(barrier.pNext == nullptr);
        flush_if_full(m_memory_barrier_count);
        m_memory_barriers[m_memory_barrier_count++] = VkMemoryBarrier{
            .sType         = VK_STRUCTURE_TYPE_MEMORY_BARRIER,
            .pNext         = nullptr,
            .srcAccessMask = require_access(barrier.srcAccessMask),
            .dstAccessMask = require_access(barrier.dstAccessMask)
        };
    }

    void add(const VkBufferMemoryBarrier2& barrier)
    {
        ERHE_VERIFY(barrier.pNext == nullptr);
        flush_if_full(m_buffer_barrier_count);
        m_buffer_barriers[m_buffer_barrier_count++] = VkBufferMemoryBarrier{
            .sType               = VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER,
            .pNext               = nullptr,
            .srcAccessMask       = require_access(barrier.srcAccessMask),
            .dstAccessMask       = require_access(barrier.dstAccessMask),
            .srcQueueFamilyIndex = barrier.srcQueueFamilyIndex,
            .dstQueueFamilyIndex = barrier.dstQueueFamilyIndex,
            .buffer              = barrier.buffer,
            .offset              = barrier.offset,
            .size                = barrier.size
        };
    }

    void add(const VkImageMemoryBarrier2& barrier)
    {
        ERHE_VERIFY(barrier.pNext == nullptr);
        flush_if_full(m_image_barrier_count);
        m_image_barriers[m_image_barrier_count++] = VkImageMemoryBarrier{
            .sType               = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER,
            .pNext               = nullptr,
            .srcAccessMask       = require_access(barrier.srcAccessMask),
            .dstAccessMask       = require_access(barrier.dstAccessMask),
            .oldLayout           = require_layout(barrier.oldLayout),
            .newLayout           = require_layout(barrier.newLayout),
            .srcQueueFamilyIndex = barrier.srcQueueFamilyIndex,
            .dstQueueFamilyIndex = barrier.dstQueueFamilyIndex,
            .image               = barrier.image,
            .subresourceRange    = barrier.subresourceRange
        };
    }

    void flush()
    {
        if ((m_memory_barrier_count + m_buffer_barrier_count + m_image_barrier_count) == 0) {
            return;
        }
        m_cmd_pipeline_barrier(
            m_command_buffer,
            m_stages.source,
            m_stages.destination,
            m_dependency_flags,
            m_memory_barrier_count, m_memory_barriers.data(),
            m_buffer_barrier_count, m_buffer_barriers.data(),
            m_image_barrier_count,  m_image_barriers.data()
        );
        m_memory_barrier_count = 0;
        m_buffer_barrier_count = 0;
        m_image_barrier_count  = 0;
    }

private:
    void flush_if_full(const uint32_t count)
    {
        if (count == lowered_barrier_batch_capacity) {
            flush();
        }
    }

    VkCommandBuffer          m_command_buffer;
    VkDependencyFlags        m_dependency_flags;
    PFN_vkCmdPipelineBarrier m_cmd_pipeline_barrier;
    Stage_pair               m_stages{};

    uint32_t m_memory_barrier_count{0};
    uint32_t m_buffer_barrier_count{0};
    uint32_t m_image_barrier_count {0};

    std::array<VkMemoryBarrier,       lowered_barrier_batch_capacity> m_memory_barriers;
    std::array<VkBufferMemoryBarrier, lowered_barrier_batch_capacity> m_buffer_barriers;
    std::array<VkImageMemoryBarrier,  lowered_barrier_batch_capacity> m_image_barriers;
};

template <Geometry_shader_stage geometry_shader_stage>
void VKAPI_CALL lowered_cmd_pipeline_barrier2(const VkCommandBuffer command_buffer, const VkDependencyInfo* const dependency_info)
{
    lower_pipeline_barrier(command_buffer, *dependency_info, geometry_shader_stage, vkCmdPipelineBarrier);
}

template <Geometry_shader_stage geometry_shader_stage>
auto VKAPI_CALL lowered_queue_submit2(const VkQueue queue, const uint32_t submit_count, const VkSubmitInfo2* const submit_infos, const VkFence fence) -> VkResult
{
    ERHE_VERIFY(submit_count == 1);
    return lower_queue_submit(queue, submit_infos[0], fence, geometry_shader_stage, vkQueueSubmit);
}

} // anonymous namespace

auto lower_pipeline_stages(
    const VkPipelineStageFlags2 stages,
    const Barrier_side          side,
    const Geometry_shader_stage geometry_shader_stage
) -> std::optional<VkPipelineStageFlags>
{
    if (stages == VK_PIPELINE_STAGE_2_NONE) {
        return (side == Barrier_side::source) ? VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT : VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT;
    }

    constexpr VkPipelineStageFlags2 known_stages =
        c_common_stages | c_transfer_stages | c_vertex_input_stages | VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT;
    if ((stages & ~known_stages) != 0) {
        return {};
    }

    VkPipelineStageFlags lowered = static_cast<VkPipelineStageFlags>(stages & c_common_stages);
    if ((stages & c_transfer_stages) != 0) {
        lowered |= VK_PIPELINE_STAGE_TRANSFER_BIT;
    }
    if ((stages & c_vertex_input_stages) != 0) {
        lowered |= VK_PIPELINE_STAGE_VERTEX_INPUT_BIT;
    }
    if ((stages & VK_PIPELINE_STAGE_2_PRE_RASTERIZATION_SHADERS_BIT) != 0) {
        // A stage of a feature that is off is invalid; the device never enables tessellation and mesh shaders.
        lowered |= VK_PIPELINE_STAGE_VERTEX_SHADER_BIT;
        if (geometry_shader_stage == Geometry_shader_stage::enabled) {
            lowered |= VK_PIPELINE_STAGE_GEOMETRY_SHADER_BIT;
        }
    }
    return lowered;
}

auto lower_access(const VkAccessFlags2 access) -> std::optional<VkAccessFlags>
{
    constexpr VkAccessFlags2 known_access = c_common_access | c_shader_read_access | VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT;
    if ((access & ~known_access) != 0) {
        return {};
    }

    VkAccessFlags lowered = static_cast<VkAccessFlags>(access & c_common_access);
    if ((access & c_shader_read_access) != 0) {
        lowered |= VK_ACCESS_SHADER_READ_BIT;
    }
    if ((access & VK_ACCESS_2_SHADER_STORAGE_WRITE_BIT) != 0) {
        lowered |= VK_ACCESS_SHADER_WRITE_BIT;
    }
    return lowered;
}

void lower_pipeline_barrier(
    const VkCommandBuffer          command_buffer,
    const VkDependencyInfo&        dependency_info,
    const Geometry_shader_stage    geometry_shader_stage,
    const PFN_vkCmdPipelineBarrier cmd_pipeline_barrier
)
{
    ERHE_VERIFY(dependency_info.pNext == nullptr);

    const Barrier_list list{
        .dependency_info       = dependency_info,
        .geometry_shader_stage = geometry_shader_stage
    };
    const auto is_first_of_its_pair = [&list](const uint32_t index, const Stage_pair& stages) -> bool {
        for (uint32_t i = 0; i < index; ++i) {
            if (list.get_stage_pair(i) == stages) {
                return false;
            }
        }
        return true;
    };

    Barrier_batch  batch{command_buffer, dependency_info.dependencyFlags, cmd_pipeline_barrier};
    const uint32_t buffer_begin = dependency_info.memoryBarrierCount;
    const uint32_t image_begin  = buffer_begin + dependency_info.bufferMemoryBarrierCount;
    for (uint32_t first = 0, end = list.get_count(); first < end; ++first) {
        const Stage_pair stages = list.get_stage_pair(first);
        if (!is_first_of_its_pair(first, stages)) {
            continue;
        }
        batch.begin(stages);
        for (uint32_t i = first; i < end; ++i) {
            if (list.get_stage_pair(i) != stages) {
                continue;
            }
            if (i < buffer_begin) {
                batch.add(dependency_info.pMemoryBarriers[i]);
            } else if (i < image_begin) {
                batch.add(dependency_info.pBufferMemoryBarriers[i - buffer_begin]);
            } else {
                batch.add(dependency_info.pImageMemoryBarriers[i - image_begin]);
            }
        }
        batch.flush();
    }
}

auto lower_queue_submit(
    const VkQueue               queue,
    const VkSubmitInfo2&        submit_info,
    const VkFence               fence,
    const Geometry_shader_stage geometry_shader_stage,
    const PFN_vkQueueSubmit     queue_submit
) -> VkResult
{
    ERHE_VERIFY(submit_info.pNext == nullptr);
    ERHE_VERIFY(submit_info.flags == 0);
    ERHE_VERIFY(submit_info.commandBufferInfoCount   <= lowered_submit_command_buffer_limit);
    ERHE_VERIFY(submit_info.waitSemaphoreInfoCount   <= lowered_submit_semaphore_limit);
    ERHE_VERIFY(submit_info.signalSemaphoreInfoCount <= lowered_submit_semaphore_limit);

    std::array<VkCommandBuffer, lowered_submit_command_buffer_limit> command_buffers;
    for (uint32_t i = 0; i < submit_info.commandBufferInfoCount; ++i) {
        const VkCommandBufferSubmitInfo& info = submit_info.pCommandBufferInfos[i];
        ERHE_VERIFY((info.pNext == nullptr) && (info.deviceMask == 0));
        command_buffers[i] = info.commandBuffer;
    }

    std::array<VkSemaphore,          lowered_submit_semaphore_limit> wait_semaphores;
    std::array<VkPipelineStageFlags, lowered_submit_semaphore_limit> wait_stages;
    std::array<uint64_t,             lowered_submit_semaphore_limit> wait_values;
    for (uint32_t i = 0; i < submit_info.waitSemaphoreInfoCount; ++i) {
        const VkSemaphoreSubmitInfo& info = submit_info.pWaitSemaphoreInfos[i];
        ERHE_VERIFY((info.pNext == nullptr) && (info.deviceIndex == 0));
        wait_semaphores[i] = info.semaphore;
        wait_stages    [i] = require_stages(info.stageMask, Barrier_side::destination, geometry_shader_stage);
        wait_values    [i] = info.value;
    }

    // vkQueueSubmit signals after every stage, which includes the stages of each signal here.
    std::array<VkSemaphore, lowered_submit_semaphore_limit> signal_semaphores;
    std::array<uint64_t,    lowered_submit_semaphore_limit> signal_values;
    for (uint32_t i = 0; i < submit_info.signalSemaphoreInfoCount; ++i) {
        const VkSemaphoreSubmitInfo& info = submit_info.pSignalSemaphoreInfos[i];
        ERHE_VERIFY((info.pNext == nullptr) && (info.deviceIndex == 0));
        signal_semaphores[i] = info.semaphore;
        signal_values    [i] = info.value;
    }

    // The value of a binary semaphore is ignored, so the struct is right for every mix.
    const VkTimelineSemaphoreSubmitInfo timeline_info{
        .sType                     = VK_STRUCTURE_TYPE_TIMELINE_SEMAPHORE_SUBMIT_INFO,
        .pNext                     = nullptr,
        .waitSemaphoreValueCount   = submit_info.waitSemaphoreInfoCount,
        .pWaitSemaphoreValues      = wait_values.data(),
        .signalSemaphoreValueCount = submit_info.signalSemaphoreInfoCount,
        .pSignalSemaphoreValues    = signal_values.data()
    };
    const VkSubmitInfo lowered{
        .sType                = VK_STRUCTURE_TYPE_SUBMIT_INFO,
        .pNext                = &timeline_info,
        .waitSemaphoreCount   = submit_info.waitSemaphoreInfoCount,
        .pWaitSemaphores      = wait_semaphores.data(),
        .pWaitDstStageMask    = wait_stages.data(),
        .commandBufferCount   = submit_info.commandBufferInfoCount,
        .pCommandBuffers      = command_buffers.data(),
        .signalSemaphoreCount = submit_info.signalSemaphoreInfoCount,
        .pSignalSemaphores    = signal_semaphores.data()
    };
    return queue_submit(queue, 1, &lowered, fence);
}

void use_lowered_synchronization2(const Geometry_shader_stage geometry_shader_stage)
{
    const bool has_geometry_shader_stage = (geometry_shader_stage == Geometry_shader_stage::enabled);
    vkCmdPipelineBarrier2 = has_geometry_shader_stage
        ? lowered_cmd_pipeline_barrier2<Geometry_shader_stage::enabled>
        : lowered_cmd_pipeline_barrier2<Geometry_shader_stage::disabled>;
    vkQueueSubmit2 = has_geometry_shader_stage
        ? lowered_queue_submit2<Geometry_shader_stage::enabled>
        : lowered_queue_submit2<Geometry_shader_stage::disabled>;

    // Not lowered: null also where the driver has them, as on a device without the feature.
    vkCmdWriteTimestamp2 = nullptr;
    vkCmdSetEvent2       = nullptr;
    vkCmdResetEvent2     = nullptr;
    vkCmdWaitEvents2     = nullptr;
}

} // namespace erhe::graphics

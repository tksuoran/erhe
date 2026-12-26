#include "erhe_graphics/vulkan/vulkan_descriptor_set_allocator.hpp"
#include "erhe_graphics/vulkan/vulkan_helpers.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>

namespace erhe::graphics {

namespace {

constexpr std::array<VkDescriptorType, set_0_descriptor_type_count> c_descriptor_types{
    VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER,
    VK_DESCRIPTOR_TYPE_STORAGE_BUFFER,
    VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER,
    VK_DESCRIPTOR_TYPE_STORAGE_IMAGE,
    VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR
};

// About two of the common types for each set of a pool; a pool that runs out of one type ends early.
constexpr Set_0_descriptor_counts c_pool_counts{512, 512, 512, 64, 16};

} // anonymous namespace

auto get_set_0_descriptor_type(const std::size_t index) -> VkDescriptorType
{
    return c_descriptor_types.at(index);
}

auto get_set_0_descriptor_type_index(const VkDescriptorType type) -> std::size_t
{
    const std::size_t index = static_cast<std::size_t>(std::find(c_descriptor_types.begin(), c_descriptor_types.end(), type) - c_descriptor_types.begin());
    ERHE_VERIFY(index < c_descriptor_types.size());
    return index;
}

auto choose_descriptor_pool_counts(const Set_0_descriptor_counts& layout_counts) -> Set_0_descriptor_counts
{
    Set_0_descriptor_counts counts{};
    for (std::size_t i = 0; i < counts.size(); ++i) {
        counts[i] = std::max(c_pool_counts[i], layout_counts[i]);
    }
    return counts;
}

Descriptor_pool_budget::Descriptor_pool_budget(const Set_0_descriptor_counts& pool_counts)
    : m_pool_counts{pool_counts}
    , m_left       {pool_counts}
{
}

auto Descriptor_pool_budget::take(const Set_0_descriptor_counts& layout_counts) -> bool
{
    if (m_sets_left == 0) {
        return false;
    }
    for (std::size_t i = 0; i < m_left.size(); ++i) {
        if (m_left[i] < layout_counts[i]) {
            return false;
        }
    }
    for (std::size_t i = 0; i < m_left.size(); ++i) {
        m_left[i] -= layout_counts[i];
    }
    --m_sets_left;
    return true;
}

void Descriptor_pool_budget::reset()
{
    m_left      = m_pool_counts;
    m_sets_left = descriptor_pool_set_count;
}

Vulkan_descriptor_set_allocator::Vulkan_descriptor_set_allocator(
    const VkDevice                           vulkan_device,
    const std::size_t                        frame_slot_count,
    const Acceleration_structure_descriptors acceleration_structures
)
    : m_vulkan_device          {vulkan_device}
    , m_acceleration_structures{acceleration_structures}
    , m_frames                 (frame_slot_count)
{
}

Vulkan_descriptor_set_allocator::~Vulkan_descriptor_set_allocator() noexcept
{
    for (const Frame_pools& frame : m_frames) {
        for (const Pool& pool : frame.pools) {
            vkDestroyDescriptorPool(m_vulkan_device, pool.vulkan_pool, nullptr);
        }
    }
}

auto Vulkan_descriptor_set_allocator::create_pool(const Set_0_descriptor_counts& pool_counts) const -> VkDescriptorPool
{
    std::array<VkDescriptorPoolSize, set_0_descriptor_type_count> pool_sizes{};
    uint32_t                                                      pool_size_count = 0;
    for (std::size_t i = 0; i < pool_counts.size(); ++i) {
        const VkDescriptorType type = c_descriptor_types[i];
        if ((type == VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR) && (m_acceleration_structures == Acceleration_structure_descriptors::not_supported)) {
            continue;
        }
        pool_sizes[pool_size_count++] = VkDescriptorPoolSize{ .type = type, .descriptorCount = pool_counts[i] };
    }
    const VkDescriptorPoolCreateInfo create_info{
        .sType         = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO,
        .pNext         = nullptr,
        .flags         = 0,
        .maxSets       = descriptor_pool_set_count,
        .poolSizeCount = pool_size_count,
        .pPoolSizes    = pool_sizes.data()
    };
    VkDescriptorPool pool   = VK_NULL_HANDLE;
    const VkResult   result = vkCreateDescriptorPool(m_vulkan_device, &create_info, nullptr, &pool);
    if (result != VK_SUCCESS) {
        log_context->error("vkCreateDescriptorPool() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        return VK_NULL_HANDLE;
    }
    return pool;
}

auto Vulkan_descriptor_set_allocator::allocate(
    const std::size_t              frame_slot,
    const VkDescriptorSetLayout    layout,
    const Set_0_descriptor_counts& layout_counts
) -> VkDescriptorSet
{
    const std::lock_guard<std::mutex> lock{m_mutex};

    Frame_pools& frame = m_frames.at(frame_slot);
    while ((frame.current < frame.pools.size()) && !frame.pools[frame.current].budget.take(layout_counts)) {
        ++frame.current;
    }
    if (frame.current == frame.pools.size()) {
        const Set_0_descriptor_counts pool_counts = choose_descriptor_pool_counts(layout_counts);
        const VkDescriptorPool        vulkan_pool = create_pool(pool_counts);
        if (vulkan_pool == VK_NULL_HANDLE) {
            return VK_NULL_HANDLE;
        }
        frame.pools.push_back(Pool{ .vulkan_pool = vulkan_pool, .budget = Descriptor_pool_budget{pool_counts} });
        log_context->info("Descriptor pool {} of frame slot {}: {} sets", frame.pools.size(), frame_slot, descriptor_pool_set_count);
        const bool fits = frame.pools.back().budget.take(layout_counts);
        ERHE_VERIFY(fits);
    }

    const VkDescriptorSetAllocateInfo allocate_info{
        .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .pNext              = nullptr,
        .descriptorPool     = frame.pools[frame.current].vulkan_pool,
        .descriptorSetCount = 1,
        .pSetLayouts        = &layout
    };
    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    const VkResult  result         = vkAllocateDescriptorSets(m_vulkan_device, &allocate_info, &descriptor_set);
    if (result != VK_SUCCESS) {
        log_context->error("vkAllocateDescriptorSets() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        return VK_NULL_HANDLE;
    }
    return descriptor_set;
}

void Vulkan_descriptor_set_allocator::reset(const std::size_t frame_slot)
{
    ERHE_PROFILE_FUNCTION();

    const std::lock_guard<std::mutex> lock{m_mutex};

    Frame_pools& frame = m_frames.at(frame_slot);
    for (std::size_t i = 0; (i <= frame.current) && (i < frame.pools.size()); ++i) {
        vkResetDescriptorPool(m_vulkan_device, frame.pools[i].vulkan_pool, 0);
        frame.pools[i].budget.reset();
    }
    frame.current = 0;
}

} // namespace erhe::graphics

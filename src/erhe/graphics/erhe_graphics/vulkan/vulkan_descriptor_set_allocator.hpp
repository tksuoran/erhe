#pragma once

#include "volk.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <mutex>
#include <vector>

namespace erhe::graphics {

constexpr std::size_t set_0_descriptor_type_count = 5;
constexpr uint32_t    descriptor_pool_set_count   = 256; // sets of one pool

// Descriptors of one set by type, in the order of get_set_0_descriptor_type()
using Set_0_descriptor_counts = std::array<uint32_t, set_0_descriptor_type_count>;

[[nodiscard]] auto get_set_0_descriptor_type      (std::size_t index) -> VkDescriptorType;
[[nodiscard]] auto get_set_0_descriptor_type_index(VkDescriptorType type) -> std::size_t;

// Descriptors of a new pool: enough for sets of the usual layouts and for at least one of this layout.
[[nodiscard]] auto choose_descriptor_pool_counts(const Set_0_descriptor_counts& layout_counts) -> Set_0_descriptor_counts;

// What a pool still has. The driver is never asked for more, so a full pool is no error of a Vulkan call.
class Descriptor_pool_budget final
{
public:
    explicit Descriptor_pool_budget(const Set_0_descriptor_counts& pool_counts);

    // Takes one set of a layout; false, and nothing is taken, when it does not fit
    [[nodiscard]] auto take(const Set_0_descriptor_counts& layout_counts) -> bool;

    void reset();

private:
    Set_0_descriptor_counts m_pool_counts;
    Set_0_descriptor_counts m_left;
    uint32_t                m_sets_left{descriptor_pool_set_count};
};

enum class Acceleration_structure_descriptors : unsigned int { not_supported = 0, supported };

// Descriptor sets that live as long as the command buffers of one frame slot, for a device without
// push descriptors (doc/erhe/vulkan_backend.md "Without push descriptors"). Any thread may allocate.
class Vulkan_descriptor_set_allocator final
{
public:
    Vulkan_descriptor_set_allocator(VkDevice vulkan_device, std::size_t frame_slot_count, Acceleration_structure_descriptors acceleration_structures);
    ~Vulkan_descriptor_set_allocator() noexcept;
    Vulkan_descriptor_set_allocator(const Vulkan_descriptor_set_allocator&) = delete;
    void operator=                 (const Vulkan_descriptor_set_allocator&) = delete;
    Vulkan_descriptor_set_allocator(Vulkan_descriptor_set_allocator&&)      = delete;
    void operator=                 (Vulkan_descriptor_set_allocator&&)      = delete;

    // VK_NULL_HANDLE when the driver is out of memory, which is logged
    [[nodiscard]] auto allocate(std::size_t frame_slot, VkDescriptorSetLayout layout, const Set_0_descriptor_counts& layout_counts) -> VkDescriptorSet;

    // The GPU is done with the slot's frame
    void reset(std::size_t frame_slot);

private:
    class Pool
    {
    public:
        VkDescriptorPool       vulkan_pool{VK_NULL_HANDLE};
        Descriptor_pool_budget budget;
    };
    class Frame_pools
    {
    public:
        std::vector<Pool> pools;
        std::size_t       current{0};
    };

    [[nodiscard]] auto create_pool(const Set_0_descriptor_counts& pool_counts) const -> VkDescriptorPool;

    VkDevice                           m_vulkan_device{VK_NULL_HANDLE};
    Acceleration_structure_descriptors m_acceleration_structures;
    std::mutex                         m_mutex;
    std::vector<Frame_pools>           m_frames;
};

} // namespace erhe::graphics

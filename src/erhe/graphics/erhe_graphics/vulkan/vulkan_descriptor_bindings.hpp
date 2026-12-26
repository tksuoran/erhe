#pragma once

#include "erhe_graphics/vulkan/vulkan_descriptor_usage.hpp"

#include "volk.h"

#include <array>
#include <cstdint>

namespace erhe::graphics {

class Bind_group_layout_impl;
class Command_buffer_impl;
class Device_impl;

// Descriptor set 0 of one bind point of a command buffer, for a device without push descriptors:
// collects what the encoders bind and makes a set when a draw or dispatch needs one
// (doc/erhe/vulkan_backend.md "Without push descriptors"). The thread that records the command buffer uses it.
class Vulkan_descriptor_bindings final
{
public:
    explicit Vulkan_descriptor_bindings(VkPipelineBindPoint bind_point);

    void set_layout       (const Bind_group_layout_impl* layout);
    void set_used_bindings(uint64_t used_bindings); // of the bound pipeline

    void set_buffer                (Device_impl& device_impl, uint32_t binding, VkDescriptorType type, const VkDescriptorBufferInfo& buffer_info);
    void set_image                 (Device_impl& device_impl, uint32_t binding, VkDescriptorType type, const VkDescriptorImageInfo& image_info);
    void set_acceleration_structure(Device_impl& device_impl, uint32_t binding, VkAccelerationStructureKHR acceleration_structure);

    // Binds the set that the pipeline needs. False, with an error, when a binding that it uses has no resource.
    [[nodiscard]] auto prepare(Device_impl& device_impl, Command_buffer_impl& command_buffer_impl) -> bool;

private:
    union Resource
    {
        VkDescriptorBufferInfo     buffer;
        VkDescriptorImageInfo      image;
        VkAccelerationStructureKHR acceleration_structure;
    };

    [[nodiscard]] auto begin_write          (Device_impl& device_impl, uint32_t binding, VkDescriptorType type) -> bool;
    [[nodiscard]] auto is_bound             (uint32_t binding) const -> bool;
    void               end_write            (uint32_t binding);
    void               report_missing       (Device_impl& device_impl, uint64_t missing_bindings) const;
    [[nodiscard]] auto make_descriptor_set  (Device_impl& device_impl, Command_buffer_impl& command_buffer_impl) const -> VkDescriptorSet;

    VkPipelineBindPoint                           m_bind_point;
    const Bind_group_layout_impl*                 m_layout            {nullptr};
    VkDescriptorSetLayout                         m_set_layout        {VK_NULL_HANDLE}; // of m_layout
    VkDescriptorSetLayout                         m_resource_layout   {VK_NULL_HANDLE}; // that m_resources were bound for
    uint64_t                                      m_used_bindings     {0};
    uint64_t                                      m_bound_bindings    {0};
    VkDescriptorSet                               m_descriptor_set    {VK_NULL_HANDLE}; // null: m_resources changed since the last set
    bool                                          m_is_set_bound      {false};
    std::array<Resource, max_set_0_binding_count> m_resources         {};
};

} // namespace erhe::graphics

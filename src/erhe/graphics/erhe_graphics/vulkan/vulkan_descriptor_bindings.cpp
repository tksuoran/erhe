#include "erhe_graphics/vulkan/vulkan_descriptor_bindings.hpp"
#include "erhe_graphics/vulkan/vulkan_bind_group_layout.hpp"
#include "erhe_graphics/vulkan/vulkan_command_buffer.hpp"
#include "erhe_graphics/vulkan/vulkan_descriptor_set_allocator.hpp"
#include "erhe_graphics/vulkan/vulkan_device.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/graphics_log.hpp"

#include <fmt/format.h>

#include <bit>
#include <string>

namespace erhe::graphics {

namespace {

void report_error(Device_impl& device_impl, const std::string& message)
{
    log_context->error("{}", message);
    device_impl.get_device().device_message(Message_severity::error, message);
}

[[nodiscard]] auto get_descriptor_type_name(const VkDescriptorType type) -> const char*
{
    switch (type) {
        case VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER:             return "uniform buffer";
        case VK_DESCRIPTOR_TYPE_STORAGE_BUFFER:             return "storage buffer";
        case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:     return "combined image sampler";
        case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE:              return "storage image";
        case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: return "acceleration structure";
        default:                                            return "?";
    }
}

} // anonymous namespace

Vulkan_descriptor_bindings::Vulkan_descriptor_bindings(const VkPipelineBindPoint bind_point)
    : m_bind_point{bind_point}
{
}

void Vulkan_descriptor_bindings::set_layout(const Bind_group_layout_impl* const layout)
{
    const VkDescriptorSetLayout set_layout = (layout != nullptr) ? layout->get_descriptor_set_layout() : VK_NULL_HANDLE;
    if (set_layout != m_set_layout) {
        // Binding the texture heap with another set 0 layout disturbs set 0.
        m_is_set_bound = false;
    }
    m_layout     = layout;
    m_set_layout = set_layout;
}

void Vulkan_descriptor_bindings::set_used_bindings(const uint64_t used_bindings)
{
    m_used_bindings = used_bindings;
}

auto Vulkan_descriptor_bindings::is_bound(const uint32_t binding) const -> bool
{
    return (m_bound_bindings & get_binding_bit(binding)) != 0;
}

auto Vulkan_descriptor_bindings::begin_write(Device_impl& device_impl, const uint32_t binding, const VkDescriptorType type) -> bool
{
    if (m_layout == nullptr) {
        report_error(device_impl, fmt::format("A {} is bound to binding {} without a bind group layout", get_descriptor_type_name(type), binding));
        return false;
    }
    if (!m_layout->has_set_0_binding(binding, type)) {
        report_error(
            device_impl,
            fmt::format("Bind_group_layout '{}' has no {} at set 0 binding {}", m_layout->get_debug_label().string_view(), get_descriptor_type_name(type), binding)
        );
        return false;
    }
    if (m_resource_layout != m_set_layout) {
        m_resource_layout = m_set_layout;
        m_bound_bindings  = 0;
        m_descriptor_set  = VK_NULL_HANDLE;
    }
    return true;
}

void Vulkan_descriptor_bindings::end_write(const uint32_t binding)
{
    m_bound_bindings = m_bound_bindings | get_binding_bit(binding);
    m_descriptor_set = VK_NULL_HANDLE;
    m_is_set_bound   = false;
}

void Vulkan_descriptor_bindings::set_buffer(
    Device_impl&                  device_impl,
    const uint32_t                binding,
    const VkDescriptorType        type,
    const VkDescriptorBufferInfo& buffer_info
)
{
    if (!begin_write(device_impl, binding, type)) {
        return;
    }
    VkDescriptorBufferInfo& bound = m_resources[binding].buffer;
    if (is_bound(binding) && (bound.buffer == buffer_info.buffer) && (bound.offset == buffer_info.offset) && (bound.range == buffer_info.range)) {
        return;
    }
    bound = buffer_info;
    end_write(binding);
}

void Vulkan_descriptor_bindings::set_image(
    Device_impl&                 device_impl,
    const uint32_t               binding,
    const VkDescriptorType       type,
    const VkDescriptorImageInfo& image_info
)
{
    if (!begin_write(device_impl, binding, type)) {
        return;
    }
    VkDescriptorImageInfo& bound = m_resources[binding].image;
    if (is_bound(binding) && (bound.sampler == image_info.sampler) && (bound.imageView == image_info.imageView) && (bound.imageLayout == image_info.imageLayout)) {
        return;
    }
    bound = image_info;
    end_write(binding);
}

void Vulkan_descriptor_bindings::set_acceleration_structure(
    Device_impl&                     device_impl,
    const uint32_t                   binding,
    const VkAccelerationStructureKHR acceleration_structure
)
{
    if (!begin_write(device_impl, binding, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR)) {
        return;
    }
    VkAccelerationStructureKHR& bound = m_resources[binding].acceleration_structure;
    if (is_bound(binding) && (bound == acceleration_structure)) {
        return;
    }
    bound = acceleration_structure;
    end_write(binding);
}

void Vulkan_descriptor_bindings::report_missing(Device_impl& device_impl, const uint64_t missing_bindings) const
{
    if (m_layout == nullptr) {
        report_error(device_impl, "A draw or dispatch is skipped: its pipeline uses descriptor set 0, and no bind group layout is set");
        return;
    }
    std::string list;
    for (uint64_t rest = missing_bindings; rest != 0; rest = rest & (rest - 1)) {
        const uint32_t binding = static_cast<uint32_t>(std::countr_zero(rest));
        list += fmt::format("{}{} ({})", list.empty() ? "" : ", ", binding, get_descriptor_type_name(m_layout->get_set_0_binding_type(binding)));
    }
    report_error(
        device_impl,
        fmt::format("A draw or dispatch is skipped: nothing is bound to set 0 binding {} of Bind_group_layout '{}'", list, m_layout->get_debug_label().string_view())
    );
}

auto Vulkan_descriptor_bindings::make_descriptor_set(Device_impl& device_impl, Command_buffer_impl& command_buffer_impl) const -> VkDescriptorSet
{
    const VkDescriptorSet descriptor_set = device_impl.allocate_descriptor_set(command_buffer_impl.get_frame_id(), *m_layout);
    if (descriptor_set == VK_NULL_HANDLE) {
        return VK_NULL_HANDLE;
    }
    ++command_buffer_impl.get_descriptor_counters().alloc_set_count;

    std::array<VkWriteDescriptorSet,                         max_set_0_binding_count> writes;
    std::array<VkWriteDescriptorSetAccelerationStructureKHR, max_set_0_binding_count> acceleration_structure_writes;
    uint32_t write_count = 0;
    for (uint64_t rest = m_bound_bindings; rest != 0; rest = rest & (rest - 1)) {
        const uint32_t         binding  = static_cast<uint32_t>(std::countr_zero(rest));
        const Resource&        resource = m_resources[binding];
        const VkDescriptorType type     = m_layout->get_set_0_binding_type(binding);
        VkWriteDescriptorSet&  write    = writes[write_count];
        write = VkWriteDescriptorSet{
            .sType            = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET,
            .pNext            = nullptr,
            .dstSet           = descriptor_set,
            .dstBinding       = binding,
            .dstArrayElement  = 0,
            .descriptorCount  = 1,
            .descriptorType   = type,
            .pImageInfo       = nullptr,
            .pBufferInfo      = nullptr,
            .pTexelBufferView = nullptr
        };
        switch (type) {
            case VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER:
            case VK_DESCRIPTOR_TYPE_STORAGE_IMAGE: {
                write.pImageInfo = &resource.image;
                break;
            }
            case VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR: {
                acceleration_structure_writes[write_count] = VkWriteDescriptorSetAccelerationStructureKHR{
                    .sType                      = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR,
                    .pNext                      = nullptr,
                    .accelerationStructureCount = 1,
                    .pAccelerationStructures    = &resource.acceleration_structure
                };
                write.pNext = &acceleration_structure_writes[write_count];
                break;
            }
            default: {
                write.pBufferInfo = &resource.buffer;
                break;
            }
        }
        ++write_count;
    }
    vkUpdateDescriptorSets(device_impl.get_vulkan_device(), write_count, writes.data(), 0, nullptr);
    return descriptor_set;
}

auto Vulkan_descriptor_bindings::prepare(Device_impl& device_impl, Command_buffer_impl& command_buffer_impl) -> bool
{
    if (m_used_bindings == 0) {
        return true;
    }
    const bool     is_for_layout    = (m_layout != nullptr) && (m_resource_layout == m_set_layout);
    const uint64_t missing_bindings = m_used_bindings & ~(is_for_layout ? m_bound_bindings : uint64_t{0});
    if (missing_bindings != 0) {
        report_missing(device_impl, missing_bindings);
        return false;
    }
    if (m_descriptor_set == VK_NULL_HANDLE) {
        m_descriptor_set = make_descriptor_set(device_impl, command_buffer_impl);
        if (m_descriptor_set == VK_NULL_HANDLE) {
            return false; // logged where it failed
        }
    }
    if (!m_is_set_bound) {
        vkCmdBindDescriptorSets(
            command_buffer_impl.get_vulkan_command_buffer(), m_bind_point, m_layout->get_pipeline_layout(), 0, 1, &m_descriptor_set, 0, nullptr
        );
        m_is_set_bound = true;
    }
    return true;
}

} // namespace erhe::graphics

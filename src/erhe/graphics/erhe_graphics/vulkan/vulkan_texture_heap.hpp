#pragma once

#include "erhe_graphics/texture_heap.hpp"

#include "volk.h"

#include <span>
#include <vector>

namespace erhe::graphics {

class Device_impl;

class Texture_heap_impl final
{
public:
    Texture_heap_impl(
        Device&                  device,
        const Texture&           fallback_texture,
        const Sampler&           fallback_sampler,
        const Bind_group_layout* bind_group_layout = nullptr,
        std::size_t              max_textures = 4096
    );
    ~Texture_heap_impl() noexcept;

    void reset_heap       (Command_buffer& command_buffer);
    auto allocate         (const Texture* texture, const Sampler* sample) -> uint64_t;
    auto get_shader_handle(const Texture* texture, const Sampler* sample) -> uint64_t;
    auto bind             (Render_command_encoder& encoder) -> std::size_t;
    auto bind             (Compute_command_encoder& encoder) -> std::size_t;
    void unbind           (Command_buffer& command_buffer);

protected:
    // pipeline_layout comes from the encoder, so the set is always bound
    // against the layout of the pipeline that will read it.
    auto bind_descriptor_set(Command_buffer& command_buffer, VkPipelineLayout pipeline_layout, VkPipelineBindPoint bind_point) -> std::size_t;

    // Per-pass descriptor set snapshot. Draws are only recorded into command
    // buffers and all command buffers of a frame execute after the frame's
    // single end-of-frame submit, so slot descriptors written by a later pass
    // must not overwrite descriptors a recorded-but-unretired pass references.
    // Each reset_heap() therefore acquires a descriptor set of its own:
    // recycled from a pass whose frame the GPU has retired
    // (Device_impl::is_frame_completed()), or newly allocated from the pools.
    class Set_entry
    {
    public:
        VkDescriptorSet set          {VK_NULL_HANDLE};
        uint64_t        frame        {0}; // frame index of the last acquisition or bind
        std::size_t     written_count{0}; // slots holding non-fallback descriptors
        bool            is_bound     {false}; // a command buffer has bound it since the last acquisition
    };

    static constexpr std::size_t s_invalid_set_index = ~static_cast<std::size_t>(0);

    void acquire_descriptor_set(); // a sampler array gets the used slots again
    void select_descriptor_set ();
    auto allocate_new_set      () -> VkDescriptorSet;
    void write_fallback_slots  (VkDescriptorSet set, std::size_t slot_count);
    void write_slots           (VkDescriptorSet set, std::size_t first_slot, std::span<const VkDescriptorImageInfo> image_infos);
    [[nodiscard]] auto get_fallback_image_info() const -> VkDescriptorImageInfo;

    Device_impl&                       m_device_impl;
    const Bind_group_layout*           m_bind_group_layout{nullptr};
    const Texture&                     m_fallback_texture;
    const Sampler&                     m_fallback_sampler;
    std::vector<const Texture*>        m_textures;
    std::vector<const Sampler*>        m_samplers;
    std::size_t                        m_used_slot_count{0};
    std::vector<VkDescriptorPool>      m_descriptor_pools;
    uint32_t                           m_sets_in_last_pool{0}; // sets allocated from m_descriptor_pools.back()
    std::vector<Set_entry>             m_set_entries;
    std::size_t                        m_current_set_index{s_invalid_set_index};
    VkImageView                        m_fallback_view{VK_NULL_HANDLE};
    VkSampler                          m_fallback_vk_sampler{VK_NULL_HANDLE};
    std::vector<VkDescriptorImageInfo> m_scratch_image_infos; // batched fallback writes; capacity kept
    std::vector<VkDescriptorImageInfo> m_slot_image_infos;    // of the used slots; sampler array path only
    bool                               m_is_sampler_array{false}; // Texture_heap_path::vulkan_sampler_array
    bool                               m_is_full_logged  {false};
    // Capped by the constructor to Device_impl::get_texture_heap_size(), the
    // descriptor count of the set-1 layout this heap allocates from.
    std::size_t                        m_max_textures{0};
};

} // namespace erhe::graphics

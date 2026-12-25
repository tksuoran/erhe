#include "erhe_graphics/vulkan/vulkan_device.hpp"
#include "erhe_graphics/vulkan/vulkan_fragment_invocation_capture.hpp"
#if defined(__APPLE__)
#   include "erhe_graphics/clock_monitor_apple.hpp"
#endif
#include "erhe_graphics/vulkan_external_creators.hpp"
#include "erhe_graphics/vulkan/vulkan_buffer.hpp"
#include "erhe_graphics/vulkan/vulkan_command_buffer.hpp"
#include "erhe_graphics/vulkan/vulkan_device_sync_pool.hpp"
#include "erhe_graphics/vulkan/vulkan_emulated_swapchain.hpp"
#include "erhe_graphics/vulkan/vulkan_gpu_timer.hpp"
#include "erhe_graphics/vulkan/vulkan_helpers.hpp"
#include "erhe_graphics/vulkan/vulkan_render_pass.hpp"
#include "erhe_graphics/vulkan/vulkan_sampler.hpp"
#include "erhe_graphics/vulkan/vulkan_surface.hpp"
#include "erhe_graphics/vulkan/vulkan_swapchain.hpp"
#include "erhe_graphics/vulkan/vulkan_texture.hpp"
#include "erhe_graphics/command_buffer.hpp"
#include "erhe_graphics/swapchain.hpp"

#include "erhe_utility/bit_helpers.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_graphics/blit_command_encoder.hpp"
#include "erhe_graphics/buffer.hpp"
#include "erhe_graphics/vulkan/vulkan_compute_command_encoder.hpp"
#include "erhe_graphics/vulkan/vulkan_debug.hpp"
#include "erhe_graphics/vulkan/vulkan_render_command_encoder.hpp"
#include "erhe_graphics/draw_indirect.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/render_pass.hpp"
#include "erhe_graphics/ring_buffer.hpp"
#include "erhe_graphics/ring_buffer_client.hpp"
#include "erhe_graphics/ring_buffer_range.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/align.hpp"
#include "erhe_window/renderdoc_capture.hpp"
#include "erhe_window/window.hpp"

#if defined(_WIN32)
#   ifndef WIN32_LEAN_AND_MEAN
#       define WIN32_LEAN_AND_MEAN
#   endif
#   ifndef NOMINMAX
#       define NOMINMAX
#   endif
#   include <windows.h>
#endif

#include "volk.h"
#include "vk_mem_alloc.h"

#if !defined(WIN32)
#   include <csignal>
#endif

#include "erhe_graphics/renderdoc_app.h"

#include <algorithm>
#include <array>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <limits>
#include <sstream>
#include <vector>

// https://vulkan.lunarg.com/doc/sdk/1.4.328.1/windows/khronos_validation_layer.html

namespace erhe::graphics {

auto c_str(const Device_frame_state state) -> const char*
{
    switch (state) {
        case Device_frame_state::idle:               return "idle";
        case Device_frame_state::waited:             return "waited";
        case Device_frame_state::recording:          return "recording";
        case Device_frame_state::in_swapchain_frame: return "in_swapchain_frame";
    }
    return "?";
}

void Device_impl::set_state(const uint64_t frame_id, const Device_frame_state new_state, const char* const site)
{
    static_cast<void>(site);
    const std::size_t  slot_index = get_frame_slot_index(frame_id);
    Device_frame_slot& slot       = m_frame_slots[slot_index];
    ERHE_VULKAN_SYNC_TRACE(
        "[STATE] {} -> {} (at {}), frame_id={}, slot={}",
        c_str(slot.state), c_str(new_state), site,
        frame_id,
        slot_index
    );
    slot.state    = new_state;
    slot.frame_id = frame_id;
}

auto Device_impl::get_frame_slot_index(const uint64_t frame_id) const -> std::size_t
{
    return static_cast<std::size_t>(frame_id % s_number_of_frames_in_flight);
}

auto Device_impl::get_prepare_frame_id() const -> uint64_t
{
    // While no frame is open m_prepare_frame_id is the last ended frame and
    // m_render_frame_id the next one to be acquired; a started frame not yet
    // acquired is the main role's frame already.
    const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
    return std::max(std::max(m_prepare_frame_id, m_render_frame_id), m_started_frame_id);
}

auto Device_impl::get_device_frame_in_flight(size_t index) -> Device_frame_in_flight&
{
    ERHE_VERIFY(index < m_device_submit_history.size());
    return m_device_submit_history[index];
}

auto Device_impl::get_frame_time_recorder() -> erhe::frame_pacing::Frame_time_recorder&
{
    return m_device.get_frame_time_recorder();
}

auto Device_impl::wait_for_displayed_frame(const std::int64_t frame_id, const uint64_t timeout_ns) -> Present_wait_result
{
    if (m_surface == nullptr) {
        return Present_wait_result::unsupported;
    }
    Swapchain* const swapchain = m_surface->get_swapchain();
    if (swapchain == nullptr) {
        return Present_wait_result::unsupported; // headless: emulated swapchain, nothing is displayed
    }
    return swapchain->get_impl().wait_for_displayed_frame(frame_id, timeout_ns);
}

void Device_impl::set_present_target_time(const std::int64_t frame_id, const double target_time_seconds, const double hold_until_seconds)
{
    erhe::utility::Thread_roles::assert_render_thread();
    m_present_target_frame_id           = frame_id;
    m_present_target_time_seconds       = target_time_seconds;
    m_present_target_hold_until_seconds = hold_until_seconds;
}

auto Device_impl::get_present_target_time(const std::int64_t frame_id) const -> double
{
    return (frame_id == m_present_target_frame_id) ? m_present_target_time_seconds : 0.0;
}

auto Device_impl::get_frame_pacing_tier() const -> Frame_pacing_tier
{
    return m_frame_pacing_tier;
}

auto Device_impl::is_present_target_time_honored() const -> bool
{
    // Measured not honored on NVIDIA (doc/frame_pacing/capability_tiers.md
    // section 5): VK_EXT_present_timing tier W paces through the C15
    // holdback. VK_GOOGLE_display_timing on MoltenVK maps the target onto
    // presentDrawable:atTime:, which the Metal backend measured honored.
    return
        (m_frame_pacing_tier == Frame_pacing_tier::full) &&
        !m_capabilities.m_present_timing &&
        m_capabilities.m_display_timing;
}

auto Device_impl::get_context_window() const -> erhe::window::Context_window*
{
    return m_context_window;
}

void Device_impl::ensure_device_frame_slot(size_t index)
{
    // Extracted from Swapchain_impl::setup_frame's device-scope block:
    // wait on the prior-cycle fence, recycle the fence and command pool,
    // then install a fresh fence and ensure the command buffer exists.
    // Same fence flow and same guard (submit_fence != NULL) as setup_frame;
    // no swapchain primitives touched. See plan: milestone 2.
    ERHE_VERIFY(index < m_device_submit_history.size());
    Device_frame_in_flight& df = m_device_submit_history[index];
    if (df.submit_fence != VK_NULL_HANDLE) {
        const double fence_wait_begin = erhe::frame_pacing::Frame_time_recorder::now();
        const VkResult result = vkWaitForFences(m_vulkan_device, 1, &df.submit_fence, true, UINT64_MAX);
        if (result != VK_SUCCESS) {
            log_context->critical("vkWaitForFences() failed with {} {}", static_cast<int32_t>(result), c_str(result));
            report_device_fault("wait_for_frame vkWaitForFences");
            abort();
        }
        m_device.get_frame_time_recorder().add(
            static_cast<std::int64_t>(get_frame_index()),
            &erhe::frame_pacing::Frame_time_record::fence_wait_duration,
            erhe::frame_pacing::Frame_time_recorder::now() - fence_wait_begin
        );
        m_sync_pool->recycle_fence(df.submit_fence);
        reset_device_frame_command_pool(index);
        // The submit fence has signaled, so all command buffers
        // allocated last cycle from this slot's per-thread pools have
        // completed on the GPU. Drop the wrapper objects (which release
        // the VkCommandBuffer handles back to the pool) and reset every
        // pool wholesale; the TRANSIENT pool flag makes
        // vkResetCommandPool the cheap path here.
        auto& thread_pools = m_command_pools[index];
        for (Per_thread_command_pool& thread_pool : thread_pools) {
            thread_pool.allocated_command_buffers.clear();
            if (thread_pool.command_pool != VK_NULL_HANDLE) {
                const VkResult reset_result = vkResetCommandPool(m_vulkan_device, thread_pool.command_pool, 0);
                if (reset_result != VK_SUCCESS) {
                    log_context->critical(
                        "vkResetCommandPool() failed with {} {}",
                        static_cast<int32_t>(reset_result), c_str(reset_result)
                    );
                    abort();
                }
            }
            // All handles are back in the initial state; hand them out
            // again from the start of vk_command_buffers.
            thread_pool.next_handle_index = 0;
        }
        reset_frame_end_command_pool(index);
        df.submit_fence = VK_NULL_HANDLE;
    }
    df.submit_fence = m_sync_pool->get_fence();
    ensure_device_frame_command_buffer(index);
}

void Device_impl::ensure_device_frame_command_buffer(size_t index)
{
    ERHE_VERIFY(index < m_device_submit_history.size());
    Device_frame_in_flight& device_frame = m_device_submit_history[index];
    if (device_frame.command_pool != VK_NULL_HANDLE) {
        return;
    }

    const VkCommandPoolCreateInfo command_pool_create_info{
        .sType            = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO,
        .pNext            = nullptr,
        .flags            = VK_COMMAND_POOL_CREATE_TRANSIENT_BIT,
        .queueFamilyIndex = m_present_queue_family_index
    };
    VkResult result = vkCreateCommandPool(m_vulkan_device, &command_pool_create_info, nullptr, &device_frame.command_pool);
    if (result != VK_SUCCESS) {
        log_context->critical("vkCreateCommandPool() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        abort();
    }

    const VkCommandBufferAllocateInfo command_buffer_allocate_info{
        .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
        .pNext              = nullptr,
        .commandPool        = device_frame.command_pool,
        .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
        .commandBufferCount = 1
    };
    result = vkAllocateCommandBuffers(m_vulkan_device, &command_buffer_allocate_info, &device_frame.command_buffer);
    if (result != VK_SUCCESS) {
        log_context->critical("vkAllocateCommandBuffer() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        abort();
    }

    set_debug_label(
        VK_OBJECT_TYPE_COMMAND_BUFFER,
        reinterpret_cast<uint64_t>(device_frame.command_buffer),
        fmt::format("Device frame in flight command buffer {}", index).c_str()
    );
}

void Device_impl::reset_device_frame_command_pool(size_t index)
{
    ERHE_VERIFY(index < m_device_submit_history.size());
    Device_frame_in_flight& device_frame = m_device_submit_history[index];
    if (device_frame.command_pool != VK_NULL_HANDLE) {
        vkResetCommandPool(m_vulkan_device, device_frame.command_pool, 0);
    }
}

Device_impl::~Device_impl() noexcept
{
    // The display changed callback (vulkan_device_init.cpp) reaches this
    // device's display refresh resolver.
    if (m_context_window != nullptr) {
        m_context_window->register_display_changed_callback({});
    }
    static_cast<void>(device_wait_idle());

#if defined(__APPLE__)
    if (m_clock_monitor != nullptr) {
        m_clock_monitor->detach();
    }
#endif

#if defined(ERHE_PROFILE_LIBRARY_TRACY) && defined(TRACY_ENABLE)
    if (m_tracy_vk_ctx != nullptr) {
        TracyVkDestroy(m_tracy_vk_ctx);
        m_tracy_vk_ctx = nullptr;
    }
#endif

    m_fragment_invocation_capture.reset();
    if (m_gpu_timer_query_pool != VK_NULL_HANDLE) {
        vkDestroyQueryPool(m_vulkan_device, m_gpu_timer_query_pool, nullptr);
        m_gpu_timer_query_pool = VK_NULL_HANDLE;
    }
    for (VkQueryPool& pool : m_frame_bracket_query_pools) {
        if (pool != VK_NULL_HANDLE) {
            vkDestroyQueryPool(m_vulkan_device, pool, nullptr);
            pool = VK_NULL_HANDLE;
        }
    }
    m_frame_bracket_enabled = false;

    for (auto& [hash, entry] : m_pipeline_map) {
        if (entry.pipeline != VK_NULL_HANDLE) {
            vkDestroyPipeline(m_vulkan_device, entry.pipeline, nullptr);
        }
    }
    m_pipeline_map.clear();
    for (auto& [hash, render_pass] : m_compatible_render_pass_map) {
        if (render_pass != VK_NULL_HANDLE) {
            vkDestroyRenderPass(m_vulkan_device, render_pass, nullptr);
        }
    }
    m_compatible_render_pass_map.clear();
    for (VkDescriptorPool& pool : m_per_frame_descriptor_pools) {
        if (pool != VK_NULL_HANDLE) {
            vkDestroyDescriptorPool(m_vulkan_device, pool, nullptr);
            pool = VK_NULL_HANDLE;
        }
    }
    if (m_texture_set_layout != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(m_vulkan_device, m_texture_set_layout, nullptr);
    }
    if (m_descriptor_set_layout != VK_NULL_HANDLE) {
        vkDestroyDescriptorSetLayout(m_vulkan_device, m_descriptor_set_layout, nullptr);
    }
    if (m_pipeline_cache != VK_NULL_HANDLE) {
        m_pipeline_cache_writer.reset(); // writes what is pending
        vkDestroyPipelineCache(m_vulkan_device, m_pipeline_cache, nullptr);
    }
    // NOTE: This adds completion handlers for destroying related vulkan objects
    m_surface.reset();

    // Drop the per-thread Command_buffer wrappers before m_sync_pool is
    // released: each Command_buffer_impl destructor recycles its
    // implicit fence + semaphore back into the pool. The VkCommandBuffer
    // handles they reference remain valid because the pools they were
    // allocated from are destroyed below.
    for (auto& thread_pools : m_command_pools) {
        for (Per_thread_command_pool& thread_pool : thread_pools) {
            thread_pool.allocated_command_buffers.clear();
        }
    }

    // Sync pool outlives Swapchain_impl: Swapchain's dtor pushes its final
    // acquire/present semaphores back into the pool, so the pool must be
    // destroyed after Swapchain. Still runs before vkDestroyDevice below.
    m_sync_pool.reset();

    // Destroy ring buffers before running completion handlers -- their destructors
    // add completion handlers for VMA deallocation
    m_ring_buffer_pool.clear();

    static_cast<void>(device_wait_idle());

    for (Device_frame_in_flight& device_frame : m_device_submit_history) {
        if (device_frame.command_pool != VK_NULL_HANDLE) {
            vkDestroyCommandPool(m_vulkan_device, device_frame.command_pool, nullptr);
            device_frame.command_pool   = VK_NULL_HANDLE;
            device_frame.command_buffer = VK_NULL_HANDLE;
        }
    }

    // Per-(frame_in_flight, thread_slot) pools. The cb wrappers were
    // dropped above (so their VkCommandBuffer handles are released back
    // to the pool); now destroy the pools themselves.
    for (auto& thread_pools : m_command_pools) {
        for (Per_thread_command_pool& thread_pool : thread_pools) {
            if (thread_pool.command_pool != VK_NULL_HANDLE) {
                vkDestroyCommandPool(m_vulkan_device, thread_pool.command_pool, nullptr);
                thread_pool.command_pool = VK_NULL_HANDLE;
            }
        }
    }
    // The frame-end cbs are freed with their pools.
    for (std::size_t frame_slot = 0; frame_slot < s_number_of_frames_in_flight; ++frame_slot) {
        if (m_frame_end_command_pools[frame_slot] != VK_NULL_HANDLE) {
            vkDestroyCommandPool(m_vulkan_device, m_frame_end_command_pools[frame_slot], nullptr);
            m_frame_end_command_pools[frame_slot]         = VK_NULL_HANDLE;
            m_frame_end_command_buffers[frame_slot]       = VK_NULL_HANDLE;
            m_frame_gap_begin_command_buffers[frame_slot] = VK_NULL_HANDLE;
            m_frame_gap_end_command_buffers[frame_slot]   = VK_NULL_HANDLE;
        }
    }

    drain_completion_handlers();

    if (m_vulkan_frame_end_semaphore != VK_NULL_HANDLE) {
        vkDestroySemaphore(m_vulkan_device, m_vulkan_frame_end_semaphore, nullptr);
    }

    // Dump live VMA allocations to help diagnose leaks
    {
        char* stats_string = nullptr;
        vmaBuildStatsString(m_vma_allocator, &stats_string, VK_TRUE);
        if (stats_string != nullptr) {
            log_context->info("VMA stats before destroy:\n{}", stats_string);
            vmaFreeStatsString(m_vma_allocator, stats_string);
        }
    }

    if (m_vma_device_address_allocator != VK_NULL_HANDLE) {
        char* stats_string = nullptr;
        vmaBuildStatsString(m_vma_device_address_allocator, &stats_string, VK_TRUE);
        if (stats_string != nullptr) {
            log_context->info("VMA device address allocator stats before destroy:\n{}", stats_string);
            vmaFreeStatsString(m_vma_device_address_allocator, stats_string);
        }
        vmaDestroyAllocator(m_vma_device_address_allocator);
        m_vma_device_address_allocator = VK_NULL_HANDLE;
    }

    vmaDestroyAllocator(m_vma_allocator);
    if (m_vulkan_device != VK_NULL_HANDLE) {
        vkDestroyDevice(m_vulkan_device, nullptr);
    }
    if (m_debug_utils_messenger != VK_NULL_HANDLE) {
        vkDestroyDebugUtilsMessengerEXT(m_vulkan_instance, m_debug_utils_messenger, nullptr);
    }
    vkDestroyInstance(m_vulkan_instance, nullptr);
    volkFinalize();
}

auto Device_impl::get_pipeline_cache() const -> VkPipelineCache
{
    return m_pipeline_cache;
}

void Device_impl::on_pipeline_created()
{
    if (m_pipeline_cache_writer) {
        m_pipeline_cache_writer->on_pipeline_created();
    }
}

void Device_impl::write_pipeline_cache() noexcept
{
    // A failed allocation or write skips the cache write instead of terminating the process.
    try {
        std::size_t data_size = 0;
        VkResult result = vkGetPipelineCacheData(m_vulkan_device, m_pipeline_cache, &data_size, nullptr);
        if ((result != VK_SUCCESS) || (data_size == 0) || (data_size == m_pipeline_cache_file_size)) {
            return; // the same size: every pipeline came from the cache
        }
        std::vector<uint8_t> data(data_size);
        result = vkGetPipelineCacheData(m_vulkan_device, m_pipeline_cache, &data_size, data.data());
        // VK_INCOMPLETE: it grew since the size query, and those pipelines ask for another write.
        if (result == VK_INCOMPLETE) {
            return;
        }
        if (result != VK_SUCCESS) {
            log_context->warn("vkGetPipelineCacheData() failed with {} {}", static_cast<int32_t>(result), c_str(result));
            return;
        }
        data.resize(data_size);
        if (write_pipeline_cache_file(m_pipeline_cache_path, data)) {
            m_pipeline_cache_file_size = data.size();
            log_context->info("Pipeline cache {}: wrote {} bytes", m_pipeline_cache_path.string(), data.size());
        }
    } catch (const std::exception& e) {
        log_context->warn("Pipeline cache {} not written: {}", m_pipeline_cache_path.string(), e.what());
    }
}

auto Device_impl::get_descriptor_set_layout() const -> VkDescriptorSetLayout
{
    return m_descriptor_set_layout;
}

auto Device_impl::has_push_descriptor() const -> bool
{
    return m_device_extensions.m_VK_KHR_push_descriptor;
}

auto Device_impl::get_texture_set_layout() const -> VkDescriptorSetLayout
{
    return m_texture_set_layout;
}

auto Device_impl::get_texture_heap_size() const -> uint32_t
{
    return m_texture_heap_size;
}

auto Device_impl::get_texture_heap_variable_count_minimum() const -> uint32_t
{
    return m_texture_heap_variable_count_minimum;
}

auto Device_impl::allocate_descriptor_set(const uint64_t frame_id) -> VkDescriptorSet
{
    const std::size_t      in_flight_slot = get_frame_slot_index(frame_id);
    const VkDescriptorPool pool           = m_per_frame_descriptor_pools[in_flight_slot];
    if (pool == VK_NULL_HANDLE) {
        return VK_NULL_HANDLE;
    }

    const VkDescriptorSetAllocateInfo allocate_info{
        .sType              = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO,
        .pNext              = nullptr,
        .descriptorPool     = pool,
        .descriptorSetCount = 1,
        .pSetLayouts        = &m_descriptor_set_layout
    };

    VkDescriptorSet descriptor_set = VK_NULL_HANDLE;
    VkResult        result         = VK_SUCCESS;
    {
        // The pool is externally synchronized; the main role's worker
        // threads share its frame's pool.
        const std::lock_guard<std::mutex> lock{m_descriptor_pool_mutex};
        result = vkAllocateDescriptorSets(m_vulkan_device, &allocate_info, &descriptor_set);
    }
    if (result != VK_SUCCESS) {
        log_context->warn("vkAllocateDescriptorSets() failed with {}", static_cast<int32_t>(result));
        return VK_NULL_HANDLE;
    }

    ERHE_VULKAN_DESC_TRACE("[ALLOC_SET] frame={}", frame_id);
    return descriptor_set;
}

void Device_impl::reset_descriptor_pool(const std::size_t in_flight_slot)
{
    ERHE_PROFILE_FUNCTION();

    const VkDescriptorPool pool = m_per_frame_descriptor_pools[in_flight_slot];
    if (pool == VK_NULL_HANDLE) {
        return;
    }
    {
        const std::lock_guard<std::mutex> lock{m_descriptor_pool_mutex};
        vkResetDescriptorPool(m_vulkan_device, pool, 0);
    }
    ERHE_VULKAN_DESC_TRACE("[POOL_RESET] slot={}", in_flight_slot);
}

auto Device_impl::get_cached_pipeline(const std::size_t hash) -> VkPipeline
{
    std::lock_guard<std::mutex> lock{m_pipeline_map_mutex};
    auto it = m_pipeline_map.find(hash);
    if (it != m_pipeline_map.end()) {
        return it->second.pipeline;
    }
    return VK_NULL_HANDLE;
}

void Device_impl::retire_pipelines_using(const uint64_t handle)
{
    if (handle == 0) {
        return;
    }
    std::vector<VkPipeline> to_destroy;
    {
        std::lock_guard<std::mutex> lock{m_pipeline_map_mutex};
        for (auto it = m_pipeline_map.begin(); it != m_pipeline_map.end();) {
            const Cached_pipeline& entry = it->second;
            const bool uses_handle = std::find(entry.handles.begin(), entry.handles.end(), handle) != entry.handles.end();
            if (uses_handle) {
                if (entry.pipeline != VK_NULL_HANDLE) {
                    to_destroy.push_back(entry.pipeline);
                }
                it = m_pipeline_map.erase(it);
            } else {
                ++it;
            }
        }
    }
    for (VkPipeline pipeline : to_destroy) {
        add_completion_handler([device = m_vulkan_device, pipeline](Device_impl&) {
            vkDestroyPipeline(device, pipeline, nullptr);
        });
    }
}

void Device_impl::clear_render_pipeline_cache()
{
    // Drop every cached pipeline and let the next bind rebuild. The shader
    // monitor calls this after a reload; the per-handle invalidation
    // (retire_pipelines_using) already covers the modules it replaced, this
    // is the wholesale form. Pipelines are queued for destruction through
    // the per-frame completion handler so any in-flight GPU work that still
    // references them stays valid.
    std::vector<VkPipeline> to_destroy;
    {
        std::lock_guard<std::mutex> lock{m_pipeline_map_mutex};
        to_destroy.reserve(m_pipeline_map.size());
        for (auto& [hash, entry] : m_pipeline_map) {
            if (entry.pipeline != VK_NULL_HANDLE) {
                to_destroy.push_back(entry.pipeline);
            }
        }
        m_pipeline_map.clear();
    }
    for (VkPipeline pipeline : to_destroy) {
        add_completion_handler([device = m_vulkan_device, pipeline](Device_impl&) {
            vkDestroyPipeline(device, pipeline, nullptr);
        });
    }
}

auto Device_impl::create_graphics_pipeline(const VkGraphicsPipelineCreateInfo& create_info, const std::size_t hash) -> VkPipeline
{
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkResult result = vkCreateGraphicsPipelines(m_vulkan_device, m_pipeline_cache, 1, &create_info, nullptr, &pipeline);
    if (result != VK_SUCCESS) {
        log_program->error("vkCreateGraphicsPipelines() failed with {}", static_cast<int32_t>(result));
        return VK_NULL_HANDLE;
    }
    on_pipeline_created();

    set_debug_label(VK_OBJECT_TYPE_PIPELINE, reinterpret_cast<uint64_t>(pipeline),
        fmt::format("Pipeline hash={:016x}", hash).c_str());

    Cached_pipeline entry{};
    entry.pipeline   = pipeline;
    entry.handles[0] = reinterpret_cast<uint64_t>(create_info.layout);
    for (uint32_t i = 0; (i < create_info.stageCount) && (i < 2u); ++i) {
        entry.handles[1 + i] = reinterpret_cast<uint64_t>(create_info.pStages[i].module);
    }
    entry.handles[3] = reinterpret_cast<uint64_t>(create_info.renderPass);

    {
        std::lock_guard<std::mutex> lock{m_pipeline_map_mutex};
        const auto [it, inserted] = m_pipeline_map.try_emplace(hash, entry);
        if (inserted) {
            return pipeline;
        }
        pipeline = it->second.pipeline;
    }
    // Another thread stored the same pipeline meanwhile; this one was never bound.
    vkDestroyPipeline(m_vulkan_device, entry.pipeline, nullptr);
    return pipeline;
}

auto Device_impl::get_or_create_graphics_pipeline(const VkGraphicsPipelineCreateInfo& create_info, const std::size_t hash) -> VkPipeline
{
    VkPipeline cached = get_cached_pipeline(hash);
    if (cached != VK_NULL_HANDLE) {
        return cached;
    }
    return create_graphics_pipeline(create_info, hash);
}

auto Device_impl::get_or_create_compatible_render_pass(
    const unsigned int                             color_attachment_count,
    const std::array<erhe::dataformat::Format, 4>& color_attachment_formats,
    const erhe::dataformat::Format                 depth_attachment_format,
    const erhe::dataformat::Format                 stencil_attachment_format,
    const unsigned int                             sample_count,
    const uint32_t                                 view_mask,
    const bool                                     fragment_density_map
) -> VkRenderPass
{
    // Compute hash from the format tuple (the dependencies are canonical,
    // see below)
    auto hash_combine = [](std::size_t& seed, std::size_t value) {
        seed ^= value + 0x9e3779b9 + (seed << 6) + (seed >> 2);
    };

    std::size_t hash = 0;
    hash_combine(hash, static_cast<std::size_t>(color_attachment_count));
    for (unsigned int i = 0; i < color_attachment_count; ++i) {
        hash_combine(hash, static_cast<std::size_t>(color_attachment_formats[i]));
    }
    hash_combine(hash, static_cast<std::size_t>(depth_attachment_format));
    hash_combine(hash, static_cast<std::size_t>(stencil_attachment_format));
    hash_combine(hash, static_cast<std::size_t>(sample_count));
    hash_combine(hash, static_cast<std::size_t>(view_mask));
    hash_combine(hash, static_cast<std::size_t>(fragment_density_map ? 1u : 0u));

    {
        std::lock_guard<std::mutex> lock{m_compatible_render_pass_mutex};
        auto it = m_compatible_render_pass_map.find(hash);
        if (it != m_compatible_render_pass_map.end()) {
            return it->second;
        }
    }

    // Create a new compatible render pass
    const VkSampleCountFlagBits vk_sample_count = get_vulkan_sample_count(sample_count);

    std::vector<VkAttachmentDescription2> attachments;
    std::vector<VkAttachmentReference2>   color_refs;

    // Color attachments
    for (unsigned int i = 0; i < color_attachment_count; ++i) {
        VkFormat vk_format = to_vulkan(color_attachment_formats[i]);
        attachments.push_back(VkAttachmentDescription2{
            .sType          = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2,
            .pNext          = nullptr,
            .flags          = 0,
            .format         = vk_format,
            .samples        = vk_sample_count,
            .loadOp         = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp        = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout  = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .finalLayout    = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL
        });
        color_refs.push_back(VkAttachmentReference2{
            .sType      = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2,
            .pNext      = nullptr,
            .attachment = static_cast<uint32_t>(attachments.size() - 1),
            .layout     = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL,
            .aspectMask = VK_IMAGE_ASPECT_COLOR_BIT
        });
    }

    // Depth/stencil attachment
    VkAttachmentReference2 depth_ref{
        .sType      = VK_STRUCTURE_TYPE_ATTACHMENT_REFERENCE_2,
        .pNext      = nullptr,
        .attachment = VK_ATTACHMENT_UNUSED,
        .layout     = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
        .aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT
    };
    const bool has_depth   = (depth_attachment_format   != erhe::dataformat::Format::format_undefined);
    const bool has_stencil = (stencil_attachment_format != erhe::dataformat::Format::format_undefined);
    if (has_depth || has_stencil) {
        VkFormat depth_vk_format = has_depth
            ? to_vulkan(depth_attachment_format)
            : to_vulkan(stencil_attachment_format);
        attachments.push_back(VkAttachmentDescription2{
            .sType          = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2,
            .pNext          = nullptr,
            .flags          = 0,
            .format         = depth_vk_format,
            .samples        = vk_sample_count,
            .loadOp         = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .storeOp        = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout  = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL,
            .finalLayout    = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL
        });
        depth_ref.attachment = static_cast<uint32_t>(attachments.size() - 1);
        depth_ref.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT |
            (has_stencil ? static_cast<VkImageAspectFlags>(VK_IMAGE_ASPECT_STENCIL_BIT) : VkImageAspectFlags{0});
    }

    // Fragment density map attachment for render-pass compatibility under
    // VK_EXT_fragment_density_map. The spec requires the pipeline's
    // compatibility render pass to either both have or both lack an FDM
    // attachment as the in-use render pass; when both have it, the FDM
    // attachment descriptions must match in format and sample count, and
    // both must chain VkRenderPassFragmentDensityMapCreateInfoEXT. Push a
    // matching FDM attachment that mirrors the in-use render pass at
    // vulkan_render_pass.cpp -- samples=1, loadOp LOAD, storeOp DONT_CARE,
    // initial=final=FRAGMENT_DENSITY_MAP_OPTIMAL_EXT, format R8G8_UNORM
    // (the OpenXR-required FDM format).
    VkAttachmentReference fdm_attachment_reference{
        .attachment = VK_ATTACHMENT_UNUSED,
        .layout     = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT
    };
    if (fragment_density_map) {
        attachments.push_back(VkAttachmentDescription2{
            .sType          = VK_STRUCTURE_TYPE_ATTACHMENT_DESCRIPTION_2,
            .pNext          = nullptr,
            .flags          = 0,
            .format         = VK_FORMAT_R8G8_UNORM,
            .samples        = VK_SAMPLE_COUNT_1_BIT,
            .loadOp         = VK_ATTACHMENT_LOAD_OP_LOAD,
            .storeOp        = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .stencilLoadOp  = VK_ATTACHMENT_LOAD_OP_DONT_CARE,
            .stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE,
            .initialLayout  = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT,
            .finalLayout    = VK_IMAGE_LAYOUT_FRAGMENT_DENSITY_MAP_OPTIMAL_EXT
        });
        fdm_attachment_reference.attachment = static_cast<uint32_t>(attachments.size() - 1);
    }

    // Vulkan render-pass compatibility requires the pipeline's compatibility
    // render pass to have the same subpass viewMask as the in-use render
    // pass. With viewMask hardcoded to 0, multiview render passes (viewMask
    // != 0) silently bind a single-view pipeline; the driver replicates only
    // the clear / load-op to every view layer but draws hit view 0 only.
    const VkSubpassDescription2 subpass{
        .sType                   = VK_STRUCTURE_TYPE_SUBPASS_DESCRIPTION_2,
        .pNext                   = nullptr,
        .flags                   = 0,
        .pipelineBindPoint       = VK_PIPELINE_BIND_POINT_GRAPHICS,
        .viewMask                = view_mask,
        .inputAttachmentCount    = 0,
        .pInputAttachments       = nullptr,
        .colorAttachmentCount    = static_cast<uint32_t>(color_refs.size()),
        .pColorAttachments       = color_refs.empty() ? nullptr : color_refs.data(),
        .pResolveAttachments     = nullptr,
        .pDepthStencilAttachment = (depth_ref.attachment != VK_ATTACHMENT_UNUSED) ? &depth_ref : nullptr,
        .preserveAttachmentCount = 0,
        .pPreserveAttachments    = nullptr
    };

    // The validation layer compares subpass dependency arrays as part of
    // render-pass compatibility, so the compatibility render pass uses the
    // exact same canonical dependencies that the in-use render passes
    // produce: only the structural (has_color / has_depth_stencil) bits
    // drive them.
    VkSubpassDependency2 canonical_dependencies[2];
    make_canonical_subpass_dependencies2(color_attachment_count > 0, has_depth || has_stencil, canonical_dependencies);

    // VK_EXT_fragment_density_map: chain the FDM-create-info into pNext when
    // the in-use render pass does the same. Mirrors vulkan_render_pass.cpp.
    const VkRenderPassFragmentDensityMapCreateInfoEXT fdm_create_info{
        .sType                        = VK_STRUCTURE_TYPE_RENDER_PASS_FRAGMENT_DENSITY_MAP_CREATE_INFO_EXT,
        .pNext                        = nullptr,
        .fragmentDensityMapAttachment = fdm_attachment_reference
    };

    const VkRenderPassCreateInfo2 render_pass_create_info{
        .sType                   = VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO_2,
        .pNext                   = fragment_density_map ? &fdm_create_info : nullptr,
        .flags                   = 0,
        .attachmentCount         = static_cast<uint32_t>(attachments.size()),
        .pAttachments            = attachments.empty() ? nullptr : attachments.data(),
        .subpassCount            = 1,
        .pSubpasses              = &subpass,
        .dependencyCount         = 2,
        .pDependencies           = canonical_dependencies,
        .correlatedViewMaskCount = 0,
        .pCorrelatedViewMasks    = nullptr
    };

    VkRenderPass render_pass = VK_NULL_HANDLE;
    VkResult result = vkCreateRenderPass2(m_vulkan_device, &render_pass_create_info, nullptr, &render_pass);
    if (result != VK_SUCCESS) {
        log_render_pass->error(
            "vkCreateRenderPass2() for pipeline compatibility failed with {} {}",
            static_cast<int32_t>(result), c_str(result)
        );
        return VK_NULL_HANDLE;
    }

    std::lock_guard<std::mutex> lock{m_compatible_render_pass_mutex};
    // Another thread may have stored one for this hash while this one was unlocked
    auto it = m_compatible_render_pass_map.find(hash);
    if (it != m_compatible_render_pass_map.end()) {
        // No pipeline references the duplicate yet, so it can be destroyed right away
        vkDestroyRenderPass(m_vulkan_device, render_pass, nullptr);
        return it->second;
    }
    m_compatible_render_pass_map.emplace(hash, render_pass);
    return render_pass;
}

auto Device_impl::is_ray_tracing_blocked_by_capture_layer(
    const VkPhysicalDevice vulkan_physical_device,
    const bool             renderdoc_capture_support
) -> bool
{
#if defined(ERHE_OS_WINDOWS)
    if (!renderdoc_capture_support) {
        return false;
    }
    VkPhysicalDeviceProperties device_properties{};
    vkGetPhysicalDeviceProperties(vulkan_physical_device, &device_properties);
    constexpr uint32_t vendor_id_amd{0x1002u};
    if (device_properties.vendorID != vendor_id_amd) {
        return false;
    }
    // Only report a block when the device would otherwise have offered ray
    // tracing, so Device_info::ray_query_disabled_by_capture_layer means
    // "you lost something" rather than "this GPU never had it".
    uint32_t device_extension_count{0};
    if (vkEnumerateDeviceExtensionProperties(vulkan_physical_device, nullptr, &device_extension_count, nullptr) != VK_SUCCESS) {
        return false;
    }
    std::vector<VkExtensionProperties> device_extensions(device_extension_count);
    if (vkEnumerateDeviceExtensionProperties(vulkan_physical_device, nullptr, &device_extension_count, device_extensions.data()) != VK_SUCCESS) {
        return false;
    }
    for (const VkExtensionProperties& extension : device_extensions) {
        if (strcmp(extension.extensionName, VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME) == 0) {
            return true;
        }
    }
    return false;
#else
    static_cast<void>(vulkan_physical_device);
    static_cast<void>(renderdoc_capture_support);
    return false;
#endif
}

auto Device_impl::choose_physical_device(
    Surface_impl*             surface_impl,
    std::vector<const char*>& device_extensions_c_str
) -> bool
{
    VkPhysicalDevice selected_device{VK_NULL_HANDLE};

    if ((m_external_creators != nullptr) && static_cast<bool>(m_external_creators->pick_physical_device)) {
        log_context->info("Picking Vulkan physical device via external (XR) hook");
        const VkResult xr_pick_result = m_external_creators->pick_physical_device(m_vulkan_instance, &selected_device);
        if ((xr_pick_result != VK_SUCCESS) || (selected_device == VK_NULL_HANDLE)) {
            log_context->critical("External physical device pick failed with {} {}", static_cast<int32_t>(xr_pick_result), c_str(xr_pick_result));
            return false;
        }
    } else {
        uint32_t physical_device_count{0};
        VkResult result{VK_SUCCESS};
        result = vkEnumeratePhysicalDevices(m_vulkan_instance, &physical_device_count, nullptr);
        if (result != VK_SUCCESS) {
            log_context->critical("vkEnumeratePhysicalDevices() failed with {} {}", static_cast<int32_t>(result), c_str(result));
            return false;
        }
        std::vector<VkPhysicalDevice> physical_devices(physical_device_count);
        if (physical_device_count == 0) {
            log_context->critical("vkEnumeratePhysicalDevices() returned 0 physical devices");
            return false;
        }
        result = vkEnumeratePhysicalDevices(m_vulkan_instance, &physical_device_count, physical_devices.data());
        if (result != VK_SUCCESS) {
            log_context->critical("vkEnumeratePhysicalDevices() failed with {} {}", static_cast<int32_t>(result), c_str(result));
            return false;
        }

        float best_score = std::numeric_limits<float>::lowest();
        for (uint32_t physical_device_index = 0; physical_device_index < physical_device_count; ++physical_device_index) {
            const VkPhysicalDevice physical_device = physical_devices[physical_device_index];

            // Score the device as it will actually be created: if the capture
            // layer forces ray tracing off for this device, its ray tracing
            // extensions must not contribute to its score.
            const bool device_disable_ray_tracing =
                m_graphics_config.vulkan.disable_ray_tracing ||
                is_ray_tracing_blocked_by_capture_layer(physical_device, m_graphics_config.renderdoc_capture_support);
            const float score = get_physical_device_score(physical_device, surface_impl, device_disable_ray_tracing, m_present_timing_use);
            if (score > best_score) {
                best_score      = score;
                selected_device = physical_device;
            }
        }

        if (selected_device == VK_NULL_HANDLE) {
            // Every enumerated device scored 0 (rejected). With a window surface
            // the usual cause is a missing present-capable queue because the
            // display is off/asleep/disconnected; the caller logs the headless
            // recommendation.
            const bool surface_present_required = (surface_impl != nullptr) && !surface_impl->is_headless();
            log_context->critical(
                "choose_physical_device(): none of {} enumerated physical device(s) were usable{}",
                physical_device_count,
                surface_present_required ? " (no present-capable queue for the window surface -- display off?)" : ""
            );
            return false;
        }
    }

    m_vulkan_physical_device = selected_device;
    const bool queues_ok = query_device_queue_family_indices(
        m_vulkan_physical_device, surface_impl, &m_graphics_queue_family_index, &m_present_queue_family_index
    );
    if (!queues_ok) {
        return false;
    }

    m_ray_tracing_blocked_by_capture_layer = is_ray_tracing_blocked_by_capture_layer(
        m_vulkan_physical_device, m_graphics_config.renderdoc_capture_support
    );
    if (m_graphics_config.vulkan.disable_ray_tracing) {
        log_context->info("GPU ray tracing disabled via erhe_graphics.json vulkan.disable_ray_tracing");
    }
    if (m_ray_tracing_blocked_by_capture_layer) {
        log_context->info(
            "GPU ray tracing disabled: RenderDoc capture is enabled on an AMD Windows driver, where "
            "device address memory allocations fault under capture. Disable renderdoc_capture_support "
            "in erhe_graphics.json to use ray tracing."
        );
    }
    const bool disable_ray_tracing =
        m_graphics_config.vulkan.disable_ray_tracing ||
        m_ray_tracing_blocked_by_capture_layer;

    const bool headless = (surface_impl == nullptr) || surface_impl->is_headless();
    query_device_extensions(m_vulkan_physical_device, m_device_extensions, &device_extensions_c_str, headless, disable_ray_tracing, m_present_timing_use);
    return true;
}

auto Device_impl::get_physical_device_score(
    VkPhysicalDevice         vulkan_physical_device,
    Surface_impl*            surface_impl,
    const bool               disable_ray_tracing,
    const Present_timing_use present_timing_use
) -> float
{
    const bool queues_ok = query_device_queue_family_indices(vulkan_physical_device, surface_impl, nullptr, nullptr);
    if (!queues_ok) {
        return 0.0f; // reject device
    }

    VkPhysicalDeviceProperties device_properties{};
    vkGetPhysicalDeviceProperties(vulkan_physical_device, &device_properties);

    float device_type_score = 0.0f;
    switch (device_properties.deviceType) {
        case VK_PHYSICAL_DEVICE_TYPE_OTHER:          device_type_score = 101.0f; break;
        case VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU: device_type_score = 102.0f; break;
        case VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU:   device_type_score = 104.0f; break;
        case VK_PHYSICAL_DEVICE_TYPE_VIRTUAL_GPU:    device_type_score = 103.0f; break;
        case VK_PHYSICAL_DEVICE_TYPE_CPU:            device_type_score =   0.0f; break;
        default: {
            log_context->warn("Vulkan device type {:4x} not recognized", static_cast<uint32_t>(device_properties.deviceType));
            device_type_score = 0.0f;
            break;
        }
    }

    Device_extensions device_extensions{};
    const bool headless = (surface_impl == nullptr) || surface_impl->is_headless();
    const float extension_score = query_device_extensions(vulkan_physical_device, device_extensions, nullptr, headless, disable_ray_tracing, present_timing_use);

    return device_type_score + extension_score;
}

// Check if device meets queue requirements, optionally returns queue family indices
auto Device_impl::query_device_queue_family_indices(
    VkPhysicalDevice vulkan_physical_device,
    Surface_impl*    surface_impl,
    uint32_t*        graphics_queue_family_index_out,
    uint32_t*        present_queue_family_index_out
) -> bool
{
    VkSurfaceKHR vulkan_surface{VK_NULL_HANDLE};
    if (surface_impl != nullptr) {
        if (!surface_impl->can_use_physical_device(vulkan_physical_device)) {
            return false;
        }
        vulkan_surface = surface_impl->get_vulkan_surface();
    }

    uint32_t queue_family_count{0};
    vkGetPhysicalDeviceQueueFamilyProperties(vulkan_physical_device, &queue_family_count, nullptr);
    if (queue_family_count == 0) {
        return false;
    }

    std::vector<VkQueueFamilyProperties> queue_families(queue_family_count);
    vkGetPhysicalDeviceQueueFamilyProperties(vulkan_physical_device, &queue_family_count, queue_families.data());

    // Require graphics
    // Require present if surface is used
    uint32_t graphics_queue_family_index = UINT32_MAX;
    uint32_t present_queue_family_index  = UINT32_MAX;
    VkResult result{VK_SUCCESS};
    for (uint32_t queue_family_index = 0, end = static_cast<uint32_t>(queue_families.size()); queue_family_index < end; ++queue_family_index) {
        const VkQueueFamilyProperties& queue_family = queue_families[queue_family_index];
        const bool support_graphics = (queue_family.queueCount > 0) && (queue_family.queueFlags & VK_QUEUE_GRAPHICS_BIT);
        const bool support_present = [&]() -> bool
        {
            if (vulkan_surface == VK_NULL_HANDLE) {
                return false;
            }
            VkBool32 support{VK_FALSE};
            result = vkGetPhysicalDeviceSurfaceSupportKHR(vulkan_physical_device, queue_family_index, vulkan_surface, &support);
            if (result != VK_SUCCESS) {
                log_context->warn("vkGetPhysicalDeviceSurfaceSupportKHR() failed with {} {}", static_cast<int32_t>(result), c_str(result));
            }
            return (result == VK_SUCCESS) && (support == VK_TRUE);
        }();
        if (support_graphics && support_present) {
            graphics_queue_family_index = queue_family_index;
            present_queue_family_index = queue_family_index;
            break;
        }
        if ((graphics_queue_family_index == UINT32_MAX) && support_graphics) {
            graphics_queue_family_index = queue_family_index;
        }
        if ((present_queue_family_index == UINT32_MAX) && support_present) {
            present_queue_family_index = queue_family_index;
        }
    }

    if (graphics_queue_family_index == UINT32_MAX) {
        return false;
    }

    // Only require a graphics queue that also supports present when there is a
    // real VkSurfaceKHR. Headless (emulated swapchain) is surfaceless, so a
    // present queue is not needed and present-family stays UINT32_MAX.
    if (
        (vulkan_surface != VK_NULL_HANDLE) &&
        (graphics_queue_family_index != present_queue_family_index)
    ) {
        return false;
    }

    if (graphics_queue_family_index_out != nullptr) {
        *graphics_queue_family_index_out = graphics_queue_family_index;
    }
    if (present_queue_family_index_out != nullptr) {
        *present_queue_family_index_out = present_queue_family_index;
    }
    return true;
}

// Gathers available recognized extensions and computes score
auto Device_impl::query_device_extensions(
    VkPhysicalDevice          vulkan_physical_device,
    Device_extensions&        device_extensions_out,
    std::vector<const char*>* device_extensions_c_str,
    const bool                headless,
    const bool                disable_ray_tracing,
    const Present_timing_use  present_timing_use
) -> float
{
    float total_score = 0.0f;

    uint32_t device_extension_count{0};
    VkResult result{VK_SUCCESS};
    result = vkEnumerateDeviceExtensionProperties(vulkan_physical_device, nullptr, &device_extension_count, nullptr);
    if (result != VK_SUCCESS) {
        log_context->critical("vkEnumerateDeviceExtensionProperties() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        return 0.0f;
    }
    std::vector<VkExtensionProperties> device_extensions(device_extension_count);
    result = vkEnumerateDeviceExtensionProperties(vulkan_physical_device, nullptr, &device_extension_count, device_extensions.data());
    if (result != VK_SUCCESS) {
        log_context->critical("vkEnumerateDeviceExtensionProperties() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        return 0.0f;
    }

    for (const VkExtensionProperties& extension : device_extensions) {
        log_debug->info("Vulkan Device Extension: {} spec_version {:08x}", extension.extensionName, extension.specVersion);
    }

    // Check device extensions
    auto check_device_extension = [&](const char* name, bool& enable, const float extension_score)
    {
        for (const VkExtensionProperties& extension : device_extensions) {
            if (strcmp(extension.extensionName, name) == 0) {
                if (device_extensions_c_str != nullptr) {
                    device_extensions_c_str->push_back(name);
                    log_debug->info("  Enabling {}", extension.extensionName);
                    enable = true;
                    total_score += extension_score;
                }
                return;
            }
        }
    };

    // Swapchain / present extensions are surface-dependent: skip them entirely
    // in headless (surfaceless + emulated swapchain) mode.
    if (!headless) {
        check_device_extension(VK_KHR_SWAPCHAIN_EXTENSION_NAME,                      device_extensions_out.m_VK_KHR_swapchain                     , 1.0f);
        check_device_extension(VK_KHR_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME,        device_extensions_out.m_VK_KHR_swapchain_maintenance1        , 2.0f);
        // Mastering metadata for HDR swapchains (Swapchain_impl::update_hdr_metadata).
        check_device_extension(VK_EXT_HDR_METADATA_EXTENSION_NAME,                   device_extensions_out.m_VK_EXT_hdr_metadata                  , 0.0f);
    }
    check_device_extension(VK_KHR_LOAD_STORE_OP_NONE_EXTENSION_NAME,             device_extensions_out.m_VK_KHR_load_store_op_none            , 2.0f);
    check_device_extension(VK_KHR_PUSH_DESCRIPTOR_EXTENSION_NAME,                device_extensions_out.m_VK_KHR_push_descriptor               , 1.0f);
    // GPU-generated draw commands (doc/plans/culling.md phase 6): enabling
    // the extension enables the drawIndirectCount feature it was promoted to
    // in Vulkan 1.2 (the 1.2 feature struct cannot be chained next to the
    // promoted per-extension feature structs this device enables).
    check_device_extension(VK_KHR_DRAW_INDIRECT_COUNT_EXTENSION_NAME,            device_extensions_out.m_VK_KHR_draw_indirect_count           , 0.0f);
    if (!headless) {
        check_device_extension(VK_KHR_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME, device_extensions_out.m_VK_KHR_present_mode_fifo_latest_ready, 3.0f);
    }

    // VK_EXT_fragment_density_map: backs OpenXR fixed foveated rendering. Enabled
    // purely on availability; the FFR feature query/enable and the runtime decision
    // to actually request a foveated swapchain happen later and independently.
    check_device_extension(VK_EXT_FRAGMENT_DENSITY_MAP_EXTENSION_NAME,           device_extensions_out.m_VK_EXT_fragment_density_map          , 2.0f);
    // VK_EXT_fragment_density_map2: Meta lists this as a required device extension for
    // native OpenXR FFR on Quest ("Improved latency for reading fragment density maps
    // on Qualcomm hardware"). We enable it for parity with that requirement; we use no
    // v2-specific features (subsampled images, deferred subpasses) and therefore do
    // not chain VkPhysicalDeviceFragmentDensityMap2FeaturesEXT.
    check_device_extension(VK_EXT_FRAGMENT_DENSITY_MAP_2_EXTENSION_NAME,         device_extensions_out.m_VK_EXT_fragment_density_map2         , 2.0f);

    // GPU ray tracing (ray query in compute). VK_KHR_deferred_host_operations
    // is a hard dependency of VK_KHR_acceleration_structure and must be
    // enabled alongside it. The feature structs are queried/enabled in
    // Device_impl's constructor; Device_info::use_ray_query is set only when
    // all three extensions AND their features are available.
    // vulkan.disable_ray_tracing (erhe_graphics.json) skips all of them, so
    // Device_info::use_ray_query stays false and GPU ray tracing consumers
    // report unsupported - workaround for broken driver ray tracing
    // implementations (crashes observed on AMD integrated graphics).
    if (!disable_ray_tracing) {
        check_device_extension(VK_KHR_ACCELERATION_STRUCTURE_EXTENSION_NAME,     device_extensions_out.m_VK_KHR_acceleration_structure        , 2.0f);
        check_device_extension(VK_KHR_RAY_QUERY_EXTENSION_NAME,                  device_extensions_out.m_VK_KHR_ray_query                     , 2.0f);
        check_device_extension(VK_KHR_DEFERRED_HOST_OPERATIONS_EXTENSION_NAME,   device_extensions_out.m_VK_KHR_deferred_host_operations      , 0.0f);
        // Optional on top of ray query: lets ray query shaders read the committed
        // triangle's object-space vertex positions (used for geometric normals
        // without binding every mesh vertex buffer to the shader).
        check_device_extension(VK_KHR_RAY_TRACING_POSITION_FETCH_EXTENSION_NAME, device_extensions_out.m_VK_KHR_ray_tracing_position_fetch    , 1.0f);
    } else {
        // The reason (config setting or capture layer guard) is logged by
        // choose_physical_device, which is where the decision is made.
        log_context->info("Vulkan ray tracing extensions not enabled");
    }
    // Conservative rasterization (overestimation) for the lightmap G-buffer
    // raster (one pass instead of the 9-tap jitter fallback). Properties-only
    // extension: no feature struct to query/enable; per-pipeline opt-in via
    // Rasterization_state::conservative_enable.
    check_device_extension(VK_EXT_CONSERVATIVE_RASTERIZATION_EXTENSION_NAME,     device_extensions_out.m_VK_EXT_conservative_rasterization    , 1.0f);
    // Driver-accurate device-local heap budgets via vmaGetHeapBudgets()
    // (VMA_ALLOCATOR_CREATE_EXT_MEMORY_BUDGET_BIT). Without it VMA falls
    // back to its own allocation bookkeeping, so this is an accuracy
    // upgrade, not a hard dependency; Device::get_memory_budget() works
    // either way.
    check_device_extension(VK_EXT_MEMORY_BUDGET_EXTENSION_NAME,                  device_extensions_out.m_VK_EXT_memory_budget                 , 1.0f);

    // VK_KHR_portability_subset must be enabled whenever the physical device
    // advertises it (Vulkan spec VUID-VkDeviceCreateInfo-pProperties-04451).
    // MoltenVK always does, because it is a portability implementation.
    // Using the literal name keeps us independent of vulkan_beta.h /
    // VK_ENABLE_BETA_EXTENSIONS gating of VK_KHR_PORTABILITY_SUBSET_EXTENSION_NAME.
    check_device_extension("VK_KHR_portability_subset",                          device_extensions_out.m_VK_KHR_portability_subset            , 0.0f);

    if (!device_extensions_out.m_VK_KHR_load_store_op_none) {
        check_device_extension(VK_EXT_LOAD_STORE_OP_NONE_EXTENSION_NAME,             device_extensions_out.m_VK_EXT_load_store_op_none            , 2.0f);
    }
    if (!headless && !device_extensions_out.m_VK_KHR_swapchain_maintenance1) {
        check_device_extension(VK_EXT_SWAPCHAIN_MAINTENANCE_1_EXTENSION_NAME,        device_extensions_out.m_VK_EXT_swapchain_maintenance1        , 2.0f);
    }
    if (!headless && !device_extensions_out.m_VK_KHR_present_mode_fifo_latest_ready) {
        check_device_extension(VK_EXT_PRESENT_MODE_FIFO_LATEST_READY_EXTENSION_NAME, device_extensions_out.m_VK_EXT_present_mode_fifo_latest_ready, 3.0f);
    }

    // Frame pacing capability probes (doc/frame_pacing/capability_tiers.md,
    // implementation plan step P0.1). Present id/wait and present timing are
    // surface-dependent; calibrated timestamps is not.
    if (!headless) {
        check_device_extension(VK_KHR_PRESENT_ID_EXTENSION_NAME,     device_extensions_out.m_VK_KHR_present_id,     1.0f);
        check_device_extension(VK_KHR_PRESENT_WAIT_EXTENSION_NAME,   device_extensions_out.m_VK_KHR_present_wait,   1.0f);
        check_device_extension(VK_KHR_PRESENT_ID_2_EXTENSION_NAME,   device_extensions_out.m_VK_KHR_present_id2,    1.0f);
        check_device_extension(VK_KHR_PRESENT_WAIT_2_EXTENSION_NAME, device_extensions_out.m_VK_KHR_present_wait2,  1.0f);
        if (present_timing_use == Present_timing_use::allowed) {
            check_device_extension(VK_EXT_PRESENT_TIMING_EXTENSION_NAME, device_extensions_out.m_VK_EXT_present_timing, 3.0f);
        }
        check_device_extension(VK_GOOGLE_DISPLAY_TIMING_EXTENSION_NAME, device_extensions_out.m_VK_GOOGLE_display_timing, 1.0f);
#if defined(VK_USE_PLATFORM_WIN32_KHR)
        // Exclusive fullscreen (Window_configuration::exclusive_fullscreen):
        // bypasses DWM composition; useful for frame pacing testing.
        check_device_extension(VK_EXT_FULL_SCREEN_EXCLUSIVE_EXTENSION_NAME, device_extensions_out.m_VK_EXT_full_screen_exclusive, 1.0f);
#endif
    }
    check_device_extension(VK_KHR_CALIBRATED_TIMESTAMPS_EXTENSION_NAME, device_extensions_out.m_VK_KHR_calibrated_timestamps, 1.0f);
    if (!device_extensions_out.m_VK_KHR_calibrated_timestamps) {
        check_device_extension(VK_EXT_CALIBRATED_TIMESTAMPS_EXTENSION_NAME, device_extensions_out.m_VK_EXT_calibrated_timestamps, 1.0f);
    }
    // Non-semantic shader debug info (NonSemantic.Shader.DebugInfo.100, which
    // glslang emits for source-level shader debugging) can contain forward
    // references via OpExtInstWithForwardRefsKHR; consuming such SPIR-V
    // requires the shaderRelaxedExtendedInstruction feature
    // (VUID-RuntimeSpirv-shaderRelaxedExtendedInstruction-10773).
    check_device_extension(VK_KHR_SHADER_RELAXED_EXTENDED_INSTRUCTION_EXTENSION_NAME, device_extensions_out.m_VK_KHR_shader_relaxed_extended_instruction, 0.0f);

    // Device fault reporting: on VK_ERROR_DEVICE_LOST the driver can hand
    // back a description of what killed the device (fault type, the offending
    // GPU virtual address, vendor fault codes) instead of leaving us with a
    // bare result code. Diagnostics only, so score 0.0f - it must never
    // influence which physical device we pick.
    // VK_KHR_device_fault is the newer extension with a different entry point
    // (vkGetDeviceFaultReportsKHR, multiple reports per call); VK_EXT_device_fault
    // (vkGetDeviceFaultInfoEXT, one report) is what shipping drivers actually
    // expose today, so we probe for it whenever the KHR one is absent.
    check_device_extension(VK_KHR_DEVICE_FAULT_EXTENSION_NAME, device_extensions_out.m_VK_KHR_device_fault, 0.0f);
    if (!device_extensions_out.m_VK_KHR_device_fault) {
        check_device_extension(VK_EXT_DEVICE_FAULT_EXTENSION_NAME, device_extensions_out.m_VK_EXT_device_fault, 0.0f);
    }
    // GPU virtual address bind / unbind events through the debug messenger:
    // what a device fault report's address was bound to, and when
    // (doc/agents/debugging.md).
    check_device_extension(VK_EXT_DEVICE_ADDRESS_BINDING_REPORT_EXTENSION_NAME, device_extensions_out.m_VK_EXT_device_address_binding_report, 0.0f);
    return total_score;
}

auto Device_impl::get_device() -> Device&
{
    return m_device;
}

auto Device_impl::get_surface() -> Surface*
{
    return m_surface.get();
}

auto Device_impl::capture_last_frame(
    int&                      out_width,
    int&                      out_height,
    erhe::dataformat::Format& out_format,
    std::vector<std::byte>&   out_pixels
) -> bool
{
    if (m_surface == nullptr) {
        return false;
    }
    uint32_t width  = 0;
    uint32_t height = 0;
    Emulated_swapchain_impl* const emulated = m_surface->get_impl().get_emulated_swapchain();
    if (emulated != nullptr) {
        // Headless: synchronous readback of the last composited frame.
        if (!emulated->read_back_last_frame(width, height, out_pixels)) {
            return false;
        }
    } else {
        // Windowed: collect a previously armed capture (request_frame_capture);
        // a presented WSI image cannot be read directly.
        Swapchain* const swapchain = m_surface->get_impl().get_swapchain();
        if (swapchain == nullptr) {
            return false;
        }
        if (!swapchain->get_impl().read_back_capture(width, height, out_pixels)) {
            return false;
        }
    }
    out_width  = static_cast<int>(width);
    out_height = static_cast<int>(height);
    out_format = erhe::dataformat::Format::format_8_vec4_srgb;
    return true;
}

auto Device_impl::request_frame_capture() -> bool
{
    if (m_surface == nullptr) {
        return false;
    }
    if (m_surface->get_impl().get_emulated_swapchain() != nullptr) {
        // Headless capture is synchronous; nothing to arm.
        return true;
    }
    Swapchain* const swapchain = m_surface->get_impl().get_swapchain();
    if (swapchain == nullptr) {
        return false;
    }
    Swapchain_impl& swapchain_impl = swapchain->get_impl();
    if (!swapchain_impl.is_capture_supported()) {
        return false;
    }
    swapchain_impl.request_capture();
    return true;
}

auto Device_impl::get_native_handles() const -> Native_device_handles
{
    Native_device_handles handles{};
    handles.vk_instance           = reinterpret_cast<uint64_t>(m_vulkan_instance);
    handles.vk_physical_device    = reinterpret_cast<uint64_t>(m_vulkan_physical_device);
    handles.vk_device             = reinterpret_cast<uint64_t>(m_vulkan_device);
    handles.vk_queue_family_index = m_graphics_queue_family_index;
    handles.vk_queue_index        = 0;
    return handles;
}

auto Device_impl::get_vulkan_instance() -> VkInstance
{
    return m_vulkan_instance;
}

auto Device_impl::get_vulkan_physical_device() -> VkPhysicalDevice
{
    return m_vulkan_physical_device;
}

auto Device_impl::get_vulkan_device() -> VkDevice
{
    return m_vulkan_device;
}

auto Device_impl::get_graphics_queue_family_index() const -> uint32_t
{
    return m_graphics_queue_family_index;
}

auto Device_impl::get_present_queue_family_index () const -> uint32_t
{
    return m_present_queue_family_index;
}

auto Device_impl::get_graphics_queue() const -> VkQueue
{
    return m_vulkan_graphics_queue;
}

auto Device_impl::get_present_queue() const -> VkQueue
{
    return m_vulkan_present_queue;
}

auto Device_impl::get_capabilities() const -> const Capabilities&
{
    return m_capabilities;
}

auto Device_impl::get_surface_min_image_count(
    const VkSurfaceKHR     surface,
    const VkPresentModeKHR present_mode,
    const uint32_t         mode_less_min_image_count
) const -> uint32_t
{
    if (!m_capabilities.m_surface_maintenance1 || !m_capabilities.m_surface_capabilities2) {
        return mode_less_min_image_count;
    }
    VkSurfaceCapabilities2KHR mode_capabilities{
        .sType               = VK_STRUCTURE_TYPE_SURFACE_CAPABILITIES_2_KHR,
        .pNext               = nullptr,
        .surfaceCapabilities = {}
    };
    VkSurfacePresentModeKHR surface_present_mode{
        .sType       = VK_STRUCTURE_TYPE_SURFACE_PRESENT_MODE_KHR,
        .pNext       = nullptr,
        .presentMode = present_mode
    };
    const VkPhysicalDeviceSurfaceInfo2KHR surface_info{
        .sType   = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SURFACE_INFO_2_KHR,
        .pNext   = &surface_present_mode,
        .surface = surface
    };
    const VkResult result = vkGetPhysicalDeviceSurfaceCapabilities2KHR(m_vulkan_physical_device, &surface_info, &mode_capabilities);
    if (result != VK_SUCCESS) {
        log_context->warn(
            "vkGetPhysicalDeviceSurfaceCapabilities2KHR({}) failed with {} {}; using the mode-less minimum image count {}",
            c_str(present_mode), static_cast<int32_t>(result), c_str(result), mode_less_min_image_count
        );
        return mode_less_min_image_count;
    }
    return std::max(mode_less_min_image_count, mode_capabilities.surfaceCapabilities.minImageCount);
}

auto Device_impl::has_device_fault_report() const -> bool
{
    return m_device_fault_report_khr || m_device_fault_report_ext;
}

auto Device_impl::get_device_extensions() const -> const Device_extensions&
{
    return m_device_extensions;
}

auto Device_impl::get_driver_properties() const -> const VkPhysicalDeviceDriverProperties&
{
    return m_driver_properties;
}

auto Device_impl::get_portability_subset_features() const -> const VkPhysicalDevicePortabilitySubsetFeaturesKHR&
{
    return m_portability_subset_features;
}

auto Device_impl::get_portability_subset_properties() const -> const VkPhysicalDevicePortabilitySubsetPropertiesKHR&
{
    return m_portability_subset_properties;
}

auto Device_impl::get_acceleration_structure_properties() const -> const VkPhysicalDeviceAccelerationStructurePropertiesKHR&
{
    return m_acceleration_structure_properties;
}

auto Device_impl::get_memory_type(uint32_t memory_type_index) const -> const VkMemoryType&
{
    return m_memory_properties.memoryProperties.memoryTypes[memory_type_index];
}

auto Device_impl::get_memory_heap(uint32_t memory_heap_index) const -> const VkMemoryHeap&
{
    return m_memory_properties.memoryProperties.memoryHeaps[memory_heap_index];
}

auto Device_impl::get_handle(const Texture& texture, const Sampler& sampler) const -> uint64_t
{
    // TODO Implement bindless texture handles via descriptor indexing
    static_cast<void>(texture);
    static_cast<void>(sampler);
    return 0;
}

auto Device_impl::create_dummy_texture(Command_buffer& init_command_buffer, const erhe::dataformat::Format format) -> std::shared_ptr<Texture>
{
    // TODO Move function to Device instead of Device_impl?
    const Texture_create_info create_info{
        .device      = m_device,
        .usage_mask  = Image_usage_flag_bit_mask::sampled | Image_usage_flag_bit_mask::transfer_dst,
        .type        = Texture_type::texture_2d,
        .pixelformat = format,
        .width       = 2,
        .height      = 2,
        .debug_label = "dummy"
    };

    auto texture = std::make_shared<Texture>(m_device, create_info);

    const std::size_t bytes_per_pixel   = erhe::dataformat::get_format_size_bytes(format);
    const std::size_t width             = 2;
    const std::size_t height            = 2;
    const std::size_t src_bytes_per_row = width * bytes_per_pixel;
    const std::size_t byte_count        = height * src_bytes_per_row;

    // Fill with a simple pattern -- content doesn't matter much for a dummy texture
    std::vector<uint8_t> dummy_pixels(byte_count, 0);
    for (std::size_t y = 0; y < height; ++y) {
        for (std::size_t x = 0; x < width; ++x) {
            std::size_t offset = (y * width + x) * bytes_per_pixel;
            // Fill first 4 bytes with a visible pattern, rest with 0
            std::size_t fill = std::min(bytes_per_pixel, std::size_t{4});
            const uint8_t pattern[4] = {
                static_cast<uint8_t>(((x + y) & 1) ? 0xee : 0xcc),
                0x11,
                static_cast<uint8_t>(((x + y) & 1) ? 0xdd : 0xbb),
                0xff
            };
            memcpy(&dummy_pixels[offset], pattern, fill);
        }
    }

    // Record the pixel upload into the caller-supplied init cb.
    // Caller is responsible for ending + submitting + waiting before
    // the texture is sampled.
    init_command_buffer.upload_to_texture(
        *texture.get(),
        0,                              // level
        0, 0,                           // x, y
        static_cast<int>(width),
        static_cast<int>(height),
        format,
        dummy_pixels.data(),
        static_cast<int>(src_bytes_per_row)
    );

    return texture;
}

auto Device_impl::get_shader_monitor() -> Shader_monitor&
{
    return m_shader_monitor;
}

auto Device_impl::get_info() const -> const Device_info&
{
    return m_info;
}

auto Device_impl::get_graphics_config() const -> const Graphics_config&
{
    return m_graphics_config;
}

auto Device_impl::is_validation_layer_enabled() const -> bool
{
    return m_instance_layers.m_VK_LAYER_KHRONOS_validation;
}

auto Device_impl::get_allocator() -> VmaAllocator&
{
    return m_vma_allocator;
}

auto Device_impl::try_acquire_dedicated_image_allocation() -> bool
{
    std::lock_guard<std::mutex> lock{m_dedicated_image_mutex};
    if (m_dedicated_image_allocation_count >= m_max_dedicated_image_allocations) {
        if (!m_dedicated_image_limit_logged) {
            log_texture->info(
                "Dedicated image allocations at their limit ({}); further large images share memory blocks",
                m_max_dedicated_image_allocations
            );
            m_dedicated_image_limit_logged = true;
        }
        return false;
    }
    ++m_dedicated_image_allocation_count;
    return true;
}

void Device_impl::release_dedicated_image_allocation()
{
    std::lock_guard<std::mutex> lock{m_dedicated_image_mutex};
    ERHE_VERIFY(m_dedicated_image_allocation_count > 0);
    --m_dedicated_image_allocation_count;
}

auto Device_impl::get_allocator_for_buffer_usage(const Buffer_usage usage) -> VmaAllocator&
{
    if (
        erhe::utility::test_bit_set(usage, Buffer_usage::shader_device_address) &&
        (m_vma_device_address_allocator != VK_NULL_HANDLE)
    ) {
        return m_vma_device_address_allocator;
    }
    return m_vma_allocator;
}

auto Device_impl::get_buffer_alignment(const Buffer_target target) -> std::size_t
{
    switch (target) {
        case Buffer_target::storage: {
            return m_info.shader_storage_buffer_offset_alignment;
        }

        case Buffer_target::uniform: {
            return m_info.uniform_buffer_offset_alignment;
        }

        case Buffer_target::draw_indirect: {
            // TODO Consider Draw_primitives_indirect_command
            return sizeof(Draw_indexed_primitives_indirect_command);
        }
        default: {
            return 64; // TODO
        }
    }
}

void Device_impl::submit_command_buffers(std::span<Command_buffer* const> command_buffers)
{
    ERHE_PROFILE_SCOPE("submit_command_buffers");

    if (command_buffers.empty()) {
        return;
    }

    // CPU-side wait phase: any wait_for_cpu_completion_of(producer)
    // registered on the cbs in this batch is converted into a vkWaitForFences before the
    // submit is enqueued. Done up front so a batched submit never
    // partially blocks.
    for (Command_buffer* command_buffer : command_buffers) {
        ERHE_VERIFY(command_buffer != nullptr);
        command_buffer->get_impl().pre_submit_wait();
    }

    // Every cb of one submit belongs to the same device frame; its frame
    // id keys the frame time record, the present target and the
    // swapchain-bridge fence slot below.
    const uint64_t frame_id = command_buffers.front()->get_impl().get_frame_id();
    Vulkan_submit_info submit_info_aggregate;
    submit_info_aggregate.command_buffers.reserve(command_buffers.size());
    for (Command_buffer* command_buffer : command_buffers) {
        ERHE_VERIFY(command_buffer->get_impl().get_frame_id() == frame_id);
        command_buffer->get_impl().collect_synchronization(submit_info_aggregate);
#if defined(ERHE_LOG_VULKAN)
        const Descriptor_counters& counters = command_buffer->get_impl().get_descriptor_counters();
        ERHE_VULKAN_DESC_TRACE(
            "[CB_SUMMARY] frame={} cb='{}' push_buf={} push_img={} alloc_set={} heap_binds={} draws={}",
            frame_id,
            command_buffer->get_debug_label().string_view(),
            counters.push_buf_count,
            counters.push_img_count,
            counters.alloc_set_count,
            counters.heap_bind_count,
            counters.draw_count
        );
#endif
    }

    // A presenting submit is the frame's last work submit: the frame bracket
    // end timestamp rides on it, after the caller's cbs, so it lands when the
    // frame's GPU work completes. The present-request holdback and
    // vkQueuePresentKHR below block this thread for up to N refresh periods
    // before end_frame runs; a bracket end queued by end_frame would read
    // back that wait as GPU time (see record_frame_bracket_end).
    // The frame's GPU idle gap: the first non-presenting submit (the
    // upload cb) ends it with the gap begin timestamp; the presenting submit
    // starts with the gap end timestamp. Bottom-of-pipe gap end fires when
    // the GPU is free to start the presenting submit - after the gap begin
    // and no earlier than the submit reaches the queue.
    if (submit_info_aggregate.swapchains_to_present.empty()) {
        const VkCommandBuffer gap_begin_command_buffer = record_frame_bracket_gap_begin(frame_id);
        if (gap_begin_command_buffer != VK_NULL_HANDLE) {
            submit_info_aggregate.command_buffers.push_back(
                VkCommandBufferSubmitInfo{
                    .sType         = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                    .pNext         = nullptr,
                    .commandBuffer = gap_begin_command_buffer,
                    .deviceMask    = 0,
                }
            );
        }
    } else {
        const VkCommandBuffer gap_end_command_buffer = record_frame_bracket_gap_end(frame_id);
        if (gap_end_command_buffer != VK_NULL_HANDLE) {
            submit_info_aggregate.command_buffers.insert(
                submit_info_aggregate.command_buffers.begin(),
                VkCommandBufferSubmitInfo{
                    .sType         = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                    .pNext         = nullptr,
                    .commandBuffer = gap_end_command_buffer,
                    .deviceMask    = 0,
                }
            );
        }
    }

    if (!submit_info_aggregate.swapchains_to_present.empty()) {
        const VkCommandBuffer frame_end_command_buffer = record_frame_bracket_end(frame_id);
        if (frame_end_command_buffer != VK_NULL_HANDLE) {
            submit_info_aggregate.command_buffers.push_back(
                VkCommandBufferSubmitInfo{
                    .sType         = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
                    .pNext         = nullptr,
                    .commandBuffer = frame_end_command_buffer,
                    .deviceMask    = 0,
                }
            );
        }
    }

    const VkSubmitInfo2 submit_info{
        .sType                    = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .pNext                    = nullptr,
        .flags                    = 0,
        .waitSemaphoreInfoCount   = static_cast<uint32_t>(submit_info_aggregate.wait_semaphores.size()),
        .pWaitSemaphoreInfos      = submit_info_aggregate.wait_semaphores.data(),
        .commandBufferInfoCount   = static_cast<uint32_t>(submit_info_aggregate.command_buffers.size()),
        .pCommandBufferInfos      = submit_info_aggregate.command_buffers.data(),
        .signalSemaphoreInfoCount = static_cast<uint32_t>(submit_info_aggregate.signal_semaphores.size()),
        .pSignalSemaphoreInfos    = submit_info_aggregate.signal_semaphores.data(),
    };

    const VkFence submit_fence = submit_info_aggregate.fence;

    ERHE_VULKAN_TRACE(
        "submit_command_buffers: vkQueueSubmit2 cb_count={} wait_sem_count={} signal_sem_count={} fence=0x{:x} swapchains_to_present={}",
        submit_info_aggregate.command_buffers.size(),
        submit_info_aggregate.wait_semaphores.size(),
        submit_info_aggregate.signal_semaphores.size(),
        reinterpret_cast<std::uintptr_t>(submit_fence),
        submit_info_aggregate.swapchains_to_present.size()
    );
    erhe::frame_pacing::Frame_time_recorder& recorder = m_device.get_frame_time_recorder();
    const std::int64_t                       record_id = static_cast<std::int64_t>(frame_id);
    recorder.set(record_id, &erhe::frame_pacing::Frame_time_record::submit_time, erhe::frame_pacing::Frame_time_recorder::now());
    VkResult result = VK_SUCCESS;
    {
        const std::lock_guard<std::mutex> queue_lock{m_queue_mutex};
        result = vkQueueSubmit2(m_vulkan_graphics_queue, 1, &submit_info, submit_fence);
    }
    if (result != VK_SUCCESS) {
        log_context->critical(
            "vkQueueSubmit2() in submit_command_buffers failed with {} {}",
            static_cast<int32_t>(result), c_str(result)
        );
        report_device_fault("submit_command_buffers vkQueueSubmit2");
        abort();
    }

    // Implicit present: any cb that engaged a swapchain via
    // begin_swapchain has already had the swapchain's present_semaphore
    // routed into the signal list above. Now drive vkQueuePresentKHR
    // on each so callers don't have to manage a separate present step.
    //
    // Present-request holdback (frame pacing claim C15): the presentation
    // engine on the development machine accepts but does not honor target
    // present times (doc/reference/nvidia_present_timing_driver_report.md), so
    // an image that is ready early displays a refresh period before its
    // target. Delaying the REQUEST until one period before the target makes
    // the earliest feasible vsync BE the target. The GPU work is already
    // submitted above - only the present is delayed - and the wait is
    // stamped as an involuntary wait (excluded from CPU service time).
    if (!submit_info_aggregate.swapchains_to_present.empty()) {
        const double target_seconds = get_present_target_time(record_id);
        // The holdback deadline comes from the pacer (decision.hold_until):
        // it is derived from the TRACKED grid period, because the queried
        // refreshDuration can be grossly wrong (4.2% measured after an
        // app-driven fullscreen mode set, driver report issue #2) - a
        // holdback interval derived from it can release the request before
        // the previous vblank's deadline, defeating the mitigation.
        const double release_time = (m_present_target_frame_id == record_id)
            ? m_present_target_hold_until_seconds
            : 0.0;
        // No holdback while the display refresh init calibration runs: it
        // measures the display's cadence from these presents, and a hold
        // would be read back as it (Device::is_display_refresh_calibrating).
        // No holdback where targets are honored: the target itself keeps an
        // early image off the display.
        if (
            (target_seconds > 0.0) && (release_time > 0.0) && get_graphics_config().frame_pacing_present_holdback &&
            !m_device.is_display_refresh_calibrating() && !is_present_target_time_honored()
        ) {
            double wait_seconds = release_time - erhe::frame_pacing::Frame_time_recorder::now();
            // Runaway sanity cap only (in the spirit of the release-gate
            // and clamp caps). A LEGITIMATE hold spans up to ~N*T of the
            // DISPLAY period: a frame whose chain finishes early at a high
            // cadence waits budget-minus-service here (~120 ms at 23.976 Hz
            // N=3). The previous 1.5-refresh-period cap silently truncated
            // those holds, re-admitting one-to-four-slot-early displays at
            // 120 Hz N=6 under a high-variance workload (540 capped holds
            // observed live; the visible-duration oscillation).
            constexpr double s_max_holdback_wait_s = 0.2;
            if (wait_seconds > s_max_holdback_wait_s) {
                log_context->warn(
                    "present holdback capped: frame {} release {:.1f} ms ahead",
                    frame_id, wait_seconds * 1000.0
                );
                wait_seconds = s_max_holdback_wait_s;
            }
            if (wait_seconds > 0.0) {
                recorder.set(record_id, &erhe::frame_pacing::Frame_time_record::present_holdback_begin, erhe::frame_pacing::Frame_time_recorder::now());
                m_present_holdback_timer.wait_for(wait_seconds);
                recorder.set(record_id, &erhe::frame_pacing::Frame_time_record::present_holdback_end, erhe::frame_pacing::Frame_time_recorder::now());
            }
        }
        recorder.set(record_id, &erhe::frame_pacing::Frame_time_record::present_request_time, erhe::frame_pacing::Frame_time_recorder::now());
    }
    for (Swapchain_impl* swapchain : submit_info_aggregate.swapchains_to_present) {
        ERHE_VERIFY(swapchain != nullptr);
        const bool present_ok = swapchain->present(frame_id);
        ERHE_VULKAN_TRACE("submit_command_buffers: implicit present ok={}", present_ok);
        static_cast<void>(present_ok);
    }
    if (!submit_info_aggregate.swapchains_to_present.empty()) {
        // FIFO backpressure can block inside vkQueuePresentKHR; the span
        // present_request..present_return is an involuntary wait excluded
        // from the CPU service time (doc/frame_pacing/inputs.md 3.2).
        recorder.set(record_id, &erhe::frame_pacing::Frame_time_record::present_return_time, erhe::frame_pacing::Frame_time_recorder::now());
    }
}

auto Device_impl::submit_command_buffer_and_wait(Command_buffer& command_buffer) -> Submit_status
{
    ERHE_PROFILE_FUNCTION();

    // Attach the cb's own implicit fence to its submit, submit, then
    // block on that fence only. Unlike wait_idle() this fires no
    // completion handlers and touches no frame state, so it is safe
    // mid-frame while the frame's own command buffer is still recording.
    // Make the submit signal the cb's CPU-observable primitive when its
    // GPU work completes.
    command_buffer.signal_cpu_completion();
    Command_buffer* command_buffers[] = { &command_buffer };
    submit_command_buffers(std::span<Command_buffer* const>{command_buffers});

    const VkFence fence = command_buffer.get_impl().get_implicit_fence();
    ERHE_VERIFY(fence != VK_NULL_HANDLE);
    const VkResult wait_result = vkWaitForFences(m_vulkan_device, 1, &fence, VK_TRUE, UINT64_MAX);
    if (wait_result != VK_SUCCESS) {
        log_context->critical(
            "vkWaitForFences() in submit_command_buffer_and_wait failed with {} {}",
            static_cast<int32_t>(wait_result), c_str(wait_result)
        );
        report_device_fault("submit_command_buffer_and_wait vkWaitForFences");
        abort();
    }
    // Leave the fence unsignaled for the rest of its pool cycle (the sync
    // pool also resets on recycle; this just keeps the state unambiguous).
    const VkResult reset_result = vkResetFences(m_vulkan_device, 1, &fence);
    if (reset_result != VK_SUCCESS) {
        log_context->error(
            "vkResetFences() in submit_command_buffer_and_wait failed with {} {}",
            static_cast<int32_t>(reset_result), c_str(reset_result)
        );
    }
    return Submit_status::completed; // a lost device aborted above
}

void Device_impl::add_completion_handler(std::function<void(Device_impl&)> callback)
{
    const uint64_t frame_number = get_frame_index();
    const std::lock_guard<std::mutex> lock{m_completion_handler_mutex};
    m_completion_handlers.emplace_back(frame_number, std::move(callback));
}

void Device_impl::on_thread_enter()
{
}

auto Device_impl::request_fragment_invocation_capture() -> bool
{
    if (!m_fragment_invocation_capture) {
        return false;
    }
    uint64_t first_frame_id = 0;
    {
        // The frame being prepared: its command buffers begin after this call
        // when the call runs in the prepare phase (MCP requests do).
        const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
        first_frame_id = std::max(m_prepare_frame_id, m_render_frame_id);
    }
    return m_fragment_invocation_capture->request(first_frame_id);
}

auto Device_impl::take_fragment_invocation_capture() -> std::optional<Fragment_invocation_capture>
{
    if (!m_fragment_invocation_capture) {
        return std::nullopt;
    }
    return m_fragment_invocation_capture->take();
}

void Device_impl::frame_completed(const uint64_t completed_frame)
{
    m_ring_buffer_pool.frame_completed(completed_frame);

    // Take this frame's handlers out of the list (keeping both lists in
    // insertion order), then run them without the list lock: a handler may
    // destroy objects whose destructors add handlers.
    m_completion_handler_scratch.clear();
    {
        const std::lock_guard<std::mutex> lock{m_completion_handler_mutex};
        std::size_t keep_count = 0;
        for (std::size_t i = 0, end = m_completion_handlers.size(); i < end; ++i) {
            Completion_handler& entry = m_completion_handlers[i];
            // An earlier number: a worker read the frame index, and the frame completed before the handler was added.
            if (entry.frame_number <= completed_frame) {
                m_completion_handler_scratch.push_back(std::move(entry));
            } else {
                if (keep_count != i) {
                    m_completion_handlers[keep_count] = std::move(entry);
                }
                ++keep_count;
            }
        }
        m_completion_handlers.erase(m_completion_handlers.begin() + static_cast<std::ptrdiff_t>(keep_count), m_completion_handlers.end());
    }
    for (const Completion_handler& entry : m_completion_handler_scratch) {
        entry.callback(*this);
    }
    m_completion_handler_scratch.clear();
}

void Device_impl::complete_frames_through(const uint64_t last_completed_frame)
{
    const std::lock_guard<std::mutex> run_lock{m_completion_run_mutex};
    uint64_t next_frame = 0;
    {
        const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
        next_frame = m_latest_completed_frame;
    }
    for (; next_frame <= last_completed_frame; ++next_frame) {
        // is_frame_completed(next_frame) stays false while its handlers run
        // (the completed frame becomes visible after them).
        frame_completed(next_frame);
        const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
        m_latest_completed_frame = next_frame + 1;
    }
}

void Device_impl::drain_completion_handlers()
{
    const std::lock_guard<std::mutex> run_lock{m_completion_run_mutex};
    // A handler may add handlers; run until none is left.
    for (;;) {
        m_completion_handler_scratch.clear();
        {
            const std::lock_guard<std::mutex> lock{m_completion_handler_mutex};
            if (m_completion_handlers.empty()) {
                break;
            }
            std::swap(m_completion_handler_scratch, m_completion_handlers);
        }
        for (const Completion_handler& entry : m_completion_handler_scratch) {
            entry.callback(*this);
        }
    }
    m_completion_handler_scratch.clear();
}

void Device_impl::wait_for_frame_start(const uint64_t frame_id)
{
    ERHE_PROFILE_FUNCTION();

    // GPU frame bracket (step P0.3): refresh calibration and harvest
    // completed brackets non-blocking. May run while another thread still
    // records, submits and ends the previous frame, so nothing here reads
    // the frame-slot state (the started frame id is written under
    // m_frame_id_mutex, below); the calibration is shared with the
    // present-timing conversions under m_time_calibration_mutex and the
    // records are written through the (locked) Frame_time_recorder.
    update_gpu_calibration(frame_id);
    poll_frame_bracket_results();

    {
        const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
        m_started_frame_id = frame_id;
    }
}

auto Device_impl::acquire_frame_slot(const uint64_t frame_id) -> bool
{
    ERHE_PROFILE_FUNCTION();

    // Order rule: frames are acquired strictly in id order, and at most N
    // frames are open (frame_id - m_render_frame_id < N), so the slot of
    // frame_id is not held by an open frame.
    erhe::utility::Thread_roles::assert_main_thread();
    const uint64_t N = get_number_of_frames_in_flight();
    {
        // m_render_frame_id is the render role's; it may advance (end_frame
        // of the frame being rendered) while this reads it, which only
        // widens the window the checks allow.
        const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
        ERHE_VERIFY(frame_id == m_prepare_frame_id + 1);
        ERHE_VERIFY(frame_id >= m_render_frame_id);
        ERHE_VERIFY(frame_id - m_render_frame_id < N);
    }
    const size_t slot = get_frame_slot_index(frame_id);
    ERHE_VERIFY(m_frame_slots[slot].state == Device_frame_state::idle);

    // Host-reset this frame's bracket query pair. Keyed on the frame
    // id; the slot was last used by frame F - s_frame_bracket_ring,
    // retired long before the timeline wait below.
    if (m_frame_bracket_enabled) {
        ERHE_PROFILE_SCOPE("vkResetQueryPool");
        const std::size_t bracket_slot = static_cast<std::size_t>(frame_id % s_frame_bracket_ring);
        vkResetQueryPool(m_vulkan_device, m_frame_bracket_query_pools[bracket_slot], 0, s_frame_bracket_query_count);
        m_frame_bracket_frame_id[bracket_slot] = static_cast<std::int64_t>(frame_id);
        m_frame_bracket_has_gap [bracket_slot] = false;
        m_frame_bracket_begun    [slot] = false;
        m_frame_bracket_ended    [slot] = false;
        m_frame_bracket_gap_begun[slot] = false;
    }

    // Per-(frame_in_flight, thread) command pool reset, gated on the
    // device's timeline semaphore. update_frame_completion (called from
    // end_frame) signals m_vulkan_frame_end_semaphore at the id of the
    // frame it ends, so once the GPU reaches
    // value F-N the previous use of the slot we're about to enter
    // (frame F-N, slot S = F % N) has fully retired and its cbs +
    // implicit fences/semaphores can be recycled.
    //
    // For the first N frames the slot has never been used so nothing
    // needs waiting on; for F > N we wait until the timeline reports
    // F-N before clearing. The clear destroys each
    // Command_buffer wrapper, which in turn recycles its implicit
    // VkSemaphore / VkFence back to Device_sync_pool.
    if (frame_id > N) {
        ERHE_PROFILE_SCOPE("acquire_frame_slot: vkWaitSemaphores");
        const uint64_t wait_value = frame_id - N;
        const VkSemaphoreWaitInfo wait_info{
            .sType          = VK_STRUCTURE_TYPE_SEMAPHORE_WAIT_INFO,
            .pNext          = nullptr,
            .flags          = 0,
            .semaphoreCount = 1,
            .pSemaphores    = &m_vulkan_frame_end_semaphore,
            .pValues        = &wait_value,
        };
        const double semaphore_wait_begin = erhe::frame_pacing::Frame_time_recorder::now();
        const VkResult result = vkWaitSemaphores(m_vulkan_device, &wait_info, UINT64_MAX);
        m_device.get_frame_time_recorder().add(
            static_cast<std::int64_t>(frame_id),
            &erhe::frame_pacing::Frame_time_record::fence_wait_duration,
            erhe::frame_pacing::Frame_time_recorder::now() - semaphore_wait_begin
        );
        if (result != VK_SUCCESS) {
            log_context->critical(
                "vkWaitSemaphores() in acquire_frame_slot failed with {} {}",
                static_cast<int32_t>(result), c_str(result)
            );
            abort();
        }
    }

    auto& thread_pools = m_command_pools[slot];
    for (Per_thread_command_pool& thread_pool : thread_pools) {
        thread_pool.allocated_command_buffers.clear();
        if (thread_pool.command_pool != VK_NULL_HANDLE) {
            ERHE_PROFILE_SCOPE("acquire_frame_slot: vkResetCommandPool");
            const VkResult reset_result = vkResetCommandPool(m_vulkan_device, thread_pool.command_pool, 0);
            if (reset_result != VK_SUCCESS) {
                log_context->critical(
                    "vkResetCommandPool() in acquire_frame_slot failed with {} {}",
                    static_cast<int32_t>(reset_result), c_str(reset_result)
                );
                abort();
            }
        }
        // All handles are back in the initial state; hand them out
        // again from the start of vk_command_buffers.
        thread_pool.next_handle_index = 0;
    }
    reset_frame_end_command_pool(slot);
    reset_descriptor_pool(slot);

    // Read GPU timer results from the slice we are about to reuse. The
    // timeline-semaphore wait above has already guaranteed that this
    // slice's previous frame has finished on the GPU, so query results
    // are available. After reading, mark this slice for reset by the
    // first cb of the new frame; the slice is then refilled with this
    // frame's begin/end timestamps.
    if (m_gpu_timers_supported && (m_gpu_timer_query_pool != VK_NULL_HANDLE)) {
        // Snapshot the fired bitmap and check whether any timer wrote in
        // this slice the previous time it was used. If none, skip the
        // vkGetQueryPoolResults call entirely -- not just for performance
        // but because the slice may still be in the "never reset" state on
        // the first frame, where reading is undefined.
        std::array<bool, s_max_gpu_timers> fired_snapshot{};
        std::size_t fired_end     = 0; // one past the last slot that fired
        uint64_t slice_frame_id   = 0;
        {
            const std::lock_guard<std::mutex> lock{m_gpu_timer_mutex};
            slice_frame_id = m_gpu_timer_slice_frame_id[slot];
            std::array<bool, s_max_gpu_timers>& fired = m_gpu_timer_fired[slot];
            for (std::size_t i = 0; i < s_max_gpu_timers; ++i) {
                fired_snapshot[i] = fired[i];
                if (fired[i]) {
                    fired_end  = i + 1;
                    fired[i]   = false;
                }
            }
        }

        if (fired_end > 0) {
            ERHE_PROFILE_SCOPE("vkGetQueryPoolResults");
            const std::size_t slice_size = s_max_gpu_timers * 2;
            const std::size_t slice_base = slot * slice_size;

            // Two uint64_t per query: timestamp + availability. Reuses a
            // single buffer, sized for the whole slice.
            std::array<uint64_t, s_max_gpu_timers * 2 * 2> results{};
            const VkResult get_result = vkGetQueryPoolResults(
                m_vulkan_device,
                m_gpu_timer_query_pool,
                static_cast<uint32_t>(slice_base),
                static_cast<uint32_t>(fired_end * 2),
                sizeof(uint64_t) * 2 * 2 * fired_end,
                results.data(),
                sizeof(uint64_t) * 2,
                VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT
            );
            if ((get_result == VK_SUCCESS) || (get_result == VK_NOT_READY)) {
                for (std::size_t i = 0; i < fired_end; ++i) {
                    if (!fired_snapshot[i]) {
                        continue;
                    }
                    const uint64_t begin_ts    = results[(2 * i + 0) * 2 + 0];
                    const uint64_t begin_avail = results[(2 * i + 0) * 2 + 1];
                    const uint64_t end_ts      = results[(2 * i + 1) * 2 + 0];
                    const uint64_t end_avail   = results[(2 * i + 1) * 2 + 1];
                    if ((begin_avail == 0) || (end_avail == 0)) {
                        continue;
                    }
                    const uint64_t delta_ticks =
                        ((end_ts & m_gpu_timer_valid_mask) - (begin_ts & m_gpu_timer_valid_mask))
                        & m_gpu_timer_valid_mask;
                    const double   delta_ns    = static_cast<double>(delta_ticks) * m_gpu_timer_timestamp_period;
                    // Stored with the mutex held: the timer destructor
                    // unhooks the timer under the same mutex, so a timer
                    // being destroyed on another thread is never written.
                    const std::lock_guard<std::mutex> lock{m_gpu_timer_mutex};
                    Gpu_timer_impl* const timer = m_gpu_timer_by_index[i];
                    if (timer == nullptr) {
                        continue;
                    }
                    timer->store_last_result_ns(static_cast<uint64_t>(delta_ns), slice_frame_id);
                }
            }
        }

        const std::lock_guard<std::mutex> lock{m_gpu_timer_mutex};
        m_gpu_timer_reset_pending[slot] = true;
    }

    {
        const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
        m_prepare_frame_id = frame_id;
    }
    set_state(frame_id, Device_frame_state::waited, "acquire_frame_slot");
    return true;
}


auto Device_impl::begin_frame() -> bool
{
    ERHE_PROFILE_FUNCTION();

    erhe::utility::Thread_roles::assert_render_thread();
    // The legacy shim acts on the oldest open frame.
    const uint64_t frame_id = m_render_frame_id;
    const size_t   slot     = get_frame_slot_index(frame_id);
    ERHE_VERIFY(m_frame_slots[slot].state == Device_frame_state::waited);
    ERHE_VERIFY(m_frame_slots[slot].frame_id == frame_id);
    ERHE_VULKAN_SYNC_TRACE("[FRAME_BEGIN] frame_id={}", frame_id);

    // CPU slot begin fallback for callers whose record was evicted; the
    // normal frame path opened the record in Device::wait_for_frame_start
    // (do not wipe its wait stamps).
    erhe::frame_pacing::Frame_time_recorder& recorder = m_device.get_frame_time_recorder();
    if (!recorder.contains(static_cast<std::int64_t>(frame_id))) {
        recorder.begin_frame(static_cast<std::int64_t>(frame_id), erhe::frame_pacing::Frame_time_recorder::now());
    }

    // Open a device frame for recording with no swapchain involvement.
    // Open the slot's primary command buffer for recording, and flip state
    // (acquire_frame_slot reset the slot's descriptor pool). The caller may
    // then nest a swapchain frame via begin_swapchain_frame.

    // Open the slot's device command buffer. The slot must have been
    // primed exactly once before begin_frame: either by
    // Swapchain_impl::setup_frame (called from wait_swapchain_frame), or
    // by Device_impl::prime_device_frame_slot (the no-swapchain path used
    // for init and OpenXR ticks). Both routes call
    // ensure_device_frame_command_buffer for the same slot the device
    // will index here, so df.command_buffer is always non-null at this
    // point. The assert catches future regressions of the slot-priming
    // contract immediately, instead of letting cb=NULL propagate into
    // get_device_frame_command_buffer warnings tens of upload sites later.
    Device_frame_in_flight& df = m_device_submit_history[slot];
    ERHE_VERIFY(df.command_buffer != VK_NULL_HANDLE);
    const VkCommandBufferBeginInfo begin_info{
        .sType            = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .pNext            = nullptr,
        .flags            = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        .pInheritanceInfo = nullptr
    };

    {
        ERHE_PROFILE_SCOPE("vkBeginCommandBuffer");

        const VkResult result = vkBeginCommandBuffer(df.command_buffer, &begin_info);
        if (result != VK_SUCCESS) {
            log_context->critical(
                "vkBeginCommandBuffer() failed with {} {}",
                static_cast<int32_t>(result), c_str(result)
            );
            abort();
        }
    }

    set_state(frame_id, Device_frame_state::recording, "begin_frame");
    return true;
}

auto Device_impl::begin_frame(const Frame_begin_info& frame_begin_info) -> bool
{
    // Legacy compat: used to combine device-frame open with the
    // swapchain-frame open. begin_swapchain_frame moved to
    // Command_buffer::begin_swapchain, so the swapchain side is no
    // longer engaged here -- callers wanting the swapchain part must
    // call command_buffer.begin_swapchain(...) explicitly. This body
    // keeps compiling so hello_swap can iterate to the new pattern.
    static_cast<void>(frame_begin_info);
    return begin_frame();
}

auto Device_impl::end_frame() -> bool
{
    return end_frame(m_render_frame_id);
}

auto Device_impl::end_frame(const uint64_t frame_id) -> bool
{
    ERHE_PROFILE_FUNCTION();

    // CONTRACT: end_frame ends the oldest open frame. That is its ONLY job.
    //
    // It submits no caller command buffer and presents no swapchain
    // image; the only GPU work it may issue is the device-owned frame-end cb
    // (the frame bracket end timestamp, when the bracket is running and the
    // frame's presenting submit did not carry it) in the submit that signals
    // the device timeline semaphore in update_frame_completion. Callers must
    // have already submitted every cb they
    // recorded via Device::submit_command_buffers (which presents
    // implicitly when a cb engaged a swapchain via begin_swapchain).
    //
    // Mechanics: update_frame_completion() submits a vkQueueSubmit2 (the
    // frame-end cb or nothing) that signals m_vulkan_frame_end_semaphore at
    // frame_id, then advances m_render_frame_id. The acquire_frame_slot()
    // of frame_id + N consults the timeline semaphore at value frame_id to
    // gate per-(frame_in_flight, thread_slot) command-pool reset.
    erhe::utility::Thread_roles::assert_render_thread();
    ERHE_VERIFY(frame_id == m_render_frame_id);
    const Device_frame_slot& slot = m_frame_slots[get_frame_slot_index(frame_id)];
    ERHE_VERIFY(slot.frame_id == frame_id);
    ERHE_VERIFY(
        (slot.state == Device_frame_state::in_swapchain_frame) ||
        (slot.state == Device_frame_state::recording) ||
        (slot.state == Device_frame_state::waited)
    );

    m_device.get_frame_time_recorder().set(
        static_cast<std::int64_t>(frame_id),
        &erhe::frame_pacing::Frame_time_record::cpu_slot_end,
        erhe::frame_pacing::Frame_time_recorder::now()
    );
    if (frame_id == 240) {
        // One-shot sanity line for the frame time records (P0.2 acceptance).
        erhe::frame_pacing::Frame_time_record sample{};
        if (m_device.get_frame_time_recorder().get(238, sample)) {
            log_debug->info(
                "frame time record sample (frame 238): cpu_slot_span={:.3f} ms cpu_service={:.3f} ms fence_wait={:.3f} ms acquire={:.3f} ms submit={} present_request={} gpu_span={:.3f} ms gpu_end_to_present={:.3f} ms",
                sample.cpu_slot_span() * 1000.0,
                sample.cpu_service_time() * 1000.0,
                sample.fence_wait_duration * 1000.0,
                (sample.acquire_end > sample.acquire_begin) ? (sample.acquire_end - sample.acquire_begin) * 1000.0 : 0.0,
                sample.submit_time > 0.0,
                sample.present_request_time > 0.0,
                (sample.gpu_frame_end > sample.gpu_frame_begin) ? (sample.gpu_frame_end - sample.gpu_frame_begin) * 1000.0 : 0.0,
                ((sample.achieved_present_time > 0.0) && (sample.gpu_frame_end > 0.0)) ? (sample.achieved_present_time - sample.gpu_frame_end) * 1000.0 : 0.0
            );
        }
    }
    update_frame_completion(frame_id);

    ERHE_VULKAN_SYNC_TRACE("[FRAME_END] frame_id={}", frame_id);
    set_state(frame_id, Device_frame_state::idle, "end_frame");
    return true;
}

auto Device_impl::end_frame(const Frame_end_info& frame_end_info) -> bool
{
    // Legacy compat overload. The Frame_end_info argument used to carry
    // the predicted-display-time / present-mode hints into
    // Swapchain_impl::end_frame, but presentation has moved into
    // Device::submit_command_buffers (driven by Command_buffer::begin_swapchain).
    // The argument is now ignored; both overloads have identical
    // behaviour: end the oldest open frame. This overload is kept only so
    // existing call sites compile while they migrate to the no-args form.
    static_cast<void>(frame_end_info);
    return end_frame();
}


auto Device_impl::recreate_surface_for_new_window() -> bool
{
    if (!m_surface) {
        log_context->warn("Device_impl::recreate_surface_for_new_window(): no surface");
        return false;
    }
    return m_surface->get_impl().recreate_for_new_window();
}

void Device_impl::wait_idle()
{
    // m_render_frame_id is the oldest open frame (or the next one); frames
    // strictly less than it have ended (their final submit, the timeline
    // signal, is queued). Read before the wait: a frame the other role
    // ends during the wait may still be running on the GPU after it.
    uint64_t render_frame_id  = 0;
    bool     any_frame_open   = false;
    {
        const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
        render_frame_id = m_render_frame_id;
        any_frame_open  = (m_prepare_frame_id >= m_render_frame_id);
    }

    const VkResult result = device_wait_idle();
    if (result != VK_SUCCESS) {
        log_context->error(
            "vkDeviceWaitIdle() failed with {} {}",
            static_cast<int32_t>(result), c_str(result)
        );
        report_device_fault("wait_idle vkDeviceWaitIdle");
    }

    // Every frame ended before the wait is complete on the GPU: retire them
    // so ring buffers recycle and completion handlers fire.
    // update_frame_completion() advances the same way as the GPU timeline
    // semaphore reports completion; here everything up to the latest ended
    // frame is forced.
    if (render_frame_id > 0) {
        complete_frames_through(render_frame_id - 1);
    }

    // With no frame open, anything left in m_completion_handlers is for a
    // frame that never ended - drain it too so staging buffers etc. are
    // released. With a frame open its handlers stay: its command buffers
    // may still be recording and its uploads may not be submitted yet.
    if (!any_frame_open) {
        drain_completion_handlers();
    }
}

auto Device_impl::device_wait_idle() -> VkResult
{
    const std::lock_guard<std::mutex> queue_lock{m_queue_mutex};
    return vkDeviceWaitIdle(m_vulkan_device);
}

auto Device_impl::get_queue_mutex() -> std::mutex&
{
    return m_queue_mutex;
}

auto Device_impl::is_in_swapchain_frame() const -> bool
{
    return m_frame_slots[get_frame_slot_index(m_render_frame_id)].state == Device_frame_state::in_swapchain_frame;
}

void Device_impl::update_frame_completion(const uint64_t frame_id)
{
    ERHE_PROFILE_FUNCTION();

    VkResult result = VK_SUCCESS;

    // The frame's final submit: the timeline signal, plus the frame-end cb
    // carrying the frame bracket end timestamp when the bracket is running
    // and no presenting submit of this frame carried it already (hidden
    // ticks, OpenXR frames, the init pump). Being last on the queue, its
    // bottom-of-pipe timestamp lands after every earlier submit of the frame.
    const VkCommandBuffer frame_end_command_buffer = record_frame_bracket_end(frame_id);
    const VkCommandBufferSubmitInfo frame_end_command_buffer_info{
        .sType         = VK_STRUCTURE_TYPE_COMMAND_BUFFER_SUBMIT_INFO,
        .pNext         = nullptr,
        .commandBuffer = frame_end_command_buffer,
        .deviceMask    = 0,
    };
    const bool has_frame_end_command_buffer = (frame_end_command_buffer != VK_NULL_HANDLE);
    const VkSemaphoreSubmitInfo signal_semaphore_info{
        .sType       = VK_STRUCTURE_TYPE_SEMAPHORE_SUBMIT_INFO,
        .pNext       = nullptr,
        .semaphore   = m_vulkan_frame_end_semaphore,
        .value       = frame_id,
        .stageMask   = VK_PIPELINE_STAGE_2_ALL_COMMANDS_BIT,
        .deviceIndex = 0,
    };
    const VkSubmitInfo2 submit_info{
        .sType                    = VK_STRUCTURE_TYPE_SUBMIT_INFO_2,
        .pNext                    = nullptr,
        .flags                    = 0,
        .waitSemaphoreInfoCount   = 0,
        .pWaitSemaphoreInfos      = nullptr,
        .commandBufferInfoCount   = has_frame_end_command_buffer ? 1u : 0u,
        .pCommandBufferInfos      = has_frame_end_command_buffer ? &frame_end_command_buffer_info : nullptr,
        .signalSemaphoreInfoCount = 1,
        .pSignalSemaphoreInfos    = &signal_semaphore_info,
    };
    // Swapchain_impl::setup_frame's slot fence rides on this submit, so it signals
    // also when the frame acquired no image and presented nothing.
    Device_frame_in_flight& device_frame = m_device_submit_history[get_frame_slot_index(frame_id)];
    VkFence                 submit_fence = VK_NULL_HANDLE;
    if (device_frame.submit_fence_unsubmitted) {
        submit_fence                          = device_frame.submit_fence;
        device_frame.submit_fence_unsubmitted = false;
    }
    ERHE_VULKAN_TRACE("vkQueueSubmit2() end of frame timeline semaphore @ frame id = {}", frame_id);
    {
        ERHE_PROFILE_SCOPE("vkQueueSubmit2");
        const std::lock_guard<std::mutex> queue_lock{m_queue_mutex};
        result = vkQueueSubmit2(m_vulkan_graphics_queue, 1, &submit_info, submit_fence);
        if (result != VK_SUCCESS) {
            log_context->critical("vkQueueSubmit2() failed with {} {}", static_cast<int32_t>(result), c_str(result));
            report_device_fault("end_frame vkQueueSubmit2");
            abort();
        }
    }

    ERHE_VERIFY(frame_id == m_render_frame_id);
    {
        const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
        ++m_render_frame_id;
    }
    ERHE_VULKAN_SYNC_TRACE(
        "[FRAME_INDEX] render frame advanced to {} (slot now {})",
        m_render_frame_id,
        get_frame_slot_index(m_render_frame_id)
    );

    uint64_t latest_completed_frame{0};
    {
        ERHE_PROFILE_SCOPE("vkGetSemaphoreCounterValue");
        result = vkGetSemaphoreCounterValue(m_vulkan_device, m_vulkan_frame_end_semaphore, &latest_completed_frame);
    }
    if (result != VK_SUCCESS) {
        log_context->error("vkGetSemaphoreCounterValue() failed with {} {}", static_cast<int32_t>(result), c_str(result));
    } else {
        complete_frames_through(latest_completed_frame);
    }
}

auto Device_impl::allocate_ring_buffer_entry(
    Buffer_target     buffer_target,
    Ring_buffer_usage ring_buffer_usage,
    std::size_t       byte_count
) -> Ring_buffer_range
{
    ERHE_PROFILE_FUNCTION();

    const std::size_t required_alignment = erhe::utility::next_power_of_two_16bit(get_buffer_alignment(buffer_target));
    return m_ring_buffer_pool.allocate(required_alignment, ring_buffer_usage, byte_count);
}

auto Device_impl::allocate_upload_staging(
    const Buffer_target buffer_target,
    const std::size_t   byte_count,
    const std::size_t   capacity_byte_count
) -> Ring_buffer_range
{
    const std::size_t required_alignment = erhe::utility::next_power_of_two_16bit(get_buffer_alignment(buffer_target));
    return m_ring_buffer_pool.allocate_upload_staging(required_alignment, byte_count, capacity_byte_count);
}

auto Device_impl::get_upload_staging_usage() const -> Upload_staging_usage
{
    return m_ring_buffer_pool.get_upload_staging_usage();
}

auto Device_impl::get_format_properties(erhe::dataformat::Format format) const -> Format_properties
{
    //ERHE_FATAL("Not implemented");
    const VkFormat vulkan_format = to_vulkan(format);
    VkFormatProperties2 vulkan_properties{
        .sType            = VK_STRUCTURE_TYPE_FORMAT_PROPERTIES_2,
        .pNext            = nullptr,
        .formatProperties = {}
    };
    vkGetPhysicalDeviceFormatProperties2(m_vulkan_physical_device, vulkan_format, &vulkan_properties);
    //const VkFormatFeatureFlags supported =
    //    VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT |
    using namespace erhe::utility;
    const uint32_t features = vulkan_properties.formatProperties.optimalTilingFeatures;

    Format_properties result{
        .supported          = erhe::utility::test_bit_set(features, static_cast<uint32_t>(VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)),
        .color_renderable   = erhe::utility::test_bit_set(features, static_cast<uint32_t>(VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT)),
        .depth_renderable   = erhe::utility::test_bit_set(features, static_cast<uint32_t>(VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) && (erhe::dataformat::get_depth_size_bits(format) > 0),
        .stencil_renderable = erhe::utility::test_bit_set(features, static_cast<uint32_t>(VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) && (erhe::dataformat::get_stencil_size_bits(format) > 0),
        .filter             = erhe::utility::test_bit_set(features, static_cast<uint32_t>(VK_FORMAT_FEATURE_SAMPLED_IMAGE_FILTER_LINEAR_BIT)),
        .framebuffer_blend  = erhe::utility::test_bit_set(features, static_cast<uint32_t>(VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BLEND_BIT)),
        .red_size           = static_cast<int>(erhe::dataformat::get_red_size_bits    (format)),
        .green_size         = static_cast<int>(erhe::dataformat::get_green_size_bits  (format)),
        .blue_size          = static_cast<int>(erhe::dataformat::get_blue_size_bits   (format)),
        .alpha_size         = static_cast<int>(erhe::dataformat::get_alpha_size_bits  (format)),
        .depth_size         = static_cast<int>(erhe::dataformat::get_depth_size_bits  (format)),
        .stencil_size       = static_cast<int>(erhe::dataformat::get_stencil_size_bits(format))
    };

    // Query image format properties for 2D array limits and sample counts.
    // Only probe with vkGetPhysicalDeviceImageFormatProperties2 if the format
    // actually supports the requested usage according to the format features
    // we just queried -- otherwise the call returns VK_ERROR_FORMAT_NOT_SUPPORTED
    // and the validation layer flags it as a best-practices error.
    const bool is_depth = erhe::dataformat::get_depth_size_bits(format) > 0;
    const VkImageUsageFlags usage = is_depth
        ? (VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT)
        : (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT);

    const bool attachment_supported = is_depth
        ? (result.depth_renderable || result.stencil_renderable)
        : result.color_renderable;
    if (!result.supported || !attachment_supported) {
        return result;
    }

    const VkPhysicalDeviceImageFormatInfo2 image_format_info{
        .sType  = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
        .pNext  = nullptr,
        .format = vulkan_format,
        .type   = VK_IMAGE_TYPE_2D,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage  = usage,
        .flags  = 0
    };

    VkImageFormatProperties2 image_format_properties{
        .sType             = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,
        .pNext             = nullptr,
        .imageFormatProperties = {}
    };

    VkResult image_result = vkGetPhysicalDeviceImageFormatProperties2(
        m_vulkan_physical_device, &image_format_info, &image_format_properties
    );
    if (image_result == VK_SUCCESS) {
        const VkImageFormatProperties& p = image_format_properties.imageFormatProperties;
        result.texture_2d_array_max_width  = static_cast<int>(p.maxExtent.width);
        result.texture_2d_array_max_height = static_cast<int>(p.maxExtent.height);
        result.texture_2d_array_max_layers = static_cast<int>(p.maxArrayLayers);

        for (int bit = 0; bit < 7; ++bit) {
            if (p.sampleCounts & (1u << bit)) {
                result.texture_2d_sample_counts.push_back(1 << bit);
            }
        }
    }

    return result;
}

auto Device_impl::probe_image_format_support(
    const erhe::dataformat::Format format,
    const uint64_t                 usage_mask
) const -> bool
{
    const VkFormat          vk_format = to_vulkan(format);
    const VkImageUsageFlags vk_usage  = get_vulkan_image_usage_flags(usage_mask);
    if ((vk_format == VK_FORMAT_UNDEFINED) || (vk_usage == 0)) {
        return false;
    }

    const VkPhysicalDeviceImageFormatInfo2 image_format_info{
        .sType  = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_IMAGE_FORMAT_INFO_2,
        .pNext  = nullptr,
        .format = vk_format,
        .type   = VK_IMAGE_TYPE_2D,
        .tiling = VK_IMAGE_TILING_OPTIMAL,
        .usage  = vk_usage,
        .flags  = 0
    };

    VkImageFormatProperties2 image_format_properties{
        .sType                 = VK_STRUCTURE_TYPE_IMAGE_FORMAT_PROPERTIES_2,
        .pNext                 = nullptr,
        .imageFormatProperties = {}
    };

    const VkResult image_result = vkGetPhysicalDeviceImageFormatProperties2(
        m_vulkan_physical_device, &image_format_info, &image_format_properties
    );
    return image_result == VK_SUCCESS;
}

auto Device_impl::get_memory_budget() const -> Memory_budget
{
    Memory_budget result{};
    if (m_vma_allocator == nullptr) {
        return result;
    }
    const VkPhysicalDeviceMemoryProperties* memory_properties{nullptr};
    vmaGetMemoryProperties(m_vma_allocator, &memory_properties);
    if (memory_properties == nullptr) {
        return result;
    }
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
    vmaGetHeapBudgets(m_vma_allocator, budgets.data());
    // The device-address allocator (ray tracing buffers) draws from the same
    // heaps. With VK_EXT_memory_budget each allocator's usage is the
    // driver-reported usage of the whole process (plus the allocator's own
    // blocks since the last budget fetch), so adding the two would count the
    // process twice: the main allocator's figure stands alone. Without the
    // extension usage is each allocator's own estimate and the two add up.
    // budget is the driver's per-heap ceiling, identical in both. Block and
    // allocation bytes are each allocator's own and always add up.
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> device_address_budgets{};
    if (m_vma_device_address_allocator != VK_NULL_HANDLE) {
        vmaGetHeapBudgets(m_vma_device_address_allocator, device_address_budgets.data());
    }
    const bool driver_reported_usage = m_device_extensions.m_VK_EXT_memory_budget;
    for (uint32_t heap = 0; heap < memory_properties->memoryHeapCount; ++heap) {
        if ((memory_properties->memoryHeaps[heap].flags & VK_MEMORY_HEAP_DEVICE_LOCAL_BIT) == 0) {
            continue;
        }
        result.device_local_budget += budgets[heap].budget;
        result.device_local_usage  += budgets[heap].usage;
        if (!driver_reported_usage) {
            result.device_local_usage += device_address_budgets[heap].usage;
        }
        result.device_local_block_bytes      += budgets[heap].statistics.blockBytes      + device_address_budgets[heap].statistics.blockBytes;
        result.device_local_allocation_bytes += budgets[heap].statistics.allocationBytes + device_address_budgets[heap].statistics.allocationBytes;
    }
    return result;
}

void Device_impl::log_memory_state_at_allocation_failure() const
{
    if (m_vma_allocator == nullptr) {
        return;
    }
    const VkPhysicalDeviceMemoryProperties* memory_properties{nullptr};
    vmaGetMemoryProperties(m_vma_allocator, &memory_properties);
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> budgets{};
    vmaGetHeapBudgets(m_vma_allocator, budgets.data());
    std::array<VmaBudget, VK_MAX_MEMORY_HEAPS> device_address_budgets{};
    if (m_vma_device_address_allocator != VK_NULL_HANDLE) {
        vmaGetHeapBudgets(m_vma_device_address_allocator, device_address_budgets.data());
    }
    const uint32_t heap_count = (memory_properties != nullptr) ? memory_properties->memoryHeapCount : 0;
    for (uint32_t heap = 0; heap < heap_count; ++heap) {
        const uint64_t accounted =
            budgets[heap].statistics.blockBytes + device_address_budgets[heap].statistics.blockBytes;
        log_vulkan->error(
            "Heap {} (size {}): budget {}, process usage {} (driver-reported: {}); "
            "main allocator blocks {} / allocations {}; device-address allocator blocks {} / allocations {}; "
            "usage outside both allocators {}",
            heap,
            memory_properties->memoryHeaps[heap].size,
            budgets[heap].budget,
            budgets[heap].usage,
            m_device_extensions.m_VK_EXT_memory_budget ? "yes" : "no",
            budgets[heap].statistics.blockBytes,
            budgets[heap].statistics.allocationBytes,
            device_address_budgets[heap].statistics.blockBytes,
            device_address_budgets[heap].statistics.allocationBytes,
            (budgets[heap].usage > accounted) ? (budgets[heap].usage - accounted) : uint64_t{0}
        );
    }
    const auto log_stats = [](VmaAllocator allocator, const char* name) {
        char* stats_string = nullptr;
        vmaBuildStatsString(allocator, &stats_string, VK_TRUE);
        if (stats_string != nullptr) {
            log_vulkan->error("VMA stats of the {} allocator:\n{}", name, stats_string);
            vmaFreeStatsString(allocator, stats_string);
        }
    };
    log_stats(m_vma_allocator, "main");
    if (m_vma_device_address_allocator != VK_NULL_HANDLE) {
        log_stats(m_vma_device_address_allocator, "device-address");
    }
}

auto Device_impl::get_supported_depth_stencil_formats() const -> std::vector<erhe::dataformat::Format>
{
    std::vector<erhe::dataformat::Format> result;
    // Query common depth/stencil formats for support
    const std::vector<erhe::dataformat::Format> candidates = {
        erhe::dataformat::Format::format_d32_sfloat,
        erhe::dataformat::Format::format_d32_sfloat_s8_uint,
        erhe::dataformat::Format::format_d24_unorm_s8_uint,
        erhe::dataformat::Format::format_d16_unorm,
    };
    for (erhe::dataformat::Format candidate : candidates) {
        Format_properties properties = get_format_properties(candidate);
        if (properties.depth_renderable || properties.stencil_renderable) {
            result.push_back(candidate);
        }
    }
    return result;
}

void Device_impl::sort_depth_stencil_formats(std::vector<erhe::dataformat::Format>& formats, unsigned int sort_flags, int requested_sample_count) const
{
    // Simple sort: prefer depth+stencil over depth-only, prefer higher precision
    static_cast<void>(sort_flags);
    static_cast<void>(requested_sample_count);
    std::sort(formats.begin(), formats.end(), [](erhe::dataformat::Format a, erhe::dataformat::Format b) {
        int a_depth   = static_cast<int>(erhe::dataformat::get_depth_size_bits(a));
        int b_depth   = static_cast<int>(erhe::dataformat::get_depth_size_bits(b));
        int a_stencil = static_cast<int>(erhe::dataformat::get_stencil_size_bits(a));
        int b_stencil = static_cast<int>(erhe::dataformat::get_stencil_size_bits(b));
        int a_score   = a_depth + a_stencil;
        int b_score   = b_depth + b_stencil;
        return a_score > b_score;
    });
}

auto Device_impl::choose_depth_stencil_format(const std::vector<erhe::dataformat::Format>& formats) const -> erhe::dataformat::Format
{
    if (formats.empty()) {
        return erhe::dataformat::Format::format_d32_sfloat;
    }
    return formats.front();
}

auto Device_impl::choose_depth_stencil_format(unsigned int sort_flags, int requested_sample_count) const -> erhe::dataformat::Format
{
    std::vector<erhe::dataformat::Format> formats = get_supported_depth_stencil_formats();
    sort_depth_stencil_formats(formats, sort_flags, requested_sample_count);
    return choose_depth_stencil_format(formats);
}

void Device_impl::start_frame_capture()
{
    RENDERDOC_API_1_7_0* api = static_cast<RENDERDOC_API_1_7_0*>(erhe::window::get_renderdoc_api());
    if (api == nullptr) {
        return;
    }
    RENDERDOC_DevicePointer device = RENDERDOC_DEVICEPOINTER_FROM_VKINSTANCE(m_vulkan_instance);
    api->StartFrameCapture(device, nullptr);
    log_context->info("RenderDoc: StartFrameCapture()");
}

void Device_impl::end_frame_capture()
{
    RENDERDOC_API_1_7_0* api = static_cast<RENDERDOC_API_1_7_0*>(erhe::window::get_renderdoc_api());
    if (api == nullptr) {
        return;
    }
    RENDERDOC_DevicePointer device = RENDERDOC_DEVICEPOINTER_FROM_VKINSTANCE(m_vulkan_instance);
    uint32_t result = api->EndFrameCapture(device, nullptr);
    if (result == 0) {
        log_context->warn("RenderDoc: EndFrameCapture() failed");
        return;
    }
    if (api->IsTargetControlConnected()) {
        api->ShowReplayUI();
    } else {
        api->LaunchReplayUI(1, nullptr);
    }
}

auto Device_impl::make_blit_command_encoder(Command_buffer& command_buffer) -> Blit_command_encoder
{
    return Blit_command_encoder{m_device, command_buffer};
}

auto Device_impl::make_compute_command_encoder(Command_buffer& command_buffer) -> Compute_command_encoder
{
    return Compute_command_encoder{m_device, command_buffer};
}

auto Device_impl::make_render_command_encoder(Command_buffer& command_buffer) -> Render_command_encoder
{
    return Render_command_encoder{m_device, command_buffer};
}

void Device_impl::set_debug_label(const VkObjectType object_type, const uint64_t object_handle, const char* label)
{
    if (!m_instance_extensions.m_VK_EXT_debug_utils) {
        return;
    }
    const VkDebugUtilsObjectNameInfoEXT name_info{
        .sType        = VK_STRUCTURE_TYPE_DEBUG_UTILS_OBJECT_NAME_INFO_EXT,
        .pNext        = nullptr,
        .objectType   = object_type,
        .objectHandle = object_handle,
        .pObjectName  = label
    };
    VkResult result = vkSetDebugUtilsObjectNameEXT(m_vulkan_device, &name_info);
    if (result != VK_SUCCESS) {
        log_debug->warn(
            "vkSetDebugUtilsObjectNameEXT() failed with {} {}",
            static_cast<int32_t>(result),
            c_str(result)
        );
    }
}

void Device_impl::set_debug_label(const VkObjectType object_type, const uint64_t object_handle, const std::string& label)
{
    set_debug_label(object_type, object_handle, label.c_str());
}

// Active render pass tracking
Device_impl* Device_impl::s_device_impl{nullptr};

auto Device_impl::get_device_impl() -> Device_impl*
{
    return s_device_impl;
}

auto Device_impl::get_sync_pool() -> Device_sync_pool&
{
    return *m_sync_pool;
}

auto Device_impl::get_command_buffer(unsigned int thread_slot) -> Command_buffer&
{
    ERHE_VERIFY(thread_slot < s_number_of_thread_slots);
    // The calling role records only into the frame it works on, and only
    // while that frame is open: its slot is waited or recording and held
    // by that frame (doc/erhe/graphics.md "Frame lifecycle").
    const uint64_t           frame_id   = get_frame_index();
    const size_t             frame_slot = get_frame_slot_index(frame_id);
    const Device_frame_slot& slot_state = m_frame_slots[frame_slot];
    if (
        (slot_state.frame_id != frame_id) ||
        (
            (slot_state.state != Device_frame_state::waited) &&
            (slot_state.state != Device_frame_state::recording) &&
            (slot_state.state != Device_frame_state::in_swapchain_frame)
        )
    ) {
        ERHE_FATAL(
            "get_command_buffer(%u): frame %llu is not open (slot %zu state %s, holds frame %llu)",
            thread_slot,
            static_cast<unsigned long long>(frame_id),
            frame_slot,
            c_str(slot_state.state),
            static_cast<unsigned long long>(slot_state.frame_id)
        );
    }
    Per_thread_command_pool& pool = m_command_pools[frame_slot][thread_slot];
    ERHE_VERIFY(pool.command_pool != VK_NULL_HANDLE);

    // Reuse a handle recycled by the slot's vkResetCommandPool() when one
    // is available; allocate (and label) a new one only when this cycle
    // needs more cbs than any previous cycle of this pool. Allocating a
    // fresh handle every frame would accumulate cbs in the pool forever:
    // pool reset returns cbs to the initial state but never frees them.
    VkCommandBuffer vk_command_buffer{VK_NULL_HANDLE};
    const std::size_t handle_index = pool.next_handle_index;
    if (handle_index < pool.vk_command_buffers.size()) {
        vk_command_buffer = pool.vk_command_buffers[handle_index];
    } else {
        const VkCommandBufferAllocateInfo allocate_info{
            .sType              = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO,
            .pNext              = nullptr,
            .commandPool        = pool.command_pool,
            .level              = VK_COMMAND_BUFFER_LEVEL_PRIMARY,
            .commandBufferCount = 1
        };
        const VkResult result = vkAllocateCommandBuffers(m_vulkan_device, &allocate_info, &vk_command_buffer);
        if (result != VK_SUCCESS) {
            log_context->critical(
                "vkAllocateCommandBuffers() failed with {} {}",
                static_cast<int32_t>(result), c_str(result)
            );
            abort();
        }
        set_debug_label(
            VK_OBJECT_TYPE_COMMAND_BUFFER,
            reinterpret_cast<uint64_t>(vk_command_buffer),
            fmt::format("Device cb (frame_slot={}, thread_slot={}, handle_index={})", frame_slot, thread_slot, handle_index).c_str()
        );
        pool.vk_command_buffers.push_back(vk_command_buffer);
    }
    ++pool.next_handle_index;

    auto label = erhe::utility::Debug_label{
        fmt::format("Device cb (frame_slot={}, thread_slot={}, handle_index={})", frame_slot, thread_slot, handle_index)
    };

    auto command_buffer = std::make_unique<Command_buffer>(m_device, label);
    command_buffer->get_impl().set_vulkan_command_buffer(vk_command_buffer);
    command_buffer->get_impl().set_frame_id(frame_id);

    // Implicit per-cb sync primitives, owned for the lifetime of the
    // wrapper (until the per-thread pool is reset on the next frame
    // cycle). Recycled in Command_buffer_impl::~Command_buffer_impl.
    const VkSemaphore implicit_semaphore = m_sync_pool->get_semaphore();
    const VkFence     implicit_fence     = m_sync_pool->get_fence();
    set_debug_label(
        VK_OBJECT_TYPE_SEMAPHORE,
        reinterpret_cast<uint64_t>(implicit_semaphore),
        fmt::format("Cb implicit semaphore (frame_slot={}, thread_slot={})", frame_slot, thread_slot).c_str()
    );
    set_debug_label(
        VK_OBJECT_TYPE_FENCE,
        reinterpret_cast<uint64_t>(implicit_fence),
        fmt::format("Cb implicit fence (frame_slot={}, thread_slot={})", frame_slot, thread_slot).c_str()
    );
    command_buffer->get_impl().set_implicit_sync(implicit_semaphore, implicit_fence);

    pool.allocated_command_buffers.push_back(std::move(command_buffer));
    return *pool.allocated_command_buffers.back();
}

auto Device_impl::get_number_of_frames_in_flight() const -> size_t
{
    return s_number_of_frames_in_flight;
}

auto Device_impl::get_frame_index() const -> uint64_t
{
    return erhe::utility::Thread_roles::is_render_role() ? m_render_frame_id : get_prepare_frame_id();
}

auto Device_impl::is_frame_completed(const uint64_t frame) const -> bool
{
    // m_latest_completed_frame is one past the last frame the GPU has
    // retired: complete_frames_through() (update_frame_completion() and
    // wait_idle()) leaves it at completed + 1.
    const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
    return frame < m_latest_completed_frame;
}

auto Device_impl::get_debug_state() const -> Device_debug_state
{
    Device_debug_state state{};
    {
        const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
        state.oldest_open_frame_id  = m_render_frame_id;
        state.open_frame_count      = (m_prepare_frame_id >= m_render_frame_id) ? (m_prepare_frame_id - m_render_frame_id + 1) : 0;
        state.unretired_frame_count = (m_render_frame_id > m_latest_completed_frame) ? (m_render_frame_id - m_latest_completed_frame) : 0;
    }
    {
        const std::lock_guard<std::mutex> lock{m_completion_handler_mutex};
        state.completion_handler_count = m_completion_handlers.size();
    }
    const Ring_buffer_pool_usage ring_buffer_usage = m_ring_buffer_pool.get_usage();
    state.ring_buffer_count        = ring_buffer_usage.buffer_count;
    state.busy_ring_buffer_count   = ring_buffer_usage.busy_buffer_count;
    state.ring_buffer_bytes_in_use = ring_buffer_usage.bytes_in_use;
    state.ring_buffer_capacity_bytes = ring_buffer_usage.capacity_bytes;
    return state;
}

auto Device_impl::is_frame_ended(const uint64_t frame) const -> bool
{
    // m_render_frame_id is the oldest open frame (or the next one to be
    // acquired): every frame before it has ended.
    const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
    return frame < m_render_frame_id;
}

auto Device_impl::are_gpu_timers_supported() const -> bool
{
    return m_gpu_timers_supported;
}

auto Device_impl::get_gpu_timer_timestamp_period() const -> double
{
    return m_gpu_timer_timestamp_period;
}

auto Device_impl::allocate_gpu_timer_slot(Gpu_timer_impl* timer) -> int
{
    const std::lock_guard<std::mutex> lock{m_gpu_timer_mutex};
    for (std::size_t i = 0; i < s_max_gpu_timers; ++i) {
        if (!m_gpu_timer_slot_used[i]) {
            m_gpu_timer_slot_used[i] = true;
            m_gpu_timer_by_index[i]  = timer;
            return static_cast<int>(i);
        }
    }
    log_context->warn(
        "GPU timer slot pool exhausted (limit {}); subsequent timer is inert",
        s_max_gpu_timers
    );
    return -1;
}

void Device_impl::retire_gpu_timer_slot(const int slot)
{
    if ((slot < 0) || (static_cast<std::size_t>(slot) >= s_max_gpu_timers)) {
        return;
    }
    {
        // Unhook the timer at once: acquire_frame_slot stores no result into
        // it after this.
        const std::lock_guard<std::mutex> lock{m_gpu_timer_mutex};
        m_gpu_timer_by_index[static_cast<std::size_t>(slot)] = nullptr;
    }
    // The slot stays in use until the frame current now completes: a
    // command buffer of this frame (or of the other role's older frame) may
    // have recorded timestamps into it, which a new timer given the slot
    // must not see.
    add_completion_handler(
        [slot](Device_impl& device_impl) {
            device_impl.release_gpu_timer_slot(slot);
        }
    );
}

void Device_impl::release_gpu_timer_slot(int slot)
{
    if (slot < 0) {
        return;
    }
    const std::lock_guard<std::mutex> lock{m_gpu_timer_mutex};
    const std::size_t index = static_cast<std::size_t>(slot);
    if (index >= s_max_gpu_timers) {
        return;
    }
    m_gpu_timer_slot_used[index] = false;
    m_gpu_timer_by_index[index]  = nullptr;
    for (std::array<bool, s_max_gpu_timers>& fired : m_gpu_timer_fired) {
        fired[index] = false;
    }
}

void Device_impl::record_gpu_timer_begin_query(VkCommandBuffer cb, const uint64_t frame_id, int slot)
{
    if ((slot < 0) || !m_gpu_timers_supported || (m_gpu_timer_query_pool == VK_NULL_HANDLE)) {
        return;
    }
    const std::size_t in_flight = get_frame_slot_index(frame_id);
    const std::size_t index     = static_cast<std::size_t>(slot);
    const std::size_t slice_size = s_max_gpu_timers * 2;
    const std::size_t query_idx  = in_flight * slice_size + index * 2;
    {
        const std::lock_guard<std::mutex> lock{m_gpu_timer_mutex};
        m_gpu_timer_fired[in_flight][index]  = true;
        m_gpu_timer_slice_frame_id[in_flight] = frame_id;
    }
    vkCmdWriteTimestamp(
        cb,
        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        m_gpu_timer_query_pool,
        static_cast<uint32_t>(query_idx)
    );
}

void Device_impl::record_gpu_timer_end_query(VkCommandBuffer cb, const uint64_t frame_id, int slot)
{
    if ((slot < 0) || !m_gpu_timers_supported || (m_gpu_timer_query_pool == VK_NULL_HANDLE)) {
        return;
    }
    const std::size_t in_flight = get_frame_slot_index(frame_id);
    const std::size_t index     = static_cast<std::size_t>(slot);
    const std::size_t slice_size = s_max_gpu_timers * 2;
    const std::size_t query_idx  = in_flight * slice_size + index * 2 + 1;
    vkCmdWriteTimestamp(
        cb,
        VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT,
        m_gpu_timer_query_pool,
        static_cast<uint32_t>(query_idx)
    );
}

namespace {

// Ticks per second of a host time domain's own units: QPC ticks for
// VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR, nanoseconds for the
// monotonic clock domains.
[[nodiscard]] auto host_time_domain_ticks_per_second(const VkTimeDomainKHR domain) -> double
{
#if defined(_WIN32)
    if (domain == VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR) {
        static const double s_frequency = []() {
            LARGE_INTEGER frequency{};
            QueryPerformanceFrequency(&frequency);
            return static_cast<double>(frequency.QuadPart);
        }();
        return s_frequency;
    }
#else
    static_cast<void>(domain);
#endif
    return 1e9;
}

// Reads the host clock backing a Vulkan host time domain, in that domain's
// own units. False for VK_TIME_DOMAIN_DEVICE_KHR (the GPU clock, readable
// only through vkGetCalibratedTimestamps) and for any host domain this
// platform cannot read directly - such a domain is unusable for us even
// when the driver advertises it, since the calibration exists to tie GPU
// time to the reference clock.
[[nodiscard]] auto read_host_time_domain(const VkTimeDomainKHR domain, uint64_t& out_value) -> bool
{
#if defined(_WIN32)
    if (domain == VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR) {
        LARGE_INTEGER counter{};
        QueryPerformanceCounter(&counter);
        out_value = static_cast<uint64_t>(counter.QuadPart);
        return true;
    }
    return false;
#else
    clockid_t clock_id{};
    switch (domain) {
        case VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR:     clock_id = CLOCK_MONOTONIC;     break;
        case VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR: clock_id = CLOCK_MONOTONIC_RAW; break;
        default: return false;
    }
    timespec time_spec{};
    if (clock_gettime(clock_id, &time_spec) != 0) {
        return false;
    }
    out_value = (static_cast<uint64_t>(time_spec.tv_sec) * 1000000000ull) + static_cast<uint64_t>(time_spec.tv_nsec);
    return true;
#endif
}

// Offset that maps a host time domain onto the reference clock of
// Frame_time_recorder::now(): reference_seconds - domain_seconds. Sampled a
// few times as (reference, domain, reference); the sample with the tightest
// reference bracket wins and the domain read is placed at its midpoint.
[[nodiscard]] auto measure_host_time_domain_offset(
    const VkTimeDomainKHR domain,
    const double          ticks_per_second,
    double&               out_offset_seconds
) -> bool
{
    bool   measured           = false;
    double best_bracket       = std::numeric_limits<double>::max();
    for (int i = 0; i < 4; ++i) {
        const double reference_before = erhe::frame_pacing::Frame_time_recorder::now();
        uint64_t     domain_value     = 0;
        if (!read_host_time_domain(domain, domain_value)) {
            return false;
        }
        const double reference_after = erhe::frame_pacing::Frame_time_recorder::now();
        const double bracket         = reference_after - reference_before;
        if (bracket < best_bracket) {
            best_bracket       = bracket;
            out_offset_seconds = (0.5 * (reference_before + reference_after)) - (static_cast<double>(domain_value) / ticks_per_second);
            measured           = true;
        }
    }
    return measured;
}

[[nodiscard]] auto c_str(const VkTimeDomainKHR domain) -> const char*
{
    switch (domain) {
        case VK_TIME_DOMAIN_DEVICE_KHR:                    return "DEVICE";
        case VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR:           return "CLOCK_MONOTONIC";
        case VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR:       return "CLOCK_MONOTONIC_RAW";
        case VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR: return "QUERY_PERFORMANCE_COUNTER";
        case VK_TIME_DOMAIN_PRESENT_STAGE_LOCAL_EXT:       return "PRESENT_STAGE_LOCAL";
        case VK_TIME_DOMAIN_SWAPCHAIN_LOCAL_EXT:           return "SWAPCHAIN_LOCAL";
        default:                                           return "?";
    }
}

} // anonymous namespace

void Device_impl::select_calibrated_host_time_domain()
{
    m_host_time_domains.clear();
    m_calibrated_host_time_domain    = VK_TIME_DOMAIN_DEVICE_KHR;
    m_host_time_domain_offsets_valid = false;
    if (!m_device_extensions.m_VK_KHR_calibrated_timestamps && !m_device_extensions.m_VK_EXT_calibrated_timestamps) {
        return;
    }
    const PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR get_time_domains = get_calibrateable_time_domains_function();
    if (get_time_domains == nullptr) {
        log_context->warn("vkGetPhysicalDeviceCalibrateableTimeDomains() is not available; calibrated timestamps disabled");
        return;
    }
    uint32_t domain_count = 0;
    VkResult result = get_time_domains(m_vulkan_physical_device, &domain_count, nullptr);
    if ((result != VK_SUCCESS) || (domain_count == 0)) {
        log_context->warn(
            "vkGetPhysicalDeviceCalibrateableTimeDomains() gave {} domains ({} {}); calibrated timestamps disabled",
            domain_count, static_cast<int32_t>(result), c_str(result)
        );
        return;
    }
    std::vector<VkTimeDomainKHR> domains(domain_count);
    result = get_time_domains(m_vulkan_physical_device, &domain_count, domains.data());
    if (result != VK_SUCCESS) {
        log_context->warn(
            "vkGetPhysicalDeviceCalibrateableTimeDomains() failed with {} {}; calibrated timestamps disabled",
            static_cast<int32_t>(result), c_str(result)
        );
        return;
    }
    domains.resize(domain_count);

    bool has_device_domain = false;
    for (const VkTimeDomainKHR domain : domains) {
        if (domain == VK_TIME_DOMAIN_DEVICE_KHR) {
            has_device_domain = true;
            continue;
        }
        const double ticks_per_second = host_time_domain_ticks_per_second(domain);
        double       offset_seconds   = 0.0;
        if (!measure_host_time_domain_offset(domain, ticks_per_second, offset_seconds)) {
            log_context->info("Calibrated time domain {} ({}) is not readable on this platform", c_str(domain), static_cast<int32_t>(domain));
            continue;
        }
        m_host_time_domains.push_back(Host_time_domain{
            .domain           = domain,
            .ticks_per_second = ticks_per_second,
            .offset_seconds   = offset_seconds
        });
    }
    m_host_time_domain_offsets_valid = true;

    // Preference order: the clock the reference clock (steady_clock) is
    // actually built on comes first, so the offset is zero and calibrated
    // values need no correction; the other readable domains follow.
#if defined(_WIN32)
    static constexpr VkTimeDomainKHR preferred_domains[] = {
        VK_TIME_DOMAIN_QUERY_PERFORMANCE_COUNTER_KHR
    };
#elif defined(__APPLE__)
    static constexpr VkTimeDomainKHR preferred_domains[] = {
        VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR,
        VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR
    };
#else
    static constexpr VkTimeDomainKHR preferred_domains[] = {
        VK_TIME_DOMAIN_CLOCK_MONOTONIC_KHR,
        VK_TIME_DOMAIN_CLOCK_MONOTONIC_RAW_KHR
    };
#endif
    for (const VkTimeDomainKHR preferred : preferred_domains) {
        if (is_host_time_domain(preferred)) {
            m_calibrated_host_time_domain = preferred;
            break;
        }
    }
    if ((m_calibrated_host_time_domain == VK_TIME_DOMAIN_DEVICE_KHR) && !m_host_time_domains.empty()) {
        m_calibrated_host_time_domain = m_host_time_domains.front().domain;
    }
    if (!has_device_domain) {
        // Without the device domain there is no GPU/host pair to calibrate.
        log_context->warn("Calibrated timestamps: no VK_TIME_DOMAIN_DEVICE_KHR; calibrated timestamps disabled");
        m_calibrated_host_time_domain = VK_TIME_DOMAIN_DEVICE_KHR;
    }
    log_context->info("Calibrated time domains: {} advertised, host domain = {}", domain_count, c_str(m_calibrated_host_time_domain));
    for (const Host_time_domain& entry : m_host_time_domains) {
        log_context->info(
            "  host time domain {} ({}): offset to reference clock = {} s",
            c_str(entry.domain), static_cast<int32_t>(entry.domain), entry.offset_seconds
        );
    }
}

auto Device_impl::get_calibrated_host_time_domain() const -> VkTimeDomainKHR
{
    return m_calibrated_host_time_domain;
}

auto Device_impl::get_calibrated_timestamps_function() const -> PFN_vkGetCalibratedTimestampsKHR
{
    if (m_device_extensions.m_VK_KHR_calibrated_timestamps) {
        return vkGetCalibratedTimestampsKHR;
    }
    if (m_device_extensions.m_VK_EXT_calibrated_timestamps) {
        return vkGetCalibratedTimestampsEXT;
    }
    return nullptr;
}

auto Device_impl::get_calibrateable_time_domains_function() const -> PFN_vkGetPhysicalDeviceCalibrateableTimeDomainsKHR
{
    if (m_device_extensions.m_VK_KHR_calibrated_timestamps) {
        return vkGetPhysicalDeviceCalibrateableTimeDomainsKHR;
    }
    if (m_device_extensions.m_VK_EXT_calibrated_timestamps) {
        return vkGetPhysicalDeviceCalibrateableTimeDomainsEXT;
    }
    return nullptr;
}

auto Device_impl::is_host_time_domain(const VkTimeDomainKHR domain) const -> bool
{
    for (const Host_time_domain& entry : m_host_time_domains) {
        if (entry.domain == domain) {
            return true;
        }
    }
    return false;
}

void Device_impl::refresh_host_time_domain_offsets(const uint64_t started_frame_id)
{
    if (m_host_time_domains.empty()) {
        return;
    }
    if (m_host_time_domain_offsets_valid && ((started_frame_id - m_host_time_domain_offset_frame) < 120)) {
        return;
    }
    // Measure outside the lock (the domain and tick rate of each entry are
    // fixed after init); publish the offsets under it.
    for (Host_time_domain& entry : m_host_time_domains) {
        double offset_seconds = 0.0;
        if (measure_host_time_domain_offset(entry.domain, entry.ticks_per_second, offset_seconds)) {
            const std::lock_guard<std::mutex> lock{m_time_calibration_mutex};
            entry.offset_seconds = offset_seconds;
        }
    }
    m_host_time_domain_offset_frame  = started_frame_id;
    m_host_time_domain_offsets_valid = true;
}

void Device_impl::update_gpu_calibration(const uint64_t started_frame_id)
{
    ERHE_PROFILE_FUNCTION();

    refresh_host_time_domain_offsets(started_frame_id);
    if (!m_capabilities.m_calibrated_timestamps || !m_gpu_timers_supported) {
        return;
    }
    if (m_gpu_calibration_valid && ((started_frame_id - m_gpu_calibration_frame) < 120)) {
        return;
    }
    const PFN_vkGetCalibratedTimestampsKHR get_calibrated_timestamps = get_calibrated_timestamps_function();
    if (get_calibrated_timestamps == nullptr) {
        return;
    }
    const VkTimeDomainKHR host_domain = m_calibrated_host_time_domain;
    if (host_domain == VK_TIME_DOMAIN_DEVICE_KHR) {
        return;
    }
    const VkCalibratedTimestampInfoKHR infos[2] = {
        {
            .sType      = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR,
            .pNext      = nullptr,
            .timeDomain = VK_TIME_DOMAIN_DEVICE_KHR
        },
        {
            .sType      = VK_STRUCTURE_TYPE_CALIBRATED_TIMESTAMP_INFO_KHR,
            .pNext      = nullptr,
            .timeDomain = host_domain
        }
    };
    uint64_t timestamps[2] = {0, 0};
    uint64_t max_deviation = 0;
    const VkResult result = get_calibrated_timestamps(m_vulkan_device, 2, infos, timestamps, &max_deviation);
    if (result != VK_SUCCESS) {
        log_context->warn("vkGetCalibratedTimestamps() failed with {} {}", static_cast<int32_t>(result), c_str(result));
        return;
    }
    const std::lock_guard<std::mutex> lock{m_time_calibration_mutex};
    m_gpu_calibration_device_ticks = timestamps[0];
    m_gpu_calibration_host_seconds = host_domain_value_to_seconds_locked(m_calibrated_host_time_domain, timestamps[1]);
    m_gpu_calibration_frame        = started_frame_id;
    m_gpu_calibration_valid        = true;
}

auto Device_impl::gpu_ticks_to_reference_seconds(const uint64_t ticks) const -> double
{
    const std::lock_guard<std::mutex> lock{m_time_calibration_mutex};
    const double delta_ticks = static_cast<double>(
        static_cast<int64_t>(ticks - m_gpu_calibration_device_ticks)
    );
    return m_gpu_calibration_host_seconds + (delta_ticks * m_gpu_timer_timestamp_period * 1e-9);
}

auto Device_impl::host_domain_value_to_seconds(const VkTimeDomainKHR domain, const uint64_t value) const -> double
{
    const std::lock_guard<std::mutex> lock{m_time_calibration_mutex};
    return host_domain_value_to_seconds_locked(domain, value);
}

auto Device_impl::host_domain_value_to_seconds_locked(const VkTimeDomainKHR domain, const uint64_t value) const -> double
{
    for (const Host_time_domain& entry : m_host_time_domains) {
        if (entry.domain == domain) {
            return (static_cast<double>(value) / entry.ticks_per_second) + entry.offset_seconds;
        }
    }
    return 0.0;
}

auto Device_impl::reference_seconds_to_host_domain_value(const VkTimeDomainKHR domain, const double seconds) const -> uint64_t
{
    const std::lock_guard<std::mutex> lock{m_time_calibration_mutex};
    for (const Host_time_domain& entry : m_host_time_domains) {
        if (entry.domain == domain) {
            const double domain_seconds = seconds - entry.offset_seconds;
            if (domain_seconds <= 0.0) {
                return 0;
            }
            return static_cast<uint64_t>(domain_seconds * entry.ticks_per_second);
        }
    }
    return 0;
}

auto Device_impl::host_calibrated_value_to_seconds(const uint64_t value) const -> double
{
    return host_domain_value_to_seconds(m_calibrated_host_time_domain, value);
}

auto Device_impl::reference_seconds_to_host_calibrated_value(const double seconds) const -> uint64_t
{
    return reference_seconds_to_host_domain_value(m_calibrated_host_time_domain, seconds);
}

void Device_impl::record_frame_bracket_begin(VkCommandBuffer cb, const uint64_t frame_id)
{
    const std::size_t in_flight_slot = get_frame_slot_index(frame_id);
    if (!m_frame_bracket_enabled || m_frame_bracket_begun[in_flight_slot]) {
        return;
    }
    const std::size_t slot = static_cast<std::size_t>(frame_id % s_frame_bracket_ring);
    // Bottom-of-pipe begin: fires when previously submitted work has drained,
    // i.e. when the GPU actually becomes free to start this frame (execution
    // span, not queued span). See doc/frame_pacing/inputs.md section 3.3.
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_frame_bracket_query_pools[slot], 0);
    m_frame_bracket_begun[in_flight_slot] = true;
}

auto Device_impl::record_frame_bracket_end(const uint64_t frame_id) -> VkCommandBuffer
{
    const std::size_t in_flight_slot = get_frame_slot_index(frame_id);
    if (!m_frame_bracket_enabled || !m_frame_bracket_begun[in_flight_slot] || m_frame_bracket_ended[in_flight_slot]) {
        return VK_NULL_HANDLE;
    }
    m_frame_bracket_ended[in_flight_slot] = true;
    return record_frame_bracket_timestamp(m_frame_end_command_buffers[in_flight_slot], frame_id, 1);
}

auto Device_impl::record_frame_bracket_gap_begin(const uint64_t frame_id) -> VkCommandBuffer
{
    const std::size_t in_flight_slot = get_frame_slot_index(frame_id);
    if (
        !m_frame_bracket_enabled ||
        !m_frame_bracket_begun[in_flight_slot] ||
        m_frame_bracket_ended[in_flight_slot] ||
        m_frame_bracket_gap_begun[in_flight_slot]
    ) {
        return VK_NULL_HANDLE;
    }
    m_frame_bracket_gap_begun[in_flight_slot] = true;
    return record_frame_bracket_timestamp(m_frame_gap_begin_command_buffers[in_flight_slot], frame_id, 2);
}

auto Device_impl::record_frame_bracket_gap_end(const uint64_t frame_id) -> VkCommandBuffer
{
    const std::size_t in_flight_slot = get_frame_slot_index(frame_id);
    if (
        !m_frame_bracket_enabled ||
        !m_frame_bracket_gap_begun[in_flight_slot] ||
        m_frame_bracket_ended[in_flight_slot]
    ) {
        return VK_NULL_HANDLE;
    }
    m_frame_bracket_has_gap[static_cast<std::size_t>(frame_id % s_frame_bracket_ring)] = true;
    return record_frame_bracket_timestamp(m_frame_gap_end_command_buffers[in_flight_slot], frame_id, 3);
}

auto Device_impl::record_frame_bracket_timestamp(const VkCommandBuffer cb, const uint64_t frame_id, const uint32_t query) -> VkCommandBuffer
{
    // acquire_frame_slot reset this frame-in-flight slot's frame-end pool, so
    // the cb is in the initial state.
    ERHE_VERIFY(cb != VK_NULL_HANDLE);
    const VkCommandBufferBeginInfo begin_info{
        .sType            = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO,
        .pNext            = nullptr,
        .flags            = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT,
        .pInheritanceInfo = nullptr
    };
    const VkResult begin_result = vkBeginCommandBuffer(cb, &begin_info);
    if (begin_result != VK_SUCCESS) {
        log_context->critical(
            "vkBeginCommandBuffer() for frame bracket cb (query {}) failed with {} {}",
            query, static_cast<int32_t>(begin_result), c_str(begin_result)
        );
        abort();
    }
    const std::size_t bracket_slot = static_cast<std::size_t>(frame_id % s_frame_bracket_ring);
    vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, m_frame_bracket_query_pools[bracket_slot], query);
    const VkResult end_result = vkEndCommandBuffer(cb);
    if (end_result != VK_SUCCESS) {
        log_context->critical(
            "vkEndCommandBuffer() for frame bracket cb (query {}) failed with {} {}",
            query, static_cast<int32_t>(end_result), c_str(end_result)
        );
        abort();
    }
    return cb;
}

void Device_impl::reset_frame_end_command_pool(const std::size_t in_flight_slot)
{
    const VkCommandPool pool = m_frame_end_command_pools[in_flight_slot];
    if (pool == VK_NULL_HANDLE) {
        return;
    }
    const VkResult result = vkResetCommandPool(m_vulkan_device, pool, 0);
    if (result != VK_SUCCESS) {
        log_context->critical(
            "vkResetCommandPool() for frame-end pool failed with {} {}",
            static_cast<int32_t>(result), c_str(result)
        );
        abort();
    }
}

void Device_impl::poll_frame_bracket_results()
{
    ERHE_PROFILE_FUNCTION();

    if (!m_frame_bracket_enabled || !m_gpu_calibration_valid) {
        return;
    }
    std::int64_t oldest_open_frame_id = 0;
    {
        const std::lock_guard<std::mutex> lock{m_frame_id_mutex};
        oldest_open_frame_id = static_cast<std::int64_t>(m_render_frame_id);
    }
    for (std::size_t slot = 0; slot < s_frame_bracket_ring; ++slot) {
        const std::int64_t frame_id = m_frame_bracket_frame_id[slot];
        // The render role writes the bracket state of a frame until it ends the frame.
        if ((frame_id < 0) || (frame_id >= oldest_open_frame_id)) {
            continue;
        }
        // (value, availability) per query: begin, end, and when the frame
        // recorded them, gap begin and gap end.
        const uint32_t query_count = m_frame_bracket_has_gap[slot] ? 4u : 2u;
        uint64_t data[8] = {0, 0, 0, 0, 0, 0, 0, 0};
        const VkResult result = vkGetQueryPoolResults(
            m_vulkan_device,
            m_frame_bracket_query_pools[slot],
            0,
            query_count,
            sizeof(data),
            data,
            2u * sizeof(uint64_t),
            VK_QUERY_RESULT_64_BIT | VK_QUERY_RESULT_WITH_AVAILABILITY_BIT
        );
        if ((result != VK_SUCCESS) && (result != VK_NOT_READY)) {
            continue;
        }
        bool available = true;
        for (uint32_t query = 0; query < query_count; ++query) {
            available = available && (data[(2 * query) + 1] != 0);
        }
        if (!available) {
            continue; // not yet available - poll again next frame
        }
        const uint64_t begin_ticks = data[0] & m_gpu_timer_valid_mask;
        const uint64_t end_ticks   = data[2] & m_gpu_timer_valid_mask;
        m_frame_bracket_frame_id[slot] = -1;
        if (query_count == 4u) {
            // Set before the bracket: the observer delivers a frame's GPU
            // time once its bracket is in the record.
            const double gap_begin = gpu_ticks_to_reference_seconds(data[4] & m_gpu_timer_valid_mask);
            const double gap_end   = gpu_ticks_to_reference_seconds(data[6] & m_gpu_timer_valid_mask);
            m_device.get_frame_time_recorder().set(
                frame_id, &erhe::frame_pacing::Frame_time_record::gpu_idle_time, std::max(0.0, gap_end - gap_begin)
            );
        }
#if defined(__APPLE__)
        if (m_clock_monitor != nullptr) {
            m_clock_monitor->on_frame_gpu_done(frame_id, gpu_ticks_to_reference_seconds(begin_ticks), gpu_ticks_to_reference_seconds(end_ticks));
            continue;
        }
#endif
        m_device.get_frame_time_recorder().set(
            frame_id,
            &erhe::frame_pacing::Frame_time_record::gpu_frame_begin, gpu_ticks_to_reference_seconds(begin_ticks),
            &erhe::frame_pacing::Frame_time_record::gpu_frame_end,   gpu_ticks_to_reference_seconds(end_ticks)
        );
    }
}

void Device_impl::maybe_reset_gpu_timer_slice(VkCommandBuffer cb, const uint64_t frame_id)
{
    if (!m_gpu_timers_supported || (m_gpu_timer_query_pool == VK_NULL_HANDLE)) {
        return;
    }
    const std::size_t in_flight = get_frame_slot_index(frame_id);
    bool need_reset = false;
    {
        const std::lock_guard<std::mutex> lock{m_gpu_timer_mutex};
        if (m_gpu_timer_reset_pending[in_flight]) {
            m_gpu_timer_reset_pending[in_flight] = false;
            need_reset = true;
        }
    }
    if (!need_reset) {
        return;
    }
    const std::size_t slice_size = s_max_gpu_timers * 2;
    const std::size_t slice_base = in_flight * slice_size;
    vkCmdResetQueryPool(
        cb,
        m_gpu_timer_query_pool,
        static_cast<uint32_t>(slice_base),
        static_cast<uint32_t>(slice_size)
    );

#if defined(ERHE_PROFILE_LIBRARY_TRACY) && defined(TRACY_ENABLE)
    // Tracy GPU collect rides the same once-per-frame, first-cb-of-the-frame,
    // outside-any-render-pass point as the query-pool reset above. It operates
    // on Tracy's own internal query pool, so it does not conflict with the
    // erhe GPU-timer reset.
    if (m_tracy_vk_ctx != nullptr) {
        TracyVkCollect(m_tracy_vk_ctx, cb);
    }
#endif
}

} // namespace erhe::graphics

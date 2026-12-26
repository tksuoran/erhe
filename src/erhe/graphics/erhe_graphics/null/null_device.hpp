#pragma once

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/generated/graphics_config.hpp"
#include "erhe_graphics/shader_monitor.hpp"

#include <array>
#include <functional>
#include <limits>
#include <memory>
#include <vector>

typedef int GLint;

namespace erhe::dataformat {
    enum class Format : unsigned int;
}

namespace erhe::graphics {

class Buffer;
class Frame_state;
class Frame_end_info;
class Render_pass_impl;
class Ring_buffer_client;
class Surface;
class Swapchain;

// The state of one frame-in-flight slot (see the Vulkan Device_frame_slot):
// open between acquire_frame_slot() and end_frame() of frame_id.
class Device_frame_slot
{
public:
    bool     open    {false};
    uint64_t frame_id{0};
};

class Device;
class Device_impl final
{
public:
    Device_impl   (Device& device, const Surface_create_info& surface_create_info, const Graphics_config& graphics_config = {});
    Device_impl   (const Device_impl&) = delete;
    void operator=(const Device_impl&) = delete;
    Device_impl   (Device_impl&&)      = delete;
    void operator=(Device_impl&&)      = delete;
    ~Device_impl() noexcept;

                  void wait_for_frame_start(uint64_t frame_id);
    [[nodiscard]] auto acquire_frame_slot  (uint64_t frame_id) -> bool;
    [[nodiscard]] auto begin_frame() -> bool;
    [[nodiscard]] auto end_frame  () -> bool;
    [[nodiscard]] auto end_frame  (uint64_t frame_id) -> bool;
    [[nodiscard]] auto begin_frame(const Frame_begin_info& frame_begin_info) -> bool;
    [[nodiscard]] auto end_frame  (const Frame_end_info& frame_end_info) -> bool;

    void               wait_idle            ();
    // Runs the completion handlers stamped with a frame <= last_frame.
    void               run_completion_handlers(uint64_t last_frame = std::numeric_limits<uint64_t>::max());
    void               clear_render_pipeline_cache();
    [[nodiscard]] auto has_persistent_pipeline_data() const -> bool;
    [[nodiscard]] auto recreate_surface_for_new_window() -> bool;
    [[nodiscard]] auto is_in_swapchain_frame() const -> bool;

    void start_frame_capture       ();
    void end_frame_capture         ();

    // Active render pass tracking
    static Render_pass_impl* s_active_render_pass;
    void set_queue_annotation      (const char* key, bool value);
    void set_queue_annotation      (const char* key, int32_t value);
    void set_queue_annotation      (const char* key, uint32_t value);
    void set_queue_annotation      (const char* key, int64_t value);
    void set_queue_annotation      (const char* key, uint64_t value);
    void set_queue_annotation      (const char* key, float value);
    void set_queue_annotation      (const char* key, double value);
    void set_queue_annotation      (const char* key, const char* value);
    void clear_queue_annotation    (const char* key);
    void set_command_annotation    (const char* key, bool value);
    void set_command_annotation    (const char* key, int32_t value);
    void set_command_annotation    (const char* key, uint32_t value);
    void set_command_annotation    (const char* key, int64_t value);
    void set_command_annotation    (const char* key, uint64_t value);
    void set_command_annotation    (const char* key, float value);
    void set_command_annotation    (const char* key, double value);
    void set_command_annotation    (const char* key, const char* value);
    void clear_command_annotation  (const char* key);
    void set_object_annotation     (uint64_t object_handle, const char* key, bool value);
    void set_object_annotation     (uint64_t object_handle, const char* key, int32_t value);
    void set_object_annotation     (uint64_t object_handle, const char* key, uint32_t value);
    void set_object_annotation     (uint64_t object_handle, const char* key, int64_t value);
    void set_object_annotation     (uint64_t object_handle, const char* key, uint64_t value);
    void set_object_annotation     (uint64_t object_handle, const char* key, float value);
    void set_object_annotation     (uint64_t object_handle, const char* key, double value);
    void set_object_annotation     (uint64_t object_handle, const char* key, const char* value);
    void clear_object_annotation   (uint64_t object_handle, const char* key);
    void memory_barrier            (Memory_barrier_mask barriers);
    void clear_texture             (const Texture& texture, std::array<double, 4> clear_value);
    void transition_texture_layout (const Texture& texture, Image_layout new_layout);
    void cmd_texture_barrier       (uint64_t usage_before, uint64_t usage_after);
    [[nodiscard]] auto get_command_buffer(unsigned int thread_slot) -> Command_buffer&;
    void submit_command_buffers    (std::span<Command_buffer* const> command_buffers);
    [[nodiscard]] auto submit_command_buffer_and_wait(Command_buffer& command_buffer) -> Submit_status;
    void upload_to_buffer          (const Buffer& buffer, size_t offset, const void* data, size_t length);
    void add_completion_handler    (std::function<void(Device_impl&)> callback);
    void on_thread_enter           ();
    // No per-context resources in the null backend; see Device::Device.
    void create_per_context_resources() {}

    [[nodiscard]] auto get_surface                        () -> Surface*;
    [[nodiscard]] auto get_native_handles                 () const -> Native_device_handles;
    [[nodiscard]] auto get_handle                         (const Texture& texture, const Sampler& sampler) const -> uint64_t;
    [[nodiscard]] auto create_dummy_texture               (Command_buffer& init_command_buffer, erhe::dataformat::Format format) -> std::shared_ptr<Texture>;
    [[nodiscard]] auto get_buffer_alignment               (Buffer_target target) -> std::size_t;
    // The frame of the calling role (Device::get_frame_index()).
    [[nodiscard]] auto get_frame_index                    () const -> uint64_t;
    [[nodiscard]] auto get_number_of_frames_in_flight     () const -> std::size_t;
    // Conservative: see Device::is_frame_completed().
    [[nodiscard]] auto is_frame_completed                 (uint64_t frame) const -> bool;
    [[nodiscard]] auto wait_for_displayed_frame           (std::int64_t frame_id, uint64_t timeout_ns) -> Present_wait_result;
                  void set_present_target_time            (std::int64_t frame_id, double target_time_seconds, double hold_until_seconds);
    [[nodiscard]] auto get_frame_pacing_tier              () const -> Frame_pacing_tier;
    [[nodiscard]] auto is_present_target_time_honored     () const -> bool;
    [[nodiscard]] auto allocate_ring_buffer_entry         (Buffer_target buffer_target, Ring_buffer_usage usage, std::size_t byte_count) -> Ring_buffer_range;
    [[nodiscard]] auto allocate_upload_staging            (Buffer_target buffer_target, std::size_t byte_count, std::size_t capacity_byte_count) -> Ring_buffer_range;
    [[nodiscard]] auto get_upload_staging_usage           () const -> Upload_staging_usage;
    [[nodiscard]] auto make_blit_command_encoder          (Command_buffer& command_buffer) -> Blit_command_encoder;
    [[nodiscard]] auto make_compute_command_encoder       (Command_buffer& command_buffer) -> Compute_command_encoder;
    [[nodiscard]] auto make_render_command_encoder        (Command_buffer& command_buffer) -> Render_command_encoder;
    [[nodiscard]] auto get_format_properties              (erhe::dataformat::Format format) const -> Format_properties;
    [[nodiscard]] auto probe_image_format_support         (erhe::dataformat::Format format, uint64_t usage_mask) const -> bool;
    [[nodiscard]] auto get_supported_depth_stencil_formats() const -> std::vector<erhe::dataformat::Format>;
                  void sort_depth_stencil_formats         (std::vector<erhe::dataformat::Format>& formats, unsigned int sort_flags, int requested_sample_count) const;
    [[nodiscard]] auto choose_depth_stencil_format        (const std::vector<erhe::dataformat::Format>& formats) const -> erhe::dataformat::Format;
    [[nodiscard]] auto choose_depth_stencil_format        (unsigned int sort_flags, int requested_sample_count) const -> erhe::dataformat::Format;
    [[nodiscard]] auto get_shader_monitor                 () -> Shader_monitor&;
    [[nodiscard]] auto get_info                           () const -> const Device_info&;
    [[nodiscard]] auto get_graphics_config                () const -> const Graphics_config&;
    // No memory introspection on the null backend; zeros = unknown.
    [[nodiscard]] auto get_memory_budget                  () const -> Memory_budget { return {}; }
    [[nodiscard]] auto get_debug_state                    () const -> Device_debug_state;

    void reset_shader_stages_state_tracker();
    [[nodiscard]] auto get_draw_id_uniform_location() const -> GLint;

private:
    Device&                  m_device;
    Graphics_config          m_graphics_config;
    std::unique_ptr<Surface> m_surface;
    Shader_monitor           m_shader_monitor;
    Device_info              m_info;
    static constexpr std::size_t s_number_of_frames_in_flight = 2;
    [[nodiscard]] auto get_frame_slot_index(uint64_t frame_id) const -> std::size_t;
    // The oldest open frame (end_frame() ends it), or the next frame to be
    // acquired when none is open. Frame ids start at 1.
    uint64_t                 m_render_frame_id{1};
    // The newest acquired frame (0: none yet).
    uint64_t                 m_prepare_frame_id{0};
    std::array<Device_frame_slot, s_number_of_frames_in_flight> m_frame_slots{};
    // Command_buffer wrappers per frame slot, kept until that slot's next
    // acquire_frame_slot() (the recording methods are no-ops).
    std::array<std::vector<std::unique_ptr<Command_buffer>>, s_number_of_frames_in_flight> m_command_buffers;
    // Frame-completion handlers: nothing executes on a GPU, so a frame is
    // complete as soon as it is ended - handlers fire in that frame's
    // end_frame().
    class Completion_handler
    {
    public:
        uint64_t                          frame_number;
        std::function<void(Device_impl&)> callback;
    };
    std::vector<Completion_handler> m_completion_handlers;
    std::vector<Completion_handler> m_due_completion_handlers; // run_completion_handlers scratch
};

} // namespace erhe::graphics

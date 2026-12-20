// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_graphics/ring_buffer.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <cstring>

namespace erhe::graphics {

// https://gpuopen-librariesandsdks.github.io/VulkanMemoryAllocator/html/usage_patterns.html#usage_patterns_advanced_data_uploading

[[nodiscard]] auto get_memory_usage(const Ring_buffer_usage ring_buffer_usage) -> Memory_usage
{
    switch (ring_buffer_usage) {
        default:
        case Ring_buffer_usage::None      : ERHE_FATAL("Device_impl::allocate_ring_buffer_entry() - bad usage"); return Memory_usage::cpu_to_gpu;
        case Ring_buffer_usage::CPU_write : return Memory_usage::cpu_to_gpu;
        case Ring_buffer_usage::CPU_read  : return Memory_usage::gpu_to_cpu;
        case Ring_buffer_usage::GPU_access: return Memory_usage::gpu_only;
    }
}

[[nodiscard]] auto get_required_memory_property_bit_mask(const Ring_buffer_usage ring_buffer_usage) -> uint64_t
{
    switch (ring_buffer_usage) {
        default:
        case Ring_buffer_usage::None      : ERHE_FATAL("Device_impl::allocate_ring_buffer_entry() - bad usage"); return Memory_property_flag_bit_mask::none;
        case Ring_buffer_usage::CPU_write : return Memory_property_flag_bit_mask::host_write;
        case Ring_buffer_usage::CPU_read  : return Memory_property_flag_bit_mask::host_read;
        case Ring_buffer_usage::GPU_access: return Memory_property_flag_bit_mask::device_local;
    }
}

[[nodiscard]] auto get_preferred_memory_property_bit_mask(const Ring_buffer_usage ring_buffer_usage) -> uint64_t
{
    switch (ring_buffer_usage) {
        default:
        case Ring_buffer_usage::None      : ERHE_FATAL("Device_impl::allocate_ring_buffer_entry() - bad usage"); return Memory_property_flag_bit_mask::none;
        case Ring_buffer_usage::CPU_write : return Memory_property_flag_bit_mask::device_local | Memory_property_flag_bit_mask::host_persistent;
        case Ring_buffer_usage::CPU_read  : return Memory_property_flag_bit_mask::host_cached  | Memory_property_flag_bit_mask::host_persistent;
        case Ring_buffer_usage::GPU_access: return Memory_property_flag_bit_mask::none;
    }
}

Ring_buffer::Ring_buffer(
    Device&                        device,
    const Ring_buffer_create_info& create_info
)
    : m_device           {device}
    , m_ring_buffer_usage{create_info.ring_buffer_usage}
    , m_buffer{
        std::make_unique<Buffer>(
            m_device,
            Buffer_create_info{
                // NOTE: The ring buffer should be persistently mapped for CPU access
                .capacity_byte_count                    = create_info.size,
                .memory_allocation_create_flag_bit_mask = Memory_allocation_create_flag_bit_mask::none,
                .usage                                  = create_info.buffer_usage,
                .required_memory_property_bit_mask      = get_required_memory_property_bit_mask(create_info.ring_buffer_usage),
                .preferred_memory_property_bit_mask     = get_preferred_memory_property_bit_mask(create_info.ring_buffer_usage),
                .debug_label                            = create_info.debug_label
            }
        )
    }
    , m_algorithm{create_info.size}
{
    // CPU read/write buffers are persistently mapped when persistent buffers are available.
    // Otherwise, use a CPU shadow buffer: CPU_write uploads from it via glBufferSubData,
    // CPU_read downloads into it (via map/read) once the producing frame completes. The
    // acquired span points into this shadow, so it must be allocated up front and never
    // reallocated (the pointer must stay stable for the range's lifetime).
    if (
        !m_device.get_info().use_persistent_buffers &&
        (
            (create_info.ring_buffer_usage == Ring_buffer_usage::CPU_write) ||
            (create_info.ring_buffer_usage == Ring_buffer_usage::CPU_read)
        )
    ) {
        m_cpu_buffer.resize(create_info.size);
    }
}

Ring_buffer::~Ring_buffer() noexcept
{
    ERHE_PROFILE_FUNCTION();

    const std::lock_guard<std::mutex> lock{m_mutex};
    m_algorithm.assert_invariants();
}

void Ring_buffer::get_size_available_for_write(
    std::size_t  required_alignment,
    std::size_t& out_alignment_byte_count_without_wrap,
    std::size_t& out_available_byte_count_without_wrap,
    std::size_t& out_available_byte_count_with_wrap
) const
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_algorithm.get_size_available_for_write(
        required_alignment,
        out_alignment_byte_count_without_wrap,
        out_available_byte_count_without_wrap,
        out_available_byte_count_with_wrap
    );
}

auto Ring_buffer::acquire(std::size_t required_alignment, Ring_buffer_usage ring_buffer_usage, std::size_t byte_count) -> Ring_buffer_range
{
    ERHE_PROFILE_FUNCTION();

    const std::lock_guard<std::mutex> lock{m_mutex};
    return acquire_locked(required_alignment, ring_buffer_usage, byte_count);
}

auto Ring_buffer::try_acquire(
    const std::size_t       required_alignment,
    const Ring_buffer_usage ring_buffer_usage,
    const std::size_t       byte_count,
    const Ring_buffer_wrap  wrap
) -> Ring_buffer_range
{
    ERHE_PROFILE_FUNCTION();

    const std::lock_guard<std::mutex> lock{m_mutex};
    std::size_t alignment_byte_count_without_wrap{0};
    std::size_t available_byte_count_without_wrap{0};
    std::size_t available_byte_count_with_wrap{0};
    m_algorithm.get_size_available_for_write(
        required_alignment,
        alignment_byte_count_without_wrap,
        available_byte_count_without_wrap,
        available_byte_count_with_wrap
    );
    const std::size_t available_byte_count = (wrap == Ring_buffer_wrap::allowed)
        ? available_byte_count_with_wrap
        : available_byte_count_without_wrap;
    if (available_byte_count < byte_count) {
        return {};
    }
    return acquire_locked(required_alignment, ring_buffer_usage, byte_count);
}

auto Ring_buffer::acquire_locked(std::size_t required_alignment, Ring_buffer_usage ring_buffer_usage, std::size_t byte_count) -> Ring_buffer_range
{
    ERHE_VERIFY(ring_buffer_usage == m_ring_buffer_usage); // TODO Cleanup this API

    m_last_used_frame = m_device.get_frame_index();

    const std::optional<erhe::circular_ring_buffer::Circular_ring_buffer_algorithm::Allocation> opt_allocation =
        m_algorithm.acquire(required_alignment, byte_count);
    if (!opt_allocation.has_value()) {
        return {};
    }
    const erhe::circular_ring_buffer::Circular_ring_buffer_algorithm::Allocation& allocation = opt_allocation.value();

    const bool make_span = (ring_buffer_usage != Ring_buffer_usage::GPU_access);
    std::span<std::byte> span{};
    if (make_span) {
        if (m_device.get_info().use_persistent_buffers) {
            //// TODO size_t buffer_mapped_span_byte_count = m_buffer->get_map().size_bytes();
            //// ERHE_VERIFY(allocation.byte_offset + allocation.byte_count <= buffer_mapped_span_byte_count);
            span = m_buffer->get_map().subspan(allocation.byte_offset, allocation.byte_count);
        } else {
            span = std::span<std::byte>{m_cpu_buffer.data() + allocation.byte_offset, allocation.byte_count};

            // Non-persistent CPU_read: the GPU writes this region during the
            // current frame; schedule a download into the shadow once that
            // frame's fence signals (see frame_completed()). The consumer's
            // completion handler -- which runs after frame_completed for the
            // same frame -- then reads the populated shadow via this span.
            if (ring_buffer_usage == Ring_buffer_usage::CPU_read) {
                m_pending_reads.push_back(
                    Pending_read{
                        .frame       = m_device.get_frame_index(),
                        .byte_offset = allocation.byte_offset,
                        .byte_count  = allocation.byte_count
                    }
                );
            }
        }
    }

    ++m_held_range_count;
    return Ring_buffer_range{
        *this,
        ring_buffer_usage,
        span,
        allocation.wrap_count,
        allocation.byte_offset
    };
}

auto Ring_buffer::match(const Ring_buffer_usage ring_buffer_usage) const -> bool
{
    return m_ring_buffer_usage == ring_buffer_usage; // TODO some usages might be compatible with each other?
}

auto Ring_buffer::get_ring_buffer_usage() const -> Ring_buffer_usage
{
    return m_ring_buffer_usage;
}

auto Ring_buffer::get_capacity_byte_count() const -> std::size_t
{
    return m_algorithm.get_capacity_byte_count();
}

void Ring_buffer::complete_all_syncs()
{
    // Pending CPU_read downloads would reference frames that will never be
    // walked through frame_completed() here; the only current caller is the
    // CPU_write staging flush, which has no pending reads.
    const std::lock_guard<std::mutex> lock{m_mutex};
    ERHE_VERIFY(m_pending_reads.empty());
    m_algorithm.complete_all();
}

auto Ring_buffer::is_idle() const -> bool
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return (m_held_range_count == 0) && m_pending_reads.empty() && m_algorithm.is_empty();
}

void Ring_buffer::end_range()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    ERHE_VERIFY(m_held_range_count > 0);
    --m_held_range_count;
}

auto Ring_buffer::get_bytes_in_use() const -> std::size_t
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    const std::size_t capacity  = m_algorithm.get_capacity_byte_count();
    const std::size_t write_end = (m_algorithm.get_write_wrap_count() * capacity) + m_algorithm.get_write_position();
    const std::size_t read_end  = (m_algorithm.get_read_wrap_count()  * capacity) + m_algorithm.get_read_offset();
    return (write_end > read_end) ? (write_end - read_end) : 0;
}

auto Ring_buffer::get_last_used_frame() const -> uint64_t
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_last_used_frame;
}

void Ring_buffer::flush(const std::size_t byte_offset, const std::size_t byte_count)
{
    ERHE_PROFILE_FUNCTION();

    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_algorithm.assert_invariants();
    }

    ERHE_VERIFY(m_ring_buffer_usage == Ring_buffer_usage::CPU_write);
    if (!m_device.get_info().use_persistent_buffers) {
        // Non-persistent: upload from CPU shadow buffer to GPU
        if (byte_count > 0) {
            m_buffer->upload_sub_data(byte_offset, byte_count, m_cpu_buffer.data() + byte_offset);
        }
    } else {
        // Persistent: flush the mapped range
        m_buffer->flush_bytes(byte_offset, byte_count);
    }
}

void Ring_buffer::close(std::size_t byte_offset, std::size_t byte_write_count)
{
    ERHE_PROFILE_FUNCTION();

    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_algorithm.assert_invariants();
    }

    if (m_ring_buffer_usage == Ring_buffer_usage::CPU_write) {
        if (!m_device.get_info().use_persistent_buffers) {
            // Non-persistent: upload from CPU shadow buffer to GPU
            if (byte_write_count > 0) {
                m_buffer->upload_sub_data(byte_offset, byte_write_count, m_cpu_buffer.data() + byte_offset);
            }
        } else {
            m_buffer->end_write(byte_offset, byte_write_count); // flush and unmap
        }
    }
}

void Ring_buffer::make_sync_entry(std::size_t wrap_count, std::size_t byte_offset, std::size_t byte_count)
{
    ERHE_PROFILE_FUNCTION();

    const uint64_t frame_index = m_device.get_frame_index();
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_algorithm.make_sync_entry(frame_index, wrap_count, byte_offset, byte_count);
}

auto Ring_buffer::get_buffer() -> Buffer*
{
    return m_buffer.get();
}

void Ring_buffer::frame_completed(const uint64_t completed_frame)
{
    ERHE_PROFILE_FUNCTION();

    const std::lock_guard<std::mutex> lock{m_mutex};

    // Non-persistent CPU_read: now that this frame's GPU work (including the
    // texture/buffer copies that filled the read buffer) has completed, map
    // the written regions and copy them into the shadow the acquired spans
    // point into. This runs before the device's per-frame completion handlers
    // (see Device_impl::frame_completed), so the consumer reads valid data.
    if (!m_pending_reads.empty()) {
        for (const Pending_read& pending_read : m_pending_reads) {
            if (pending_read.frame != completed_frame) {
                continue;
            }
            const std::span<std::byte> mapped = m_buffer->map_bytes(pending_read.byte_offset, pending_read.byte_count);
            std::memcpy(m_cpu_buffer.data() + pending_read.byte_offset, mapped.data(), pending_read.byte_count);
            m_buffer->unmap();
        }
        std::erase_if(
            m_pending_reads,
            [completed_frame](const Pending_read& pending_read) {
                return pending_read.frame == completed_frame;
            }
        );
    }

    m_algorithm.frame_completed(completed_frame);
}

} // namespace erhe::graphics

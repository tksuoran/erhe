#include "erhe_primitive/indexed_edge_lines.hpp"
#include "erhe_primitive/buffer_info.hpp"
#include "erhe_primitive/buffer_mesh.hpp"
#include "erhe_primitive/buffer_sink.hpp"
#include "erhe_primitive/primitive_log.hpp"

#include "erhe_dataformat/vertex_format.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <cstring>
#include <mutex>
#include <vector>

namespace erhe::primitive {

Indexed_edge_lines::Indexed_edge_lines(
    const Buffer_range&                  buffer_range,
    erhe::buffer::Buffer_allocation&&    allocation,
    std::span<const Indexed_edge_range>  levels,
    const std::size_t                    vertex_count
)
    : m_buffer_range{buffer_range}
    , m_allocation  {std::move(allocation)}
    , m_level_count {levels.size()}
    , m_vertex_count{vertex_count}
{
    ERHE_VERIFY((levels.size() >= 1) && (levels.size() <= max_lod_levels));
    for (std::size_t level = 0; level < levels.size(); ++level) {
        ERHE_VERIFY((levels[level].first + levels[level].count) <= m_buffer_range.count);
        m_levels[level] = levels[level];
    }
}

Indexed_edge_lines::~Indexed_edge_lines() noexcept
{
    // Frees under the allocation mutex, as Buffer_mesh does (buffer_mesh_allocation_mutex()).
    const std::lock_guard<std::mutex> lock{buffer_mesh_allocation_mutex()};
    m_allocation = erhe::buffer::Buffer_allocation{};
}

auto Indexed_edge_lines::get_buffer_range() const -> const Buffer_range&
{
    return m_buffer_range;
}

auto Indexed_edge_lines::get_level_count() const -> std::size_t
{
    return m_level_count;
}

auto Indexed_edge_lines::get_vertex_count() const -> std::size_t
{
    return m_vertex_count;
}

auto Indexed_edge_lines::get_level(const std::size_t level) const -> Indexed_edge_range
{
    return m_levels[std::min(level, m_level_count - 1)];
}

auto make_indexed_edge_lines(
    const Buffer_info&                  buffer_info,
    std::span<const Indexed_edge>       edges,
    std::span<const Indexed_edge_range> levels
) -> std::shared_ptr<const Indexed_edge_lines>
{
    ERHE_VERIFY(buffer_info.indexed_edge_line_stream != nullptr);
    ERHE_VERIFY(buffer_info.indexed_edge_line_stream->stride == indexed_edge_byte_size);
    ERHE_VERIFY(!edges.empty());
    std::size_t vertex_count = 0;
    for (const Indexed_edge& edge : edges) {
        ERHE_VERIFY((edge.a != indexed_edge_no_vertex) && (edge.b != indexed_edge_no_vertex) && (edge.third_a != indexed_edge_no_vertex));
        const std::uint32_t largest = std::max(std::max(edge.a, edge.b), std::max(edge.third_a, (edge.third_b == indexed_edge_no_vertex) ? 0u : edge.third_b));
        vertex_count = std::max(vertex_count, static_cast<std::size_t>(largest) + 1);
    }
    Buffer_sink_allocation sink_allocation{};
    {
        const std::lock_guard<std::mutex> lock{buffer_mesh_allocation_mutex()};
        sink_allocation = buffer_info.vertex_buffer_sink.allocate_vertex_buffer_range(*buffer_info.indexed_edge_line_stream, edges.size());
    }
    if (sink_allocation.range.count == 0) {
        log_primitive->error("make_indexed_edge_lines(): allocating {} edges failed", edges.size());
        return {};
    }
    std::vector<uint8_t> bytes(edges.size_bytes());
    std::memcpy(bytes.data(), edges.data(), edges.size_bytes());
    buffer_info.vertex_buffer_sink.enqueue_vertex_data(sink_allocation.range, std::move(bytes));
    return std::make_shared<const Indexed_edge_lines>(sink_allocation.range, std::move(sink_allocation.allocation), levels, vertex_count);
}

} // namespace erhe::primitive

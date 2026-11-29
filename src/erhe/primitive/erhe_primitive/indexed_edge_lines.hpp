#pragma once

#include "erhe_buffer/buffer_allocation.hpp"
#include "erhe_primitive/buffer_range.hpp"
#include "erhe_primitive/lod.hpp"

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>

namespace erhe::primitive {

class Buffer_info;

// Indexed_edge::third_b of an edge with one triangle.
static constexpr std::uint32_t indexed_edge_no_vertex = 0xffffffffu;

// One edge as four indices into a mesh's vertex order, read by shaders as one uvec4 (doc/erhe/primitive.md "Indexed edge lines").
// Triangle A winds a -> b -> third_a, triangle B winds b -> a -> third_b.
class Indexed_edge
{
public:
    std::uint32_t a      {0};
    std::uint32_t b      {0};
    std::uint32_t third_a{0};
    std::uint32_t third_b{indexed_edge_no_vertex};
};
static_assert(sizeof(Indexed_edge) == 16);
static constexpr std::size_t indexed_edge_byte_size = sizeof(Indexed_edge);

// The edges of one level of detail: edges [first, first + count) of the list.
class Indexed_edge_range
{
public:
    std::size_t first{0};
    std::size_t count{0};
};

// An edge list in a GPU buffer with one range per level, shared by the meshes whose vertex order it indexes.
// Its buffer allocation is freed when the last owner lets it go.
class Indexed_edge_lines
{
public:
    Indexed_edge_lines(
        const Buffer_range&                 buffer_range,
        erhe::buffer::Buffer_allocation&&   allocation,
        std::span<const Indexed_edge_range> levels,
        std::size_t                         vertex_count
    );
    ~Indexed_edge_lines() noexcept;
    Indexed_edge_lines(const Indexed_edge_lines&) = delete;
    Indexed_edge_lines& operator=(const Indexed_edge_lines&) = delete;
    Indexed_edge_lines(Indexed_edge_lines&&) = delete;
    Indexed_edge_lines& operator=(Indexed_edge_lines&&) = delete;

    // One element per edge, element_size indexed_edge_byte_size.
    [[nodiscard]] auto get_buffer_range() const -> const Buffer_range&;
    [[nodiscard]] auto get_level_count () const -> std::size_t;
    // One past the largest vertex index of the edges: a mesh the list is set on has at least this many vertices.
    [[nodiscard]] auto get_vertex_count() const -> std::size_t;
    // A level past the last one gives the last one.
    [[nodiscard]] auto get_level       (std::size_t level) const -> Indexed_edge_range;

private:
    Buffer_range                                     m_buffer_range{};
    erhe::buffer::Buffer_allocation                  m_allocation  {};
    std::array<Indexed_edge_range, max_lod_levels>   m_levels      {};
    std::size_t                                      m_level_count {0};
    std::size_t                                      m_vertex_count{0};
};

// Allocates the list from buffer_info.indexed_edge_line_stream through buffer_info.vertex_buffer_sink and queues its
// upload; `levels` (1 .. max_lod_levels, each inside `edges`) become the list's levels. Null when the allocation fails.
[[nodiscard]] auto make_indexed_edge_lines(
    const Buffer_info&                  buffer_info,
    std::span<const Indexed_edge>       edges,
    std::span<const Indexed_edge_range> levels
) -> std::shared_ptr<const Indexed_edge_lines>;

} // namespace erhe::primitive

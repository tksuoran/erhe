#pragma once

#include "erhe_graphics/buffer_upload_region.hpp"
#include "erhe_primitive/buffer_range.hpp"
#include "erhe_primitive/edge_line_vertex.hpp"

#include <geogram/basic/geometry.h>
#include <geogram/basic/numeric.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <vector>

namespace erhe::dataformat     { class Vertex_format; }
namespace erhe::geometry       { class Frame_carry; class Geometry; }
namespace erhe::primitive      { class Primitive_render_shape; }
namespace erhe::scene_renderer { class Mesh_memory; }

namespace editor {

// Writes the positions, normals and tangents a Geometry has now into every GPU vertex copy of its original build:
// the bytes a rebuild would leave (doc/editor/transform.md "Live vertex writes").
class Live_vertex_writer
{
public:
    // Finds the GPU vertices the moved vertices and their carried frames reach. Keep the object for one edit of one build.
    void begin(
        erhe::scene_renderer::Mesh_memory&             mesh_memory,
        const erhe::geometry::Geometry&                geometry,
        const erhe::primitive::Primitive_render_shape& render_shape,
        const erhe::geometry::Frame_carry&             frames,
        std::span<const GEO::index_t>                  moved_vertices
    );
    // For an edit that moves nothing: only the normals and tangents of the corners are written.
    void begin(
        erhe::scene_renderer::Mesh_memory&             mesh_memory,
        const erhe::geometry::Geometry&                geometry,
        const erhe::primitive::Primitive_render_shape& render_shape,
        std::span<const GEO::index_t>                  corners
    );

    // Allocates nothing once the buffers have their capacity.
    void write(
        erhe::scene_renderer::Mesh_memory&             mesh_memory,
        const erhe::geometry::Geometry&                geometry,
        const erhe::primitive::Primitive_render_shape& render_shape
    );

private:
    // What the primitive build writes for one corner.
    class Corner_value
    {
    public:
        GEO::index_t corner{GEO::NO_INDEX};
        GEO::vec3f   position;
        GEO::vec3f   normal;
        GEO::vec4f   tangent;
        GEO::vec3f   smooth_normal;
    };

    enum class Written_values : unsigned int { frames = 0, positions_and_frames };

    enum class Source : unsigned int { position = 0, normal, tangent, smooth_normal };

    class Attribute_target
    {
    public:
        Source      source         {Source::position};
        std::size_t offset         {0}; // in the vertex
        std::size_t component_count{0}; // floats
    };

    // One vertex stream of one copy.
    class Stream_target
    {
    public:
        erhe::primitive::Buffer_range range;
        std::vector<Attribute_target> attributes; // ascending offsets
    };

    class Vertex
    {
    public:
        std::size_t vertex{0}; // in the copy
        std::size_t value {0}; // in m_values
    };

    class Vertex_copy
    {
    public:
        std::vector<Stream_target> streams;
        std::vector<Vertex>        vertices; // ascending, each vertex once
    };

    class Edge
    {
    public:
        GEO::index_t                     edge{GEO::NO_INDEX};
        erhe::primitive::Edge_line_facet facet_a;
        erhe::primitive::Edge_line_facet facet_b;
    };

    [[nodiscard]] static auto make_streams(
        const erhe::dataformat::Vertex_format&         vertex_format,
        std::span<const erhe::primitive::Buffer_range> ranges,
        Written_values                                 written_values
    ) -> std::vector<Stream_target>;

    // The fill and solid wireframe vertices of m_values.
    void find_vertices(
        erhe::scene_renderer::Mesh_memory&             mesh_memory,
        const erhe::geometry::Geometry&                geometry,
        const erhe::primitive::Primitive_render_shape& render_shape,
        Written_values                                 written_values
    );
    void find_edges     (const erhe::geometry::Geometry& geometry, const erhe::geometry::Frame_carry& frames, std::span<const GEO::index_t> moved_vertices);
    void write_copy     (erhe::scene_renderer::Mesh_memory& mesh_memory, const Vertex_copy& copy);
    void write_centroids(erhe::scene_renderer::Mesh_memory& mesh_memory, const erhe::geometry::Geometry& geometry);
    void write_edges    (erhe::scene_renderer::Mesh_memory& mesh_memory, const erhe::geometry::Geometry& geometry);
    void add_bytes      (std::size_t target_offset, const float* data, std::size_t float_count);
    void enqueue        (erhe::scene_renderer::Mesh_memory& mesh_memory, const erhe::primitive::Buffer_range& range);

    std::vector<Corner_value>     m_values;
    Vertex_copy                   m_fill;
    Vertex_copy                   m_expanded;        // solid wireframe
    std::vector<GEO::index_t>     m_centroid_facets; // ascending; empty without centroid points
    std::vector<Edge>             m_edges;           // ascending; empty without edge lines
    erhe::primitive::Buffer_range m_edge_range;

    // One upload being gathered
    std::vector<erhe::graphics::Buffer_upload_region> m_regions;
    std::vector<std::uint8_t>                         m_bytes;
};

} // namespace editor

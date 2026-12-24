#pragma once

#include <geogram/basic/numeric.h>
#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>

namespace GEO            { class Mesh; }
namespace erhe::geometry { class Mesh_attributes; }

namespace erhe::primitive {

// One edge-line endpoint as Content_wide_line_renderer's ribbon vertex shader
// reads it (the edge_line_vertex SSBO struct of
// content_line_ribbon.vert): vec4 position (w unused) and vec4 face
// normal, whose w packs the face's interior-tangent sign (the sign of w) and
// its edge-traversal winding (|w| 1: the face walks the edge from endpoint 0
// to endpoint 1, 2: the reverse). w 0 marks an edge without a face, which the
// shader treats as a degenerate frame.
static constexpr std::size_t edge_line_vertex_float_count = 8;
static constexpr std::size_t edge_line_vertex_byte_size   = edge_line_vertex_float_count * sizeof(float);

// One endpoint of edge-line joint side data: uvec4 joint indices, vec4
// joint weights.
static constexpr std::size_t edge_line_joint_byte_size = 4 * sizeof(uint32_t) + 4 * sizeof(float);

// One endpoint of edge-line wind side data: the three 8-bit unorm vec4 of the wind vertex stream
// (Wind_vertex_bytes: branch origin, branch axis, leaf), the bytes the endpoint's fill vertex carries; the
// stream's stride may pad it.
static constexpr std::size_t edge_line_wind_byte_size = 3 * 4 * sizeof(uint8_t);

// A face adjacent to an edge, as the endpoint packing needs it.
class Edge_line_face
{
public:
    glm::vec3 normal  {0.0f, 1.0f, 0.0f}; // unit geometric normal
    glm::vec3 center  {0.0f};             // centroid
    bool      walks_a_to_b{false};        // the face's corner loop walks the edge endpoint a -> endpoint b
};

// Writes the two endpoints of edge (a, b), 2 * edge_line_vertex_float_count
// floats, to `out`. Endpoint a carries face A's normal, endpoint b face B's.
// `face_a` null: the edge has no face; both endpoints take their fallback
// normals and w 0. `face_b` null with `face_a` set: a boundary edge; face B
// reuses face A's plane on the opposite interior side, so the two half-quads
// form a full ribbon. The one packing rule for every edge-line build
// (Build_context::build_edge_lines(), build_lod_edge_lines()).
void write_edge_line_endpoints(
    const glm::vec3&      position_a,
    const glm::vec3&      position_b,
    const Edge_line_face* face_a,
    const Edge_line_face* face_b,
    const glm::vec3&      fallback_normal_a,
    const glm::vec3&      fallback_normal_b,
    float*                out
);

// A facet at an edge of a GEO::Mesh; NO_INDEX when the edge has none.
class Edge_line_facet
{
public:
    GEO::index_t facet       {GEO::NO_INDEX};
    bool         walks_a_to_b{false}; // from vertex 0 of the edge to vertex 1
};

// write_edge_line_endpoints() for a mesh edge at the current positions. facet_a and facet_b are the edge's first two
// distinct facets, ascending. The rule of Build_context::build_edge_lines(), which a live vertex edit repeats.
void write_mesh_edge_line_endpoints(
    const GEO::Mesh&                       mesh,
    const erhe::geometry::Mesh_attributes& attributes,
    GEO::index_t                           edge,
    const Edge_line_facet&                 facet_a,
    const Edge_line_facet&                 facet_b,
    float*                                 out
);

} // namespace erhe::primitive

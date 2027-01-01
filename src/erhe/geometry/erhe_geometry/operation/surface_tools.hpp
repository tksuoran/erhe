#pragma once

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/extrude_faces.hpp"

#include <geogram/basic/geometry.h>
#include <geogram/basic/numeric.h>

#include <glm/glm.hpp>

#include <map>
#include <optional>
#include <set>
#include <span>
#include <vector>

// Shared by the operations that build new surfaces beside a mesh: extrude_faces, shell and mirror.

namespace erhe::geometry::operation::surface {

[[nodiscard]] auto get_next_corner    (const GEO::Mesh& mesh, GEO::index_t facet, GEO::index_t corner) -> GEO::index_t;
[[nodiscard]] auto get_previous_corner(const GEO::Mesh& mesh, GEO::index_t facet, GEO::index_t corner) -> GEO::index_t;
[[nodiscard]] auto get_position       (const GEO::Mesh& mesh, GEO::index_t vertex) -> glm::dvec3;
[[nodiscard]] auto get_unit_normal    (const GEO::Mesh& mesh, GEO::index_t facet) -> glm::dvec3; // 0 for a facet without area
[[nodiscard]] auto get_corner_angle   (const GEO::Mesh& mesh, GEO::index_t facet, GEO::index_t corner) -> double;

using Group_of_facet = std::map<GEO::index_t, GEO::index_t>;

// The facets of the set at the vertex, each with the lowest facet of those it shares a copy of the vertex with.
void group_facets_at_vertex(
    const Geometry&               source,
    GEO::index_t                  vertex,
    const std::set<GEO::index_t>& facets,
    Extrude_sharing               sharing,
    Group_of_facet&               out_groups
);

class Weighted_normal
{
public:
    glm::dvec3 normal{0.0};
    double     weight{0.0};
};

class Offset_direction
{
public:
    glm::dvec3 direction{0.0};   // 0 without one
    bool       is_limited{false}; // cut to max_miter, so the planes are not reached
};

// Where a vertex goes when the plane of each facet moves by 1: exact where such a point is, else the best fit.
[[nodiscard]] auto get_offset_direction(std::span<const Weighted_normal> normals, double max_miter) -> Offset_direction;

// The side of (a, b) where the facet is not, in texture space, of the length of (a, b); (a, b) runs as the facet does.
[[nodiscard]] auto get_texture_outward(const GEO::Mesh& mesh, const Attribute_present<GEO::vec2f>& texcoords, GEO::index_t facet, const GEO::vec2f& edge) -> std::optional<GEO::vec2f>;

// An edge with a sharpness, by its vertices.
class Sharp_edge
{
public:
    GEO::index_t a        {GEO::NO_INDEX};
    GEO::index_t b        {GEO::NO_INDEX};
    float        sharpness{0.0f};
};

// Deletes the facets and then the vertices no facet uses, builds the connectivity and gives the edges their sharpness.
// sharp_edges names vertices as they are before. Returns the new index of each vertex, GEO::NO_INDEX for a deleted one.
auto finish_surface(
    Geometry&                     geometry,
    const std::set<GEO::index_t>& removed_facets,
    std::span<const Sharp_edge>   sharp_edges
) -> std::vector<GEO::index_t>;

} // namespace erhe::geometry::operation::surface

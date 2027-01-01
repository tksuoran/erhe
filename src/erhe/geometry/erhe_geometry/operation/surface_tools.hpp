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
[[nodiscard]] auto get_vector_area    (const GEO::Mesh& mesh, GEO::index_t facet) -> glm::dvec3; // twice the area, along the normal
[[nodiscard]] auto get_unit_normal    (const GEO::Mesh& mesh, GEO::index_t facet) -> glm::dvec3; // 0 for a facet without area
[[nodiscard]] auto get_corner_angle   (const GEO::Mesh& mesh, GEO::index_t facet, GEO::index_t corner) -> double;
[[nodiscard]] auto is_directed_in_facet(const GEO::Mesh& mesh, GEO::index_t facet, GEO::index_t a, GEO::index_t b) -> bool; // the facet has b right after a

// The faces of a facet set: its facets joined across flat edges without sharpness (doc/erhe/geometry.md "Flat faces").
class Flat_faces
{
public:
    Flat_faces(const Geometry& source, const std::set<GEO::index_t>& facets); // source has edges

    [[nodiscard]] auto is_inside_face(GEO::index_t edge) const -> bool;        // false for GEO::NO_EDGE
    [[nodiscard]] auto get_normal    (GEO::index_t facet) const -> glm::dvec3; // of the face of a facet of the set; 0 without area

private:
    std::vector<unsigned char> m_is_inside_face; // by edge
    std::vector<GEO::index_t>  m_face;           // by facet: a facet of its face, which holds the normal
    std::vector<glm::dvec3>    m_normal;         // by facet
};

using Group_of_facet = std::map<GEO::index_t, GEO::index_t>;

// The facets of the set at the vertex, each with the lowest facet of those it shares a copy of the vertex with.
// Extrude_sharing::face needs flat_faces, of the same set.
void group_facets_at_vertex(
    const Geometry&               source,
    GEO::index_t                  vertex,
    const std::set<GEO::index_t>& facets,
    Extrude_sharing               sharing,
    Group_of_facet&               out_groups,
    const Flat_faces*             flat_faces = nullptr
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

// Triangles of a facet by ear clipping in its plane, as corners of the mesh, three for each; points and ring are scratch.
// A corner whose turn has a sine of least_turn_sine or less is cut off only when no other is left: above 0, vertices
// along one edge give no triangle without area.
void triangulate_facet(const GEO::Mesh& mesh, GEO::index_t facet, std::vector<glm::dvec2>& points, std::vector<GEO::index_t>& ring, std::vector<GEO::index_t>& out_corners, double least_turn_sine = 0.0);

enum class Carried_attributes : unsigned int {
    all,    // every attribute of `from`; one that `to` lacks is made
    unknown // those that `to` lacks: the ones the operations do not know
};

// Element i of `to` takes the attributes of element origins[i] of `from`, none for GEO::NO_INDEX.
void carry_attributes(const GEO::AttributesManager& from, GEO::AttributesManager& to, std::span<const GEO::index_t> origins, Carried_attributes which);

} // namespace erhe::geometry::operation::surface

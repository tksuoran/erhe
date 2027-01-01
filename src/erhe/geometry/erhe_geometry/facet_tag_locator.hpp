#pragma once

#include <geogram/mesh/mesh.h>
#include <geogram/mesh/mesh_AABB.h>

#include <array>
#include <cstddef>
#include <cstdint>
#include <span>
#include <utility>
#include <vector>

// The tags of facets that an algorithm of Geogram made without attributes (doc/erhe/geometry.md "Facet tags").

namespace erhe::geometry {

// The tags of the facet nearest to a point, for a surface that is made anew. Takes geogram_lock().
class Facet_tag_locator
{
public:
    explicit Facet_tag_locator(const GEO::Mesh& source);
    Facet_tag_locator(const Facet_tag_locator&) = delete;
    void operator=(const Facet_tag_locator&)    = delete;

    [[nodiscard]] auto find(const GEO::vec3& point) const -> uint64_t; // 0 when the source carries none

private:
    GEO::Mesh           m_triangles;
    GEO::MeshFacetsAABB m_tree; // over m_triangles
};

// Gives the facets of the destination the tags of the nearest facet of the source, which may have single precision.
void assign_nearest_facet_tags(const GEO::Mesh& source, GEO::Mesh& destination);

[[nodiscard]] auto get_facet_middle(const GEO::Mesh& mesh, GEO::index_t facet) -> GEO::vec3;

// Carries tags over MeshSurfaceIntersection::simplify_coplanar_facets(), which triangulates flat groups of triangles anew on their
// own vertices: a new triangle has the tags of each old one that it covers a part of.
class Coplanar_tag_carry
{
public:
    void capture(GEO::Mesh& mesh); // triangles in double precision; numbers the vertices until restore()
    void restore(GEO::Mesh& mesh);

private:
    using Triangle = std::array<GEO::index_t, 3>; // from the least vertex on
    class Edge
    {
    public:
        std::pair<GEO::index_t, GEO::index_t> key; // directed
        std::size_t                           triangle{0};
    };

    [[nodiscard]] auto gather(const Triangle& target) -> uint64_t;

    std::vector<GEO::vec3>                     m_points;    // by the vertex number, as of every index below
    std::vector<std::pair<Triangle, uint64_t>> m_triangles; // sorted
    std::vector<Edge>                          m_edges;     // sorted
    std::vector<std::size_t>                   m_stack;
    std::vector<std::size_t>                   m_visited;   // by triangle: the last target that reached it, from 1
    std::size_t                                m_target{0};
};

} // namespace erhe::geometry

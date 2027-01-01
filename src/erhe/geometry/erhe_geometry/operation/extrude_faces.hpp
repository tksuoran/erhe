#pragma once

#include <geogram/basic/geometry.h>
#include <geogram/basic/numeric.h>

#include <cstddef>
#include <set>
#include <vector>

namespace erhe::geometry { class Geometry; }

// Extruding facets: they move, and side walls join them to what stays (doc/erhe/geometry.md "Extruding facets").

namespace erhe::geometry::operation {

// Which of the detached facets share the copy of a vertex.
enum class Extrude_sharing : unsigned int {
    vertex = 0, // all at the vertex; the walls of facets that touch there alone then meet in one edge of four facets
    fan,        // those joined by edges at the vertex
    none,       // each facet has its own, and walls all around
    face        // those of one flat face at the vertex, and walls around each face (doc/erhe/geometry.md "Flat faces")
};

// The quad (a, b, copy of b, copy of a) on the edge from corner_a to corner_b of a detached facet.
class Extrude_wall
{
public:
    GEO::index_t facet         {GEO::NO_INDEX};
    GEO::index_t detached_facet{GEO::NO_INDEX};
    GEO::index_t corner_a      {GEO::NO_INDEX}; // of the detached facet, as corner_b
    GEO::index_t corner_b      {GEO::NO_INDEX};
};

class Detached_facets
{
public:
    std::vector<GEO::index_t> moved_vertices; // all vertices of the facets: the new copies, then those the facets have alone
    std::vector<GEO::index_t> origins;        // the vertex of the source each of them comes from
    std::vector<Extrude_wall> walls;
};

// io_geometry is a copy of source, which has edges. Its facets and vertices keep their indices, walls and copies of vertices
// follow them. The copies lie on their originals, have the position alone, and the walls no attributes. Process it afterwards.
[[nodiscard]] auto detach_facets_with_walls(
    const Geometry&               source,
    Geometry&                     io_geometry,
    const std::set<GEO::index_t>& facets,
    Extrude_sharing               sharing
) -> Detached_facets;

enum class Extrude_mode : unsigned int {
    region = 0, // along the normals, facets that share an edge stay joined
    individual, // each flat face along its own normal
    vector      // along one direction, joined as in region; facets along the direction stay
};

class Extrude_faces_options
{
public:
    Extrude_mode mode     {Extrude_mode::region};
    float        distance {0.0f};                   // below 0 against the direction
    GEO::vec3f   direction{0.0f, 1.0f, 0.0f};       // of Extrude_mode::vector, of length 1
};

class Extrude_faces_result
{
public:
    std::vector<GEO::index_t> wall_facets;
    std::size_t               unmoved_vertex_count{0}; // the normals at these give no direction
    std::size_t               limited_vertex_count{0}; // held at 1000 distances, short of the planes of their facets
    std::size_t               along_facet_count   {0}; // Extrude_mode::vector: facets taken that lie along the direction and stay
};

// source has edges and is not changed. Its facets keep their indices in the destination.
void extrude_faces(
    const Geometry&               source,
    Geometry&                     destination,
    const std::set<GEO::index_t>& selected_facets,
    const Extrude_faces_options&  options,
    Extrude_faces_result*         result = nullptr
);

} // namespace erhe::geometry::operation

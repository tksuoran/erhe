#pragma once

#include "erhe_geometry/operation/limit_cause.hpp"

#include <geogram/basic/geometry.h>
#include <geogram/basic/numeric.h>

#include <cstddef>
#include <limits>
#include <set>
#include <utility>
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
// follow them. The copies lie on their originals and have their attributes; the walls have none: move the vertices,
// then call finish_detached_walls(). A vertex that facets outside the set use too stays with them, also where no wall stands at it.
[[nodiscard]] auto detach_facets_with_walls(
    const Geometry&               source,
    Geometry&                     io_geometry,
    const std::set<GEO::index_t>& facets,
    Extrude_sharing               sharing
) -> Detached_facets;

// After the moved vertices of detach_facets_with_walls() have their places: the walls get the attributes of the edge they
// stand on, their normal, texture coordinates and the tag `side`, io_geometry its edges, and the moved edges the sharpness
// of the source (doc/erhe/geometry.md "Walls of detached facets"). A wall without area has no normal.
void finish_detached_walls(
    const Geometry&               source,
    Geometry&                     io_geometry,
    const std::set<GEO::index_t>& facets,
    const Detached_facets&        detached
);

enum class Extrude_mode : unsigned int {
    region = 0, // along the normals, facets that share an edge stay joined
    individual, // each flat face along its own normal
    vector      // along one direction, joined as in region; facets along the direction stay
};

// What a distance beyond Extrude_faces_result::distance_limit gives (doc/erhe/geometry.md "Extrude limit").
enum class Extrude_overlap : unsigned int {
    allow = 0, // the distance as it is: moved facets fold beyond the limit
    clamp = 1  // the limit, with the vertices that meet there welded; just short of it at a reach and where the weld leaves no sound mesh
};

// What the facets that move into the solid leave behind (doc/erhe/geometry.md "Extrude cut").
enum class Extrude_inward : unsigned int {
    walls = 0, // walls, as those that move out
    cut        // their swept volume is taken out of the solid
};

// What became of Extrude_inward::cut.
enum class Extrude_cut_state : unsigned int {
    none = 0,         // not asked for, or no facet moves in
    cut,              // the swept volumes are taken out
    open_source,       // walls: the source is not closed: an edge has one facet, or more than two that are not parts touching along it
    too_many_volumes,  // walls: more swept volumes overlap than the intersection has operands
    unsound,           // walls: the cut left surfaces on each other, or a piece without a facet it comes from
    inside_out_source, // walls: a facet that moves in has no solid behind it
    crossing_source,   // walls: the solid goes through itself or lies on itself where a swept volume can meet it
    crossing_sweep,    // walls: what the facets that move in sweep goes through itself: the facets fold, or their walls twist
    nothing_left       // walls: the swept volumes take the whole solid
};

class Extrude_faces_options
{
public:
    Extrude_mode    mode     {Extrude_mode::region};
    float           distance {0.0f};                   // below 0 against the direction
    GEO::vec3f      direction{0.0f, 1.0f, 0.0f};       // of Extrude_mode::vector, of length 1
    Extrude_overlap overlap  {Extrude_overlap::allow};
    Extrude_inward  inward   {Extrude_inward::walls};
};

// distance_limit is the least distance of the sign asked for (0 counts as above 0), as a size, at which a moved facet
// degenerates or a face that moves into the solid leaves it (Limit_cause::reach), and distance_used the distance of the
// result, with its sign. limit_edge names vertices of the source.
// turned_wall_count: walls that lie on the face beside them or go through it or another face at their ends, at any
// distance of that sign.
// After a cut (cut_state is cut): distance_limit is the room alone, reach the distance at which a face leaves the solid
// and reach_facet the source facet met; moved_vertices and move_directions are empty, wall_facets the pieces of walls
// left, and corner_sources none at a corner that the cut made.
class Extrude_faces_result
{
public:
    std::vector<GEO::index_t>             wall_facets;             // ascending; without what a weld removed, with its pieces
    std::vector<GEO::index_t>             facet_sources;           // by facet of the destination: the facet of the source it is, or that its wall stands at
    std::vector<GEO::index_t>             corner_sources;          // by corner of the destination: the corner of the source it has its values of; none at a wall
    std::vector<GEO::index_t>             moved_vertices;          // of the destination; empty after a clamp that welded
    std::vector<GEO::vec3>                move_directions;         // by moved vertex, per unit of distance: its place is that of distance 0 plus the distance times this, rounded to float
    std::size_t                           unmoved_vertex_count{0}; // the normals at these give no direction
    std::size_t                           limited_vertex_count{0}; // held at 1000 distances, short of the planes of their facets
    std::size_t                           along_facet_count   {0}; // Extrude_mode::vector: facets taken that lie along the direction and stay
    std::size_t                           turned_wall_count   {0};
    float                                 distance_limit      {std::numeric_limits<float>::infinity()};
    float                                 distance_used       {0.0f};
    Limit_cause                           limit_cause         {Limit_cause::none};
    std::pair<GEO::index_t, GEO::index_t> limit_edge          {GEO::NO_INDEX, GEO::NO_INDEX};
    float                                 limit_edge_length   {0.0f};
    GEO::index_t                          limit_facet         {GEO::NO_INDEX};
    float                                 reach               {std::numeric_limits<float>::infinity()}; // Extrude_inward::cut alone
    GEO::index_t                          reach_facet         {GEO::NO_INDEX};
    Extrude_cut_state                     cut_state           {Extrude_cut_state::none};
    GEO::index_t                          cut_facet           {GEO::NO_INDEX}; // with a state that gives the walls: the source facet the cause is at, none where it has no place
};

// source has edges and is not changed. Its facets keep their indices in the destination, but for a clamp that welds
// and for a cut: then they keep their order, and Extrude_faces_result::facet_sources names them.
// Extrude_inward::cut throws Geogram_input_error for a position that is not finite.
void extrude_faces(
    const Geometry&               source,
    Geometry&                     destination,
    const std::set<GEO::index_t>& selected_facets,
    const Extrude_faces_options&  options,
    Extrude_faces_result*         result = nullptr
);

} // namespace erhe::geometry::operation

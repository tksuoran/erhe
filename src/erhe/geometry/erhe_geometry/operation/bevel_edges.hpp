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

namespace erhe::geometry::operation {

class Component_remap;

// Bevels edges: each becomes a strip of facets between two lines parallel to it, one in each of its two faces. The rules
// (which edges are taken, where the new vertices go, attributes, segments and profile, sharpness) are in
// doc/erhe/geometry.md "Bevel edges", "Flat faces", "Bevel corners" and "Bevel limit".

enum class Bevel_offset_type : unsigned int
{
    offset = 0, // the amount is the distance of each offset line from its edge
    width  = 1  // the amount is the width of the bevel facet
};

// What an amount above Bevel_edges_result::amount_limit gives (doc/erhe/geometry.md "Bevel limit").
enum class Bevel_overlap : unsigned int
{
    allow = 0, // the amount as it is: facets fold above the limit
    clamp = 1  // the limit, with the vertices that meet there welded; just short of it where the weld leaves no sound mesh
};

// The new vertices where unbeveled edges that are not flat lie between two beveled ones (doc/erhe/geometry.md "Bevel corners").
enum class Bevel_between : unsigned int
{
    one_vertex = 0, // one vertex for the span: the faces between bend where it is on no line of them all
    planar     = 1  // vertices on the edges between: every face stays in its plane
};

// The corner normals of the new facets (doc/erhe/geometry.md "Bevel shading"). Smooth reads the corner normals of the
// source and does nothing without them (store_shown_frames()).
enum class Bevel_shading : unsigned int
{
    carried = 0, // those of the source corners they come from
    smooth  = 1, // the normals of the profile; no crease to the faces beside, which keep theirs, or in the corners
    flat    = 2  // each facet its own
};

// How two beveled edges that share a corner of a face join (doc/erhe/geometry.md "Round corners").
enum class Bevel_corner : unsigned int
{
    sharp = 0, // in a crease
    round = 1  // round in that face, down to a point on the edge between; three edges join in a part of a sphere
};

class Bevel_edges_options
{
public:
    Bevel_offset_type offset_type{Bevel_offset_type::offset};
    float             amount     {0.0f};
    bool              loop_slide {true};
    int               segments   {1};    // clamped to 1 .. 1000; 1 is the one segment bevel
    float             profile    {0.5f}; // clamped to 0 .. 1: 0 the straight chamfer, 0.5 the quarter circle, 1 the square corner
    Bevel_overlap     overlap    {Bevel_overlap::allow};
    Bevel_between     between    {Bevel_between::one_vertex};
    Bevel_shading     shading    {Bevel_shading::carried};
    Bevel_corner      corner     {Bevel_corner::sharp};
    float             spread     {1.0f}; // of a round corner, in amounts: how far along each edge it begins; 0 is sharp
};

// What sets Bevel_edges_result::amount_limit.
using Bevel_limit_cause = Limit_cause;

// Destination indices, ascending. boundary_vertices are the new vertices and boundary_directions[i] the direction of
// boundary_vertices[i] per unit amount from its bevel vertex, exact at fixed topology. amount_limit is the least amount at
// which a facet degenerates, whatever the amount asked for, and amount_used the amount of the result. The skipped counts
// are the selected edges that are not beveled, by reason (doc/erhe/geometry.md "Bevel edges", "Bevel limit").
class Bevel_edges_result
{
public:
    std::vector<GEO::index_t>             boundary_vertices;
    std::vector<GEO::vec3f>               boundary_directions;
    std::vector<GEO::index_t>             edge_facets;
    std::vector<GEO::index_t>             vertex_facets;
    std::size_t                           beveled_edges    {0};
    std::size_t                           round_corners    {0}; // vertices with a round join
    float                                 amount_limit     {std::numeric_limits<float>::infinity()};
    float                                 amount_used      {0.0f};
    Bevel_limit_cause                     limit_cause      {Bevel_limit_cause::none};
    std::pair<GEO::index_t, GEO::index_t> limit_edge       {GEO::NO_INDEX, GEO::NO_INDEX};
    float                                 limit_edge_length{0.0f};
    GEO::index_t                          limit_facet      {GEO::NO_INDEX};
    std::size_t                           skipped_boundary_edges{0}; // of one facet
    std::size_t                           skipped_crowded_edges {0}; // of more than two facets
    std::size_t                           skipped_opposed_edges {0}; // of two facets that run along it the same way
    std::size_t                           skipped_fan_edges     {0}; // at a vertex whose facets are not one fan
};

// selected_edges are source vertex pairs (either order); a pair that is not
// an edge of the source is ignored. result (optional) is cleared and filled.
// With a non-null remap (both pointers set) the destination selection is the
// edge facets with their edges and vertices (Blender selects the new bevel
// facets); the source selection is not carried.
void bevel_edges(
    const Geometry&                                        source,
    Geometry&                                              destination,
    const std::set<std::pair<GEO::index_t, GEO::index_t>>& selected_edges,
    Bevel_edges_options                                    options = {},
    Bevel_edges_result*                                    result  = nullptr,
    Component_remap*                                       remap   = nullptr
);

} // namespace erhe::geometry::operation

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

// Insets faces: a rim of new facets inside the outline of the selected facets together, or of each flat face, and a depth
// for what is inside. The rules (outline, fans, thickness and depth directions, edge rail, attributes) are in
// doc/erhe/geometry.md "Inset", the limit of the thickness and the clamp in "Inset limit".

// What a thickness above Inset_faces_result::thickness_limit gives (doc/erhe/geometry.md "Inset limit").
enum class Inset_overlap : unsigned int
{
    allow = 0, // the thickness as it is: facets fold above the limit
    clamp = 1  // the limit, with the vertices that meet there welded; just short of it where the weld leaves no sound mesh
};

class Inset_faces_options
{
public:
    bool  boundary       {true};
    bool  even_offset    {true};
    bool  relative_offset{false};
    bool  edge_rail      {false};
    float thickness      {0.0f};
    float depth          {0.0f};
    bool  outset         {false};
    bool  individual     {false};
    bool  interpolate    {true};
    Inset_overlap overlap{Inset_overlap::allow};
};

// Destination indices, ascending. inset_vertices[i] is at its place of thickness and depth 0 plus thickness times
// inset_directions[i] plus depth times depth_directions[i], exact at fixed topology. bent_vertices counts the inset vertices
// that take no rail and bend a face or narrow a rim, bent_rail_vertices those of them that edge rail, when off, would take.
// thickness_limit is the least thickness at which a facet degenerates, whatever the thickness asked for, thickness_used the
// thickness of the result, turned_rims the rims that the depth turned over and thickness_least the thickness above which
// none is (doc/erhe/geometry.md "Inset", "Inset limit").
class Inset_faces_result
{
public:
    std::vector<GEO::index_t>             inset_vertices;
    std::vector<GEO::vec3f>               inset_directions;
    std::vector<GEO::vec3f>               depth_directions;
    std::vector<GEO::index_t>             inset_facets;
    std::vector<GEO::index_t>             rim_facets;
    std::size_t                           bent_vertices    {0};
    std::size_t                           bent_rail_vertices{0};
    std::size_t                           turned_rims      {0};
    float                                 thickness_least  {0.0f};
    float                                 thickness_limit  {std::numeric_limits<float>::infinity()};
    float                                 thickness_used   {0.0f};
    Limit_cause                           limit_cause      {Limit_cause::none};
    std::pair<GEO::index_t, GEO::index_t> limit_edge       {GEO::NO_INDEX, GEO::NO_INDEX};
    float                                 limit_edge_length{0.0f};
    GEO::index_t                          limit_facet      {GEO::NO_INDEX};
};

// selected_facets are source facet indices; an index that is not a facet of
// the source is ignored. result (optional) is cleared and filled. With a
// non-null remap (both pointers set) the source selection is carried to the
// result by the general remap, without the rim facets: a selected facet maps to
// its moved facet (outset: to itself).
void inset_faces(
    const Geometry&               source,
    Geometry&                     destination,
    const std::set<GEO::index_t>& selected_facets,
    Inset_faces_options           options = {},
    Inset_faces_result*           result  = nullptr,
    Component_remap*              remap   = nullptr
);

} // namespace erhe::geometry::operation

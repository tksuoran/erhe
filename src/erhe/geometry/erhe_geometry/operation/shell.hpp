#pragma once

#include <geogram/basic/numeric.h>

#include <cstddef>
#include <set>
#include <string>
#include <vector>

namespace erhe::geometry { class Geometry; }

// A thickness for a surface (doc/erhe/geometry.md "Shell").

namespace erhe::geometry::operation {

// Where the material goes from the surface of the source; a facet's normal points outward.
enum class Shell_side : unsigned int {
    inward = 0, // the source is the outer surface
    outward,    // the source is the inner surface
    both        // half of the thickness to each side
};

class Shell_options
{
public:
    float      thickness  {0.1f};
    Shell_side side       {Shell_side::inward};
    float      miter_limit{4.0f}; // longest move of a vertex, in thicknesses; 1 or more
};

class Shell_result
{
public:
    std::string               refusal;                  // why destination is empty
    std::vector<GEO::index_t> inner_facets;
    std::vector<GEO::index_t> rim_facets;
    std::size_t               turned_edge_count   {0};  // edges of a moved surface that point backwards: it crosses itself
    std::size_t               limited_vertex_count{0};  // the miter limit holds them short of the thickness
    std::size_t               unmoved_vertex_count{0};  // the normals there give no direction
};

// source has edges and is not changed. The facets of open_facets are left out of both surfaces. Destination facets:
// the outer surface, then the inner one, both in the order of the source, then the rim.
void shell(
    const Geometry&               source,
    Geometry&                     destination,
    const std::set<GEO::index_t>& open_facets,
    const Shell_options&          options,
    Shell_result*                 result = nullptr
);

} // namespace erhe::geometry::operation

#pragma once

#include <geogram/basic/numeric.h>

#include <cstddef>
#include <optional>
#include <vector>

// doc/erhe/geometry.md "Dividing concave facets"

namespace erhe::geometry { class Geometry; }

namespace erhe::geometry::operation {

class Divide_concave_facets_options
{
public:
    // A corner whose turn has a sine of this or less is straight or points inward.
    double                least_turn_sine{1.0e-5};
    // A facet with a vertex farther than this from its plane is not flat. Not set: 1e-5 of the largest side of the bounds.
    std::optional<double> flat_distance;
};

class Divide_concave_facets_result
{
public:
    std::size_t divided_count{0}; // facets that convex pieces replace
    std::size_t piece_count  {0}; // their pieces

    // Facets with such a corner that stay as they are
    std::size_t not_flat_count{0};
    std::size_t crossed_count {0}; // the outline crosses or touches itself, or has no area
    std::size_t thin_count    {0}; // a piece would have a corner of almost no angle, as the facet has

    std::vector<GEO::index_t> source_facets; // of each destination facet

    [[nodiscard]] auto get_left_count() const -> std::size_t { return not_flat_count + crossed_count + thin_count; }
};

// Each flat facet with a corner that is straight or points inward becomes strictly convex facets in its place, over the same
// vertices. The other facets, the vertices and the edges are those of the source.
void divide_concave_facets(
    const Geometry&                      source,
    Geometry&                            destination,
    const Divide_concave_facets_options& options = {},
    Divide_concave_facets_result*        result  = nullptr
);

} // namespace erhe::geometry::operation

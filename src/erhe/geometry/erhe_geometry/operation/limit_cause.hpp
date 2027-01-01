#pragma once

namespace erhe::geometry::operation {

// What sets the limit of an amount (doc/erhe/geometry.md "Bevel limit", "Inset limit").
enum class Limit_cause : unsigned int
{
    none  = 0, // no limit
    edge  = 1, // an edge of the source is used up: limit_edge, limit_edge_length
    facet = 2  // a facet of the source has no room: limit_facet
};

} // namespace erhe::geometry::operation

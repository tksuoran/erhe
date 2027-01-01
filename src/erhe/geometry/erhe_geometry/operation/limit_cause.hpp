#pragma once

namespace erhe::geometry::operation {

// What sets the limit of an amount (doc/erhe/geometry.md "Bevel limit", "Inset limit", "Extrude limit").
enum class Limit_cause : unsigned int
{
    none  = 0, // no limit
    edge  = 1, // an edge of the source is used up: limit_edge, limit_edge_length
    facet = 2, // a facet of the source has no room: limit_facet
    reach = 3  // extrude_faces() alone: a face that moves into the solid reaches limit_facet, or a wall of it
};

} // namespace erhe::geometry::operation

#pragma once

#include "erhe_geometry/operation/extrude_faces.hpp"

#include <geogram/basic/numeric.h>

#include <glm/glm.hpp>

#include <limits>
#include <set>
#include <span>

namespace erhe::geometry { class Geometry; }
namespace GEO { class Mesh; }

// How far the faces of extrude_faces() that move into the solid get (doc/erhe/geometry.md "Extrude limit").

namespace erhe::geometry::operation {

// A direction leaves a plane by less through round-off and the slack of the solve alone.
inline constexpr double c_in_plane_slack = 1.0e-6;

// The clamp stops at this share of a reach, so that a wall is left.
inline constexpr float c_reach_stop = 0.999f;

class Extrude_reach
{
public:
    double       amount{std::numeric_limits<double>::infinity()};
    GEO::index_t facet {GEO::NO_INDEX}; // of the source: the facet reached, or the one taken that, or whose wall, meets the rest
};

// The least amount at which a facet that moves against its normal leaves the solid with a vertex, or gets to a vertex or
// an edge that stays. mesh is the copy of the source with the facets detached and not yet moved; directions are by vertex
// of it, sign is that of the distance.
[[nodiscard]] auto get_extrude_reach(
    const Geometry&               source,
    const GEO::Mesh&              mesh,
    const std::set<GEO::index_t>& facets,
    const Detached_facets&        detached,
    std::span<const glm::dvec3>   directions,
    double                        sign
) -> Extrude_reach;

} // namespace erhe::geometry::operation

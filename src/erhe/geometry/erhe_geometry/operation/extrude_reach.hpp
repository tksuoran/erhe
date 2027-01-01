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

// The share of the angle of a corner, from the edge to the next vertex, at which get_corner_inside() points: on no line
// of symmetry of the facet, so that what starts there meets edges and vertices of a regular solid nowhere.
inline constexpr double c_corner_inside_turn = 0.381966;

class Corner_inside
{
public:
    glm::dvec3 direction{0.0}; // of length 1, in the plane of the facet and inside it at the corner; 0 without two edges
    double     sine     {0.0}; // of its angle to the nearer of the two edges, 1 from 90 degrees up
    double     angle    {0.0}; // of the corner inside the facet, radians, above 0 and up to 2 pi
};

// normal is that of the facet, of length 1: the facet runs around it from `previous` over `at` to `next`.
[[nodiscard]] auto get_corner_inside(const glm::dvec3& previous, const glm::dvec3& at, const glm::dvec3& next, const glm::dvec3& normal) -> Corner_inside;

// Axes along which the edges of the mesh lie most: its boxes are tight along them however the mesh is turned. The rows
// are the axes; the unit matrix for a mesh along the axes of the space or without a direction of its own.
[[nodiscard]] auto get_edge_frame(const GEO::Mesh& mesh) -> glm::dmat3;

class Extrude_reach
{
public:
    double       amount{std::numeric_limits<double>::infinity()};
    GEO::index_t facet {GEO::NO_INDEX}; // of the source: the facet reached, or the one taken that, or whose wall, meets the rest; none: no reach
};

// The least amount below `most` at which a facet that moves against its normal leaves the solid, or gets to a vertex or
// an edge that stays; else `most` and no facet. mesh is the copy of the source with the facets detached and not yet
// moved; directions are by vertex of it, sign is that of the distance.
[[nodiscard]] auto get_extrude_reach(
    const Geometry&               source,
    const GEO::Mesh&              mesh,
    const std::set<GEO::index_t>& facets,
    const Detached_facets&        detached,
    std::span<const glm::dvec3>   directions,
    double                        sign,
    double                        most = std::numeric_limits<double>::infinity()
) -> Extrude_reach;

} // namespace erhe::geometry::operation

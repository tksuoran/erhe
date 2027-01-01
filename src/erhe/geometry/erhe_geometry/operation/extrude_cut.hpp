#pragma once

#include "erhe_geometry/operation/extrude_faces.hpp"

#include <geogram/basic/numeric.h>

#include <set>
#include <vector>

namespace erhe::geometry { class Geometry; }
namespace GEO { class Mesh; }

// Internal to extrude_faces(): Extrude_inward::cut (doc/erhe/geometry.md "Extrude cut").

namespace erhe::geometry::operation {

// Vertices of a cut closer than this share of the largest coordinate of the mesh are one.
inline constexpr double c_cut_weld = 1.0e-5;

// The share of the weld distance by which a wall on its neighbour leans out of the solid, and a floor at its reach goes through.
inline constexpr double c_cut_margin = 0.4;

[[nodiscard]] auto get_cut_weld_distance(const GEO::Mesh& mesh) -> double;

// The distance of a cut: one within the margin of the reach goes through what is reached by the margin.
[[nodiscard]] auto get_cut_distance(float distance, double reach, double weld_distance) -> float;

// What the triangles given to the intersection come from.
inline constexpr GEO::index_t c_cut_no_origin   = 0x7fffffffu; // a cap or a joint wall: it goes with the cut
inline constexpr GEO::index_t c_cut_volume_flag = 0x80000000u; // with a facet of the walls: of a swept volume, not of the solid
inline constexpr const char*  c_cut_origin_attribute  = "cut_origin";
inline constexpr const char*  c_cut_operand_attribute = "operand_bit"; // geogram's; bit 0 is the solid

class Extrude_cut_input
{
public:
    const Geometry&               source;
    const Geometry&               walls;          // extrude_faces() without the cut, at the distance of the cut
    const std::set<GEO::index_t>& facets;         // that move
    const std::set<GEO::index_t>& inward_facets;  // of them: those that move into the solid
    const Detached_facets&        detached;       // of walls
};

// Writes the cut into destination and io_result, which is that of walls. Another state than cut: both are untouched.
[[nodiscard]] auto cut_extruded(const Extrude_cut_input& input, Geometry& destination, Extrude_faces_result& io_result) -> Extrude_cut_state;

// The triangles that the intersection left, as the facets they come from (extrude_cut_rebuild.cpp).
// cut_mesh has double places and the facet attributes above; is_solid is by facet of walls: a facet of the solid.
// False: a piece has no facet to come from, or no outline.
[[nodiscard]] auto rebuild_cut(
    const Geometry&             walls,
    const GEO::Mesh&            cut_mesh,
    const std::vector<bool>&    is_solid,
    double                      weld_distance,
    Geometry&                   destination,
    std::vector<GEO::index_t>&  out_facet_origins,  // by facet of destination: the facet of walls
    std::vector<GEO::index_t>&  out_corner_origins  // by corner of destination: the corner of walls it is, none for a new one
) -> bool;

} // namespace erhe::geometry::operation

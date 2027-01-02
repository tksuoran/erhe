#pragma once

#include "erhe_geometry/operation/extrude_faces.hpp"

#include <geogram/basic/numeric.h>

#include <glm/glm.hpp>

#include <cstdint>
#include <set>
#include <unordered_map>
#include <vector>

namespace erhe::geometry { class Geometry; }
namespace GEO { class Mesh; }

// Internal to extrude_faces(): Extrude_inward::cut (doc/erhe/geometry.md "Extrude cut").

namespace erhe::geometry::operation {

// Vertices of a cut closer than this share of the largest coordinate of the mesh are one.
inline constexpr double c_cut_weld = 1.0e-5;

// The share of the weld distance by which a wall on its neighbour leans out of the solid, and a floor at its reach goes through.
// It is above the rounding of a float, and low: a wall that leans past a corner meets a flat
// edge there at the margin over the sine between them, and the weld joins only what is within its distance.
inline constexpr double c_cut_margin = 0.1;

[[nodiscard]] auto get_cut_weld_distance(const GEO::Mesh& mesh) -> double;

// The distance of a cut: one within the margin of the reach goes through what is reached by the margin.
[[nodiscard]] auto get_cut_distance(float distance, double reach, double weld_distance) -> float;

// Whether the facet is within the weld distance of the plane of its normal. One that is not is cut as its triangles.
[[nodiscard]] auto is_planar_facet(const GEO::Mesh& mesh, GEO::index_t facet, double weld_distance) -> bool;

// What the triangles given to the intersection come from.
inline constexpr GEO::index_t c_cut_no_origin   = 0x7fffffffu; // a cap or a joint wall: it goes with the cut
inline constexpr GEO::index_t c_cut_volume_flag = 0x80000000u; // with a facet of the walls: of a swept volume, not of the solid
inline constexpr const char*  c_cut_origin_attribute  = "cut_origin";
inline constexpr const char*  c_cut_operand_attribute = "operand_bit"; // geogram's; bit 0 is the solid
inline constexpr const char*  c_cut_part_attribute    = "cut_part";    // 0 in a planar facet; else 1 + the triangle of its facet

class Extrude_cut_input
{
public:
    const Geometry&               source;
    const Geometry&               walls;          // extrude_faces() without the cut, at the distance of the cut
    const std::set<GEO::index_t>& facets;         // that move
    const std::set<GEO::index_t>& inward_facets;  // of them: those that move into the solid
    const Detached_facets&        detached;       // of walls
};

// The facets of a mesh, or other things with a box, by the cells of a grid that their boxes meet, to find those at a place.
class Facet_grid
{
public:
    class Box
    {
    public:
        glm::dvec3 low {0.0};
        glm::dvec3 high{0.0};
    };

    Facet_grid(const GEO::Mesh& mesh, double slack); // the boxes of the facets, wider by the slack on every side
    explicit Facet_grid(std::vector<Box>&& boxes);

    // The facets whose box meets the box given, each once, in no order.
    void find(const glm::dvec3& low, const glm::dvec3& high, std::vector<GEO::index_t>& out_facets);

private:

    [[nodiscard]] auto get_cell(const glm::dvec3& place) const -> glm::ivec3;
    [[nodiscard]] static auto get_key(const glm::ivec3& cell) -> uint64_t;

    double                                                  m_per_cell{1.0};
    std::vector<Box>                                        m_boxes;   // by facet
    std::vector<GEO::index_t>                               m_large;   // the facets in more cells than a cell list is worth
    std::unordered_map<uint64_t, std::vector<GEO::index_t>> m_cells;
    std::vector<GEO::index_t>                               m_seen_in; // by facet: the last search that gave it
    GEO::index_t                                            m_search{0};
};

class Extrude_cut_outcome
{
public:
    Extrude_cut_state state{Extrude_cut_state::none};
    GEO::index_t      facet{GEO::NO_INDEX}; // of the source: where there is no cut, the facet that the cause is at, if it has a place
};

// Writes the cut into destination and io_result, which is that of walls. Another state than cut: both are untouched.
[[nodiscard]] auto cut_extruded(const Extrude_cut_input& input, Geometry& destination, Extrude_faces_result& io_result) -> Extrude_cut_outcome;

// By facet of the walls.
class Cut_facets
{
public:
    std::vector<bool> is_solid; // of the solid, not of a swept volume
    std::vector<bool> is_kept;  // of a part of the solid that was not given to the intersection: it stays as it is
};

// The triangles that the intersection left, as the facets they come from (extrude_cut_rebuild.cpp).
// cut_mesh has double places and the facet attributes above.
// False: a piece has no facet to come from, or no outline; out_fault_origin is then the facet of walls it is of, if it has one.
[[nodiscard]] auto rebuild_cut(
    const Geometry&             walls,
    const GEO::Mesh&            cut_mesh,
    const Cut_facets&           facets,
    double                      weld_distance,
    Geometry&                   destination,
    std::vector<GEO::index_t>&  out_facet_origins,  // by facet of destination: the facet of walls
    std::vector<GEO::index_t>&  out_corner_origins, // by corner of destination: the corner of walls it is, none for a new one
    GEO::index_t&               out_fault_origin
) -> bool;

} // namespace erhe::geometry::operation

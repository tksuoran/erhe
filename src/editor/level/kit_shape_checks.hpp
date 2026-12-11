#pragma once

#include "level/kit_shape.hpp"

#include <glm/glm.hpp>

#include <string>
#include <vector>

namespace GEO { class Mesh; }

namespace editor {

class Kit_mesh_report
{
public:
    unsigned int             vertex_count   {0};
    unsigned int             facet_count    {0};
    unsigned int             triangle_count {0};
    unsigned int             component_count{0};
    glm::vec3                bounds_min     {0.0f};
    glm::vec3                bounds_max     {0.0f};
    std::vector<std::string> problems;

    [[nodiscard]] auto is_valid() const -> bool;
};

// R2.5: manifold, consistent winding, convex planar non-degenerate facets, no duplicates; a solid is closed with
// outward winding, a surface may have an open boundary.
[[nodiscard]] auto check_kit_mesh(const GEO::Mesh& mesh, Kit_mesh_kind mesh_kind = Kit_mesh_kind::solid) -> Kit_mesh_report;

// R2.4: the facets on the given side of the bounds fill that side's rectangle exactly. Empty when it holds.
[[nodiscard]] auto check_kit_seam_side(const GEO::Mesh& mesh, Kit_side side) -> std::string;

// R2.2: the base lies at y = 0 and sits at the origin by the given rule. Empty when it holds.
[[nodiscard]] auto check_kit_origin(const GEO::Mesh& mesh, Kit_origin_rule rule) -> std::string;

[[nodiscard]] auto count_kit_triangles(const GEO::Mesh& mesh) -> unsigned int;

// Bitwise equal positions and equal facets in equal order.
[[nodiscard]] auto kit_meshes_equal(const GEO::Mesh& lhs, const GEO::Mesh& rhs) -> bool;

// Generates the shape for the values and runs every check above that the definition states (R11.1).
[[nodiscard]] auto check_kit_shape(const Kit_parameter_values& values) -> Kit_mesh_report;

// Tolerances of the texture coordinate checks (doc/plans/level_kit_texcoords.md "Checks").
constexpr float c_kit_texcoord_zero_area       = 1.0e-6f; // K2: |uv area| at most this times the squared uv diagonal of the facet
constexpr float c_kit_texcoord_planar_density  = 1.0e-3f; // K4: a planar facet's metres per tile within this share of c_kit_metres_per_tile
constexpr float c_kit_texcoord_planar_shear    = 1.0e-3f; // K4: a planar facet's |cos| between dP/du and dP/dv at most this
constexpr float c_kit_texcoord_metric_factor   = 1.5f;    // K4: a metric facet at its widest within this factor
constexpr float c_kit_texcoord_taper_factor    = 1.5f;    // K4: a metric facet whose widest and narrowest differ beyond this is taper (U8)
constexpr float c_kit_texcoord_extreme_factor  = 4.0f;    // K4: beyond this factor at the widest is extreme stretch
constexpr float c_kit_texcoord_continuity      = 1.0e-4f; // K5: tiles, relative to max(1, |coordinate|)
constexpr float c_kit_texcoord_bounds_share    = 0.02f;   // K7: a bound within this share of the slot's span along its axis
constexpr float c_kit_texcoord_bounds_floor    = 1.0e-3f; // K7: and at least this many tiles
constexpr float c_kit_texcoord_normal_agree    = 0.999f;  // K5: corner normals at a vertex whose dot is below this mark a hard edge
constexpr float c_kit_tangent_right_angle      = 1.0e-3f; // K6: |dot(tangent, normal)| and |length(tangent) - 1| at most this
constexpr float c_kit_tangent_along_u          = 0.5f;    // K6: the tangent's dot with the facet's dP/du in the normal plane at least this

// What the texture coordinate checks K1 - K7 found, per shape (doc/plans/level_kit_texcoords.md "Checks"). Counts are
// facets (K1 and K6: corners, K5: edges, K7: slots).
class Kit_texcoord_report
{
public:
    unsigned int             facet_count       {0};
    unsigned int             missing           {0}; // K1 corners without a finite coordinate
    unsigned int             zero_area         {0}; // K2 facets
    unsigned int             mirrored          {0}; // K3 facets
    unsigned int             density           {0}; // K4 planar and metric facets outside their band (includes the extreme ones)
    unsigned int             extreme_stretch   {0}; // K4 metric and planar facets beyond c_kit_texcoord_extreme_factor
    unsigned int             taper             {0}; // K4 metric facets tapering beyond c_kit_texcoord_taper_factor (U8, not a failure; includes a ring narrower than the widest ring)
    unsigned int             discontinuous     {0}; // K5 smooth edges whose coordinates neither agree nor differ by a u translation
    unsigned int             pole              {0}; // K5 smooth edges ending at a fan apex (T7; not a failure)
    unsigned int             whole_seams       {0}; // K5 smooth edges that are a u translation by whole tiles (not a failure)
    unsigned int             fractional_seams  {0}; // K5 smooth edges that are a u translation by a fraction of a tile (Q2; judged by the reader)
    unsigned int             tangents          {0}; // K6 corners of the processed geometry without a tangent from set 0, off square or mirrored
    unsigned int             detail_bounds     {0}; // K7 slots whose bounds differ between detail values
    std::vector<std::string> problems;              // the first few failures, as text

    [[nodiscard]] auto failure_count() const -> unsigned int;
    [[nodiscard]] auto is_valid() const -> bool;
};

// K1 - K5 of the mesh. K3 reads the sign of the facet's uv area against its winding: kit coordinates have v running
// down the outward side (T4, map_fitted()), so an unmirrored facet, counter-clockwise outside, is clockwise in uv.
// normal_style and crease_degrees say which edges shade smooth, as process_kit_geometry() decides: none for
// Kit_normal_style::faceted, else the edges where the generator's corner normals agree at both ends
// (Kit_mesh_builder::set_smooth_from()), and the edges whose facet normals are within the crease angle, except where
// the generator gave different corner normals (Kit_mesh_builder::add_hard_edge()). Only edges between facets of one
// slot count.
[[nodiscard]] auto check_kit_texcoords(const GEO::Mesh& mesh, Kit_normal_style normal_style, float crease_degrees) -> Kit_texcoord_report;

// K6 of a processed geometry (make_kit_geometry(), make_kit_part_geometries()): adds the corners whose tangent is
// missing, not made from texture coordinate 0 (not along the facet's dP/du), off the right angle to the normal the piece
// shades with by normal_style, or has w other than +1.
void check_kit_tangents(const GEO::Mesh& mesh, Kit_normal_style normal_style, Kit_texcoord_report& report);

// K7: the number of slots whose texture-space bounds over their metric and fitted facets differ between the two meshes
// by more than c_kit_texcoord_bounds_share of the larger span along that axis, at least c_kit_texcoord_bounds_floor
// (a slot present in one only counts; planar facets map by T4 and are left out).
[[nodiscard]] auto count_kit_texcoord_bound_differences(const GEO::Mesh& lhs, const GEO::Mesh& rhs) -> unsigned int;

// Generates the shape for the values and runs K1 - K5 on it, K6 on the geometries its brush draws, and K7 against the mesh at the least detail and at detail 1
// when the shape follows the detail.
[[nodiscard]] auto check_kit_shape_texcoords(const Kit_parameter_values& values) -> Kit_texcoord_report;

} // namespace editor

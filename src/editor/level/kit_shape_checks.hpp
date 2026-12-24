#pragma once

#include "level/kit_shape.hpp"

#include <glm/glm.hpp>

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace GEO { class Mesh; }

namespace editor {

// Two vertices of a mesh this share of its extent apart, or less, were meant to be one, and an edge this short is none.
// The extent counts as a meter at least.
constexpr float c_kit_near_miss_distance = 1.0e-5f;

// The most triangles of a shape at its default values (R2.6).
constexpr unsigned int c_kit_triangle_ceiling = 2000;

// Whether two vertices within c_kit_near_miss_distance are a problem.
enum class Kit_near_miss : unsigned int {
    refused = 0,
    allowed_between_bodies // two vertices of one body are refused all the same
};

class Kit_mesh_report
{
public:
    unsigned int             vertex_count   {0};
    unsigned int             facet_count    {0};
    unsigned int             triangle_count {0};
    unsigned int             component_count{0};
    glm::vec3                bounds_min     {0.0f};
    glm::vec3                bounds_max     {0.0f};
    unsigned int             degenerate_facets{0}; // almost no area, a corner twice, or an edge of almost no length
    unsigned int             uneven_facets  {0}; // not planar
    unsigned int             concave_facets {0};
    unsigned int             open_edges     {0};
    unsigned int             folds          {0}; // edges, vertices and facets where the surface meets itself
    unsigned int             doubled_points {0}; // two vertices at one place or almost
    unsigned int             inward_bodies  {0};
    std::vector<std::string> problems;

    [[nodiscard]] auto is_valid() const -> bool;
};

// The first cause of the report for the author of a shape, with the node that helps; empty when no count is set.
// Vertices that no facet uses are no cause.
[[nodiscard]] auto describe_kit_mesh_problem(const Kit_mesh_report& report) -> std::string;

// R2.5: manifold, consistent winding, convex planar non-degenerate facets, no duplicates; a solid is closed with
// outward winding, a surface may have an open boundary.
[[nodiscard]] auto check_kit_mesh(const GEO::Mesh& mesh, Kit_mesh_kind mesh_kind = Kit_mesh_kind::solid, Kit_near_miss near_miss = Kit_near_miss::refused) -> Kit_mesh_report;

// Shapes of many separate leaves, two of which come this close by chance; check_kit_shape() allows it to them alone.
[[nodiscard]] auto get_kit_near_miss_shapes() -> std::span<const std::string_view>;

// R2.4: the facets on the given side of the bounds fill that side's rectangle exactly. Empty when it holds.
[[nodiscard]] auto check_kit_seam_side(const GEO::Mesh& mesh, Kit_side side) -> std::string;

// R2.2: the base lies at y = 0 and sits at the origin by the given rule. Empty when it holds.
[[nodiscard]] auto check_kit_origin(const GEO::Mesh& mesh, Kit_origin_rule rule) -> std::string;

[[nodiscard]] auto count_kit_triangles(const GEO::Mesh& mesh) -> unsigned int;

// Bitwise equal positions and equal facets in equal order.
[[nodiscard]] auto kit_meshes_equal(const GEO::Mesh& lhs, const GEO::Mesh& rhs) -> bool;

// Generates the shape for the values and runs every check above that the definition states (R11.1).
[[nodiscard]] auto check_kit_shape(const Kit_parameter_values& values) -> Kit_mesh_report;
// The same, generating into the given empty mesh, which the caller reads afterwards.
[[nodiscard]] auto check_kit_shape(const Kit_parameter_values& values, GEO::Mesh& mesh) -> Kit_mesh_report;

// Tolerances of the texture coordinate checks (doc/plans/level_kit_texcoords.md "Checks").
constexpr float c_kit_texcoord_zero_area       = 1.0e-6f; // K2: |uv area| at most this times the squared uv diagonal of the facet
constexpr float c_kit_texcoord_planar_density  = 1.0e-3f; // a planar facet's metres per tile within this share of c_kit_metres_per_tile
constexpr float c_kit_texcoord_planar_shear    = 1.0e-3f; // a planar facet's |cos| between dP/du and dP/dv at most this
constexpr float c_kit_texcoord_metric_factor   = 1.5f;    // a metric facet at its widest within this factor
constexpr float c_kit_texcoord_taper_factor    = 1.5f;    // a metric facet whose widest and narrowest differ beyond this is taper
constexpr float c_kit_texcoord_extreme_factor  = 4.0f;    // beyond this factor at the widest is extreme stretch
constexpr float c_kit_texcoord_continuity      = 1.0e-4f; // tiles, relative to max(1, |coordinate|)
constexpr float c_kit_texcoord_seam_period     = 2.0f;    // a seam by a stated period that is not whole tiles only below this
constexpr float c_kit_texcoord_bounds_share    = 0.02f;   // a bound within this share of the slot's span along its axis
constexpr float c_kit_texcoord_bounds_floor    = 1.0e-3f; // and at least this many tiles
constexpr float c_kit_texcoord_normal_agree    = 0.999f;  // corner normals at a vertex whose dot is below this mark a hard edge
constexpr float c_kit_tangent_right_angle      = 1.0e-3f; // |dot(tangent, normal)| and |length(tangent) - 1| at most this
constexpr float c_kit_tangent_along_u          = 0.5f;    // the tangent's dot with the facet's dP/du in the normal plane at least this

// What the texture coordinate checks K1 - K7 found, per shape (doc/plans/level_kit_texcoords.md "Checks"). Counts are
// facets (K1 and K6: corners, K5: edges, K7: slots).
class Kit_texcoord_report
{
public:
    unsigned int             facet_count       {0};
    unsigned int             setup             {0}; // checks that could not run: no generator, no part geometries, detail not settable
    unsigned int             missing           {0}; // K1 corners without a finite coordinate
    unsigned int             zero_area         {0}; // K2 facets
    unsigned int             mirrored          {0}; // K3 facets
    unsigned int             density           {0}; // K4 planar and metric facets outside their band (includes the extreme ones)
    unsigned int             extreme_stretch   {0}; // K4 metric and planar facets beyond c_kit_texcoord_extreme_factor
    unsigned int             taper             {0}; // K4 metric facets tapering beyond c_kit_texcoord_taper_factor (not a failure; includes a ring narrower than the widest ring)
    unsigned int             discontinuous     {0}; // K5 edges whose coordinates neither agree nor differ by an accepted seam
    unsigned int             pole              {0}; // K5 edges ending at a fan apex (not a failure)
    unsigned int             whole_seams       {0}; // K5 edges that are a translation by whole tiles (not a failure)
    unsigned int             fractional_seams  {0}; // K5 edges that are a translation by the facets' stated period below 2 tiles (not a failure)
    unsigned int             tangents          {0}; // K6 corners of the processed geometry without a tangent from set 0, off square or mirrored
    unsigned int             detail_bounds     {0}; // K7 slots whose bounds differ between detail values
    std::vector<std::string> problems;              // the first few failures, as text

    [[nodiscard]] auto failure_count() const -> unsigned int;
    [[nodiscard]] auto is_valid() const -> bool;
};

// K1 - K5 of the mesh (doc/plans/level_kit_texcoords.md "Checks"); K5 judges the edges between facets of one slot
// that shade smooth by the generator's corner normals or lie within crease_degrees, whatever the shading.
[[nodiscard]] auto check_kit_texcoords(const GEO::Mesh& mesh, float crease_degrees) -> Kit_texcoord_report;

// K6 of a processed geometry (make_kit_geometry(), make_kit_part_geometries()): adds the corners whose tangent is
// missing, not made from texture coordinate 0 (not along the facet's dP/du), off the right angle to the normal the piece
// shades with by normal_style, or has w other than +1.
void check_kit_tangents(const GEO::Mesh& mesh, Kit_normal_style normal_style, Kit_texcoord_report& report);

// the number of slots whose texture-space bounds over their metric and fitted facets differ between the two meshes
// by more than c_kit_texcoord_bounds_share of the larger span along that axis, at least c_kit_texcoord_bounds_floor
// (a slot present in one only counts; planar facets map as flat faces and are left out).
[[nodiscard]] auto count_kit_texcoord_bound_differences(const GEO::Mesh& lhs, const GEO::Mesh& rhs) -> unsigned int;

// Generates the shape for the values and runs K1 - K5 on it, K6 on the geometries its brush draws, and K7 against the mesh at the least detail and at detail 1
// when the shape follows the detail.
[[nodiscard]] auto check_kit_shape_texcoords(const Kit_parameter_values& values) -> Kit_texcoord_report;

} // namespace editor

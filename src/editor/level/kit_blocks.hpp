#pragma once

#include "level/kit_mesh_builder.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

// The shared building blocks of the kit shape generators (doc/editor/level_kit_shapes.md "Shared construction").

namespace editor {

// Turned about the upright through the origin: local +X toward `direction` (unit, level).
[[nodiscard]] auto make_kit_frame_turned (const glm::vec3& origin, const glm::vec3& direction) -> Kit_frame;
// Upright but leaning: a local point moves by `lean` (x, z) for each metre of its height.
[[nodiscard]] auto make_kit_frame_leaning(const glm::vec3& origin, const glm::vec2& lean) -> Kit_frame;
// Local +Z rising by `slope` for each metre toward +Z.
[[nodiscard]] auto make_kit_frame_sloping(const glm::vec3& origin, float slope) -> Kit_frame;
// Local +X rising by `rise` for each metre toward +X.
[[nodiscard]] auto make_kit_frame_rising (const glm::vec3& origin, float rise) -> Kit_frame;
// Local +Y along `direction` (unit), local +X as near down as it can be: a lying lathe with a ring side facing down.
[[nodiscard]] auto make_kit_frame_along  (const glm::vec3& origin, const glm::vec3& direction) -> Kit_frame;

// The length around a ring as a whole number of tiles where it is two tiles or more, else as it is (Q2).
[[nodiscard]] auto get_kit_around_length(float length) -> float;

// L3 of doc/plans/level_kit_texcoords.md.
enum class Kit_loft_wrap : unsigned int {
    closed = 0, // each ring a loop
    open        // each ring a row
};

enum class Kit_loft_end : unsigned int {
    polygon = 0, // the ring's polygon, or its convex pieces
    fan,         // triangles to a point
    paired,      // quads pairing point i with point point_count - 1 - i (an even count)
    open,        // nothing
    loop         // both ends: the last ring joins the first
};

enum class Kit_loft_cell : unsigned int {
    quad = 0,    // one planar quad
    diagonal_a,  // two triangles split from the cell's first point
    diagonal_b,  // two triangles split from the cell's second point
    alternating, // diagonal_a where (ring + point) is even, else diagonal_b
    mirrored     // diagonal_a where (point / mirror_run) is even, else diagonal_b
};

enum class Kit_loft_map : unsigned int {
    around = 0, // T6: s around the rings, t from the last ring toward the first
    along,      // T5: s along the rings, t around at its true length
    fitted      // point_s and ring_t as given, Kit_texture_kind::fitted
};

enum class Kit_loft_shading : unsigned int { by_angle = 0, smooth };

class Kit_loft
{
public:
    std::span<const glm::vec3>             points{};        // ring after ring; counter-clockwise seen from the last ring's end
    int                                    point_count{0};
    Kit_loft_wrap                          wrap     {Kit_loft_wrap::closed};
    Kit_loft_end                           first_end{Kit_loft_end::polygon};
    Kit_loft_end                           last_end {Kit_loft_end::polygon};
    glm::vec3                              first_point{0.0f}; // of a fan end
    glm::vec3                              last_point {0.0f};
    std::span<const std::vector<uint32_t>> cap_pieces{};    // a polygon end of a concave ring: its convex pieces, as at the last end
    Kit_loft_cell                          cell{Kit_loft_cell::quad};
    int                                    mirror_run{1};
    std::span<const Kit_loft_cell>         cells{};         // when given: per cell, band after band (quad, diagonal_a, diagonal_b)
    std::span<const uint32_t>              band_slots{};    // when given: per band; an end takes its band's
    std::span<const uint32_t>              cell_slots{};    // when given: per cell
    std::span<const uint32_t>              end_slots{};     // when given: the first end's, the last end's
    std::span<const uint32_t>              hard_rings{};    // rings whose loops are hard edges
    Kit_loft_shading                       shading{Kit_loft_shading::by_angle};
    std::span<const float>                 ring_w1{};       // inside a branch scope: per ring
    Kit_loft_map                           map{Kit_loft_map::around};
    float                                  around_length{0.0f}; // metres; 0: the longest ring's measured length
    std::span<const float>                 point_s{};       // when given: each point's share of the way around
    std::span<const float>                 ring_t{};        // when given: each ring's metres along from the first (a loop: one more, the closing ring)
    uint32_t                               seam_point{0};   // the point around with s = 0
    Kit_texture_frame                      flat_frame{};    // of polygon and paired ends and flat bands (N3)
};

// Returns the first vertex: ring r, point i is first + r * point_count + i; a fan end's point is added after the rings.
auto add_loft(Kit_mesh_builder& builder, const Kit_loft& loft) -> uint32_t;

// L4.
class Kit_lathe_ring
{
public:
    float radius{0.0f};
    float y     {0.0f};
};

enum class Kit_lathe_phase : unsigned int {
    point = 0, // a point of the ring on local +X
    side       // a side of the ring across local +X
};

enum class Kit_lathe_cap : unsigned int {
    polygon = 0, // the end ring's polygon
    point,       // a fan to a point on the axis
    loop         // no caps: the last ring joins the first (either cap value makes both)
};

// Rings around the frame's y, counter-clockwise seen from +y, the profile traced with the solid on its left: from the
// bottom outward, up and back inward. A band is planar quads.
class Kit_lathe
{
public:
    std::span<const Kit_lathe_ring> rings{};
    int                             segments{8};
    Kit_lathe_phase                 phase {Kit_lathe_phase::point};
    std::span<const glm::vec2>      plan{};        // when given: the outline (x, z) a ring scales, in place of the circle
    Kit_lathe_cap                   bottom{Kit_lathe_cap::polygon};
    Kit_lathe_cap                   top   {Kit_lathe_cap::polygon};
    float                           bottom_y{0.0f}; // of a point cap
    float                           top_y   {0.0f};
    std::span<const uint32_t>       band_slots{};  // when given: per band; a cap takes its band's
    std::span<const uint32_t>       end_slots{};
    std::span<const float>          point_scales{};  // when given: each point's share of the ring's radius
    std::span<const uint32_t>       hard_rings{};
};

// Point i of n of the unit ring as (x, z); mirror images about z = 0 are equal to the bit.
[[nodiscard]] auto get_kit_lathe_point(int i, int n, Kit_lathe_phase phase) -> glm::vec2;

// The outline point (x, z of the frame) nearest the piece's back on a standing ring, nearest down on a lying one (Q4).
[[nodiscard]] auto get_kit_seam_point(const Kit_frame& frame, std::span<const glm::vec2> outline) -> uint32_t;
auto add_lathe(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_lathe& lathe) -> uint32_t;
// A lathe of two rings of one radius with polygon caps.
auto add_prism(Kit_mesh_builder& builder, const Kit_frame& frame, int segments, float radius, float y0, float y1, Kit_lathe_phase phase = Kit_lathe_phase::point) -> uint32_t;
// The profile of a ring of rectangular section for a loop lathe, from its outer lower corner.
[[nodiscard]] auto make_kit_ring_profile(float inner_radius, float outer_radius, float y0, float y1) -> std::array<Kit_lathe_ring, 4>;

} // namespace editor

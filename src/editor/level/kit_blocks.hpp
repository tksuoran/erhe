#pragma once

#include "level/kit_mesh_builder.hpp"
#include "level/kit_shape.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

// The shared building blocks of the kit shape generators (doc/editor/level_kit_shapes.md "Shared construction").

namespace editor {

// The length around a ring as a whole number of tiles where it is two tiles or more, else as it is.
[[nodiscard]] auto get_kit_around_length(float length) -> float;

// Whether a loft's rings close.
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
    mirrored     // diagonal_b in the first half of each side of mirror_run points, diagonal_a in the second
};

enum class Kit_loft_map : unsigned int {
    around = 0, // s around the rings, t from the last ring toward the first
    along,      // s along the rings, t around at its true length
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
    int                                    mirror_run{1};   // mirrored: the points of one side of the ring
    std::span<const Kit_loft_cell>         cells{};         // when given: per cell, band after band (quad, diagonal_a, diagonal_b)
    std::span<const uint32_t>              band_slots{};    // when given: per band; an end takes its band's
    std::span<const uint32_t>              cell_slots{};    // when given: per cell
    std::span<const uint32_t>              end_slots{};     // when given: the first end's, the last end's
    std::span<const uint32_t>              end_cell_slots{}; // when given: per cell of the fan ends, the first end's first
    std::span<const uint32_t>              hard_rings{};    // rings whose loops are hard edges besides those around flat faces
    Kit_loft_shading                       shading{Kit_loft_shading::by_angle};
    std::span<const float>                 ring_w1{};       // inside a branch scope: per ring
    Kit_loft_map                           map{Kit_loft_map::around};
    float                                  around_length{0.0f}; // metres; 0: the longest ring's measured length
    std::span<const float>                 point_s{};       // when given: each point's share of the way around
    std::span<const float>                 ring_t{};        // when given: each ring's metres along from the first (a loop: one more, the closing ring)
    std::span<const float>                 end_t{};         // when given: the first and the last end's fan point's t as ring_t (around: t counts from the last one)
    std::span<const float>                 ring_s{};        // when given: each ring's s offset, a share of its period (a ring turned against the first)
    uint32_t                               seam_point{0};   // the point around with s = 0
    Kit_texture_frame                      flat_frame{};    // of polygon, paired and flat fan ends and flat bands
};

// A ring around a flat face (a polygon, paired or flat fan end, a flat band) that would shade smooth into its band is a
// hard edge, as are hard_rings; by_angle also the edges sharper than the builder's crease angle that reach them.
// Returns the first vertex: ring r, point i is first + r * point_count + i; a fan end's point is added after the rings.
auto add_loft(Kit_mesh_builder& builder, const Kit_loft& loft) -> uint32_t;

// The seam point of a loft's rings by get_kit_texture_seam_point(): the first ring's point nearest the back where the
// axis from the first ring's centre to the last's stands within 45 degrees of up, nearest down otherwise.
[[nodiscard]] auto get_kit_loft_texture_seam_point(std::span<const glm::vec3> points, int point_count) -> uint32_t;

// 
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
[[nodiscard]] auto c_str(Kit_lathe_phase phase) -> const char*;

enum class Kit_lathe_cap : unsigned int {
    polygon = 0, // the end ring's polygon
    point,       // a fan to a point on the axis
    loop         // no caps: the last ring joins the first (either cap value makes both)
};
[[nodiscard]] auto c_str(Kit_lathe_cap cap) -> const char*;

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
    std::span<const uint32_t>       hard_rings{};  // besides the rings around flat faces, which add_loft() names
    std::span<const float>          ring_t{};      // when given: each ring's metres along the profile (a loop: one more)
};

// Point i of n on the unit circle, (x, z) from +X toward -Z; mirror images are equal to the bit and axis points exact.
[[nodiscard]] auto get_kit_circle_point(int i, int n) -> glm::vec2;

// Point i of n of the unit ring as (x, z); mirror images about z = 0 are equal to the bit.
[[nodiscard]] auto get_kit_lathe_point(int i, int n, Kit_lathe_phase phase) -> glm::vec2;

// The outline point (x, z of the frame) nearest the piece's back on a standing ring, nearest down on a lying one.
[[nodiscard]] auto get_kit_texture_seam_point(const Kit_frame& frame, std::span<const glm::vec2> outline) -> uint32_t;
// The frame of the flat faces of a part in `frame` whose y is its axis: the frame itself standing, world up when it lies.
[[nodiscard]] auto get_kit_flat_frame(const Kit_frame& frame) -> Kit_texture_frame;
auto add_lathe(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_lathe& lathe) -> uint32_t;
// A lathe of two rings of one radius with polygon caps.
auto add_prism(Kit_mesh_builder& builder, const Kit_frame& frame, int segments, float radius, float y0, float y1, Kit_lathe_phase phase = Kit_lathe_phase::point) -> uint32_t;
// The profile of a ring of rectangular section for a loop lathe, from its outer lower corner.
[[nodiscard]] auto make_kit_ring_profile(float inner_radius, float outer_radius, float y0, float y1) -> std::array<Kit_lathe_ring, 4>;

// 
enum class Kit_extrusion_map : unsigned int {
    around = 0, // a standing solid: s around the outline from its first point, t from the front
    along       // a lying solid: s from the back to the front, t around the outline from its first point
};

class Kit_extrusion
{
public:
    std::span<const glm::vec3>             outline{};    // counter-clockwise seen from its front
    glm::vec3                              depth{0.0f};  // the back is the outline moved by it,
    std::span<const glm::vec3>             back{};       // or these points when given,
    std::optional<glm::vec3>               apex{};       // or this point: a pyramid
    std::span<const std::vector<uint32_t>> cap_pieces{}; // a concave outline: its convex pieces, as seen from the front
    Kit_extrusion_map                      map{Kit_extrusion_map::around};
    std::span<const uint32_t>              end_slots{};  // when given: the back's (or the apex fan's), the front's
    Kit_texture_frame                      flat_frame{}; // of the caps
};

// Returns the first vertex: the back ring, then the outline; with an apex the outline, then the apex.
auto add_extrusion(Kit_mesh_builder& builder, const Kit_extrusion& extrusion) -> uint32_t;

// 
class Kit_sweep_station
{
public:
    glm::vec3 center{0.0f};
    glm::vec3 side  {0.0f, 0.0f, 1.0f}; // scaled: a section factor of 1 reaches its end
    glm::vec3 up    {0.0f, 1.0f, 0.0f};
};

enum class Kit_sweep_path : unsigned int { open = 0, closed };

class Kit_sweep
{
public:
    std::span<const Kit_sweep_station> stations{};
    // (side, up) factors whose points run counter-clockwise seen from the path's end; with side = cross(up, travel)
    // that is counter-clockwise in (side, up).
    std::span<const glm::vec2>         section{};
    Kit_sweep_path                     path   {Kit_sweep_path::open};
    Kit_loft_cell                      cell   {Kit_loft_cell::quad};
    Kit_loft_shading                   shading{Kit_loft_shading::by_angle};
    Kit_branch_w1                      w1     {Kit_branch_w1::from_scope};
    std::span<const float>             station_s{}; // when given: each station's metres along (a closed path: one more)
    Kit_loft_end                       end    {Kit_loft_end::polygon}; // both ends of an open path: polygon or open
};

// The section along the stations, mapped along: s the arc length through the centres or station_s, t around the first
// station's section; an open path's end rings are hard edges when it shades smooth. Returns the first vertex.
auto add_sweep(Kit_mesh_builder& builder, const Kit_sweep& sweep) -> uint32_t;

// A wire along its stations (unit `up` and `side`): a sweep of four corners in triangles, between two end faces; its
// corners stand `half_up` off along `up` and `half_side` off along `side`; station_s, when given, is each station's
// metres along. Returns the first vertex (add_sweep()).
auto add_kit_wire(Kit_mesh_builder& builder, std::span<const Kit_sweep_station> points, float half_up, float half_side, std::span<const float> station_s = {}) -> uint32_t;
void add_kit_wire(Kit_mesh_builder& builder, std::span<const Kit_sweep_station> points, float half);
// Each ring's metres along from the first, of rings of point_count points: a band as long as its longest cell, so that
// cell is at the tile and the others denser.
void get_kit_longest_cell_t(std::span<const glm::vec3> points, int point_count, std::vector<float>& out_ring_t);
// Each point's share of the way around rings of point_count points (a loft's point_s): a column as wide as its widest
// cell over all rings, so that cell is at the tile and the others denser. Returns the length around, the columns' sum.
[[nodiscard]] auto get_kit_widest_cell_s(std::span<const glm::vec3> points, int point_count, Kit_loft_wrap wrap, std::vector<float>& out_point_s) -> float;
class Kit_loft_lengths
{
public:
    float along {0.0f}; // of the longest line through the rings
    float around{0.0f}; // of the longest ring
};
// Of rings of point_count points.
[[nodiscard]] auto get_kit_loft_lengths(std::span<const glm::vec3> points, int point_count, Kit_loft_wrap wrap) -> Kit_loft_lengths;
// The steepest facet of a loft in degrees from level, 180 facing down: its cells are diagonal_a, its rings closed; with a last point also the fan to it.
[[nodiscard]] auto get_kit_loft_steepest_degrees(std::span<const glm::vec3> points, int point_count, const std::optional<glm::vec3>& last_point) -> float;
// Each point's share of the way around closed rings (a loft's point_s): its run over all rings summed by their lengths, so
// no ring's own bulge decides where the others' points lie.
void get_kit_ring_shares(std::span<const glm::vec3> points, int point_count, std::vector<float>& out_point_s);
// The station_s of a wire by get_kit_longest_cell_t() over its four corners.
void get_kit_wire_station_s(std::span<const Kit_sweep_station> points, float half_up, float half_side, std::vector<float>& out_station_s);

// A plate with a bore: points holds four rings of point_count points, the rim at the base and at the top, the bore at
// the top and at the base, each counter-clockwise seen from the top. The rim wall and the bore wall are lofts mapped
// around, each by its own ring's length, from seam_point; the two faces between them map as flat faces from flat_frame.
void add_kit_bored_plate(Kit_mesh_builder& builder, std::span<const glm::vec3> points, int point_count, uint32_t seam_point, const Kit_texture_frame& flat_frame);

// A prism from the level outline at its top down to its copy moved by `depth` (downward); the outline may
// run either way around.
void add_kit_flat_prism(Kit_mesh_builder& builder, std::vector<glm::vec3> outline, const glm::vec3& depth);
// A convex outline (x, y), counter-clockwise seen from +Z, from z_front back to z_back: a standing tooth or member.
void add_kit_outline_prism(Kit_mesh_builder& builder, std::span<const glm::vec2> outline, float z_front, float z_back);

// 
enum class Kit_shell_rim : unsigned int {
    closed = 0, // the rim is a loop around the hub
    open        // the rim runs from its first point to its last; walls close the two ends to the hub
};

class Kit_leaf_shell
{
public:
    std::span<const glm::vec3> top{};          // the hub, then the rim points counter-clockwise about the upper face's normal
    glm::vec3                  offset{0.0f};   // from the upper face to the underside
    Kit_shell_rim              rim{Kit_shell_rim::closed};
    std::span<const uint32_t>  folds{};        // rim points (indices into top) whose spokes are hard edges
    Kit_leaf_frame             frame{};        // of map_fitted(); its upper face is the shell's
};

// A thin closed shell: a fan from the hub over the rim, the same moved by offset underneath, a wall of quads between
// the two rims and on an open rim the two end walls; the rim and the folds are hard edges. Mapped by map_fitted().
// Returns the first vertex: the upper points, then the underside's in the same order.
auto add_leaf_shell(Kit_mesh_builder& builder, const Kit_leaf_shell& shell) -> uint32_t;

// The frame of map_fitted() that bounds the points: along `direction` (unit, toward the tip) from the nearest to the
// farthest, across symmetric about the axis through `origin` to the widest; its upper face faces `normal` (unit, at
// right angles to the direction).
[[nodiscard]] auto make_kit_leaf_frame(std::span<const glm::vec3> points, const glm::vec3& origin, const glm::vec3& direction, const glm::vec3& normal) -> Kit_leaf_frame;

} // namespace editor

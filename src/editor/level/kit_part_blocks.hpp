#pragma once

#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"
#include "level/kit_profile.hpp"

#include <glm/glm.hpp>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace editor {

// What the part nodes take.
constexpr int c_min_kit_part_segments = 3;
constexpr int c_max_kit_part_segments = 256;
constexpr int c_last_kit_part_slot    = 15;

// The most points of a list in space: the rings of a loft, the stations of a sweep.
constexpr std::size_t c_max_kit_points = 4096;

// What the texture frame of a part is in.
enum class Kit_map_space : unsigned int {
    part = 0, // the part's coordinates: every copy of the part has the same map
    piece     // the piece's coordinates: one map runs on over the copies; the piece's own axes when no frame is given
};
[[nodiscard]] auto c_str(Kit_map_space space) -> const char*;

// Kit_mesh_builder::add_box(frame, lo, hi, map).
class Kit_box_part : public Kit_part_block
{
public:
    Kit_box_part(const glm::vec3& lo, const glm::vec3& hi, const Kit_box_map& map, Kit_map_space map_space);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    glm::vec3     m_lo;
    glm::vec3     m_hi;
    Kit_box_map   m_map;
    Kit_map_space m_map_space;
};

// add_prism(frame, segments, radius, y0, y1, phase).
class Kit_prism_part : public Kit_part_block
{
public:
    Kit_prism_part(int segments, float radius, float y0, float y1, Kit_lathe_phase phase);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    int             m_segments;
    float           m_radius;
    float           m_y0;
    float           m_y1;
    Kit_lathe_phase m_phase;
};

// add_lathe(frame, lathe) with the rings (radius, y) and the slots of the profile, and the outline (x, z) of the plan when there is one.
class Kit_lathe_part : public Kit_part_block
{
public:
    // The rings, the plan and the other spans of lathe are not read.
    Kit_lathe_part(const std::shared_ptr<const Kit_profile>& profile, const std::shared_ptr<const Kit_profile>& plan, const Kit_lathe& lathe);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

    [[nodiscard]] auto get_slot_count() const -> std::size_t override;

private:
    std::vector<Kit_lathe_ring>        m_rings;
    std::shared_ptr<const Kit_profile> m_plan;
    Kit_lathe                          m_lathe; // without spans
    std::vector<int>                   m_slots; // as Kit_profile::slots
};

// What an extrusion ends in at its back.
enum class Kit_extrusion_end : unsigned int {
    flat = 0, // the outline moved along the axis
    point     // a point: a pyramid
};
[[nodiscard]] auto c_str(Kit_extrusion_end end) -> const char*;
[[nodiscard]] auto c_str(Kit_extrusion_map map) -> const char*;

// Where an extrusion lies in its frame. The points of its outline are (z, y) for the axis x, (x, z) for y and (x, y) for z.
class Kit_extrusion_shape
{
public:
    Kit_axis                           axis {Kit_axis::z};
    float                              front{0.0f}; // along the axis; the front faces away from the back
    float                              back {0.0f};
    Kit_extrusion_end                  end  {Kit_extrusion_end::flat};
    glm::vec2                          point{0.0f}; // of the end, as the points of the outline
    Kit_extrusion_map                  map  {Kit_extrusion_map::around};
    Kit_map_space                      map_space{Kit_map_space::part}; // of the two ends
    std::vector<std::vector<uint32_t>> pieces;                         // the convex ones of a concave outline
    int                                front_slot{c_kit_part_own_slot};
    int                                back_slot {c_kit_part_own_slot};
};

[[nodiscard]] auto get_kit_extrusion_point(Kit_axis axis, const glm::vec2& point, float along) -> glm::vec3;
// Empty when the outline and the shape make a solid, whose outline runs counter-clockwise seen from the front.
[[nodiscard]] auto check_kit_extrusion(const Kit_profile& outline, const Kit_extrusion_shape& shape) -> std::string;

// add_extrusion() of an outline in the frame.
class Kit_extrusion_part : public Kit_part_block
{
public:
    Kit_extrusion_part(const std::shared_ptr<const Kit_profile>& outline, const Kit_extrusion_shape& shape);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_slot_count() const -> std::size_t override;

private:
    std::shared_ptr<const Kit_profile> m_outline;
    Kit_extrusion_shape                m_shape;
};

[[nodiscard]] auto c_str(Kit_loft_cell cell) -> const char*;
[[nodiscard]] auto c_str(Kit_loft_shading shading) -> const char*;

// What a loft ends in, of those of Kit_loft_end that a part states.
enum class Kit_loft_part_end : unsigned int {
    polygon = 0, // the ring's polygon, or its convex pieces
    point,       // triangles to a point
    open,        // nothing
    loop         // the last ring joins the first; of either end it is of both
};
[[nodiscard]] auto c_str(Kit_loft_part_end end) -> const char*;

enum class Kit_loft_part_map : unsigned int {
    around = 0, // s around the rings, t from the last ring toward the first
    along       // s along the rings, t around
};
[[nodiscard]] auto c_str(Kit_loft_part_map map) -> const char*;

// The texture's length around the rings of a loft and each point's share of it.
enum class Kit_loft_around : unsigned int {
    longest_ring = 0, // as measured along the longest ring
    widest_cell       // get_kit_widest_cell_s()
};
[[nodiscard]] auto c_str(Kit_loft_around around) -> const char*;

// The texture's length along the rings of a loft or the stations of a sweep.
enum class Kit_along : unsigned int {
    middle = 0,   // the block's own: the mean step of a loft's rings, the step of a sweep's centers
    longest_cell, // get_kit_longest_cell_t(); on a loop scaled to a whole number of tiles
    profile       // the length along the points of a profile, one for each ring or every k-th of more
};
[[nodiscard]] auto c_str(Kit_along along) -> const char*;

constexpr int c_kit_loft_seam_by_rule = -1; // get_kit_loft_texture_seam_point()

// add_loft() of closed rings of points in the frame, besides the points.
class Kit_loft_shape
{
public:
    [[nodiscard]] auto is_loop() const -> bool;

    int                                ring_points {4};
    Kit_loft_part_end                  first_end   {Kit_loft_part_end::polygon};
    Kit_loft_part_end                  last_end    {Kit_loft_part_end::polygon};
    glm::vec3                          first_point {0.0f}; // of an end in a point
    glm::vec3                          last_point  {0.0f};
    std::vector<std::vector<uint32_t>> pieces;             // the convex ones of the polygon ends, as at the last end
    std::vector<Kit_loft_cell>         cells;              // band after band; empty: quads
    std::vector<uint32_t>              hard_rings;
    std::vector<uint32_t>              hard_lines;         // points of a ring whose lines from ring to ring are hard edges
    Kit_loft_part_map                  map          {Kit_loft_part_map::around};
    Kit_loft_around                    around       {Kit_loft_around::longest_ring};
    float                              around_length{0.0f}; // metres; 0: by around
    Kit_along                          along        {Kit_along::middle};
    int                                seam_point   {c_kit_loft_seam_by_rule};
    int                                first_slot   {c_kit_part_own_slot}; // own: that of the band beside the end
    int                                last_slot    {c_kit_part_own_slot};
};

// Empty when they make a loft; the profile, which may be null, gives the bands their slots and the lengths along.
[[nodiscard]] auto check_kit_loft(const std::vector<glm::vec3>& points, const Kit_loft_shape& shape, const Kit_profile* profile) -> std::string;

class Kit_loft_part : public Kit_part_block
{
public:
    Kit_loft_part(const std::shared_ptr<const std::vector<glm::vec3>>& points, const std::shared_ptr<const Kit_profile>& profile, Kit_loft_shape&& shape);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_slot_count() const -> std::size_t override;

private:
    std::shared_ptr<const std::vector<glm::vec3>> m_points; // ring after ring
    std::shared_ptr<const Kit_profile>            m_profile;
    Kit_loft_shape                                m_shape;
};

// The section of a wire in shares of its half size, counter-clockwise in (side, up).
[[nodiscard]] auto get_kit_wire_section() -> const std::vector<glm::vec2>&;

// add_sweep() of an open path in the frame; add_kit_wire() is one of the wire section in diagonal_a cells.
class Kit_sweep_shape
{
public:
    std::vector<Kit_sweep_station> stations;
    std::vector<glm::vec2>         section;
    Kit_loft_cell                  cell   {Kit_loft_cell::quad};
    Kit_loft_shading               shading{Kit_loft_shading::by_angle};
    Kit_along                      along  {Kit_along::middle};
};
[[nodiscard]] auto check_kit_sweep(const Kit_sweep_shape& shape, const Kit_profile* profile) -> std::string;

class Kit_sweep_part : public Kit_part_block
{
public:
    Kit_sweep_part(const std::shared_ptr<const Kit_profile>& profile, Kit_sweep_shape&& shape);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    std::shared_ptr<const Kit_profile> m_profile;
    Kit_sweep_shape                    m_shape;
};

// add_kit_bored_plate() of an outline (x, z) around the frame's y, counter-clockwise seen from +y.
class Kit_bored_plate_shape
{
public:
    float bore  {0.25f}; // its radius
    float low_y {0.0f};
    float high_y{0.25f};
};
[[nodiscard]] auto check_kit_bored_plate(const Kit_profile& outline, const Kit_bored_plate_shape& shape) -> std::string;

class Kit_bored_plate_part : public Kit_part_block
{
public:
    Kit_bored_plate_part(const std::shared_ptr<const Kit_profile>& outline, const Kit_bored_plate_shape& shape);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    std::shared_ptr<const Kit_profile> m_outline;
    Kit_bored_plate_shape              m_shape;
};

// Whether two points lie so close that check_kit_mesh() takes them for one. The extent counts as a meter at least. Returns the
// first of the two neighbors, else the count.
[[nodiscard]] auto find_doubled_kit_point(const std::vector<glm::vec2>& points, Kit_loft_wrap wrap) -> std::size_t;
[[nodiscard]] auto get_doubled_kit_area(const std::vector<glm::vec2>& points) -> float;

// The polygons of a geometry; the frame places them.
class Kit_mesh_part : public Kit_part_block
{
public:
    explicit Kit_mesh_part(Kit_mesh_copy&& mesh);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    const Kit_mesh_copy m_mesh;
};

} // namespace editor

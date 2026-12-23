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

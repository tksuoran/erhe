#pragma once

#include "level/kit_frame.hpp"
#include "level/kit_part_list.hpp"

#include <glm/glm.hpp>

#include <array>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

// A wall around a room, between two outlines, with openings through it (doc/editor/level_kit_shapes.md "Building blocks").

namespace editor {

class Kit_mesh_builder;
class Kit_profile;

// A side of an opening, seen from above: from the outer face to the inner one, straight or by way of a point between.
class Kit_wall_jamb
{
public:
    [[nodiscard]] auto operator==(const Kit_wall_jamb&) const -> bool = default;

    glm::vec2                outer{0.0f};
    glm::vec2                inner{0.0f};
    std::optional<glm::vec2> throat{};
};

class Kit_wall_opening
{
public:
    std::array<Kit_wall_jamb, 2> jambs{}; // counter-clockwise seen from above; both have a throat, or none
    float                        low_y {0.0f};
    float                        high_y{0.0f};
};

// Points are (x, z) of a frame, around its y axis.
class Kit_ring_wall
{
public:
    std::span<const glm::vec2>        outer{};         // counter-clockwise seen from above, each point once around the axis
    std::span<const glm::vec2>        inner{};         // a point for each of the outer ones
    float                             low_y    {0.0f};
    float                             high_y   {1.0f};
    std::span<const Kit_wall_opening> openings{};      // those with equal jambs are over each other
    float                             clearance{0.0f}; // points nearer a jamb than this along the wall are left out
};

// Empty when the wall can be made.
[[nodiscard]] auto check_kit_ring_wall(const Kit_ring_wall& wall) -> std::string;
void add_kit_ring_wall(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_ring_wall& wall);

// add_kit_ring_wall() of two outlines in the frame.
class Kit_ring_wall_part : public Kit_part_block
{
public:
    // The spans of the wall are not read.
    Kit_ring_wall_part(const std::shared_ptr<const Kit_profile>& outer, const std::shared_ptr<const Kit_profile>& inner, std::vector<Kit_wall_opening>&& openings, const Kit_ring_wall& wall);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

    // The wall with its spans, which last as long as the part.
    [[nodiscard]] auto get_wall() const -> Kit_ring_wall;

private:
    std::shared_ptr<const Kit_profile> m_outer;
    std::shared_ptr<const Kit_profile> m_inner;
    std::vector<Kit_wall_opening>      m_openings;
    Kit_ring_wall                      m_wall;
};

} // namespace editor

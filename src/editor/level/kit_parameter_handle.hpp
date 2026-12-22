#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace erhe::math { class Aabb; }

// Viewport handles of a kit piece's dimension parameters (doc/editor/level_kit_shapes.md "Parameter handles"), scene free.
namespace editor {

class Kit_parameter_values;
enum class Kit_side : unsigned int; // kit_shape.hpp

enum class Kit_handle_kind : unsigned int {
    face = 0, // a rectangle on the side of the bounds the value sets
    line      // a segment from the origin plane (or a start parameter's reach) to a grip at the value's reach
};

enum class Kit_handle_span : unsigned int {
    centered = 0, // the value is the whole size across the origin plane, the handle half the value out
    from_base,    // the value is the reach from the origin plane (or from the start parameter's reach)
    inside,       // centered, but the piece's outer size does not follow (a door opening): the piece never moves
    proportional  // a face, for a size the mesh only follows (a tree's height): the bounds side as it is, the value scaled with it
};

// What a drag of a centered handle keeps; a from_base handle always keeps its base.
enum class Kit_handle_anchor : unsigned int {
    opposite_held = 0, // the opposite side stays: the piece moves half the change along the direction
    about_origin       // both sides grow, the piece stays
};

enum class Kit_handle_snap : unsigned int {
    off = 0,
    relative, // the value changes in multiples of the step
    absolute  // the value lands on multiples of the step
};

[[nodiscard]] auto c_str(Kit_handle_kind kind) -> const char*;
[[nodiscard]] auto c_str(Kit_handle_span span) -> const char*;
[[nodiscard]] auto c_str(Kit_handle_anchor anchor) -> const char*;

// The values of an enum parameter an entry applies at; without a parameter it applies at all values.
class Kit_handle_condition
{
public:
    std::string              parameter;
    std::vector<std::string> values;
};

class Kit_parameter_handle
{
public:
    std::string     parameter;                          // a float parameter in meters
    Kit_handle_kind kind           {Kit_handle_kind::face};
    Kit_side        side           {};                  // the local direction in which the value grows
    Kit_handle_span span           {Kit_handle_span::centered};
    glm::vec3       at             {0.5f};              // where it crosses the other two axes, in the bounds' 0 - 1 coordinates
    std::string     start_parameter;                    // line: starts at this from_base parameter's reach, not at the origin plane
    Kit_handle_condition condition;
};

// Where a handle is at a piece's values, in the piece's local frame.
class Kit_handle_shape
{
public:
    std::size_t handle_index{0};             // into Kit_shape_definition::handles
    float       reach       {0.0f};          // the grip's distance from the origin plane along the direction
    glm::vec3   grip        {0.0f};          // face: the rectangle's center; line: its end at the value's reach
    glm::vec3   direction   {0.0f};          // unit, the side's
    glm::vec3   start       {0.0f};          // line: its other end; face: the grip
    glm::vec3   axis_u      {0.0f};          // the two axes across the direction
    glm::vec3   axis_v      {0.0f};
    glm::vec3   side_center {0.0f};          // face: the bounds side's center
    glm::vec2   half_extents{0.0f};          // face: the bounds side's half sizes along axis_u and axis_v
};

class Kit_handle_drag_options
{
public:
    Kit_handle_anchor anchor   {Kit_handle_anchor::opposite_held};
    Kit_handle_snap   snap     {Kit_handle_snap::off};
    float             snap_step{0.0f};
};

[[nodiscard]] auto get_kit_side_axis     (Kit_side side) -> int;
[[nodiscard]] auto get_kit_side_direction(Kit_side side) -> glm::vec3;

// The handle at the values, bounds the mesh bounds at them; nullopt when its condition does not hold, or for a proportional
// one whose bounds side is (nearly) on the origin plane.
[[nodiscard]] auto get_kit_handle_shape(const Kit_parameter_values& values, const erhe::math::Aabb& bounds, std::size_t handle_index) -> std::optional<Kit_handle_shape>;

// Clears and fills the shapes of the handles that apply at the values, in the shape's order.
void get_kit_handle_shapes(const Kit_parameter_values& values, const erhe::math::Aabb& bounds, std::vector<Kit_handle_shape>& out_shapes);

// A drag of offset meters along the handle's direction from start_values, where it had the start_reach: writes the step's values (snapped, clamped to the
// parameter's range, the from-seed bit cleared when the value changed) and returns the piece's local translation; nullopt,
// out_values unspecified, when validate() refuses the values.
[[nodiscard]] auto apply_kit_handle_drag(
    const Kit_parameter_handle&    handle,
    const Kit_parameter_values&    start_values,
    float                          start_reach,
    float                          offset,
    const Kit_handle_drag_options& options,
    Kit_parameter_values&          out_values
) -> std::optional<glm::vec3>;

} // namespace editor

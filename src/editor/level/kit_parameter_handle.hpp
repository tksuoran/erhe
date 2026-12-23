#pragma once

#include "level/kit_handle_kind.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <optional>
#include <string>
#include <vector>

namespace erhe::math { class Aabb; }

// Viewport handles of a kit piece's dimension parameters (doc/editor/level_kit_shapes.md "Parameter handles"), scene free.
namespace editor {

class Kit_parameter_values;
enum class Kit_side : unsigned int; // kit_shape.hpp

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

[[nodiscard]] auto c_str(Kit_handle_span span) -> const char*;
[[nodiscard]] auto c_str(Kit_handle_anchor anchor) -> const char*;

// The values of an enum parameter an entry applies at; without a parameter it applies at all values.
class Kit_handle_condition
{
public:
    std::string              parameter;
    std::vector<std::string> values;

    [[nodiscard]] auto operator==(const Kit_handle_condition&) const -> bool = default;
};

enum class Kit_handle_unit : unsigned int {
    bounds_share = 0, // 0 - 1 from the bounds' minimum to their maximum
    from_origin       // meters from the origin plane, or a factor of a parameter's value
};

[[nodiscard]] auto c_str(Kit_handle_unit unit) -> const char*;

// Where a handle crosses one axis (doc/editor/level_kit_shapes.md "Parameter handles").
class Kit_handle_coordinate
{
public:
    Kit_handle_coordinate(const float share = 0.5f) : value{share} {}

    [[nodiscard]] auto get_position(const Kit_parameter_values& values, float bounds_min, float bounds_max) const -> float;

    Kit_handle_unit unit {Kit_handle_unit::bounds_share};
    float           value{0.5f};
    std::string     parameter; // from_origin: a float parameter in meters value is the factor of; none: value is in meters

    [[nodiscard]] auto operator==(const Kit_handle_coordinate&) const -> bool = default;
};

using Kit_handle_place = std::array<Kit_handle_coordinate, 3>;

[[nodiscard]] auto from_origin(float meters) -> Kit_handle_coordinate;
[[nodiscard]] auto from_origin(const char* parameter, float factor) -> Kit_handle_coordinate;

class Kit_parameter_handle
{
public:
    std::string     parameter;                          // a float parameter in meters
    Kit_handle_kind kind           {Kit_handle_kind::face};
    Kit_side        side           {};                  // the local direction in which the value grows
    Kit_handle_span span           {Kit_handle_span::centered};
    Kit_handle_place at;                                // where it crosses the other two axes; the own axis is not read
    std::string     start_parameter;                    // line: starts at this from_base parameter's reach, not at the origin plane
    Kit_handle_condition condition;

    [[nodiscard]] auto operator==(const Kit_parameter_handle&) const -> bool = default;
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

// Whether a handle of the span has an anchor to choose (Kit_handle_drag_options::anchor).
[[nodiscard]] auto has_kit_handle_anchor(Kit_handle_span span) -> bool;

[[nodiscard]] auto get_kit_side_axis     (Kit_side side) -> int;
[[nodiscard]] auto get_kit_side_direction(Kit_side side) -> glm::vec3;

// The handle at the values, bounds the mesh bounds at them; nullopt when its condition does not hold, or for a proportional
// one whose bounds side is (nearly) on the origin plane.
[[nodiscard]] auto get_kit_handle_shape(const Kit_parameter_values& values, const erhe::math::Aabb& bounds, std::size_t handle_index) -> std::optional<Kit_handle_shape>;

// Clears and fills the shapes of the handles that apply at the values, in the shape's order.
void get_kit_handle_shapes(const Kit_parameter_values& values, const erhe::math::Aabb& bounds, std::vector<Kit_handle_shape>& out_shapes);

// The value of a drag from start to value under the options' snap.
[[nodiscard]] auto snap_kit_handle_value(float start, float value, const Kit_handle_drag_options& options) -> float;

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

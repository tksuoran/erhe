#include "level/kit_parameter_handle.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shapes.hpp"

#include "erhe_math/aabb.hpp"

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

constexpr float c_min_proportional_share = 0.05f; // of the bounds' extent: a side nearer to the origin plane gives no factor

auto get_sign(const Kit_side side) -> float
{
    return ((static_cast<unsigned int>(side) % 2u) == 1u) ? 1.0f : -1.0f;
}

auto get_unit_axis(const int axis) -> glm::vec3
{
    glm::vec3 unit{0.0f};
    unit[axis] = 1.0f;
    return unit;
}

auto get_bounds_reach(const erhe::math::Aabb& bounds, const Kit_side side) -> float
{
    const int axis = get_kit_side_axis(side);
    return (get_sign(side) > 0.0f) ? bounds.max[axis] : -bounds.min[axis];
}

auto get_reach(const Kit_parameter_handle& handle, const Kit_parameter_values& values, const float base, const erhe::math::Aabb& bounds) -> float
{
    switch (handle.span) {
        case Kit_handle_span::proportional: return get_bounds_reach(bounds, handle.side);
        case Kit_handle_span::from_base:    return base + values.get_float(handle.parameter);
        default:                            return base + (0.5f * values.get_float(handle.parameter));
    }
}

auto is_condition_met(const Kit_handle_condition& condition, const Kit_parameter_values& values) -> bool
{
    return condition.parameter.empty() ||
        (std::find(condition.values.begin(), condition.values.end(), values.get_enum(condition.parameter)) != condition.values.end());
}

auto get_positive_side(const Kit_axis axis) -> Kit_side
{
    switch (axis) {
        case Kit_axis::x: return Kit_side::x_pos;
        case Kit_axis::y: return Kit_side::y_pos;
        case Kit_axis::z: return Kit_side::z_pos;
        default:          return Kit_side::x_pos;
    }
}

auto get_negative_side(const Kit_axis axis) -> Kit_side
{
    return static_cast<Kit_side>(static_cast<unsigned int>(get_positive_side(axis)) - 1u);
}

} // anonymous namespace

auto c_str(const Kit_handle_kind kind) -> const char*
{
    switch (kind) {
        case Kit_handle_kind::face: return "face";
        case Kit_handle_kind::line: return "line";
        default:                    return "?";
    }
}

auto c_str(const Kit_handle_span span) -> const char*
{
    switch (span) {
        case Kit_handle_span::centered:     return "centered";
        case Kit_handle_span::from_base:    return "from_base";
        case Kit_handle_span::inside:       return "inside";
        case Kit_handle_span::proportional: return "proportional";
        default:                            return "?";
    }
}

auto c_str(const Kit_handle_anchor anchor) -> const char*
{
    switch (anchor) {
        case Kit_handle_anchor::opposite_held: return "opposite_held";
        case Kit_handle_anchor::about_origin:  return "about_origin";
        default:                               return "?";
    }
}

auto c_str(const Kit_handle_unit unit) -> const char*
{
    switch (unit) {
        case Kit_handle_unit::bounds_share: return "bounds_share";
        case Kit_handle_unit::from_origin:  return "from_origin";
        default:                            return "?";
    }
}

auto has_kit_handle_anchor(const Kit_handle_span span) -> bool
{
    return span == Kit_handle_span::centered;
}

auto get_kit_side_axis(const Kit_side side) -> int
{
    return static_cast<int>(static_cast<unsigned int>(side) / 2u);
}

auto get_kit_side_direction(const Kit_side side) -> glm::vec3
{
    return get_sign(side) * get_unit_axis(get_kit_side_axis(side));
}

auto Kit_handle_coordinate::get_position(const Kit_parameter_values& values, const float bounds_min, const float bounds_max) const -> float
{
    if (unit == Kit_handle_unit::bounds_share) {
        return bounds_min + (value * (bounds_max - bounds_min));
    }
    return parameter.empty() ? value : (value * values.get_float(parameter));
}

auto from_origin(const float meters) -> Kit_handle_coordinate
{
    Kit_handle_coordinate coordinate{meters};
    coordinate.unit = Kit_handle_unit::from_origin;
    return coordinate;
}

auto from_origin(const char* const parameter, const float factor) -> Kit_handle_coordinate
{
    Kit_handle_coordinate coordinate = from_origin(factor);
    coordinate.parameter = parameter;
    return coordinate;
}

auto get_kit_handle_shape(const Kit_parameter_values& values, const erhe::math::Aabb& bounds, const std::size_t handle_index) -> std::optional<Kit_handle_shape>
{
    const Kit_shape_definition* const shape = values.get_shape();
    if ((shape == nullptr) || (handle_index >= shape->handles.size())) {
        return std::nullopt;
    }
    const Kit_parameter_handle& handle = shape->handles[handle_index];
    if (!is_condition_met(handle.condition, values)) {
        return std::nullopt;
    }
    const glm::vec3 center = bounds.center();
    const glm::vec3 size   = bounds.diagonal();
    const int       axis   = get_kit_side_axis(handle.side);
    const int       u      = (axis + 1) % 3;
    const int       v      = (axis + 2) % 3;
    const float     sign   = get_sign(handle.side);
    const float     base   = handle.start_parameter.empty() ? 0.0f : values.get_float(handle.start_parameter);
    const float     reach  = get_reach(handle, values, base, bounds);
    if ((handle.span == Kit_handle_span::proportional) && !((reach > 0.0f) && (reach >= (c_min_proportional_share * size[axis])))) {
        return std::nullopt;
    }

    Kit_handle_shape handle_shape{
        .handle_index = handle_index,
        .reach        = reach,
        .direction    = get_kit_side_direction(handle.side),
        .axis_u       = get_unit_axis(u),
        .axis_v       = get_unit_axis(v)
    };
    handle_shape.grip[u]    = handle.at[u].get_position(values, bounds.min[u], bounds.max[u]);
    handle_shape.grip[v]    = handle.at[v].get_position(values, bounds.min[v], bounds.max[v]);
    handle_shape.grip[axis] = sign * reach;
    handle_shape.start      = handle_shape.grip;
    if (handle.kind == Kit_handle_kind::face) {
        handle_shape.side_center       = center;
        handle_shape.side_center[axis] = sign * reach;
        handle_shape.half_extents      = glm::vec2{0.5f * size[u], 0.5f * size[v]};
    } else {
        handle_shape.start[axis] = sign * base;
    }
    return handle_shape;
}

void get_kit_handle_shapes(const Kit_parameter_values& values, const erhe::math::Aabb& bounds, std::vector<Kit_handle_shape>& out_shapes)
{
    out_shapes.clear();
    const Kit_shape_definition* const shape = values.get_shape();
    if (shape == nullptr) {
        return;
    }
    for (std::size_t i = 0, end = shape->handles.size(); i < end; ++i) {
        const std::optional<Kit_handle_shape> handle_shape = get_kit_handle_shape(values, bounds, i);
        if (handle_shape.has_value()) {
            out_shapes.push_back(handle_shape.value());
        }
    }
}

auto snap_kit_handle_value(const float start, const float value, const Kit_handle_drag_options& options) -> float
{
    if ((options.snap == Kit_handle_snap::off) || !(options.snap_step > 0.0f)) {
        return value;
    }
    const float step = options.snap_step;
    return (options.snap == Kit_handle_snap::absolute)
        ? (std::round(value / step) * step)
        : (start + (std::round((value - start) / step) * step));
}

auto apply_kit_handle_drag(
    const Kit_parameter_handle&    handle,
    const Kit_parameter_values&    start_values,
    const float                    start_reach,
    const float                    offset,
    const Kit_handle_drag_options& options,
    Kit_parameter_values&          out_values
) -> std::optional<glm::vec3>
{
    const Kit_shape_definition* shape = start_values.get_shape();
    if (shape == nullptr) {
        return std::nullopt;
    }
    const std::optional<std::size_t> index = shape->find_parameter(handle.parameter);
    if (!index.has_value() || (shape->parameters[index.value()].type != Kit_parameter_type::float_value)) {
        return std::nullopt;
    }
    const Kit_parameter& parameter     = shape->parameters[index.value()];
    const bool           opposite_held = has_kit_handle_anchor(handle.span) && (options.anchor == Kit_handle_anchor::opposite_held);
    const bool           both_sides    = (handle.span != Kit_handle_span::from_base) && !opposite_held;
    const bool           proportional  = (handle.span == Kit_handle_span::proportional);
    const float          start         = start_values.get_float(handle.parameter);
    if (proportional && !(start_reach > 0.0f)) {
        return std::nullopt;
    }
    const float          gain          = proportional ? (start / start_reach) : (both_sides ? 2.0f : 1.0f);
    float                value         = start + (gain * offset);
    value = snap_kit_handle_value(start, value, options);
    // validate() accepts a start value outside the declared range: the drag does not pull it in at once.
    value = std::clamp(value, std::min(parameter.float_min, start), std::max(parameter.float_max, start));

    out_values = start_values;
    if (value != start) {
        out_values.set_float(handle.parameter, value);
        out_values.set_value_source(index.value(), Kit_value_source::explicit_value);
    }
    if (!out_values.validate().empty()) {
        return std::nullopt;
    }
    if (!opposite_held) {
        return glm::vec3{0.0f};
    }
    return get_kit_side_direction(handle.side) * (0.5f * (value - start));
}

void add_face_handle(Kit_shape_definition& shape, const char* const name, const Kit_side side, const Kit_handle_condition& condition, const Kit_handle_place& at)
{
    shape.handles.push_back(Kit_parameter_handle{.parameter = name, .kind = Kit_handle_kind::face, .side = side, .span = Kit_handle_span::centered, .at = at, .condition = condition});
}

void add_face_handles(Kit_shape_definition& shape, const char* const name, const Kit_axis axis, const Kit_handle_condition& condition, const Kit_handle_place& at)
{
    for (const Kit_side side : {get_positive_side(axis), get_negative_side(axis)}) {
        add_face_handle(shape, name, side, condition, at);
    }
}

void add_top_face_handle(Kit_shape_definition& shape, const char* const name, const Kit_handle_condition& condition, const Kit_handle_place& at)
{
    shape.handles.push_back(Kit_parameter_handle{.parameter = name, .kind = Kit_handle_kind::face, .side = Kit_side::y_pos, .span = Kit_handle_span::from_base, .at = at, .condition = condition});
}

void add_box_handles(Kit_shape_definition& shape, const char* const x_name, const char* const y_name, const char* const z_name)
{
    add_face_handles   (shape, x_name, Kit_axis::x);
    add_top_face_handle(shape, y_name);
    add_face_handles   (shape, z_name, Kit_axis::z);
}

void add_proportional_handles(Kit_shape_definition& shape, const char* const name, const std::initializer_list<Kit_side> sides, const Kit_handle_condition& condition, const Kit_handle_place& at)
{
    for (const Kit_side side : sides) {
        shape.handles.push_back(Kit_parameter_handle{.parameter = name, .kind = Kit_handle_kind::face, .side = side, .span = Kit_handle_span::proportional, .at = at, .condition = condition});
    }
}

void add_line_handles(Kit_shape_definition& shape, const char* const name, const Kit_axis axis, const Kit_handle_span span, const Kit_handle_place& at, const Kit_handle_condition& condition)
{
    for (const Kit_side side : {get_positive_side(axis), get_negative_side(axis)}) {
        shape.handles.push_back(Kit_parameter_handle{.parameter = name, .kind = Kit_handle_kind::line, .side = side, .span = span, .at = at, .condition = condition});
    }
}

void add_from_base_handle(Kit_shape_definition& shape, const char* const name, const Kit_side side, const Kit_handle_place& at, const char* const start_parameter, const Kit_handle_condition& condition)
{
    shape.handles.push_back(
        Kit_parameter_handle{.parameter = name, .kind = Kit_handle_kind::line, .side = side, .span = Kit_handle_span::from_base, .at = at, .start_parameter = start_parameter, .condition = condition}
    );
}

} // namespace editor

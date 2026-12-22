#include "level/kit_parameter_handle.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shapes.hpp"

#include "erhe_math/aabb.hpp"

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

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

auto get_reach(const Kit_parameter_handle& handle, const float value) -> float
{
    return (handle.span == Kit_handle_span::from_base) ? value : (0.5f * value);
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
        case Kit_handle_span::centered:  return "centered";
        case Kit_handle_span::from_base: return "from_base";
        case Kit_handle_span::inside:    return "inside";
        default:                         return "?";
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

auto get_kit_side_axis(const Kit_side side) -> int
{
    return static_cast<int>(static_cast<unsigned int>(side) / 2u);
}

auto get_kit_side_direction(const Kit_side side) -> glm::vec3
{
    return get_sign(side) * get_unit_axis(get_kit_side_axis(side));
}

void get_kit_handle_shapes(const Kit_parameter_values& values, const erhe::math::Aabb& bounds, std::vector<Kit_handle_shape>& out_shapes)
{
    out_shapes.clear();
    const Kit_shape_definition* shape = values.get_shape();
    if (shape == nullptr) {
        return;
    }
    const glm::vec3 center = bounds.center();
    const glm::vec3 size   = bounds.diagonal();
    for (std::size_t i = 0, end = shape->handles.size(); i < end; ++i) {
        const Kit_parameter_handle& handle = shape->handles[i];
        const int   axis  = get_kit_side_axis(handle.side);
        const int   u     = (axis + 1) % 3;
        const int   v     = (axis + 2) % 3;
        const float sign  = get_sign(handle.side);
        const float base  = handle.start_parameter.empty() ? 0.0f : values.get_float(handle.start_parameter);
        const float reach = base + get_reach(handle, values.get_float(handle.parameter));

        Kit_handle_shape handle_shape{
            .handle_index = i,
            .direction    = get_kit_side_direction(handle.side),
            .axis_u       = get_unit_axis(u),
            .axis_v       = get_unit_axis(v)
        };
        if (handle.kind == Kit_handle_kind::face) {
            handle_shape.grip         = center;
            handle_shape.grip[axis]   = sign * reach;
            handle_shape.start        = handle_shape.grip;
            handle_shape.half_extents = glm::vec2{0.5f * size[u], 0.5f * size[v]};
        } else {
            handle_shape.start[u]    = bounds.min[u] + (handle.at[u] * size[u]);
            handle_shape.start[v]    = bounds.min[v] + (handle.at[v] * size[v]);
            handle_shape.start[axis] = sign * base;
            handle_shape.grip        = handle_shape.start;
            handle_shape.grip[axis]  = sign * reach;
        }
        out_shapes.push_back(handle_shape);
    }
}

auto apply_kit_handle_drag(
    const Kit_parameter_handle&    handle,
    const Kit_parameter_values&    start_values,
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
    const Kit_parameter& parameter    = shape->parameters[index.value()];
    const bool           opposite_held = (handle.span == Kit_handle_span::centered) && (options.anchor == Kit_handle_anchor::opposite_held);
    const bool           both_sides    = (handle.span != Kit_handle_span::from_base) && !opposite_held;
    const float          start        = start_values.get_float(handle.parameter);
    float                value        = start + ((both_sides ? 2.0f : 1.0f) * offset);
    if ((options.snap != Kit_handle_snap::off) && (options.snap_step > 0.0f)) {
        const float step = options.snap_step;
        value = (options.snap == Kit_handle_snap::absolute)
            ? (std::round(value / step) * step)
            : (start + (std::round((value - start) / step) * step));
    }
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

void add_face_handles(Kit_shape_definition& shape, const char* const name, const Kit_axis axis)
{
    for (const Kit_side side : {get_positive_side(axis), get_negative_side(axis)}) {
        shape.handles.push_back(Kit_parameter_handle{.parameter = name, .kind = Kit_handle_kind::face, .side = side, .span = Kit_handle_span::centered});
    }
}

void add_top_face_handle(Kit_shape_definition& shape, const char* const name)
{
    shape.handles.push_back(Kit_parameter_handle{.parameter = name, .kind = Kit_handle_kind::face, .side = Kit_side::y_pos, .span = Kit_handle_span::from_base});
}

void add_box_handles(Kit_shape_definition& shape, const char* const x_name, const char* const y_name, const char* const z_name)
{
    add_face_handles   (shape, x_name, Kit_axis::x);
    add_top_face_handle(shape, y_name);
    add_face_handles   (shape, z_name, Kit_axis::z);
}

void add_line_handles(Kit_shape_definition& shape, const char* const name, const Kit_axis axis, const Kit_handle_span span, const glm::vec3& at)
{
    for (const Kit_side side : {get_positive_side(axis), get_negative_side(axis)}) {
        shape.handles.push_back(Kit_parameter_handle{.parameter = name, .kind = Kit_handle_kind::line, .side = side, .span = span, .at = at});
    }
}

void add_from_base_handle(Kit_shape_definition& shape, const char* const name, const Kit_side side, const glm::vec3& at, const char* const start_parameter)
{
    shape.handles.push_back(Kit_parameter_handle{.parameter = name, .kind = Kit_handle_kind::line, .side = side, .span = Kit_handle_span::from_base, .at = at, .start_parameter = start_parameter});
}

} // namespace editor

#include "kit_shape_test_support.hpp"

#include "level/kit_parameter_handle.hpp"
#include "level/kit_piece_handle_drag.hpp"
#include "level/kit_shape.hpp"
#include "level/kit_shapes.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_math/aabb.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

// Tests of the parameter handle declarations and their mapping (kit_parameter_handle.cpp).
namespace {

using editor::Kit_handle_anchor;
using editor::Kit_parameter;
using editor::Kit_handle_drag_options;
using editor::Kit_handle_kind;
using editor::Kit_handle_shape;
using editor::Kit_handle_snap;
using editor::Kit_handle_span;
using editor::Kit_parameter_handle;
using editor::Kit_parameter_values;
using editor::Kit_shape_definition;
using editor::Kit_side;
using editor::Kit_value_source;
using namespace editor::kit_test;

constexpr float c_tolerance = 1.0e-4f; // 0.1 mm

// The least and the most the bounds side of a proportional handle moves, in shares of the drag.
constexpr float c_least_side_share = 0.5f;
constexpr float c_most_side_share  = 1.25f;

auto find_handle(const Kit_shape_definition& shape, const char* parameter, const Kit_side side) -> const Kit_parameter_handle&
{
    for (const Kit_parameter_handle& handle : shape.handles) {
        if ((handle.parameter == parameter) && (handle.side == side)) {
            return handle;
        }
    }
    ADD_FAILURE() << shape.id << " has no handle of " << parameter << " on " << editor::c_str(side);
    return shape.handles.front();
}

auto get_side_position(const erhe::math::Aabb& bounds, const Kit_side side) -> float
{
    const int axis = editor::get_kit_side_axis(side);
    return ((static_cast<unsigned int>(side) % 2u) == 1u) ? bounds.max[axis] : bounds.min[axis];
}

auto get_opposite(const Kit_side side) -> Kit_side
{
    return static_cast<Kit_side>(static_cast<unsigned int>(side) ^ 1u);
}

auto translated(const erhe::math::Aabb& bounds, const glm::vec3& translation) -> erhe::math::Aabb
{
    return erhe::math::Aabb{.min = bounds.min + translation, .max = bounds.max + translation};
}

auto drag(const Kit_parameter_handle& handle, const Kit_parameter_values& start, const float offset, const Kit_handle_drag_options& options, Kit_parameter_values& out_values) -> glm::vec3
{
    const float reach = (handle.span == Kit_handle_span::proportional)
        ? std::abs(get_side_position(editor::get_kit_geometry_bounds(start), handle.side))
        : 0.0f; // the other spans do not read it
    const std::optional<glm::vec3> translation = editor::apply_kit_handle_drag(handle, start, reach, offset, options, out_values);
    EXPECT_TRUE(translation.has_value()) << start.get_shape()->id << " " << handle.parameter;
    return translation.value_or(glm::vec3{0.0f});
}

// The value sets of a handle's bounds test: the defaults and the derived values of the seed sweep, each at every value the
// handle's condition names.
auto handle_value_sets(const Kit_shape_definition& shape, const Kit_parameter_handle& handle) -> std::vector<Kit_parameter_values>
{
    std::vector<Kit_parameter_values> sets{defaults(shape)};
    for (const int seed : derive_seeds()) {
        sets.push_back(all_derived(shape, seed));
    }
    if (handle.condition.parameter.empty()) {
        return sets;
    }
    std::vector<Kit_parameter_values> conditional_sets;
    for (const std::string& value : handle.condition.values) {
        for (Kit_parameter_values values : sets) {
            EXPECT_TRUE(values.set_enum(handle.condition.parameter, value)) << shape.id << " " << handle.condition.parameter << " " << value;
            conditional_sets.push_back(values);
        }
    }
    return conditional_sets;
}

// How far a face handle's plane is from its bounds side at the values.
auto get_plane_error(const Kit_parameter_values& values, const std::size_t handle_index) -> float
{
    const Kit_side                        side   = values.get_shape()->handles[handle_index].side;
    const erhe::math::Aabb                bounds = editor::get_kit_geometry_bounds(values);
    const std::optional<Kit_handle_shape> shape  = editor::get_kit_handle_shape(values, bounds, handle_index);
    EXPECT_TRUE(shape.has_value()) << values.get_shape()->id << " handle " << handle_index << " at " << values.to_canonical_text();
    return shape.has_value() ? std::abs(shape.value().grip[editor::get_kit_side_axis(side)] - get_side_position(bounds, side)) : std::numeric_limits<float>::max();
}

// The motion of the handle's bounds side along its direction, in shares of the drag.
auto get_side_share(const Kit_parameter_values& start, const std::size_t handle_index, const float offset) -> float
{
    const Kit_parameter_handle& handle = start.get_shape()->handles[handle_index];
    Kit_parameter_values values;
    drag(handle, start, offset, {}, values);
    const float sign   = editor::get_kit_side_direction(handle.side)[editor::get_kit_side_axis(handle.side)];
    const float before = get_side_position(editor::get_kit_geometry_bounds(start),  handle.side);
    const float after  = get_side_position(editor::get_kit_geometry_bounds(values), handle.side);
    return (sign * (after - before)) / offset;
}

// One drag of one handle at one value set: the face side (or the line grip) moves by d, the value by d or 2 d, and the
// opposite face stays (held, from_base) or moves by d the other way (about the origin).
void expect_drag_follows(const Kit_parameter_values& start, const std::size_t handle_index, const Kit_handle_anchor anchor)
{
    const Kit_shape_definition& shape     = *start.get_shape();
    const Kit_parameter_handle& handle    = shape.handles[handle_index];
    const Kit_parameter&        parameter = shape.parameters[shape.find_parameter(handle.parameter).value()];
    const bool  about_origin = (handle.span == Kit_handle_span::inside) || ((handle.span == Kit_handle_span::centered) && (anchor == Kit_handle_anchor::about_origin));
    const float factor       = about_origin ? 2.0f : 1.0f;
    const float start_value  = start.get_float(handle.parameter);
    // 0.1 m where the range has room for it either way, else a quarter of the room above.
    const float room_above   = parameter.float_max - start_value;
    const float room_below   = start_value - parameter.float_min;
    const float d            = (room_above >= 0.2f) ? 0.1f : ((room_below >= 0.2f) ? -0.1f : (0.25f * room_above));
    ASSERT_GT(std::abs(d), 0.0f) << shape.id << " " << handle.parameter;
    const std::string where  = fmt::format("{} {} {} {} at {}", shape.id, handle.parameter, editor::c_str(handle.side), editor::c_str(anchor), start.to_canonical_text());

    Kit_parameter_values values;
    const glm::vec3 translation = drag(handle, start, d, Kit_handle_drag_options{.anchor = anchor}, values);
    EXPECT_NEAR(values.get_float(handle.parameter), start_value + (factor * d), 1.0e-5f) << where;

    const erhe::math::Aabb before = editor::get_kit_geometry_bounds(start);
    const erhe::math::Aabb after  = translated(editor::get_kit_geometry_bounds(values), translation);
    const int   axis = editor::get_kit_side_axis(handle.side);
    const float sign = editor::get_kit_side_direction(handle.side)[axis];

    const std::optional<Kit_handle_shape> shape_before = editor::get_kit_handle_shape(start,  before, handle_index);
    const std::optional<Kit_handle_shape> shape_after  = editor::get_kit_handle_shape(values, editor::get_kit_geometry_bounds(values), handle_index);
    ASSERT_TRUE(shape_before.has_value() && shape_after.has_value()) << where;
    const float grip_before = shape_before.value().grip[axis];
    const float grip_after  = shape_after .value().grip[axis] + translation[axis];
    EXPECT_NEAR(grip_after, grip_before + (sign * d), c_tolerance) << where << ": grip";

    if (handle.kind != Kit_handle_kind::face) {
        return;
    }
    EXPECT_NEAR(get_side_position(after, handle.side), get_side_position(before, handle.side) + (sign * d), c_tolerance) << where << ": side";
    const Kit_side opposite      = get_opposite(handle.side);
    const float    opposite_move = about_origin ? (-sign * d) : 0.0f;
    EXPECT_NEAR(get_side_position(after, opposite), get_side_position(before, opposite) + opposite_move, c_tolerance) << where << ": opposite side";
}

// The starter shapes and their handles (doc/editor/level_kit_shapes.md "Parameter handles").
TEST(Kit_parameter_handle, starter_shapes_declare_handles)
{
    for (const char* id : {
        "basic.block", "basic.wedge", "basic.cylinder", "basic.stairs", "basic.floor_slab",
        "architecture.wall", "architecture.door_wall", "architecture.pillar", "architecture.arch"
    }) {
        EXPECT_FALSE(get_shape(id).handles.empty()) << id;
    }
    EXPECT_EQ(get_shape("basic.block").handles.size(), 5u);
    EXPECT_EQ(get_shape("architecture.door_wall").handles.size(), 8u);
    EXPECT_EQ(get_shape("architecture.arch").handles.size(), 6u);
}

// Every handle names a float parameter in meters (as do a line's start and a place).
TEST(Kit_parameter_handle, handles_name_length_parameters)
{
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        for (const Kit_parameter_handle& handle : shape.handles) {
            std::vector<std::string> names{handle.parameter};
            if (!handle.start_parameter.empty()) {
                names.push_back(handle.start_parameter);
            }
            for (const editor::Kit_handle_coordinate& coordinate : handle.at) {
                if (coordinate.unit == editor::Kit_handle_unit::bounds_share) {
                    EXPECT_TRUE((coordinate.value >= 0.0f) && (coordinate.value <= 1.0f) && coordinate.parameter.empty()) << shape.id << " " << handle.parameter;
                } else if (!coordinate.parameter.empty()) {
                    names.push_back(coordinate.parameter);
                }
            }
            for (const std::string& name : names) {
                const std::optional<std::size_t> index = shape.find_parameter(name);
                ASSERT_TRUE(index.has_value()) << shape.id << " " << name;
                EXPECT_EQ(shape.parameters[index.value()].type, editor::Kit_parameter_type::float_value) << shape.id << " " << name;
                EXPECT_EQ(shape.parameters[index.value()].unit, editor::Kit_unit::meters) << shape.id << " " << name;
            }
            EXPECT_TRUE(handle.start_parameter.empty() || (handle.kind == Kit_handle_kind::line)) << shape.id << " " << handle.parameter;
            EXPECT_TRUE((handle.span != Kit_handle_span::proportional) || (handle.kind == Kit_handle_kind::face)) << shape.id << " " << handle.parameter;
        }
    }
}

// A condition names an enum parameter and some of its values: the handle is there at those and at no other.
TEST(Kit_parameter_handle, conditions_select_handles)
{
    std::size_t conditional_count = 0;
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        for (std::size_t i = 0, end = shape.handles.size(); i < end; ++i) {
            const Kit_parameter_handle& handle = shape.handles[i];
            const std::string           where  = shape.id + " " + handle.parameter;
            if (handle.condition.parameter.empty()) {
                EXPECT_TRUE(handle.condition.values.empty()) << where;
                continue;
            }
            ++conditional_count;
            const std::optional<std::size_t> index = shape.find_parameter(handle.condition.parameter);
            ASSERT_TRUE(index.has_value()) << where;
            const Kit_parameter& parameter = shape.parameters[index.value()];
            ASSERT_EQ(parameter.type, editor::Kit_parameter_type::enum_value) << where;
            EXPECT_FALSE(handle.condition.values.empty()) << where;
            EXPECT_LT(handle.condition.values.size(), parameter.enum_values.size()) << where << ": a condition that always holds";
            for (const std::string& value : handle.condition.values) {
                EXPECT_EQ(std::count(parameter.enum_values.begin(), parameter.enum_values.end(), value), 1) << where << " " << value;
            }
            for (const std::string& value : parameter.enum_values) {
                Kit_parameter_values values = defaults(shape);
                ASSERT_TRUE(values.set_enum(handle.condition.parameter, value)) << where;
                const bool named = std::find(handle.condition.values.begin(), handle.condition.values.end(), value) != handle.condition.values.end();
                EXPECT_EQ(editor::get_kit_handle_shape(values, editor::get_kit_geometry_bounds(values), i).has_value(), named) << where << " at " << value;
            }
        }
    }
    EXPECT_GE(conditional_count, 10u);
}

// The test that makes the handle tables safe: a face handle's plane is its bounds side, and a drag moves it by d.
TEST(Kit_parameter_handle, faces_follow_bounds)
{
    std::size_t checked_shapes = 0;
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        if (!shape.handles.empty()) {
            ++checked_shapes;
        }
        for (std::size_t i = 0, end = shape.handles.size(); i < end; ++i) {
            const Kit_parameter_handle& handle = shape.handles[i];
            if (handle.span == Kit_handle_span::proportional) {
                continue; // proportional_handles_follow_bounds
            }
            for (const Kit_parameter_values& values : handle_value_sets(shape, handle)) {
                if (handle.kind == Kit_handle_kind::face) {
                    EXPECT_LE(get_plane_error(values, i), c_tolerance) << shape.id << " " << handle.parameter << " " << editor::c_str(handle.side) << " at " << values.to_canonical_text();
                }
                expect_drag_follows(values, i, Kit_handle_anchor::opposite_held);
                if (handle.span == Kit_handle_span::centered) {
                    expect_drag_follows(values, i, Kit_handle_anchor::about_origin);
                }
            }
        }
    }
    EXPECT_GE(checked_shapes, 9u);
}

// A proportional handle is on its bounds side; a drag of a tenth of the reach, either way and with either anchor, changes the
// value by the same tenth, leaves the piece in place and moves the side by at least c_least_side_share of the drag.
TEST(Kit_parameter_handle, proportional_handles_follow_bounds)
{
    std::size_t checked_handles = 0;
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        for (std::size_t i = 0, end = shape.handles.size(); i < end; ++i) {
            const Kit_parameter_handle& handle = shape.handles[i];
            if (handle.span != Kit_handle_span::proportional) {
                continue;
            }
            ++checked_handles;
            const Kit_parameter& parameter = shape.parameters[shape.find_parameter(handle.parameter).value()];
            for (const Kit_parameter_values& start : handle_value_sets(shape, handle)) {
                const std::string where = fmt::format("{} {} {} at {}", shape.id, handle.parameter, editor::c_str(handle.side), start.to_canonical_text());
                EXPECT_LE(get_plane_error(start, i), c_tolerance) << where;
                const float start_value = start.get_float(handle.parameter);
                const float reach       = std::abs(get_side_position(editor::get_kit_geometry_bounds(start), handle.side));
                for (const float share : {0.1f, -0.1f}) {
                    const float value = start_value * (1.0f + share);
                    if ((value > parameter.float_max) || (value < parameter.float_min)) {
                        continue;
                    }
                    for (const Kit_handle_anchor anchor : {Kit_handle_anchor::opposite_held, Kit_handle_anchor::about_origin}) {
                        Kit_parameter_values values;
                        const glm::vec3 translation = drag(handle, start, share * reach, Kit_handle_drag_options{.anchor = anchor}, values);
                        EXPECT_NEAR(values.get_float(handle.parameter), value, 1.0e-4f * value) << where;
                        EXPECT_EQ(translation, glm::vec3(0.0f)) << where;
                    }
                    const float side_share = get_side_share(start, i, share * reach);
                    EXPECT_GE(side_share, c_least_side_share) << where << " drag " << share;
                    EXPECT_LE(side_share, c_most_side_share) << where << " drag " << share;
                }
            }
        }
    }
    EXPECT_GE(checked_handles, 30u);
}

// The checks fail a wrong declaration: an arch's rise is not its top side (the ring lies above it), a cylinder's radius is not a
// centered size, a lying barrel's height is not its top side, and a gear's bore does not move its rim.
TEST(Kit_parameter_handle, wrong_declaration_fails_the_checks)
{
    const auto plane_error = [](Kit_shape_definition shape, const Kit_parameter_handle& handle) -> float {
        shape.handles = {handle};
        Kit_parameter_values values = defaults(shape);
        if (!handle.condition.parameter.empty()) {
            EXPECT_TRUE(values.set_enum(handle.condition.parameter, handle.condition.values.front()));
        }
        return get_plane_error(values, 0);
    };
    EXPECT_GT(plane_error(get_shape("architecture.arch"), Kit_parameter_handle{.parameter = "rise", .side = Kit_side::y_pos, .span = Kit_handle_span::from_base}), 0.1f);
    EXPECT_GT(plane_error(get_shape("basic.cylinder"), Kit_parameter_handle{.parameter = "radius", .side = Kit_side::x_pos, .span = Kit_handle_span::centered}), 0.1f);
    EXPECT_LT(plane_error(get_shape("basic.cylinder"), Kit_parameter_handle{.parameter = "radius", .side = Kit_side::x_pos, .span = Kit_handle_span::from_base}), c_tolerance);
    for (const char* pose : {"upright", "lying"}) {
        const float error = plane_error(
            get_shape("prop.barrel"),
            Kit_parameter_handle{.parameter = "height", .side = Kit_side::y_pos, .span = Kit_handle_span::from_base, .condition = {.parameter = "pose", .values = {pose}}}
        );
        if (std::string{pose} == "upright") {
            EXPECT_LT(error, c_tolerance);
        } else {
            EXPECT_GT(error, 0.1f);
        }
    }
    const auto side_share = [](Kit_shape_definition shape, const char* parameter, const Kit_side side) -> float {
        shape.handles = {Kit_parameter_handle{.parameter = parameter, .side = side, .span = Kit_handle_span::proportional}};
        return get_side_share(defaults(shape), 0, 0.01f);
    };
    EXPECT_LT(side_share(get_shape("machine.gear"), "bore",   Kit_side::x_pos), 0.01f);
    EXPECT_LT(side_share(get_shape("nature.palm"),  "height", Kit_side::x_pos), c_least_side_share);
    EXPECT_GT(side_share(get_shape("nature.rock"),  "size",   Kit_side::x_pos), 0.99f);
}

// A proportional value scales with the reach at the press; then the snap, the clamp and the from-seed bit as for the others.
TEST(Kit_parameter_handle, proportional_mapping)
{
    const Kit_shape_definition& rock   = get_shape("nature.rock");
    const std::size_t           index  = static_cast<std::size_t>(&find_handle(rock, "size", Kit_side::x_neg) - rock.handles.data());
    const Kit_parameter_handle& handle = rock.handles[index];
    Kit_parameter_values        start  = defaults(rock);
    ASSERT_TRUE(start.set_float("size", 2.0f));
    Kit_parameter_values values;
    const auto apply = [&](const float reach, const float offset, const Kit_handle_drag_options& options) -> float {
        const std::optional<glm::vec3> translation = editor::apply_kit_handle_drag(handle, start, reach, offset, options, values);
        EXPECT_TRUE(translation.has_value());
        EXPECT_EQ(translation.value_or(glm::vec3{1.0f}), glm::vec3(0.0f));
        return values.get_float("size");
    };
    EXPECT_FLOAT_EQ(apply(0.8f, 0.4f,  {}), 3.0f);
    EXPECT_FLOAT_EQ(apply(0.8f, -0.4f, {}), 1.0f);
    EXPECT_FLOAT_EQ(apply(0.8f, 0.3f,  Kit_handle_drag_options{.snap = Kit_handle_snap::absolute, .snap_step = 0.5f}), 3.0f);
    EXPECT_FLOAT_EQ(apply(0.8f, 0.3f,  Kit_handle_drag_options{.snap = Kit_handle_snap::relative, .snap_step = 0.4f}), 2.8f);
    const Kit_parameter& size = rock.parameters[rock.find_parameter("size").value()];
    EXPECT_FLOAT_EQ(apply(0.8f, 1000.0f, {}), size.float_max);
    EXPECT_FLOAT_EQ(apply(0.8f, -10.0f,  {}), size.float_min);
    EXPECT_FALSE(editor::apply_kit_handle_drag(handle, start, 0.0f, 0.1f, {}, values).has_value());

    // A side on, beyond or nearly on the origin plane has no handle.
    const glm::vec3 max{1.0f};
    EXPECT_TRUE (editor::get_kit_handle_shape(start, erhe::math::Aabb{.min = glm::vec3{-0.5f},                  .max = max}, index).has_value());
    EXPECT_FALSE(editor::get_kit_handle_shape(start, erhe::math::Aabb{.min = glm::vec3{0.0f, -0.5f, -0.5f},     .max = max}, index).has_value());
    EXPECT_FALSE(editor::get_kit_handle_shape(start, erhe::math::Aabb{.min = glm::vec3{0.2f, -0.5f, -0.5f},     .max = max}, index).has_value());
    EXPECT_FALSE(editor::get_kit_handle_shape(start, erhe::math::Aabb{.min = glm::vec3{-0.01f, -0.5f, -0.5f},   .max = max}, index).has_value());

    // The drag state takes the reach from the bounds at the press and keeps it.
    using editor::Kit_handle_step;
    editor::Kit_piece_handle_drag drag_state;
    const erhe::math::Aabb press{.min = glm::vec3{-0.8f}, .max = max};
    EXPECT_FALSE(drag_state.begin(start, erhe::math::Aabb{.min = glm::vec3{0.0f}, .max = max}, index, 1.0f, editor::Kit_handle_drag_source::pointer));
    ASSERT_TRUE(drag_state.begin(start, press, index, 2.0f, editor::Kit_handle_drag_source::pointer));
    for (const float offset : {0.4f, 0.8f}) {
        EXPECT_EQ(drag_state.step(offset, {}), Kit_handle_step::changed);
        drag_state.accept();
        EXPECT_FLOAT_EQ(drag_state.get_values().get_float("size"), 2.0f * (1.0f + ((0.5f * offset) / 0.8f)));
    }
    EXPECT_EQ(drag_state.get_translation(), glm::vec3(0.0f));

    // A size drawn from the seed becomes a given one.
    const Kit_shape_definition& palm          = get_shape("nature.palm");
    const std::size_t           height_index  = palm.find_parameter("height").value();
    const Kit_parameter_values  derived       = all_derived(palm, 3);
    ASSERT_EQ(derived.get_value_source(height_index), Kit_value_source::seed);
    drag(find_handle(palm, "height", Kit_side::y_pos), derived, 0.1f, {}, values);
    EXPECT_EQ(values.get_value_source(height_index), Kit_value_source::explicit_value);
}

// A face's place on its side moves the grip, not the side.
TEST(Kit_parameter_handle, face_place_on_its_side)
{
    Kit_shape_definition block = get_shape("basic.block");
    block.handles = {Kit_parameter_handle{.parameter = "width", .side = Kit_side::x_pos, .at = editor::Kit_handle_place{0.0f, 0.25f, 1.0f}}};
    Kit_parameter_values values = defaults(block);
    std::optional<Kit_handle_shape> shape = editor::get_kit_handle_shape(values, editor::get_kit_geometry_bounds(values), 0);
    ASSERT_TRUE(shape.has_value());
    EXPECT_EQ(shape.value().grip,         glm::vec3(0.5f, 0.25f, 0.5f));
    EXPECT_EQ(shape.value().side_center,  glm::vec3(0.5f, 0.5f,  0.0f));
    EXPECT_EQ(shape.value().half_extents, glm::vec2(0.5f, 0.5f));

    // A share follows the bounds, meters stay, a factor follows its parameter.
    ASSERT_TRUE(values.set_float("height", 4.0f) && values.set_float("depth", 3.0f));
    const auto grip_at = [&](const editor::Kit_handle_place& place) -> glm::vec3 {
        block.handles.front().at = place;
        shape = editor::get_kit_handle_shape(values, editor::get_kit_geometry_bounds(values), 0);
        EXPECT_TRUE(shape.has_value());
        return shape.value_or(Kit_handle_shape{}).grip;
    };
    EXPECT_EQ(grip_at({0.5f, 0.25f, 1.0f}), glm::vec3(0.5f, 1.0f, 1.5f));
    EXPECT_EQ(grip_at({0.5f, editor::from_origin(0.25f), editor::from_origin(0.0f)}), glm::vec3(0.5f, 0.25f, 0.0f));
    EXPECT_EQ(grip_at({0.5f, editor::from_origin("height", 0.75f), editor::from_origin("depth", -0.25f)}), glm::vec3(0.5f, 3.0f, -0.75f));
}

// A drag begins only with a handle that applies at the piece's values.
TEST(Kit_parameter_handle, condition_gates_the_drag)
{
    const Kit_shape_definition& barrel = get_shape("prop.barrel");
    const std::size_t           top    = static_cast<std::size_t>(&find_handle(barrel, "height", Kit_side::y_pos) - barrel.handles.data());
    Kit_parameter_values        values = defaults(barrel);
    editor::Kit_piece_handle_drag drag_state;
    EXPECT_TRUE(drag_state.begin(values, editor::get_kit_geometry_bounds(values), top, 1.0f, editor::Kit_handle_drag_source::script));
    ASSERT_TRUE(values.set_enum("pose", "lying"));
    EXPECT_FALSE(drag_state.begin(values, editor::get_kit_geometry_bounds(values), top, 1.0f, editor::Kit_handle_drag_source::script));
}

TEST(Kit_parameter_handle, mapping_of_each_span_and_anchor)
{
    const Kit_shape_definition& block = get_shape("basic.block");
    const Kit_parameter_values  start = defaults(block);
    Kit_parameter_values values;

    // Centered, the opposite side held: the value by the offset, the piece half of it toward the dragged side.
    glm::vec3 translation = drag(find_handle(block, "width", Kit_side::x_pos), start, 0.5f, {}, values);
    EXPECT_FLOAT_EQ(values.get_float("width"), 1.5f);
    EXPECT_EQ(translation, glm::vec3(0.25f, 0.0f, 0.0f));
    translation = drag(find_handle(block, "width", Kit_side::x_neg), start, 0.5f, {}, values);
    EXPECT_FLOAT_EQ(values.get_float("width"), 1.5f);
    EXPECT_EQ(translation, glm::vec3(-0.25f, 0.0f, 0.0f));

    // Centered about the origin: twice the offset, the piece stays.
    translation = drag(find_handle(block, "depth", Kit_side::z_neg), start, 0.5f, Kit_handle_drag_options{.anchor = Kit_handle_anchor::about_origin}, values);
    EXPECT_FLOAT_EQ(values.get_float("depth"), 2.0f);
    EXPECT_EQ(translation, glm::vec3(0.0f));

    // From the base, either anchor: the value by the offset, the base kept.
    for (const Kit_handle_anchor anchor : {Kit_handle_anchor::opposite_held, Kit_handle_anchor::about_origin}) {
        translation = drag(find_handle(block, "height", Kit_side::y_pos), start, -0.25f, Kit_handle_drag_options{.anchor = anchor}, values);
        EXPECT_FLOAT_EQ(values.get_float("height"), 0.75f);
        EXPECT_EQ(translation, glm::vec3(0.0f));
    }

    // A centered line (an arch's span): the grip at half the value; a line from a start parameter (the ring over the rise).
    const Kit_shape_definition& arch        = get_shape("architecture.arch");
    const Kit_parameter_values  arch_values = defaults(arch);
    std::vector<Kit_handle_shape> shapes;
    editor::get_kit_handle_shapes(arch_values, editor::get_kit_geometry_bounds(arch_values), shapes);
    for (const Kit_handle_shape& handle_shape : shapes) {
        const Kit_parameter_handle& handle = arch.handles[handle_shape.handle_index];
        if (handle.parameter == "span") {
            EXPECT_FLOAT_EQ(std::abs(handle_shape.grip.x), 0.5f * arch_values.get_float("span"));
            EXPECT_FLOAT_EQ(handle_shape.start.x, 0.0f);
            EXPECT_FLOAT_EQ(handle_shape.start.y, 0.0f);
        } else if (handle.parameter == "thickness") {
            EXPECT_FLOAT_EQ(handle_shape.start.y, arch_values.get_float("rise"));
            EXPECT_FLOAT_EQ(handle_shape.grip.y,  arch_values.get_float("rise") + arch_values.get_float("thickness"));
        }
    }
    // An opening inside the wall: twice the offset with either anchor, the wall stays.
    const Kit_shape_definition& door_wall   = get_shape("architecture.door_wall");
    const Kit_parameter_values  door_values = defaults(door_wall);
    for (const Kit_handle_anchor anchor : {Kit_handle_anchor::opposite_held, Kit_handle_anchor::about_origin}) {
        translation = drag(find_handle(door_wall, "opening_width", Kit_side::x_pos), door_values, 0.1f, Kit_handle_drag_options{.anchor = anchor}, values);
        EXPECT_NEAR(values.get_float("opening_width"), door_values.get_float("opening_width") + 0.2f, 1.0e-6f);
        EXPECT_EQ(translation, glm::vec3(0.0f));
    }
    translation = drag(find_handle(arch, "thickness", Kit_side::y_pos), arch_values, 0.1f, {}, values);
    EXPECT_NEAR(values.get_float("thickness"), arch_values.get_float("thickness") + 0.1f, 1.0e-6f);
    EXPECT_EQ(translation, glm::vec3(0.0f));
}

TEST(Kit_parameter_handle, snap_absolute_and_relative)
{
    const Kit_shape_definition& block = get_shape("basic.block");
    Kit_parameter_values start = defaults(block);
    ASSERT_TRUE(start.set_float("width", 1.03f));
    const Kit_parameter_handle& handle = find_handle(block, "width", Kit_side::x_pos);
    Kit_parameter_values values;

    glm::vec3 translation = drag(handle, start, 0.3f, Kit_handle_drag_options{.snap = Kit_handle_snap::absolute, .snap_step = 0.25f}, values);
    EXPECT_FLOAT_EQ(values.get_float("width"), 1.25f);
    EXPECT_NEAR(translation.x, 0.5f * (1.25f - 1.03f), 1.0e-6f);

    translation = drag(handle, start, 0.3f, Kit_handle_drag_options{.snap = Kit_handle_snap::relative, .snap_step = 0.25f}, values);
    EXPECT_NEAR(values.get_float("width"), 1.28f, 1.0e-6f);
    EXPECT_NEAR(translation.x, 0.125f, 1.0e-6f);

    // About the origin the value still lands on the step.
    drag(handle, start, 0.3f, Kit_handle_drag_options{.anchor = Kit_handle_anchor::about_origin, .snap = Kit_handle_snap::absolute, .snap_step = 0.25f}, values);
    EXPECT_FLOAT_EQ(values.get_float("width"), 1.75f);

    // A zero step is no snap.
    drag(handle, start, 0.3f, Kit_handle_drag_options{.snap = Kit_handle_snap::absolute, .snap_step = 0.0f}, values);
    EXPECT_NEAR(values.get_float("width"), 1.33f, 1.0e-6f);
}

TEST(Kit_parameter_handle, range_clamp)
{
    const Kit_shape_definition& block  = get_shape("basic.block");
    const Kit_parameter&        width  = block.parameters[block.find_parameter("width").value()];
    const Kit_parameter_values  start  = defaults(block);
    const Kit_parameter_handle& handle = find_handle(block, "width", Kit_side::x_pos);
    Kit_parameter_values values;

    glm::vec3 translation = drag(handle, start, 1000.0f, {}, values);
    EXPECT_FLOAT_EQ(values.get_float("width"), width.float_max);
    EXPECT_FLOAT_EQ(translation.x, 0.5f * (width.float_max - 1.0f));

    translation = drag(handle, start, -1000.0f, {}, values);
    EXPECT_FLOAT_EQ(values.get_float("width"), width.float_min);
    EXPECT_FLOAT_EQ(translation.x, 0.5f * (width.float_min - 1.0f));

    // A start value outside the range (typed in a row) stays until the drag brings it in, and goes no further out.
    Kit_parameter_values outside = start;
    ASSERT_TRUE(outside.set_float("width", width.float_max + 1.0f));
    ASSERT_TRUE(outside.validate().empty()) << outside.validate();
    drag(handle, outside, 0.0f, {}, values);
    EXPECT_TRUE(values == outside);
    drag(handle, outside, 1.0f, {}, values);
    EXPECT_FLOAT_EQ(values.get_float("width"), width.float_max + 1.0f);
}

// The stairs refuse more than kit_stairs_max_steps steps: a rise drag past it returns nothing.
TEST(Kit_parameter_handle, refused_combination)
{
    const Kit_shape_definition& stairs = get_shape("basic.stairs");
    Kit_parameter_values start = defaults(stairs);
    ASSERT_TRUE(start.set_float("step_rise_limit", 0.05f));
    ASSERT_TRUE(start.set_float("rise", 0.05f * static_cast<float>(editor::kit_stairs_max_steps)));
    ASSERT_TRUE(start.validate().empty()) << start.validate();
    const Kit_parameter_handle& handle = find_handle(stairs, "rise", Kit_side::y_pos);
    Kit_parameter_values values;
    EXPECT_FALSE(editor::apply_kit_handle_drag(handle, start, 0.0f, 0.1f, {}, values).has_value());
    EXPECT_TRUE(editor::apply_kit_handle_drag(handle, start, 0.0f, -0.1f, {}, values).has_value());
}

// A drag of a from-seed parameter makes its value a given one; the other masked parameters stay derived.
TEST(Kit_parameter_handle, from_seed_bit)
{
    const Kit_shape_definition& block = get_shape("basic.block");
    const Kit_parameter_values  start = all_derived(block, 3);
    const std::size_t width_index  = block.find_parameter("width").value();
    const std::size_t height_index = block.find_parameter("height").value();
    ASSERT_EQ(start.get_value_source(width_index), Kit_value_source::seed);
    Kit_parameter_values values;

    drag(find_handle(block, "width", Kit_side::x_pos), start, 0.1f, {}, values);
    EXPECT_EQ(values.get_value_source(width_index),  Kit_value_source::explicit_value);
    EXPECT_EQ(values.get_value_source(height_index), Kit_value_source::seed);
    EXPECT_NEAR(values.get_float("width"), start.get_float("width") + 0.1f, 1.0e-6f);

    // No change of the value keeps the bit, so a drag back to the start records nothing.
    drag(find_handle(block, "width", Kit_side::x_pos), start, 0.0f, {}, values);
    EXPECT_EQ(values.get_value_source(width_index), Kit_value_source::seed);
    EXPECT_TRUE(values == start);
}

TEST(Kit_parameter_handle, shape_without_handles)
{
    const Kit_shape_definition* bare = nullptr;
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        if (shape.handles.empty()) {
            bare = &shape;
            break;
        }
    }
    if (bare == nullptr) {
        GTEST_SKIP() << "every shape has handles";
    }
    const Kit_parameter_values values = defaults(*bare);
    std::vector<Kit_handle_shape> shapes{Kit_handle_shape{}};
    editor::get_kit_handle_shapes(values, editor::get_kit_geometry_bounds(values), shapes);
    EXPECT_TRUE(shapes.empty());
}

// The drag state: full offsets from the begin, held and refused steps keep the shown one, a scaled piece divides the motion.
TEST(Kit_parameter_handle, drag_state)
{
    using editor::Kit_handle_step;
    const Kit_shape_definition& block = get_shape("basic.block");
    const Kit_parameter_values  start = defaults(block);
    const std::size_t           index = static_cast<std::size_t>(&find_handle(block, "width", Kit_side::x_pos) - block.handles.data());
    const erhe::math::Aabb      bounds = editor::get_kit_geometry_bounds(start);
    editor::Kit_piece_handle_drag drag_state;
    EXPECT_FALSE(drag_state.begin(start, bounds, block.handles.size(), 1.0f, editor::Kit_handle_drag_source::pointer));
    EXPECT_FALSE(drag_state.begin(start, bounds, index, 0.0f, editor::Kit_handle_drag_source::pointer));
    ASSERT_TRUE(drag_state.begin(start, bounds, index, 2.0f, editor::Kit_handle_drag_source::pointer));
    EXPECT_EQ(drag_state.get_source(), editor::Kit_handle_drag_source::pointer);
    EXPECT_TRUE(drag_state.get_values() == start);
    EXPECT_EQ(drag_state.step(0.0f, {}), Kit_handle_step::held);

    // A step is shown once accepted; the next offset runs from the start, not from the step.
    EXPECT_EQ(drag_state.step(1.0f, {}), Kit_handle_step::changed);
    EXPECT_TRUE(drag_state.get_values() == start);
    drag_state.accept();
    EXPECT_FLOAT_EQ(drag_state.get_values().get_float("width"), 1.5f);
    EXPECT_EQ(drag_state.get_translation(), glm::vec3(0.25f, 0.0f, 0.0f));
    EXPECT_EQ(drag_state.step(1.0f, {}), Kit_handle_step::held);
    EXPECT_EQ(drag_state.step(2.0f, Kit_handle_drag_options{.anchor = Kit_handle_anchor::about_origin}), Kit_handle_step::changed);
    drag_state.accept();
    EXPECT_FLOAT_EQ(drag_state.get_values().get_float("width"), 3.0f);
    EXPECT_EQ(drag_state.get_translation(), glm::vec3(0.0f));
    EXPECT_EQ(drag_state.get_anchor(), Kit_handle_anchor::about_origin);

    // Back at the start: the start's values.
    EXPECT_EQ(drag_state.step(0.0f, {}), Kit_handle_step::changed);
    drag_state.accept();
    EXPECT_TRUE(drag_state.get_values() == drag_state.get_start_values());

    // A refused step keeps the shown values.
    const Kit_shape_definition& stairs = get_shape("basic.stairs");
    Kit_parameter_values stairs_start = defaults(stairs);
    ASSERT_TRUE(stairs_start.set_float("step_rise_limit", 0.05f));
    ASSERT_TRUE(stairs_start.set_float("rise", 0.05f * static_cast<float>(editor::kit_stairs_max_steps)));
    ASSERT_TRUE(drag_state.begin(stairs_start, editor::get_kit_geometry_bounds(stairs_start), static_cast<std::size_t>(&find_handle(stairs, "rise", Kit_side::y_pos) - stairs.handles.data()), 1.0f, editor::Kit_handle_drag_source::pointer));
    EXPECT_EQ(drag_state.step(-0.1f, {}), Kit_handle_step::changed);
    drag_state.accept();
    const Kit_parameter_values shown = drag_state.get_values();
    EXPECT_EQ(drag_state.step(0.1f, {}), Kit_handle_step::refused);
    EXPECT_TRUE(drag_state.get_values() == shown);
    EXPECT_TRUE(drag_state.get_step_values() == shown);
    EXPECT_FALSE(drag_state.get_tried_values().validate().empty());
}

// The distance from p to a planar polygon, a concave one too.
auto polygon_distance(const std::vector<glm::vec3>& points, const glm::vec3& p) -> float
{
    const std::size_t count    = points.size();
    glm::vec3         normal   {0.0f};
    float             distance = std::numeric_limits<float>::max();
    for (std::size_t i = 0; i < count; ++i) {
        const glm::vec3& a              = points[i];
        const glm::vec3& b              = points[(i + 1) % count];
        const glm::vec3  ab             = b - a;
        const float      length_squared = glm::dot(ab, ab);
        const float      t              = (length_squared > 0.0f) ? std::clamp(glm::dot(p - a, ab) / length_squared, 0.0f, 1.0f) : 0.0f;
        distance = std::min(distance, glm::distance(p, a + (t * ab)));
        normal  += glm::cross(a - points[0], b - points[0]);
    }
    const float area = glm::length(normal);
    if (!(area > 1.0e-12f)) {
        return distance;
    }
    normal /= area;
    const glm::vec3 on_plane = p - (glm::dot(p - points[0], normal) * normal);
    const glm::vec3 u        = glm::normalize(glm::cross(normal, (std::abs(normal.x) < 0.8f) ? glm::vec3{1.0f, 0.0f, 0.0f} : glm::vec3{0.0f, 1.0f, 0.0f}));
    const glm::vec3 v        = glm::cross(normal, u);
    bool inside = false;
    for (std::size_t i = 0; i < count; ++i) {
        const glm::vec3 from_a = points[i] - on_plane;
        const glm::vec3 from_b = points[(i + 1) % count] - on_plane;
        const glm::vec2 a{glm::dot(from_a, u), glm::dot(from_a, v)};
        const glm::vec2 b{glm::dot(from_b, u), glm::dot(from_b, v)};
        if (((a.y > 0.0f) != (b.y > 0.0f)) && ((a.x + ((b.x - a.x) * (-a.y / (b.y - a.y)))) > 0.0f)) {
            inside = !inside;
        }
    }
    return inside ? std::min(distance, glm::distance(p, on_plane)) : distance;
}

// The mesh of a value set as the grip checks read it.
class Grip_mesh
{
public:
    explicit Grip_mesh(const Kit_parameter_values& values)
        : bounds{editor::get_kit_geometry_bounds(values)}
    {
        const std::unique_ptr<GEO::Mesh> mesh = generate(values);
        for (const GEO::index_t facet : mesh->facets) {
            std::vector<glm::vec3>& points = facets.emplace_back();
            for (const GEO::index_t corner : mesh->facets.corners(facet)) {
                const GEO::vec3f point = erhe::geometry::get_pointf(mesh->vertices, mesh->facet_corners.vertex(corner));
                points.emplace_back(point.x, point.y, point.z);
            }
        }
    }

    [[nodiscard]] auto get_distance(const glm::vec3& p) const -> float
    {
        float distance = std::numeric_limits<float>::max();
        for (const std::vector<glm::vec3>& facet : facets) {
            distance = std::min(distance, polygon_distance(facet, p));
        }
        return distance;
    }

    erhe::math::Aabb                    bounds;
    std::vector<std::vector<glm::vec3>> facets;
};

// How far a handle's grip is from the mesh, in shares of the bounds' diagonal.
auto get_grip_error(const Kit_parameter_values& values, const std::size_t handle_index, const Grip_mesh& mesh) -> float
{
    const std::optional<Kit_handle_shape> shape = editor::get_kit_handle_shape(values, mesh.bounds, handle_index);
    EXPECT_TRUE(shape.has_value()) << values.get_shape()->id << " handle " << handle_index << " at " << values.to_canonical_text();
    return shape.has_value() ? (mesh.get_distance(shape.value().grip) / glm::length(mesh.bounds.diagonal())) : std::numeric_limits<float>::max();
}

// The value sets of the grip test: those of the bounds tests, and from the defaults each float parameter at its range ends and
// each enum parameter at its values, one at a time.
auto grip_value_sets(const Kit_shape_definition& shape, const Kit_parameter_handle& handle) -> std::vector<Kit_parameter_values>
{
    std::vector<Kit_parameter_values> sets = handle_value_sets(shape, handle);
    std::vector<std::string>          forms = handle.condition.values;
    if (forms.empty()) {
        forms.emplace_back();
    }
    const auto add = [&sets](const Kit_parameter_values& values) {
        if (values.validate().empty()) {
            sets.push_back(values);
        }
    };
    for (const std::string& form : forms) {
        Kit_parameter_values base = defaults(shape);
        if (!form.empty()) {
            EXPECT_TRUE(base.set_enum(handle.condition.parameter, form)) << shape.id << " " << form;
        }
        for (const Kit_parameter& parameter : shape.parameters) {
            Kit_parameter_values values = base;
            if (parameter.type == editor::Kit_parameter_type::float_value) {
                for (const float value : {parameter.float_min, parameter.float_max}) {
                    EXPECT_TRUE(values.set_float(parameter.name, value)) << shape.id << " " << parameter.name;
                    add(values);
                }
            } else if ((parameter.type == editor::Kit_parameter_type::enum_value) && (parameter.name != handle.condition.parameter)) {
                for (const std::string& value : parameter.enum_values) {
                    EXPECT_TRUE(values.set_enum(parameter.name, value)) << shape.id << " " << parameter.name;
                    add(values);
                }
            }
        }
    }
    return sets;
}

// The most a grip is from the mesh, in shares of the bounds' diagonal. A nominal line's value is a size the mesh varies about,
// and a proportional face stands on the bounds of a grown or rounded form.
constexpr float c_face_grip_limit         = 0.075f;
constexpr float c_line_grip_limit         = 0.1f;
constexpr float c_proportional_grip_limit = 0.15f;

auto get_grip_limit(const Kit_parameter_handle& handle) -> float
{
    if (handle.span == Kit_handle_span::proportional) {
        return c_proportional_grip_limit;
    }
    return (handle.kind == Kit_handle_kind::line) ? c_line_grip_limit : c_face_grip_limit;
}

// A handle that is off the mesh by design at some values.
class Grip_exception
{
public:
    const char* shape;
    const char* parameter;
    const char* form_parameter; // an enum parameter and the value the exception holds at; empty: every value
    const char* form;
    const char* reason;
};

constexpr std::array c_grip_exceptions{
    Grip_exception{"machine.bearing",       "bore",   "",     "",         "the mesh caps the bore at a share of the diameter; the grip states the value"},
    Grip_exception{"machine.pulley",        "bore",   "",     "",         "the mesh caps the bore at a share of the diameter; the grip states the value"},
    Grip_exception{"industrial.antenna",    "height", "form", "whip",     "a whip's rod leans away from the mast's line; the grip states the value"},
};

// A grip stands at the mesh, so that it reads as a part of the piece, at every form, size and proportion.
TEST(Kit_parameter_handle, grips_are_at_the_mesh)
{
    std::size_t checked_handles = 0;
    std::array<bool, c_grip_exceptions.size()> exception_met{};
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        std::map<std::string, Grip_mesh> meshes;
        for (std::size_t i = 0, end = shape.handles.size(); i < end; ++i) {
            const Kit_parameter_handle& handle = shape.handles[i];
            float       worst = 0.0f;
            std::string worst_values;
            const float limit = get_grip_limit(handle);
            for (const Kit_parameter_values& values : grip_value_sets(shape, handle)) {
                const std::string text  = values.to_canonical_text();
                const float       error = get_grip_error(values, i, meshes.try_emplace(text, values).first->second);
                const auto exception = std::find_if(c_grip_exceptions.begin(), c_grip_exceptions.end(), [&](const Grip_exception& entry) -> bool {
                    return (shape.id == entry.shape) && (handle.parameter == entry.parameter) &&
                        ((entry.form_parameter[0] == '\0') || (values.get_enum(entry.form_parameter) == entry.form));
                });
                if (exception != c_grip_exceptions.end()) {
                    if (error > limit) {
                        exception_met[static_cast<std::size_t>(exception - c_grip_exceptions.begin())] = true;
                    }
                    continue;
                }
                if (error > worst) {
                    worst        = error;
                    worst_values = text;
                }
            }
            ++checked_handles;
            EXPECT_LE(worst, limit) << shape.id << " " << i << " " << handle.parameter << " " << editor::c_str(handle.kind) << " " << editor::c_str(handle.span) << " " << editor::c_str(handle.side) << " at " << worst_values;
        }
    }
    for (std::size_t i = 0; i < c_grip_exceptions.size(); ++i) {
        EXPECT_TRUE(exception_met[i]) << c_grip_exceptions[i].shape << " " << c_grip_exceptions[i].parameter << " needs no exception";
    }
    EXPECT_GE(checked_handles, 200u);
}

// Two handles at one place could not be told apart by the pointer.
TEST(Kit_parameter_handle, grips_are_apart)
{
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        std::vector<Kit_parameter_values> sets{defaults(shape)};
        for (const Kit_parameter& parameter : shape.parameters) {
            if (parameter.type == editor::Kit_parameter_type::enum_value) {
                for (const std::string& value : parameter.enum_values) {
                    Kit_parameter_values values = defaults(shape);
                    if (values.set_enum(parameter.name, value) && values.validate().empty()) {
                        sets.push_back(values);
                    }
                }
            }
        }
        for (const Kit_parameter_values& values : sets) {
            const erhe::math::Aabb        bounds = editor::get_kit_geometry_bounds(values);
            std::vector<Kit_handle_shape> shapes;
            editor::get_kit_handle_shapes(values, bounds, shapes);
            for (std::size_t i = 0; i < shapes.size(); ++i) {
                for (std::size_t k = i + 1; k < shapes.size(); ++k) {
                    const float share = glm::distance(shapes[i].grip, shapes[k].grip) / glm::length(bounds.diagonal());
                    EXPECT_GT(share, 0.02f) << shape.id << " " << shape.handles[shapes[i].handle_index].parameter << " and " << shape.handles[shapes[k].handle_index].parameter << " at " << values.to_canonical_text();
                }
            }
        }
    }
}

// A pipe's end stays on its axis at z = 0 while the branch or the bend grows the bounds: closer than the general limit asks.
TEST(Kit_parameter_handle, pipe_length_grips_are_on_the_run)
{
    const Kit_shape_definition& pipe = get_shape("industrial.pipe");
    for (const char* form : {"straight", "tee", "elbow"}) {
        for (const float length : {2.0f, 16.0f}) {
            Kit_parameter_values values = defaults(pipe);
            ASSERT_TRUE(values.set_enum("form", form) && values.set_float("length", length));
            const Grip_mesh mesh{values};
            std::size_t count = 0;
            for (std::size_t i = 0, end = pipe.handles.size(); i < end; ++i) {
                const std::optional<Kit_handle_shape> shape = editor::get_kit_handle_shape(values, mesh.bounds, i);
                if (!shape.has_value() || (pipe.handles[i].parameter != "length")) {
                    continue;
                }
                ++count;
                EXPECT_EQ(shape.value().grip.z, 0.0f) << form << " " << length;
                EXPECT_LT(mesh.get_distance(shape.value().grip), 0.02f) << form << " " << length;
            }
            EXPECT_GE(count, 1u) << form;
        }
    }
}

// The grip check fails a line with a wrong span, side, place or start parameter, and passes the right one.
TEST(Kit_parameter_handle, wrong_line_fails_the_checks)
{
    const auto grip_error = [](Kit_shape_definition shape, const Kit_parameter_handle& handle) -> float {
        shape.handles = {handle};
        const Kit_parameter_values values = defaults(shape);
        return get_grip_error(values, 0, Grip_mesh{values});
    };
    const Kit_shape_definition& arch      = get_shape("architecture.arch");
    const Kit_parameter_handle  thickness = find_handle(arch, "thickness", Kit_side::y_pos);
    EXPECT_LT(grip_error(arch, thickness), 0.01f);
    Kit_parameter_handle no_start = thickness;
    no_start.start_parameter.clear();
    EXPECT_GT(grip_error(arch, no_start), c_line_grip_limit);

    const Kit_parameter_handle span = find_handle(arch, "span", Kit_side::x_pos);
    EXPECT_LT(grip_error(arch, span), 0.01f);
    Kit_parameter_handle wrong_span = span;
    wrong_span.span = Kit_handle_span::from_base;
    EXPECT_GT(grip_error(arch, wrong_span), c_line_grip_limit);

    const Kit_shape_definition& well       = get_shape("prop.well");
    const Kit_parameter_handle  wall       = find_handle(well, "wall_height", Kit_side::y_pos);
    EXPECT_LT(grip_error(well, wall), 0.01f);
    Kit_parameter_handle wrong_side = wall;
    wrong_side.side = Kit_side::y_neg;
    EXPECT_GT(grip_error(well, wrong_side), c_line_grip_limit);
    Kit_parameter_handle wrong_place = wall;
    wrong_place.at = editor::Kit_handle_place{editor::from_origin(0.0f), 0.5f, editor::from_origin("radius", 2.0f)};
    EXPECT_GT(grip_error(well, wrong_place), c_line_grip_limit);
}

} // anonymous namespace

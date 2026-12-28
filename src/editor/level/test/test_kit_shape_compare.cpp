#include "level/test/kit_shape_compare.hpp"
#include "level/test/kit_shape_test_support.hpp"

#include "level/kit_connector.hpp"
#include "level/kit_light.hpp"
#include "level/kit_mesh_builder.hpp"

#include "erhe_geometry/geometry.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>

#include <cmath>
#include <functional>
#include <ostream>
#include <string>
#include <vector>

// compare_kit_shapes() decides whether a converted shape may replace its original: each kind of difference is found, by name.
namespace {

using namespace editor;
using namespace editor::kit_test;

class Plant
{
public:
    const char*                                 difference; // a part of the message
    std::function<void(Kit_shape_definition&)> change;
    const char*                                 id{"basic.block"};
};

template <typename F>
[[nodiscard]] auto after_generator(const F& change) -> std::function<void(Kit_shape_definition&)>
{
    return [change](Kit_shape_definition& shape) {
        shape.generator = [f = shape.generator, change](const Kit_parameter_values& values, GEO::Mesh& mesh) {
            f(values, mesh);
            change(mesh);
        };
    };
}

[[nodiscard]] auto after_connectors(const std::function<void(std::vector<Kit_connector>&)>& change) -> std::function<void(Kit_shape_definition&)>
{
    return [change](Kit_shape_definition& shape) {
        shape.get_connectors = [f = shape.get_connectors, change](const Kit_parameter_values& values, std::vector<Kit_connector>& connectors) {
            f(values, connectors);
            change(connectors);
        };
    };
}

// The values of one property over the connector, changed.
[[nodiscard]] auto after_supply(const std::string_view over, const std::function<void(Kit_supplied_value&)>& change) -> std::function<void(Kit_shape_definition&)>
{
    return [over, change](Kit_shape_definition& shape) {
        shape.get_supply = [f = shape.get_supply, over, change](const Kit_piece_view& piece, const std::string_view name, Kit_supply_list& out_supply) {
            Kit_supply_list list;
            f(piece, name, list);
            out_supply.clear();
            for (Kit_supplied_value value : list.get()) {
                if (name == over) {
                    change(value);
                }
                out_supply.add(value);
            }
        };
    };
}

[[nodiscard]] auto find_difference(const Plant& plant) -> std::string
{
    const Kit_shape_definition& reference = get_shape(plant.id);
    Kit_shape_definition        converted = reference;
    plant.change(converted);
    return compare_kit_shapes(reference, converted, defaults(reference));
}

void expect_found(const std::vector<Plant>& plants)
{
    for (const Plant& plant : plants) {
        const std::string difference = find_difference(plant);
        EXPECT_NE(difference.find(plant.difference), std::string::npos) << "planted '" << plant.difference << "', found '" << difference << "'";
    }
}

} // anonymous namespace

class Kit_shape_copy_case
{
public:
    std::string    id;
    Kit_sweep_part part;
};

void PrintTo(const Kit_shape_copy_case& copy_case, std::ostream* const stream)
{
    *stream << copy_case.id << " " << copy_case.part.name;
}

class Kit_shape_copy : public testing::TestWithParam<Kit_shape_copy_case>
{
};

[[nodiscard]] auto get_copy_cases() -> std::vector<Kit_shape_copy_case>
{
    std::vector<Kit_shape_copy_case> cases;
    for (const char* const id : {"basic.block", "architecture.wall", "basic.cylinder", "architecture.pillar", "architecture.door_wall"}) {
        for (const Kit_sweep_part& part : get_kit_sweep_parts(get_shape(id))) {
            cases.push_back({.id = id, .part = part});
        }
    }
    return cases;
}

TEST_P(Kit_shape_copy, equals_its_shape_over_the_sweep)
{
    const Kit_shape_definition& shape = get_shape(GetParam().id.c_str());
    const Kit_shape_definition  copy  = shape;
    EXPECT_EQ(compare_kit_shapes_over_sweep_part(shape, copy, GetParam().part), "");
}

INSTANTIATE_TEST_SUITE_P(shapes, Kit_shape_copy, testing::ValuesIn(get_copy_cases()));

TEST(Kit_shape_compare, every_shape_equals_its_copy)
{
    for (const Kit_shape_definition& shape : get_library().get_shapes()) {
        const Kit_shape_definition copy = shape;
        EXPECT_EQ(compare_kit_shapes(shape, copy, defaults(shape)), "") << shape.id;
    }
}

TEST(Kit_shape_compare, finds_a_difference_of_the_declarations)
{
    expect_found({
        {"id: 'basic.cube', not 'basic.block'",                    [](Kit_shape_definition& s) { s.id = "basic.cube"; }},
        {"kit: ",                                                  [](Kit_shape_definition& s) { s.kit = "prop"; }},
        {"display name: ",                                         [](Kit_shape_definition& s) { s.display_name = "Cube"; }},
        {"description: ",                                          [](Kit_shape_definition& s) { s.description.clear(); }},
        {"tags: ",                                                 [](Kit_shape_definition& s) { s.tags.pop_back(); }},
        {"parameters: [width, height, seed, shading, detail], not [width, height, depth, seed, shading, detail]", [](Kit_shape_definition& s) { s.parameters.erase(s.parameters.begin() + 2); }},
        {"parameter 'width': default: 2, not 1",                   [](Kit_shape_definition& s) { s.parameters[0].float_default = 2.0f; }},
        {"parameter 'height': minimum: ",                          [](Kit_shape_definition& s) { s.parameters[1].float_min = 0.1f; }},
        {"parameter 'depth': maximum: ",                           [](Kit_shape_definition& s) { s.parameters[2].float_max = 32.0f; }},
        {"parameter 'width': description: ",                       [](Kit_shape_definition& s) { s.parameters[0].description = "Width"; }},
        {"parameter 'width': type: ",                              [](Kit_shape_definition& s) { s.parameters[0].type = Kit_parameter_type::int_value; }},
        {"parameter 'width': unit: degrees, not m",                [](Kit_shape_definition& s) { s.parameters[0].unit = Kit_unit::degrees; }},
        {"parameter 'width': default scale: ",                     [](Kit_shape_definition& s) { s.parameters[0].default_scale = Kit_default_scale::meters; }},
        {"parameter 'width': derive: ",                            [](Kit_shape_definition& s) { s.parameters[0].derive = Kit_derive::fixed; }},
        {"parameter 'width': derive minimum: ",                    [](Kit_shape_definition& s) { s.parameters[0].derive_float_min = 0.6f; }},
        {"parameter 'width': derive maximum: ",                    [](Kit_shape_definition& s) { s.parameters[0].derive_float_max = 2.0f; }},
        {"parameter 'width': derive step: ",                       [](Kit_shape_definition& s) { s.parameters[0].derive_float_step = 0.5f; }},
        {"parameter 'width': default source: ",                    [](Kit_shape_definition& s) { s.parameters[0].default_source = Kit_value_source::seed; }},
        {"parameter 'width': text presence: ",                     [](Kit_shape_definition& s) { s.parameters[0].text_presence = Kit_text_presence::unless_default; }},
        {"parameter 'seed': maximum: ",                            [](Kit_shape_definition& s) { s.parameters[3].int_max = 5; }},
        {"parameter 'shading': labels: ",                          [](Kit_shape_definition& s) { s.parameters[4].enum_values[1] = "round"; }},
        {"material slots: [wood], not [stone]",                    [](Kit_shape_definition& s) { s.material_slots = {"wood"}; }},
        {"normal style: ",                                         [](Kit_shape_definition& s) { s.normal_style = Kit_normal_style::smooth; }},
        {"hard edge angle: ",                                      [](Kit_shape_definition& s) { s.hard_edge_angle_degrees = 10.0f; }},
        {"default shading: ",                                      [](Kit_shape_definition& s) { s.default_shading = Kit_shading::smooth; }},
        {"mesh kind: ",                                            [](Kit_shape_definition& s) { s.mesh_kind = Kit_mesh_kind::surface; }},
        {"origin rule: ",                                          [](Kit_shape_definition& s) { s.origin_rule = Kit_origin_rule::base_contains_origin; }},
        {"mirror planes: ",                                        [](Kit_shape_definition& s) { s.mirror_planes.pop_back(); }},
        {"random numbers: yes, not no",                            [](Kit_shape_definition& s) { s.randomness = Kit_randomness::seeded; }},
        {"foliage radius: ",                                       [](Kit_shape_definition& s) { s.foliage_radius = 1.0f; }},
        {"wind: yes, not no",                                      [](Kit_shape_definition& s) { s.wind = Kit_wind{}; }},
        {"triangle budget: 13, not at most 12",                    [](Kit_shape_definition& s) { s.triangle_budget = 13; }},
        {"follows detail: ",                                       [](Kit_shape_definition& s) { s.detail_response = Kit_detail_response::scaled; }},
        {"detail counts: ",                                        [](Kit_shape_definition& s) { s.detail_counts.front().step += 1; }, "basic.cylinder"},
        {"property mappings: ",                                    [](Kit_shape_definition& s) { s.property_mappings.pop_back(); }, "architecture.wall"}
    });
}

TEST(Kit_shape_compare, finds_a_difference_of_the_handles)
{
    expect_found({
        {"handle count: 4, not 5",                       [](Kit_shape_definition& s) { s.handles.pop_back(); }},
        {"handle 0 of 'width': side: -x, not +x",        [](Kit_shape_definition& s) { std::swap(s.handles[0], s.handles[1]); }},
        {"handle 0 of 'width': parameter: 'depth'",      [](Kit_shape_definition& s) { s.handles[0].parameter = "depth"; }},
        {"handle 0 of 'width': kind: line, not face",    [](Kit_shape_definition& s) { s.handles[0].kind = Kit_handle_kind::line; }},
        {"handle 2 of 'height': span: ",                 [](Kit_shape_definition& s) { s.handles[2].span = Kit_handle_span::centered; }},
        {"handle 2 of 'height': start parameter: ",      [](Kit_shape_definition& s) { s.handles[2].start_parameter = "width"; }},
        {"handle 0 of 'width': condition parameter: ",   [](Kit_shape_definition& s) { s.handles[0].condition.parameter = "shading"; }},
        {"handle 0 of 'width': condition values: ",      [](Kit_shape_definition& s) { s.handles[0].condition.values = {"smooth"}; }},
        {"handle 0 of 'width': place 1 value: ",         [](Kit_shape_definition& s) { s.handles[0].at[1].value = 0.25f; }},
        {"handle 0 of 'width': place 2 unit: ",          [](Kit_shape_definition& s) { s.handles[0].at[2].unit = Kit_handle_unit::from_origin; }},
        {"handle 0 of 'width': place 1 parameter: ",     [](Kit_shape_definition& s) { s.handles[0].at[1].parameter = "height"; }}
    });
}

TEST(Kit_shape_compare, a_message_may_differ_in_the_last_digit_of_a_number_of_two_decimals)
{
    using Texts = std::pair<const char*, const char*>;
    for (const auto& [a, b] : std::initializer_list<Texts>{
        {"", ""}, {"'width' 0.60 m", "'width' 0.60 m"}, {"'width' 0.600 m is", "'width' 0.601 m is"}, {"1.000 m", "0.999 m"}, {"-0.000 m", "0.000 m"},
        {"-0.001", "-0.002"}, {"45.00 degrees", "45.01 degrees"}, {"2 steps of 0.25", "2 steps of 0.25"}, {"0.6000001 and 2", "0.6000002 and 2"}
    }) {
        EXPECT_TRUE(is_same_check_message(a, b)) << a << " / " << b;
        EXPECT_TRUE(is_same_check_message(b, a)) << a << " / " << b;
    }
    for (const auto& [a, b] : std::initializer_list<Texts>{
        {"", "0.60 m"}, {"0.60 m", "0.62 m"}, {"0.60 m", "0.60 cm"}, {"0.60 m", "0.60 m "}, {"3 steps", "4 steps"}, {"'width' 0.60", "'depth' 0.60"}, {"1.0", "0.8"},
        {"0.60 m and 1.20 m", "0.60 m and 1.22 m"}, {"0.60 m", "-0.60 m"}, {"0.601 m", "0.60 m and"}, {"1 m", "0.99 cm"},
        {"2", "2.1"}, {"1.5", "1.6"}, {"45.00", "45.02"}, {"1 m", "0.9999 m"}, {"0.600", "0.602"}, {"0.600", "0.6"}, {"0.600", "0.6000"}, {"1.000", "1"}
    }) {
        EXPECT_FALSE(is_same_check_message(a, b)) << a << " / " << b;
        EXPECT_FALSE(is_same_check_message(b, a)) << a << " / " << b;
    }
}

TEST(Kit_shape_compare, finds_a_walkability_check_that_reads_another_field_of_the_agent)
{
    using Field = float Kit_agent::*;
    const auto make = [](const Field field, const float limit) {
        Kit_shape_definition shape = get_shape("basic.block");
        shape.check_walkability = [field, limit](const Kit_parameter_values&, const Kit_agent& agent) {
            return ((agent.*field > Kit_agent{}.*field) || (agent.*field < limit)) ? std::string{"strict"} : std::string{};
        };
        return shape;
    };
    const std::initializer_list<std::pair<Field, float>> fields{
        {&Kit_agent::height, 0.0f}, {&Kit_agent::radius, 0.0f}, {&Kit_agent::max_climb, 0.2f}, {&Kit_agent::max_slope_degrees, 30.0f}
    };
    for (const auto& [field, limit] : fields) {
        for (const auto& [other_field, other_limit] : fields) {
            const Kit_shape_definition reference  = make(field, limit);
            const std::string          difference = compare_kit_shapes(reference, make(other_field, other_limit), defaults(reference));
            EXPECT_EQ(difference.empty(), field == other_field) << difference;
        }
    }
}

TEST(Kit_shape_compare, finds_a_difference_within_the_range_at_another_label_or_seed)
{
    const Kit_shape_definition& reference = get_shape("basic.block");
    const auto find = [&reference](const auto& is_wrong) {
        Kit_shape_definition converted = reference;
        converted.get_ceiling_scale = [is_wrong](const Kit_parameter_values& values) { return is_wrong(values) ? 2.0f : 1.0f; };
        return compare_kit_shapes_over_sweep(reference, converted);
    };
    const Kit_parameter& width     = reference.parameters[0];
    const auto           is_inside = [&width](const Kit_parameter_values& values) {
        return (values.get_float("width") > width.float_min) && (values.get_float("width") < width.float_max) && (values.get_float("width") != width.float_default);
    };
    EXPECT_EQ(find([](const Kit_parameter_values&) { return false; }), "");
    EXPECT_NE(find([&](const Kit_parameter_values& values) { return is_inside(values) && (values.get_enum("shading") == "smooth"); }).find("ceiling scale"), std::string::npos);
    EXPECT_NE(find([&](const Kit_parameter_values& values) { return is_inside(values) && (values.get_int("seed") == 17); }).find("ceiling scale"), std::string::npos);
}

// Every part of the sweep before the pairs finds nothing, the pairs find the difference.
class Kit_shape_label_pair : public testing::TestWithParam<std::size_t>
{
};

[[nodiscard]] auto get_part_indices_up_to_label_pairs() -> std::vector<std::size_t>
{
    std::vector<std::size_t> indices;
    for (const Kit_sweep_part& part : get_kit_sweep_parts(get_shape("architecture.stone_lantern"))) {
        indices.push_back(indices.size());
        if (part.kind == Kit_sweep_part_kind::label_pairs) {
            break;
        }
    }
    return indices;
}

TEST_P(Kit_shape_label_pair, a_difference_at_two_other_labels_alone_is_found)
{
    const Kit_shape_definition& reference = get_shape("architecture.stone_lantern");
    ASSERT_NE(defaults(reference).get_enum("cap"),     "square");
    ASSERT_NE(defaults(reference).get_enum("shading"), "faceted");
    Kit_shape_definition converted = reference;
    converted.get_ceiling_scale = [](const Kit_parameter_values& values) { return ((values.get_enum("cap") == "square") && (values.get_enum("shading") == "faceted")) ? 2.0f : 1.0f; };
    const Kit_sweep_part part       = get_kit_sweep_parts(reference).at(GetParam());
    const std::string    difference = compare_kit_shapes_over_sweep_part(reference, converted, part);
    if (part.kind == Kit_sweep_part_kind::label_pairs) {
        EXPECT_NE(difference.find("ceiling scale: 2, not 1"), std::string::npos) << difference;
    } else {
        EXPECT_EQ(difference, "") << part.name;
    }
}

INSTANTIATE_TEST_SUITE_P(parts, Kit_shape_label_pair, testing::ValuesIn(get_part_indices_up_to_label_pairs()));

// One bit of a step decides a count where a length is a whole number of steps and a half.
TEST(Kit_shape_compare, finds_a_count_by_a_step_of_another_rounding)
{
    const auto make = [](const auto& get_step) {
        Kit_shape_definition shape = get_shape("basic.block");
        shape.generator = [f = shape.generator, get_step](const Kit_parameter_values& values, GEO::Mesh& mesh) {
            f(values, mesh);
            mesh.vertices.create_vertices(static_cast<GEO::index_t>(std::lround(values.get_float("width") / get_step(values.get_float("depth")))));
        };
        return shape;
    };
    const Kit_shape_definition reference = make([](const float depth) { return 0.2f + (0.01f * depth); });
    EXPECT_EQ(compare_kit_shapes_over_sweep(reference, make([](const float depth) { return static_cast<float>(static_cast<double>(0.2f) + static_cast<double>(0.01f * depth)); })), "");
    EXPECT_NE(compare_kit_shapes_over_sweep(reference, make([](const float depth) { return static_cast<float>(0.2 + static_cast<double>(0.01f * depth)); })).find("where the shape steps: vertex count"), std::string::npos);
}

TEST(Kit_shape_compare, finds_a_place_that_steps_elsewhere)
{
    const auto make = [](const float course) {
        return [course](Kit_shape_definition& shape) {
            shape.generator = [f = shape.generator, course](const Kit_parameter_values& values, GEO::Mesh& mesh) {
                f(values, mesh);
                erhe::geometry::set_pointf(mesh.vertices, 0, GEO::vec3f{0.0f, 0.25f * std::round(values.get_float("height") / course), 0.0f});
            };
        };
    };
    Kit_shape_definition reference = get_shape("basic.block");
    Kit_shape_definition converted = reference;
    make(0.25f)(reference);
    make(0.250001f)(converted);
    EXPECT_NE(compare_kit_shapes_over_sweep(reference, converted).find("where the shape steps: vertex 0 position"), std::string::npos);
}

// The numbers of the messages are alike within a unit of their last digit, so the place where a check fails tells.
TEST(Kit_shape_compare, finds_a_check_that_is_off_by_a_millimetre)
{
    const auto add_combination = [](const float limit) {
        Kit_shape_definition shape = get_shape("basic.block");
        shape.check_combination = [limit](const Kit_parameter_values& values) {
            const float width = values.get_float("width");
            return (width < limit) ? fmt::format("the width {:.3f} m is less than {:.3f} m", width, limit) : std::string{};
        };
        return shape;
    };
    const auto add_walkability = [](const float more) {
        Kit_shape_definition shape = get_shape("basic.block");
        shape.check_walkability = [more](const Kit_parameter_values& values, const Kit_agent& agent) {
            const float width = values.get_float("width") + more;
            const float least = (2.0f * agent.radius) + kit_opening_margin;
            return (width < least) ? fmt::format("the width {:.3f} m is less than {:.3f} m", width, least) : std::string{};
        };
        return shape;
    };
    const auto add_slope = [](const float more) {
        Kit_shape_definition shape = get_shape("basic.block");
        shape.check_walkability = [more](const Kit_parameter_values&, const Kit_agent& agent) {
            return (30.0f + more > agent.max_slope_degrees) ? fmt::format("{:.2f} is steeper than {:.2f}", 30.0f + more, agent.max_slope_degrees) : std::string{};
        };
        return shape;
    };
    EXPECT_EQ(compare_kit_shapes_over_sweep(add_combination(0.8f), add_combination(0.800001f)), ""); // a formula rounds elsewhere
    EXPECT_EQ(compare_kit_shapes_over_sweep(add_walkability(0.0f), add_walkability(0.000001f)), "");
    EXPECT_EQ(compare_kit_shapes_over_sweep(add_slope(0.0f),       add_slope(0.00001f)), "");
    EXPECT_NE(compare_kit_shapes_over_sweep(add_combination(0.8f), add_combination(0.801f)).find("limit of a check at 'width'"), std::string::npos);
    EXPECT_NE(compare_kit_shapes_over_sweep(add_walkability(0.0f), add_walkability(0.001f)).find("limit of a check at "), std::string::npos);
    EXPECT_NE(compare_kit_shapes_over_sweep(add_slope(0.0f),       add_slope(0.01f)).find("limit of a check at the agent's max slope"), std::string::npos);
}

TEST(Kit_shape_compare, finds_a_difference_at_the_values)
{
    expect_found({
        {"check message: 'no', not ''",          [](Kit_shape_definition& s) { s.check_combination = [](const Kit_parameter_values&) { return std::string{"no"}; }; }},
        {"walkability: 'too low', not 'none stated'", [](Kit_shape_definition& s) { s.check_walkability = [](const Kit_parameter_values&, const Kit_agent&) { return std::string{"too low"}; }; }},
        {"collision: none, not box",             [](Kit_shape_definition& s) { s.get_collision = [](const Kit_parameter_values&) { return Kit_collision::none; }; }},
        {"collision: convex_hull, not box",      [](Kit_shape_definition& s) { s.collision = Kit_collision::convex_hull; }},
        {"ceiling scale: 2, not 1",              [](Kit_shape_definition& s) { s.get_ceiling_scale = [](const Kit_parameter_values&) { return 2.0f; }; }},
        {"seam sides: [], not ",                 [](Kit_shape_definition& s) { s.get_seam_sides = {}; }},
        {"connectors: 'base, front, back, left, right', not 'base, top, front, back, left, right'", after_connectors([](std::vector<Kit_connector>& c) { c.erase(c.begin() + 1); })},
        {"connectors: 'top, base, front",                after_connectors([](std::vector<Kit_connector>& c) { std::swap(c[0], c[1]); })},
        {"connector 'top': position: (0, 1.01, 0), not (0, 1, 0)", after_connectors([](std::vector<Kit_connector>& c) { c[1].position.y = 1.01f; })},
        {"connector 'top': outward: ",           after_connectors([](std::vector<Kit_connector>& c) { c[1].outward.y = -1.0f; })},
        {"connector 'top': up: ",                after_connectors([](std::vector<Kit_connector>& c) { c[1].up.z = -1.0f; })},
        {"connector 'top': types: generic, not", after_connectors([](std::vector<Kit_connector>& c) { c[3].types.bits = 1u; }), "architecture.wall"},
        {"connector 'top': rail end: rider, not host", after_connectors([](std::vector<Kit_connector>& c) { c[3].types.rail_end = Kit_rail_end::rider; }), "architecture.wall"},
        {"supply: no, not yes",                  [](Kit_shape_definition& s) { s.get_supply = {}; }, "architecture.wall"},
        {"supply over 'start' of wall.thickness: length: ",      after_supply("start", [](Kit_supplied_value& v) { v.length += (v.property == Kit_standard_property::wall_thickness) ? 0.1f : 0.0f; }), "architecture.wall"},
        {"supply over 'end' of wall.material: material: 'none'", after_supply("end",   [](Kit_supplied_value& v) { if (!v.material.empty()) { v.material = "none"; } }), "architecture.wall"},
        {"supply over 'top' of child.length: priority: 9",       after_supply("top",   [](Kit_supplied_value& v) { v.priority = (v.property == Kit_standard_property::child_length) ? 9 : v.priority; }), "architecture.wall"},
        {"supply over 'top' of room.height: present: yes, not no", after_supply("top", [](Kit_supplied_value& v) { if (v.property == Kit_standard_property::child_length) { v.property = Kit_standard_property::room_height; } }), "architecture.wall"},
        {"light frame count: 1, not 0",          [](Kit_shape_definition& s) { s.get_light_frames = [](const Kit_parameter_values&, std::vector<Kit_light_frame>& f) { f.assign(1, Kit_light_frame{.name = "lamp"}); }; }}
    });
}

TEST(Kit_shape_compare, finds_a_difference_of_a_light_frame)
{
    const auto lit = [](const Kit_light_frame& frame) {
        Kit_shape_definition shape = get_shape("basic.block");
        shape.get_light_frames = [frame](const Kit_parameter_values&, std::vector<Kit_light_frame>& frames) { frames.assign(1, frame); };
        return shape;
    };
    const Kit_light_frame      lamp{.name = "lamp"};
    const Kit_shape_definition reference = lit(lamp);
    class Frame_plant
    {
    public:
        const char*                              difference;
        std::function<void(Kit_light_frame&)> change;
    };
    for (const Frame_plant& plant : {
        Frame_plant{"light frame 'lamp': name: 'glow'",      [](Kit_light_frame& f) { f.name = "glow"; }},
        Frame_plant{"light frame 'lamp': position: ",        [](Kit_light_frame& f) { f.position.x = 1.0f; }},
        Frame_plant{"light frame 'lamp': direction: ",       [](Kit_light_frame& f) { f.direction.y = 1.0f; }},
        Frame_plant{"light frame 'lamp': type: spot",        [](Kit_light_frame& f) { f.start.type = Kit_light_type::spot; }},
        Frame_plant{"light frame 'lamp': color: ",           [](Kit_light_frame& f) { f.start.color.x = 0.0f; }},
        Frame_plant{"light frame 'lamp': intensity: ",       [](Kit_light_frame& f) { f.start.intensity = 1.0f; }},
        Frame_plant{"light frame 'lamp': range: ",           [](Kit_light_frame& f) { f.start.range = 1.0f; }}
    }) {
        Kit_light_frame frame = lamp;
        plant.change(frame);
        const Kit_shape_definition converted  = lit(frame);
        const std::string          difference = compare_kit_shapes(reference, converted, defaults(reference));
        EXPECT_NE(difference.find(plant.difference), std::string::npos) << "planted '" << plant.difference << "', found '" << difference << "'";
    }
}

TEST(Kit_shape_compare, finds_a_difference_of_the_mesh)
{
    using erhe::geometry::Attribute_descriptors;
    expect_found({
        {"vertex count: 9, not 8",                after_generator([](GEO::Mesh& mesh) { static_cast<void>(mesh.vertices.create_vertices(1)); })},
        {"facet count: 5, not 6",                 after_generator([](GEO::Mesh& mesh) { GEO::vector<GEO::index_t> gone(6, 0); gone[5] = 1; mesh.facets.delete_elements(gone, false); })},
        {"vertex 3 position: ",                   after_generator([](GEO::Mesh& mesh) { erhe::geometry::set_pointf(mesh.vertices, 3, erhe::geometry::get_pointf(mesh.vertices, 3) + GEO::vec3f{0.001f, 0.0f, 0.0f}); })},
        {"facet 0 corner 0: vertex: ",            after_generator([](GEO::Mesh& mesh) { mesh.facet_corners.set_vertex(0, (mesh.facet_corners.vertex(0) + 1) % 8); })},
        {"facet 2: slot: '1', not 'stone'",           after_generator([](GEO::Mesh& mesh) { GEO::Attribute<GEO::index_t>{mesh.facets.attributes(), c_kit_slot_attribute}[2] = 1; })},
        {"facet 1: texture kind: ",               after_generator([](GEO::Mesh& mesh) { GEO::Attribute<GEO::index_t>{mesh.facets.attributes(), c_kit_texture_kind_attribute}[1] = 1; })},
        {"facet 4: texture period: ",             after_generator([](GEO::Mesh& mesh) { GEO::Attribute<GEO::vec2f>{mesh.facets.attributes(), c_kit_texture_period_attribute}[4] = GEO::vec2f{2.0f, 0.0f}; })},
        {"facet 1 corner 2: texture coordinate: ", after_generator([](GEO::Mesh& mesh) {
            erhe::geometry::Attribute_present<GEO::vec2f> texcoords{mesh.facet_corners.attributes(), Attribute_descriptors::s_texcoord_0};
            texcoords.set(mesh.facets.corner(1, 2), GEO::vec2f{7.0f, 7.0f});
        })},
        {"facet 1 corner 2: normal: (0.6, 0.8, 0), not ", after_generator([](GEO::Mesh& mesh) {
            erhe::geometry::Attribute_present<GEO::vec3f> normals{mesh.facet_corners.attributes(), Attribute_descriptors::s_normal};
            ASSERT_TRUE(normals.has(mesh.facets.corner(1, 2)));
            normals.set(mesh.facets.corner(1, 2), GEO::vec3f{0.6f, 0.8f, 0.0f});
        })},
        {"facet 1 corner 2: normal present: no, not yes", after_generator([](GEO::Mesh& mesh) {
            erhe::geometry::Attribute_present<GEO::vec3f>{mesh.facet_corners.attributes(), Attribute_descriptors::s_normal}.unset(mesh.facets.corner(1, 2));
        })},
        {"vertex attributes: ",                   after_generator([](GEO::Mesh& mesh) { GEO::Attribute<float> extra{mesh.vertices.attributes(), "extra"}; extra[0] = 1.0f; })}
    });
}

// The attributes of vertex 100 of a tree, and what of them may differ.
TEST(Kit_shape_compare, finds_a_difference_of_the_wind_data)
{
    using erhe::geometry::Attribute_descriptors;
    const auto change = [](const erhe::geometry::Attribute_descriptor& descriptor, const GEO::vec4f& by) {
        return after_generator([&descriptor, by](GEO::Mesh& mesh) {
            erhe::geometry::Attribute_present<GEO::vec4f> attribute{mesh.vertices.attributes(), descriptor};
            attribute.set(100, attribute.get(100) + by);
        });
    };
    const GEO::vec4f place {0.0f, 2.0e-5f, 0.0f, 0.0f};
    const GEO::vec4f last  {0.0f, 0.0f,    0.0f, 2.0e-4f};
    expect_found({
        {"wind attributes: no, not yes",            after_generator([](GEO::Mesh& mesh) { mesh.vertices.attributes().delete_attribute_store(Attribute_descriptors::s_wind_leaf.present_name); }), "nature.tree"},
        {"vertex 100: wind branch root: ",          change(Attribute_descriptors::s_wind_branch_origin, place), "nature.tree"},
        {"vertex 100: wind branch weight: ",        change(Attribute_descriptors::s_wind_branch_origin, last),  "nature.tree"},
        {"vertex 100: wind branch axis: ",          change(Attribute_descriptors::s_wind_branch_axis,   place), "nature.tree"},
        {"vertex 100: wind branch phase: ",         change(Attribute_descriptors::s_wind_branch_axis,   GEO::vec4f{0.0f, 0.0f, 0.0f, 1.0e-6f}), "nature.tree"},
        {"vertex 100: leaf coordinate: ",           change(Attribute_descriptors::s_wind_leaf,          GEO::vec4f{2.0e-4f, 0.0f, 0.0f, 0.0f}), "nature.tree"},
        {"vertex 100: wind branch flexibility: ",   change(Attribute_descriptors::s_wind_leaf,          GEO::vec4f{0.0f, 0.0f, 1.0e-6f, 0.0f}), "nature.tree"}
    });
    const Plant within{"", change(Attribute_descriptors::s_wind_branch_origin, GEO::vec4f{0.0f, 0.0f, 0.0f, 5.0e-5f}), "nature.tree"};
    EXPECT_EQ(find_difference(within), "");
}

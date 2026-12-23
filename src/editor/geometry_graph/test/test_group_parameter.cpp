#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/group_value.hpp"

#include "erhe_property/owner_type.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <string_view>

namespace {

using editor::Geometry_group_direction;
using editor::Geometry_group_pin;
using json = nlohmann::json;

// The refusal, else what the pin writes.
[[nodiscard]] auto round_trip(const json& in) -> json
{
    Geometry_group_pin pin;
    const std::string  refusal = editor::read_geometry_group_pin(in, Geometry_group_direction::input, pin);
    if (!refusal.empty()) {
        return refusal;
    }
    json out = json::object();
    editor::write_geometry_group_pin(pin, out);
    return out;
}

[[nodiscard]] auto make_input() -> std::shared_ptr<editor::Geometry_graph_node>
{
    return editor::make_geometry_graph_node(editor::test::get_empty_context(), "group_input");
}

[[nodiscard]] auto get_parameters(const editor::Geometry_graph_node& node) -> json
{
    json out = json::object();
    node.write_parameters(out);
    return out;
}

} // anonymous namespace

TEST(Geometry_group_parameter, an_input_without_the_fields_writes_none)
{
    const json plain{{"name", "width"}, {"type", "float"}, {"order", 1}, {"default", 2.5}};
    EXPECT_EQ(round_trip(plain), plain);
}

TEST(Geometry_group_parameter, the_fields_read_back)
{
    for (const json& in : {
        json{{"name", "width"}, {"type", "float"}, {"order", 0}, {"default", 1.0}, {"description", "Size along X"}, {"unit", "m"}, {"min", 0.05}, {"max", 64.0},
             {"default_scale", "modules"}, {"derive", {{"min", 0.5}, {"max", 3.0}, {"step", 0.25}, {"by_default", true}}}, {"text", "unless_default"}},
        json{{"name", "count"}, {"type", "int"}, {"order", 1}, {"default", 4}, {"unit", "count"}, {"min", 1}, {"max", 9}, {"derive", {{"min", 2}, {"max", 5}}}},
        json{{"name", "style"}, {"type", "int"}, {"order", 2}, {"default", 1}, {"labels", {"plain", "round"}}, {"derive", json::object()}},
        json{{"name", "in"}, {"type", "geometry"}, {"order", 3}, {"description", "What it bends"}}
    }) {
        EXPECT_EQ(round_trip(in), in);
    }
}

TEST(Geometry_group_parameter, refusals)
{
    class Case
    {
    public:
        json        in;
        const char* refusal;
    };
    for (const Case& entry : {
        Case{{{"type", "vec3"}, {"min", 0}, {"max", 1}},                        "'min' needs a float or int input"},
        Case{{{"type", "float"}, {"min", 0}},                                   "both 'min' and 'max'"},
        Case{{{"type", "float"}, {"min", 2}, {"max", 1}},                       "is empty"},
        Case{{{"type", "int"}, {"min", 0.5}, {"max", 1}},                       "is not of type int"},
        Case{{{"type", "float"}, {"unit", "feet"}},                             "is no unit"},
        Case{{{"type", "int"}, {"default_scale", "modules"}},                   "'default_scale' needs a float input"},
        Case{{{"type", "float"}, {"labels", {"a"}}},                            "'labels' needs an int input"},
        Case{{{"type", "int"}, {"labels", {"a", "a"}}},                         "twice"},
        Case{{{"type", "int"}, {"labels", {"a"}}, {"min", 0}, {"max", 1}},      "'labels' state the range"},
        Case{{{"type", "float"}, {"derive", json::object()}},                   "'derive' needs 'min' and 'max'"},
        Case{{{"type", "int"}, {"derive", {{"min", 0}, {"max", 1}, {"step", 1}}}}, "of a float input"},
        Case{{{"type", "int"}, {"text", "unless_default"}},                     "'text' needs"},
        Case{{{"type", "float"}, {"description", 3}},                           "must be a string"},
    }) {
        const json result = round_trip(entry.in);
        ASSERT_TRUE(result.is_string()) << entry.in.dump();
        EXPECT_NE(result.get<std::string>().find(entry.refusal), std::string::npos) << result;
    }
}

TEST(Geometry_group_parameter, a_change_keeps_the_rest_and_the_whole_state_replaces_it)
{
    const std::shared_ptr<editor::Geometry_graph_node> node = make_input();
    node->read_parameters({{"name", "width"}, {"type", "float"}, {"default", 2.0}});
    const json before = get_parameters(*node);
    node->read_parameters({{"unit", "m"}, {"min", 0.0}, {"max", 4.0}});
    node->read_parameters({{"default", 3.0}});
    EXPECT_EQ(get_parameters(*node)["max"], 4.0);
    EXPECT_EQ(get_parameters(*node)["unit"], "m");
    node->read_parameters({{"min", nullptr}, {"max", nullptr}});
    EXPECT_FALSE(get_parameters(*node).contains("max"));
    EXPECT_EQ(get_parameters(*node)["unit"], "m");
    node->read_parameters(before); // as an undo does
    EXPECT_EQ(get_parameters(*node), before);
    node->read_parameters({{"description", "Size"}, {"min", 0.0}, {"max", 4.0}});
    node->read_parameters({{"type", "vec3"}}); // the range was of a float
    EXPECT_EQ(get_parameters(*node)["type"], "vec3");
    EXPECT_FALSE(get_parameters(*node).contains("min"));
    EXPECT_EQ(get_parameters(*node)["description"], "Size");
}

TEST(Geometry_group_parameter, a_pin_of_a_group_has_no_type_of_a_shape_member)
{
    constexpr std::array<std::string_view, 8> c_shape_types{"connector", "handle", "supply", "property", "detail_count", "seed", "check", "light_frame"};
    for (const std::string& type : editor::get_geometry_pin_type_names()) {
        const bool is_of_group = std::ranges::find(c_shape_types, type) == c_shape_types.end();
        const json result      = round_trip({{"type", type}});
        EXPECT_EQ(result.is_object(), is_of_group) << result;
        EXPECT_EQ(std::ranges::find(editor::get_geometry_group_pin_type_names(), type) != editor::get_geometry_group_pin_type_names().end(), is_of_group) << type;
    }
}

TEST(Geometry_group_parameter, an_edit_of_labels_keeps_the_seed_rule_until_they_appear_or_vanish)
{
    const std::shared_ptr<editor::Geometry_graph_node> seed = make_input();
    const std::shared_ptr<editor::Geometry_graph_node> node = make_input();
    editor::Geometry_graph                             graph;
    graph.register_node(seed.get());
    graph.register_node(node.get());
    seed->read_parameters({{"name", "seed"}, {"type", "int"}});
    node->read_parameters({{"name", "form"}, {"type", "int"}, {"labels", {"low", "high"}}, {"derive", {{"by_default", true}}}});
    ASSERT_NE(graph.connect(&seed->get_output_pins()[0], &node->get_input_pins()[0]), nullptr);
    const auto edit = [&node](const char* const text) {
        const json change = editor::make_geometry_group_label_edit(static_cast<const editor::Group_input_node&>(*node).get_group_pin().parameter, text);
        const std::string refusal = node->refuse_parameters(change);
        node->read_parameters(change);
        return refusal;
    };
    EXPECT_EQ(edit("low, middle,high"), "");
    EXPECT_EQ(get_parameters(*node)["labels"], json({"low", "middle", "high"}));
    EXPECT_EQ(get_parameters(*node)["derive"], json({{"by_default", true}}));
    // Without labels the rule needs a range, so it goes, and the link holds it.
    EXPECT_EQ(edit(""), "the seed is linked; disconnect it first");
    EXPECT_EQ(get_parameters(*node)["labels"].size(), 3u);
    graph.disconnect(graph.get_links().front().get());
    EXPECT_EQ(edit(""), "");
    EXPECT_FALSE(get_parameters(*node).contains("labels"));
    EXPECT_FALSE(get_parameters(*node).contains("derive"));
    node->read_parameters({{"min", 0}, {"max", 4}, {"derive", {{"min", 1}, {"max", 2}}}});
    EXPECT_EQ(edit("one"), "");
    EXPECT_FALSE(get_parameters(*node).contains("min"));
    EXPECT_FALSE(get_parameters(*node).contains("derive"));
    graph.unregister_node(node.get());
    graph.unregister_node(seed.get());
}

TEST(Geometry_group_parameter, the_ranges_of_instance_values_allocate_no_owner_type)
{
    editor::Group_node  node{editor::test::get_empty_context()};
    editor::Group_value value{node, "width", editor::Geometry_pin_key::float_value};
    const erhe::property::Owner_type owner_type = value.get_property_owner_type();
    const erhe::property::Owner_type before     = erhe::property::allocate_owner_type(erhe::property::root_owner_type, "before");
    const erhe::property::Dependency_property* const property = erhe::property::Property_registry::get().find_for_object(owner_type, "value");
    ASSERT_NE(property, nullptr);
    for (int i = 0; i < 1000; ++i) {
        value.set_parameter(editor::Geometry_group_parameter{.unit = editor::Kit_unit::meters, .range = editor::Geometry_group_parameter::Range{0.0, static_cast<double>(i)}});
        const erhe::property::Property_object_ui ui = property->get_metadata(value.get_property_owner_type()).ui.get_object_ui(value);
        ASSERT_EQ(ui.min, 0.0f);
        ASSERT_EQ(ui.max, static_cast<float>(i));
        ASSERT_EQ(ui.unit, "m");
    }
    EXPECT_EQ(value.get_property_owner_type(), owner_type);
    EXPECT_EQ(erhe::property::allocate_owner_type(erhe::property::root_owner_type, "after"), before + 1);
}

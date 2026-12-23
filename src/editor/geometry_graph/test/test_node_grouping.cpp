#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_node_grouping.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "geometry_graph/test/group_instance.hpp"
#include "graph_editor/embedded_group.hpp"

#include "erhe_graph/link.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

namespace {

using namespace editor;
using editor::test::Group_builder;
using editor::test::get_empty_context;

} // anonymous namespace

// A Group Input that takes its value from the seed has an input pin with a link, and is no output of the group for that.
TEST(Geometry_node_grouping, ungroup_does_not_take_a_seed_link_for_an_output)
{
    Group_builder     builder;
    const std::size_t width = builder.add_node(
        "group_input", {{"name", "width"}, {"type", "float"}, {"order", 0}, {"default", 2.0f}, {"min", 0.0}, {"max", 4.0}, {"derive", {{"min", 1.0}, {"max", 3.0}}}}
    );
    builder.add_node("group_input", {{"name", "seed"}, {"type", "int"}, {"order", 1}, {"default", 7}});
    const std::size_t half = builder.add_node("math", {{"operation", 2}, {"b", 0.5f}});
    builder.add_link(width, half, 0);
    builder.add_output("half", "float", half);
    builder.add_seed_links();
    const std::shared_ptr<const Embedded_group> definition = builder.make("test_half");

    const std::shared_ptr<Group_node> group = std::make_shared<Group_node>(get_empty_context());
    group->set_embedded_group(definition);
    ASSERT_EQ(group->get_definition_error(), "");
    const std::shared_ptr<Geometry_graph_node>              sink = make_geometry_graph_node(get_empty_context(), "math");
    const std::vector<std::shared_ptr<Geometry_graph_node>> nodes{group, sink};
    Geometry_graph                                          graph;
    graph.register_node(group.get());
    graph.register_node(sink.get());
    ASSERT_NE(graph.connect(&group->get_output_pins()[0], &sink->get_input_pins()[0]), nullptr);

    std::string            refusal;
    Geometry_grouping_level level{.nodes = nodes, .graph = graph, .groups = {}, .find_place = [](const Geometry_graph_node&) { return std::nullopt; }};
    ASSERT_NE(level.groups.add(definition, refusal), nullptr) << refusal;
    Geometry_node_replacement replacement;
    EXPECT_EQ(plan_ungroup(get_empty_context(), level, group, replacement), "");

    // The value of width into the math node, and that node into the sink: no value of the seed.
    std::vector<std::string> links;
    for (const Geometry_graph_link_record& link : replacement.links) {
        links.push_back(link.source_node->get_factory_type_name() + " " + link.sink_node->get_factory_type_name() + " " + std::to_string(link.sink_pin.slot));
    }
    EXPECT_EQ(links, (std::vector<std::string>{"float math 0", "math math 0"}));
    EXPECT_EQ(replacement.added.size(), 2u);
    graph.unregister_node(sink.get());
    graph.unregister_node(group.get());
}

// The mesh a shape_output gives an instance has no pin in the group: a node that makes it takes the link.
TEST(Geometry_node_grouping, ungroup_of_a_shape_keeps_the_link_of_its_mesh)
{
    Group_builder     builder;
    const std::size_t box    = builder.add_node("box");
    const std::size_t output = builder.add_node(c_shape_output_type, {{"hard_edge_angle", 35.0f}});
    builder.add_link(box, output, Shape_output_node::c_mesh_slot);
    const std::shared_ptr<const Embedded_group> definition = builder.make("test_shape");

    const std::shared_ptr<Group_node> group = std::make_shared<Group_node>(get_empty_context());
    group->set_embedded_group(definition);
    ASSERT_EQ(group->get_definition_error(), "");
    const std::shared_ptr<Geometry_graph_node>              sink = make_geometry_graph_node(get_empty_context(), "join");
    const std::vector<std::shared_ptr<Geometry_graph_node>> nodes{group, sink};
    Geometry_graph                                          graph;
    graph.register_node(group.get());
    graph.register_node(sink.get());
    ASSERT_NE(graph.connect(&group->get_output_pins()[0], &sink->get_input_pins()[0]), nullptr);

    std::string             refusal;
    Geometry_grouping_level level{.nodes = nodes, .graph = graph, .groups = {}, .find_place = [](const Geometry_graph_node&) { return std::nullopt; }};
    ASSERT_NE(level.groups.add(definition, refusal), nullptr) << refusal;
    Geometry_node_replacement replacement;
    EXPECT_EQ(plan_ungroup(get_empty_context(), level, group, replacement), "");
    std::vector<std::string> links;
    for (const Geometry_graph_link_record& link : replacement.links) {
        links.push_back(link.source_node->get_factory_type_name() + " " + link.sink_node->get_factory_type_name() + " " + std::to_string(link.sink_pin.slot));
    }
    EXPECT_EQ(links, (std::vector<std::string>{"box shape_output 0", "box part_to_geometry 0", "part_to_geometry join 0"}));
    ASSERT_EQ(replacement.added.size(), 3u);
    nlohmann::json parameters = nlohmann::json::object();
    replacement.added.back()->write_parameters(parameters);
    EXPECT_EQ(parameters["hard_edge_angle"], 35.0f);
    graph.unregister_node(sink.get());
    graph.unregister_node(group.get());
}

TEST(Geometry_node_grouping, a_group_cuts_no_link_of_a_shape_member)
{
    const std::shared_ptr<Geometry_graph_node>              connector = make_geometry_graph_node(get_empty_context(), "connector");
    const std::shared_ptr<Geometry_graph_node>              supply    = make_geometry_graph_node(get_empty_context(), "supply");
    const std::vector<std::shared_ptr<Geometry_graph_node>> nodes{connector, supply};
    Geometry_graph                                          graph;
    graph.register_node(connector.get());
    graph.register_node(supply.get());
    ASSERT_NE(graph.connect(&connector->get_output_pins()[0], &supply->get_input_pins()[0]), nullptr);
    const Geometry_grouping_level level{.nodes = nodes, .graph = graph, .groups = {}, .find_place = [](const Geometry_graph_node&) { return std::nullopt; }};
    Geometry_node_replacement     replacement;
    for (const std::shared_ptr<Geometry_graph_node>& selected : nodes) {
        EXPECT_EQ(
            plan_group_selected(get_empty_context(), level, {selected}, "", replacement),
            "the link of 'Connector' to 'Supply' is of type connector, which goes through no group; select both nodes or neither"
        );
    }
    EXPECT_EQ(plan_group_selected(get_empty_context(), level, nodes, "", replacement), "");
    graph.unregister_node(supply.get());
    graph.unregister_node(connector.get());
}

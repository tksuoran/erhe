#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_payload.hpp"
#include "geometry_graph/nodes/shape_member_nodes.hpp"
#include "geometry_graph/test/group_instance.hpp"
#include "graph_editor/graph_pin_filter.hpp"

#include "erhe_graph/link.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <map>
#include <string>

namespace {

using namespace editor;

// width -> half -> box -> output, half -> connector -> output, width -> handle -> output, and a lone math node.
class Shape_graph
{
public:
    Shape_graph()
    {
        for (const auto& [name, type] : std::map<std::string, std::string>{
            {"width", "float"}, {"half", "math"}, {"box", "box"}, {"connector", "connector"}, {"handle", "handle"}, {"output", "shape_output"}, {"lone", "math"}
        }) {
            nodes[name] = make_geometry_graph_node(test::get_empty_context(), type);
            graph.register_node(nodes[name].get());
        }
        link("width", "half",      0);
        link("half",  "box",       4);
        link("half",  "connector", 1);
        link("width", "handle",    0);
        link("box",       "output", 0);
        link("connector", "output", 9);
        link("handle",    "output", 10);
        graph.sort();
    }

    ~Shape_graph()
    {
        for (const auto& [name, node] : nodes) {
            graph.unregister_node(node.get());
        }
    }

    // The names of the hidden nodes, sorted.
    [[nodiscard]] auto get_hidden(const std::vector<std::size_t>& keys, const std::string& kept = {}) const -> std::string
    {
        Graph_pin_filter filter;
        for (const std::size_t key : keys) {
            filter.hide(key);
        }
        std::vector<std::size_t> hidden;
        find_hidden_nodes(graph, filter, [&](const erhe::graph::Node& node) { return kept.empty() || (nodes.at(kept).get() != &node); }, hidden);
        std::string text;
        for (const auto& [name, node] : nodes) {
            if (std::ranges::binary_search(hidden, node->get_id())) {
                text += (text.empty() ? "" : " ") + name;
            }
        }
        return text;
    }

    Geometry_graph                                              graph;
    std::map<std::string, std::shared_ptr<Geometry_graph_node>> nodes;

private:
    void link(const std::string& source, const std::string& sink, const std::size_t slot)
    {
        ASSERT_NE(graph.connect(&nodes[source]->get_output_pins()[0], &nodes[sink]->get_input_pins()[slot]), nullptr) << source << " " << sink;
    }
};

} // anonymous namespace

TEST(Graph_pin_filter, nothing_is_hidden_without_a_kind)
{
    const Shape_graph shape;
    EXPECT_EQ(shape.get_hidden({}), "");
    EXPECT_EQ(shape.get_hidden({Geometry_pin_key::mat4_value}), ""); // no node leads on through it alone
}

TEST(Graph_pin_filter, members_go_with_their_pins_and_the_output_stays)
{
    const Shape_graph shape;
    EXPECT_EQ(shape.get_hidden({Geometry_pin_key::kit_connector}), "connector");
    EXPECT_EQ(shape.get_hidden({Geometry_pin_key::kit_handle}),    "handle");
    EXPECT_EQ(shape.get_hidden({Geometry_pin_key::kit_connector, Geometry_pin_key::kit_handle}), "connector handle");
}

TEST(Graph_pin_filter, what_leads_to_hidden_nodes_alone_goes_too)
{
    const Shape_graph shape;
    EXPECT_EQ(shape.get_hidden({Geometry_pin_key::part}), "box"); // the connector still takes the half
    EXPECT_EQ(shape.get_hidden({Geometry_pin_key::part, Geometry_pin_key::kit_connector}), "box connector half");
    EXPECT_EQ(shape.get_hidden({Geometry_pin_key::part, Geometry_pin_key::kit_connector, Geometry_pin_key::kit_handle}), "box connector half handle output width");
}

TEST(Graph_pin_filter, a_node_without_links_and_one_that_may_not_go_stay)
{
    const Shape_graph shape;
    EXPECT_EQ(shape.get_hidden({Geometry_pin_key::float_value}), "half width"); // not the lone one
    EXPECT_EQ(shape.get_hidden({Geometry_pin_key::part, Geometry_pin_key::kit_connector}, "connector"), "box");
}

// The set is found again after a change alone, and has no node that is gone.
TEST(Graph_pin_filter, the_hidden_nodes_are_found_again_after_a_change)
{
    Shape_graph      shape;
    Graph_pin_filter filter;
    Hidden_nodes     hidden;
    const auto update = [&](const erhe::graph::Graph* const graph) {
        return hidden.update(graph, filter, [](const erhe::graph::Node&) { return true; });
    };
    const auto is_hidden = [&](const std::string& name) { return hidden.contains(shape.nodes.at(name)->get_id()); };
    EXPECT_TRUE(update(&shape.graph));
    EXPECT_FALSE(update(&shape.graph));
    filter.hide(Geometry_pin_key::kit_connector);
    EXPECT_TRUE(update(&shape.graph));
    EXPECT_FALSE(update(&shape.graph));
    EXPECT_EQ(hidden.get_ids().size(), 1u);
    EXPECT_TRUE(is_hidden("connector"));

    // A link, a pin and a node.
    erhe::graph::Pin& connector_output = shape.nodes.at("connector")->get_output_pins()[0];
    shape.graph.disconnect(connector_output.get_links().front());
    EXPECT_TRUE(update(&shape.graph));
    EXPECT_TRUE(is_hidden("connector")); // its hidden output is all it has
    shape.nodes.at("connector")->make_output_pin(Geometry_pin_key::float_value, "more");
    EXPECT_TRUE(update(&shape.graph));
    EXPECT_FALSE(is_hidden("connector")); // an output of a shown kind waits for a link
    filter.hide(Geometry_pin_key::kit_handle);
    EXPECT_TRUE(update(&shape.graph));
    EXPECT_TRUE(is_hidden("handle"));
    shape.graph.unregister_node(shape.nodes.at("handle").get());
    EXPECT_TRUE(update(&shape.graph));
    EXPECT_TRUE(hidden.get_ids().empty());
    shape.graph.register_node(shape.nodes.at("handle").get());

    // Another graph, and none.
    Shape_graph other;
    EXPECT_TRUE(update(&other.graph));
    EXPECT_TRUE(hidden.contains(other.nodes.at("connector")->get_id()));
    EXPECT_TRUE(update(nullptr));
    EXPECT_TRUE(hidden.get_ids().empty());
    EXPECT_FALSE(update(nullptr));
}

// The links that say where a value comes from go without the other int links.
TEST(Graph_pin_filter, seed_links_are_a_kind_of_their_own)
{
    Geometry_graph graph;
    std::map<std::string, std::shared_ptr<Geometry_graph_node>> nodes;
    for (const auto& [name, type] : std::map<std::string, std::string>{{"seed", "group_input"}, {"width", "group_input"}, {"random", "random"}, {"other", "float"}}) {
        nodes[name] = make_geometry_graph_node(test::get_empty_context(), type);
        graph.register_node(nodes[name].get());
    }
    nodes["seed"]->read_parameters({{"name", "seed"}, {"type", "int"}});
    nodes["width"]->read_parameters({{"name", "width"}, {"type", "float"}, {"min", 0}, {"max", 1}, {"derive", {{"min", 0}, {"max", 1}}}});
    erhe::graph::Pin& seed_pin = nodes["width"]->get_input_pins()[0];
    EXPECT_EQ(graph.connect(&nodes["other"]->get_output_pins()[0], &seed_pin), nullptr); // no int
    ASSERT_NE(graph.connect(&nodes["seed"]->get_output_pins()[0], &seed_pin), nullptr);
    std::vector<std::size_t> hidden;
    Graph_pin_filter         filter;
    filter.hide(Geometry_pin_key::kit_seed);
    EXPECT_TRUE(is_link_hidden(*graph.get_links().front(), filter));
    find_hidden_nodes(graph, filter, [](const erhe::graph::Node&) { return true; }, hidden);
    EXPECT_EQ(hidden, std::vector<std::size_t>{nodes["seed"]->get_id()}); // it feeds nothing else here
    for (const auto& [name, node] : nodes) {
        graph.unregister_node(node.get());
    }
}

// What a member node shows of its links follows each change of them.
TEST(Shape_member_node, shows_the_names_its_links_have_now)
{
    Shape_graph   shape;
    Handle_node&  handle = static_cast<Handle_node&>(*shape.nodes.at("handle"));
    Supply_node   supply;
    const auto    get_title = [&handle]() { return handle.get_shown().title; };
    EXPECT_EQ(get_title(), "0: (no parameter) -x");
    EXPECT_EQ(handle.get_shown().inputs[0], "no Group Input"); // a float node
    ASSERT_EQ(handle.get_shown().warnings.size(), 1u);
    EXPECT_EQ(handle.get_shown().warnings, handle.get_warnings());

    const std::shared_ptr<Geometry_graph_node> input = make_geometry_graph_node(test::get_empty_context(), "group_input");
    input->read_parameters({{"name", "width"}, {"type", "float"}});
    shape.graph.register_node(input.get());
    erhe::graph::Pin& parameter = handle.get_input_pins()[Handle_node::c_parameter_slot];
    shape.graph.disconnect(parameter.get_links().front());
    EXPECT_EQ(handle.get_shown().inputs[0], "not linked");
    ASSERT_NE(shape.graph.connect(&input->get_output_pins()[0], &parameter), nullptr);
    EXPECT_EQ(get_title(), "0: width -x");
    EXPECT_TRUE(handle.get_shown().warnings.empty());
    const char* const text = handle.get_shown().title.c_str();
    EXPECT_EQ(handle.get_shown().title.c_str(), text);
    input->read_parameters({{"name", "length"}});
    EXPECT_EQ(get_title(), "0: length -x");
    handle.read_parameters({{"order", 3}, {"side", "+x"}});
    EXPECT_EQ(get_title(), "3: length +x");
    shape.graph.disconnect(handle.get_output_pins()[0].get_links().front());
    EXPECT_EQ(handle.get_shown().warnings, std::vector<std::string>{"Not of the shape: link it to the Shape Output"});

    // The connector's name at a supply.
    Connector_node& connector = static_cast<Connector_node&>(*shape.nodes.at("connector"));
    connector.read_parameters({{"name", "top"}});
    shape.graph.register_node(&supply);
    ASSERT_NE(shape.graph.connect(&connector.get_output_pins()[0], &supply.get_input_pins()[Supply_node::c_connector_slot]), nullptr);
    EXPECT_EQ(supply.get_shown().inputs[Supply_node::c_connector_slot], "top");
    connector.read_parameters({{"name", "end"}});
    EXPECT_EQ(supply.get_shown().inputs[Supply_node::c_connector_slot], "end");
    EXPECT_EQ(connector.get_shown().title, "0: end");
    shape.graph.unregister_node(&supply);
    shape.graph.unregister_node(input.get());
}

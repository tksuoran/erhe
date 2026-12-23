#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_payload.hpp"
#include "geometry_graph/test/group_instance.hpp"
#include "graph_editor/graph_pin_filter.hpp"

#include "erhe_graph/link.hpp"

#include <gtest/gtest.h>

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
        Graph_node_set hidden;
        find_hidden_nodes(graph, filter, [&](const erhe::graph::Node& node) { return kept.empty() || (nodes.at(kept).get() != &node); }, hidden);
        std::string text;
        for (const auto& [name, node] : nodes) {
            if (hidden.contains(node.get())) {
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

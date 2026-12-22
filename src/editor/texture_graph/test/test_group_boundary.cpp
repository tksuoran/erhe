// The boundary of a selection that becomes a group (doc/editor/geometry_nodes.md "Group Selected and Ungroup").

#include "graph_editor/group_boundary.hpp"

#include <gtest/gtest.h>

#include <string>
#include <vector>

namespace editor {
namespace {

constexpr std::size_t geometry_key = 1;
constexpr std::size_t float_key    = 2;
constexpr std::size_t max_pins     = 16;

using enum Group_boundary_selection;

// Each node has the id 100 + its index.
class Graph
{
public:
    auto add(const std::string& name, const Group_boundary_selection selection, const float x, const float y, const std::vector<Group_boundary_pin>& inputs, const std::vector<Group_boundary_pin>& outputs) -> std::size_t
    {
        nodes.push_back(Group_boundary_node{.id = 100 + nodes.size(), .name = name, .x = x, .y = y, .inputs = inputs, .outputs = outputs, .refusal = {}, .kind = {}, .selection = selection});
        return nodes.size() - 1;
    }
    // One geometry input "in" and one geometry output "out".
    auto add_filter(const std::string& name, const Group_boundary_selection selection, const float x, const float y = 0.0f) -> std::size_t
    {
        return add(name, selection, x, y, {{"in", geometry_key}}, {{"out", geometry_key}});
    }
    void link(const std::size_t source, const std::size_t source_slot, const std::size_t sink, const std::size_t sink_slot)
    {
        links.push_back(Group_boundary_link{.source_node = source, .source_slot = source_slot, .sink_node = sink, .sink_slot = sink_slot});
    }
    auto find() -> std::string { return find_group_boundary(nodes, links, max_pins, boundary); }

    std::vector<Group_boundary_node> nodes;
    std::vector<Group_boundary_link> links;
    Group_boundary                   boundary;
};

auto pin_names(const std::vector<Group_interface_pin>& pins) -> std::vector<std::string>
{
    std::vector<std::string> names;
    for (const Group_interface_pin& pin : pins) {
        names.push_back(pin.name);
    }
    return names;
}

// "<source>><sink>" with "node.slot" for a node and "#pin" for a pin of the group.
auto text(const std::vector<Group_link>& links) -> std::vector<std::string>
{
    const auto end_text = [](const Group_link_end& end) {
        return end.node.has_value() ? (std::to_string(end.node.value()) + "." + std::to_string(end.slot)) : ("#" + std::to_string(end.slot));
    };
    std::vector<std::string> result;
    for (const Group_link& link : links) {
        result.push_back(end_text(link.source) + ">" + end_text(link.sink));
    }
    return result;
}

using Texts   = std::vector<std::string>;
using Indices = std::vector<std::size_t>;

TEST(Group_boundary, no_boundary)
{
    Graph graph;
    const std::size_t a = graph.add_filter("a", selected, 0.0f);
    const std::size_t b = graph.add_filter("b", selected, 1.0f);
    graph.link(a, 0, b, 0);
    EXPECT_EQ(graph.find(), "");
    EXPECT_EQ(graph.boundary.members, (Indices{a, b}));
    EXPECT_TRUE(graph.boundary.inputs.empty());
    EXPECT_TRUE(graph.boundary.outputs.empty());
    EXPECT_EQ(text(graph.boundary.inner_links), (Texts{"0.0>1.0"}));
    EXPECT_TRUE(graph.boundary.outer_links.empty());
}

TEST(Group_boundary, chain)
{
    Graph graph;
    const std::size_t a = graph.add_filter("a", outside,  0.0f);
    const std::size_t b = graph.add_filter("b", selected, 1.0f);
    const std::size_t c = graph.add_filter("c", outside,  2.0f);
    graph.link(a, 0, b, 0);
    graph.link(b, 0, c, 0);
    EXPECT_EQ(graph.find(), "");
    EXPECT_EQ(pin_names(graph.boundary.inputs),  (Texts{"in"}));
    EXPECT_EQ(pin_names(graph.boundary.outputs), (Texts{"out"}));
    EXPECT_EQ(graph.boundary.inputs[0].key, geometry_key);
    EXPECT_EQ(text(graph.boundary.inner_links), (Texts{"#0>1.0", "1.0>#0"}));
    EXPECT_EQ(text(graph.boundary.outer_links), (Texts{"0.0>#0", "#0>2.0"}));
}

TEST(Group_boundary, one_source_of_several_pins_is_one_input)
{
    Graph graph;
    const std::size_t number = graph.add("number", outside,  0.0f, 0.0f, {}, {{"value", float_key}});
    const std::size_t low    = graph.add("low",    selected, 1.0f, 9.0f, {{"height", float_key}}, {});
    const std::size_t high   = graph.add("high",   selected, 1.0f, 1.0f, {{"radius", float_key}, {"depth", float_key}}, {});
    graph.link(number, 0, low,  0);
    graph.link(number, 0, high, 1);
    graph.link(number, 0, high, 0);
    EXPECT_EQ(graph.find(), "");
    EXPECT_EQ(pin_names(graph.boundary.inputs), (Texts{"radius"})); // of the highest node, its first slot
    EXPECT_EQ(graph.boundary.inputs[0].links, (Indices{2, 1, 0}));
    EXPECT_EQ(text(graph.boundary.inner_links), (Texts{"#0>1.0", "#0>2.1", "#0>2.0"}));
    EXPECT_EQ(text(graph.boundary.outer_links), (Texts{"0.0>#0"}));
}

TEST(Group_boundary, one_source_with_several_sinks_is_one_output)
{
    Graph graph;
    const std::size_t a = graph.add_filter("a", selected, 0.0f);
    const std::size_t b = graph.add_filter("b", outside,  1.0f);
    const std::size_t c = graph.add_filter("c", outside,  1.0f, 5.0f);
    graph.link(a, 0, b, 0);
    graph.link(a, 0, c, 0);
    EXPECT_EQ(graph.find(), "");
    EXPECT_EQ(pin_names(graph.boundary.outputs), (Texts{"out"}));
    EXPECT_EQ(graph.boundary.outputs[0].links, (Indices{0, 1}));
    EXPECT_EQ(text(graph.boundary.inner_links), (Texts{"0.0>#0"}));
    EXPECT_EQ(text(graph.boundary.outer_links), (Texts{"#0>1.0", "#0>2.0"}));
}

TEST(Group_boundary, links_of_one_pin_keep_their_order)
{
    Graph graph;
    const std::size_t a         = graph.add_filter("a", outside,  0.0f, 0.0f);
    const std::size_t b         = graph.add_filter("b", selected, 0.0f, 1.0f);
    const std::size_t c         = graph.add_filter("c", outside,  0.0f, 2.0f);
    const std::size_t inner     = graph.add_filter("inner join", selected, 1.0f, 0.0f);
    const std::size_t outer     = graph.add_filter("outer join", outside,  2.0f, 0.0f);
    graph.link(c, 0, inner, 0);
    graph.link(b, 0, inner, 0);
    graph.link(a, 0, inner, 0);
    graph.link(a,     0, outer, 0);
    graph.link(inner, 0, outer, 0);
    graph.link(c,     0, outer, 0);
    graph.link(b,     0, outer, 0);
    EXPECT_EQ(graph.find(), "");
    EXPECT_EQ(pin_names(graph.boundary.inputs),  (Texts{"in", "in 2"}));
    EXPECT_EQ(pin_names(graph.boundary.outputs), (Texts{"out", "out 2"}));
    EXPECT_EQ(graph.boundary.inputs [0].node, c);
    EXPECT_EQ(graph.boundary.outputs[0].node, inner); // above b
    EXPECT_EQ(text(graph.boundary.inner_links), (Texts{"#0>3.0", "1.0>3.0", "#1>3.0", "3.0>#0", "1.0>#1"}));
    EXPECT_EQ(text(graph.boundary.outer_links), (Texts{"2.0>#0", "0.0>#1", "0.0>4.0", "#0>4.0", "2.0>4.0", "#1>4.0"}));
}

TEST(Group_boundary, order_is_by_canvas_position_then_slot)
{
    Graph graph;
    const std::size_t source = graph.add("source", outside,  0.0f, 0.0f, {}, {{"a", float_key}, {"b", float_key}, {"c", float_key}, {"d", float_key}});
    const std::size_t low    = graph.add("low",    selected, 1.0f, 8.0f, {{"low", float_key}}, {});
    const std::size_t right  = graph.add("right",  selected, 5.0f, 2.0f, {{"right", float_key}}, {});
    const std::size_t left   = graph.add("left",   selected, 1.0f, 2.0f, {{"first", float_key}, {"second", float_key}}, {});
    graph.link(source, 0, low,   0);
    graph.link(source, 1, right, 0);
    graph.link(source, 2, left,  1);
    graph.link(source, 3, left,  0);
    EXPECT_EQ(graph.find(), "");
    EXPECT_EQ(pin_names(graph.boundary.inputs), (Texts{"first", "second", "right", "low"}));
}

TEST(Group_boundary, names_are_unique_as_identifiers)
{
    Graph graph;
    const std::size_t source = graph.add("source", outside,  0.0f, 0.0f, {}, {{"a", float_key}, {"b", float_key}, {"c", float_key}, {"d", float_key}, {"e", float_key}});
    const std::size_t node   = graph.add("node",   selected, 1.0f, 0.0f, {{"a b", float_key}, {"a_b", float_key}, {"", float_key}, {"", float_key}, {"in 2", float_key}}, {});
    for (std::size_t slot = 0; slot < 5; ++slot) {
        graph.link(source, slot, node, slot);
    }
    EXPECT_EQ(graph.find(), "");
    EXPECT_EQ(pin_names(graph.boundary.inputs), (Texts{"a b", "a_b 2", "in", "in 2", "in 2 2"}));
}

TEST(Group_boundary, node_between_two_selected_is_refused)
{
    Graph graph;
    const std::size_t a      = graph.add_filter("a",      selected, 0.0f);
    const std::size_t before = graph.add_filter("before", outside,  1.0f);
    const std::size_t middle = graph.add_filter("middle", outside,  2.0f);
    const std::size_t b      = graph.add_filter("b",      selected, 3.0f);
    const std::size_t after  = graph.add_filter("after",  outside,  4.0f);
    graph.link(a,      0, before, 0);
    graph.link(a,      0, middle, 0);
    graph.link(middle, 0, b,      0);
    graph.link(b,      0, after,  0);
    const std::string refusal = graph.find();
    EXPECT_NE(refusal.find("'middle' (id 102)"), std::string::npos) << refusal;
    graph.nodes[middle].selection = selected;
    EXPECT_EQ(graph.find(), "");
}

TEST(Group_boundary, node_no_group_holds_is_refused)
{
    Graph graph;
    graph.add_filter("a", selected, 0.0f);
    const std::size_t output = graph.add_filter("Output", selected, 1.0f);
    graph.nodes[output].refusal = "publishes";
    EXPECT_EQ(graph.find(), "'Output' (id 101): publishes");
    graph.nodes[output].selection = outside;
    EXPECT_EQ(graph.find(), "");
}

TEST(Group_boundary, interface_nodes_stay_outside)
{
    Graph graph;
    const std::size_t in  = graph.add("in",  selected, 0.0f, 0.0f, {}, {{"size", float_key}});
    const std::size_t box = graph.add("box", selected, 1.0f, 0.0f, {{"width", float_key}}, {{"out", geometry_key}});
    const std::size_t out = graph.add("out", selected, 2.0f, 0.0f, {{"body", geometry_key}}, {});
    graph.nodes[in ].kind = Group_boundary_node_kind::interface_node;
    graph.nodes[out].kind = Group_boundary_node_kind::interface_node;
    graph.link(in,  0, box, 0);
    graph.link(box, 0, out, 0);
    EXPECT_EQ(graph.find(), "");
    EXPECT_EQ(graph.boundary.members,  (Indices{box}));
    EXPECT_EQ(graph.boundary.left_out, (Indices{in, out}));
    EXPECT_EQ(pin_names(graph.boundary.inputs), (Texts{"width"}));
    EXPECT_EQ(text(graph.boundary.outer_links), (Texts{"0.0>#0", "#0>2.0"}));
    graph.nodes[box].selection = outside;
    EXPECT_NE(graph.find(), "");
}

TEST(Group_boundary, nothing_selected_is_refused)
{
    Graph graph;
    graph.add_filter("a", outside, 0.0f);
    EXPECT_EQ(graph.find(), "no node is selected");
}

TEST(Group_boundary, too_many_pins_are_refused)
{
    Graph graph;
    const std::size_t join = graph.add_filter("join", selected, 9.0f);
    for (std::size_t i = 0; i < max_pins; ++i) {
        graph.link(graph.add_filter("source", outside, 0.0f), 0, join, 0);
    }
    EXPECT_EQ(graph.find(), "");
    graph.link(graph.add_filter("source", outside, 0.0f), 0, join, 0);
    EXPECT_NE(graph.find().find("17 inputs"), std::string::npos);
}

} // anonymous namespace
} // namespace editor

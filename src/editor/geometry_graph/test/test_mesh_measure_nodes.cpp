#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace editor;
using json = nlohmann::json;

class Measure_graph
{
public:
    ~Measure_graph() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            graph.unregister_node(node.get());
        }
    }

    auto add(const std::string& type, const json& parameters = json::object()) -> Geometry_graph_node&
    {
        const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(test::get_empty_context(), type);
        node->read_parameters(parameters);
        m_nodes.push_back(node);
        graph.register_node(node.get());
        return *node;
    }
    // A unit mesh_box moved along x.
    auto add_box(const float x) -> Geometry_graph_node&
    {
        Geometry_graph_node& box  = add("mesh_box");
        Geometry_graph_node& move = add("transform", {{"translation", {x, 0.0f, 0.0f}}});
        link(box, move, 0);
        return move;
    }
    void link(Geometry_graph_node& source, Geometry_graph_node& sink, const std::size_t slot, const std::size_t source_slot = 0)
    {
        ASSERT_NE(graph.connect(&source.get_output_pins().at(source_slot), &sink.get_input_pins().at(slot)), nullptr);
    }

    Geometry_graph graph;

private:
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
};

[[nodiscard]] auto get_float(const Geometry_graph_node& node, const std::size_t slot) -> float
{
    return node.get_output(slot).get_float(-1.0f);
}

[[nodiscard]] auto get_flag(const Geometry_graph_node& node, const std::size_t slot) -> bool
{
    EXPECT_TRUE(node.get_output(slot).has_value());
    return node.get_output(slot).get_bool();
}

[[nodiscard]] auto has_warning(const Geometry_graph_node& node, const std::string& text) -> bool
{
    const std::vector<std::string> warnings = node.get_warnings();
    return std::ranges::find(warnings, text) != warnings.end();
}

} // anonymous namespace

TEST(Mesh_measure_nodes, a_box_is_measured)
{
    Measure_graph        test;
    Geometry_graph_node& box     = test.add("mesh_box", {{"size", {1.0f, 2.0f, 3.0f}}});
    Geometry_graph_node& measure = test.add("mesh_measure");
    Geometry_graph_node& doubled = test.add("math", {{"operation", 2}, {"b", 2.0f}}); // multiply
    test.link(box, measure, 0);
    test.link(measure, doubled, 0, 0);
    test.graph.evaluate();
    EXPECT_NEAR(get_float(measure, 0), 6.0f,  1.0e-5f);
    EXPECT_NEAR(get_float(measure, 1), 22.0f, 1.0e-5f);
    EXPECT_NEAR(get_float(measure, 2), 1.0f,  1.0e-6f);
    EXPECT_NEAR(get_float(measure, 3), 2.0f,  1.0e-6f);
    EXPECT_NEAR(get_float(measure, 4), 3.0f,  1.0e-6f);
    EXPECT_TRUE(get_flag(measure, 5));
    EXPECT_NEAR(get_float(doubled, 0), 12.0f, 1.0e-5f);
    EXPECT_TRUE(measure.get_warnings().empty());
}

TEST(Mesh_measure_nodes, an_open_mesh_has_no_volume)
{
    Measure_graph        test;
    Geometry_graph_node& disc    = test.add("mesh_disc");
    Geometry_graph_node& measure = test.add("mesh_measure");
    test.link(disc, measure, 0);
    test.graph.evaluate();
    EXPECT_EQ(get_float(measure, 0), 0.0f);
    EXPECT_GT(get_float(measure, 1), 0.0f);
    EXPECT_FALSE(get_flag(measure, 5));
    EXPECT_TRUE(has_warning(measure, "the mesh is not closed: it has no volume"));
}

TEST(Mesh_measure_nodes, no_input_measures_zero)
{
    Measure_graph        test;
    Geometry_graph_node& measure = test.add("mesh_measure");
    test.graph.evaluate();
    for (std::size_t slot = 0; slot < 5; ++slot) {
        EXPECT_EQ(get_float(measure, slot), 0.0f) << slot;
    }
    EXPECT_FALSE(get_flag(measure, 5));
    EXPECT_TRUE(measure.get_warnings().empty());
}

TEST(Mesh_measure_nodes, the_clearance_of_two_boxes)
{
    Measure_graph        test;
    Geometry_graph_node& a         = test.add_box(0.0f);
    Geometry_graph_node& b         = test.add_box(1.5f);
    Geometry_graph_node& clearance = test.add("mesh_clearance");
    Geometry_graph_node& doubled   = test.add("math", {{"operation", 2}, {"b", 2.0f}});
    test.link(a, clearance, 0);
    test.link(b, clearance, 1);
    test.link(clearance, doubled, 0, 0);
    test.graph.evaluate();
    EXPECT_NEAR(get_float(clearance, 0), 0.5f, 1.0e-6f);
    EXPECT_FALSE(get_flag(clearance, 1));
    EXPECT_NEAR(get_float(doubled, 0), 1.0f, 1.0e-6f);

    b.read_parameters({{"translation", {0.5f, 0.0f, 0.0f}}});
    test.graph.evaluate();
    EXPECT_EQ(get_float(clearance, 0), 0.0f);
    EXPECT_TRUE(get_flag(clearance, 1));
    EXPECT_TRUE(clearance.get_warnings().empty());
}

TEST(Mesh_measure_nodes, a_missing_input_is_warned_of)
{
    Measure_graph        test;
    Geometry_graph_node& clearance = test.add("mesh_clearance");
    test.graph.evaluate();
    EXPECT_EQ(get_float(clearance, 0), 0.0f);
    EXPECT_FALSE(get_flag(clearance, 1));
    EXPECT_TRUE(has_warning(clearance, "input a has no mesh"));
    EXPECT_TRUE(has_warning(clearance, "input b has no mesh"));

    Geometry_graph_node& box = test.add("mesh_box");
    test.link(box, clearance, 0);
    test.graph.evaluate();
    EXPECT_FALSE(has_warning(clearance, "input a has no mesh"));
    EXPECT_TRUE(has_warning(clearance, "input b has no mesh"));
}

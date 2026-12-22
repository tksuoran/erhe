#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/math_node.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/link.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>

namespace {

using editor::Geometry_graph;
using editor::Geometry_graph_node;
using editor::Math_node;

// A graph of factory made nodes.
class Test_graph
{
public:
    ~Test_graph() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            graph.unregister_node(node.get());
        }
    }

    auto add(const std::string& type, const nlohmann::json& parameters = nlohmann::json::object()) -> Geometry_graph_node&
    {
        const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), type);
        node->read_parameters(parameters);
        m_nodes.push_back(node);
        graph.register_node(node.get());
        return *node;
    }

    void connect(Geometry_graph_node& source, Geometry_graph_node& sink, const std::size_t slot)
    {
        ASSERT_NE(graph.connect(&source.get_output_pins().at(0), &sink.get_input_pins().at(slot)), nullptr);
    }

    Geometry_graph graph;

private:
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
};

} // anonymous namespace

TEST(Geometry_graph_nodes, value_nodes_output_their_value)
{
    Test_graph           test;
    Geometry_graph_node& number = test.add("float",   {{"value", 2.5f}});
    Geometry_graph_node& count  = test.add("integer", {{"value", 7}});
    Geometry_graph_node& vector = test.add("vector",  {{"value", {1.0f, 2.0f, 3.0f}}});
    test.graph.evaluate();
    EXPECT_EQ(number.get_output(0).get_float(), 2.5f);
    EXPECT_EQ(count .get_output(0).get_int(),   7);
    EXPECT_EQ(vector.get_output(0).get_vec3(),  (glm::vec3{1.0f, 2.0f, 3.0f}));
}

TEST(Geometry_graph_nodes, math_operations)
{
    class Case
    {
    public:
        Math_node::Math_operation operation;
        float                     expected;
    };
    constexpr float a = 9.0f;
    constexpr float b = 2.0f;
    const Case cases[] = {
        {Math_node::Math_operation::add,         11.0f},
        {Math_node::Math_operation::subtract,     7.0f},
        {Math_node::Math_operation::multiply,    18.0f},
        {Math_node::Math_operation::divide,       4.5f},
        {Math_node::Math_operation::power,       81.0f},
        {Math_node::Math_operation::minimum,      2.0f},
        {Math_node::Math_operation::maximum,      9.0f},
        {Math_node::Math_operation::absolute,     9.0f},
        {Math_node::Math_operation::square_root,  3.0f},
        {Math_node::Math_operation::sine,         std::sin(a)},
        {Math_node::Math_operation::cosine,       std::cos(a)},
    };
    for (const Case& entry : cases) {
        Test_graph           test;
        Geometry_graph_node& a_node = test.add("float", {{"value", a}});
        Geometry_graph_node& math   = test.add("math",  {{"operation", static_cast<int>(entry.operation)}, {"b", b}}); // b is not linked
        test.connect(a_node, math, 0);
        test.graph.evaluate();
        EXPECT_FLOAT_EQ(math.get_output(0).get_float(), entry.expected) << "operation " << static_cast<int>(entry.operation);
    }
}

TEST(Geometry_graph_nodes, box_takes_its_size_from_links_and_parameters)
{
    Test_graph           test;
    Geometry_graph_node& width = test.add("float",    {{"value", 4.0f}});
    Geometry_graph_node& box   = test.add("mesh_box", {{"size", {1.0f, 2.0f, 3.0f}}, {"subdivisions", {0, 0, 0}}});
    test.connect(width, box, 0);
    test.graph.evaluate();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = box.get_output(0).get_geometry();
    ASSERT_TRUE(geometry);
    const editor::test::Mesh_content content = editor::test::get_mesh_content(*geometry);
    EXPECT_EQ(content.facet_sizes.size(), 6u);
    glm::vec3 min_corner{1000.0f};
    glm::vec3 max_corner{-1000.0f};
    for (std::size_t i = 0; i < content.positions.size(); i += 3) {
        const glm::vec3 position{content.positions[i], content.positions[i + 1], content.positions[i + 2]};
        min_corner = glm::min(min_corner, position);
        max_corner = glm::max(max_corner, position);
    }
    EXPECT_EQ(max_corner - min_corner, (glm::vec3{4.0f, 2.0f, 3.0f}));
    EXPECT_TRUE(geometry->has_edge_connectivity());
}

TEST(Geometry_graph_nodes, join_merges_every_link)
{
    Test_graph           test;
    Geometry_graph_node& box    = test.add("mesh_box");
    Geometry_graph_node& sphere = test.add("mesh_sphere");
    Geometry_graph_node& cone   = test.add("mesh_cone");
    Geometry_graph_node& join   = test.add("join");
    test.connect(box,    join, 0);
    test.connect(sphere, join, 0);
    test.connect(cone,   join, 0);
    test.graph.evaluate();
    GEO::index_t vertex_count = 0;
    GEO::index_t facet_count  = 0;
    for (const Geometry_graph_node* const node : {&box, &sphere, &cone}) {
        vertex_count += node->get_output(0).get_geometry()->get_mesh().vertices.nb();
        facet_count  += node->get_output(0).get_geometry()->get_mesh().facets.nb();
    }
    const std::shared_ptr<erhe::geometry::Geometry> joined = join.get_output(0).get_geometry();
    ASSERT_TRUE(joined);
    EXPECT_EQ(joined->get_mesh().vertices.nb(), vertex_count);
    EXPECT_EQ(joined->get_mesh().facets.nb(),   facet_count);
    EXPECT_TRUE(joined->has_edge_connectivity());
}

// A payload is shared: a join that got one geometry over several links hands on the upstream one and must not process it.
TEST(Geometry_graph_nodes, join_does_not_write_an_upstream_geometry)
{
    Test_graph           test;
    Geometry_graph_node& box   = test.add("mesh_box");
    Geometry_graph_node& empty = test.add("passthrough"); // nothing linked: an empty payload
    Geometry_graph_node& join  = test.add("join");
    test.connect(box,   join, 0);
    test.connect(empty, join, 0);
    test.graph.evaluate();
    const std::shared_ptr<erhe::geometry::Geometry> geometry = box.get_output(0).get_geometry();
    ASSERT_EQ(join.get_output(0).get_geometry(), geometry);

    // build_edges() clears the edges, which resets this attribute.
    GEO::Attribute<int> mark{geometry->get_mesh().edges.attributes(), "test_mark"};
    mark.fill(7);
    join.mark_dirty();
    test.graph.evaluate();
    ASSERT_EQ(join.get_output(0).get_geometry(), geometry);
    EXPECT_EQ(mark[0], 7);
}

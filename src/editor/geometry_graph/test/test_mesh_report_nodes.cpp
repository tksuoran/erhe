#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/mesh_reports.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace {

using namespace editor;
using json = nlohmann::json;

// A part into a shape_output that requires a closed mesh.
class Shape_graph
{
public:
    Shape_graph()
        : output{add("shape_output", {{"material_slots", {"a"}}, {"require_closed", true}})}
    {
    }
    ~Shape_graph() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            m_graph.unregister_node(node.get());
        }
    }

    auto add(const std::string& type, const json& parameters = json::object()) -> Geometry_graph_node&
    {
        const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(test::get_empty_context(), type);
        EXPECT_EQ(node->refuse_parameters(parameters), "") << type;
        node->read_parameters(parameters);
        m_nodes.push_back(node);
        m_graph.register_node(node.get());
        return *node;
    }
    void link(Geometry_graph_node& source, Geometry_graph_node& sink, const std::size_t slot)
    {
        ASSERT_NE(m_graph.connect(&source.get_output_pins().at(0), &sink.get_input_pins().at(slot)), nullptr);
    }
    // The first facet_count faces of a unit box, as one part.
    void add_box_faces(const std::size_t facet_count)
    {
        json rows = {"1; 3; 7; 5", "2; 6; 7; 3", "4; 5; 7; 6", "0; 4; 6; 2", "0; 1; 5; 4", "0; 2; 3; 1"};
        rows.erase(rows.begin() + static_cast<std::ptrdiff_t>(facet_count), rows.end());
        Geometry_graph_node& points = add("formula_points", {{"around", 8}, {"rows", {"j % 2; floor(j / 2) % 2; floor(j / 4)"}}});
        Geometry_graph_node& faces  = add("faces", {{"rows", rows}});
        link(points, faces, 1);
        link(faces, output, Shape_output_node::c_mesh_slot);
    }
    auto run() -> Shape_output_node&
    {
        m_graph.evaluate();
        return static_cast<Shape_output_node&>(output);
    }

private:
    Geometry_graph                                    m_graph;
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;

public:
    Geometry_graph_node& output;
};

[[nodiscard]] auto has_warning(const Geometry_graph_node& node, const std::string& text) -> bool
{
    const std::vector<std::string> warnings = node.get_warnings();
    return std::ranges::find(warnings, text) != warnings.end();
}

} // anonymous namespace

TEST(Mesh_report_nodes, shape_output_takes_a_closed_part)
{
    Shape_graph          graph;
    Geometry_graph_node& box = graph.add("box");
    graph.link(box, graph.output, Shape_output_node::c_mesh_slot);
    Shape_output_node& output = graph.run();
    EXPECT_EQ(output.get_products().error, "");
    EXPECT_TRUE(output.get_mesh_output().get_geometry());
}

TEST(Mesh_report_nodes, shape_output_refuses_an_open_part)
{
    const std::string problem = "not closed: 4 boundary edges, 0 non-manifold edges";
    Shape_graph       graph;
    graph.add_box_faces(5);
    Shape_output_node& output = graph.run();
    EXPECT_EQ(output.get_products().error, problem);
    EXPECT_TRUE(has_warning(output, problem));
    EXPECT_FALSE(output.get_mesh_output().has_value());

    output.read_parameters({{"require_closed", false}});
    graph.run();
    EXPECT_EQ(output.get_products().error, "");
    EXPECT_TRUE(output.get_mesh_output().get_geometry());

    output.read_parameters({{"require_closed", true}});
    graph.run();
    EXPECT_EQ(output.get_products().error, problem);
}

TEST(Mesh_report_nodes, shape_output_takes_closed_faces)
{
    Shape_graph graph;
    graph.add_box_faces(6);
    Shape_output_node& output = graph.run();
    EXPECT_EQ(output.get_products().error, "");
}

TEST(Mesh_report_nodes, shape_output_writes_require_closed)
{
    Shape_graph graph;
    json        parameters = json::object();
    graph.output.write_parameters(parameters);
    EXPECT_EQ(parameters.value("require_closed", false), true);
    EXPECT_NE(graph.output.refuse_parameters({{"require_closed", 1}}), "");
}

TEST(Mesh_report_nodes, a_report_is_made_once_per_geometry)
{
    Mesh_reports reports;
    const std::shared_ptr<erhe::geometry::Geometry> geometry = std::make_shared<erhe::geometry::Geometry>("box");
    erhe::geometry::shapes::make_box(geometry->get_mesh(), 1.0f, 1.0f, 1.0f);
    const std::shared_ptr<const erhe::geometry::Mesh_report> report = reports.get(geometry);
    EXPECT_EQ(reports.get(geometry), report);
    EXPECT_EQ(make_require_closed_problem(*report), "");
    reports.remove_expired();
    EXPECT_EQ(reports.get(geometry), report);
    const erhe::geometry::Mesh_report empty;
    EXPECT_EQ(make_require_closed_problem(empty), "not closed: the mesh has no faces");
}

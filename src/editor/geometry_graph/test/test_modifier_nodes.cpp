#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/selection_consumer_node.hpp"
#include "geometry_graph/selection_input.hpp"

#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/selection_rule.hpp"
#include "erhe_graph/pin.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <tuple>
#include <utility>
#include <vector>

// doc/editor/geometry_nodes.md "Modifiers"
namespace {

using editor::Geometry_graph_node;
using erhe::geometry::Geometry;
using erhe::geometry::Selection_edge;
using json  = nlohmann::json;
using Texts = std::vector<std::string>;
using Links = std::vector<std::pair<const char*, Geometry_graph_node*>>;

class Selection_graph
{
public:
    ~Selection_graph() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            graph.unregister_node(node.get());
        }
    }

    auto add(const std::string& type, const json& parameters = json::object(), const Links& links = {}) -> Geometry_graph_node&
    {
        const std::shared_ptr<Geometry_graph_node> node = editor::make_geometry_graph_node(editor::test::get_empty_context(), type);
        EXPECT_EQ(node->refuse_parameters(parameters), "") << type;
        node->read_parameters(parameters);
        m_nodes.push_back(node);
        graph.register_node(node.get());
        for (const auto& [pin_name, source] : links) {
            const auto pin = std::ranges::find_if(node->get_input_pins(), [name = std::string_view{pin_name}](const erhe::graph::Pin& input) { return input.get_name() == name; });
            EXPECT_NE(pin, node->get_input_pins().end()) << type << " " << pin_name;
            EXPECT_NE(graph.connect(&source->get_output_pins().at(0), &*pin), nullptr) << type << " " << pin_name;
        }
        return *node;
    }
    auto get_rule(Geometry_graph_node& node) -> std::string
    {
        graph.evaluate();
        const erhe::geometry::Selection_rule_ptr rule = node.get_output(0).get_selection();
        return rule ? erhe::geometry::describe_selection_rule(*rule, 200) : std::string{};
    }
    auto get_warnings(Geometry_graph_node& node) -> Texts
    {
        graph.evaluate();
        return node.get_warnings();
    }
    auto get_mesh(Geometry_graph_node& node) -> std::shared_ptr<Geometry>
    {
        graph.evaluate();
        EXPECT_TRUE(node.get_output(0).get_geometry()) << node.get_name();
        return node.get_output(0).get_geometry();
    }
    auto take(Geometry_graph_node& selection, const Geometry& mesh, const erhe::geometry::Selection_form form) -> editor::Taken_elements
    {
        graph.evaluate();
        Texts                        warnings;
        const editor::Taken_elements taken = editor::take_selected_elements(selection.get_output(0), mesh, form, warnings);
        EXPECT_EQ(warnings, Texts{});
        return taken;
    }
    auto get_edges(Geometry_graph_node& selection, const Geometry& mesh) -> std::vector<Selection_edge>
    {
        return take(selection, mesh, erhe::geometry::Selection_form::edges).edges;
    }
    auto get_facets(Geometry_graph_node& selection, const Geometry& mesh) -> std::vector<GEO::index_t>
    {
        return take(selection, mesh, erhe::geometry::Selection_form::facets).facets;
    }
    // A plate 2 x 1 x 0.5 that stands on y = 0, with a round hole.
    auto add_plate() -> Geometry_graph_node&
    {
        Geometry_graph_node& outline = add("region_rectangle", {{"size_x", 2.0f}});
        Geometry_graph_node& bore    = add("region_circle",    {{"radius", 0.25f}, {"chord_error", 0.01f}});
        Geometry_graph_node& plate   = add("region_boolean",   {{"operation", "difference"}}, {{"a", &outline}, {"b", &bore}});
        Geometry_graph_node& solid   = add("extrude_region",   {{"axis", "y"}, {"front", 0.5f}, {"back", 0.0f}}, {{"region", &plate}});
        return add("part_to_geometry", json::object(), {{"part", &solid}});
    }

    editor::Geometry_graph graph;

private:
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
};

[[nodiscard]] auto count_facets(const Geometry& geometry, const char* const name) -> std::size_t
{
    const uint64_t mask = geometry.get_facet_tag_names().get_mask(name);
    return static_cast<std::size_t>(std::ranges::count_if(geometry.get_facet_tags(), [mask](const uint64_t tags) { return (tags & mask) != 0; }));
}

[[nodiscard]] auto get_report(const Geometry& geometry) -> erhe::geometry::Mesh_report
{
    erhe::geometry::Mesh_report_scratch scratch;
    erhe::geometry::Mesh_report         report;
    erhe::geometry::compute_mesh_report(geometry, scratch, report);
    return report;
}

[[nodiscard]] auto count_with_without(const Geometry& geometry, const char* const with, const char* const without) -> std::size_t
{
    const uint64_t with_mask    = geometry.get_facet_tag_names().get_mask(with);
    const uint64_t without_mask = geometry.get_facet_tag_names().get_mask(without);
    return static_cast<std::size_t>(std::ranges::count_if(geometry.get_facet_tags(), [=](const uint64_t tags) { return ((tags & with_mask) != 0) && ((tags & without_mask) == 0); }));
}

} // anonymous namespace

TEST(Modifier_nodes, shell_of_a_closed_and_of_an_open_box)
{
    Selection_graph      test;
    Geometry_graph_node& box    = test.add("mesh_box", {{"size", {2.0f, 2.0f, 2.0f}}, {"subdivisions", {0, 0, 0}}});
    Geometry_graph_node& hollow = test.add("shell", {{"thickness", 0.1f}}, {{"geometry", &box}});
    EXPECT_EQ(test.get_warnings(hollow), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(hollow)).closed);
    EXPECT_EQ(get_report(*test.get_mesh(hollow)).components.size(), 2u);
    EXPECT_NEAR(get_report(*test.get_mesh(hollow)).volume.value_or(0.0), 8.0 - (1.8 * 1.8 * 1.8), 1.0e-4);

    // The open crate: the top away, a thickness, and the outer sides by their tags.
    Geometry_graph_node& outline = test.add("region_rectangle", {{"size_x", 2.0f}, {"size_y", 2.0f}});
    Geometry_graph_node& solid   = test.add("extrude_region", {{"axis", "y"}, {"front", 2.0f}, {"back", 0.0f}}, {{"region", &outline}});
    Geometry_graph_node& block   = test.add("part_to_geometry", json::object(), {{"part", &solid}});
    Geometry_graph_node& top     = test.add("select_tag");
    Geometry_graph_node& crate   = test.add("shell", {{"thickness", 0.1f}}, {{"geometry", &block}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(crate), Texts{});
    const std::shared_ptr<Geometry> mesh = test.get_mesh(crate);
    EXPECT_TRUE(get_report(*mesh).closed);
    EXPECT_EQ(get_report(*mesh).components.size(), 1u);
    EXPECT_NEAR(get_report(*mesh).volume.value_or(0.0), 8.0 - (1.8 * 1.9 * 1.8), 1.0e-4);
    EXPECT_EQ(count_facets(*mesh, "rim"), 4u);
    EXPECT_EQ(count_with_without(*mesh, "side", "inner"), 4u);
    EXPECT_EQ(count_with_without(*mesh, "side", "rim"), 8u);

    Geometry_graph_node& sides  = test.add("select_tag", {{"tag", "side"}});
    Geometry_graph_node& inner  = test.add("select_tag", {{"tag", "inner"}});
    Geometry_graph_node& outer  = test.add("select_combine", {{"operation", "without"}}, {{"a", &sides}, {"b", &inner}});
    Geometry_graph_node& panels = test.add("inset_faces", {{"mode", "individual"}, {"thickness", 0.2f}, {"depth", -0.05f}}, {{"geometry", &crate}, {"selection", &outer}});
    EXPECT_EQ(test.get_warnings(panels), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(panels)).closed);
    EXPECT_EQ(count_facets(*test.get_mesh(panels), "rim"), 4u + 16u);
    EXPECT_LT(get_report(*test.get_mesh(panels)).volume.value_or(8.0), get_report(*mesh).volume.value_or(0.0));
}

TEST(Modifier_nodes, shell_tells_what_is_wrong)
{
    Selection_graph      test;
    Geometry_graph_node& box   = test.add("mesh_box", {{"size", {2.0f, 2.0f, 2.0f}}, {"subdivisions", {0, 0, 0}}});
    Geometry_graph_node& thick = test.add("shell", {{"thickness", 1.5f}}, {{"geometry", &box}});
    EXPECT_EQ(test.get_warnings(thick), Texts{"The thickness is more than the mesh has in places: 12 edges of a moved surface point backwards and the surfaces cross"});
    // A selection that takes nothing still gives the thickness, and says why nothing is open.
    Geometry_graph_node& none = test.add("shell", json::object(), {{"geometry", &box}, {"selection", &test.add("select_tag", {{"tag", "lid"}})}});
    EXPECT_EQ(test.get_warnings(none), (Texts{"No face has the tag 'lid'", "The selection takes no face of the mesh"}));
    EXPECT_EQ(get_report(*test.get_mesh(none)).components.size(), 2u);
    Geometry_graph_node& negative = test.add("shell", json::object(), {{"geometry", &box}, {"thickness", &test.add("float", {{"value", -1.0f}})}});
    EXPECT_EQ(test.get_warnings(negative), Texts{"The thickness is -1; it takes more than 0"});
    EXPECT_FALSE(negative.get_output(0).has_value());
}

TEST(Modifier_nodes, mirror_closes_a_cut_box)
{
    Selection_graph      test;
    Geometry_graph_node& box    = test.add("mesh_box", {{"size", {2.0f, 2.0f, 2.0f}}, {"subdivisions", {0, 0, 0}}});
    Geometry_graph_node& moved  = test.add("transform", {{"translation", {1.0f, 0.0f, 0.0f}}}, {{"in", &box}});
    Geometry_graph_node& open   = test.add("delete_faces", json::object(), {{"geometry", &moved}, {"selection", &test.add("select_normal", {{"direction", {-1.0f, 0.0f, 0.0f}}})}});
    ASSERT_EQ(get_report(*test.get_mesh(open)).boundary_edge_count, 4u);
    Geometry_graph_node& mirrored = test.add("mirror", json::object(), {{"geometry", &open}});
    EXPECT_EQ(test.get_warnings(mirrored), Texts{});
    const std::shared_ptr<Geometry> mesh = test.get_mesh(mirrored);
    EXPECT_TRUE(get_report(*mesh).closed);
    EXPECT_NEAR(get_report(*mesh).volume.value_or(0.0), 16.0, 1.0e-4);
    EXPECT_EQ(count_facets(*mesh, "mirrored"), 5u);
    EXPECT_EQ(count_facets(*mesh, "top"), 2u);

    Geometry_graph_node& across = test.add("mirror", json::object(), {{"geometry", &box}});
    EXPECT_EQ(test.get_warnings(across), Texts{"The mesh is on both sides of the plane, so it and its mirror image overlap; cut it at the plane first"});
    Geometry_graph_node& zero = test.add("mirror", json::object(), {{"geometry", &box}, {"normal", &test.add("vector", {{"value", {0.0f, 0.0f, 0.0f}}})}});
    EXPECT_EQ(test.get_warnings(zero), Texts{"The normal is 0, 0, 0 or not finite, which is no direction"});
    EXPECT_FALSE(zero.get_output(0).has_value());
}

TEST(Modifier_nodes, deformations_give_the_input_back_at_zero_and_keep_a_box_closed)
{
    Selection_graph      test;
    Geometry_graph_node& box = test.add("mesh_box", {{"size", {1.0f, 4.0f, 1.0f}}, {"subdivisions", {0, 0, 0}}});
    for (const auto& [type, none] : {std::pair{"bend", json{{"angle", 0.0f}}}, std::pair{"twist", json{{"angle", 0.0f}}}, std::pair{"taper", json{{"scale_a", 1.0f}, {"scale_b", 1.0f}}}}) {
        Geometry_graph_node& same = test.add(type, none, {{"geometry", &box}});
        EXPECT_EQ(test.get_mesh(same), test.get_mesh(box)) << type;
        Geometry_graph_node& moved = test.add(type, json::object(), {{"geometry", &box}});
        EXPECT_EQ(test.get_warnings(moved), Texts{}) << type;
        EXPECT_NE(test.get_mesh(moved), test.get_mesh(box)) << type;
        EXPECT_TRUE(get_report(*test.get_mesh(moved)).closed) << type;
        EXPECT_EQ(count_facets(*test.get_mesh(moved), "top"), 1u) << type;
        EXPECT_EQ(count_facets(*test.get_mesh(moved), "right"), 9u) << type;
    }
    Geometry_graph_node& folded = test.add("bend", {{"angle", 720.0f}}, {{"geometry", &box}});
    ASSERT_EQ(test.get_warnings(folded).size(), 1u);
    EXPECT_NE(test.get_warnings(folded).front().find("crosses itself"), std::string::npos);
}

TEST(Modifier_nodes, a_cut_deformation_keeps_the_material_slots)
{
    Selection_graph      test;
    Geometry_graph_node& box     = test.add("mesh_box", {{"size", {1.0f, 4.0f, 1.0f}}, {"subdivisions", {0, 0, 0}}});
    Geometry_graph_node& painted = test.add("set_material", {{"slot", 3}}, {{"geometry", &box}, {"selection", &test.add("select_tag", {{"tag", "right"}})}});
    Geometry_graph_node& twisted = test.add("twist", {{"cuts", 3}}, {{"geometry", &painted}});
    const std::shared_ptr<Geometry> mesh = test.get_mesh(twisted);
    const GEO::Attribute<GEO::index_t> slots{mesh->get_mesh().facets.attributes(), "kit_slot"};
    std::size_t painted_count = 0;
    for (const GEO::index_t facet : mesh->get_mesh().facets) {
        painted_count += (slots[facet] == 3) ? 1 : 0;
    }
    EXPECT_EQ(painted_count, 4u);
}

TEST(Modifier_nodes, decimate_keeps_a_box_closed_and_its_tags)
{
    Selection_graph      test;
    Geometry_graph_node& box  = test.add("mesh_box", {{"size", {2.0f, 2.0f, 2.0f}}, {"subdivisions", {4, 4, 4}}});
    Geometry_graph_node& few  = test.add("decimate", {{"target", "error"}, {"error", 0.001f}}, {{"geometry", &box}});
    EXPECT_EQ(test.get_warnings(few), Texts{});
    const std::shared_ptr<Geometry> mesh = test.get_mesh(few);
    EXPECT_TRUE(get_report(*mesh).closed);
    EXPECT_NEAR(get_report(*mesh).volume.value_or(0.0), 8.0, 1.0e-4);
    EXPECT_LT(mesh->get_mesh().facets.nb(), 6u * 25u);
    EXPECT_GT(count_facets(*mesh, "top"), 0u);
    Geometry_graph_node& all = test.add("decimate", {{"ratio", 1.0f}}, {{"geometry", &box}});
    EXPECT_EQ(test.get_mesh(all), test.get_mesh(box));
    Geometry_graph_node& wrong = test.add("decimate", json::object(), {{"geometry", &box}, {"ratio", &test.add("float", {{"value", 2.0f}})}});
    EXPECT_EQ(test.get_warnings(wrong), Texts{"The ratio is 2; it takes more than 0 and at most 1"});
}

TEST(Modifier_nodes, decimate_smooths_where_the_input_is_smooth)
{
    Selection_graph      test;
    Geometry_graph_node& ball = test.add("mesh_sphere", {{"radius", 0.45f}});
    Geometry_graph_node& half = test.add("decimate", {{"ratio", 0.5f}}, {{"geometry", &ball}});
    const std::shared_ptr<Geometry> round = test.get_mesh(half);
    EXPECT_EQ(half.get_output(0).normal_style, erhe::primitive::Normal_style::corner_normals);
    EXPECT_EQ(test.get_warnings(half), Texts{});
    for (const GEO::index_t corner : round->get_mesh().facet_corners) {
        const GEO::vec3f p = erhe::geometry::get_pointf(round->get_mesh().vertices, round->get_mesh().facet_corners.vertex(corner));
        const GEO::vec3f n = round->get_attributes().corner_normal.try_get(corner).value_or(GEO::vec3f{0.0f, 0.0f, 0.0f});
        EXPECT_GT(GEO::dot(n, GEO::normalize(p)), 0.999f);
    }
    Geometry_graph_node& least = test.add("decimate", {{"ratio", 0.01f}}, {{"geometry", &ball}});
    EXPECT_TRUE(get_report(*test.get_mesh(least)).closed);
    const Texts warnings = test.get_warnings(least);
    ASSERT_EQ(warnings.size(), 1u);
    EXPECT_EQ(warnings.front().rfind("The ratio asks for 10 triangles; the mesh keeps ", 0), 0u) << warnings.front();

    // A box with rounded upright edges: flat caps, round corners.
    Geometry_graph_node& outline = test.add("region_rectangle", {{"size_x", 0.9f}, {"size_y", 0.6f}, {"corner_radius", 0.15f}, {"chord_error", 0.001f}});
    Geometry_graph_node& solid   = test.add("extrude_region", {{"axis", "y"}, {"front", 0.45f}, {"back", 0.0f}}, {{"region", &outline}});
    Geometry_graph_node& block   = test.add("part_to_geometry", {{"hard_edge_angle", 50.0f}}, {{"part", &solid}});
    Geometry_graph_node& few     = test.add("decimate", {{"ratio", 0.5f}}, {{"geometry", &block}});
    const std::shared_ptr<Geometry> mesh = test.get_mesh(few);
    EXPECT_TRUE(get_report(*mesh).closed);
    std::size_t cap_corners   = 0;
    std::size_t round_corners = 0;
    for (const GEO::index_t facet : mesh->get_mesh().facets) {
        const GEO::vec3f face = GEO::normalize(erhe::geometry::mesh_facet_normalf(mesh->get_mesh(), facet));
        for (const GEO::index_t corner : mesh->get_mesh().facets.corners(facet)) {
            const GEO::vec3f n = mesh->get_attributes().corner_normal.try_get(corner).value_or(GEO::vec3f{0.0f, 0.0f, 0.0f});
            if (std::abs(face.y) > 0.99f) {
                EXPECT_NEAR(std::abs(n.y), 1.0f, 1.0e-4f);
                ++cap_corners;
            } else {
                EXPECT_NEAR(n.y, 0.0f, 1.0e-4f);
                round_corners += ((std::abs(n.x) > 0.1f) && (std::abs(n.z) > 0.1f)) ? 1 : 0;
                EXPECT_GT(GEO::dot(n, face), 0.7f);
            }
        }
    }
    EXPECT_GT(cap_corners, 0u);
    EXPECT_GT(round_corners, 0u);
}

TEST(Modifier_nodes, decimate_keeps_a_plate_with_a_hole_closed)
{
    Selection_graph      test;
    Geometry_graph_node& plate = test.add_plate();
    for (const float ratio : {0.5f, 0.2f, 0.1f, 0.05f, 0.01f}) {
        Geometry_graph_node& few = test.add("decimate", {{"ratio", ratio}}, {{"geometry", &plate}});
        const std::shared_ptr<Geometry> mesh = test.get_mesh(few);
        EXPECT_TRUE(get_report(*mesh).closed) << ratio;
        EXPECT_EQ(get_report(*mesh).genus.value_or(-1), 1) << ratio;
        EXPECT_GT(get_report(*mesh).volume.value_or(0.0), 0.0) << ratio;
    }
}

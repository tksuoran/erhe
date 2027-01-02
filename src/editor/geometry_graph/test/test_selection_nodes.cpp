#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/nodes/math_node.hpp"
#include "geometry_graph/nodes/selection_consumer_node.hpp"
#include "geometry_graph/nodes/selection_consumer_nodes.hpp"
#include "geometry_graph/preview_highlight.hpp"
#include "geometry_graph/selection_input.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"

#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/dissolve.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"
#include "erhe_geometry/selection_rule.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <fmt/ranges.h>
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

// doc/editor/geometry_nodes.md "Selections"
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

[[nodiscard]] auto is_closed(const Geometry& geometry) -> bool
{
    erhe::geometry::Mesh_report_scratch scratch;
    erhe::geometry::Mesh_report         report;
    erhe::geometry::compute_mesh_report(geometry, scratch, report);
    return report.closed;
}

[[nodiscard]] auto bevel(const Geometry& source, const std::vector<Selection_edge>& edges) -> std::shared_ptr<Geometry>
{
    const std::shared_ptr<Geometry>               result = std::make_shared<Geometry>("bevel");
    erhe::geometry::operation::Bevel_edges_result report;
    erhe::geometry::operation::bevel_edges(source, *result, {edges.begin(), edges.end()}, {.amount = 0.02f}, &report);
    EXPECT_EQ(report.beveled_edges, edges.size());
    EXPECT_EQ(report.edge_facets.size(), edges.size());
    EXPECT_TRUE(is_closed(*result));
    return result;
}

} // anonymous namespace

TEST(Selection_nodes, each_node_gives_its_rule)
{
    Selection_graph      test;
    Geometry_graph_node& tag    = test.add("select_tag");
    Geometry_graph_node& normal = test.add("select_normal",   {{"direction", {1.0f, 0.0f, 0.0f}}, {"tolerance", 5.0f}});
    Geometry_graph_node& slope  = test.add("select_slope",    {{"least", 20.0f}, {"most", 45.0f}});
    Geometry_graph_node& sharp  = test.add("select_sharp",    {{"bend", "convex"}});
    Geometry_graph_node& open   = test.add("select_boundary");
    EXPECT_EQ(test.get_rule(tag),    "tag top");
    EXPECT_EQ(test.get_rule(normal), "normal (1, 0, 0) within 5");
    EXPECT_EQ(test.get_rule(slope),  "slope 20 to 45 from (0, 1, 0)");
    EXPECT_EQ(test.get_rule(sharp),  "sharp 30 convex");
    EXPECT_EQ(test.get_rule(open),   "boundary");
    EXPECT_EQ(test.get_rule(test.add("select_between", json::object(), {{"a", &tag}, {"b", &slope}})), "between(tag top, slope 20 to 45 from (0, 1, 0))");
    EXPECT_EQ(test.get_rule(test.add("select_outline", json::object(), {{"a", &tag}})),                "outline(tag top)");
    EXPECT_EQ(test.get_rule(test.add("select_all")), "all");
    for (const auto& [operation, expected] : {std::pair{"and", "tag top and sharp 30 convex"}, std::pair{"or", "tag top or sharp 30 convex"}, std::pair{"without", "tag top without sharp 30 convex"}}) {
        EXPECT_EQ(test.get_rule(test.add("select_combine", {{"operation", operation}}, {{"a", &tag}, {"b", &sharp}})), expected);
    }
    Geometry_graph_node& other = test.add("select_combine", {{"operation", "not"}}, {{"a", &tag}});
    EXPECT_EQ(test.get_rule(other), "not tag top");
    EXPECT_EQ(test.get_warnings(other), Texts{});
    // Several links are united, in their order.
    EXPECT_EQ(test.get_rule(test.add("select_combine", {{"operation", "and"}}, {{"a", &tag}, {"a", &open}, {"b", &sharp}})), "(tag top or boundary) and sharp 30 convex");
    EXPECT_EQ(test.get_rule(test.add("switch_selection", {{"index", 1}}, {{"option 0", &tag}, {"option 1", &open}})), "boundary");
    // A number of a link.
    EXPECT_EQ(test.get_rule(test.add("select_sharp", json::object(), {{"angle", &test.add("float", {{"value", 12.5f}})}})), "sharp 12.5");
}

TEST(Selection_nodes, wrong_values_give_no_selection_and_a_reason)
{
    Selection_graph      test;
    Geometry_graph_node& box = test.add("mesh_box");
    const auto           expect_refused = [&test, &box](Geometry_graph_node& node, const std::string& reason) {
        EXPECT_EQ(test.get_rule(node), "") << reason;
        EXPECT_EQ(test.get_warnings(node), Texts{"No output: " + reason});
        EXPECT_EQ(node.get_evaluation_problem(), reason);
        // The node that reads it refuses it too, and does not take the whole mesh in its place.
        Geometry_graph_node& tag = test.add("tag_faces", json::object(), {{"geometry", &box}, {"selection", &node}});
        EXPECT_EQ(test.get_warnings(tag), Texts{"The input selection is linked to " + std::string{node.get_name()} + ", which gives no selection"});
        EXPECT_FALSE(tag.get_output(0).has_value());
        EXPECT_NE(tag.get_evaluation_problem(), "");
    };
    expect_refused(test.add("select_tag",    {{"tag", ""}}), "A tag has a name");
    expect_refused(test.add("select_normal", {{"direction", {0.0f, 0.0f, 0.0f}}}), "The direction is 0, 0, 0, which is no direction");
    expect_refused(test.add("select_normal", {{"tolerance", -1.0f}}), "The tolerance is -1 degrees; it takes 0 to 180");
    expect_refused(test.add("select_slope",  {{"least", 50.0f}, {"most", 40.0f}}), "The least angle 50 is more than the most 40");
    expect_refused(test.add("select_sharp",  {{"angle", 181.0f}}), "The angle is 181 degrees; it takes 0 to 180");
    // (-1) ^ 0.5, and an overflow.
    for (const auto& [a, b] : {std::pair{-1.0f, 0.5f}, std::pair{1.0e30f, 2.0f}}) {
        Geometry_graph_node& number = test.add("math", {{"operation", static_cast<int>(editor::Math_node::Math_operation::power)}, {"a", a}, {"b", b}});
        Geometry_graph_node& vector = test.add("vector", json::object(), {{"x", &number}});
        expect_refused(test.add("select_sharp",  json::object(), {{"angle",     &number}}), "The angle is not finite");
        expect_refused(test.add("select_normal", json::object(), {{"tolerance", &number}}), "The tolerance is not finite");
        expect_refused(test.add("select_slope",  json::object(), {{"most",      &number}}), "The most is not finite");
        expect_refused(test.add("select_normal", json::object(), {{"direction", &vector}}), "The direction is not finite");
        expect_refused(test.add("select_slope",  json::object(), {{"up",        &vector}}), "The up is not finite");
    }
    expect_refused(test.add("select_between"), "The input a has no link");
    expect_refused(test.add("select_outline"), "The input a has no link");
    expect_refused(test.add("select_combine"), "The input a has no link");
    Geometry_graph_node& tag = test.add("select_tag");
    expect_refused(test.add("select_between", json::object(), {{"a", &tag}}), "The input b has no link");
    for (const char* const operation : {"and", "or", "without"}) {
        expect_refused(test.add("select_combine", {{"operation", operation}}, {{"a", &tag}}), "The input b has no link");
    }
    EXPECT_EQ(test.get_warnings(test.add("select_combine", {{"operation", "not"}}, {{"a", &tag}, {"b", &tag}})), Texts{"The input b is not used: not takes a alone"});
}

TEST(Selection_nodes, tag_faces_tags_the_selected_faces)
{
    Selection_graph      test;
    Geometry_graph_node& box   = test.add("mesh_box");
    Geometry_graph_node& walls = test.add("select_slope");
    Geometry_graph_node& tag   = test.add("tag_faces", {{"tag", "wall"}}, {{"geometry", &box}, {"selection", &walls}});
    const std::shared_ptr<Geometry> tagged = test.get_mesh(tag);
    EXPECT_EQ(test.get_warnings(tag), Texts{});
    EXPECT_EQ(count_facets(*tagged, "wall") * 6, tagged->get_mesh().facets.nb() * 4);
    EXPECT_EQ(count_facets(*tagged, "wall"), count_facets(*tagged, "left") + count_facets(*tagged, "right") + count_facets(*tagged, "front") + count_facets(*tagged, "back"));
    EXPECT_EQ(test.get_mesh(box)->get_facet_tag_names().get_mask("wall"), 0u); // the source stays

    // A later selection reads the tag. One that takes nothing gives the mesh itself and tells why.
    Geometry_graph_node& second = test.add("tag_faces", {{"tag", "again"}}, {{"geometry", &tag}, {"selection", &test.add("select_tag", {{"tag", "wall"}})}});
    EXPECT_EQ(count_facets(*test.get_mesh(second), "again"), count_facets(*tagged, "wall"));
    Geometry_graph_node& none = test.add("tag_faces", {{"tag", "again"}}, {{"geometry", &tag}, {"selection", &test.add("select_tag", {{"tag", "lid"}})}});
    EXPECT_EQ(test.get_mesh(none), test.get_mesh(tag));
    EXPECT_EQ(test.get_warnings(none), (Texts{"No face has the tag 'lid'", "The selection takes no face of the mesh"}));
}

namespace {

// Stands for the nodes that derive from the base: gives a copy of the mesh and takes edges, which it needs to be told.
class Edge_consumer final : public editor::Selection_consumer_node
{
public:
    Edge_consumer()
        : Selection_consumer_node{"Edge Consumer", erhe::geometry::Selection_form::edges}
    {
    }
    void write_parameters(json&) const override {}
    void read_parameters (const json&) override {}

    std::string         refusal;
    mutable std::size_t made_count{0};

private:
    auto get_unlinked_selection() const -> editor::Unlinked_selection override { return editor::Unlinked_selection::refused; }
    auto make(const Geometry& source, const editor::Taken_elements& taken) const -> Made override
    {
        ++made_count;
        EXPECT_FALSE(taken.is_empty());
        EXPECT_TRUE(taken.facets.empty());
        const std::shared_ptr<Geometry> copy = std::make_shared<Geometry>("copy");
        GEO::mat4f                      identity;
        identity.load_identity();
        copy->copy_with_transform(source, identity);
        return Made{.geometry = copy, .refusal = refusal, .warnings = {"made"}};
    }
    void parameters_imgui() override {}
};

} // anonymous namespace

TEST(Selection_nodes, the_base_of_the_nodes_that_take_a_selection)
{
    Selection_graph      test;
    Geometry_graph_node& box   = test.add("mesh_box");
    Geometry_graph_node& sharp = test.add("select_sharp");
    Geometry_graph_node& none  = test.add("select_tag", {{"tag", "lid"}});
    Edge_consumer        node;
    test.graph.register_node(&node);
    const auto connect = [&test, &node](Geometry_graph_node& source, const std::size_t slot) { return test.graph.connect(&source.get_output_pins().at(0), &node.get_input_pins().at(slot)); };
    connect(box, 0);
    EXPECT_EQ(test.get_warnings(node), Texts{"The input selection has no link"});
    EXPECT_EQ(node.get_evaluation_problem(), "The input selection has no link");
    EXPECT_FALSE(node.get_output(0).has_value());

    connect(none, 1);
    node.mark_dirty();
    EXPECT_EQ(test.get_warnings(node), (Texts{"No face has the tag 'lid'", "The selection takes no edge of the mesh"}));
    EXPECT_EQ(node.get_output(0), box.get_output(0)); // the same mesh
    EXPECT_EQ(node.get_evaluation_problem(), "");
    EXPECT_EQ(node.made_count, 0u);

    connect(sharp, 1);
    node.mark_dirty();
    EXPECT_EQ(test.get_warnings(node), (Texts{"No face has the tag 'lid'", "made"}));
    EXPECT_NE(node.get_output(0), box.get_output(0));
    EXPECT_TRUE(node.get_output(0).get_geometry());
    EXPECT_EQ(node.made_count, 1u);

    // A run without previews keeps none of the elements. They go with the preview.
    EXPECT_FALSE(node.get_preview_elements());
    node.evaluate(test.graph);
    ASSERT_TRUE(node.get_preview_elements());
    EXPECT_EQ(node.get_preview_elements()->edges.size(), 24u);
    EXPECT_EQ(node.get_preview_elements()->total_count, 24u); // without those inside the sides
    node.release_intermediates();
    EXPECT_FALSE(node.get_preview_elements());

    node.refusal = "no room";
    node.mark_dirty();
    EXPECT_EQ(test.get_warnings(node), (Texts{"No face has the tag 'lid'", "no room"}));
    EXPECT_EQ(node.get_evaluation_problem(), "no room");
    EXPECT_FALSE(node.get_output(0).has_value());
    test.graph.unregister_node(&node);
}

// The four examples of doc/editor/geometry_nodes.md "Selections", with the operations that will use them.

TEST(Selection_nodes, bevel_the_top_rim)
{
    Selection_graph      test;
    Geometry_graph_node& top  = test.add("select_tag");
    Geometry_graph_node& side = test.add("select_tag", {{"tag", "side"}});

    const std::shared_ptr<Geometry> plate = test.get_mesh(test.add_plate());
    const std::size_t               bore  = count_facets(*plate, "hole");
    ASSERT_GT(bore, 8u);
    ASSERT_GT(count_facets(*plate, "top"), 1u); // in pieces, whose edges the bevel does not take
    const std::vector<Selection_edge> rims = test.get_edges(top, *plate);
    EXPECT_EQ(rims.size(), 4 + bore);
    EXPECT_TRUE(std::ranges::all_of(rims, [&plate](const Selection_edge& edge) {
        return (erhe::geometry::get_pointf(plate->get_mesh().vertices, edge.first).y == 0.5f) && (erhe::geometry::get_pointf(plate->get_mesh().vertices, edge.second).y == 0.5f);
    }));
    EXPECT_EQ(count_facets(*bevel(*plate, rims), "bevel"), 4 + bore);
    // Without that of the hole.
    const std::vector<Selection_edge> outer = test.get_edges(test.add("select_between", json::object(), {{"a", &top}, {"b", &side}}), *plate);
    EXPECT_EQ(outer.size(), 4u);
    EXPECT_EQ(count_facets(*bevel(*plate, outer), "bevel"), 4u);
}

TEST(Selection_nodes, inset_the_four_sides)
{
    Selection_graph                 test;
    const std::shared_ptr<Geometry> box    = test.get_mesh(test.add("mesh_box"));
    const std::vector<GEO::index_t> facets = test.get_facets(test.add("select_slope"), *box);
    EXPECT_EQ(facets.size() * 6, std::size_t{box->get_mesh().facets.nb()} * 4);
    const std::shared_ptr<Geometry> inset = std::make_shared<Geometry>("inset");
    erhe::geometry::operation::inset_faces(*box, *inset, {facets.begin(), facets.end()}, {.thickness = 0.05f, .individual = true});
    EXPECT_TRUE(is_closed(*inset));
    EXPECT_EQ(count_facets(*inset, "rim"), 2 * facets.size()); // a side is one face of 2 x 2 pieces: eight outline edges
    // The sides of a solid of a region by their tag, without the hole.
    const std::shared_ptr<Geometry> plate = test.get_mesh(test.add_plate());
    EXPECT_EQ(test.get_facets(test.add("select_tag", {{"tag", "side"}}), *plate).size(), 4u);
}

TEST(Selection_nodes, delete_the_top)
{
    Selection_graph                                         test;
    const std::shared_ptr<Geometry>                         plate  = test.get_mesh(test.add_plate());
    const std::vector<GEO::index_t>                         facets = test.get_facets(test.add("select_tag"), *plate);
    erhe::geometry::operation::Geometry_component_selection selection;
    selection.facets = {facets.begin(), facets.end()};
    const std::shared_ptr<Geometry> open = std::make_shared<Geometry>("open");
    erhe::geometry::operation::delete_components(*plate, *open, selection, erhe::geometry::Delete_context::faces);
    EXPECT_EQ(open->get_mesh().facets.nb() + facets.size(), plate->get_mesh().facets.nb());
    EXPECT_EQ(count_facets(*open, "top"), 0u);
    // The boundary that is left is the two rims.
    EXPECT_EQ(test.get_edges(test.add("select_boundary"), *open).size(), 4 + count_facets(*plate, "hole"));
}

TEST(Selection_nodes, bevel_the_upright_outer_edges)
{
    Selection_graph                   test;
    const std::shared_ptr<Geometry>   plate   = test.get_mesh(test.add_plate());
    Geometry_graph_node&              side    = test.add("select_tag", {{"tag", "side"}});
    Geometry_graph_node&              corners = test.add("select_between", json::object(), {{"a", &side}, {"b", &side}});
    Geometry_graph_node&              sharp   = test.add("select_sharp");
    Geometry_graph_node&              both    = test.add("select_combine", {{"operation", "and"}}, {{"a", &corners}, {"b", &sharp}});
    const std::vector<Selection_edge> edges   = test.get_edges(both, *plate);
    EXPECT_EQ(edges.size(), 4u);
    EXPECT_GE(count_facets(*bevel(*plate, edges), "bevel"), 4u); // and corners, where the triangles of the ends meet
    // By direction, for a mesh without tags.
    Geometry_graph_node&            walls = test.add("select_slope");
    const std::shared_ptr<Geometry> box   = test.get_mesh(test.add("mesh_box"));
    EXPECT_EQ(test.get_edges(test.add("select_combine", {{"operation", "and"}}, {{"a", &test.add("select_between", json::object(), {{"a", &walls}, {"b", &walls}})}, {"b", &sharp}}), *box).size(), 8u); // two for each corner, as the box has two steps along each axis
}

// The rules go through a group, and each instance gives the same.
TEST(Selection_nodes, a_group_holds_them)
{
    editor::test::Group_builder builder;
    const std::size_t angle    = builder.add_input("angle", 80.0f);
    const std::size_t box      = builder.add_node("mesh_box");
    const std::size_t walls    = builder.add_node("select_slope");
    const std::size_t front    = builder.add_node("select_normal",  {{"direction", {0.0f, 0.0f, 1.0f}}});
    const std::size_t top      = builder.add_node("select_tag");
    const std::size_t sharp    = builder.add_node("select_sharp");
    const std::size_t open     = builder.add_node("select_boundary");
    const std::size_t between  = builder.add_node("select_between");
    const std::size_t combined = builder.add_node("select_combine", {{"operation", "or"}});
    const std::size_t chosen   = builder.add_node("switch_selection", {{"index", 0}});
    const std::size_t tagged   = builder.add_node("tag_faces", {{"tag", "found"}});
    builder.add_link(angle,    walls,    1);
    builder.add_link(front,    between,  0);
    builder.add_link(top,      between,  1);
    builder.add_link(between,  combined, 0);
    builder.add_link(walls,    combined, 1);
    builder.add_link(sharp,    combined, 1);
    builder.add_link(open,     combined, 1);
    builder.add_link(combined, chosen,   1);
    const std::size_t all      = builder.add_node("select_all");
    const std::size_t outline  = builder.add_node("select_outline");
    builder.add_link(all,      chosen,   2);
    builder.add_link(top,      outline,  0);
    builder.add_link(outline,  combined, 0);
    builder.add_link(box,      tagged,   0);
    builder.add_link(chosen,   tagged,   1);
    builder.add_output("mesh", "geometry",  tagged);
    builder.add_output("rule", "selection", chosen);
    const std::shared_ptr<const editor::Embedded_group> definition = builder.make("test_selections");
    ASSERT_TRUE(definition);
    editor::test::Group_instance instance{definition};
    instance.evaluate();
    EXPECT_EQ(instance.get_result().meshes.size(), 1u);
}

// doc/editor/geometry_nodes.md "Nodes that change a selection"

namespace {

[[nodiscard]] auto get_report(const Geometry& geometry) -> erhe::geometry::Mesh_report
{
    erhe::geometry::Mesh_report_scratch scratch;
    erhe::geometry::Mesh_report         report;
    erhe::geometry::compute_mesh_report(geometry, scratch, report);
    return report;
}

} // anonymous namespace

TEST(Selection_consumers, bevel_edges)
{
    Selection_graph      test;
    Geometry_graph_node& box  = test.add("mesh_box");
    Geometry_graph_node& top  = test.add("select_tag");
    Geometry_graph_node& side = test.add("select_tag", {{"tag", "side"}});
    const std::size_t    rim  = test.get_edges(top, *test.get_mesh(box)).size();
    ASSERT_GE(rim, 4u);

    Geometry_graph_node& beveled = test.add("bevel_edges", {{"width", 0.1f}}, {{"geometry", &box}, {"selection", &top}});
    const std::shared_ptr<Geometry> mesh = test.get_mesh(beveled);
    EXPECT_EQ(test.get_warnings(beveled), Texts{});
    EXPECT_TRUE(get_report(*mesh).closed);
    EXPECT_EQ(get_report(*mesh).non_manifold_edge_count, 0u);
    EXPECT_EQ(get_report(*mesh).inconsistent_edge_count, 0u);
    EXPECT_GT(get_report(*mesh).volume.value_or(0.0), 0.0);
    EXPECT_EQ(count_facets(*mesh, "bevel"), rim);
    EXPECT_GT(count_facets(*mesh, "top"), 0u);
    EXPECT_EQ(count_facets(*mesh, "bottom"), count_facets(*test.get_mesh(box), "bottom"));
    EXPECT_EQ(count_facets(*test.get_mesh(box), "bevel"), 0u); // the source stays

    // The rims of a solid of a region with a hole, and its upright outer edges in three segments.
    Geometry_graph_node& plate = test.add_plate();
    const std::size_t    bore  = count_facets(*test.get_mesh(plate), "hole");
    Geometry_graph_node& rims  = test.add("bevel_edges", {{"width", 0.02f}}, {{"geometry", &plate}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(rims), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(rims)).closed);
    EXPECT_EQ(count_facets(*test.get_mesh(rims), "bevel"), 4 + bore);
    Geometry_graph_node& walls   = test.add("select_between", json::object(), {{"a", &side}, {"b", &side}});
    Geometry_graph_node& upright = test.add("select_combine", {{"operation", "and"}}, {{"a", &walls}, {"b", &test.add("select_sharp")}});
    Geometry_graph_node& round   = test.add("bevel_edges", {{"width", 0.05f}, {"segments", 3}}, {{"geometry", &plate}, {"selection", &upright}});
    EXPECT_EQ(test.get_warnings(round), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(round)).closed);
    EXPECT_GE(count_facets(*test.get_mesh(round), "bevel"), 12u);

    // No link: every edge but the flat ones.
    Geometry_graph_node& all = test.add("bevel_edges", {{"width", 0.05f}}, {{"geometry", &box}});
    EXPECT_EQ(test.get_warnings(all), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(all)).closed);
    // Several links are united.
    Geometry_graph_node& bottom = test.add("select_tag", {{"tag", "bottom"}});
    Geometry_graph_node& both   = test.add("bevel_edges", {{"width", 0.1f}}, {{"geometry", &box}, {"selection", &top}, {"selection", &bottom}});
    EXPECT_EQ(count_facets(*test.get_mesh(both), "bevel"), 2 * rim);
}

// The graph evaluates inside a Tag_new_facets_scope: a selection that follows finds the new faces of a mesh without tags.
TEST(Selection_consumers, new_faces_of_a_mesh_without_tags_have_their_tag)
{
    Selection_graph      test;
    Geometry_graph_node& ball = test.add("mesh_sphere");
    ASSERT_FALSE(test.get_mesh(ball)->has_facet_tags());
    Geometry_graph_node& beveled = test.add("bevel_edges", {{"width", 0.01f}}, {{"geometry", &ball}});
    const std::shared_ptr<Geometry> mesh = test.get_mesh(beveled);
    EXPECT_GT(count_facets(*mesh, "bevel"), 0u);
    EXPECT_LT(count_facets(*mesh, "bevel"), mesh->get_mesh().facets.nb());
    Geometry_graph_node& inset = test.add("inset_faces", {{"thickness", 0.01f}, {"mode", "individual"}}, {{"geometry", &ball}});
    EXPECT_GT(count_facets(*test.get_mesh(inset), "rim"), 0u);
    EXPECT_LT(count_facets(*test.get_mesh(inset), "rim"), test.get_mesh(inset)->get_mesh().facets.nb());
    EXPECT_FALSE(test.get_mesh(ball)->has_facet_tags());
}

TEST(Selection_consumers, edges_that_a_bevel_does_not_take)
{
    Selection_graph      test;
    Geometry_graph_node& box    = test.add("mesh_box");
    Geometry_graph_node& open   = test.add("delete_faces", json::object(), {{"geometry", &box}, {"selection", &test.add("select_tag")}});
    Geometry_graph_node& rim    = test.add("select_boundary");
    const std::size_t    edges  = test.get_edges(rim, *test.get_mesh(open)).size();
    Geometry_graph_node& none   = test.add("bevel_edges", json::object(), {{"geometry", &open}, {"selection", &rim}});
    EXPECT_EQ(test.get_mesh(none), test.get_mesh(open));
    const std::string count  = std::to_string(edges);
    const std::string reason = " selected edges are not bevelled: " + count + " at the boundary of the mesh";
    EXPECT_EQ(test.get_warnings(none), (Texts{count + " of " + count + reason}));
    // The edges of the bottom and of the rim: those of the bottom are bevelled.
    Geometry_graph_node& part = test.add("bevel_edges", {{"width", 0.05f}}, {{"geometry", &open}, {"selection", &rim}, {"selection", &test.add("select_tag", {{"tag", "bottom"}})}});
    EXPECT_NE(test.get_mesh(part), test.get_mesh(open));
    ASSERT_EQ(test.get_warnings(part).size(), 1u);
    EXPECT_TRUE(test.get_warnings(part)[0].ends_with(reason));
    EXPECT_EQ(get_report(*test.get_mesh(part)).boundary_edge_count, get_report(*test.get_mesh(open)).boundary_edge_count);

    // A box and its mirror image share an upright edge, whose ends are in two fans of faces.
    Geometry_graph_node& joined = test.add("mirror", {{"point", {0.5f, 0.0f, 0.5f}}, {"normal", {1.0f, 0.0f, 1.0f}}}, {{"geometry", &box}});
    Geometry_graph_node& up     = test.add("select_slope");
    Geometry_graph_node& walls  = test.add("select_between", json::object(), {{"a", &up}, {"b", &up}});
    Geometry_graph_node& edge   = test.add("bevel_edges", {{"width", 0.05f}}, {{"geometry", &joined}, {"selection", &walls}});
    EXPECT_EQ(test.get_warnings(edge), (Texts{"2 of 14 selected edges are not bevelled: 2 of more than two faces"}));
    Geometry_graph_node& all    = test.add("bevel_edges", {{"width", 0.05f}}, {{"geometry", &joined}});
    EXPECT_EQ(test.get_warnings(all), (Texts{"10 of 46 selected edges are not bevelled: 2 of more than two faces, 8 at a vertex whose faces make no single fan"}));
}

TEST(Selection_consumers, width_of_a_bevel_is_limited)
{
    Selection_graph      test;
    Geometry_graph_node& outline = test.add("region_rectangle", {{"size_x", 2.0f}, {"size_y", 1.0f}});
    Geometry_graph_node& solid   = test.add("extrude_region", {{"axis", "y"}, {"front", 0.5f}, {"back", 0.0f}}, {{"region", &outline}});
    Geometry_graph_node& plate   = test.add("part_to_geometry", json::object(), {{"part", &solid}});
    Geometry_graph_node& top     = test.add("select_tag");
    // The height of 0.5 is the least there is: the sides are used up, and the solid stays closed.
    Geometry_graph_node& below   = test.add("bevel_edges", {{"width", 0.49f}}, {{"geometry", &plate}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(below), Texts{});
    Geometry_graph_node& above   = test.add("bevel_edges", {{"width", 0.75f}}, {{"geometry", &plate}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(above), (Texts{"The width 0.75 is limited to 0.5, where an edge 0.5 long is used up"}));
    EXPECT_TRUE(get_report(*test.get_mesh(above)).closed);
    EXPECT_EQ(above.get_evaluation_problem(), "");
    // The number in the warning is a width with room.
    Geometry_graph_node& uprights = test.add("select_between", json::object(), {{"a", &test.add("select_tag", {{"tag", "side"}})}, {"b", &test.add("select_tag", {{"tag", "side"}})}});
    Geometry_graph_node& corners  = test.add("bevel_edges", {{"width", 0.1f}}, {{"geometry", &plate}, {"selection", &uprights}});
    Geometry_graph_node& between  = test.add("select_between", json::object(), {{"a", &top}, {"b", &test.add("select_tag", {{"tag", "side"}})}});
    Geometry_graph_node& rim      = test.add("bevel_edges", {{"width", 0.1f}}, {{"geometry", &corners}, {"selection", &between}});
    EXPECT_EQ(test.get_warnings(rim), (Texts{"The width 0.1 is limited to 0.05, where an edge 0.1414 long is used up"}));
    Geometry_graph_node& named    = test.add("bevel_edges", {{"width", 0.0499f}}, {{"geometry", &corners}, {"selection", &between}});
    EXPECT_EQ(test.get_warnings(named), Texts{});
    // With the short edges of the bevelled corners the top has room for the width.
    Geometry_graph_node& whole    = test.add("bevel_edges", {{"width", 0.1f}}, {{"geometry", &corners}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(whole), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(whole)).closed);
}

// A file holds the value, so an older graph keeps its slide.
TEST(Selection_consumers, bevel_slides_only_when_told)
{
    Selection_graph test;
    json            fresh;
    test.add("bevel_edges").write_parameters(fresh);
    EXPECT_EQ(fresh.at("loop_slide"), false);
    json stored;
    test.add("bevel_edges", {{"loop_slide", true}}).write_parameters(stored);
    EXPECT_EQ(stored.at("loop_slide"), true);
}

// A graph that names no corner keeps its crease.
TEST(Selection_consumers, bevel_joins_round_when_told)
{
    Selection_graph      test;
    json                 fresh;
    test.add("bevel_edges").write_parameters(fresh);
    EXPECT_EQ(fresh.at("corner"), "sharp");
    Geometry_graph_node& box   = test.add("mesh_box", json::object());
    Geometry_graph_node& top   = test.add("select_normal", {{"direction", {0.0f, 1.0f, 0.0f}}, {"tolerance", 1.0f}});
    const Links          links = {{"geometry", &box}, {"selection", &top}};
    Geometry_graph_node& sharp = test.add("bevel_edges", {{"width", 0.1f}, {"segments", 4}}, links);
    Geometry_graph_node& round = test.add("bevel_edges", {{"width", 0.1f}, {"segments", 4}, {"corner", "round"}, {"spread", 0.5f}}, links);
    EXPECT_EQ(test.get_warnings(round), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(round)).closed);
    EXPECT_EQ(get_report(*test.get_mesh(round)).facet_count, get_report(*test.get_mesh(sharp)).facet_count + (4u * 16u)); // four corners of 4 x 4
    EXPECT_NE(test.add("bevel_edges").refuse_parameters({{"spread", -1.0f}}), "");
    EXPECT_NE(test.add("bevel_edges").refuse_parameters({{"corner", "soft"}}), "");
}

// Three edges in a row use up a tetrahedron: one face would be left at the limit, so the bevel stops just short of it.
TEST(Selection_consumers, bevel_that_uses_up_a_solid_stops_short)
{
    Selection_graph      test;
    Geometry_graph_node& cone = test.add("mesh_cone", {{"slices", 3}, {"stacks", 1}});
    ASSERT_EQ(get_report(*test.get_mesh(cone)).facet_count, 4u);
    std::vector<Geometry_graph_node*> sides;
    for (const float degrees : {60.0f, 180.0f, 300.0f}) {
        const float turn = glm::radians(degrees);
        sides.push_back(&test.add("select_normal", {{"direction", {0.0f, std::cos(turn), std::sin(turn)}}, {"tolerance", 50.0f}}));
        ASSERT_EQ(test.get_facets(*sides.back(), *test.get_mesh(cone)).size(), 1u);
    }
    Geometry_graph_node& base   = test.add("select_normal", {{"direction", {1.0f, 0.0f, 0.0f}}, {"tolerance", 1.0f}}); // the cone lies along x
    Geometry_graph_node& first  = test.add("select_between", json::object(), {{"a", &base}, {"b", sides[0]}});
    Geometry_graph_node& second = test.add("select_between", json::object(), {{"a", &base}, {"b", sides[1]}});
    Geometry_graph_node& third  = test.add("select_between", json::object(), {{"a", sides[1]}, {"b", sides[2]}});
    const Links          links  = {{"geometry", &cone}, {"selection", &first}, {"selection", &second}, {"selection", &third}};
    Geometry_graph_node& narrow = test.add("bevel_edges", {{"width", 0.01f}}, links);
    EXPECT_EQ(test.get_warnings(narrow), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(narrow)).closed);
    Geometry_graph_node& wide   = test.add("bevel_edges", {{"width", 5.0f}}, links);
    ASSERT_EQ(test.get_warnings(wide).size(), 1u);
    EXPECT_TRUE(test.get_warnings(wide).front().starts_with("The width 5 is limited to 0.797")) << test.get_warnings(wide).front();
    EXPECT_TRUE(test.get_warnings(wide).front().ends_with(": the faces stop just short of it")) << test.get_warnings(wide).front();
    ASSERT_TRUE(wide.get_output(0).has_value());
    EXPECT_TRUE(get_report(*test.get_mesh(wide)).closed);
    EXPECT_EQ(get_report(*test.get_mesh(wide)).non_manifold_edge_count, 0u);
    EXPECT_GT(get_report(*test.get_mesh(wide)).volume.value_or(0.0), 0.0);
    EXPECT_EQ(wide.get_evaluation_problem(), std::string{});
}

TEST(Selection_consumers, inset_faces)
{
    Selection_graph      test;
    Geometry_graph_node& box    = test.add("mesh_box");
    Geometry_graph_node& walls  = test.add("select_slope");
    const std::size_t    facets = test.get_facets(walls, *test.get_mesh(box)).size();
    for (const char* const mode : {"region", "individual"}) {
        Geometry_graph_node& inset = test.add("inset_faces", {{"mode", mode}, {"thickness", 0.05f}}, {{"geometry", &box}, {"selection", &walls}});
        const std::shared_ptr<Geometry> mesh = test.get_mesh(inset);
        EXPECT_EQ(test.get_warnings(inset), Texts{});
        EXPECT_TRUE(get_report(*mesh).closed) << mode;
        EXPECT_EQ(get_report(*mesh).non_manifold_edge_count, 0u) << mode;
        EXPECT_NEAR(get_report(*mesh).volume.value_or(0.0), get_report(*test.get_mesh(box)).volume.value_or(1.0), 1.0e-4) << mode; // the surface is the same
        EXPECT_GT(count_facets(*mesh, "rim"), 0u) << mode;
        EXPECT_EQ(count_facets(*mesh, "top"), count_facets(*test.get_mesh(box), "top")) << mode;
    }
    EXPECT_EQ(count_facets(*test.get_mesh(test.add("inset_faces", {{"mode", "individual"}}, {{"geometry", &box}, {"selection", &walls}})), "rim"), 2 * facets); // a rim per outline edge of a side
    // Sunk into the box.
    Geometry_graph_node& sunk = test.add("inset_faces", {{"thickness", 0.1f}, {"depth", -0.1f}}, {{"geometry", &box}, {"selection", &test.add("select_tag")}});
    EXPECT_TRUE(get_report(*test.get_mesh(sunk)).closed);
    EXPECT_LT(get_report(*test.get_mesh(sunk)).volume.value_or(1.0), get_report(*test.get_mesh(box)).volume.value_or(0.0));

    // Every face of a closed mesh, as a region, has no outline.
    Geometry_graph_node& all = test.add("inset_faces", json::object(), {{"geometry", &box}});
    EXPECT_EQ(test.get_mesh(all), test.get_mesh(box));
    EXPECT_EQ(test.get_warnings(all), Texts{"The faces taken have no outline to inset, so nothing changes; take fewer faces or set the mode to individual"});
    Geometry_graph_node& each = test.add("inset_faces", {{"mode", "individual"}}, {{"geometry", &box}});
    EXPECT_NE(test.get_mesh(each), test.get_mesh(box));
    EXPECT_TRUE(get_report(*test.get_mesh(each)).closed);
}

TEST(Selection_consumers, thickness_of_an_inset_is_limited)
{
    Selection_graph      test;
    Geometry_graph_node& outline = test.add("region_rectangle", {{"size_x", 2.0f}, {"size_y", 1.0f}});
    Geometry_graph_node& solid   = test.add("extrude_region", {{"axis", "y"}, {"front", 0.5f}, {"back", 0.0f}}, {{"region", &outline}});
    Geometry_graph_node& plate   = test.add("part_to_geometry", json::object(), {{"part", &solid}});
    Geometry_graph_node& top     = test.add("select_tag");
    const Links          links   = {{"geometry", &plate}, {"selection", &top}};
    const double         volume  = get_report(*test.get_mesh(plate)).volume.value_or(0.0);
    // The top is 2 x 1: the rims of the long edges meet at 0.5, where the short edges are used up.
    for (const char* const mode : {"region", "individual"}) {
        Geometry_graph_node& below = test.add("inset_faces", {{"mode", mode}, {"thickness", 0.49f}}, links);
        EXPECT_EQ(test.get_warnings(below), Texts{}) << mode;
        Geometry_graph_node& at    = test.add("inset_faces", {{"mode", mode}, {"thickness", 0.5f}}, links);
        EXPECT_EQ(test.get_warnings(at), Texts{}) << mode;
        Geometry_graph_node& above = test.add("inset_faces", {{"mode", mode}, {"thickness", 0.75f}}, links);
        EXPECT_EQ(test.get_warnings(above), (Texts{"The thickness 0.75 is limited to 0.5, where an edge 1 long is used up"})) << mode;
        EXPECT_EQ(above.get_evaluation_problem(), "") << mode;
        // At the limit and above it the result is the same: no top is left, and nothing folds.
        for (Geometry_graph_node* const node : {&at, &above}) {
            const erhe::geometry::Mesh_report report = get_report(*test.get_mesh(*node));
            EXPECT_TRUE(report.closed) << mode;
            EXPECT_EQ(report.non_manifold_edge_count, 0u) << mode;
            EXPECT_EQ(report.facet_without_area_count, 0u) << mode;
            EXPECT_NEAR(report.volume.value_or(0.0), volume, 1.0e-5) << mode;
            EXPECT_EQ(count_facets(*test.get_mesh(*node), "top"), count_facets(*test.get_mesh(*node), "rim")) << mode;
        }
        EXPECT_EQ(get_report(*test.get_mesh(at)).facet_count, get_report(*test.get_mesh(above)).facet_count) << mode;
        EXPECT_GT(count_facets(*test.get_mesh(below), "top"), count_facets(*test.get_mesh(below), "rim")) << mode;
    }
    // The number in the warning is a thickness with room.
    Geometry_graph_node& uprights = test.add("select_between", json::object(), {{"a", &test.add("select_tag", {{"tag", "side"}})}, {"b", &test.add("select_tag", {{"tag", "side"}})}});
    Geometry_graph_node& corners  = test.add("bevel_edges", {{"width", 0.05f}}, {{"geometry", &plate}, {"selection", &uprights}});
    Geometry_graph_node& wide     = test.add("inset_faces", {{"thickness", 0.1f}}, {{"geometry", &corners}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(wide), (Texts{"The thickness 0.1 is limited to 0.08535, where an edge 0.07071 long is used up"}));
    Geometry_graph_node& named    = test.add("inset_faces", {{"thickness", 0.08535f}}, {{"geometry", &corners}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(named), Texts{});
    // Sunk: the depth has no limit, and the thickness has the same one.
    Geometry_graph_node& sunk     = test.add("inset_faces", {{"thickness", 0.75f}, {"depth", -0.1f}}, links);
    EXPECT_EQ(test.get_warnings(sunk), (Texts{"The thickness 0.75 is limited to 0.5, where an edge 1 long is used up"}));
    EXPECT_TRUE(get_report(*test.get_mesh(sunk)).closed);
    // Outset: the rim goes into the sides, which are 0.5 high.
    Geometry_graph_node& out      = test.add("inset_faces", {{"thickness", 0.75f}, {"outset", true}}, links);
    EXPECT_EQ(test.get_warnings(out), (Texts{"The thickness 0.75 is limited to 0.5, where an edge 0.5 long is used up"}));
    EXPECT_TRUE(get_report(*test.get_mesh(out)).closed);
}

TEST(Selection_consumers, inset_of_the_sides_of_a_box_bends_nothing)
{
    Selection_graph      test;
    Geometry_graph_node& box   = test.add("mesh_box");
    Geometry_graph_node& sides = test.add("select_slope");
    ASSERT_GT(test.get_facets(sides, *test.get_mesh(box)).size(), 0u);
    // The outline crosses the four uprights, and every inset vertex moves along its upright: no face bends.
    Geometry_graph_node& out   = test.add("inset_faces", {{"thickness", 0.05f}, {"edge_rail", false}}, {{"geometry", &box}, {"selection", &sides}});
    EXPECT_EQ(test.get_warnings(out), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(out)).closed);
}

TEST(Selection_consumers, inset_warns_of_rims_that_the_depth_turns_over)
{
    Selection_graph      test;
    Geometry_graph_node& box   = test.add("mesh_box");
    Geometry_graph_node& top   = test.add("select_tag");
    const Links          links = {{"geometry", &box}, {"selection", &top}};
    // Outset: the rims lie on the sides, 0.05 under the old top, and the top sinks by 0.2, past them.
    EXPECT_EQ(
        test.get_warnings(test.add("inset_faces", {{"thickness", 0.05f}, {"depth", -0.2f}, {"outset", true}}, links)),
        (Texts{"The depth turns 8 rim faces over: the faces move past the inner edge of the rim. Set the thickness above 0.2, or the depth nearer to 0"})
    );
    EXPECT_EQ(test.get_warnings(test.add("inset_faces", {{"thickness", 0.25f}, {"depth", -0.2f}, {"outset", true}}, links)), Texts{});
    EXPECT_EQ(test.get_warnings(test.add("inset_faces", {{"thickness", 0.05f}, {"depth", -0.2f}}, links)), Texts{});
}

TEST(Selection_consumers, inset_over_a_fold_warns_of_bent_faces)
{
    Selection_graph      test;
    Geometry_graph_node& box   = test.add("mesh_box");
    Geometry_graph_node& top   = test.add("select_tag");
    Geometry_graph_node& front = test.add("select_normal", {{"direction", {0.0f, 0.0f, 1.0f}}, {"tolerance", 1.0f}});
    ASSERT_GT(test.get_facets(front, *test.get_mesh(box)).size(), 0u);
    const Links          fold  = {{"geometry", &box}, {"selection", &top}, {"selection", &front}};
    // The outline of the top and one side of a box crosses their edge at its two ends, and the two tangents there run along
    // that edge: the vertex moves along it with edge rail and without, and no face bends.
    const std::string    bend  = "The outline crosses a fold at 2 vertices: the faces bend there, or the rim is narrower than the thickness";
    Geometry_graph_node& rail  = test.add("inset_faces", {{"thickness", 0.05f}}, fold);
    EXPECT_EQ(test.get_warnings(rail), Texts{});
    Geometry_graph_node& plain = test.add("inset_faces", {{"thickness", 0.05f}, {"edge_rail", false}}, fold);
    EXPECT_EQ(test.get_warnings(plain), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(plain)).closed);
    // The depth alone bends nothing, and each face by itself is flat.
    EXPECT_EQ(test.get_warnings(test.add("inset_faces", {{"thickness", 0.0f}, {"depth", -0.05f}, {"edge_rail", false}}, fold)), Texts{});
    EXPECT_EQ(test.get_warnings(test.add("inset_faces", {{"thickness", 0.05f}, {"mode", "individual"}, {"edge_rail", false}}, fold)), Texts{});

    // Three of the four sides of a pyramid: two sharp edges run into the apex between the outline edges, and no rail is taken there.
    Geometry_graph_node& pyramid = test.add("mesh_cone", {{"slices", 4}, {"stacks", 1}});
    ASSERT_EQ(get_report(*test.get_mesh(pyramid)).facet_count, 5u);
    Links                sides   = {{"geometry", &pyramid}};
    for (const float degrees : {45.0f, 135.0f, 225.0f}) {
        const float turn = glm::radians(degrees);
        Geometry_graph_node& side = test.add("select_normal", {{"direction", {0.0f, std::cos(turn), std::sin(turn)}}, {"tolerance", 60.0f}});
        ASSERT_EQ(test.get_facets(side, *test.get_mesh(pyramid)).size(), 1u) << degrees;
        sides.emplace_back("selection", &side);
        if (sides.size() == 3) {
            // Two sides: their edge is the rail at the apex and at the base, and without it the faces bend at both.
            EXPECT_EQ(test.get_warnings(test.add("inset_faces", {{"thickness", 0.02f}}, sides)), Texts{});
            EXPECT_EQ(test.get_warnings(test.add("inset_faces", {{"thickness", 0.02f}, {"edge_rail", false}}, sides)), (Texts{bend + ". Turn edge rail on to keep them flat"}));
        }
    }
    const std::string    apex    = "The outline crosses a fold at 1 vertex: the faces bend there, or the rim is narrower than the thickness. Take the faces of one plane, or set the mode to individual";
    EXPECT_EQ(test.get_warnings(test.add("inset_faces", {{"thickness", 0.02f}}, sides)), Texts{apex});
    // Without edge rail the two corners of the base bend too, and edge rail is named for them alone.
    EXPECT_EQ(
        test.get_warnings(test.add("inset_faces", {{"thickness", 0.02f}, {"edge_rail", false}}, sides)),
        (Texts{"The outline crosses a fold at 3 vertices: the faces bend there, or the rim is narrower than the thickness. Edge rail keeps them flat at 2 of these"})
    );
    // Over the limit both are said, the thickness first.
    const Texts both = test.get_warnings(test.add("inset_faces", {{"thickness", 5.0f}}, sides));
    ASSERT_EQ(both.size(), 2u);
    EXPECT_TRUE(both[0].starts_with("The thickness 5 is limited to "));
    EXPECT_EQ(both[1], apex);
}

// A new node has edge rail on. A file holds the value, so an older graph keeps its own; without the key it has the default of the day.
TEST(Selection_consumers, inset_has_edge_rail_unless_told)
{
    Selection_graph test;
    json            fresh;
    test.add("inset_faces").write_parameters(fresh);
    EXPECT_EQ(fresh.at("edge_rail"), true);
    json stored;
    test.add("inset_faces", {{"edge_rail", false}, {"thickness", 0.05f}}).write_parameters(stored);
    EXPECT_EQ(stored.at("edge_rail"), false);
    json older = stored;
    older.erase("edge_rail");
    json read;
    test.add("inset_faces", older).write_parameters(read);
    EXPECT_EQ(read.at("edge_rail"), true);
    stored.erase("edge_rail");
    read.erase("edge_rail");
    EXPECT_EQ(read, stored);
}

TEST(Selection_consumers, delete_faces)
{
    Selection_graph      test;
    Geometry_graph_node& box     = test.add("mesh_box", {{"subdivisions", {0, 0, 0}}});
    Geometry_graph_node& top     = test.add("select_tag");
    Geometry_graph_node& deleted = test.add("delete_faces", json::object(), {{"geometry", &box}, {"selection", &top}});
    const std::shared_ptr<Geometry> open = test.get_mesh(deleted);
    EXPECT_EQ(test.get_warnings(deleted), Texts{});
    EXPECT_EQ(get_report(*open).boundary_edge_count, 4u);
    EXPECT_EQ(get_report(*open).non_manifold_edge_count, 0u);
    EXPECT_EQ(get_report(*open).inconsistent_edge_count, 0u);
    EXPECT_EQ(count_facets(*open, "top"), 0u);
    EXPECT_EQ(count_facets(*open, "bottom"), 1u);
    EXPECT_EQ(open->get_mesh().vertices.nb(), test.get_mesh(box)->get_mesh().vertices.nb()); // each corner is still used
    // Without the top and the four sides, the vertices of the top go too.
    Geometry_graph_node& floor = test.add("delete_faces", json::object(), {{"geometry", &box}, {"selection", &top}, {"selection", &test.add("select_slope")}});
    EXPECT_EQ(test.get_mesh(floor)->get_mesh().facets.nb(), 1u);
    EXPECT_EQ(test.get_mesh(floor)->get_mesh().vertices.nb(), 4u);

    Geometry_graph_node& all = test.add("delete_faces", json::object(), {{"geometry", &box}, {"selection", &test.add("select_all")}});
    EXPECT_EQ(test.get_mesh(all)->get_mesh().facets.nb(), 0u);
    EXPECT_EQ(test.get_mesh(all)->get_mesh().vertices.nb(), 0u);
    EXPECT_EQ(test.get_warnings(all), Texts{"Every face is deleted: the mesh is empty"});

    Geometry_graph_node& unlinked = test.add("delete_faces", json::object(), {{"geometry", &box}});
    EXPECT_EQ(test.get_warnings(unlinked), Texts{"The input selection has no link"});
    EXPECT_EQ(unlinked.get_evaluation_problem(), "The input selection has no link");
    EXPECT_FALSE(unlinked.get_output(0).has_value());
}

TEST(Selection_consumers, extrude_faces)
{
    Selection_graph      test;
    Geometry_graph_node& box    = test.add("mesh_box");
    Geometry_graph_node& top    = test.add("select_tag");
    const double         volume = get_report(*test.get_mesh(box)).volume.value_or(0.0);
    const std::size_t    rim    = test.get_edges(test.add("select_outline", json::object(), {{"a", &top}}), *test.get_mesh(box)).size();
    const std::size_t    faces  = count_facets(*test.get_mesh(box), "top");
    for (const float distance : {0.25f, -0.25f}) {
        Geometry_graph_node& node = test.add("extrude_faces", {{"distance", distance}}, {{"geometry", &box}, {"selection", &top}});
        const std::shared_ptr<Geometry> mesh = test.get_mesh(node);
        // Sunk, the side faces lie on the sides of the box.
        EXPECT_EQ(test.get_warnings(node), (distance > 0.0f) ? Texts{} : Texts{fmt::format("{} side faces lie on the faces beside them or go through them. Inset the faces first", rim)});
        EXPECT_TRUE(get_report(*mesh).closed);
        EXPECT_EQ(get_report(*mesh).inconsistent_edge_count, 0u);
        EXPECT_NEAR(get_report(*mesh).volume.value_or(0.0), volume + distance, 1.0e-5); // a box of 1 x 1 x 1
        EXPECT_EQ(count_facets(*mesh, "side"), rim);
        EXPECT_EQ(count_facets(*mesh, "top"), faces);
        // Flat faces and walls, each corner with its normal.
        EXPECT_EQ(node.get_output(0).normal_style, erhe::primitive::Normal_style::corner_normals);
        for (const GEO::index_t corner : mesh->get_mesh().facet_corners) {
            const GEO::vec3f normal = mesh->get_attributes().corner_normal.get(corner);
            EXPECT_NEAR(std::max({std::abs(normal.x), std::abs(normal.y), std::abs(normal.z)}), 1.0f, 1.0e-5f);
        }
    }
    EXPECT_EQ(count_facets(*test.get_mesh(box), "side"), 0u); // the source stays

    // The modes, with the four sides of a plate with a hole, whose corners keep the distance.
    Geometry_graph_node& plate = test.add_plate();
    Geometry_graph_node& walls = test.add("select_tag", {{"tag", "side"}});
    const double         area  = get_report(*test.get_mesh(plate)).volume.value_or(0.0) / 0.5;
    Geometry_graph_node& wide  = test.add("extrude_faces", {{"distance", 0.5f}}, {{"geometry", &plate}, {"selection", &walls}});
    EXPECT_TRUE(get_report(*test.get_mesh(wide)).closed);
    EXPECT_NEAR(get_report(*test.get_mesh(wide)).volume.value_or(0.0), (area - 2.0 + (3.0 * 2.0)) * 0.5, 1.0e-4); // 2 x 1 becomes 3 x 2
    Geometry_graph_node& each = test.add("extrude_faces", {{"distance", 0.5f}, {"mode", "individual"}}, {{"geometry", &plate}, {"selection", &walls}});
    EXPECT_TRUE(get_report(*test.get_mesh(each)).closed);
    EXPECT_NEAR(get_report(*test.get_mesh(each)).volume.value_or(0.0), (area + (2.0 * 1.0) + (2.0 * 0.5)) * 0.5, 1.0e-4); // without the corners
    Geometry_graph_node& lifted = test.add("extrude_faces", {{"distance", 0.5f}, {"mode", "vector"}, {"direction", {0.0f, 3.0f, 0.0f}}}, {{"geometry", &plate}, {"selection", &top}});
    EXPECT_TRUE(get_report(*test.get_mesh(lifted)).closed);
    EXPECT_NEAR(get_report(*test.get_mesh(lifted)).volume.value_or(0.0), area, 1.0e-4); // of the length 0.5, whatever that of the vector

    // No link: all faces. Those of an open mesh leave it open.
    Geometry_graph_node& all = test.add("extrude_faces", {{"distance", 0.5f}}, {{"geometry", &box}});
    EXPECT_NEAR(get_report(*test.get_mesh(all)).volume.value_or(0.0), 8.0, 1.0e-4);
    Geometry_graph_node& open  = test.add("delete_faces",  json::object(),      {{"geometry", &box}, {"selection", &top}});
    Geometry_graph_node& shell = test.add("extrude_faces", {{"distance", 0.1f}}, {{"geometry", &open}});
    EXPECT_EQ(get_report(*test.get_mesh(shell)).boundary_edge_count, get_report(*test.get_mesh(open)).boundary_edge_count);
    EXPECT_EQ(get_report(*test.get_mesh(shell)).non_manifold_edge_count, 0u);
}

namespace {

class Preview_access : public Geometry_graph_node
{
public:
    static auto make(Geometry_graph_node& node) -> editor::Preview_highlight
    {
        const auto payload = &Preview_access::make_preview_payload;
        static_cast<void>((node.*payload)());
        const auto highlight = &Preview_access::make_preview_highlight;
        return (node.*highlight)();
    }
};

[[nodiscard]] auto get_facets_with(const Geometry& geometry, const char* const name) -> std::vector<GEO::index_t>
{
    std::vector<GEO::index_t> facets;
    const uint64_t            mask = geometry.get_facet_tag_names().get_mask(name);
    for (const GEO::index_t facet : geometry.get_mesh().facets) {
        if ((geometry.get_facet_tags()[facet] & mask) != 0) {
            facets.push_back(facet);
        }
    }
    return facets;
}

// An L of 2 x 2 with arms 1 wide, 0.5 high. The two sides of its inner corner have the tag notch.
[[nodiscard]] auto add_l(Selection_graph& test) -> Geometry_graph_node&
{
    Geometry_graph_node& square  = test.add("region_rectangle", {{"size_x", 2.0f}, {"size_y", 2.0f}});
    Geometry_graph_node& corner  = test.add("region_rectangle", {{"size_x", 1.0f}, {"size_y", 1.0f}, {"edge_name", "notch"}});
    Geometry_graph_node& moved   = test.add("region_transform", {{"x", 0.5f}, {"y", 0.5f}}, {{"region", &corner}});
    Geometry_graph_node& outline = test.add("region_boolean",   {{"operation", "difference"}}, {{"a", &square}, {"b", &moved}});
    Geometry_graph_node& solid   = test.add("extrude_region",   {{"axis", "y"}, {"front", 0.5f}, {"back", 0.0f}}, {{"region", &outline}});
    return test.add("part_to_geometry", json::object(), {{"part", &solid}});
}

} // anonymous namespace

// The room of faces that move together: the two sides of the inner corner of an L, out, fill it at 1 (doc/erhe/geometry.md "Extrude limit").
TEST(Selection_consumers, distance_of_an_extrude_is_limited_by_its_room)
{
    Selection_graph      test;
    Geometry_graph_node& solid = add_l(test);
    Geometry_graph_node& notch = test.add("select_tag", {{"tag", "notch"}});
    const Links          links = {{"geometry", &solid}, {"selection", &notch}};
    const std::shared_ptr<Geometry> source = test.get_mesh(solid);
    ASSERT_EQ(test.get_facets(notch, *source).size(), 2u);
    EXPECT_NEAR(get_report(*source).volume.value_or(0.0), 1.5, 1.0e-5);

    Geometry_graph_node& below = test.add("extrude_faces", {{"distance", 0.9f}}, links);
    EXPECT_EQ(test.get_warnings(below), Texts{});
    EXPECT_NEAR(get_report(*test.get_mesh(below)).volume.value_or(0.0), 1.5 + (0.5 * (1.0 - (0.1 * 0.1))), 1.0e-5);
    EXPECT_EQ(Preview_access::make(below).facets, test.get_facets(notch, *source)); // at their old index
    Geometry_graph_node& at    = test.add("extrude_faces", {{"distance", 1.0f}}, links);
    EXPECT_EQ(test.get_warnings(at), Texts{});
    Geometry_graph_node& above = test.add("extrude_faces", {{"distance", 1.5f}}, links);
    EXPECT_EQ(test.get_warnings(above), (Texts{"The distance 1.5 is limited to 1, where an edge 1 long is used up"}));
    EXPECT_EQ(above.get_evaluation_problem(), "");
    // At the limit and above it the result is the same box, welded: the two sides are used up, and their side faces are its sides.
    for (Geometry_graph_node* const node : {&at, &above}) {
        const std::shared_ptr<Geometry>   mesh   = test.get_mesh(*node);
        const erhe::geometry::Mesh_report report = get_report(*mesh);
        EXPECT_TRUE(report.closed);
        EXPECT_EQ(report.non_manifold_edge_count, 0u);
        EXPECT_EQ(report.facet_without_area_count, 0u);
        EXPECT_NEAR(report.volume.value_or(0.0), 2.0, 1.0e-5);
        EXPECT_EQ(mesh->get_mesh().facets.nb(), test.get_mesh(at)->get_mesh().facets.nb());
        EXPECT_EQ(get_facets_with(*mesh, "notch"), std::vector<GEO::index_t>{});
        const editor::Preview_highlight highlight = Preview_access::make(*node);
        EXPECT_EQ(highlight.facets, std::vector<GEO::index_t>{}); // and no facet that took their index
        EXPECT_EQ(highlight.taken_count, 2u);
    }

    // With the top, which is left: the faces taken, their tags and the normals shown are where the weld put them.
    Geometry_graph_node& top    = test.add("select_tag");
    Geometry_graph_node& lifted = test.add("extrude_faces", {{"distance", 1.5f}}, {{"geometry", &solid}, {"selection", &notch}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(lifted), (Texts{"The distance 1.5 is limited to 1, where an edge 1 long is used up"}));
    const std::shared_ptr<Geometry> mesh  = test.get_mesh(lifted);
    const std::vector<GEO::index_t> moved = get_facets_with(*mesh, "top");
    EXPECT_TRUE(get_report(*mesh).closed);
    EXPECT_NEAR(get_report(*mesh).volume.value_or(0.0), 6.0, 1.0e-5); // 2 x 2 x 1.5
    EXPECT_EQ(moved.size(), get_facets_with(*source, "top").size());
    EXPECT_NE(moved, get_facets_with(*source, "top")); // the weld took facets before them
    EXPECT_EQ(Preview_access::make(lifted).facets, moved);
    EXPECT_EQ(test.get_facets(top, *mesh), moved); // the next selection
    for (const GEO::index_t facet : mesh->get_mesh().facets) {
        const bool is_top = std::ranges::find(moved, facet) != moved.end();
        for (const GEO::index_t corner : mesh->get_mesh().facets.corners(facet)) {
            const GEO::vec3f normal = mesh->get_attributes().corner_normal.get(corner);
            EXPECT_NEAR(std::max({std::abs(normal.x), std::abs(normal.y), std::abs(normal.z)}), 1.0f, 1.0e-5f) << facet; // flat faces
            EXPECT_EQ(normal.y > 0.5f, is_top) << facet;
        }
    }

    // The signed distance, as the author gave it. Sunk, the two sides go through the arms, which are 1 wide.
    Geometry_graph_node& sunk = test.add("extrude_faces", {{"distance", -3.0f}}, links);
    ASSERT_EQ(test.get_warnings(sunk).size(), 2u);
    EXPECT_TRUE(test.get_warnings(sunk)[0].starts_with("The distance -3 is limited to -0.999, where face ")) << test.get_warnings(sunk)[0];
    EXPECT_EQ(test.get_warnings(sunk)[1], "6 side faces lie on the faces beside them or go through them. Inset the faces first");
}

// The reach of faces that move into the solid, and the side faces that no distance makes right.
TEST(Selection_consumers, distance_of_an_extrude_is_limited_by_its_reach)
{
    Selection_graph      test;
    Geometry_graph_node& box    = test.add("mesh_box", {{"subdivisions", {0, 0, 0}}});
    Geometry_graph_node& top    = test.add("select_tag");
    const std::shared_ptr<Geometry> source = test.get_mesh(box);
    ASSERT_EQ(test.get_facets(top, *source).size(), 1u);
    const std::string    turned = "4 side faces lie on the faces beside them or go through them. Inset the faces first";

    // The whole top sunk: its side faces lie on the sides of the box, and it stops just short of the bottom.
    Geometry_graph_node& below = test.add("extrude_faces", {{"distance", -0.5f}}, {{"geometry", &box}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(below), Texts{turned});
    EXPECT_NEAR(get_report(*test.get_mesh(below)).volume.value_or(0.0), 0.5, 1.0e-5);
    Geometry_graph_node& above = test.add("extrude_faces", {{"distance", -2.0f}}, {{"geometry", &box}, {"selection", &top}});
    ASSERT_EQ(test.get_warnings(above).size(), 2u);
    EXPECT_EQ(test.get_warnings(above)[0], fmt::format(
        "The distance -2 is limited to -0.999, where face {} of the input is reached: the faces stop just short of it. Turn cut on for a hole through the solid",
        get_facets_with(*source, "bottom").at(0)
    ));
    EXPECT_EQ(test.get_warnings(above)[1], turned);
    EXPECT_TRUE(get_report(*test.get_mesh(above)).closed);
    EXPECT_NEAR(get_report(*test.get_mesh(above)).volume.value_or(0.0), 0.001, 1.0e-5);
    EXPECT_EQ(Preview_access::make(above).facets, test.get_facets(top, *source)); // nothing is welded at a reach
    // The distance named has room; out there is no reach.
    Geometry_graph_node& named = test.add("extrude_faces", {{"distance", -0.999f}}, {{"geometry", &box}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(named), Texts{turned});
    Geometry_graph_node& out   = test.add("extrude_faces", {{"distance", 100.0f}}, {{"geometry", &box}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(out), Texts{});

    // A panel inside the top has its side faces inside the top: no warning until the bottom.
    Geometry_graph_node& rim    = test.add("inset_faces", {{"thickness", 0.25f}}, {{"geometry", &box}, {"selection", &top}});
    Geometry_graph_node& panel  = test.add("select_combine", {{"operation", "without"}}, {{"a", &top}, {"b", &test.add("select_tag", {{"tag", "rim"}})}});
    Geometry_graph_node& pit    = test.add("extrude_faces", {{"distance", -0.5f}}, {{"geometry", &rim}, {"selection", &panel}});
    EXPECT_EQ(test.get_warnings(pit), Texts{});
    EXPECT_NEAR(get_report(*test.get_mesh(pit)).volume.value_or(0.0), 1.0 - (0.5 * 0.5 * 0.5), 1.0e-5);
    Geometry_graph_node& deep   = test.add("extrude_faces", {{"distance", -1.5f}}, {{"geometry", &rim}, {"selection", &panel}});
    ASSERT_EQ(test.get_warnings(deep).size(), 1u);
    EXPECT_TRUE(test.get_warnings(deep).front().starts_with("The distance -1.5 is limited to -0.999, where face ")) << test.get_warnings(deep).front();
    EXPECT_TRUE(get_report(*test.get_mesh(deep)).closed);
    EXPECT_EQ(get_report(*test.get_mesh(deep)).genus.value_or(-1), 0); // no hole through the box
}

TEST(Selection_consumers, extrude_warns_of_turned_side_faces_and_faces_along_the_direction)
{
    Selection_graph      test;
    Geometry_graph_node& solid = add_l(test);
    Geometry_graph_node& notch = test.add("select_tag", {{"tag", "notch"}});
    // Each side of the inner corner by itself: the two prisms go through each other, and as a region they do not.
    Geometry_graph_node& each  = test.add("extrude_faces", {{"distance", 0.25f}, {"mode", "individual"}}, {{"geometry", &solid}, {"selection", &notch}});
    EXPECT_EQ(test.get_warnings(each), (Texts{"2 side faces lie on the faces beside them or go through them. Set the mode to region, or inset the faces first"}));
    EXPECT_TRUE(test.get_mesh(each));
    Geometry_graph_node& both  = test.add("extrude_faces", {{"distance", 0.25f}}, {{"geometry", &solid}, {"selection", &notch}});
    EXPECT_EQ(test.get_warnings(both), Texts{});

    // The top and the sides of a box along y: the sides lie along it and stay, and the box is higher.
    Geometry_graph_node& box   = test.add("mesh_box", {{"subdivisions", {0, 0, 0}}});
    Geometry_graph_node& top   = test.add("select_tag");
    Geometry_graph_node& sides = test.add("select_slope");
    Geometry_graph_node& up    = test.add("extrude_faces", {{"distance", 0.5f}, {"mode", "vector"}}, {{"geometry", &box}, {"selection", &top}, {"selection", &sides}});
    EXPECT_EQ(test.get_warnings(up), (Texts{"4 of the 5 faces taken lie along the direction and stay where they are"}));
    EXPECT_NEAR(get_report(*test.get_mesh(up)).volume.value_or(0.0), 1.5, 1.0e-5);
    EXPECT_EQ(count_facets(*test.get_mesh(up), "side"), 4u);
    // The sides alone: nothing can move.
    Geometry_graph_node& none  = test.add("extrude_faces", {{"distance", 0.5f}, {"mode", "vector"}}, {{"geometry", &box}, {"selection", &sides}});
    const std::string    along = "Every face taken lies along the direction, so none of them can move. Take another direction";
    EXPECT_EQ(test.get_warnings(none), Texts{along});
    EXPECT_EQ(none.get_evaluation_problem(), along);
    EXPECT_FALSE(none.get_output(0).has_value());
    // In the individual mode the top and the sides sunk go through each other, and the region has its side faces on the bottom's rim.
    Geometry_graph_node& five  = test.add("extrude_faces", {{"distance", -0.1f}, {"mode", "individual"}}, {{"geometry", &box}, {"selection", &top}, {"selection", &sides}});
    ASSERT_EQ(test.get_warnings(five).size(), 1u);
    EXPECT_TRUE(test.get_warnings(five).front().ends_with("Inset the faces first; the mode region leaves 4 of them")) << test.get_warnings(five).front();
}

// A wedge with an edge of 0.066 degrees: its two sides meet 1736 distances away, and the vertices stop at 1000.
TEST(Selection_consumers, extrude_warns_of_vertices_held_short)
{
    Selection_graph      test;
    Geometry_graph_node& triangle = test.add("region_polygon", {{"sides", 3}, {"circumradius", 1.0f}});
    Geometry_graph_node& thin     = test.add("region_transform", {{"scale_y", 0.001f}}, {{"region", &triangle}});
    Geometry_graph_node& solid    = test.add("extrude_region", {{"axis", "y"}, {"front", 0.5f}, {"back", 0.0f}}, {{"region", &thin}});
    Geometry_graph_node& wedge    = test.add("part_to_geometry", json::object(), {{"part", &solid}});
    Geometry_graph_node& sides    = test.add("select_tag", {{"tag", "side"}});
    Geometry_graph_node& wider    = test.add("extrude_faces", {{"distance", 0.0001f}}, {{"geometry", &wedge}, {"selection", &sides}});
    EXPECT_EQ(test.get_warnings(wider), Texts{"2 vertices are held at 1000 distances at a fold of under 0.12 degrees, short of the planes of the faces there"});
    EXPECT_TRUE(get_report(*test.get_mesh(wider)).closed);
}

// Every face of a box of 1 sunk: at 0.5 they meet in its center and nothing would be left, so they stop just short of it.
TEST(Selection_consumers, extrude_that_would_use_up_a_solid_stops_short)
{
    Selection_graph      test;
    Geometry_graph_node& box  = test.add("mesh_box");
    Geometry_graph_node& some = test.add("extrude_faces", {{"distance", -0.25f}}, {{"geometry", &box}});
    EXPECT_EQ(test.get_warnings(some), Texts{});
    EXPECT_NEAR(get_report(*test.get_mesh(some)).volume.value_or(0.0), 0.125, 1.0e-5);
    for (const float distance : {-0.5f, -2.0f}) {
        Geometry_graph_node& over = test.add("extrude_faces", {{"distance", distance}}, {{"geometry", &box}});
        EXPECT_EQ(test.get_warnings(over), Texts{fmt::format("The distance {} is limited to -0.4995, where an edge 0.5 long is used up: the faces stop just short of it", distance)});
        EXPECT_EQ(over.get_evaluation_problem(), "");
        const erhe::geometry::Mesh_report report = get_report(*test.get_mesh(over));
        EXPECT_TRUE(report.closed);
        EXPECT_EQ(report.facet_without_area_count, 0u);
        EXPECT_NEAR(report.volume.value_or(0.0), 1.0e-9, 1.0e-10); // a box of 0.001
    }
}

namespace {

// A box of 2 with a panel of 1 x 1 in its front, the tag door, and in its top, the tag hatch; slots 1 top, 2 hatch, 3 front.
class Paneled_box
{
public:
    explicit Paneled_box(Selection_graph& test)
        : top  {test.add("select_tag")}
        , rim  {test.add("select_tag", {{"tag", "rim"}})}
        , door {test.add("select_tag", {{"tag", "door"}})}
        , hatch{test.add("select_tag", {{"tag", "hatch"}})}
    {
        Geometry_graph_node& box      = test.add("mesh_box", {{"size", {2.0f, 2.0f, 2.0f}}, {"subdivisions", {0, 0, 0}}});
        Geometry_graph_node& front    = test.add("select_tag", {{"tag", "front"}});
        Geometry_graph_node& framed   = test.add("inset_faces", {{"thickness", 0.5f}, {"mode", "individual"}}, {{"geometry", &box}, {"selection", &front}, {"selection", &top}});
        Geometry_graph_node& in_front = test.add("select_combine", {{"operation", "without"}}, {{"a", &front}, {"b", &rim}});
        Geometry_graph_node& in_top   = test.add("select_combine", {{"operation", "without"}}, {{"a", &top}, {"b", &rim}});
        Geometry_graph_node& doored   = test.add("tag_faces", {{"tag", "door"}},  {{"geometry", &framed}, {"selection", &in_front}});
        Geometry_graph_node& hatched  = test.add("tag_faces", {{"tag", "hatch"}}, {{"geometry", &doored}, {"selection", &in_top}});
        Geometry_graph_node& slot_1   = test.add("set_material", {{"slot", 1}}, {{"geometry", &hatched}, {"selection", &top}});
        Geometry_graph_node& slot_2   = test.add("set_material", {{"slot", 2}}, {{"geometry", &slot_1},  {"selection", &hatch}});
        solid = &test.add("set_material", {{"slot", 3}}, {{"geometry", &slot_2}, {"selection", &front}});
    }

    Geometry_graph_node& top;
    Geometry_graph_node& rim;
    Geometry_graph_node& door;
    Geometry_graph_node& hatch;
    Geometry_graph_node* solid{nullptr};
};

[[nodiscard]] auto get_notes(Selection_graph& test, Geometry_graph_node& node) -> Texts
{
    test.graph.evaluate();
    return dynamic_cast<editor::Selection_consumer_node&>(node).get_notes();
}

void expect_normals_along_axes(const Geometry& mesh)
{
    for (const GEO::index_t corner : mesh.get_mesh().facet_corners) {
        const GEO::vec3f normal = mesh.get_attributes().corner_normal.get(corner);
        EXPECT_NEAR(std::max({std::abs(normal.x), std::abs(normal.y), std::abs(normal.z)}), 1.0f, 1.0e-5f) << corner;
    }
}

} // anonymous namespace

// A1 and A4 of doc/plans/geometry_graph/extrude_cut.md: a panel sunk past the far side is a hole, the whole top sunk a lower box.
TEST(Selection_consumers, extrude_with_cut_takes_the_swept_volume)
{
    Selection_graph test;
    Paneled_box     box{test};
    const std::shared_ptr<Geometry> source = test.get_mesh(*box.solid);
    ASSERT_EQ(test.get_facets(box.door, *source).size(), 1u);

    Geometry_graph_node& hole = test.add("extrude_faces", {{"distance", -3.0f}, {"cut", true}}, {{"geometry", box.solid}, {"selection", &box.door}});
    EXPECT_EQ(test.get_warnings(hole), Texts{});
    EXPECT_EQ(get_notes(test, hole), Texts{fmt::format("Opens through face {} of the input at 2", get_facets_with(*source, "back").at(0))});
    const std::shared_ptr<Geometry>   holed  = test.get_mesh(hole);
    const erhe::geometry::Mesh_report report = get_report(*holed);
    EXPECT_TRUE(report.closed);
    EXPECT_EQ(report.genus.value_or(-1), 1);
    EXPECT_EQ(report.facet_without_area_count, 0u);
    EXPECT_NEAR(report.volume.value_or(0.0), 6.0, 1.0e-5);
    EXPECT_EQ(count_facets(*holed, "door"), 0u); // the floor is outside the solid
    EXPECT_EQ(count_facets(*holed, "side"), 4u);
    EXPECT_EQ(hole.get_output(0).normal_style, erhe::primitive::Normal_style::corner_normals);
    expect_normals_along_axes(*holed);
    const editor::Preview_highlight gone = Preview_access::make(hole);
    EXPECT_EQ(gone.facets, std::vector<GEO::index_t>{}); // and no facet that took its index
    EXPECT_EQ(gone.taken_count, 1u);
    // Without cut it stops short, and says what makes the hole.
    Geometry_graph_node& walls = test.add("extrude_faces", {{"distance", -3.0f}}, {{"geometry", box.solid}, {"selection", &box.door}});
    ASSERT_EQ(test.get_warnings(walls).size(), 1u);
    EXPECT_TRUE(test.get_warnings(walls)[0].ends_with("is reached: the faces stop just short of it. Turn cut on for a hole through the solid")) << test.get_warnings(walls)[0];
    EXPECT_EQ(get_notes(test, walls), Texts{});

    // A pocket that reaches nothing is the mesh without cut, and the text names where it would open.
    Geometry_graph_node& pocket = test.add("extrude_faces", {{"distance", -0.5f}, {"cut", true}}, {{"geometry", box.solid}, {"selection", &box.door}});
    Geometry_graph_node& pit    = test.add("extrude_faces", {{"distance", -0.5f}},                {{"geometry", box.solid}, {"selection", &box.door}});
    EXPECT_EQ(test.get_warnings(pocket), Texts{});
    EXPECT_EQ(get_notes(test, pocket), Texts{fmt::format("Opens through face {} of the input from 2 on", get_facets_with(*source, "back").at(0))});
    EXPECT_EQ(editor::test::get_mesh_content(*test.get_mesh(pocket)), editor::test::get_mesh_content(*test.get_mesh(pit)));
    EXPECT_EQ(Preview_access::make(pocket).facets, test.get_facets(box.door, *source));

    // The whole top: no side face is left and none is warned of; the sides are shorter, and the top is the faces taken.
    Geometry_graph_node& lower = test.add("extrude_faces", {{"distance", -0.5f}, {"cut", true}}, {{"geometry", box.solid}, {"selection", &box.top}});
    EXPECT_EQ(test.get_warnings(lower), Texts{});
    const std::shared_ptr<Geometry> low = test.get_mesh(lower);
    EXPECT_TRUE(get_report(*low).closed);
    EXPECT_EQ(get_report(*low).genus.value_or(-1), 0);
    EXPECT_NEAR(get_report(*low).volume.value_or(0.0), 6.0, 1.0e-5);
    EXPECT_EQ(count_facets(*low, "side"), 0u);
    EXPECT_EQ(count_facets(*low, "top"), count_facets(*source, "top"));
    EXPECT_EQ(low->get_mesh().facets.nb() + 1u, source->get_mesh().facets.nb()); // the strip of the front above the door is gone
    EXPECT_EQ(Preview_access::make(lower).facets, get_facets_with(*low, "top"));
    EXPECT_EQ(test.get_facets(box.top, *low), get_facets_with(*low, "top")); // the next selection
    expect_normals_along_axes(*low);
    for (const GEO::index_t facet : get_facets_with(*low, "top")) {
        for (const GEO::index_t corner : low->get_mesh().facets.corners(facet)) {
            EXPECT_GT(low->get_attributes().corner_normal.get(corner).y, 0.5f) << facet;
            EXPECT_FLOAT_EQ(erhe::geometry::get_pointf(low->get_mesh().vertices, low->get_mesh().facet_corners.vertex(corner)).y, 0.5f) << facet;
        }
    }
    // Faces that move out are as without cut.
    Geometry_graph_node& up    = test.add("extrude_faces", {{"distance", 0.5f}, {"cut", true}}, {{"geometry", box.solid}, {"selection", &box.top}});
    Geometry_graph_node& plain = test.add("extrude_faces", {{"distance", 0.5f}},                {{"geometry", box.solid}, {"selection", &box.top}});
    EXPECT_EQ(test.get_warnings(up), Texts{});
    EXPECT_EQ(get_notes(test, up), Texts{});
    EXPECT_EQ(editor::test::get_mesh_content(*test.get_mesh(up)), editor::test::get_mesh_content(*test.get_mesh(plain)));
}

// E1 and the other causes: no cut gives the mesh and the warnings of the side faces, after the reason.
TEST(Selection_consumers, extrude_with_cut_falls_back_to_side_faces)
{
    Selection_graph test;
    Paneled_box     box{test};
    const auto expect_walls = [&test](Geometry_graph_node& solid, Geometry_graph_node& selection, const std::string_view reason) {
        const Links          links = {{"geometry", &solid}, {"selection", &selection}};
        Geometry_graph_node& cut   = test.add("extrude_faces", {{"distance", -0.5f}, {"cut", true}}, links);
        Geometry_graph_node& walls = test.add("extrude_faces", {{"distance", -0.5f}}, links);
        const Texts          told  = test.get_warnings(cut);
        // Then what the side faces have to say; cut is on already, so the limit does not name it.
        Texts expected = test.get_warnings(walls);
        for (std::string& text : expected) {
            const std::string_view hint = ". Turn cut on for a hole through the solid";
            if (text.ends_with(hint)) {
                text.resize(text.size() - hint.size());
            }
        }
        ASSERT_GE(expected.size(), 1u);
        EXPECT_TRUE(expected.back().ends_with(" side faces lie on the faces beside them or go through them. Inset the faces first")) << expected.back();
        ASSERT_EQ(told.size(), expected.size() + 1u);
        EXPECT_TRUE(told[0].starts_with(reason)) << told[0];
        EXPECT_NE(told[0].find(" of the input: the faces are extruded with side faces. "), std::string::npos) << told[0];
        EXPECT_EQ(Texts(told.begin() + 1, told.end()), expected);
        EXPECT_EQ(cut.get_evaluation_problem(), "");
        EXPECT_EQ(get_notes(test, cut), Texts{});
        const std::shared_ptr<Geometry> a = test.get_mesh(cut);
        const std::shared_ptr<Geometry> b = test.get_mesh(walls);
        ASSERT_EQ(editor::test::get_mesh_content(*a), editor::test::get_mesh_content(*b));
        for (const GEO::index_t corner : a->get_mesh().facet_corners) {
            const GEO::vec3f normal = a->get_attributes().corner_normal.get(corner);
            const GEO::vec3f other  = b->get_attributes().corner_normal.get(corner);
            EXPECT_TRUE((normal.x == other.x) && (normal.y == other.y) && (normal.z == other.z)) << corner;
        }
        EXPECT_EQ(Preview_access::make(cut).facets, Preview_access::make(walls).facets);
    };
    // A box without its bottom has no inside.
    Geometry_graph_node& bottom = test.add("select_tag", {{"tag", "bottom"}});
    Geometry_graph_node& open   = test.add("delete_faces", json::object(), {{"geometry", box.solid}, {"selection", &bottom}});
    expect_walls(open, box.top, "Cut needs a closed mesh, and this one has an open edge or an edge of more than two faces near face ");
    // Two boxes that go through each other are no solid.
    Geometry_graph_node& moved  = test.add("transform", {{"translation", {0.5f, 0.25f, 0.25f}}}, {{"in", box.solid}});
    Geometry_graph_node& both   = test.add("join", json::object(), {{"in", box.solid}, {"in", &moved}});
    expect_walls(both, box.top, "Cut needs a solid whose faces do not go through each other or lie on each other, and these do near face ");

    // The whole top sunk past the bottom would leave nothing.
    Geometry_graph_node& whole = test.add("extrude_faces", {{"distance", -3.0f}, {"cut", true}}, {{"geometry", box.solid}, {"selection", &box.top}});
    ASSERT_EQ(test.get_warnings(whole).size(), 3u);
    EXPECT_EQ(test.get_warnings(whole)[0], "Cut would take the whole solid: the faces are extruded with side faces. Take a shorter distance");
    EXPECT_TRUE(test.get_warnings(whole)[1].ends_with(" of the input is reached: the faces stop just short of it")) << test.get_warnings(whole)[1];
    EXPECT_TRUE(get_report(*test.get_mesh(whole)).closed);
    EXPECT_NEAR(get_report(*test.get_mesh(whole)).volume.value_or(0.0), 0.008, 1.0e-5); // 0.001 of its height is left

    using erhe::geometry::operation::Extrude_cut_state;
    const std::string walls = "the faces are extruded with side faces";
    EXPECT_EQ(editor::describe_cut_fallback(Extrude_cut_state::unsound, 12), "Cut left faces that lie on each other near face 12 of the input: " + walls + ". A distance a little shorter or longer can help");
    EXPECT_EQ(editor::describe_cut_fallback(Extrude_cut_state::unsound, GEO::NO_INDEX), "Cut left faces that lie on each other: " + walls + ". A distance a little shorter or longer can help");
    EXPECT_EQ(editor::describe_cut_fallback(Extrude_cut_state::cut, 1), "");
    EXPECT_EQ(editor::describe_cut_fallback(Extrude_cut_state::none, 1), "");
    for (const Extrude_cut_state state : {Extrude_cut_state::open_source, Extrude_cut_state::too_many_volumes, Extrude_cut_state::nothing_left, Extrude_cut_state::inside_out_source, Extrude_cut_state::crossing_source, Extrude_cut_state::crossing_sweep}) {
        EXPECT_NE(editor::describe_cut_fallback(state, GEO::NO_INDEX).find(walls), std::string::npos) << static_cast<unsigned int>(state);
        EXPECT_EQ(editor::describe_cut_fallback(state, GEO::NO_INDEX).find("near face"), std::string::npos) << static_cast<unsigned int>(state);
    }
}

// A2 and A3: a pocket opens into a tunnel, or into an older pit; the slots, the tags and the nodes that follow.
TEST(Selection_consumers, extrude_with_cut_in_a_chain)
{
    Selection_graph test;
    Paneled_box     box{test};
    Geometry_graph_node& tunnel = test.add("extrude_faces", {{"distance", -3.0f},  {"cut", true}}, {{"geometry", box.solid}, {"selection", &box.door}});
    Geometry_graph_node& pocket = test.add("extrude_faces", {{"distance", -0.75f}, {"cut", true}}, {{"geometry", &tunnel},   {"selection", &box.hatch}});
    EXPECT_EQ(test.get_warnings(pocket), Texts{});
    ASSERT_EQ(get_notes(test, pocket).size(), 1u);
    EXPECT_TRUE(get_notes(test, pocket)[0].starts_with("Opens through face ") && get_notes(test, pocket)[0].ends_with(" of the input at 0.5")) << get_notes(test, pocket)[0];
    const std::shared_ptr<Geometry>   mesh   = test.get_mesh(pocket);
    const erhe::geometry::Mesh_report report = get_report(*mesh);
    EXPECT_TRUE(report.closed);
    EXPECT_EQ(report.genus.value_or(-1), 2);
    EXPECT_EQ(report.facet_without_area_count, 0u);
    EXPECT_NEAR(report.volume.value_or(0.0), 5.5, 1.0e-5);
    EXPECT_EQ(count_facets(*mesh, "hatch"), 0u); // the floor is in the tunnel
    EXPECT_EQ(count_facets(*mesh, "door"), 0u);
    EXPECT_EQ(Preview_access::make(pocket).facets, std::vector<GEO::index_t>{});
    expect_normals_along_axes(*mesh);
    // A piece has the slot of its face, a side face that of the face it stands at.
    std::vector<uint32_t> slots;
    editor::read_kit_facet_slots(mesh->get_mesh(), slots);
    const uint64_t top   = mesh->get_facet_tag_names().get_mask("top");
    const uint64_t front = mesh->get_facet_tag_names().get_mask("front");
    const uint64_t side  = mesh->get_facet_tag_names().get_mask("side");
    for (const GEO::index_t facet : mesh->get_mesh().facets) {
        const uint64_t tags = mesh->get_facet_tags()[facet];
        if ((tags & side) != 0) {
            EXPECT_EQ(tags, side) << facet;
            EXPECT_TRUE((slots[facet] == 2u) || (slots[facet] == 3u)) << facet;
        } else {
            EXPECT_EQ(slots[facet], ((tags & top) != 0) ? 1u : (((tags & front) != 0) ? 3u : 0u)) << facet;
        }
    }
    EXPECT_EQ(std::ranges::count(slots, 2u), 4); // the sides of the pocket
    EXPECT_GE(std::ranges::count(slots, 3u), 4 + 4);

    // The mouth of the pocket, by the tags: four edges, which a bevel takes.
    Geometry_graph_node& walls = test.add("select_tag", {{"tag", "side"}});
    Geometry_graph_node& mouth = test.add("select_between", json::object(), {{"a", &box.top}, {"b", &walls}});
    EXPECT_EQ(test.get_edges(mouth, *mesh).size(), 4u);
    Geometry_graph_node& eased = test.add("bevel_edges", {{"width", 0.05f}}, {{"geometry", &pocket}, {"selection", &mouth}});
    EXPECT_EQ(test.get_warnings(eased), Texts{});
    EXPECT_TRUE(get_report(*test.get_mesh(eased)).closed);
    EXPECT_EQ(get_report(*test.get_mesh(eased)).genus.value_or(-1), 2);
    EXPECT_EQ(count_facets(*test.get_mesh(eased), "bevel"), 4u);
    EXPECT_NEAR(get_report(*test.get_mesh(eased)).volume.value_or(0.0), 5.5 - (4.0 * 0.5 * 0.05 * 0.05), 1.0e-3);

    // Into a pit with side faces: the half of the floor outside the pit stays, and is what the highlight and the tag take.
    Geometry_graph_node& pit  = test.add("extrude_faces", {{"distance", -1.0f}}, {{"geometry", box.solid}, {"selection", &box.door}});
    Geometry_graph_node& into = test.add("extrude_faces", {{"distance", -0.75f}, {"cut", true}}, {{"geometry", &pit}, {"selection", &box.hatch}});
    EXPECT_EQ(test.get_warnings(into), Texts{});
    const std::shared_ptr<Geometry> joined = test.get_mesh(into);
    EXPECT_TRUE(get_report(*joined).closed);
    EXPECT_EQ(get_report(*joined).genus.value_or(-1), 1);
    EXPECT_NEAR(get_report(*joined).volume.value_or(0.0), 6.375, 1.0e-5);
    const std::vector<GEO::index_t> floor = get_facets_with(*joined, "hatch");
    ASSERT_FALSE(floor.empty());
    EXPECT_EQ(Preview_access::make(into).facets, floor);
    EXPECT_EQ(test.get_facets(box.hatch, *joined), floor);
    double area = 0.0;
    for (const GEO::index_t facet : floor) {
        const GEO::Mesh&   m     = joined->get_mesh();
        const GEO::vec3f   first = erhe::geometry::get_pointf(m.vertices, m.facets.vertex(facet, 0));
        for (GEO::index_t i = 2, end = m.facets.nb_vertices(facet); i < end; ++i) { // a convex piece
            const GEO::vec3f a = erhe::geometry::get_pointf(m.vertices, m.facets.vertex(facet, i - 1)) - first;
            const GEO::vec3f b = erhe::geometry::get_pointf(m.vertices, m.facets.vertex(facet, i)) - first;
            area += 0.5 * static_cast<double>(GEO::length(GEO::cross(a, b)));
        }
    }
    EXPECT_NEAR(area, 0.5, 1.0e-5);
}

// The corners that a cut makes show the normals of the face they are in: round where it is round, flat where it is flat.
TEST(Selection_consumers, extrude_with_cut_keeps_the_shown_normals)
{
    Selection_graph test;
    const auto get_point = [](const Geometry& mesh, const GEO::index_t corner) -> GEO::vec3f {
        return erhe::geometry::get_pointf(mesh.get_mesh().vertices, mesh.get_mesh().facet_corners.vertex(corner));
    };
    // A hole straight down through a sphere: the faces of the lower half are cut.
    Geometry_graph_node& sphere = test.add("mesh_sphere", {{"radius", 1.0f}, {"slices", 16}, {"stacks", 8}});
    Geometry_graph_node& cap    = test.add("select_normal", {{"direction", {0.0f, 1.0f, 0.0f}}, {"tolerance", 30.0f}});
    Geometry_graph_node& bored  = test.add("extrude_faces", {{"distance", 3.0f}, {"mode", "vector"}, {"direction", {0.0f, -1.0f, 0.0f}}, {"cut", true}}, {{"geometry", &sphere}, {"selection", &cap}});
    EXPECT_EQ(test.get_warnings(bored), Texts{});
    const std::shared_ptr<Geometry> ball = test.get_mesh(bored);
    EXPECT_TRUE(get_report(*ball).closed);
    EXPECT_EQ(get_report(*ball).genus.value_or(-1), 1);
    EXPECT_GT(ball->get_mesh().vertices.nb(), test.get_mesh(sphere)->get_mesh().vertices.nb() - 20u); // with the corners of the lower rim
    const uint64_t side = ball->get_facet_tag_names().get_mask("side");
    std::size_t    round_count = 0;
    for (const GEO::index_t facet : ball->get_mesh().facets) {
        if ((ball->get_facet_tags()[facet] & side) != 0) {
            continue;
        }
        for (const GEO::index_t corner : ball->get_mesh().facets.corners(facet)) {
            const GEO::vec3f normal = ball->get_attributes().corner_normal.get(corner);
            EXPECT_NEAR(GEO::length(normal), 1.0f, 1.0e-5f) << facet;
            EXPECT_GT(GEO::dot(normal, GEO::normalize(get_point(*ball, corner))), 0.999f) << facet;
            ++round_count;
        }
    }
    EXPECT_GT(round_count, 100u);

    // A cylinder, round at its side and flat at its ends: the top sunk, and a leaning hole from the top out of the side.
    Geometry_graph_node& circle   = test.add("region_circle",  {{"radius", 1.0f}, {"chord_error", 0.01f}});
    Geometry_graph_node& solid    = test.add("extrude_region", {{"axis", "y"}, {"front", 2.0f}, {"back", 0.0f}}, {{"region", &circle}});
    Geometry_graph_node& cylinder = test.add("part_to_geometry", json::object(), {{"part", &solid}});
    Geometry_graph_node& top      = test.add("select_tag");
    Geometry_graph_node& rim      = test.add("inset_faces", {{"thickness", 0.5f}}, {{"geometry", &cylinder}, {"selection", &top}});
    Geometry_graph_node& panel    = test.add("select_combine", {{"operation", "without"}}, {{"a", &top}, {"b", &test.add("select_tag", {{"tag", "rim"}})}});
    Geometry_graph_node& lower    = test.add("extrude_faces", {{"distance", -0.5f}, {"cut", true}}, {{"geometry", &cylinder}, {"selection", &top}});
    Geometry_graph_node& leaning  = test.add("extrude_faces", {{"distance", 4.0f}, {"mode", "vector"}, {"direction", {1.0f, -1.0f, 0.0f}}, {"cut", true}}, {{"geometry", &rim}, {"selection", &panel}});
    const double volume = get_report(*test.get_mesh(cylinder)).volume.value_or(0.0);
    EXPECT_EQ(test.get_warnings(lower), Texts{});
    EXPECT_EQ(test.get_warnings(leaning), Texts{});
    EXPECT_NEAR(get_report(*test.get_mesh(lower)).volume.value_or(0.0), 0.75 * volume, 1.0e-4);
    EXPECT_EQ(test.get_mesh(lower)->get_mesh().facets.nb(), test.get_mesh(cylinder)->get_mesh().facets.nb());
    EXPECT_EQ(get_report(*test.get_mesh(leaning)).genus.value_or(-1), 1);
    for (Geometry_graph_node* const node : {&lower, &leaning}) {
        const std::shared_ptr<Geometry> mesh = test.get_mesh(*node);
        EXPECT_TRUE(get_report(*mesh).closed);
        const uint64_t cap_mask = mesh->get_facet_tag_names().get_mask("cap");
        std::size_t    side_count = 0;
        for (const GEO::index_t facet : mesh->get_mesh().facets) {
            const GEO::vec3f facet_normal = GEO::normalize(erhe::geometry::mesh_facet_normalf(mesh->get_mesh(), facet));
            const GEO::vec3f center       = erhe::geometry::mesh_facet_centerf(mesh->get_mesh(), facet);
            const bool       is_cap       = (mesh->get_facet_tags()[facet] & cap_mask) != 0;
            // A piece of the round side: its plane stands at the radius.
            const bool       is_round     = !is_cap && (std::abs(facet_normal.y) < 1.0e-4f) && (((facet_normal.x * center.x) + (facet_normal.z * center.z)) > 0.95f);
            for (const GEO::index_t corner : mesh->get_mesh().facets.corners(facet)) {
                const GEO::vec3f normal = mesh->get_attributes().corner_normal.get(corner);
                const GEO::vec3f point  = get_point(*mesh, corner);
                EXPECT_NEAR(GEO::length(normal), 1.0f, 1.0e-5f) << facet;
                if (is_cap) {
                    EXPECT_NEAR(std::abs(normal.y), 1.0f, 1.0e-5f) << facet;
                } else if (is_round) {
                    EXPECT_GT(GEO::dot(normal, GEO::normalize(GEO::vec3f{point.x, 0.0f, point.z})), 0.9995f) << facet;
                    ++side_count;
                } else {
                    EXPECT_GT(GEO::dot(normal, facet_normal), 0.9999f) << facet; // a side face of the hole
                }
            }
        }
        EXPECT_GT(side_count, 40u);
    }
}

// The faces inside the rims are highlighted where a weld at the limit put them: the narrow faces of a box of 3 x 2 x 1
// are used up at 0.5, and the two wide ones after them have new numbers.
TEST(Selection_consumers, highlight_of_an_inset_that_is_limited)
{
    Selection_graph      test;
    Geometry_graph_node& box   = test.add("mesh_box", {{"size", {3.0f, 2.0f, 1.0f}}, {"subdivisions", {0, 0, 0}}});
    Geometry_graph_node& all   = test.add("select_all");
    Geometry_graph_node& inset = test.add("inset_faces", {{"thickness", 0.6f}, {"mode", "individual"}}, {{"geometry", &box}, {"selection", &all}});
    ASSERT_EQ(test.get_warnings(inset).size(), 1u);
    EXPECT_TRUE(test.get_warnings(inset)[0].starts_with("The thickness 0.6 is limited to 0.5")) << test.get_warnings(inset)[0];
    const std::shared_ptr<Geometry> mesh = test.get_mesh(inset);
    std::vector<GEO::index_t>       inner; // 2 x 1 in the middle of the faces of 3 x 2
    for (const GEO::index_t facet : mesh->get_mesh().facets) {
        bool is_inner = true;
        for (const GEO::index_t corner : mesh->get_mesh().facets.corners(facet)) {
            const GEO::vec3f p = erhe::geometry::get_pointf(mesh->get_mesh().vertices, mesh->get_mesh().facet_corners.vertex(corner));
            is_inner = is_inner && (std::abs(p.x) < 1.001f) && (std::abs(p.y) < 0.501f) && (std::abs(std::abs(p.z) - 0.5f) < 0.001f);
        }
        if (is_inner) {
            inner.push_back(facet);
        }
    }
    ASSERT_EQ(inner.size(), 2u);
    const editor::Preview_highlight highlight = Preview_access::make(inset);
    EXPECT_EQ(highlight.facets, inner);
    EXPECT_EQ(highlight.taken_count, 6u);
    EXPECT_NE(highlight.facets, (std::vector<GEO::index_t>{0, 1, 2, 3, 4, 5})); // the numbers of the faces taken
}

TEST(Selection_consumers, set_material)
{
    Selection_graph      test;
    Geometry_graph_node& box    = test.add("mesh_box", {{"subdivisions", {0, 0, 0}}});
    Geometry_graph_node& top    = test.add("select_tag");
    Geometry_graph_node& bottom = test.add("select_tag", {{"tag", "bottom"}});
    Geometry_graph_node& first  = test.add("set_material", {{"slot", 2}}, {{"geometry", &box}, {"selection", &top}});
    Geometry_graph_node& second = test.add("set_material", {{"slot", 1}}, {{"geometry", &first}, {"selection", &bottom}});
    EXPECT_EQ(test.get_warnings(second), Texts{});
    const auto count_slot = [](const GEO::Mesh& mesh, const uint32_t slot) {
        std::vector<uint32_t> slots;
        editor::read_kit_facet_slots(mesh, slots);
        return std::ranges::count(slots, slot);
    };
    const GEO::Mesh& mesh = test.get_mesh(second)->get_mesh();
    EXPECT_EQ(count_slot(mesh, 2), 1);
    EXPECT_EQ(count_slot(mesh, 1), 1);
    EXPECT_EQ(count_slot(mesh, 0), 4);
    EXPECT_FALSE(test.get_mesh(box)->get_mesh().facets.attributes().is_defined(editor::c_kit_slot_attribute)); // the source stays
    EXPECT_EQ(second.get_output(0).normal_style, box.get_output(0).normal_style);

    // Geometry Part takes them, also through an extrusion, whose walls have the slot of their face.
    Geometry_graph_node& higher = test.add("extrude_faces", json::object(), {{"geometry", &second}, {"selection", &top}});
    EXPECT_EQ(count_slot(test.get_mesh(higher)->get_mesh(), 2), 5);
    Geometry_graph_node& part   = test.add("geometry_part", {{"slots", "of_facets"}}, {{"geometry", &higher}});
    Geometry_graph_node& again  = test.add("part_to_geometry", json::object(), {{"part", &part}});
    EXPECT_EQ(count_slot(test.get_mesh(again)->get_mesh(), 2), 5);
    EXPECT_EQ(part.get_output(0).get_part()->get_slot_count(), 3u);

    // Nodes that keep the faces keep the slots; a bevel makes a new mesh without.
    Geometry_graph_node& moved  = test.add("transform", {{"translation", {3.0f, 0.0f, 0.0f}}}, {{"in", &second}});
    Geometry_graph_node& joined = test.add("join",      json::object(), {{"in", &box}, {"in", &moved}});
    Geometry_graph_node& named  = test.add("tag_faces", json::object(), {{"geometry", &joined}});
    Geometry_graph_node& sharp  = test.add("set_crease", json::object(), {{"geometry", &named}});
    Geometry_graph_node& mapped = test.add("kit_map",   json::object(), {{"in", &sharp}});
    Geometry_graph_node& copies = test.add("repeat",    {{"count", 2}}, {{"in", &mapped}});
    for (Geometry_graph_node* const node : {&moved, &joined, &named, &sharp, &mapped}) {
        EXPECT_EQ(count_slot(test.get_mesh(*node)->get_mesh(), 2), 1) << node->get_name();
        EXPECT_EQ(count_slot(test.get_mesh(*node)->get_mesh(), 1), 1) << node->get_name();
    }
    EXPECT_EQ(count_slot(test.get_mesh(test.add("realize", json::object(), {{"instances", &copies}}))->get_mesh(), 2), 2);
    Geometry_graph_node& bevel = test.add("bevel_edges", json::object(), {{"geometry", &second}, {"selection", &top}});
    EXPECT_EQ(count_slot(test.get_mesh(bevel)->get_mesh(), 2), 0);
}

TEST(Selection_consumers, set_crease)
{
    Selection_graph      test;
    Geometry_graph_node& box    = test.add("mesh_box", {{"subdivisions", {0, 0, 0}}});
    Geometry_graph_node& top    = test.add("select_tag");
    Geometry_graph_node& crease = test.add("set_crease", {{"sharpness", 10.0f}}, {{"geometry", &box}, {"selection", &top}});
    EXPECT_EQ(test.get_warnings(crease), Texts{});
    const auto count_creases = [](const Geometry& geometry) {
        std::size_t count = 0;
        for (const GEO::index_t edge : geometry.get_mesh().edges) {
            count += geometry.get_attributes().edge_sharpness.has(edge) ? 1 : 0;
        }
        return count;
    };
    EXPECT_EQ(count_creases(*test.get_mesh(crease)), 4u);
    EXPECT_EQ(count_creases(*test.get_mesh(box)), 0u); // the source stays

    // The rim of the top stays at its height after a subdivision, and the box without creases rounds there.
    const auto get_highest = [&test](Geometry_graph_node& source) {
        const std::shared_ptr<Geometry> round = test.get_mesh(test.add("subdivide", {{"iterations", 3}}, {{"in", &source}}));
        EXPECT_TRUE(get_report(*round).closed);
        float highest = -1000.0f;
        for (const GEO::index_t vertex : round->get_mesh().vertices) {
            highest = std::max(highest, erhe::geometry::get_pointf(round->get_mesh().vertices, vertex).y);
        }
        return std::pair{highest, get_report(*round).volume.value_or(0.0)};
    };
    EXPECT_NEAR(get_highest(crease).first, 0.5f, 1.0e-5f);
    EXPECT_LT(get_highest(box).first, 0.45f);
    EXPECT_GT(get_highest(crease).second, get_highest(box).second);
    Geometry_graph_node& every = test.add("set_crease", {{"sharpness", 10.0f}}, {{"geometry", &box}});
    EXPECT_NEAR(get_highest(every).second, 1.0, 1.0e-5); // still the box

    // 0 takes them away.
    Geometry_graph_node& none = test.add("set_crease", {{"sharpness", 0.0f}}, {{"geometry", &crease}, {"selection", &top}});
    EXPECT_EQ(count_creases(*test.get_mesh(none)), 0u);
    EXPECT_EQ(get_highest(none), get_highest(box));
}

// What the preview of each node highlights. The faces a node keeps have their old index in its result.
TEST(Selection_consumers, highlight_of_the_preview)
{
    Selection_graph      test;
    Geometry_graph_node& box    = test.add("mesh_box");
    Geometry_graph_node& top    = test.add("select_tag");
    const std::shared_ptr<Geometry> source = test.get_mesh(box);
    const std::vector<GEO::index_t> facets = test.get_facets(top, *source);
    for (const char* const type : {"tag_faces", "inset_faces", "extrude_faces", "set_material"}) {
        for (const json& parameters : {json::object(), json{{"mode", "individual"}}}) {
            if (parameters.contains("mode") && (std::string_view{type} != "inset_faces") && (std::string_view{type} != "extrude_faces")) {
                continue;
            }
            Geometry_graph_node&            node      = test.add(type, parameters, {{"geometry", &box}, {"selection", &top}});
            const std::shared_ptr<Geometry> result    = test.get_mesh(node);
            EXPECT_FALSE(node.get_preview_elements()); // evaluated hidden; taken anew for the preview
            const editor::Preview_highlight highlight = Preview_access::make(node);
            EXPECT_EQ(highlight.facets, facets) << type;
            EXPECT_TRUE(highlight.edges.empty()) << type;
            EXPECT_EQ(highlight.taken_count, facets.size());
            const uint64_t mask = result->get_facet_tag_names().get_mask("top") | result->get_facet_tag_names().get_mask("rim");
            for (const GEO::index_t facet : facets) {
                EXPECT_EQ(result->get_facet_tags()[facet] & mask, result->get_facet_tag_names().get_mask("top")) << type;
            }
        }
    }
    const std::vector<Selection_edge> edges = test.get_edges(top, *source);
    for (const char* const type : {"bevel_edges", "set_crease"}) {
        Geometry_graph_node& node = test.add(type, json::object(), {{"geometry", &box}, {"selection", &top}});
        static_cast<void>(test.get_mesh(node));
        const editor::Preview_highlight highlight = Preview_access::make(node);
        EXPECT_EQ(highlight.edges, edges) << type;
        EXPECT_EQ(highlight.edge_geometry, source);
        EXPECT_TRUE(highlight.facets.empty());
    }
    // Where the faces are gone: their outline.
    Geometry_graph_node& deleted = test.add("delete_faces", json::object(), {{"geometry", &box}, {"selection", &top}});
    static_cast<void>(test.get_mesh(deleted));
    EXPECT_EQ(Preview_access::make(deleted).edges, test.get_edges(test.add("select_outline", json::object(), {{"a", &top}}), *source));
    EXPECT_EQ(Preview_access::make(deleted).taken_count, facets.size());
    // All without a selection, and nothing with an empty one, have no highlight.
    for (const Links& links : {Links{{"geometry", &box}}, Links{{"geometry", &box}, {"selection", &test.add("select_tag", {{"tag", "lid"}})}}}) {
        Geometry_graph_node& node = test.add("extrude_faces", json::object(), links);
        static_cast<void>(test.get_mesh(node));
        const editor::Preview_highlight highlight = Preview_access::make(node);
        EXPECT_TRUE(highlight.facets.empty() && highlight.edges.empty());
        EXPECT_EQ(highlight.taken_count, 0u);
    }

    const std::shared_ptr<Geometry> bars = editor::make_edge_bars(*source, edges);
    ASSERT_TRUE(bars);
    EXPECT_EQ(bars->get_mesh().facets.nb(), 6 * edges.size());
    bars->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    EXPECT_TRUE(get_report(*bars).closed);
    EXPECT_GT(get_report(*bars).volume.value_or(0.0), 0.0); // the sides look outward
    EXPECT_FALSE(editor::make_edge_bars(*source, {}));
    const std::shared_ptr<Geometry> tinted = editor::make_tinted_geometry(*source, facets);
    for (const GEO::index_t facet : source->get_mesh().facets) {
        EXPECT_EQ(tinted->get_attributes().corner_color_0.has(tinted->get_mesh().facets.corners_begin(facet)), std::ranges::find(facets, facet) != facets.end());
    }
    EXPECT_FALSE(source->get_attributes().corner_color_0.has(0));
}

TEST(Selection_consumers, an_empty_selection_gives_the_input_on)
{
    Selection_graph      test;
    Geometry_graph_node& box = test.add("mesh_box");
    Geometry_graph_node& lid = test.add("select_tag", {{"tag", "lid"}});
    for (const char* const type : {"bevel_edges", "inset_faces", "delete_faces", "extrude_faces", "set_material", "set_crease"}) {
        Geometry_graph_node& node = test.add(type, json::object(), {{"geometry", &box}, {"selection", &lid}});
        EXPECT_EQ(test.get_mesh(node), test.get_mesh(box)) << type;
        const Texts warnings = test.get_warnings(node);
        ASSERT_EQ(warnings.size(), 2u) << type;
        EXPECT_EQ(warnings[0], "No face has the tag 'lid'");
    }
}

TEST(Selection_consumers, wrong_values_are_refused)
{
    Selection_graph      test;
    Geometry_graph_node& box  = test.add("mesh_box");
    const auto refuse_parameter = [](const char* const type, const json& parameters) {
        return editor::make_geometry_graph_node(editor::test::get_empty_context(), type)->refuse_parameters(parameters);
    };
    EXPECT_EQ(refuse_parameter("bevel_edges",  {{"width", 0.0f}}),       "The width is 0; it takes more than 0");
    EXPECT_EQ(refuse_parameter("bevel_edges",  {{"segments", 33}}),      "The segments are 33; they take 1 to 32");
    EXPECT_EQ(refuse_parameter("bevel_edges",  {{"profile", 1.5f}}),     "The profile is 1.5; it takes 0 to 1");
    EXPECT_NE(refuse_parameter("bevel_edges",  {{"width_type", "deep"}}), "");
    EXPECT_EQ(refuse_parameter("inset_faces",  {{"thickness", -1.0f}}),  "The thickness is -1; it takes 0 or more");
    EXPECT_NE(refuse_parameter("inset_faces",  {{"thickness", 0.0f}}),   "");
    EXPECT_NE(refuse_parameter("inset_faces",  {{"mode", "both"}}),      "");
    EXPECT_NE(refuse_parameter("delete_faces", {{"mode", "faces"}}),     "");
    EXPECT_EQ(refuse_parameter("extrude_faces", {{"distance", 0.0f}}),   "The distance is 0, which makes side faces without area");
    EXPECT_NE(refuse_parameter("extrude_faces", {{"mode", "both"}}),     "");
    EXPECT_EQ(refuse_parameter("extrude_faces", {{"mode", "vector"}, {"direction", {0.0f, 0.0f, 0.0f}}}), "The direction is 0, 0, 0, which is no direction");
    EXPECT_EQ(refuse_parameter("extrude_faces", {{"direction", {0.0f, 0.0f, 0.0f}}}), ""); // not used
    EXPECT_EQ(refuse_parameter("extrude_faces", {{"cut", true}}), "");
    EXPECT_NE(refuse_parameter("extrude_faces", {{"cut", 1}}), "");
    EXPECT_NE(refuse_parameter("extrude_faces", {{"cut", "yes"}}), "");
    EXPECT_NE(refuse_parameter("set_material", {{"slot", 16}}),          "");
    EXPECT_NE(refuse_parameter("set_material", {{"slot", -1}}),          "");
    EXPECT_EQ(refuse_parameter("set_crease",   {{"sharpness", -1.0f}}),  "The sharpness is -1; it takes 0 to 100");

    // Of a link, also with a selection that takes nothing.
    Geometry_graph_node& negative = test.add("float", {{"value", -1.0f}});
    for (const auto& [type, pin, reason] : {
        std::tuple{"bevel_edges", "width",     "The width is -1; it takes more than 0"},
        std::tuple{"bevel_edges", "profile",   "The profile is -1; it takes 0 to 1"},
        std::tuple{"inset_faces", "thickness", "The thickness is -1; it takes 0 or more"},
        std::tuple{"set_crease",  "sharpness", "The sharpness is -1; it takes 0 to 100"}
    }) {
        Geometry_graph_node& node = test.add(type, json::object(), {{"geometry", &box}, {"selection", &test.add("select_tag", {{"tag", "lid"}})}, {pin, &negative}});
        EXPECT_EQ(test.get_warnings(node), Texts{reason});
        EXPECT_EQ(node.get_evaluation_problem(), reason);
        EXPECT_FALSE(node.get_output(0).has_value());
    }
    Geometry_graph_node& slot = test.add("set_material", json::object(), {{"geometry", &box}, {"slot", &test.add("integer", {{"value", 16}})}});
    EXPECT_EQ(test.get_warnings(slot), Texts{"The slot is 16; it takes 0 to 15"});
    EXPECT_FALSE(slot.get_output(0).has_value());
}

TEST(Selection_consumers, equal_meshes_on_every_thread)
{
    const auto make_meshes = []() -> std::vector<editor::test::Mesh_content> {
        Selection_graph      test;
        Geometry_graph_node& plate = test.add_plate();
        Geometry_graph_node& top   = test.add("select_tag");
        return {
            editor::test::get_mesh_content(*test.get_mesh(test.add("bevel_edges",  {{"width", 0.02f}, {"segments", 2}}, {{"geometry", &plate}, {"selection", &top}}))),
            editor::test::get_mesh_content(*test.get_mesh(test.add("inset_faces",  {{"depth", -0.05f}, {"thickness", 0.02f}}, {{"geometry", &plate}, {"selection", &top}}))),
            editor::test::get_mesh_content(*test.get_mesh(test.add("delete_faces", json::object(), {{"geometry", &plate}, {"selection", &top}}))),
            editor::test::get_mesh_content(*test.get_mesh(test.add("extrude_faces", {{"distance", 0.1f}}, {{"geometry", &plate}, {"selection", &top}, {"selection", &test.add("select_tag", {{"tag", "side"}})}})))
        };
    };
    const std::vector<editor::test::Mesh_content>        expected = make_meshes();
    std::vector<std::vector<editor::test::Mesh_content>> results(8);
    std::vector<std::thread>                             threads;
    for (std::vector<editor::test::Mesh_content>& result : results) {
        threads.emplace_back([&result, &make_meshes]() { result = make_meshes(); });
    }
    for (std::thread& thread : threads) {
        thread.join();
    }
    for (const std::vector<editor::test::Mesh_content>& result : results) {
        EXPECT_EQ(result, expected);
    }
}

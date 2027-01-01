#include "geometry_graph/test/group_instance.hpp"

#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"

#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_graph/pin.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Facet tags from their sources through the graph (doc/editor/geometry_nodes.md "Facet tags").
namespace {

using editor::Geometry_graph_node;
using erhe::geometry::Geometry;
using json  = nlohmann::json;
using Names = std::set<std::string>;

class Tag_graph
{
public:
    ~Tag_graph() noexcept
    {
        for (const std::shared_ptr<Geometry_graph_node>& node : m_nodes) {
            graph.unregister_node(node.get());
        }
    }

    auto add(const std::string& type, const json& parameters = json::object(), const std::vector<std::pair<const char*, Geometry_graph_node*>>& links = {}) -> Geometry_graph_node&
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
    // A node whose first input is the mesh of source.
    auto follow(Geometry_graph_node& source, const std::string& type, const json& parameters = json::object()) -> Geometry_graph_node&
    {
        Geometry_graph_node& node = add(type, parameters);
        EXPECT_NE(graph.connect(&source.get_output_pins().at(0), &node.get_input_pins().at(0)), nullptr) << type;
        return node;
    }
    auto get_mesh(Geometry_graph_node& node) -> std::shared_ptr<Geometry>
    {
        graph.evaluate();
        EXPECT_EQ(node.get_warnings(), std::vector<std::string>{}) << node.get_name();
        EXPECT_TRUE(node.get_output(0).get_geometry()) << node.get_name();
        return node.get_output(0).get_geometry();
    }
    auto get_part_mesh(Geometry_graph_node& part) -> std::shared_ptr<Geometry>
    {
        return get_mesh(add("part_to_geometry", json::object(), {{"part", &part}}));
    }
    // Two boxes side by side, which meet at x: `left` from x - 1 and 1 high, `right` to x + 1 and 2 high with a `bore`.
    auto add_region(const float x) -> Geometry_graph_node&
    {
        const auto add_moved = [this](Geometry_graph_node& region, const float at) -> Geometry_graph_node& { return add("region_transform", {{"x", at}}, {{"region", &region}}); };
        Geometry_graph_node& left  = add_moved(add("region_rectangle", {{"size_x", 1.0f}, {"size_y", 1.0f}, {"edge_name", "left"}}),  x - 0.5f);
        Geometry_graph_node& right = add_moved(add("region_rectangle", {{"size_x", 1.0f}, {"size_y", 2.0f}, {"edge_name", "right"}}), x + 0.5f);
        Geometry_graph_node& bore  = add_moved(add("region_circle",    {{"radius", 0.25f}, {"edge_name", "bore"}}),                   x + 0.5f);
        Geometry_graph_node& both  = add("region_boolean", {{"operation", "union"}}, {{"a", &left}, {"b", &right}});
        return add("region_boolean", {{"operation", "difference"}}, {{"a", &both}, {"b", &bore}});
    }

    editor::Geometry_graph graph;

private:
    std::vector<std::shared_ptr<Geometry_graph_node>> m_nodes;
};

[[nodiscard]] auto get_names(const Geometry& geometry, const GEO::index_t facet) -> Names
{
    Names names;
    for (const std::string& name : geometry.get_facet_tag_names().get_names()) {
        if (!geometry.get_facet_tags().empty() && ((geometry.get_facet_tags()[facet] & geometry.get_facet_tag_names().get_mask(name)) != 0)) {
            names.insert(name);
        }
    }
    return names;
}

[[nodiscard]] auto count_facets(const Geometry& geometry, const char* const name) -> std::size_t
{
    std::size_t count = 0;
    for (const GEO::index_t facet : geometry.get_mesh().facets) {
        count += get_names(geometry, facet).contains(name) ? 1 : 0;
    }
    return count;
}

// Every facet has the names that expected gives for its points.
void expect_names(const Geometry& geometry, const std::function<Names(const std::vector<GEO::vec3f>&)>& expected, const Names& all)
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    Names            seen;
    for (const GEO::index_t facet : mesh.facets) {
        std::vector<GEO::vec3f> points;
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            points.push_back(erhe::geometry::get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner)));
        }
        const Names names = expected(points);
        EXPECT_EQ(get_names(geometry, facet), names) << facet;
        seen.insert(names.begin(), names.end());
    }
    EXPECT_EQ(seen, all);
}

// The names of a side of the solid of add_region(x), from its points in the plane of the region.
[[nodiscard]] auto get_side_names(const float x, const std::vector<GEO::vec2f>& points) -> Names
{
    const auto are_all = [&points](const auto& predicate) { return std::ranges::all_of(points, predicate); };
    if (are_all([x](const GEO::vec2f p) { return std::hypot(p.x - x - 0.5f, p.y) < 0.251f; })) {
        return {"bore", "hole"};
    }
    return are_all([x](const GEO::vec2f p) { return (p.x < x + 0.001f) && (std::abs(p.y) < 0.501f); }) ? Names{"left", "side"} : Names{"right", "side"};
}

} // anonymous namespace

TEST(Facet_tag_nodes, solids_of_a_region)
{
    Tag_graph            test;
    Geometry_graph_node& region = test.add_region(0.0f);
    for (const int axis : {0, 1, 2}) {
        for (const auto& [front, back] : {std::pair{0.25f, -0.5f}, std::pair{-0.5f, 0.25f}}) {
            const json                      parameters{{"axis", std::array{"x", "y", "z"}[static_cast<std::size_t>(axis)]}, {"front", front}, {"back", back}};
            const std::shared_ptr<Geometry> mesh = test.get_part_mesh(test.add("extrude_region", parameters, {{"region", &region}}));
            const auto                      is_at = [axis](const std::vector<GEO::vec3f>& points, const float height) {
                return std::ranges::all_of(points, [axis, height](const GEO::vec3f p) { return std::abs(p[static_cast<GEO::index_t>(axis)] - height) < 1.0e-5f; });
            };
            std::size_t ends  = 0;
            std::size_t holes = 0;
            for (const GEO::index_t facet : mesh->get_mesh().facets) {
                std::vector<GEO::vec3f> points;
                for (const GEO::index_t corner : mesh->get_mesh().facets.corners(facet)) {
                    points.push_back(erhe::geometry::get_pointf(mesh->get_mesh().vertices, mesh->get_mesh().facet_corners.vertex(corner)));
                }
                const Names names    = get_names(*mesh, facet);
                const bool  is_front = is_at(points, front);
                const bool  is_back  = is_at(points, back);
                if (is_front || is_back) {
                    Names expected{"cap", is_front ? "front" : "back"};
                    if (axis == 1) {
                        expected.insert((is_front == (front > back)) ? "top" : "bottom");
                    }
                    EXPECT_EQ(names, expected);
                    ++ends;
                } else if (axis == 2) {
                    std::vector<GEO::vec2f> flat;
                    for (const GEO::vec3f& p : points) {
                        flat.push_back(GEO::vec2f{p.x, p.y});
                    }
                    EXPECT_EQ(names, get_side_names(0.0f, flat));
                }
                holes += (names == Names{"bore", "hole"}) ? 1 : 0;
            }
            EXPECT_GT(ends, 2u);
            EXPECT_GT(holes, 8u);
            EXPECT_EQ(ends + holes + count_facets(*mesh, "side"), mesh->get_mesh().facets.nb());
        }
    }
    const std::shared_ptr<Geometry> swept = test.get_part_mesh(
        test.add("sweep", {{"side", {1.0f, 0.0f, 0.0f}}, {"up", {0.0f, 1.0f, 0.0f}}}, {{"centers", &test.add("formula_points", {{"rows", {"0; 0; i"}}, {"count", 4}})}, {"region", &region}})
    );
    expect_names(*swept, [](const std::vector<GEO::vec3f>& points) -> Names {
        if (std::ranges::all_of(points, [](const GEO::vec3f p) { return p.z < 0.001f; })) { return {"cap", "start"}; }
        if (std::ranges::all_of(points, [](const GEO::vec3f p) { return p.z > 2.999f; })) { return {"cap", "end"}; }
        std::vector<GEO::vec2f> flat;
        for (const GEO::vec3f& p : points) {
            flat.push_back(GEO::vec2f{p.x, p.y});
        }
        return get_side_names(0.0f, flat);
    }, {"bore", "cap", "end", "hole", "left", "right", "side", "start"});
}

TEST(Facet_tag_nodes, lathes_of_a_region)
{
    Tag_graph test;
    for (const float x : {1.0f, 2.0f}) { // on the axis, and off it
        const std::shared_ptr<Geometry> mesh = test.get_part_mesh(test.add("lathe", {{"segments", 24}}, {{"region", &test.add_region(x)}}));
        expect_names(*mesh, [x](const std::vector<GEO::vec3f>& points) -> Names {
            std::vector<GEO::vec2f> flat;
            for (const GEO::vec3f& p : points) {
                flat.push_back(GEO::vec2f{std::hypot(p.x, p.z), p.y});
            }
            return get_side_names(x, flat);
        }, {"bore", "hole", "left", "right", "side"});
    }
    // A cone, whose point is a facet for each segment, on a cylinder.
    Geometry_graph_node& cone = test.add("region_from_profile", {{"edge_name", "cone"}}, {{"profile", &test.add("profile", {{"rows", {{0.0f, 0.0f}, {1.0f, 0.0f}, {0.0f, 1.0f}}}})}});
    Geometry_graph_node& base = test.add("region_from_profile", {{"edge_name", "base"}}, {{"profile", &test.add("profile", {{"rows", {{0.0f, -1.0f}, {1.0f, -1.0f}, {1.0f, 0.0f}, {0.0f, 0.0f}}}})}});
    Geometry_graph_node& both = test.add("region_boolean", {{"operation", "union"}}, {{"a", &cone}, {"b", &base}});
    const std::shared_ptr<Geometry> mesh = test.get_part_mesh(test.add("lathe", {{"segments", 24}}, {{"region", &both}}));
    expect_names(*mesh, [](const std::vector<GEO::vec3f>& points) -> Names {
        return {"side", std::ranges::all_of(points, [](const GEO::vec3f p) { return p.y > -0.001f; }) ? "cone" : "base"};
    }, {"base", "cone", "side"});
}

TEST(Facet_tag_nodes, extrusion_of_a_region_to_a_point)
{
    Tag_graph            test;
    Geometry_graph_node& plate = test.add("region_rectangle", {{"edge_name", "rim"}});
    const std::shared_ptr<Geometry> pyramid = test.get_part_mesh(test.add("extrusion", {{"end", "point"}, {"front", 0.0f}, {"back", -3.0f}}, {{"region", &plate}}));
    expect_names(*pyramid, [](const std::vector<GEO::vec3f>& points) -> Names {
        return std::ranges::all_of(points, [](const GEO::vec3f p) { return p.z > -0.001f; }) ? Names{"cap", "front"} : Names{"rim", "side"};
    }, {"cap", "front", "rim", "side"});
    EXPECT_EQ(count_facets(*test.get_part_mesh(test.add("extrusion", {{"front", 1.0f}, {"back", 0.0f}}, {{"region", &plate}})), "rim"), 4u);

    // Parts that are no solids of a region have none.
    for (const char* const type : {"box", "prism"}) {
        const std::shared_ptr<Geometry> mesh = test.get_part_mesh(test.add(type));
        EXPECT_FALSE(mesh->has_facet_tags()) << type;
        EXPECT_FALSE(mesh->get_mesh().facets.attributes().is_defined(erhe::geometry::c_facet_tags_attribute)) << type;
    }
}

TEST(Facet_tag_nodes, the_sides_of_a_box_go_through_a_graph)
{
    Tag_graph            test;
    Geometry_graph_node& box    = test.add("mesh_box", {{"size", {2.0f, 2.0f, 2.0f}}});
    Geometry_graph_node& fine   = test.follow(box, "subdivide");
    Geometry_graph_node& cutter = test.follow(test.add("mesh_box", {{"size", {0.5f, 4.0f, 0.5f}}}), "tag_faces", {{"tag", "cutter"}});
    Geometry_graph_node& cut    = test.add("mesh_boolean", {{"operation", 2}});
    ASSERT_NE(test.graph.connect(&box   .get_output_pins().at(0), &cut.get_input_pins().at(0)), nullptr);
    ASSERT_NE(test.graph.connect(&cutter.get_output_pins().at(0), &cut.get_input_pins().at(1)), nullptr);
    Geometry_graph_node& moved  = test.follow(cut,   "transform", {{"translation", {0.0f, 5.0f, 0.0f}}});
    Geometry_graph_node& flat   = test.follow(moved, "triangulate");
    Geometry_graph_node& part   = test.follow(flat,  "geometry_part");
    Geometry_graph_node& joined = test.follow(flat,  "join");
    ASSERT_NE(test.graph.connect(&test.add("mesh_sphere").get_output_pins().at(0), &joined.get_input_pins().at(0)), nullptr);
    for (const char* const name : {"top", "bottom", "right", "left", "front", "back"}) {
        EXPECT_EQ(count_facets(*test.get_mesh(fine), name), 4 * count_facets(*test.get_mesh(box), name)) << name;
    }
    const std::shared_ptr<Geometry> mesh = test.get_mesh(flat);
    expect_names(*mesh, [](const std::vector<GEO::vec3f>& points) -> Names {
        const auto are_all = [&points](const int axis, const float value) {
            return std::ranges::all_of(points, [axis, value](const GEO::vec3f p) { return std::abs(p[static_cast<GEO::index_t>(axis)] - value) < 1.0e-4f; });
        };
        if (are_all(1, 6.0f))   { return {"top"}; }
        if (are_all(1, 4.0f))   { return {"bottom"}; }
        if (are_all(0, 1.0f))   { return {"right"}; }
        if (are_all(0, -1.0f))  { return {"left"}; }
        if (are_all(2, 1.0f))   { return {"front"}; }
        if (are_all(2, -1.0f))  { return {"back"}; }
        if (are_all(0, 0.25f))  { return {"cutter", "right", "seam"}; }
        if (are_all(0, -0.25f)) { return {"cutter", "left",  "seam"}; }
        if (are_all(2, 0.25f))  { return {"cutter", "front", "seam"}; }
        return {"back", "cutter", "seam"};
    }, {"back", "bottom", "cutter", "front", "left", "right", "seam", "top"});
    for (const std::shared_ptr<Geometry>& follower : {test.get_part_mesh(part), test.get_mesh(joined)}) {
        for (const char* const name : {"top", "seam", "left", "cutter"}) {
            EXPECT_EQ(count_facets(*follower, name), count_facets(*mesh, name)) << name;
        }
    }
}

// Welding moves the facets of the builder together.
TEST(Facet_tag_nodes, a_weld_keeps_the_tags)
{
    Tag_graph            test;
    Geometry_graph_node& plate = test.add("extrude_region", {{"front", 0.25f}, {"back", 0.0f}}, {{"region", &test.add_region(0.0f)}});
    Geometry_graph_node& tree  = test.follow(test.follow(test.add("mesh_sphere"), "tag_faces", {{"tag", "ball"}}), "geometry_part");
    Geometry_graph_node& both  = test.follow(tree, "weld");
    ASSERT_NE(test.graph.connect(&plate.get_output_pins().at(0), &both.get_input_pins().at(0)), nullptr);
    const std::shared_ptr<Geometry> expected = test.get_part_mesh(plate);
    const std::shared_ptr<Geometry> ball     = test.get_part_mesh(tree);
    const std::shared_ptr<Geometry> welded   = test.get_part_mesh(both);
    ASSERT_EQ(welded->get_mesh().facets.nb(), expected->get_mesh().facets.nb() + ball->get_mesh().facets.nb());
    EXPECT_EQ(count_facets(*welded, "ball"), ball->get_mesh().facets.nb());
    for (const char* const name : {"cap", "front", "side", "hole", "bore", "left", "right"}) {
        EXPECT_EQ(count_facets(*welded, name), count_facets(*expected, name)) << name;
    }
}

TEST(Facet_tag_nodes, tag_faces)
{
    Tag_graph            test;
    Geometry_graph_node& ball = test.add("mesh_sphere");
    Geometry_graph_node& tag  = test.follow(ball, "tag_faces", {{"tag", "ball"}});
    EXPECT_FALSE(test.get_mesh(ball)->has_facet_tags());
    EXPECT_EQ(count_facets(*test.get_mesh(tag), "ball"), test.get_mesh(ball)->get_mesh().facets.nb());
    for (const json& tag_value : {json(""), json(" a"), json("a\n"), json(3), json(std::string(65, 'a'))}) {
        EXPECT_NE(tag.refuse_parameters({{"tag", tag_value}}), "") << tag_value;
    }
    EXPECT_NE(tag.refuse_parameters({{"name", "a"}}), "");

    // The 65th name has no room, which the node tells and passes on.
    Geometry_graph_node* last = &ball;
    for (int i = 0; i < 65; ++i) {
        last = &test.follow(*last, "tag_faces", {{"tag", fmt::format("tag {}", i)}});
    }
    test.graph.evaluate();
    ASSERT_EQ(last->get_warnings().size(), 1u);
    EXPECT_NE(last->get_warnings().front().find("tag 64"), std::string::npos) << last->get_warnings().front();
    EXPECT_EQ(last->get_output(0).get_geometry()->get_facet_tag_names().get_names().size(), 64u);
}

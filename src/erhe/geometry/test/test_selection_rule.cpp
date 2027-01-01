#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/triangulate.hpp"
#include "erhe_geometry/selection_rule.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_geometry/shapes/torus.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <initializer_list>
#include <memory>
#include <numbers>
#include <string>
#include <utility>
#include <vector>

// doc/erhe/geometry.md "Selection rules"

namespace {

using namespace erhe::geometry;

using Facets     = std::vector<GEO::index_t>;
using Edges      = std::vector<Selection_edge>;
using Names      = std::vector<std::string>;
using Point_test = std::function<bool(const GEO::vec3f&)>;

const glm::dvec3 c_up{0.0, 1.0, 0.0};

[[nodiscard]] auto make_mesh(const std::initializer_list<GEO::vec3f> points, const std::vector<std::vector<GEO::index_t>>& facets) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("mesh");
    GEO::Mesh&                mesh     = geometry->get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(static_cast<GEO::index_t>(points.size()));
    GEO::index_t vertex = 0;
    for (const GEO::vec3f& point : points) {
        set_pointf(mesh.vertices, vertex++, point);
    }
    for (const std::vector<GEO::index_t>& corners : facets) {
        const GEO::index_t facet = mesh.facets.create_polygon(static_cast<GEO::index_t>(corners.size()));
        for (GEO::index_t i = 0; i < corners.size(); ++i) {
            mesh.facets.set_vertex(facet, i, corners[i]);
        }
    }
    return geometry;
}

// From -1 to 1, with the tags of its sides, and without connectivity.
[[nodiscard]] auto make_box() -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("box");
    shapes::make_box(geometry->get_mesh(), -1.0f, 1.0f, -1.0f, 1.0f, -1.0f, 1.0f);
    shapes::tag_box_sides(*geometry);
    return geometry;
}

[[nodiscard]] auto make_open_box() -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = make_box();
    GEO::vector<GEO::index_t> deleted(geometry->get_mesh().facets.nb(), 0);
    const uint64_t            top = geometry->get_facet_tag_names().get_mask("top");
    for (const GEO::index_t facet : geometry->get_mesh().facets) {
        deleted[facet] = ((geometry->get_facet_tags()[facet] & top) != 0) ? 1 : 0;
    }
    geometry->get_mesh().facets.delete_elements(deleted, false);
    return geometry;
}

// An upright prism with one facet for each end.
[[nodiscard]] auto make_prism(const GEO::index_t side_count) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("prism");
    GEO::Mesh&                mesh     = geometry->get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(2 * side_count);
    const GEO::index_t bottom = mesh.facets.create_polygon(side_count);
    const GEO::index_t top    = mesh.facets.create_polygon(side_count);
    for (GEO::index_t i = 0; i < side_count; ++i) {
        const float        angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(i) / static_cast<float>(side_count);
        const GEO::index_t next  = (i + 1) % side_count;
        set_pointf(mesh.vertices, i,              GEO::vec3f{std::cos(angle), 0.0f, -std::sin(angle)});
        set_pointf(mesh.vertices, side_count + i, GEO::vec3f{std::cos(angle), 1.0f, -std::sin(angle)});
        mesh.facets.set_vertex(top,    i, side_count + i);
        mesh.facets.set_vertex(bottom, i, side_count - 1 - i);
        mesh.facets.create_quad(i, next, side_count + next, side_count + i);
    }
    return geometry;
}

// An L as seen from the front, whose one concave edge is at x = 1, y = 1.
[[nodiscard]] auto make_bracket() -> std::unique_ptr<Geometry>
{
    return make_mesh(
        {
            {0.0f, 0.0f, 1.0f}, {2.0f, 0.0f, 1.0f}, {2.0f, 1.0f, 1.0f}, {1.0f, 1.0f, 1.0f}, {1.0f, 2.0f, 1.0f}, {0.0f, 2.0f, 1.0f},
            {0.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {2.0f, 1.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {1.0f, 2.0f, 0.0f}, {0.0f, 2.0f, 0.0f}
        },
        {{0, 1, 2, 3, 4, 5}, {11, 10, 9, 8, 7, 6}, {1, 0, 6, 7}, {2, 1, 7, 8}, {3, 2, 8, 9}, {4, 3, 9, 10}, {5, 4, 10, 11}, {0, 5, 11, 6}}
    );
}

[[nodiscard]] auto make_triangulated_box() -> std::unique_ptr<Geometry>
{
    const std::unique_ptr<Geometry> box = make_box();
    box->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    std::unique_ptr<Geometry> triangles = std::make_unique<Geometry>("triangles");
    operation::triangulate(*box, *triangles);
    return triangles;
}

[[nodiscard]] auto get_facets(const Geometry& geometry, const Selection_rule_ptr& rule, const Names& missing = {}) -> Facets
{
    Selection_scratch scratch;
    Facets            facets{77};
    Names             missing_tags{"old"};
    evaluate_facets(*rule, geometry, scratch, facets, missing_tags);
    EXPECT_EQ(missing_tags, missing);
    EXPECT_EQ(std::ranges::adjacent_find(facets, std::greater_equal<>{}), facets.end());
    return facets;
}

[[nodiscard]] auto get_edges(const Geometry& geometry, const Selection_rule_ptr& rule, const Names& missing = {}) -> Edges
{
    Selection_scratch scratch;
    Edges             edges{{7, 7}};
    Names             missing_tags{"old"};
    evaluate_edges(*rule, geometry, scratch, edges, missing_tags);
    EXPECT_EQ(missing_tags, missing);
    EXPECT_EQ(std::ranges::adjacent_find(edges, std::greater_equal<>{}), edges.end());
    EXPECT_TRUE(std::ranges::all_of(edges, [](const Selection_edge& edge) { return edge.first < edge.second; }));
    return edges;
}

// Whether the edges are the count edges whose both ends pass the test.
void expect_edges_at(const Geometry& geometry, const Edges& edges, const std::size_t count, const Point_test& test)
{
    EXPECT_EQ(edges.size(), count);
    for (const Selection_edge& edge : edges) {
        EXPECT_TRUE(test(get_pointf(geometry.get_mesh().vertices, edge.first)) && test(get_pointf(geometry.get_mesh().vertices, edge.second))) << edge.first << " " << edge.second;
    }
}

[[nodiscard]] auto count_vertical(const Geometry& geometry, const Edges& edges) -> std::size_t
{
    return static_cast<std::size_t>(std::ranges::count_if(edges, [&geometry](const Selection_edge& edge) {
        const GEO::vec3f a = get_pointf(geometry.get_mesh().vertices, edge.first);
        const GEO::vec3f b = get_pointf(geometry.get_mesh().vertices, edge.second);
        return (a.x == b.x) && (a.z == b.z);
    }));
}

const Point_test c_at_top = [](const GEO::vec3f& p) { return p.y == 1.0f; };

} // anonymous namespace

TEST(Selection_rule, tag)
{
    const std::unique_ptr<Geometry> box = make_box();
    const Facets                    top = get_facets(*box, select_tag("top"));
    ASSERT_EQ(top.size(), 1u);
    EXPECT_NE(box->get_facet_tags()[top.front()] & box->get_facet_tag_names().get_mask("top"), 0u);
    expect_edges_at(*box, get_edges(*box, select_tag("top")), 4, c_at_top);
}

TEST(Selection_rule, a_tag_that_no_facet_has_is_reported_once)
{
    const std::unique_ptr<Geometry> box  = make_box();
    const Selection_rule_ptr        rule = select_either(select_either(select_tag("lid"), select_tag("top")), select_between(select_tag("foot"), select_tag("lid")));
    EXPECT_EQ(get_facets(*box, rule, {"lid", "foot"}).size(), 1u);
    EXPECT_EQ(get_edges (*box, rule, {"lid", "foot"}).size(), 4u);
    EXPECT_TRUE(get_facets(*make_prism(6), select_tag("top"), {"top"}).empty()); // a mesh without tags
    EXPECT_TRUE(get_facets(*make_open_box(), select_tag("top"), {"top"}).empty()); // the name is left in the table, and no facet has it
}

TEST(Selection_rule, all_and_an_empty_mesh)
{
    const std::unique_ptr<Geometry> triangles = make_triangulated_box();
    EXPECT_EQ(get_facets(*triangles, select_all()).size(), 24u); // four for each side
    EXPECT_EQ(get_edges (*triangles, select_all()).size(), 12u); // those to the middle of a side are inside a flat face
    const Geometry empty{"empty"};
    EXPECT_TRUE(get_facets(empty, select_all()).empty());
    EXPECT_TRUE(get_edges (empty, select_none_of(select_all())).empty());
    EXPECT_TRUE(get_facets(empty, select_tag("top"), {"top"}).empty());
}

TEST(Selection_rule, normal)
{
    const std::unique_ptr<Geometry> box = make_box();
    EXPECT_EQ(get_facets(*box, select_normal(c_up, 1.0)), get_facets(*box, select_tag("top")));
    EXPECT_EQ(get_facets(*box, select_normal(-7.0 * c_up, 0.0)), get_facets(*box, select_tag("bottom")));
    EXPECT_EQ(get_facets(*box, select_normal(c_up, 89.0)).size(), 1u);
    EXPECT_EQ(get_facets(*box, select_normal(c_up, 90.0)).size(), 5u); // the tolerance itself counts
    EXPECT_EQ(get_facets(*box, select_normal(glm::dvec3{1.0, 1.0, 0.0}, 45.0)).size(), 2u);
    EXPECT_TRUE(get_facets(*box, select_normal(glm::dvec3{0.0}, 180.0)).empty());
    expect_edges_at(*box, get_edges(*box, select_normal(c_up, 1.0)), 4, c_at_top);
}

TEST(Selection_rule, slope)
{
    const std::unique_ptr<Geometry> box = make_box();
    EXPECT_EQ(get_facets(*box, select_slope(c_up, 90.0, 90.0)).size(), 4u);
    EXPECT_EQ(get_facets(*box, select_slope(c_up, 91.0, 180.0)), get_facets(*box, select_tag("bottom")));
    EXPECT_EQ(get_facets(*box, select_slope(c_up, 0.0, 180.0)).size(), 6u);
    EXPECT_TRUE(get_facets(*box, select_slope(c_up, 10.0, 80.0)).empty());
    EXPECT_EQ(get_edges(*box, select_slope(c_up, 90.0, 90.0)).size(), 12u); // all edges of the four walls

    // A roof that rises by 30 degrees.
    const std::unique_ptr<Geometry> roof = make_mesh({{0.0f, 0.0f, 0.0f}, {std::sqrt(3.0f), 1.0f, 0.0f}, {std::sqrt(3.0f), 1.0f, -1.0f}, {0.0f, 0.0f, -1.0f}}, {{0, 1, 2, 3}});
    EXPECT_EQ(get_facets(*roof, select_slope(c_up, 30.0, 90.0)).size(), 1u);
    EXPECT_EQ(get_facets(*roof, select_slope(c_up, 0.0, 30.0)).size(), 1u);
    EXPECT_TRUE(get_facets(*roof, select_slope(c_up, 30.2, 90.0)).empty());
    EXPECT_TRUE(get_facets(*roof, select_slope(c_up, 0.0, 29.8)).empty());
}

TEST(Selection_rule, sharp)
{
    const std::unique_ptr<Geometry> box = make_box();
    EXPECT_EQ(get_edges(*box, select_sharp(89.0, Edge_bend::both)).size(), 12u);
    EXPECT_TRUE(get_edges(*box, select_sharp(90.0, Edge_bend::both)).empty()); // the limit itself does not count
    EXPECT_EQ(get_edges(*box, select_sharp(30.0, Edge_bend::convex)).size(), 12u);
    EXPECT_TRUE(get_edges(*box, select_sharp(30.0, Edge_bend::concave)).empty());
    EXPECT_EQ(get_edges(*make_triangulated_box(), select_sharp(0.0, Edge_bend::both)).size(), 12u);
    EXPECT_EQ(get_facets(*box, select_sharp(30.0, Edge_bend::both)).size(), 6u);

    const std::unique_ptr<Geometry> prism = make_prism(12); // its sides turn by 30
    EXPECT_EQ(get_edges(*prism, select_sharp(30.0, Edge_bend::both)).size(), 24u);
    EXPECT_EQ(get_edges(*prism, select_sharp(29.8, Edge_bend::both)).size(), 36u);

    const std::unique_ptr<Geometry> bracket = make_bracket();
    EXPECT_EQ(get_edges(*bracket, select_sharp(30.0, Edge_bend::concave)), (Edges{{3, 9}}));
    EXPECT_EQ(get_edges(*bracket, select_sharp(30.0, Edge_bend::convex)).size(), 17u);
    EXPECT_EQ(get_facets(*bracket, select_sharp(30.0, Edge_bend::concave)), (Facets{4, 5}));

    Geometry torus{"torus"};
    shapes::make_torus(torus.get_mesh(), 2.0f, 0.5f, 32, 16);
    EXPECT_TRUE(get_edges(torus, select_sharp(30.0, Edge_bend::both)).empty());
    const Edges bent = get_edges(torus, select_sharp(1.0, Edge_bend::both));
    EXPECT_EQ(bent.size(), get_edges(torus, select_all()).size());
    EXPECT_EQ(get_edges(torus, select_sharp(1.0, Edge_bend::convex)).size() + get_edges(torus, select_sharp(1.0, Edge_bend::concave)).size(), bent.size());
    EXPECT_FALSE(get_edges(torus, select_sharp(1.0, Edge_bend::concave)).empty()); // around the hole
}

TEST(Selection_rule, boundary)
{
    EXPECT_TRUE(get_edges(*make_box(), select_boundary()).empty());
    const std::unique_ptr<Geometry> open_box = make_open_box();
    expect_edges_at(*open_box, get_edges(*open_box, select_boundary()), 4, c_at_top);
    EXPECT_EQ(get_facets(*open_box, select_boundary()), get_facets(*open_box, select_slope(c_up, 90.0, 90.0)));
}

// Edges of three facets, of facets that face opposite ways, of a facet without area, and inside one facet.
TEST(Selection_rule, unusual_edges)
{
    const std::unique_ptr<Geometry> fan = make_mesh(
        {{0.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {-1.0f, 0.0f, 0.0f}, {0.0f, 0.0f, 1.0f}}, {{0, 1, 2}, {1, 0, 3}, {0, 1, 4}}
    );
    EXPECT_TRUE(get_edges(*fan, select_sharp(0.0, Edge_bend::both)).empty());
    EXPECT_EQ(get_edges(*fan, select_boundary()).size(), 6u);
    EXPECT_EQ(get_edges(*fan, select_all()).size(), 7u);
    EXPECT_EQ(get_edges(*fan, select_between(select_normal(glm::dvec3{1.0, 0.0, 0.0}, 1.0), select_normal(glm::dvec3{0.0, 0.0, -1.0}, 1.0))), (Edges{{0, 1}}));

    const std::unique_ptr<Geometry> opposite = make_mesh({{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}, {0.0f, -1.0f, 0.0f}}, {{0, 1, 2}, {0, 1, 3}});
    EXPECT_EQ(get_edges(*opposite, select_sharp(30.0, Edge_bend::both)), (Edges{{0, 1}})); // the normals are 180 degrees apart
    EXPECT_TRUE(get_edges(*opposite, select_sharp(30.0, Edge_bend::convex)).empty());
    EXPECT_TRUE(get_edges(*opposite, select_sharp(30.0, Edge_bend::concave)).empty());

    const std::unique_ptr<Geometry> flat = make_mesh({{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {2.0f, 0.0f, 0.0f}, {0.0f, 1.0f, 0.0f}}, {{0, 1, 2}, {1, 0, 3}});
    EXPECT_EQ(get_facets(*flat, select_slope(c_up, 0.0, 180.0)), (Facets{1})); // no area, no direction
    EXPECT_EQ(get_facets(*flat, select_none_of(select_slope(c_up, 0.0, 180.0))), (Facets{0}));
    EXPECT_TRUE(get_edges(*flat, select_sharp(0.0, Edge_bend::both)).empty());

    // A square ring as one facet, whose first edge leads to the hole and back.
    const std::unique_ptr<Geometry> ring = make_mesh(
        {{0.0f, 0.0f, 0.0f}, {3.0f, 0.0f, 0.0f}, {3.0f, 3.0f, 0.0f}, {0.0f, 3.0f, 0.0f}, {1.0f, 1.0f, 0.0f}, {1.0f, 2.0f, 0.0f}, {2.0f, 2.0f, 0.0f}, {2.0f, 1.0f, 0.0f}},
        {{0, 1, 2, 3, 0, 4, 5, 6, 7, 4}}
    );
    EXPECT_EQ(get_edges(*ring, select_all()).size(), 8u);
    EXPECT_EQ(get_edges(*ring, select_boundary()).size(), 8u);
    EXPECT_TRUE(get_edges(*ring, select_between(select_all(), select_all())).empty());
}

TEST(Selection_rule, between_and_outline)
{
    const std::unique_ptr<Geometry> box = make_box();
    EXPECT_EQ(get_edges(*box, select_between(select_tag("top"), select_tag("front"))).size(), 1u);
    EXPECT_TRUE(get_edges(*box, select_between(select_tag("top"), select_tag("bottom"))).empty());
    EXPECT_EQ(get_edges(*box, select_between(select_tag("front"), select_tag("top"))), get_edges(*box, select_between(select_tag("top"), select_tag("front"))));
    EXPECT_EQ(get_facets(*box, select_between(select_tag("top"), select_tag("front"))), get_facets(*box, select_either(select_tag("top"), select_tag("front"))));

    // The outline has no edge between two facets of its selection, and has the boundary of the mesh.
    const Selection_rule_ptr corner = select_either(select_tag("right"), select_tag("front"));
    EXPECT_EQ(get_edges(*box, corner).size(), 7u);
    EXPECT_EQ(get_edges(*box, select_outline(corner)).size(), 6u);
    EXPECT_TRUE(get_edges(*box, select_outline(select_all())).empty());
    const std::unique_ptr<Geometry> open_box = make_open_box();
    EXPECT_EQ(get_edges(*open_box, select_outline(select_all())), get_edges(*open_box, select_boundary()));
    EXPECT_EQ(get_edges(*open_box, select_outline(select_tag("front"))).size(), 4u);

    // No edge inside a flat face, also where the two sides of it are named.
    const std::unique_ptr<Geometry> triangles = make_triangulated_box();
    EXPECT_EQ(get_edges(*triangles, select_between(select_all(), select_all())).size(), 12u);
    expect_edges_at(*triangles, get_edges(*triangles, select_outline(select_tag("top"))), 4, c_at_top);
}

TEST(Selection_rule, combinations_keep_the_rules_of_logic_in_both_forms)
{
    const std::unique_ptr<Geometry> box = make_triangulated_box();
    GEO::vector<GEO::index_t>       deleted(box->get_mesh().facets.nb(), 0);
    deleted[get_facets(*box, select_tag("back")).front()] = 1;
    box->get_mesh().facets.delete_elements(deleted, false); // for a boundary
    const Facets half{get_facets(*box, select_tag("top")).front(), get_facets(*box, select_tag("front")).front()};
    static_cast<void>(box->add_facet_tag(half, "half")); // whose border is inside flat faces
    const std::vector<Selection_rule_ptr> terms = {
        select_all(), select_tag("top"), select_tag("half"), select_normal(c_up, 5.0), select_slope(c_up, 90.0, 90.0), select_sharp(30.0, Edge_bend::both), select_boundary(),
        select_between(select_tag("top"), select_tag("front")), select_between(select_tag("half"), select_all()), select_between(select_all(), select_all()),
        select_outline(select_tag("right")), select_outline(select_tag("half"))
    };
    const auto expect_eq = [&box](const Selection_rule_ptr& lhs, const Selection_rule_ptr& rhs) {
        EXPECT_EQ(get_facets(*box, lhs), get_facets(*box, rhs)) << describe_selection_rule(*lhs, 200);
        EXPECT_EQ(get_edges (*box, lhs), get_edges (*box, rhs)) << describe_selection_rule(*lhs, 200);
    };
    for (const Selection_rule_ptr& a : terms) {
        expect_eq(select_none_of(select_none_of(a)), a);
        expect_eq(select_both(a, select_all()), a);
        for (const Selection_rule_ptr& b : terms) {
            expect_eq(select_none_of(select_either(a, b)), select_both(select_none_of(a), select_none_of(b)));
            expect_eq(select_without(a, b), select_both(a, select_none_of(b)));
            for (const Selection_rule_ptr& c : terms) {
                expect_eq(select_both(select_both(a, b), c), select_both(a, select_both(b, c)));
            }
        }
    }
}

TEST(Selection_rule, combinations)
{
    const std::unique_ptr<Geometry> box   = make_triangulated_box();
    const Selection_rule_ptr        sharp = select_sharp(30.0, Edge_bend::both);
    const Selection_rule_ptr        ends  = select_either(select_tag("top"), select_tag("bottom"));
    expect_edges_at(*box, get_edges(*box, select_both(select_tag("top"), sharp)), 4, c_at_top);
    EXPECT_EQ(get_edges(*box, select_both(sharp, select_none_of(select_tag("top")))).size(), 8u); // the rim of the top is out
    const Edges upright = get_edges(*box, select_none_of(ends));
    EXPECT_EQ(upright.size(), 4u);
    EXPECT_EQ(count_vertical(*box, upright), 4u);
    EXPECT_EQ(get_edges(*box, select_both(select_tag("top"), select_tag("front"))).size(), 1u); // the edge of both
    EXPECT_TRUE(get_facets(*box, select_both(select_tag("top"), select_tag("front"))).empty());
    EXPECT_EQ(get_facets(*box, select_without(select_all(), ends)).size(), 16u);

    // Two boxes in one mesh: the top of one of them, and its edges alone.
    const std::unique_ptr<Geometry> both  = make_box();
    const std::unique_ptr<Geometry> other = make_box();
    static_cast<void>(other->add_facet_tag({.end = other->get_mesh().facets.nb()}, "lamp"));
    GEO::mat4f move;
    move.load_identity();
    move(0, 3) = 5.0f;
    both->merge_with_transform(*other, move);
    const Selection_rule_ptr lamp_top = select_both(select_normal(c_up, 1.0), select_tag("lamp"));
    EXPECT_EQ(get_facets(*both, lamp_top).size(), 1u);
    expect_edges_at(*both, get_edges(*both, lamp_top), 4, [](const GEO::vec3f& p) { return (p.y == 1.0f) && (p.x > 3.0f); });
    EXPECT_EQ(get_edges(*both, select_both(select_tag("lamp"), sharp)).size(), 12u);
    expect_edges_at(*both, get_edges(*both, select_without(select_normal(c_up, 1.0), select_tag("lamp"))), 4, [](const GEO::vec3f& p) { return (p.y == 1.0f) && (p.x < 3.0f); });
}

// Each level uses the one before it twice.
TEST(Selection_rule, a_rule_that_shares_its_parts_is_evaluated_once_each)
{
    const std::unique_ptr<Geometry> box  = make_box();
    Selection_rule_ptr              rule = select_tag("top");
    for (int i = 0; i < 200; ++i) {
        rule = select_either(rule, rule);
    }
    EXPECT_EQ(get_facets(*box, rule).size(), 1u);
    EXPECT_EQ(get_edges (*box, rule).size(), 4u);
    const std::string text = describe_selection_rule(*rule, 40);
    EXPECT_EQ(text, "tag top or tag top or tag top or tag top...");
}

TEST(Selection_rule, the_scratch_serves_meshes_of_any_size)
{
    Selection_scratch scratch;
    Edges             edges;
    Names             missing_tags;
    Geometry          torus{"torus"};
    shapes::make_torus(torus.get_mesh(), 2.0f, 0.5f, 32, 16);
    const std::unique_ptr<Geometry> box  = make_box();
    const Selection_rule_ptr        rule = select_without(select_sharp(1.0, Edge_bend::both), select_normal(c_up, 1.0));
    for (const Geometry* const geometry : std::initializer_list<const Geometry*>{&torus, box.get(), &torus}) {
        evaluate_edges(*rule, *geometry, scratch, edges, missing_tags);
        EXPECT_EQ(edges, get_edges(*geometry, rule));
    }
}

TEST(Selection_rule, text)
{
    const Selection_rule_ptr top   = select_tag("top");
    const Selection_rule_ptr sharp = select_sharp(30.0, Edge_bend::both);
    const auto               text  = [](const Selection_rule_ptr& rule) { return describe_selection_rule(*rule, 200); };
    EXPECT_EQ(text(select_both(top, select_none_of(sharp))), "tag top and not sharp 30");
    EXPECT_EQ(text(select_either(select_both(top, sharp), select_tag("left wall"))), "(tag top and sharp 30) or tag 'left wall'");
    EXPECT_EQ(text(select_both(select_both(top, sharp), select_boundary())), "tag top and sharp 30 and boundary");
    EXPECT_EQ(text(select_without(top, select_without(top, sharp))), "tag top without (tag top without sharp 30)");
    EXPECT_EQ(text(select_none_of(select_either(top, sharp))), "not (tag top or sharp 30)");
    EXPECT_EQ(text(select_between(top, select_slope(c_up, 80.0, 100.0))), "between(tag top, slope 80 to 100 from (0, 1, 0))");
    EXPECT_EQ(text(select_outline(select_normal(c_up, 10.0))), "outline(normal (0, 1, 0) within 10)");
    EXPECT_EQ(text(select_sharp(12.5, Edge_bend::concave)), "sharp 12.5 concave");
    EXPECT_EQ(text(select_all()), "all");
}

// The edges go to an operation as they are.
TEST(Selection_rule, bevel_of_the_upright_edges_of_a_prism)
{
    const std::unique_ptr<Geometry> prism = make_prism(6);
    prism->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    const Selection_rule_ptr walls = select_slope(c_up, 90.0, 90.0);
    const Edges              edges = get_edges(*prism, select_between(walls, walls));
    EXPECT_EQ(edges.size(), 6u);
    EXPECT_EQ(count_vertical(*prism, edges), 6u);
    Geometry                       beveled{"beveled"};
    operation::Bevel_edges_result  result;
    operation::bevel_edges(*prism, beveled, {edges.begin(), edges.end()}, {.amount = 0.1f}, &result);
    EXPECT_EQ(result.beveled_edges, 6u);
    EXPECT_EQ(beveled.get_mesh().facets.nb(), 14u);
}

// A tag on a part of a flat face, which is no border for any selection.
TEST(Selection_rule, no_selection_holds_a_flat_edge)
{
    const std::unique_ptr<Geometry> square = make_mesh({{0.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 0.0f}, {1.0f, 0.0f, 1.0f}, {0.0f, 0.0f, 1.0f}}, {{0, 2, 1}, {0, 3, 2}});
    const Edges                     before = get_edges(*square, select_all());
    EXPECT_EQ(before, (Edges{{0, 1}, {0, 3}, {1, 2}, {2, 3}}));
    static_cast<void>(square->add_facet_tag(Facets{0}, "a"));
    static_cast<void>(square->add_facet_tag(Facets{1}, "b"));
    EXPECT_EQ(get_edges(*square, select_all()), before);
    const Selection_rule_ptr between = select_between(select_tag("a"), select_tag("b"));
    EXPECT_TRUE(get_edges (*square, between).empty());
    EXPECT_TRUE(get_facets(*square, between).empty());
    EXPECT_EQ(get_edges(*square, select_none_of(between)), before);
    EXPECT_EQ(get_edges(*square, select_outline(select_tag("a"))), (Edges{{0, 1}, {1, 2}}));
    EXPECT_EQ(get_edges(*square, select_tag("a")),                 (Edges{{0, 1}, {1, 2}}));
}

// Three points of a line that float rounds off it: the facet has an area, but no normal to go by.
TEST(Selection_rule, a_facet_with_almost_no_area_has_no_direction)
{
    for (const float size : {0.001f, 1.0f, 1000.0f}) {
        const GEO::vec3f                d{0.1f * size, 0.2f * size, 0.3f * size};
        const std::unique_ptr<Geometry> mesh = make_mesh({{d.x, d.y, d.z}, {2.0f * d.x, 2.0f * d.y, 2.0f * d.z}, {3.0f * d.x, 3.0f * d.y, 3.0f * d.z}, {size, 0.0f, 0.0f}}, {{0, 2, 3}, {2, 0, 1}});
        EXPECT_EQ(get_facets(*mesh, select_slope(c_up, 0.0, 180.0)), (Facets{0})) << size;
        EXPECT_TRUE(get_edges(*mesh, select_sharp(0.0, Edge_bend::both)).empty()) << size;
        EXPECT_EQ(get_edges(*mesh, select_all()).size(), 5u) << size;
        // A strip a thousand times as long as it is wide is a facet.
        const std::unique_ptr<Geometry> strip = make_mesh({{0.0f, 0.0f, 0.0f}, {size, 0.0f, 0.0f}, {size, 0.0f, 0.001f * size}, {0.0f, 0.0f, 0.001f * size}}, {{0, 3, 2, 1}});
        EXPECT_EQ(get_facets(*strip, select_normal(c_up, 1.0)).size(), 1u) << size;
    }
}

TEST(Selection_rule, an_edge_without_an_angle_is_never_sharp)
{
    const std::unique_ptr<Geometry> open_box = make_open_box();
    EXPECT_EQ(get_edges(*open_box, select_sharp(-5.0, Edge_bend::both)).size(), 8u); // not the four of the boundary
}

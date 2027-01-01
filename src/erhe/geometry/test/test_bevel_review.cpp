// The cases that the review of the bevel repair found (doc/plans/geometry_graph/bevel_edges.md, step 5b), with their own shapes.
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/selection_rule.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <memory>
#include <numbers>
#include <set>
#include <string>
#include <utility>
#include <vector>

using erhe::geometry::Geometry;
using erhe::geometry::operation::Bevel_between;
using erhe::geometry::operation::Bevel_edges_options;
using erhe::geometry::operation::Bevel_edges_result;
using erhe::geometry::operation::Bevel_overlap;

namespace {

using Edge_set = std::set<std::pair<GEO::index_t, GEO::index_t>>;
using Vec3     = GEO::vec3;
using Vec2     = GEO::vec2;

enum class Tags : unsigned int { one_per_facet, none };

class Solid
{
public:
    std::vector<Vec3>             points;
    std::vector<std::vector<int>> facets;
};

// One affine function of the position: the right value of a corner wherever it moves in its face.
[[nodiscard]] auto texcoord_at(const Vec3& p) -> Vec2
{
    return Vec2{(0.31 * p.x) + (0.17 * p.y) - (0.23 * p.z) + 0.1, (-0.13 * p.x) + (0.29 * p.y) + (0.19 * p.z) - 0.2};
}

[[nodiscard]] auto to_geometry(const Solid& solid, const Tags tags) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("review");
    GEO::Mesh& mesh = geometry->get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(static_cast<GEO::index_t>(solid.points.size()));
    for (std::size_t i = 0; i < solid.points.size(); ++i) {
        const Vec3& p = solid.points[i];
        erhe::geometry::set_pointf(mesh.vertices, static_cast<GEO::index_t>(i), GEO::vec3f{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
    }
    for (std::size_t f = 0; f < solid.facets.size(); ++f) {
        const std::vector<int>& facet = solid.facets[f];
        const GEO::index_t      dst   = mesh.facets.create_polygon(static_cast<GEO::index_t>(facet.size()));
        for (std::size_t i = 0; i < facet.size(); ++i) {
            mesh.facets.set_vertex(dst, static_cast<GEO::index_t>(i), static_cast<GEO::index_t>(facet[i]));
        }
        if (tags == Tags::one_per_facet) {
            static_cast<void>(geometry->add_facet_tag(std::vector<GEO::index_t>{dst}, "f" + std::to_string(f)));
        }
    }
    erhe::geometry::Mesh_attributes& attributes = geometry->get_attributes();
    for (GEO::index_t corner = 0; corner < mesh.facet_corners.nb(); ++corner) {
        const GEO::vec3f p  = erhe::geometry::get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner));
        const Vec2       uv = texcoord_at(Vec3{p.x, p.y, p.z});
        attributes.corner_texcoord_0.set(corner, GEO::vec2f{static_cast<float>(uv.x), static_cast<float>(uv.y)});
    }
    geometry->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    return geometry;
}

// A prism along z: bottom vertex i, top vertex n + i; facets top, bottom, then the side from outline vertex i.
[[nodiscard]] auto make_prism(const std::vector<Vec2>& bottom, const std::vector<Vec2>& top, const double height) -> Solid
{
    Solid     solid;
    const int n = static_cast<int>(bottom.size());
    for (const Vec2& p : bottom) {
        solid.points.push_back(Vec3{p.x, p.y, 0.0});
    }
    for (const Vec2& p : top) {
        solid.points.push_back(Vec3{p.x, p.y, height});
    }
    std::vector<int> top_facet;
    std::vector<int> bottom_facet;
    for (int i = 0; i < n; ++i) {
        top_facet.push_back(n + i);
        bottom_facet.push_back(n - 1 - i);
    }
    solid.facets.push_back(top_facet);
    solid.facets.push_back(bottom_facet);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        solid.facets.push_back({i, j, n + j, n + i});
    }
    return solid;
}

// A box whose top corner at outline vertex 0 has this angle: the upright (0, 4), the rim edge (4, 5), the edge (4, 7) between.
[[nodiscard]] auto make_corner_prism(const double corner_degrees) -> Solid
{
    const double            angle = corner_degrees * std::numbers::pi / 180.0;
    const std::vector<Vec2> outline{{0.0, 0.0}, {2.0, 0.0}, {2.0 + std::cos(angle), std::sin(angle)}, {std::cos(angle), std::sin(angle)}};
    return make_prism(outline, outline, 1.0);
}

[[nodiscard]] auto get_point(const GEO::Mesh& mesh, const GEO::index_t vertex) -> Vec3
{
    const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
    return Vec3{p.x, p.y, p.z};
}

[[nodiscard]] auto get_size(const GEO::Mesh& mesh) -> double
{
    Vec3 low  = get_point(mesh, 0);
    Vec3 high = low;
    for (GEO::index_t v = 1; v < mesh.vertices.nb(); ++v) {
        const Vec3 p = get_point(mesh, v);
        for (GEO::index_t c = 0; c < 3; ++c) {
            low[c]  = std::min(low[c], p[c]);
            high[c] = std::max(high[c], p[c]);
        }
    }
    return GEO::length(high - low);
}

[[nodiscard]] auto get_shortest_edge(const GEO::Mesh& mesh) -> double
{
    double shortest = 1e30;
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        const GEO::index_t n = mesh.facets.nb_corners(f);
        for (GEO::index_t i = 0; i < n; ++i) {
            shortest = std::min(shortest, GEO::length(get_point(mesh, mesh.facets.vertex(f, i)) - get_point(mesh, mesh.facets.vertex(f, (i + 1) % n))));
        }
    }
    return shortest;
}

[[nodiscard]] auto has_tag(const Geometry& geometry, const GEO::index_t facet, const std::string& name) -> bool
{
    const std::span<const uint64_t>    tags  = geometry.get_facet_tags();
    const std::span<const std::string> names = geometry.get_facet_tag_names().get_names();
    for (std::size_t i = 0; (i < names.size()) && !tags.empty(); ++i) {
        if ((names[i] == name) && ((tags[facet] & (uint64_t{1} << i)) != 0)) {
            return true;
        }
    }
    return false;
}

// The largest distance of a corner's texture coordinate from the affine function, over the facets that are no bevel facets.
[[nodiscard]] auto get_texcoord_error(const Geometry& geometry, const Bevel_edges_result& report) -> double
{
    const GEO::Mesh&                       mesh       = geometry.get_mesh();
    const erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    std::set<GEO::index_t>                 bevel(report.edge_facets.begin(), report.edge_facets.end());
    bevel.insert(report.vertex_facets.begin(), report.vertex_facets.end());
    double worst = 0.0;
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        if (bevel.contains(f)) {
            continue;
        }
        for (GEO::index_t corner = mesh.facets.corners_begin(f); corner < mesh.facets.corners_end(f); ++corner) {
            const GEO::vec2f got  = attributes.corner_texcoord_0.get(corner);
            const Vec2       want = texcoord_at(get_point(mesh, mesh.facet_corners.vertex(corner)));
            worst = std::max(worst, GEO::length(want - Vec2{got.x, got.y}));
        }
    }
    return worst;
}

// Facets with two edges, not neighbours, that cross seen along the facet's normal.
[[nodiscard]] auto count_crossed_facets(const GEO::Mesh& mesh) -> int
{
    const double tolerance = 1e-5 * get_size(mesh);
    int          count     = 0;
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        const GEO::index_t n = mesh.facets.nb_corners(f);
        std::vector<Vec3>  points;
        Vec3               normal{0.0, 0.0, 0.0};
        for (GEO::index_t i = 0; i < n; ++i) {
            points.push_back(get_point(mesh, mesh.facets.vertex(f, i)));
        }
        for (GEO::index_t i = 0; i < n; ++i) {
            normal += GEO::cross(points[i], points[(i + 1) % n]);
        }
        normal = GEO::normalize(normal);
        const Vec3 u = GEO::normalize(GEO::cross(normal, (std::abs(normal.x) < 0.7) ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
        const Vec3 v = GEO::cross(normal, u);
        std::vector<Vec2> flat;
        for (const Vec3& p : points) {
            flat.push_back(Vec2{GEO::dot(p, u), GEO::dot(p, v)});
        }
        const auto side = [&flat, tolerance](const GEO::index_t a, const GEO::index_t b, const GEO::index_t c) -> int {
            const Vec2   ab    = flat[b] - flat[a];
            const Vec2   ac    = flat[c] - flat[a];
            const double cross = ((ab.x * ac.y) - (ab.y * ac.x)) / std::max(GEO::length(ab), 1e-30);
            return (cross > tolerance) ? 1 : ((cross < -tolerance) ? -1 : 0);
        };
        bool crossed = false;
        for (GEO::index_t i = 0; (i < n) && !crossed; ++i) {
            for (GEO::index_t j = i + 2; j < n; ++j) {
                if ((i == 0) && (j == (n - 1))) {
                    continue;
                }
                const GEO::index_t i1 = (i + 1) % n;
                const GEO::index_t j1 = (j + 1) % n;
                if (((side(i, i1, j) * side(i, i1, j1)) < 0) && ((side(j, j1, i) * side(j, j1, i1)) < 0)) {
                    crossed = true;
                    break;
                }
            }
        }
        count += crossed ? 1 : 0;
    }
    return count;
}

[[nodiscard]] auto get_limit(const Geometry& source, const Edge_set& edges, Bevel_edges_options options) -> float
{
    Geometry           result{"limit"};
    Bevel_edges_result report;
    options.amount  = 0.0f;
    options.overlap = Bevel_overlap::allow;
    erhe::geometry::operation::bevel_edges(source, result, edges, options, &report);
    return report.amount_limit;
}

} // namespace

// R1. An 89 degree corner: the two offset lines reach the edge between almost at one place. The one vertex is on that edge
// and takes its attributes.
TEST(BevelReview, planar_corner_of_nearly_equal_crossings_keeps_texcoords)
{
    const std::unique_ptr<Geometry> source = to_geometry(make_corner_prism(89.0), Tags::one_per_facet);
    const Edge_set                  edges{{0, 4}, {4, 5}};
    int                             wrong = 0;
    double                          worst = 0.0;
    for (int i = 1; i <= 60; ++i) {
        Geometry            result{"result"};
        Bevel_edges_result  report;
        Bevel_edges_options options;
        options.between    = Bevel_between::planar;
        options.loop_slide = false;
        options.amount     = 0.01f + (0.0031f * static_cast<float>(i));
        erhe::geometry::operation::bevel_edges(*source, result, edges, options, &report);
        const double error = get_texcoord_error(result, report);
        wrong += (error > 1e-4) ? 1 : 0;
        worst = std::max(worst, error);
    }
    EXPECT_EQ(wrong, 0) << "worst " << worst;
}

// R2 (E5 on the smallest solid). Loop slide, four edges of a tetrahedron in a ring: no edge facet crosses itself below the limit.
TEST(BevelReview, loop_slide_edge_facets_are_sound_below_the_limit)
{
    Solid solid;
    solid.points = {{0.766445, -0.219158, 0.0}, {-0.411393, 0.289949, 0.0}, {-0.815381, -0.524530, 0.0}, {0.130341, -0.145317, 1.032603}};
    solid.facets = {{2, 1, 0}, {0, 1, 3}, {1, 2, 3}, {2, 0, 3}};
    const std::unique_ptr<Geometry> source = to_geometry(solid, Tags::one_per_facet);
    const Edge_set                  edges{{0, 2}, {0, 3}, {1, 2}, {1, 3}};
    Bevel_edges_options             options;
    options.between    = Bevel_between::planar;
    options.loop_slide = true;
    const float limit = get_limit(*source, edges, options);
    ASSERT_TRUE(std::isfinite(limit));
    for (const float share : {0.5f, 0.95f, 0.99f}) {
        Geometry result{"result"};
        options.amount = share * limit;
        erhe::geometry::operation::bevel_edges(*source, result, edges, options);
        EXPECT_EQ(count_crossed_facets(result.get_mesh()), 0) << "at " << share << " of the limit " << limit;
    }
}

// R3. One rim edge whose neighbour is 1.15 degrees from straight: its new vertex runs 50 amounts along the edge and stops
// 5e-6 from the other end. Bevel_overlap::clamp welds what the limit calls a meeting.
TEST(BevelReview, clamp_welds_what_the_limit_calls_a_meeting)
{
    const std::vector<Vec2> bottom{
        {1.098160, -0.086337}, {0.722332, 0.493731}, {0.144502, 0.692876}, {-0.426980, 0.695116},
        {-0.889210, -0.162523}, {-0.580660, -0.457257}, {-0.176401, -0.859007}, {0.767895, -0.749670}
    };
    const std::vector<Vec2> top{
        {1.238874, -0.145126}, {0.832817, 0.481598}, {0.208511, 0.696761}, {-0.408936, 0.699181},
        {-0.908344, -0.227439}, {-0.574976, -0.545880}, {-0.138203, -0.979943}, {0.882045, -0.861811}
    };
    const std::unique_ptr<Geometry> source = to_geometry(make_prism(bottom, top, 0.989719), Tags::one_per_facet);
    Geometry                        result{"result"};
    Bevel_edges_result              report;
    Bevel_edges_options             options;
    options.between = Bevel_between::planar;
    options.overlap = Bevel_overlap::clamp;
    options.amount  = 1.0f;
    erhe::geometry::operation::bevel_edges(*source, result, Edge_set{{13, 14}}, options, &report);
    EXPECT_LT(report.amount_used, 1.0f);
    EXPECT_GT(get_shortest_edge(result.get_mesh()), 1e-5 * get_size(source->get_mesh()));
}

// R4. An 88 degree corner has one vertex on the edge between and no sliver triangle, which would limit a second bevel of
// all sharp edges of the result to a thousandth of the first.
TEST(BevelReview, planar_corner_leaves_room_for_a_second_bevel)
{
    const std::unique_ptr<Geometry> source = to_geometry(make_corner_prism(88.0), Tags::one_per_facet);
    Geometry                        first{"first"};
    Bevel_edges_options             options;
    options.between    = Bevel_between::planar;
    options.loop_slide = false;
    options.amount     = 0.2f;
    erhe::geometry::operation::bevel_edges(*source, first, Edge_set{{0, 4}, {4, 5}}, options);
    EXPECT_GT(get_shortest_edge(first.get_mesh()), 0.01 * options.amount);

    first.process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    erhe::geometry::Selection_scratch           scratch;
    std::vector<erhe::geometry::Selection_edge> sharp;
    std::vector<std::string>                    missing;
    erhe::geometry::evaluate_edges(*erhe::geometry::select_sharp(30.0, erhe::geometry::Edge_bend::both), first, scratch, sharp, missing);
    const float limit = get_limit(first, Edge_set(sharp.begin(), sharp.end()), options);
    EXPECT_GT(limit, 0.01f) << "the first amount was " << options.amount;
}

// R5. Inside a Tag_new_facets_scope, as in the geometry graph, the bevel facets of a source without facet tags have the tag
// `bevel`, for `select_tag bevel` on an imported mesh. Outside of one such a mesh stays without tags.
TEST(BevelReview, bevel_facets_of_an_untagged_source_have_the_tag)
{
    const std::unique_ptr<Geometry> source = to_geometry(make_corner_prism(90.0), Tags::none);
    Bevel_edges_options             options;
    options.amount = 0.1f;
    {
        Geometry           bare{"bare"};
        Bevel_edges_result report;
        erhe::geometry::operation::bevel_edges(*source, bare, Edge_set{{0, 4}}, options, &report);
        EXPECT_FALSE(bare.has_facet_tags());
    }
    const erhe::geometry::operation::Tag_new_facets_scope scope;
    Geometry                                              result{"result"};
    Bevel_edges_result                                    report;
    erhe::geometry::operation::bevel_edges(*source, result, Edge_set{{0, 4}}, options, &report);
    ASSERT_EQ(report.edge_facets.size(), 1u);
    for (GEO::index_t facet = 0; facet < result.get_mesh().facets.nb(); ++facet) {
        EXPECT_EQ(has_tag(result, facet, erhe::geometry::c_tag_bevel), facet == report.edge_facets.front()) << facet;
    }
    EXPECT_EQ(result.get_facet_tag_names().get_names().size(), 1u);
}

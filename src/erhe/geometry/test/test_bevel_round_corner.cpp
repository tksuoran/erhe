#include "bevel_limit_tools.hpp"

#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <numbers>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

// The rules are stated in doc/erhe/geometry.md "Round corners".
namespace {

using erhe::geometry::Geometry;
using erhe::geometry::Normal_style;
using erhe::geometry::operation::Bevel_between;
using erhe::geometry::operation::Bevel_corner;
using erhe::geometry::operation::Bevel_edges_options;
using erhe::geometry::operation::Bevel_edges_result;
using erhe::geometry::operation::Bevel_offset_type;
using erhe::geometry::operation::Bevel_overlap;
using erhe::geometry::operation::Bevel_shading;
using bevel_limit_test::Closed;
using bevel_limit_test::Edge_set;
using bevel_limit_test::get_facet_points;
using bevel_limit_test::get_point;
using bevel_limit_test::get_vector_area;

using Geometry_ptr = std::unique_ptr<Geometry>;
using Outline      = std::vector<glm::dvec2>;

enum class Caps : unsigned int { whole, fan }; // fan: triangles around outline vertex `fan_at`

// A solid between an outline at z = 0 and one at z = height: bottom vertex i, top vertex count + i.
[[nodiscard]] auto make_prism(const Outline& bottom, const Outline& top, const double height, const Caps caps = Caps::whole, const int fan_at = 0) -> Geometry_ptr
{
    const int                     n = static_cast<int>(bottom.size());
    std::vector<std::vector<int>> facets;
    const auto add_cap = [&](const std::vector<int>& cap) {
        if (caps == Caps::whole) {
            facets.push_back(cap);
            return;
        }
        for (int i = 1; (i + 1) < n; ++i) {
            facets.push_back({cap[fan_at], cap[(fan_at + i) % n], cap[(fan_at + i + 1) % n]});
        }
    };
    std::vector<int> top_cap;
    std::vector<int> bottom_cap;
    for (int i = 0; i < n; ++i) {
        top_cap.push_back(n + i);
        bottom_cap.push_back((n - i) % n);
    }
    add_cap(top_cap);
    add_cap(bottom_cap);
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        facets.push_back({i, j, n + j, n + i});
    }
    Geometry_ptr geometry = std::make_unique<Geometry>("prism");
    GEO::Mesh&   mesh     = geometry->get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(static_cast<GEO::index_t>(2 * n));
    for (int i = 0; i < n; ++i) {
        erhe::geometry::set_pointf(mesh.vertices, static_cast<GEO::index_t>(i),     GEO::vec3f{static_cast<float>(bottom[i].x), static_cast<float>(bottom[i].y), 0.0f});
        erhe::geometry::set_pointf(mesh.vertices, static_cast<GEO::index_t>(n + i), GEO::vec3f{static_cast<float>(top[i].x), static_cast<float>(top[i].y), static_cast<float>(height)});
    }
    for (const std::vector<int>& facet : facets) {
        const GEO::index_t dst = mesh.facets.create_polygon(static_cast<GEO::index_t>(facet.size()));
        for (std::size_t i = 0; i < facet.size(); ++i) {
            mesh.facets.set_vertex(dst, static_cast<GEO::index_t>(i), static_cast<GEO::index_t>(facet[i]));
        }
    }
    geometry->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    erhe::geometry::store_shown_frames(*geometry, Normal_style::polygon_normals);
    return geometry;
}

[[nodiscard]] auto make_prism(const Outline& outline, const Caps caps = Caps::whole, const int fan_at = 0) -> Geometry_ptr
{
    return make_prism(outline, outline, 2.0, caps, fan_at);
}

const Outline c_square {{-1.0, -1.0}, {1.0, -1.0}, {1.0, 1.0}, {-1.0, 1.0}};
const Outline c_l_shape{{-2.0, -2.0}, {2.0, -2.0}, {2.0, 0.0}, {0.0, 0.0}, {0.0, 2.0}, {-2.0, 2.0}}; // vertex 3 is the inner corner

[[nodiscard]] auto make_regular(const int count, const double radius) -> Outline
{
    Outline outline;
    for (int i = 0; i < count; ++i) {
        const double angle = (2.0 * std::numbers::pi * i) / count;
        outline.push_back({radius * std::cos(angle), radius * std::sin(angle)});
    }
    return outline;
}

[[nodiscard]] auto make_rhombus(const double degrees) -> Outline
{
    const double     angle = degrees * std::numbers::pi / 180.0;
    const glm::dvec2 side{2.0 * std::cos(angle), 2.0 * std::sin(angle)};
    return {{0.0, 0.0}, {2.0, 0.0}, glm::dvec2{2.0, 0.0} + side, side};
}

[[nodiscard]] auto get_rim(const int count) -> Edge_set
{
    Edge_set edges;
    for (int i = 0; i < count; ++i) {
        edges.emplace(static_cast<GEO::index_t>(count + i), static_cast<GEO::index_t>(count + ((i + 1) % count)));
    }
    return edges;
}

[[nodiscard]] auto get_all_edges(const int count) -> Edge_set
{
    Edge_set edges = get_rim(count);
    for (int i = 0; i < count; ++i) {
        edges.emplace(static_cast<GEO::index_t>(i), static_cast<GEO::index_t>((i + 1) % count));
        edges.emplace(static_cast<GEO::index_t>(i), static_cast<GEO::index_t>(count + i));
    }
    return edges;
}

[[nodiscard]] auto bevel(const Geometry& source, const Edge_set& edges, Bevel_edges_options options, Bevel_edges_result& report) -> Geometry_ptr
{
    options.corner = Bevel_corner::round;
    Geometry_ptr result = std::make_unique<Geometry>("bevel");
    erhe::geometry::operation::bevel_edges(source, *result, edges, options, &report);
    return result;
}

[[nodiscard]] auto get_normal(const Geometry& geometry, const GEO::index_t facet) -> glm::dvec3
{
    return glm::normalize(get_vector_area(get_facet_points(geometry, facet)));
}

[[nodiscard]] auto get_angle(const glm::dvec3& a, const glm::dvec3& b) -> double
{
    return std::atan2(glm::length(glm::cross(a, b)), glm::dot(a, b)) * 180.0 / std::numbers::pi;
}

enum class Steps : unsigned int { of_surface, of_normals };

// The ends of a round corner of two bevels on the other side, where the surface has no normal: a vertex of its facets on an
// edge between two faces, and with Bevel_between::planar the other end of its side there.
[[nodiscard]] auto get_tips(const Geometry& geometry, const std::set<GEO::index_t>& corner_facets, const Bevel_between between) -> std::set<GEO::index_t>
{
    const GEO::Mesh&       mesh = geometry.get_mesh();
    std::set<GEO::index_t> of_corners;
    for (const GEO::index_t facet : corner_facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            of_corners.insert(mesh.facet_corners.vertex(corner));
        }
    }
    std::set<GEO::index_t> tips;
    std::set<GEO::index_t> others;
    for (const GEO::index_t edge : mesh.edges) {
        const std::span<const GEO::index_t> facets = geometry.get_edge_facets(edge);
        if (bevel_limit_test::is_bevel_facet(geometry, facets[0]) || bevel_limit_test::is_bevel_facet(geometry, facets[1])) {
            continue;
        }
        if (get_angle(get_normal(geometry, facets[0]), get_normal(geometry, facets[1])) < 1.0) {
            continue;
        }
        for (GEO::index_t end = 0; end < 2; ++end) {
            if (of_corners.contains(mesh.edges.vertex(edge, end))) {
                tips.insert(mesh.edges.vertex(edge, end));
            }
        }
    }
    for (const GEO::index_t edge : mesh.edges) {
        const std::span<const GEO::index_t> facets = geometry.get_edge_facets(edge);
        const bool is_side = corner_facets.contains(facets[0]) != corner_facets.contains(facets[1]);
        const bool is_bevel = bevel_limit_test::is_bevel_facet(geometry, facets[0]) && bevel_limit_test::is_bevel_facet(geometry, facets[1]);
        for (GEO::index_t end = 0; end < 2; ++end) {
            if ((between == Bevel_between::planar) && is_side && !is_bevel && tips.contains(mesh.edges.vertex(edge, end))) {
                others.insert(mesh.edges.vertex(edge, 1 - end));
            }
        }
    }
    tips.insert(others.begin(), others.end());
    return tips;
}

// The largest turn, in degrees, over an edge with a facet of a corner on a side: of the facets, or of the corner normals.
[[nodiscard]] auto get_largest_step(const Geometry& geometry, const Bevel_edges_result& report, const Steps steps, const Bevel_between between = Bevel_between::one_vertex) -> double
{
    const GEO::Mesh&             mesh = geometry.get_mesh();
    const std::set<GEO::index_t> corner_facets{report.vertex_facets.begin(), report.vertex_facets.end()};
    const std::set<GEO::index_t> tips = get_tips(geometry, corner_facets, between);
    double largest = 0.0;
    for (const GEO::index_t edge : mesh.edges) {
        const std::span<const GEO::index_t> facets = geometry.get_edge_facets(edge);
        if ((facets.size() != 2) || (!corner_facets.contains(facets[0]) && !corner_facets.contains(facets[1]))) {
            continue;
        }
        if (steps == Steps::of_surface) {
            largest = std::max(largest, get_angle(get_normal(geometry, facets[0]), get_normal(geometry, facets[1])));
            continue;
        }
        for (GEO::index_t end = 0; end < 2; ++end) {
            const GEO::index_t vertex = mesh.edges.vertex(edge, end);
            if (tips.contains(vertex)) {
                continue;
            }
            glm::dvec3 normals[2];
            for (std::size_t side = 0; side < 2; ++side) {
                for (const GEO::index_t corner : mesh.facets.corners(facets[side])) {
                    if (mesh.facet_corners.vertex(corner) == vertex) {
                        const GEO::vec3f normal = geometry.get_attributes().corner_normal.get(corner);
                        normals[side] = glm::dvec3{normal.x, normal.y, normal.z};
                    }
                }
            }
            largest = std::max(largest, get_angle(normals[0], normals[1]));
        }
    }
    return largest;
}

// How far the corners of the corner facets are from the plane of each.
[[nodiscard]] auto get_largest_bend(const Geometry& geometry, const Bevel_edges_result& report) -> double
{
    double largest = 0.0;
    for (const GEO::index_t facet : report.vertex_facets) {
        const std::vector<glm::dvec3> points = get_facet_points(geometry, facet);
        const glm::dvec3              normal = get_normal(geometry, facet);
        for (const glm::dvec3& point : points) {
            largest = std::max(largest, std::abs(glm::dot(point - points[0], normal)));
        }
    }
    return largest;
}

// Amount 0 has the facets of the amount, and each new vertex is at its place there plus the amount times its direction.
[[nodiscard]] auto describe_directions(const Geometry& source, const Edge_set& edges, Bevel_edges_options options, const Geometry& some, const Bevel_edges_result& some_report) -> std::string
{
    const float amount = options.amount;
    options.amount = 0.0f;
    Bevel_edges_result zero_report;
    const Geometry_ptr zero = bevel(source, edges, options, zero_report);
    const GEO::Mesh&   a    = zero->get_mesh();
    const GEO::Mesh&   b    = some.get_mesh();
    if ((a.facets.nb() != b.facets.nb()) || (zero_report.boundary_vertices != some_report.boundary_vertices)) {
        return "other facets or vertices at amount 0";
    }
    for (const GEO::index_t facet : a.facets) {
        if (a.facets.nb_corners(facet) != b.facets.nb_corners(facet)) {
            return "a facet has other corners at amount 0";
        }
        for (GEO::index_t i = 0; i < a.facets.nb_corners(facet); ++i) {
            if (a.facets.vertex(facet, i) != b.facets.vertex(facet, i)) {
                return "a facet has other vertices at amount 0";
            }
        }
    }
    for (std::size_t i = 0; i < zero_report.boundary_vertices.size(); ++i) {
        const GEO::index_t vertex    = zero_report.boundary_vertices[i];
        const GEO::vec3f   direction = zero_report.boundary_directions[i];
        if (glm::distance(get_point(some, vertex), get_point(*zero, vertex) + (static_cast<double>(amount) * glm::dvec3{direction.x, direction.y, direction.z})) > 1.0e-5) {
            return "a vertex is not at its direction";
        }
    }
    return {};
}

enum class Surface : unsigned int { smooth, turns_at_a_tip };

// What holds for every round corner. turn: the largest angle between two faces there.
void expect_round(const Geometry& source, const Edge_set& edges, Bevel_edges_options options, const std::size_t round_corners, const double turn, const double steepness = 2.6, const Surface surface = Surface::smooth)
{
    double coarse = 0.0;
    for (const int segments : {1, 2, 3, 4, 8, 16, 32}) {
        SCOPED_TRACE("segments " + std::to_string(segments));
        options.segments = segments;
        options.shading  = Bevel_shading::smooth;
        Bevel_edges_result report;
        const Geometry_ptr result = bevel(source, edges, options, report);
        EXPECT_TRUE(result->validate().empty());
        EXPECT_EQ(report.beveled_edges, edges.size());
        const bool is_octant = (edges.size() == get_all_edges(static_cast<int>(source.get_mesh().vertices.nb() / 2)).size());
        EXPECT_EQ(report.round_corners, (is_octant && (segments == 1)) ? 0u : round_corners); // three chamfers meet in a triangle
        EXPECT_EQ(bevel_limit_test::describe_open_or_flat(*result, Closed::required), std::string{});
        EXPECT_EQ(describe_directions(source, edges, options, *result, report), std::string{});
        for (const GEO::index_t facet : report.vertex_facets) {
            EXPECT_GT(glm::length(get_vector_area(get_facet_points(*result, facet))), 0.0) << "facet " << facet;
        }
        if (segments < 4) {
            continue;
        }
        // A surface without a kink turns by less at each edge the more edges there are. The one with two tips turns at the first.
        if (surface == Surface::smooth) {
            const double step = get_largest_step(*result, report, Steps::of_surface);
            EXPECT_LT(step, steepness * turn / segments);
            if (segments == 32) {
                EXPECT_LT(step, 0.55 * coarse);
            }
            coarse = step;
        }
        EXPECT_LT(get_largest_step(*result, report, Steps::of_normals, options.between), 0.1);
    }
}

[[nodiscard]] auto find_vertex(const Geometry& geometry, const glm::dvec3& place) -> bool
{
    for (const GEO::index_t vertex : geometry.get_mesh().vertices) {
        if (glm::distance(get_point(geometry, vertex), place) < 1.0e-5) {
            return true;
        }
    }
    return false;
}

} // namespace

TEST(BevelRoundCorner, R1_TwoEdgesOfACube)
{
    const Geometry_ptr cube = make_prism(c_square);
    const Edge_set     edges{{4, 5}, {5, 6}};
    for (const Bevel_offset_type offset_type : {Bevel_offset_type::offset, Bevel_offset_type::width}) {
        for (const float spread : {0.25f, 1.0f, 2.0f}) {
            SCOPED_TRACE("spread " + std::to_string(spread));
            expect_round(*cube, edges, {.offset_type = offset_type, .amount = 0.3f, .spread = spread}, 1, 90.0);
        }
    }
}

TEST(BevelRoundCorner, R1_Profiles)
{
    const Geometry_ptr cube = make_prism(c_square);
    const Edge_set     edges{{4, 5}, {5, 6}};
    for (const float profile : {0.0f, 0.25f, 0.5f, 0.8f, 0.95f}) {
        for (const int segments : {2, 3, 6, 40}) { // many: the rows at the third edge are one vertex
            SCOPED_TRACE("profile " + std::to_string(profile) + ", segments " + std::to_string(segments));
            const Bevel_edges_options options{.amount = 0.3f, .segments = segments, .profile = profile, .shading = Bevel_shading::smooth};
            Bevel_edges_result        report;
            const Geometry_ptr        result = bevel(*cube, edges, options, report);
            EXPECT_TRUE(result->validate().empty());
            EXPECT_EQ(report.round_corners, 1u);
            if ((segments < 8) && (profile < 0.9f)) {
                EXPECT_EQ(report.vertex_facets.size(), static_cast<std::size_t>(segments * segments));
            }
            EXPECT_EQ(bevel_limit_test::describe_open_or_flat(*result, Closed::required), std::string{});
            EXPECT_EQ(describe_directions(*cube, edges, options, *result, report), std::string{});
            EXPECT_LT(get_largest_bend(*result, report), 1.0e-6);
            EXPECT_LT(get_largest_step(*result, report, Steps::of_normals), 0.1);
        }
    }
}

TEST(BevelRoundCorner, R2_RimOfACube)
{
    const Geometry_ptr  cube = make_prism(c_square);
    const float         spread = 0.5f;
    Bevel_edges_options options{.amount = 0.4f, .segments = 4, .spread = spread};
    Bevel_edges_result  report;
    const Geometry_ptr  result = bevel(*cube, get_rim(4), options, report);
    EXPECT_EQ(report.round_corners, 4u);
    EXPECT_NEAR(report.amount_limit, 1.0f / (1.0f + spread), 1.0e-5f);
    // Row k at the corner (1, 1, 2): a circle of radius (1 - y) 0.2 in the corner of the crease, at the height of the strips.
    for (int k = 0; k <= 4; ++k) {
        const double row     = (0.125 * std::numbers::pi) * k;
        const double crease  = 1.0 - (0.4 * (1.0 - std::sin(row)));
        const double radius  = 0.2 * (1.0 - std::sin(row));
        const double height  = 2.0 - (0.4 * (1.0 - std::cos(row)));
        for (int j = 0; j <= 4; ++j) {
            const double     column = (0.125 * std::numbers::pi) * j;
            const glm::dvec3 place{(crease - radius) + (radius * std::cos(column)), (crease - radius) + (radius * std::sin(column)), height};
            EXPECT_TRUE(find_vertex(*result, place)) << "row " << k << ", column " << j;
        }
    }
    EXPECT_LT(get_largest_bend(*result, report), 1.0e-6);
    expect_round(*cube, get_rim(4), options, 4, 90.0);
}

TEST(BevelRoundCorner, R3_InnerCorner)
{
    for (const Caps caps : {Caps::whole, Caps::fan}) {
        const Geometry_ptr solid = make_prism(c_l_shape, caps, 3);
        expect_round(*solid, get_rim(6), {.amount = 0.3f}, 6, 90.0);
        expect_round(*solid, {{8, 9}, {9, 10}}, {.amount = 0.3f}, 1, 90.0);
    }
    const Geometry_ptr far_fan = make_prism(c_l_shape, Caps::fan, 0); // flat edges end at the outer corners too
    expect_round(*far_fan, get_rim(6), {.amount = 0.3f}, 6, 90.0);
}

TEST(BevelRoundCorner, R4_Angles)
{
    for (const double degrees : {40.0, 60.0, 120.0, 140.0}) {
        SCOPED_TRACE("degrees " + std::to_string(degrees));
        const Geometry_ptr solid = make_prism(make_rhombus(degrees));
        expect_round(*solid, {{7, 4}, {4, 5}}, {.amount = 0.15f}, 1, std::max(90.0, 180.0 - degrees));
    }
    for (const int count : {6, 8, 24}) {
        const Geometry_ptr solid = make_prism(make_regular(count, 2.0));
        Bevel_edges_result report;
        static_cast<void>(bevel(*solid, get_rim(count), {.amount = 0.05f, .segments = 3}, report));
        EXPECT_EQ(report.round_corners, (count < 24) ? static_cast<std::size_t>(count) : 0u);
    }
}

TEST(BevelRoundCorner, R5_SlantedSides)
{
    const Outline      top{{-0.6, -0.9}, {0.5, -0.9}, {0.5, 0.4}, {-0.6, 0.4}}; // every side has its own slope
    const Geometry_ptr solid = make_prism(c_square, top, 1.5);
    for (const Bevel_between between : {Bevel_between::one_vertex, Bevel_between::planar}) {
        for (const bool loop_slide : {true, false}) {
            SCOPED_TRACE(std::string{(between == Bevel_between::planar) ? "planar" : "one vertex"} + (loop_slide ? ", slide" : ""));
            const bool has_two_tips = (between == Bevel_between::planar) && !loop_slide;
            expect_round(*solid, get_rim(4), {.amount = 0.1f, .loop_slide = loop_slide, .between = between}, 4, 90.0, 2.6, has_two_tips ? Surface::turns_at_a_tip : Surface::smooth);
        }
    }
}

TEST(BevelRoundCorner, R6_Limit)
{
    const Outline top{{-0.6, -0.9}, {0.5, -0.9}, {0.5, 0.4}, {-0.6, 0.4}};
    const std::vector<std::pair<Geometry_ptr, Edge_set>> cases = [&top]() {
        std::vector<std::pair<Geometry_ptr, Edge_set>> list;
        list.emplace_back(make_prism(c_square), get_rim(4));
        list.emplace_back(make_prism(c_square), Edge_set{{4, 5}, {5, 6}});
        list.emplace_back(make_prism(c_square), get_all_edges(4));
        list.emplace_back(make_prism(c_l_shape), get_rim(6));
        list.emplace_back(make_prism(c_l_shape, Caps::fan, 3), get_rim(6));
        list.emplace_back(make_prism(c_l_shape, Caps::fan, 0), get_rim(6));
        list.emplace_back(make_prism(make_regular(6, 1.0)), get_rim(6));
        list.emplace_back(make_prism(c_square, top, 1.5), get_rim(4));
        return list;
    }();
    for (std::size_t i = 0; i < cases.size(); ++i) {
        for (const int segments : {1, 2, 3, 4}) {
            for (const float spread : {0.5f, 1.0f}) {
                SCOPED_TRACE("case " + std::to_string(i) + ", segments " + std::to_string(segments) + ", spread " + std::to_string(spread));
                const bevel_limit_test::Limit_check check = bevel_limit_test::check_limit(
                    *cases[i].first, cases[i].second, {.segments = segments, .corner = Bevel_corner::round, .spread = spread}
                );
                EXPECT_TRUE(check.has_limit);
                // A clamp whose weld leaves no sound mesh stops just short of the limit.
                if (check.problem.find("is not the limit") == std::string::npos) {
                    EXPECT_EQ(check.problem, std::string{});
                }
            }
        }
    }
}

TEST(BevelRoundCorner, R7_ThreeEdgesOfACubeAreASphere)
{
    const Geometry_ptr cube = make_prism(c_square);
    expect_round(*cube, get_all_edges(4), {.amount = 0.4f}, 8, 90.0);
    for (const int segments : {2, 3, 4, 7}) {
        Bevel_edges_result report;
        const Geometry_ptr result = bevel(*cube, get_all_edges(4), {.amount = 0.4f, .segments = segments}, report);
        EXPECT_EQ(report.vertex_facets.size(), 8u * static_cast<std::size_t>((segments % 2 == 0) ? (3 * segments * segments / 4) : ((3 * (segments - 1) * (segments + 1) / 4) + 1)));
        for (const GEO::index_t facet : report.vertex_facets) {
            for (const glm::dvec3& point : get_facet_points(*result, facet)) {
                const glm::dvec3 centre{std::copysign(0.6, point.x), std::copysign(0.6, point.y), (point.z > 1.0) ? 1.6 : 0.4};
                EXPECT_NEAR(glm::distance(point, centre), 0.4, 1.0e-5);
            }
        }
    }
}

TEST(BevelRoundCorner, R7_ThreeSlantedEdges)
{
    const Outline      top{{-0.6, -0.9}, {0.5, -0.9}, {0.5, 0.4}, {-0.6, 0.4}};
    const Geometry_ptr frustum = make_prism(c_square, top, 1.5);
    expect_round(*frustum, get_all_edges(4), {.amount = 0.1f}, 8, 125.0);
    expect_round(*frustum, get_all_edges(4), {.amount = 0.1f, .between = Bevel_between::planar}, 8, 125.0); // the quads divided
    for (const double degrees : {50.0, 130.0}) {
        SCOPED_TRACE("degrees " + std::to_string(degrees));
        const Geometry_ptr solid = make_prism(make_rhombus(degrees));
        expect_round(*solid, get_all_edges(4), {.amount = 0.1f}, 8, 130.0);
    }
    // The inner corner turns both ways: the patch as it was.
    Bevel_edges_result report;
    static_cast<void>(bevel(*make_prism(c_l_shape), get_all_edges(6), {.amount = 0.2f, .segments = 4}, report));
    EXPECT_EQ(report.round_corners, 10u);
}

TEST(BevelRoundCorner, R7_Profiles)
{
    const Geometry_ptr cube = make_prism(c_square);
    for (const float profile : {0.0f, 0.25f, 0.8f, 0.95f, 1.0f}) {
        for (const int segments : {2, 3, 6, 16}) {
            SCOPED_TRACE("profile " + std::to_string(profile) + ", segments " + std::to_string(segments));
            const Bevel_edges_options options{.amount = 0.3f, .segments = segments, .profile = profile, .shading = Bevel_shading::smooth};
            Bevel_edges_result        report;
            const Geometry_ptr        result = bevel(*cube, get_all_edges(4), options, report);
            EXPECT_TRUE(result->validate().empty());
            EXPECT_EQ(report.round_corners, (profile < 1.0f) ? 8u : 0u);
            EXPECT_EQ(describe_directions(*cube, get_all_edges(4), options, *result, report), std::string{});
            if (profile < 1.0f) {
                EXPECT_EQ(bevel_limit_test::describe_open_or_flat(*result, Closed::required), std::string{});
            }
        }
    }
}

// The facets at the corners are selected with those of the edges, round or not, and where a clamp welds too.
TEST(BevelRoundCorner, SelectionHoldsTheCorners)
{
    using erhe::geometry::operation::Component_remap;
    using erhe::geometry::operation::Geometry_component_selection;
    const Geometry_ptr cube = make_prism(c_square);
    for (const Bevel_corner corner : {Bevel_corner::sharp, Bevel_corner::round}) {
        for (const Edge_set& edges : {Edge_set{{4, 5}, {5, 6}}, get_rim(4), get_all_edges(4)}) {
            for (const float amount : {0.2f, 5.0f}) {
                const Geometry_component_selection source_selection;
                Geometry_component_selection       selection;
                Component_remap                    remap{&source_selection, &selection};
                Bevel_edges_result                 report;
                Geometry                           result{"bevel"};
                erhe::geometry::operation::bevel_edges(
                    *cube, result, edges, {.amount = amount, .segments = 4, .overlap = Bevel_overlap::clamp, .corner = corner}, &report, &remap
                );
                std::set<GEO::index_t> facets{report.edge_facets.begin(), report.edge_facets.end()};
                facets.insert(report.vertex_facets.begin(), report.vertex_facets.end());
                EXPECT_EQ(selection.facets, facets);
                EXPECT_EQ((corner == Bevel_corner::round) || (edges.size() == 12), !report.vertex_facets.empty());
            }
        }
    }
}

TEST(BevelRoundCorner, R8_WhatStaysSharp)
{
    // A spread of zero, and every corner that has no round join, is the sharp result bit for bit.
    const auto expect_sharp = [](const Geometry& source, const Edge_set& edges, Bevel_edges_options options) {
        Bevel_edges_result report;
        const Geometry_ptr round = bevel(source, edges, options, report);
        Geometry           sharp{"sharp"};
        erhe::geometry::operation::bevel_edges(source, sharp, edges, options, &report);
        EXPECT_EQ(report.round_corners, 0u);
        EXPECT_TRUE(bevel_limit_test::is_same_mesh(*round, sharp));
    };
    const Geometry_ptr cube = make_prism(c_square);
    for (const int segments : {1, 4}) {
        expect_sharp(*cube, get_rim(4), {.amount = 0.3f, .segments = segments, .spread = 0.0f});
        expect_sharp(*cube, {{4, 5}}, {.amount = 0.3f, .segments = segments});
        if (segments > 1) {
            expect_sharp(*cube, get_rim(4), {.amount = 0.3f, .segments = segments, .profile = 1.0f});
            expect_sharp(*cube, get_all_edges(4), {.amount = 0.3f, .segments = segments, .profile = 1.0f});
        }
        expect_sharp(*cube, {{4, 5}, {6, 7}}, {.amount = 0.3f, .segments = segments});
        expect_sharp(*make_prism(make_regular(24, 2.0)), get_rim(24), {.amount = 0.05f, .segments = segments});
    }
}

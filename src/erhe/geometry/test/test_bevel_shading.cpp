#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_geometry/shapes/sphere.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <set>
#include <utility>
#include <vector>

// The rules are stated in doc/erhe/geometry.md "Bevel shading".

using erhe::geometry::Geometry;
using erhe::geometry::Normal_style;
using erhe::geometry::operation::Bevel_edges_options;
using erhe::geometry::operation::Bevel_edges_result;
using erhe::geometry::operation::Bevel_overlap;
using erhe::geometry::operation::Bevel_shading;

namespace {

using Edge_set = std::set<std::pair<GEO::index_t, GEO::index_t>>;

constexpr uint64_t edge_flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges;

// A cube of 2 with the normals of its faces on the corners.
void make_cube(Geometry& out_cube)
{
    erhe::geometry::shapes::make_box(out_cube.get_mesh(), 2.0f, 2.0f, 2.0f);
    out_cube.process({.flags = edge_flags});
    erhe::geometry::store_shown_frames(out_cube, Normal_style::polygon_normals);
}

[[nodiscard]] auto get_edges(const Geometry& geometry, const std::size_t count) -> Edge_set
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    Edge_set edges;
    for (const GEO::index_t edge : mesh.edges) {
        if (edges.size() < count) {
            edges.emplace(mesh.edges.vertex(edge, 0), mesh.edges.vertex(edge, 1));
        }
    }
    return edges;
}

[[nodiscard]] auto get_angle(const GEO::vec3f& a, const GEO::vec3f& b) -> float
{
    return std::atan2(GEO::length(GEO::cross(a, b)), GEO::dot(a, b)) * 180.0f / std::numbers::pi_v<float>;
}

[[nodiscard]] auto get_facet_normal(const Geometry& geometry, const GEO::index_t facet) -> GEO::vec3f
{
    return GEO::normalize(erhe::geometry::mesh_facet_normalf(geometry.get_mesh(), facet));
}

[[nodiscard]] auto get_new_facets(const Bevel_edges_result& result) -> std::set<GEO::index_t>
{
    std::set<GEO::index_t> facets{result.edge_facets.begin(), result.edge_facets.end()};
    facets.insert(result.vertex_facets.begin(), result.vertex_facets.end());
    return facets;
}

enum class Edge_place : unsigned int
{
    between_new_facets = 0,
    along_faces        = 1  // between a new facet and a face that is no end cap of the strip
};

// The largest angle between the normals on the two sides of an edge, over the edges of one place.
[[nodiscard]] auto get_largest_step(const Geometry& geometry, const std::set<GEO::index_t>& new_facets, const Edge_place place) -> float
{
    std::vector<GEO::vec3f> shown;
    erhe::geometry::get_shown_normals(geometry, Normal_style::corner_normals, shown);
    const GEO::Mesh& mesh    = geometry.get_mesh();
    float            largest = 0.0f;
    for (const GEO::index_t edge : mesh.edges) {
        const std::span<const GEO::index_t> facets = geometry.get_edge_facets(edge);
        if (facets.size() != 2) {
            continue;
        }
        const std::size_t new_count = static_cast<std::size_t>(std::count_if(facets.begin(), facets.end(), [&](const GEO::index_t facet) { return new_facets.contains(facet); }));
        if (new_count != ((place == Edge_place::between_new_facets) ? 2u : 1u)) {
            continue;
        }
        if ((place == Edge_place::along_faces) && (get_angle(get_facet_normal(geometry, facets[0]), get_facet_normal(geometry, facets[1])) > 60.0f)) {
            continue;
        }
        for (GEO::index_t end = 0; end < 2; ++end) {
            GEO::vec3f normals[2];
            for (std::size_t side = 0; side < 2; ++side) {
                for (const GEO::index_t corner : mesh.facets.corners(facets[side])) {
                    if (mesh.facet_corners.vertex(corner) == mesh.edges.vertex(edge, end)) {
                        normals[side] = shown[corner];
                    }
                }
            }
            largest = std::max(largest, get_angle(normals[0], normals[1]));
        }
    }
    return largest;
}

void expect_flat_faces(const Geometry& geometry, const std::set<GEO::index_t>& new_facets)
{
    std::vector<GEO::vec3f> shown;
    erhe::geometry::get_shown_normals(geometry, Normal_style::corner_normals, shown);
    for (const GEO::index_t facet : geometry.get_mesh().facets) {
        if (new_facets.contains(facet)) {
            continue;
        }
        for (const GEO::index_t corner : geometry.get_mesh().facets.corners(facet)) {
            EXPECT_LT(get_angle(shown[corner], get_facet_normal(geometry, facet)), 0.01f) << "facet " << facet;
        }
    }
}

} // anonymous namespace

TEST(BevelShading, SmoothStripHasTheNormalsOfTheCircle)
{
    Geometry cube{"cube"};
    make_cube(cube);
    const Edge_set   edges = get_edges(cube, 1);
    const GEO::vec3f a     = erhe::geometry::get_pointf(cube.get_mesh().vertices, edges.begin()->first);
    const GEO::vec3f b     = erhe::geometry::get_pointf(cube.get_mesh().vertices, edges.begin()->second);
    const GEO::vec3f along = GEO::normalize(b - a);
    const GEO::vec3f out   = (0.5f * (a + b)); // (1, 1, 0) in some order: the axis of the circle is at 0.6 of it
    for (const int segments : {1, 2, 3, 4, 7}) {
        Geometry           bevelled{"bevelled"};
        Bevel_edges_result result;
        erhe::geometry::operation::bevel_edges(cube, bevelled, edges, {.amount = 0.4f, .segments = segments, .shading = Bevel_shading::smooth}, &result);
        ASSERT_EQ(result.edge_facets.size(), static_cast<std::size_t>(segments));
        const GEO::Mesh& mesh = bevelled.get_mesh();
        for (const GEO::index_t facet : result.edge_facets) {
            for (const GEO::index_t corner : mesh.facets.corners(facet)) {
                const GEO::vec3f place  = erhe::geometry::get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner)) - (0.6f * out);
                const GEO::vec3f radial = GEO::normalize(place - (GEO::dot(place, along) * along));
                ASSERT_TRUE(bevelled.get_attributes().corner_normal.has(corner));
                EXPECT_LT(get_angle(bevelled.get_attributes().corner_normal.get(corner), radial), 0.05f) << segments << " segments";
            }
        }
        expect_flat_faces(bevelled, get_new_facets(result));
        EXPECT_LT(get_largest_step(bevelled, get_new_facets(result), Edge_place::between_new_facets), 0.01f);
        EXPECT_LT(get_largest_step(bevelled, get_new_facets(result), Edge_place::along_faces), 0.01f);
    }
}

TEST(BevelShading, SmoothCornersHaveNoCrease)
{
    Geometry cube{"cube"};
    make_cube(cube);
    for (const int segments : {1, 2, 3, 4, 5}) {
        Geometry           bevelled{"bevelled"};
        Bevel_edges_result result;
        erhe::geometry::operation::bevel_edges(cube, bevelled, get_edges(cube, 12), {.amount = 0.4f, .segments = segments, .shading = Bevel_shading::smooth}, &result);
        ASSERT_EQ(result.beveled_edges, 12u);
        ASSERT_FALSE(result.vertex_facets.empty());
        expect_flat_faces(bevelled, get_new_facets(result));
        EXPECT_LT(get_largest_step(bevelled, get_new_facets(result), Edge_place::between_new_facets), 0.01f) << segments << " segments";
        EXPECT_LT(get_largest_step(bevelled, get_new_facets(result), Edge_place::along_faces),        0.01f) << segments << " segments";
    }
}

TEST(BevelShading, ProfileSetsTheNormals)
{
    Geometry cube{"cube"};
    make_cube(cube);
    for (const float profile : {0.0f, 1.0f}) {
        Geometry           bevelled{"bevelled"};
        Bevel_edges_result result;
        erhe::geometry::operation::bevel_edges(cube, bevelled, get_edges(cube, 1), {.amount = 0.4f, .segments = 4, .profile = profile, .shading = Bevel_shading::smooth}, &result);
        // A chamfer has one normal between its ends, a square corner those of its two faces but at the corner itself.
        std::set<int> angles;
        for (const GEO::index_t facet : result.edge_facets) {
            for (const GEO::index_t corner : bevelled.get_mesh().facets.corners(facet)) {
                const GEO::vec3f normal = bevelled.get_attributes().corner_normal.get(corner);
                angles.insert(static_cast<int>(std::lround(get_angle(normal, get_facet_normal(bevelled, facet)))));
            }
        }
        EXPECT_EQ(angles, (std::set<int>{0, 45})) << "profile " << profile;
    }
}

TEST(BevelShading, SmoothBallStaysSmooth)
{
    Geometry ball{"ball"};
    erhe::geometry::shapes::make_sphere(ball.get_mesh(), 1.0f, 12, 8);
    ball.process({.flags = edge_flags});
    GEO::Mesh& mesh = ball.get_mesh();
    for (const GEO::index_t corner : mesh.facet_corners) {
        ball.get_attributes().corner_normal.set(corner, GEO::normalize(erhe::geometry::get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner))));
    }
    GEO::index_t middle = GEO::NO_INDEX; // an edge far from the poles
    for (const GEO::index_t edge : mesh.edges) {
        const GEO::vec3f a = erhe::geometry::get_pointf(mesh.vertices, mesh.edges.vertex(edge, 0));
        const GEO::vec3f b = erhe::geometry::get_pointf(mesh.vertices, mesh.edges.vertex(edge, 1));
        if ((std::abs(a.y) < 0.5f) && (std::abs(b.y) < 0.5f)) {
            middle = edge;
            break;
        }
    }
    ASSERT_NE(middle, GEO::NO_INDEX);
    Geometry           bevelled{"bevelled"};
    Bevel_edges_result result;
    erhe::geometry::operation::bevel_edges(ball, bevelled, {{mesh.edges.vertex(middle, 0), mesh.edges.vertex(middle, 1)}}, {.amount = 0.1f, .segments = 3, .shading = Bevel_shading::smooth}, &result);
    ASSERT_EQ(result.beveled_edges, 1u);
    std::set<GEO::index_t> strip{result.edge_facets.begin(), result.edge_facets.end()};
    EXPECT_LT(get_largest_step(bevelled, strip, Edge_place::between_new_facets), 0.01f);
}

TEST(BevelShading, FlatFacetsHaveTheirOwnNormal)
{
    Geometry cube{"cube"};
    make_cube(cube);
    for (const std::size_t edge_count : {std::size_t{1}, std::size_t{12}}) {
        Geometry           bevelled{"bevelled"};
        Bevel_edges_result result;
        erhe::geometry::operation::bevel_edges(cube, bevelled, get_edges(cube, edge_count), {.amount = 0.4f, .segments = 4, .shading = Bevel_shading::flat}, &result);
        expect_flat_faces(bevelled, {}); // the new facets too
    }
}

TEST(BevelShading, FlatFacetsWithoutAreaStoreAZeroNormal)
{
    Geometry cube{"cube"};
    make_cube(cube);
    Geometry           bevelled{"bevelled"};
    Bevel_edges_result result;
    erhe::geometry::operation::bevel_edges(cube, bevelled, get_edges(cube, 12), {.amount = 0.0f, .segments = 2, .shading = Bevel_shading::flat}, &result);
    for (const GEO::index_t facet : get_new_facets(result)) {
        EXPECT_EQ(GEO::length(bevelled.get_attributes().facet_normal.get(facet)), 0.0f);
        for (const GEO::index_t corner : bevelled.get_mesh().facets.corners(facet)) {
            EXPECT_FALSE(bevelled.get_attributes().corner_normal.has(corner));
        }
    }
}

TEST(BevelShading, LimitLeavesUnitNormals)
{
    Geometry cube{"cube"};
    make_cube(cube);
    for (const Bevel_shading shading : {Bevel_shading::smooth, Bevel_shading::flat}) {
        for (const std::size_t edge_count : {std::size_t{1}, std::size_t{4}, std::size_t{12}}) {
            Geometry bevelled{"bevelled"};
            erhe::geometry::operation::bevel_edges(
                cube, bevelled, get_edges(cube, edge_count), {.amount = 9.0f, .segments = 3, .overlap = Bevel_overlap::clamp, .shading = shading}
            );
            EXPECT_TRUE(bevelled.validate().empty());
            for (const GEO::index_t corner : bevelled.get_mesh().facet_corners) {
                ASSERT_TRUE(bevelled.get_attributes().corner_normal.has(corner));
                EXPECT_NEAR(GEO::length(bevelled.get_attributes().corner_normal.get(corner)), 1.0f, 1e-4f);
            }
        }
    }
}

TEST(BevelShading, TangentsStaySquare)
{
    Geometry cube{"cube"};
    erhe::geometry::shapes::make_box(cube.get_mesh(), 2.0f, 2.0f, 2.0f);
    cube.process({.flags = edge_flags});
    for (const GEO::index_t facet : cube.get_mesh().facets) {
        const GEO::vec3f normal  = get_facet_normal(cube, facet);
        const GEO::vec3f tangent = GEO::vec3f{normal.y, normal.z, normal.x};
        cube.get_attributes().facet_tangent.set(facet, GEO::vec4f{tangent, 1.0f});
    }
    erhe::geometry::store_shown_frames(cube, Normal_style::polygon_normals);
    for (const Bevel_shading shading : {Bevel_shading::smooth, Bevel_shading::flat}) {
        Geometry           bevelled{"bevelled"};
        Bevel_edges_result result;
        erhe::geometry::operation::bevel_edges(cube, bevelled, get_edges(cube, 12), {.amount = 0.4f, .segments = 4, .shading = shading}, &result);
        for (const GEO::index_t facet : get_new_facets(result)) {
            for (const GEO::index_t corner : bevelled.get_mesh().facets.corners(facet)) {
                const GEO::vec4f tangent = bevelled.get_attributes().corner_tangent.get(corner);
                const GEO::vec3f t{tangent.x, tangent.y, tangent.z};
                EXPECT_NEAR(GEO::length(t), 1.0f, 1e-4f);
                EXPECT_NEAR(GEO::dot(t, bevelled.get_attributes().corner_normal.get(corner)), 0.0f, 1e-4f);
            }
        }
    }
}

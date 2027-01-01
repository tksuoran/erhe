#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/operation/extrude_faces.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_geometry/shapes/sphere.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <vector>

// doc/erhe/geometry.md "Extruding facets"
namespace {

using erhe::geometry::Geometry;
using erhe::geometry::get_pointf;
using erhe::geometry::operation::Detached_facets;
using erhe::geometry::operation::extrude_faces;
using erhe::geometry::operation::Extrude_faces_options;
using erhe::geometry::operation::Extrude_faces_result;
using erhe::geometry::operation::Extrude_mode;
using erhe::geometry::operation::Extrude_sharing;

constexpr uint64_t c_edge_flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges;

// make_box facet order: 0 x+, 1 y+, 2 z+, 3 x-, 4 y-, 5 z-.
constexpr GEO::index_t c_right = 0;
constexpr GEO::index_t c_top   = 1;
constexpr GEO::index_t c_front = 2;

// A cube from -1 to 1 with the tags of its sides.
[[nodiscard]] auto make_cube() -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("cube");
    erhe::geometry::shapes::make_box(geometry->get_mesh(), 2.0f, 2.0f, 2.0f);
    geometry->process({.flags = c_edge_flags});
    erhe::geometry::shapes::tag_box_sides(*geometry);
    return geometry;
}

// Unit quads in the xy plane, seen from +z; facet (x, y) is y * size + x. Each corner has its x and y as texture coordinate.
[[nodiscard]] auto make_grid(const GEO::index_t size) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("grid");
    GEO::Mesh&                mesh     = geometry->get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices((size + 1) * (size + 1));
    for (const GEO::index_t vertex : mesh.vertices) {
        erhe::geometry::set_pointf(mesh.vertices, vertex, GEO::vec3f{static_cast<float>(vertex % (size + 1)), static_cast<float>(vertex / (size + 1)), 0.0f});
    }
    for (GEO::index_t y = 0; y < size; ++y) {
        for (GEO::index_t x = 0; x < size; ++x) {
            const GEO::index_t v = (y * (size + 1)) + x;
            mesh.facets.create_quad(v, v + 1, v + size + 2, v + size + 1);
        }
    }
    for (const GEO::index_t corner : mesh.facet_corners) {
        const GEO::vec3f p = get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner));
        geometry->get_attributes().corner_texcoord_0.set(corner, GEO::vec2f{p.x, p.y});
    }
    geometry->process({.flags = c_edge_flags});
    return geometry;
}

[[nodiscard]] auto get_report(const Geometry& geometry) -> erhe::geometry::Mesh_report
{
    erhe::geometry::Mesh_report_scratch scratch;
    erhe::geometry::Mesh_report         report;
    erhe::geometry::compute_mesh_report(geometry, scratch, report);
    return report;
}

[[nodiscard]] auto has_tag(const Geometry& geometry, const GEO::index_t facet, const char* const name) -> bool
{
    return (geometry.get_facet_tags()[facet] & geometry.get_facet_tag_names().get_mask(name)) != 0;
}

void expect_position(const Geometry& geometry, const GEO::index_t vertex, const float x, const float y, const float z)
{
    const GEO::vec3f p = get_pointf(geometry.get_mesh().vertices, vertex);
    EXPECT_NEAR(p.x, x, 1.0e-5f);
    EXPECT_NEAR(p.y, y, 1.0e-5f);
    EXPECT_NEAR(p.z, z, 1.0e-5f);
}

} // anonymous namespace

TEST(Extrude_faces, top_of_a_cube_out_and_in)
{
    const std::unique_ptr<Geometry> cube = make_cube();
    for (const float distance : {0.5f, -0.5f}) {
        Geometry             result{"result"};
        Extrude_faces_result report;
        extrude_faces(*cube, result, {c_top}, {.distance = distance}, &report);
        EXPECT_TRUE(get_report(result).closed);
        EXPECT_EQ(get_report(result).inconsistent_edge_count, 0u);
        EXPECT_NEAR(get_report(result).volume.value_or(0.0), 8.0 + (4.0 * distance), 1.0e-5);
        EXPECT_EQ(report.wall_facets, (std::vector<GEO::index_t>{6, 7, 8, 9}));
        EXPECT_EQ(report.unmoved_vertex_count, 0u);
        EXPECT_EQ(result.get_mesh().vertices.nb(), 12u);
        EXPECT_TRUE(has_tag(result, c_top, "top"));
        EXPECT_FALSE(has_tag(result, c_top, "side"));
        for (const GEO::index_t wall : report.wall_facets) {
            EXPECT_EQ(result.get_facet_tags()[wall], result.get_facet_tag_names().get_mask("side"));
            const GEO::vec3f normal = result.get_attributes().corner_normal.get(result.get_mesh().facets.corners_begin(wall));
            EXPECT_NEAR(GEO::length(normal), 1.0f, 1.0e-6f);
            EXPECT_NEAR(normal.y, 0.0f, 1.0e-6f);
        }
    }
    EXPECT_EQ(cube->get_mesh().facets.nb(), 6u); // the source stays
    EXPECT_EQ(cube->get_facet_tag_names().get_mask("side"), 0u);
}

// The planes of the faces move by the distance, whatever their angle and their triangles.
TEST(Extrude_faces, a_region_around_corners_keeps_its_distance)
{
    const std::unique_ptr<Geometry> cube = make_cube();
    Geometry                        result{"result"};
    extrude_faces(*cube, result, {c_right, c_top, c_front}, {.distance = 0.25f});
    EXPECT_TRUE(get_report(result).closed);
    for (const GEO::index_t facet : {c_right, c_top, c_front}) {
        for (const GEO::index_t corner : result.get_mesh().facets.corners(facet)) {
            const GEO::vec3f p = get_pointf(result.get_mesh().vertices, result.get_mesh().facet_corners.vertex(corner));
            EXPECT_NEAR((facet == c_right) ? p.x : (facet == c_top) ? p.y : p.z, 1.25f, 1.0e-5f);
        }
    }

    // Every face of a closed mesh: it grows, without walls.
    Geometry             grown{"grown"};
    Extrude_faces_result report;
    extrude_faces(*cube, grown, {0, 1, 2, 3, 4, 5}, {.distance = 0.25f}, &report);
    EXPECT_TRUE(report.wall_facets.empty());
    EXPECT_TRUE(get_report(grown).closed);
    EXPECT_NEAR(get_report(grown).volume.value_or(0.0), 2.5 * 2.5 * 2.5, 1.0e-4);

    Geometry sphere{"sphere"};
    erhe::geometry::shapes::make_sphere(sphere.get_mesh(), 1.0f, 12, 6);
    sphere.process({.flags = c_edge_flags});
    std::set<GEO::index_t> all;
    for (const GEO::index_t facet : sphere.get_mesh().facets) {
        all.insert(facet);
    }
    Geometry larger{"larger"};
    extrude_faces(sphere, larger, all, {.distance = 0.5f});
    EXPECT_TRUE(get_report(larger).closed);
    for (const GEO::index_t vertex : larger.get_mesh().vertices) {
        EXPECT_NEAR(GEO::length(get_pointf(larger.get_mesh().vertices, vertex)), 1.5f, 0.06f);
    }
}

TEST(Extrude_faces, individual_faces_and_a_direction)
{
    const std::unique_ptr<Geometry> cube = make_cube();
    Geometry                        each{"each"};
    Extrude_faces_result            report;
    extrude_faces(*cube, each, {0, 1, 2, 3, 4, 5}, {.mode = Extrude_mode::individual, .distance = 0.5f}, &report);
    EXPECT_EQ(report.wall_facets.size(), 24u);
    EXPECT_TRUE(get_report(each).closed);
    EXPECT_EQ(get_report(each).non_manifold_edge_count, 0u);
    EXPECT_NEAR(get_report(each).volume.value_or(0.0), 8.0 + (6.0 * 2.0), 1.0e-4);

    Geometry sheared{"sheared"};
    extrude_faces(*cube, sheared, {c_right, c_top}, {.mode = Extrude_mode::vector, .distance = 2.0f, .direction = GEO::vec3f{0.6f, 0.8f, 0.0f}});
    EXPECT_TRUE(get_report(sheared).closed);
    EXPECT_NEAR(get_report(sheared).volume.value_or(0.0), 8.0 + (4.0 * 1.2) + (4.0 * 1.6), 1.0e-4);
}

// Two faces of a grid that touch in a point: each has its own copy of it, or four walls would meet in one edge.
TEST(Extrude_faces, faces_that_touch_in_a_point)
{
    const std::unique_ptr<Geometry> grid = make_grid(4);
    Geometry                        result{"result"};
    extrude_faces(*grid, result, {5, 10}, {.distance = 1.0f});
    EXPECT_EQ(result.get_mesh().vertices.nb(), 25u + 8u);
    EXPECT_EQ(get_report(result).non_manifold_edge_count, 0u);
    EXPECT_EQ(get_report(result).inconsistent_edge_count, 0u);
    EXPECT_EQ(get_report(result).boundary_edge_count, 16u); // that of the grid

    // As the transform tool has it: one copy.
    Geometry copy{"copy"};
    copy.copy_with_transform(*grid, GEO::create_scaling_matrix(1.0f));
    const Detached_facets detached = erhe::geometry::operation::detach_facets_with_walls(*grid, copy, {5, 10}, Extrude_sharing::vertex);
    EXPECT_EQ(detached.moved_vertices.size(), 7u);
    EXPECT_EQ(detached.walls.size(), 8u);
}

// Faces at the boundary of the mesh: walls hang on it, and the mesh stays open there.
TEST(Extrude_faces, an_open_mesh_stays_open)
{
    const std::unique_ptr<Geometry> grid = make_grid(2);
    Geometry                        one{"one"};
    extrude_faces(*grid, one, {0}, {.distance = 1.0f});
    EXPECT_EQ(get_report(one).boundary_edge_count, 8u);
    EXPECT_EQ(one.get_mesh().facets.nb(), 8u);
    Geometry all{"all"};
    extrude_faces(*grid, all, {0, 1, 2, 3}, {.distance = 1.0f});
    EXPECT_EQ(get_report(all).boundary_edge_count, 8u);
    EXPECT_EQ(get_report(all).non_manifold_edge_count, 0u);
    EXPECT_EQ(all.get_mesh().facets.nb(), 12u);
    EXPECT_EQ(all.get_mesh().vertices.nb(), 17u);
    expect_position(all, 4, 1.0f, 1.0f, 1.0f); // inside: it moves itself
}

TEST(Extrude_faces, attributes)
{
    const std::unique_ptr<Geometry> grid = make_grid(2);
    grid->set_edge_sharpness(0, 1, 2.0f); // of facet 0, at the boundary
    grid->set_edge_sharpness(1, 4, 3.0f); // between facets 0 and 1
    {
        GEO::Attribute<GEO::index_t> own{grid->get_mesh().facets.attributes(), "own"};
        own[0] = 7;
    }
    Geometry             result{"result"};
    Extrude_faces_result report;
    extrude_faces(*grid, result, {0}, {.distance = 0.5f}, &report);
    const GEO::Mesh& mesh = result.get_mesh();
    EXPECT_FALSE(result.has_facet_tags()); // as the source

    // The texture goes on over the edge: outside of the unit square of the face, by the height of the wall.
    for (const GEO::index_t wall : report.wall_facets) {
        float area = 0.0f;
        for (GEO::index_t i = 1; i < 3; ++i) {
            const GEO::index_t first  = mesh.facets.corners_begin(wall);
            const GEO::vec2f   origin = result.get_attributes().corner_texcoord_0.get(first);
            const GEO::vec2f   p      = result.get_attributes().corner_texcoord_0.get(first + i)     - origin;
            const GEO::vec2f   q      = result.get_attributes().corner_texcoord_0.get(first + i + 1) - origin;
            area += 0.5f * ((p.x * q.y) - (p.y * q.x));
        }
        EXPECT_NEAR(area, 0.5f, 1.0e-6f);
        for (const GEO::index_t corner : mesh.facets.corners(wall)) {
            const GEO::vec2f t = result.get_attributes().corner_texcoord_0.get(corner);
            EXPECT_FALSE((t.x > 0.0f) && (t.x < 1.0f) && (t.y > 0.0f) && (t.y < 1.0f));
        }
        const GEO::Attribute<GEO::index_t> own{mesh.facets.attributes(), "own"}; // an attribute the library does not know
        EXPECT_EQ(own[wall], 7u);
    }

    // The sharp edges stay, and go with the face.
    const auto moved = [&mesh](const GEO::index_t local) { return mesh.facets.vertex(0, local); };
    EXPECT_EQ(result.get_edge_sharpness(0, 1), 2.0f);
    EXPECT_EQ(result.get_edge_sharpness(1, 4), 3.0f);
    EXPECT_EQ(result.get_edge_sharpness(moved(0), moved(1)), 2.0f);
    EXPECT_EQ(result.get_edge_sharpness(moved(1), moved(2)), 3.0f);
    EXPECT_EQ(result.get_edge_sharpness(moved(2), moved(3)), 0.0f);
}

// A sheet with two sides has no direction at its vertices; it stays and is counted.
TEST(Extrude_faces, normals_that_cancel)
{
    Geometry   sheet{"sheet"};
    GEO::Mesh& mesh = sheet.get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(3);
    erhe::geometry::set_pointf(mesh.vertices, 1, GEO::vec3f{1.0f, 0.0f, 0.0f});
    erhe::geometry::set_pointf(mesh.vertices, 2, GEO::vec3f{0.0f, 1.0f, 0.0f});
    mesh.facets.create_triangle(0, 1, 2);
    mesh.facets.create_triangle(0, 2, 1);
    sheet.process({.flags = c_edge_flags});
    Geometry             result{"result"};
    Extrude_faces_result report;
    extrude_faces(sheet, result, {0, 1}, {.distance = 1.0f}, &report);
    EXPECT_EQ(report.unmoved_vertex_count, 3u);
    expect_position(result, 1, 1.0f, 0.0f, 0.0f);
}

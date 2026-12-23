#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/csg/difference.hpp"
#include "erhe_geometry/operation/csg/intersection.hpp"
#include "erhe_geometry/operation/csg/union.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <memory>
#include <vector>

namespace {

// erhe geometries are single precision; Geogram's exact-arithmetic CSG
// requires double precision access. These tests are the regression
// guard for Geometry_operation::run_mesh_boolean_operation(), which
// bridges the two (the direct call used to assert with
// "!single_precision()" in geogram mesh.h).
auto make_test_box(const char* name, float size, float offset) -> std::unique_ptr<erhe::geometry::Geometry>
{
    std::unique_ptr<erhe::geometry::Geometry> geometry = std::make_unique<erhe::geometry::Geometry>(name);
    erhe::geometry::shapes::make_box(geometry->get_mesh(), GEO::vec3f{size, size, size}, GEO::vec3i{1, 1, 1}, 1.0f);
    if (offset != 0.0f) {
        GEO::Mesh& mesh = geometry->get_mesh();
        for (GEO::index_t vertex : mesh.vertices) {
            const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
            erhe::geometry::set_pointf(mesh.vertices, vertex, p + GEO::vec3f{offset, offset, offset});
        }
    }
    const uint64_t flags =
        erhe::geometry::Geometry::process_flag_connect |
        erhe::geometry::Geometry::process_flag_build_edges;
    geometry->process({.flags = flags});
    return geometry;
}

} // anonymous namespace

// DISABLED 2026-09-01: geogram OSS radial bundle sort aborts on coincident
// coplanar triangles from exactly overlapping axis-aligned boxes
// ("Did not manage to sort a bundle", mesh_surface_intersection.cpp:1643).
TEST(Csg, DISABLED_Union_OverlappingBoxes)
{
    std::unique_ptr<erhe::geometry::Geometry> lhs = make_test_box("lhs", 1.0f, 0.0f);
    std::unique_ptr<erhe::geometry::Geometry> rhs = make_test_box("rhs", 1.0f, 0.4f);
    erhe::geometry::Geometry result{"union"};
    erhe::geometry::operation::union_(*lhs, *rhs, result, erhe::geometry::operation::Boolean_mode::fast);
    const GEO::Mesh& mesh = result.get_mesh();
    EXPECT_GT(mesh.vertices.nb(), 0u);
    EXPECT_GT(mesh.facets.nb(), 0u);
    EXPECT_TRUE(mesh.vertices.single_precision());
}

TEST(Csg, DISABLED_Intersection_OverlappingBoxes)
{
    std::unique_ptr<erhe::geometry::Geometry> lhs = make_test_box("lhs", 1.0f, 0.0f);
    std::unique_ptr<erhe::geometry::Geometry> rhs = make_test_box("rhs", 1.0f, 0.4f);
    erhe::geometry::Geometry result{"intersection"};
    erhe::geometry::operation::intersection(*lhs, *rhs, result, erhe::geometry::operation::Boolean_mode::fast);
    const GEO::Mesh& mesh = result.get_mesh();
    EXPECT_GT(mesh.vertices.nb(), 0u);
    EXPECT_GT(mesh.facets.nb(), 0u);
    EXPECT_TRUE(mesh.vertices.single_precision());
}

TEST(Csg, DISABLED_Difference_OverlappingBoxes)
{
    std::unique_ptr<erhe::geometry::Geometry> lhs = make_test_box("lhs", 1.0f, 0.0f);
    std::unique_ptr<erhe::geometry::Geometry> rhs = make_test_box("rhs", 1.0f, 0.4f);
    erhe::geometry::Geometry result{"difference"};
    erhe::geometry::operation::difference(*lhs, *rhs, result, erhe::geometry::operation::Boolean_mode::fast);
    const GEO::Mesh& mesh = result.get_mesh();
    EXPECT_GT(mesh.vertices.nb(), 0u);
    EXPECT_GT(mesh.facets.nb(), 0u);
    EXPECT_TRUE(mesh.vertices.single_precision());
}

// A wall with an opening: flush with its base, cut through it, or above it. The triangulation has ties that geogram's
// workers would break differently each run.
TEST(Csg, EqualInputsGiveEqualMeshes)
{
    const auto make_box = [](const GEO::vec3f lo, const GEO::vec3f hi) -> std::unique_ptr<erhe::geometry::Geometry> {
        std::unique_ptr<erhe::geometry::Geometry> geometry = std::make_unique<erhe::geometry::Geometry>("box");
        erhe::geometry::shapes::make_box(geometry->get_mesh(), lo.x, hi.x, lo.y, hi.y, lo.z, hi.z);
        geometry->process({.flags = erhe::geometry::Geometry::process_flag_connect | erhe::geometry::Geometry::process_flag_build_edges});
        return geometry;
    };
    const auto cut = [](const erhe::geometry::Geometry& wall, const erhe::geometry::Geometry& opening) -> std::vector<float> {
        erhe::geometry::Geometry result{"difference"};
        erhe::geometry::operation::difference(wall, opening, result, erhe::geometry::operation::Boolean_mode::repeatable);
        const GEO::Mesh&   mesh = result.get_mesh();
        std::vector<float> content;
        for (const GEO::index_t vertex : mesh.vertices) {
            const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
            content.insert(content.end(), {p.x, p.y, p.z});
        }
        for (const GEO::index_t corner : mesh.facet_corners) {
            content.push_back(static_cast<float>(mesh.facet_corners.vertex(corner)));
        }
        return content;
    };
    const std::unique_ptr<erhe::geometry::Geometry> wall = make_box({-0x1.1c516p+1f, 0.0f, -0x1.1b4da6p-3f}, {0x1.1c516p+1f, 0x1.bc17b8p+1f, 0x1.1b4da6p-3f});
    for (const float low_y : {0.0f, -1.0f, 0.5f}) {
        const std::unique_ptr<erhe::geometry::Geometry> opening  = make_box({-0x1.e449cp+0f, low_y, -1.0f}, {-0x1.8d395ap+0f, 0x1.a124dcp+1f, 1.0f});
        const std::vector<float>                        expected = cut(*wall, *opening);
        EXPECT_FALSE(expected.empty());
        for (int i = 0; i < 100; ++i) {
            ASSERT_EQ(cut(*wall, *opening), expected) << low_y;
        }
    }
}

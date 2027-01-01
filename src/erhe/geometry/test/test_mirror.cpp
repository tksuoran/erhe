#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/operation/dissolve.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/mirror.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <vector>

// doc/erhe/geometry.md "Mirror"
namespace {

using erhe::geometry::Geometry;
using erhe::geometry::get_pointf;
using erhe::geometry::operation::mirror;
using erhe::geometry::operation::Mirror_options;
using erhe::geometry::operation::Mirror_original;
using erhe::geometry::operation::Mirror_result;

// make_box facet order: 0 x+, 1 y+, 2 z+, 3 x-, 4 y-, 5 z-.
constexpr GEO::index_t c_left = 3;

// A box from 0 to 1 in x, -0.5 to 0.5 in y and z.
[[nodiscard]] auto make_half() -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("half");
    erhe::geometry::shapes::make_box(geometry->get_mesh(), 0.0f, 1.0f, -0.5f, 0.5f, -0.5f, 0.5f);
    geometry->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    erhe::geometry::shapes::tag_box_sides(*geometry);
    return geometry;
}

[[nodiscard]] auto get_report(const Geometry& geometry) -> erhe::geometry::Mesh_report
{
    erhe::geometry::Mesh_report_scratch scratch;
    erhe::geometry::Mesh_report         report;
    erhe::geometry::compute_mesh_report(geometry, scratch, report);
    return report;
}

[[nodiscard]] auto count_tagged(const Geometry& geometry, const char* const name) -> std::size_t
{
    const uint64_t mask = geometry.get_facet_tag_names().get_mask(name);
    return static_cast<std::size_t>(std::ranges::count_if(geometry.get_facet_tags(), [mask](const uint64_t tags) { return (tags & mask) != 0; }));
}

void expect_box(const Geometry& geometry, const double volume)
{
    const erhe::geometry::Mesh_report report = get_report(geometry);
    EXPECT_TRUE(report.closed);
    EXPECT_EQ(report.non_manifold_edge_count, 0u);
    EXPECT_EQ(report.inconsistent_edge_count, 0u);
    EXPECT_EQ(report.components.size(), 1u);
    EXPECT_NEAR(report.volume.value_or(0.0), volume, 1.0e-5);
}

} // anonymous namespace

TEST(Mirror, a_mesh_cut_at_the_plane_becomes_closed)
{
    const std::unique_ptr<Geometry> half = make_half();
    erhe::geometry::operation::Geometry_component_selection selection;
    selection.facets = {c_left};
    Geometry open{"open"};
    erhe::geometry::operation::delete_components(*half, open, selection, erhe::geometry::Delete_context::faces);
    for (const Geometry* const source : {static_cast<const Geometry*>(half.get()), static_cast<const Geometry*>(&open)}) {
        Geometry      result{"result"};
        Mirror_result report;
        mirror(*source, result, {}, &report);
        ASSERT_EQ(report.refusal, "");
        expect_box(result, 2.0);
        EXPECT_EQ(result.get_mesh().facets.nb(), 10u);
        EXPECT_EQ(result.get_mesh().vertices.nb(), 12u);
        EXPECT_FALSE(report.halves_overlap);
        EXPECT_EQ(report.non_manifold_edge_count, 0u);
        EXPECT_EQ(report.removed_plane_facet_count, (source == half.get()) ? 1u : 0u);
        EXPECT_EQ(count_tagged(result, "mirrored"), 5u);
        EXPECT_EQ(count_tagged(result, "top"), 2u);
        EXPECT_EQ(count_tagged(result, "left"), 0u);
    }
}

TEST(Mirror, a_seam_near_the_plane_is_moved_onto_it)
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("near");
    erhe::geometry::shapes::make_box(geometry->get_mesh(), 0.001f, 1.0f, -0.5f, 0.5f, -0.5f, 0.5f);
    geometry->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    Geometry      result{"result"};
    Mirror_result report;
    mirror(*geometry, result, {.weld_distance = 0.01f}, &report);
    expect_box(result, 2.0);
    std::size_t on_plane = 0;
    for (const GEO::index_t vertex : result.get_mesh().vertices) {
        on_plane += (get_pointf(result.get_mesh().vertices, vertex).x == 0.0f) ? 1 : 0;
    }
    EXPECT_EQ(on_plane, 4u);
    EXPECT_FALSE(result.has_facet_tags()); // the source has none
    // Without the weld the halves stay apart, and the faces at the plane stay.
    mirror(*geometry, result, {.weld_distance = 0.0f}, &report);
    EXPECT_EQ(get_report(result).components.size(), 2u);
    EXPECT_EQ(result.get_mesh().facets.nb(), 12u);
}

TEST(Mirror, the_reflection_alone)
{
    const std::unique_ptr<Geometry> half = make_half();
    Geometry      result{"result"};
    Mirror_result report;
    mirror(*half, result, {.point = GEO::vec3f{-1.0f, 0.0f, 0.0f}, .normal = GEO::vec3f{2.0f, 0.0f, 0.0f}, .original = Mirror_original::removed}, &report);
    expect_box(result, 1.0);
    EXPECT_EQ(result.get_mesh().facets.nb(), 6u);
    EXPECT_EQ(report.mirrored_facets, (std::vector<GEO::index_t>{0, 1, 2, 3, 4, 5}));
    EXPECT_NEAR(get_report(result).bounds_min.x, -3.0f, 1.0e-6f);
    EXPECT_NEAR(get_report(result).bounds_max.x, -2.0f, 1.0e-6f);
    EXPECT_EQ(count_tagged(result, "mirrored"), 6u);
    EXPECT_FALSE(report.halves_overlap);
}

TEST(Mirror, crossing_the_plane_is_told)
{
    const std::unique_ptr<Geometry> half = make_half();
    Geometry      result{"result"};
    Mirror_result report;
    mirror(*half, result, {.point = GEO::vec3f{0.5f, 0.0f, 0.0f}}, &report);
    EXPECT_TRUE(report.halves_overlap);
    EXPECT_EQ(result.get_mesh().facets.nb(), 12u);
    mirror(*half, result, {.normal = GEO::vec3f{0.0f, 0.0f, 0.0f}}, &report);
    EXPECT_EQ(report.refusal, "The normal of the plane is not a direction");
    mirror(*half, result, {.weld_distance = -1.0f}, &report);
    EXPECT_EQ(report.refusal, "The weld distance is -1; it takes 0 or more");
}

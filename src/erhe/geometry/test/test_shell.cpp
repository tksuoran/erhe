#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/operation/dissolve.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/shell.hpp"
#include "erhe_geometry/self_intersection.hpp"
#include "erhe_geometry/shapes/box.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <set>
#include <string>
#include <vector>

// doc/erhe/geometry.md "Shell"
namespace {

using erhe::geometry::Geometry;
using erhe::geometry::get_pointf;
using erhe::geometry::operation::shell;
using erhe::geometry::operation::Shell_result;
using erhe::geometry::operation::Shell_side;

constexpr uint64_t c_edge_flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges;

// make_box facet order: 0 x+, 1 y+, 2 z+, 3 x-, 4 y-, 5 z-.
constexpr GEO::index_t c_top = 1;

[[nodiscard]] auto make_box(const float x, const float y, const float z) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("box");
    erhe::geometry::shapes::make_box(geometry->get_mesh(), x, y, z);
    geometry->process({.flags = c_edge_flags});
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

[[nodiscard]] auto count_tagged(const Geometry& geometry, const char* const with, const char* const without = nullptr) -> std::size_t
{
    const uint64_t with_mask    = geometry.get_facet_tag_names().get_mask(with);
    const uint64_t without_mask = (without != nullptr) ? geometry.get_facet_tag_names().get_mask(without) : 0;
    return static_cast<std::size_t>(std::ranges::count_if(geometry.get_facet_tags(), [=](const uint64_t tags) {
        return ((tags & with_mask) != 0) && ((tags & without_mask) == 0);
    }));
}

void expect_closed(const Geometry& geometry)
{
    const erhe::geometry::Mesh_report report = get_report(geometry);
    EXPECT_TRUE(report.closed);
    EXPECT_EQ(report.non_manifold_edge_count, 0u);
    EXPECT_EQ(report.inconsistent_edge_count, 0u);
}

} // anonymous namespace

TEST(Shell, a_closed_box_becomes_hollow)
{
    const std::unique_ptr<Geometry> box = make_box(2.0f, 3.0f, 4.0f);
    for (const auto& [side, volume] : {
        std::pair{Shell_side::inward,  (2.0 * 3.0 * 4.0) - (1.8 * 2.8 * 3.8)},
        std::pair{Shell_side::outward, (2.2 * 3.2 * 4.2) - (2.0 * 3.0 * 4.0)},
        std::pair{Shell_side::both,    (2.1 * 3.1 * 4.1) - (1.9 * 2.9 * 3.9)}
    }) {
        Geometry     result{"result"};
        Shell_result report;
        shell(*box, result, {}, {.thickness = 0.1f, .side = side}, &report);
        ASSERT_EQ(report.refusal, "");
        expect_closed(result);
        EXPECT_EQ(get_report(result).components.size(), 2u);
        EXPECT_NEAR(get_report(result).volume.value_or(0.0), volume, 1.0e-4);
        EXPECT_EQ(result.get_mesh().facets.nb(), 12u);
        EXPECT_EQ(report.inner_facets, (std::vector<GEO::index_t>{6, 7, 8, 9, 10, 11}));
        EXPECT_TRUE(report.rim_facets.empty());
        EXPECT_EQ(report.turned_edge_count, 0u);
        EXPECT_EQ(count_tagged(result, "inner"), 6u);
        EXPECT_EQ(count_tagged(result, "top"), 2u);
        EXPECT_EQ(count_tagged(result, "top", "inner"), 1u);
    }
    EXPECT_EQ(box->get_mesh().facets.nb(), 6u); // the source stays
}

TEST(Shell, an_open_box)
{
    const std::unique_ptr<Geometry> box = make_box(2.0f, 3.0f, 4.0f);
    Geometry     result{"result"};
    Shell_result report;
    shell(*box, result, {c_top}, {.thickness = 0.1f}, &report);
    expect_closed(result);
    EXPECT_EQ(get_report(result).components.size(), 1u);
    EXPECT_NEAR(get_report(result).volume.value_or(0.0), (2.0 * 3.0 * 4.0) - (1.8 * 2.9 * 3.8), 1.0e-4);
    EXPECT_EQ(result.get_mesh().facets.nb(), 5u + 5u + 4u);
    EXPECT_EQ(report.rim_facets, (std::vector<GEO::index_t>{10, 11, 12, 13}));
    EXPECT_EQ(count_tagged(result, "rim"), 4u);
    for (const GEO::index_t facet : report.rim_facets) {
        EXPECT_EQ(result.get_facet_tags()[facet], result.get_facet_tag_names().get_mask("rim"));
        const GEO::vec3f normal = result.get_attributes().corner_normal.get(result.get_mesh().facets.corners_begin(facet));
        EXPECT_NEAR(normal.y, 1.0f, 1.0e-5f);
    }
    EXPECT_EQ(count_tagged(result, "top"), 0u);
    EXPECT_EQ(count_tagged(result, "bottom", "inner"), 1u);
    EXPECT_EQ(report.turned_edge_count, 0u);
    // The same from a mesh that was open already.
    erhe::geometry::operation::Geometry_component_selection selection;
    selection.facets = {c_top};
    Geometry open{"open"};
    erhe::geometry::operation::delete_components(*box, open, selection, erhe::geometry::Delete_context::faces);
    Geometry from_open{"from open"};
    shell(open, from_open, {}, {.thickness = 0.1f});
    EXPECT_NEAR(get_report(from_open).volume.value_or(0.0), get_report(result).volume.value_or(1.0), 1.0e-4);
    expect_closed(from_open);
}

TEST(Shell, faces_that_touch_in_a_vertex_stay_apart)
{
    // Two quads that share one vertex.
    Geometry   geometry{"pinch"};
    GEO::Mesh& mesh = geometry.get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(7);
    const GEO::vec3f points[7] = {{0, 0, 0}, {1, 0, 0}, {1, 1, 0}, {0, 1, 0}, {2, 1, 0}, {2, 2, 0}, {1, 2, 0}};
    for (GEO::index_t v = 0; v < 7; ++v) {
        erhe::geometry::set_pointf(mesh.vertices, v, points[v]);
    }
    mesh.facets.create_quad(0, 1, 2, 3);
    mesh.facets.create_quad(2, 4, 5, 6);
    geometry.process({.flags = c_edge_flags});
    Geometry     result{"result"};
    Shell_result report;
    shell(geometry, result, {}, {.thickness = 0.1f}, &report);
    expect_closed(result);
    EXPECT_EQ(get_report(result).components.size(), 2u);
    EXPECT_EQ(result.get_mesh().vertices.nb(), 16u);
    EXPECT_NEAR(get_report(result).volume.value_or(0.0), 0.2, 1.0e-5);
}

TEST(Shell, too_thick_is_told)
{
    const std::unique_ptr<Geometry> box = make_box(2.0f, 2.0f, 2.0f);
    Geometry     result{"result"};
    Shell_result report;
    shell(*box, result, {}, {.thickness = 0.9f}, &report);
    EXPECT_EQ(report.turned_edge_count, 0u);
    shell(*box, result, {}, {.thickness = 1.5f}, &report);
    EXPECT_EQ(report.turned_edge_count, 12u);
    // The pairwise test sees nothing here: the inverted inner cube crosses neither itself nor the outer one.
    EXPECT_FALSE(erhe::geometry::has_self_intersections(result.get_mesh()));
}

TEST(Shell, refusals)
{
    const std::unique_ptr<Geometry> box = make_box(1.0f, 1.0f, 1.0f);
    Geometry     result{"result"};
    Shell_result report;
    shell(*box, result, {}, {.thickness = 0.0f}, &report);
    EXPECT_EQ(report.refusal, "The thickness is 0; it takes more than 0");
    shell(*box, result, {}, {.miter_limit = 0.5f}, &report);
    EXPECT_EQ(report.refusal, "The miter limit is 0.5; it takes 1 or more");

    std::unique_ptr<Geometry> flipped = make_box(1.0f, 1.0f, 1.0f);
    flipped->get_mesh().facets.flip(c_top);
    flipped->process({.flags = c_edge_flags});
    shell(*flipped, result, {}, {}, &report);
    EXPECT_NE(report.refusal.find("opposite sides"), std::string::npos);

    std::unique_ptr<Geometry> fin = make_box(1.0f, 1.0f, 1.0f);
    const GEO::index_t v = fin->get_mesh().vertices.create_vertices(1);
    erhe::geometry::set_pointf(fin->get_mesh().vertices, v, GEO::vec3f{2.0f, 2.0f, 2.0f});
    const GEO::index_t first = fin->get_mesh().facets.corners_begin(c_top);
    fin->get_mesh().facets.create_triangle(fin->get_mesh().facet_corners.vertex(first), fin->get_mesh().facet_corners.vertex(first + 1), v);
    fin->process({.flags = c_edge_flags});
    shell(*fin, result, {}, {}, &report);
    EXPECT_NE(report.refusal.find("more than two faces"), std::string::npos);
    EXPECT_EQ(result.get_mesh().facets.nb(), 0u);
}

TEST(Shell, sharpness_and_miter_limit)
{
    std::unique_ptr<Geometry> box = make_box(2.0f, 2.0f, 2.0f);
    const GEO::index_t a = box->get_mesh().edges.vertex(0, 0);
    const GEO::index_t b = box->get_mesh().edges.vertex(0, 1);
    box->set_edge_sharpness(a, b, 2.0f);
    Geometry     result{"result"};
    Shell_result report;
    shell(*box, result, {}, {.thickness = 0.1f}, &report);
    std::size_t sharp = 0;
    for (const GEO::index_t edge : result.get_mesh().edges) {
        sharp += result.get_attributes().edge_sharpness.try_get(edge).has_value() ? 1 : 0;
    }
    EXPECT_EQ(sharp, 2u);
    EXPECT_EQ(report.limited_vertex_count, 0u);
    shell(*box, result, {}, {.thickness = 0.1f, .miter_limit = 1.0f}, &report);
    EXPECT_EQ(report.limited_vertex_count, 8u);
    // A flat face reaches the thickness with a move of exactly one thickness: nothing is held.
    shell(*box, result, {0, 2, 3, 4, 5}, {.thickness = 0.1f, .miter_limit = 1.0f}, &report);
    EXPECT_EQ(report.limited_vertex_count, 0u);
}

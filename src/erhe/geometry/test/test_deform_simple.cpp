#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/mesh_report.hpp"
#include "erhe_geometry/operation/decimate.hpp"
#include "erhe_geometry/operation/deform_simple.hpp"
#include "erhe_geometry/operation/slice.hpp"
#include "erhe_geometry/shapes/box.hpp"
#include "erhe_geometry/shapes/sphere.hpp"
#include "erhe_geometry/shapes/torus.hpp"

#include <geogram/mesh/mesh.h>
#include <gtest/gtest.h>
#include <glm/gtc/constants.hpp>

#include <algorithm>
#include <array>
#include <cmath>
#include <memory>
#include <vector>

// doc/erhe/geometry.md "Slice", "Bend, twist and taper" and "Decimate"
namespace {

using erhe::geometry::Geometry;
using erhe::geometry::get_pointf;
using erhe::geometry::operation::Decimate_borders;
using erhe::geometry::operation::Decimate_options;
using erhe::geometry::operation::Decimate_result;
using erhe::geometry::operation::Decimate_target;
using erhe::geometry::operation::Deform_mode;
using erhe::geometry::operation::Deform_options;
using erhe::geometry::operation::Deform_result;
using erhe::geometry::operation::Mesh_axis;

// A box 1 x 4 x 1 about the origin with tags and flat corner normals.
[[nodiscard]] auto make_bar(const GEO::vec3i& subdivisions = GEO::vec3i{0, 0, 0}) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("bar");
    erhe::geometry::shapes::make_box(geometry->get_mesh(), GEO::vec3f{1.0f, 4.0f, 1.0f}, subdivisions, 1.0f);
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

[[nodiscard]] auto deform(const Geometry& source, const Deform_options& options, Deform_result& report) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> result = std::make_unique<Geometry>("deformed");
    erhe::geometry::operation::deform_simple(source, *result, options, &report);
    return result;
}

// An outline in (x, y), counter-clockwise, as the front and the back of a solid 1 thick along z: two facets that need not be convex.
[[nodiscard]] auto make_profile_solid(const std::vector<glm::vec2>& outline) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("profile");
    GEO::Mesh&                mesh     = geometry->get_mesh();
    const GEO::index_t        count    = static_cast<GEO::index_t>(outline.size());
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(2 * count);
    const GEO::index_t front = mesh.facets.create_polygon(count);
    const GEO::index_t back  = mesh.facets.create_polygon(count);
    for (GEO::index_t i = 0; i < count; ++i) {
        erhe::geometry::set_pointf(mesh.vertices, i,         GEO::vec3f{outline[i].x, outline[i].y, 1.0f});
        erhe::geometry::set_pointf(mesh.vertices, i + count, GEO::vec3f{outline[i].x, outline[i].y, 0.0f});
        mesh.facets.set_vertex(front, i, i);
        mesh.facets.set_vertex(back,  i, (count - 1 - i) + count);
    }
    for (GEO::index_t i = 0; i < count; ++i) {
        const GEO::index_t next = (i + 1) % count;
        mesh.facets.create_quad(i, i + count, next + count, next);
    }
    geometry->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    return geometry;
}

// A sphere (genus 0) or a torus (genus 1) with its texture coordinate seams.
[[nodiscard]] auto make_round(const int genus) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("round");
    geometry->get_mesh().vertices.set_single_precision();
    if (genus == 0) {
        erhe::geometry::shapes::make_sphere(geometry->get_mesh(), 0.45f, 32, 16);
    } else {
        erhe::geometry::shapes::make_torus(geometry->get_mesh(), 1.0f, 0.25f, 32, 16);
    }
    geometry->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    return geometry;
}

// Decimates at small ratios and expects the surface to stay what it was.
void expect_same_surface(const Geometry& source)
{
    const erhe::geometry::Mesh_report before = get_report(source);
    for (const float ratio : {0.5f, 0.2f, 0.1f, 0.05f, 0.02f, 0.01f}) {
        Geometry        result{"decimated"};
        Decimate_result report;
        erhe::geometry::operation::decimate_by_simplification(source, result, {.ratio = ratio}, {}, &report);
        EXPECT_EQ(report.refusal, "") << ratio;
        const erhe::geometry::Mesh_report after = get_report(result);
        EXPECT_TRUE(after.closed) << ratio;
        EXPECT_EQ(after.components.size(), before.components.size()) << ratio;
        EXPECT_EQ(after.genus, before.genus) << ratio;
        EXPECT_GT(after.volume.value_or(0.0), 0.0) << ratio;
        EXPECT_LT(report.triangle_count, report.source_triangle_count) << ratio;
    }
}

} // anonymous namespace

TEST(Slice, planes_cut_every_facet_that_crosses_them)
{
    const std::unique_ptr<Geometry> bar = make_bar();
    Geometry                                result{"sliced"};
    erhe::geometry::operation::Slice_result report;
    const std::array<double, 4>             positions{-3.0, -1.0, 1.0, 2.0}; // the outer ones cut nothing
    erhe::geometry::operation::slice(*bar, result, Mesh_axis::y, positions, &report);
    EXPECT_EQ(result.get_mesh().facets.nb(), 6u + (4u * 2u));
    EXPECT_EQ(result.get_mesh().vertices.nb(), 16u);
    EXPECT_EQ(report.source_facets.size(), result.get_mesh().facets.nb());
    EXPECT_EQ(count_tagged(result, "right"), 3u);
    EXPECT_TRUE(get_report(result).closed);
    EXPECT_NEAR(get_report(result).volume.value_or(0.0), 4.0, 1.0e-5);
    EXPECT_FALSE(result.get_mesh().facets.attributes().is_defined("slice_source_facet"));
}

TEST(Slice, facets_that_are_not_convex)
{
    class Case
    {
    public:
        const char*            name;
        std::vector<glm::vec2> outline;
        Mesh_axis              axis;
        std::vector<double>    positions;
        std::size_t            front_pieces; // of the outline
    };
    const std::vector<glm::vec2> angle{{0.0f, 0.0f}, {3.0f, 0.0f}, {3.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 3.0f}, {0.0f, 3.0f}};
    // A back 1 high with three teeth; the last one is a point.
    const std::vector<glm::vec2> comb{
        {0.0f, 0.0f}, {5.0f, 0.0f}, {5.0f, 1.0f}, {4.5f, 3.0f}, {4.0f, 1.0f}, {3.0f, 1.0f}, {3.0f, 3.0f}, {2.0f, 3.0f}, {2.0f, 1.0f}, {1.0f, 1.0f}, {1.0f, 2.0f}, {0.0f, 2.0f}
    };
    for (const Case& c : {
        Case{"angle, through the leg",          angle, Mesh_axis::y, {2.0},                2},
        Case{"angle, along an edge",            angle, Mesh_axis::y, {1.0},                2}, // from a corner, where the outline turns inward
        Case{"angle, along the other edge",     angle, Mesh_axis::x, {1.0},                2},
        Case{"angle, several planes",           angle, Mesh_axis::x, {0.5, 1.0, 2.0},      4},
        Case{"comb, through three teeth",       comb,  Mesh_axis::y, {1.5},                4},
        Case{"comb, through two teeth",         comb,  Mesh_axis::y, {2.5},                3},
        Case{"comb, at the roots",              comb,  Mesh_axis::y, {1.0},                4},
        Case{"comb, at the end of a tooth",     comb,  Mesh_axis::y, {2.0},                3},
        Case{"comb, all of them",               comb,  Mesh_axis::y, {0.5, 1.0, 1.5, 2.0, 2.5}, 12},
        Case{"comb, upright through the point", comb,  Mesh_axis::x, {4.5},                2},
        Case{"comb, upright along the teeth",   comb,  Mesh_axis::x, {1.0, 2.0, 3.0, 4.0}, 5}
    }) {
        SCOPED_TRACE(c.name);
        const std::unique_ptr<Geometry>         solid = make_profile_solid(c.outline);
        Geometry                                result{"sliced"};
        erhe::geometry::operation::Slice_result report;
        erhe::geometry::operation::slice(*solid, result, c.axis, c.positions, &report);
        EXPECT_TRUE(get_report(result).closed);
        EXPECT_EQ(get_report(result).facet_without_area_count, 0u);
        EXPECT_NEAR(get_report(result).volume.value_or(0.0), get_report(*solid).volume.value_or(1.0), 1.0e-5);
        EXPECT_NEAR(get_report(result).area, get_report(*solid).area, 1.0e-5);
        EXPECT_EQ(std::ranges::count(report.source_facets, GEO::index_t{0}), static_cast<std::ptrdiff_t>(c.front_pieces));
        EXPECT_EQ(std::ranges::count(report.source_facets, GEO::index_t{1}), static_cast<std::ptrdiff_t>(c.front_pieces));
        for (const GEO::index_t facet : result.get_mesh().facets) {
            for (const double position : c.positions) {
                bool has_below = false;
                bool has_above = false;
                for (const GEO::index_t corner : result.get_mesh().facets.corners(facet)) {
                    const double height = get_pointf(result.get_mesh().vertices, result.get_mesh().facet_corners.vertex(corner))[static_cast<int>(c.axis)];
                    has_below = has_below || (height < (position - 1.0e-5));
                    has_above = has_above || (height > (position + 1.0e-5));
                }
                EXPECT_FALSE(has_below && has_above) << "facet " << facet << " at " << position;
            }
        }
    }
}

TEST(Deform_simple, twist_keeps_the_mesh_closed_and_its_volume)
{
    const std::unique_ptr<Geometry> bar = make_bar();
    Deform_result report;
    const std::unique_ptr<Geometry> twisted = deform(*bar, {.mode = Deform_mode::twist, .cuts = 256, .angle = 90.0}, report);
    EXPECT_EQ(report.refusal, "");
    EXPECT_TRUE(get_report(*twisted).closed);
    EXPECT_NEAR(get_report(*twisted).volume.value_or(0.0), 4.0, 1.0e-2);
    EXPECT_EQ(count_tagged(*twisted, "top"), 1u);
    // A quarter turn over the range: the top has turned, the bottom has not.
    EXPECT_NEAR(get_report(*twisted).bounds_max.y, 2.0, 1.0e-5);
}

TEST(Deform_simple, bend_of_a_bar_follows_the_arc)
{
    const std::unique_ptr<Geometry> bar = make_bar();
    Deform_result report;
    const std::unique_ptr<Geometry> bent = deform(*bar, {.mode = Deform_mode::bend, .cuts = 64, .angle = 90.0}, report);
    EXPECT_EQ(report.refusal, "");
    EXPECT_EQ(report.folded_vertex_count, 0u);
    EXPECT_TRUE(get_report(*bent).closed);
    EXPECT_NEAR(get_report(*bent).volume.value_or(0.0), 4.0, 1.0e-3); // Pappus: the middle line keeps its length
    // The end of the middle line: on the arc of radius 4 / (pi / 2) that starts at (0, -2).
    const double radius = 4.0 / glm::half_pi<double>();
    double       top_x  = 0.0;
    double       top_y  = 0.0;
    std::size_t  count  = 0;
    for (const GEO::index_t vertex : bent->get_mesh().vertices) {
        const GEO::vec3f p = get_pointf(bent->get_mesh().vertices, vertex);
        if (std::abs(p.x - radius) < 1.0e-4) {
            top_x += p.x;
            top_y += p.y;
            ++count;
        }
    }
    ASSERT_EQ(count, 4u);
    EXPECT_NEAR(top_x / count, radius, 1.0e-4);
    EXPECT_NEAR(top_y / count, radius - 2.0, 1.0e-4);
    // A bend past its own center is told.
    const std::unique_ptr<Geometry> folded = deform(*bar, {.mode = Deform_mode::bend, .cuts = 8, .angle = 720.0}, report);
    EXPECT_GT(report.folded_vertex_count, 0u);
}

TEST(Deform_simple, beyond_the_limits_the_mesh_moves_rigidly)
{
    const std::unique_ptr<Geometry> bar = make_bar();
    Deform_result report;
    const std::unique_ptr<Geometry> tapered = deform(
        *bar, {.mode = Deform_mode::taper, .limits = std::pair{-1.0, 1.0}, .cuts = 1, .end_scale = {0.5, 0.5}}, report
    );
    EXPECT_EQ(report.refusal, "");
    EXPECT_TRUE(get_report(*tapered).closed);
    // 1 at y -2 .. -1, 1 to 0.5 at -1 .. 1 with the middle cut, 0.25 at 1 .. 2.
    EXPECT_NEAR(get_report(*tapered).volume.value_or(0.0), 1.0 + (2.0 * (1.0 + 0.25 + 0.5) / 3.0) + 0.25, 1.0e-5);
}

TEST(Deform_simple, identity_and_refusals)
{
    const std::unique_ptr<Geometry> bar = make_bar();
    EXPECT_TRUE(erhe::geometry::operation::is_identity({.mode = Deform_mode::twist, .cuts = 3}));
    Deform_result report;
    EXPECT_EQ(deform(*bar, {.mode = Deform_mode::taper, .cuts = 3}, report)->get_mesh().facets.nb(), 6u);
    static_cast<void>(deform(*bar, {.mode = Deform_mode::bend, .axis = Mesh_axis::x, .toward = Mesh_axis::x, .angle = 1.0}, report));
    EXPECT_EQ(report.refusal, "A bend takes a direction that is not its axis");
    static_cast<void>(deform(*bar, {.mode = Deform_mode::taper, .end_scale = {0.0, 1.0}}, report));
    EXPECT_EQ(report.refusal, "The scale at the end takes more than 0");
    static_cast<void>(deform(*bar, {.mode = Deform_mode::twist, .limits = std::pair{1.0, 1.0}, .angle = 1.0}, report));
    EXPECT_EQ(report.refusal, "The limits are 1 to 1; the low one takes less than the high one");
}

TEST(Deform_simple, corner_normals_turn_with_the_surface)
{
    const std::unique_ptr<Geometry> bar = make_bar();
    Geometry shown{"shown"};
    shown.copy_with_transform(*bar, GEO::create_scaling_matrix(1.0f));
    for (const GEO::index_t facet : shown.get_mesh().facets) {
        const GEO::vec3f n = GEO::normalize(erhe::geometry::mesh_facet_normalf(bar->get_mesh(), facet));
        for (const GEO::index_t corner : shown.get_mesh().facets.corners(facet)) {
            shown.get_attributes().corner_normal.set(corner, n);
        }
    }
    Deform_result report;
    const std::unique_ptr<Geometry> bent = deform(shown, {.mode = Deform_mode::bend, .cuts = 8, .angle = 90.0}, report);
    // The top face looks along the end of the arc, which is the direction of +x.
    const uint64_t top = bent->get_facet_tag_names().get_mask("top");
    for (const GEO::index_t facet : bent->get_mesh().facets) {
        if ((bent->get_facet_tags()[facet] & top) == 0) {
            continue;
        }
        for (const GEO::index_t corner : bent->get_mesh().facets.corners(facet)) {
            const GEO::vec3f n = bent->get_attributes().corner_normal.try_get(corner).value_or(GEO::vec3f{0.0f, 0.0f, 0.0f});
            EXPECT_NEAR(n.x, 1.0f, 1.0e-5f);
            EXPECT_NEAR(n.y, 0.0f, 1.0e-5f);
        }
    }
}

TEST(Decimate, a_subdivided_box_keeps_its_shape_and_tags)
{
    const std::unique_ptr<Geometry> bar = make_bar(GEO::vec3i{4, 4, 4});
    Geometry        result{"decimated"};
    Decimate_result report;
    erhe::geometry::operation::decimate_by_simplification(*bar, result, {.target = Decimate_target::error, .error = 0.001f}, {}, &report);
    EXPECT_EQ(report.refusal, "");
    EXPECT_LT(report.triangle_count, report.source_triangle_count / 4);
    EXPECT_EQ(result.get_mesh().facets.nb(), report.triangle_count);
    EXPECT_TRUE(get_report(result).closed);
    EXPECT_NEAR(get_report(result).volume.value_or(0.0), 4.0, 1.0e-4);
    EXPECT_GT(count_tagged(result, "top"), 0u);
    EXPECT_GT(count_tagged(result, "left"), 0u);
    EXPECT_EQ(count_tagged(result, "top") + count_tagged(result, "bottom") + count_tagged(result, "left") + count_tagged(result, "right") + count_tagged(result, "front") + count_tagged(result, "back"), report.triangle_count);
}

TEST(Decimate, ratio_refusals_and_repeatability)
{
    const std::unique_ptr<Geometry> bar = make_bar(GEO::vec3i{4, 4, 4});
    Decimate_result report;
    std::array<std::vector<float>, 2> points;
    for (std::vector<float>& out : points) {
        Geometry result{"decimated"};
        erhe::geometry::operation::decimate_by_simplification(*bar, result, {.ratio = 0.5f, .borders = Decimate_borders::locked}, {}, &report);
        EXPECT_LE(report.triangle_count, (report.source_triangle_count / 2) + 2);
        EXPECT_TRUE(get_report(result).closed);
        for (const GEO::index_t vertex : result.get_mesh().vertices) {
            const GEO::vec3f p = get_pointf(result.get_mesh().vertices, vertex);
            out.insert(out.end(), {p.x, p.y, p.z});
        }
    }
    EXPECT_EQ(points[0], points[1]);
    Geometry refused{"refused"};
    erhe::geometry::operation::decimate_by_simplification(*bar, refused, {.ratio = 0.0f}, {}, &report);
    EXPECT_EQ(report.refusal, "The ratio is 0; it takes more than 0 and at most 1");
    EXPECT_EQ(refused.get_mesh().facets.nb(), 0u);
}

TEST(Decimate, a_closed_mesh_stays_closed_at_small_ratios)
{
    const std::unique_ptr<Geometry> sphere = make_round(0);
    const std::unique_ptr<Geometry> torus  = make_round(1);
    expect_same_surface(*sphere);
    expect_same_surface(*torus);
    Geometry both{"both"};
    both.copy_with_transform(*torus, GEO::create_scaling_matrix(1.0f));
    GEO::mat4f beside = GEO::create_scaling_matrix(1.0f);
    beside(0, 3) = 3.0f;
    both.merge_with_transform(*sphere, beside);
    both.process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    expect_same_surface(both);
}

TEST(Decimate, a_closed_mesh_without_closed_triangles_is_refused)
{
    // Two quads back to back: both are cut along the same diagonal.
    Geometry   pillow{"pillow"};
    GEO::Mesh& mesh = pillow.get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(4);
    erhe::geometry::set_pointf(mesh.vertices, 0, GEO::vec3f{0.0f, 0.0f, 0.0f});
    erhe::geometry::set_pointf(mesh.vertices, 1, GEO::vec3f{1.0f, 0.0f, 0.0f});
    erhe::geometry::set_pointf(mesh.vertices, 2, GEO::vec3f{1.0f, 1.0f, 0.0f});
    erhe::geometry::set_pointf(mesh.vertices, 3, GEO::vec3f{0.0f, 1.0f, 0.0f});
    mesh.facets.create_quad(0, 1, 2, 3);
    mesh.facets.create_quad(0, 3, 2, 1);
    pillow.process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    ASSERT_TRUE(get_report(pillow).closed);
    Geometry        result{"decimated"};
    Decimate_result report;
    erhe::geometry::operation::decimate_by_simplification(pillow, result, {.ratio = 0.9f}, {}, &report);
    EXPECT_EQ(report.refusal, "The simplifier opened the closed mesh");
    EXPECT_EQ(result.get_mesh().facets.nb(), 0u);
}

TEST(Decimate, normals_stay_smooth_and_flat_where_the_source_shows_them)
{
    const std::unique_ptr<Geometry> sphere = make_round(0);
    for (const GEO::index_t corner : sphere->get_mesh().facet_corners) {
        const GEO::vec3f p = get_pointf(sphere->get_mesh().vertices, sphere->get_mesh().facet_corners.vertex(corner));
        sphere->get_attributes().corner_normal.set(corner, GEO::normalize(p));
    }
    Geometry smooth{"smooth"};
    erhe::geometry::operation::decimate_by_simplification(*sphere, smooth, {.ratio = 0.5f});
    for (const GEO::index_t corner : smooth.get_mesh().facet_corners) {
        const GEO::vec3f p = get_pointf(smooth.get_mesh().vertices, smooth.get_mesh().facet_corners.vertex(corner));
        const GEO::vec3f n = smooth.get_attributes().corner_normal.try_get(corner).value_or(GEO::vec3f{0.0f, 0.0f, 0.0f});
        EXPECT_NEAR(GEO::length(n - GEO::normalize(p)), 0.0f, 1.0e-5f);
    }

    const std::unique_ptr<Geometry> bar = make_bar(GEO::vec3i{4, 4, 4});
    for (const GEO::index_t facet : bar->get_mesh().facets) {
        const GEO::vec3f n = GEO::normalize(erhe::geometry::mesh_facet_normalf(bar->get_mesh(), facet));
        for (const GEO::index_t corner : bar->get_mesh().facets.corners(facet)) {
            bar->get_attributes().corner_normal.set(corner, n);
        }
    }
    Geometry flat{"flat"};
    erhe::geometry::operation::decimate_by_simplification(*bar, flat, {.target = Decimate_target::error, .error = 0.001f});
    ASSERT_GT(flat.get_mesh().facets.nb(), 0u);
    for (const GEO::index_t facet : flat.get_mesh().facets) {
        const GEO::vec3f n = GEO::normalize(erhe::geometry::mesh_facet_normalf(flat.get_mesh(), facet));
        for (const GEO::index_t corner : flat.get_mesh().facets.corners(facet)) {
            const GEO::vec3f shown = flat.get_attributes().corner_normal.try_get(corner).value_or(GEO::vec3f{0.0f, 0.0f, 0.0f});
            EXPECT_NEAR(GEO::length(shown - n), 0.0f, 1.0e-5f);
        }
    }
}

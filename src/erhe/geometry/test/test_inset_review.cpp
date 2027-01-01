// The cases that the review of the Inset Faces repair found (doc/plans/geometry_graph/inset_faces.md, step 5): each names what was wrong.
#include "solid_case_tools.hpp"

#include "erhe_geometry/edit_mesh.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/operation/geometry_operation.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

using erhe::geometry::Geometry;
using erhe::geometry::operation::Inset_faces_options;
using erhe::geometry::operation::Inset_faces_result;
using erhe::geometry::operation::Inset_overlap;
using namespace solid_case;

namespace {

using Facet_set = std::set<GEO::index_t>;

const std::string rim_tag{erhe::geometry::c_tag_rim};

class Review_run
{
public:
    Shape              result;
    Inset_faces_result report;
    Facet_set          remapped;
};

[[nodiscard]] auto inset(const Shape& source, const Facet_set& facets, const Inset_faces_options& options) -> Review_run
{
    Review_run                      run;
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    Geometry                        result{"inset"};
    erhe::geometry::operation::Geometry_component_selection source_selection;
    erhe::geometry::operation::Geometry_component_selection result_selection;
    source_selection.facets = facets;
    erhe::geometry::operation::Component_remap remap{&source_selection, &result_selection};
    erhe::geometry::operation::inset_faces(*geometry, result, facets, options, &run.report, &remap);
    run.result   = to_shape(result);
    run.remapped = result_selection.facets;
    return run;
}

[[nodiscard]] auto facets_of(const Shape& shape, const std::string& prefix) -> Facet_set
{
    Facet_set facets;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        if (has_tag_prefix(shape.tags[f], prefix)) {
            facets.insert(static_cast<GEO::index_t>(f));
        }
    }
    return facets;
}

[[nodiscard]] auto facet_area(const Shape& shape, const std::size_t f) -> double
{
    return 0.5 * GEO::length(newell(shape, shape.facets[f]));
}

// A box of nx x 1 x 1 whose faces are unit squares. Tags: top (z = 1), bottom, front (y = 0), back, left, right.
[[nodiscard]] auto make_box_of_squares(const int nx) -> Shape
{
    Shape shape;
    std::map<std::array<int, 3>, int> index;
    const auto vertex = [&shape, &index](const int x, const int y, const int z) -> int {
        const std::map<std::array<int, 3>, int>::const_iterator i = index.find({x, y, z});
        if (i != index.end()) {
            return i->second;
        }
        shape.points.push_back(Vec3{static_cast<double>(x), static_cast<double>(y), static_cast<double>(z)});
        index.emplace(std::array<int, 3>{x, y, z}, static_cast<int>(shape.points.size()) - 1);
        return static_cast<int>(shape.points.size()) - 1;
    };
    shape.add({vertex(0, 0, 0), vertex(0, 0, 1), vertex(0, 1, 1), vertex(0, 1, 0)}, "left");
    shape.add({vertex(nx, 0, 0), vertex(nx, 1, 0), vertex(nx, 1, 1), vertex(nx, 0, 1)}, "right");
    for (int x = 0; x < nx; ++x) {
        shape.add({vertex(x, 0, 1), vertex(x + 1, 0, 1), vertex(x + 1, 1, 1), vertex(x, 1, 1)}, "top");
        shape.add({vertex(x, 0, 0), vertex(x, 1, 0), vertex(x + 1, 1, 0), vertex(x + 1, 0, 0)}, "bottom");
        shape.add({vertex(x, 0, 0), vertex(x + 1, 0, 0), vertex(x + 1, 0, 1), vertex(x, 0, 1)}, "front");
        shape.add({vertex(x, 1, 0), vertex(x, 1, 1), vertex(x + 1, 1, 1), vertex(x + 1, 1, 0)}, "back");
    }
    return shape;
}

// The top facet over x .. x + 1.
[[nodiscard]] auto top_cell(const Shape& shape, const int x) -> GEO::index_t
{
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        if (has_tag_prefix(shape.tags[f], "top") && (std::abs(shape.points[shape.facets[f][0]].x - static_cast<double>(x)) < 1e-9)) {
            return static_cast<GEO::index_t>(f);
        }
    }
    return GEO::NO_INDEX;
}

[[nodiscard]] auto turned_about(Shape shape, const Vec3& axis, const double angle) -> Shape
{
    const Vec3 a = unit(axis);
    for (Vec3& p : shape.points) {
        p = (p * std::cos(angle)) + (GEO::cross(a, p) * std::sin(angle)) + (a * (GEO::dot(a, p) * (1.0 - std::cos(angle))));
    }
    return shape;
}

} // anonymous namespace

// R1. Edge rail, and the one rail of a fan is the continuation of an outline edge (the fold between the top and the front
// goes on past the cell taken): the vertex slides along the line of that outline edge by twice the thickness, so the rim
// of the edge has no width there. With a rail at both ends the rim has no area at any thickness. Before a7ed8cfe1 the flat
// edge between the two front squares counted as a second rail and none was taken (rims 0.11).
TEST(InsetReview, R1_a_rail_along_the_outline_gives_a_rim_without_area)
{
    const Shape               source = make_box_of_squares(3);
    const Inset_faces_options options{.edge_rail = true, .thickness = 0.1f, .outset = true};
    const Review_run          run = inset(source, Facet_set{top_cell(source, 1)}, options);
    ASSERT_EQ(run.report.rim_facets.size(), 4u);
    for (const GEO::index_t rim : run.report.rim_facets) {
        EXPECT_GT(facet_area(run.result, rim), 0.05) << describe(run.result, rim);
    }
    EXPECT_NONE(check_facets(run.result, Planarity::not_required));
}

// R2. The same fan on a turned solid: the limit is 5e-9 where the solid along the axes has 0.5, and the clamp then
// gives no inset. get_polygon_limit() takes the rounding of a coefficient that is zero by geometry as a root: the
// corner of the rim starts on the line of an edge (c0 = 0) and leaves it along that line (c1 = 0).
TEST(InsetReview, R2_the_limit_does_not_depend_on_how_the_solid_is_turned)
{
    const Shape               source = make_box_of_squares(2);
    const Shape               turned_source = turned_about(source, Vec3{1.0, 2.0, 3.0}, 0.7);
    const Inset_faces_options options{.edge_rail = true, .thickness = 0.1f, .outset = true};
    const Facet_set           facets{top_cell(source, 0)};
    const float               limit        = inset(source, facets, options).report.thickness_limit;
    const float               turned_limit = inset(turned_source, facets, options).report.thickness_limit;
    EXPECT_NEAR(turned_limit, limit, 1e-3 * limit);
    Inset_faces_options clamp = options;
    clamp.overlap = Inset_overlap::clamp;
    const Review_run run = inset(turned_source, facets, clamp);
    EXPECT_EQ(run.report.rim_facets.size(), 4u);
    EXPECT_NEAR(run.report.thickness_used, 0.1f, 1e-6);
}

// R3. Boundary off, and the region goes around a reflex corner of the mesh boundary: an L of three squares, the two of
// the left column taken. At (1, 1) the fan has one outline edge (x = 1, below) and ends at the mesh boundary edge that
// continues it (x = 1, above). "Flush along the mesh boundary edge" has cosine 0 with the tangent there, and the vertex
// moves by 1000 times the thickness, to (1, 101). Before 270dee61b the cosine was clamped at 0.1: 10 times, also wrong.
TEST(InsetReview, R3_flush_along_a_mesh_boundary_edge_that_continues_the_outline)
{
    Shape source;
    source.points = {Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{2, 0, 0}, Vec3{0, 1, 0}, Vec3{1, 1, 0}, Vec3{2, 1, 0}, Vec3{0, 2, 0}, Vec3{1, 2, 0}};
    source.add({0, 1, 4, 3}, "a");
    source.add({1, 2, 5, 4}, "b");
    source.add({3, 4, 7, 6}, "c");
    const Inset_faces_options options{.boundary = false, .thickness = 0.1f};
    const Review_run          run = inset(source, Facet_set{0, 2}, options);
    for (const GEO::vec3f& direction : run.report.inset_directions) {
        EXPECT_LT(GEO::length(direction), 2.0f);
    }
    for (const Vec3& p : run.result.points) {
        EXPECT_LE(p.y, 2.0 + eps);
    }
    EXPECT_GT(run.report.thickness_limit, 0.5f);
}

// R4. A second inset of the whole top, clamped: the new vertices end on the vertices of the first inset. The corners of
// the facets that are used up there are sampled at a corner of the facet they had: the point is first put "in the plane"
// with a float normal that is off by 1e-7, which moves it off the corner by more than the 1e-7 that counts as "at the
// corner", and mean value weights of a point beside the plane at a corner are arbitrary. The rims copy these corners.
// About half of the outlines have a texture coordinate wrong by 1 % of the face or more, and more at larger scale.
TEST(InsetReview, R4_texture_coordinates_of_a_clamped_second_inset)
{
    for (int n = 3; n <= 9; ++n) {
        for (const double radius : {1.0, 1.7}) {
            const Shape      source = make_prism(turned(regular(n, radius), 0.3), 1.0, Caps::ngon);
            const Review_run first  = inset(source, facets_of(source, "top"), Inset_faces_options{.thickness = 0.1f});
            const Review_run second = inset(first.result, facets_of(first.result, "top"), Inset_faces_options{.thickness = 0.5f, .overlap = Inset_overlap::clamp});
            EXPECT_NEAR(second.report.thickness_used, 0.1f, 1e-4);
            double worst = 0.0;
            for (std::size_t f = 0; f < second.result.facets.size(); ++f) {
                if (!has_tag_prefix(second.result.tags[f], "top") || (facet_area(second.result, f) < 1e-6)) {
                    continue;
                }
                for (std::size_t i = 0; i < second.result.facets[f].size(); ++i) {
                    const Vec2 want = planar_texcoord(second.result.points[second.result.facets[f][i]], Vec3{0.0, 0.0, 1.0});
                    worst = std::max(worst, GEO::length(second.result.texcoords[f][i] - want));
                }
            }
            EXPECT_LT(worst, 1e-4) << "top of " << n << " sides, radius " << radius;
        }
    }
}

// R5. Outset with a depth below zero and a thickness under the depth: the top sinks by 0.2 and the copies on the sides
// lie 0.05 under the old top, above the sunk top, so every rim is turned over and lies on its side (a flap). The thickness
// has a least value here, not a most: the result counts the rims and names that thickness, and clamps nothing.
TEST(InsetReview, R5_outset_with_a_depth_below_the_thickness_turns_the_rims_over)
{
    const Shape               source = make_prism(rectangle(2.0, 1.0), 1.0, Caps::ngon);
    const Inset_faces_options options{.edge_rail = true, .thickness = 0.05f, .depth = -0.2f, .outset = true};
    const Review_run          run    = inset(source, facets_of(source, "top"), options);
    const std::map<std::string, Plane> planes = tag_planes(source);
    std::size_t turned = 0;
    for (const GEO::index_t rim : run.report.rim_facets) {
        for (const std::string& tag : run.result.tags[rim]) {
            if ((tag != rim_tag) && (GEO::dot(unit(newell(run.result, run.result.facets[rim])), planes.at(tag).normal) < 0.0)) {
                ++turned;
            }
        }
    }
    EXPECT_EQ(turned, 4u);
    EXPECT_EQ(run.report.turned_rims, 4u);
    EXPECT_NEAR(run.report.thickness_least, 0.2f, 1e-6);
    EXPECT_EQ(run.report.thickness_used, 0.05f);

    Inset_faces_options enough = options;
    enough.thickness = 0.25f;
    const Review_run sound = inset(source, facets_of(source, "top"), enough);
    EXPECT_EQ(sound.report.turned_rims, 0u);
    EXPECT_NEAR(sound.report.thickness_least, 0.2f, 1e-6);
    EXPECT_NONE(check_facets(sound.result, Planarity::not_required));

    // Depth alone makes walls, and a plain inset with a depth no rim that is turned.
    const Review_run walls = inset(source, facets_of(source, "top"), Inset_faces_options{.depth = -0.2f});
    EXPECT_EQ(walls.report.turned_rims, 0u);
    EXPECT_EQ(walls.report.thickness_least, 0.0f);
    const Review_run sunk = inset(source, facets_of(source, "top"), Inset_faces_options{.thickness = 0.05f, .depth = -0.2f});
    EXPECT_EQ(sunk.report.turned_rims, 0u);
    EXPECT_EQ(sunk.report.thickness_least, 0.0f);
}

// R6. The weld of the clamp cuts a rim in two, and one piece is in no list: it has the tag rim, is not in rim_facets, and
// the remap takes it as one of the faces taken. Here the moved facet also ends as a sliver that inset_facets leaves out.
TEST(InsetReview, R6_a_piece_of_a_rim_is_not_a_face_taken)
{
    Shape source;
    source.points = {
        Vec3{-2.0, -1.4879192, -2.0}, Vec3{-2.0, -0.6561706, 2.0}, Vec3{2.0, -1.4332583, -2.0}, Vec3{2.0, -0.6015097, 2.0},
        Vec3{-2.0, 2.0, -2.0}, Vec3{-2.0, 2.0, 2.0}, Vec3{2.0, 2.0, -2.0}, Vec3{2.0, 2.0, 2.0}
    };
    source.add({2, 3, 1, 0}, "p0");
    source.add({5, 4, 0, 1}, "p1");
    source.add({6, 7, 3, 2}, "p2");
    source.add({7, 6, 4, 5}, "p4");
    source.add({6, 2, 0, 4}, "p5");
    source.add({3, 7, 5, 1}, "p6");
    const Inset_faces_options options{.relative_offset = true, .thickness = 0.6f, .overlap = Inset_overlap::clamp};
    const Review_run          run = inset(source, facets_of(source, "p6"), options);
    const Facet_set           rims{run.report.rim_facets.begin(), run.report.rim_facets.end()};
    for (std::size_t f = 0; f < run.result.facets.size(); ++f) {
        const bool has_rim_tag = run.result.tags[f].contains(rim_tag);
        EXPECT_EQ(has_rim_tag, rims.contains(static_cast<GEO::index_t>(f))) << describe(run.result, f);
        if (has_rim_tag) {
            EXPECT_FALSE(run.remapped.contains(static_cast<GEO::index_t>(f))) << describe(run.result, f);
        }
    }
}

// R3, the rule. An open plate of three squares whose cell c leans: its mesh boundary edge at (1, 1) makes the cosine
// -dx / length with the tangent of the outline edge below it. The vertex is at the thickness from the outline edge for every
// lean, on the mesh boundary edge (flush) from a cosine of 0.1 up, and moves no further than ten times the thickness.
TEST(InsetReview, R3_flush_gives_way_where_the_mesh_boundary_edge_runs_along_the_outline)
{
    double last_y = 0.0;
    for (const double dx : {-1.0, -0.5, -0.2, -0.11, -0.1006, -0.1004, -0.09, -0.05, -0.01, 0.0, 0.01, 0.3, 1.0}) {
        SCOPED_TRACE(dx);
        Shape source;
        source.points = {Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{2, 0, 0}, Vec3{0, 1, 0}, Vec3{1, 1, 0}, Vec3{2, 1, 0}, Vec3{0, 2, 0}, Vec3{1.0 + dx, 2, 0}};
        source.add({0, 1, 4, 3}, "a");
        source.add({1, 2, 5, 4}, "b");
        source.add({3, 4, 7, 6}, "c");
        const Review_run run    = inset(source, Facet_set{0, 2}, Inset_faces_options{.boundary = false, .thickness = 0.01f});
        const double     cosine = -dx / std::sqrt(1.0 + (dx * dx));
        ASSERT_EQ(run.report.inset_vertices.size(), 6u); // a and c have six vertices; two are split
        Vec3 moved{0.0, 0.0, 0.0};
        int  found = 0;
        for (std::size_t i = 0; i < run.report.inset_vertices.size(); ++i) {
            const Vec3& p = run.result.points[run.report.inset_vertices[i]];
            if ((GEO::length(run.report.inset_directions[i]) > 0.0f) && (p.y > 0.5)) {
                moved = p;
                ++found;
            }
        }
        ASSERT_EQ(found, 1);
        EXPECT_NEAR(moved.x, 0.99, 1e-6);
        EXPECT_LE(moved.y, 1.0 + (0.01 * 10.0) + 1e-6);
        EXPECT_GE(moved.y, 1.0 - 1e-6);
        if (cosine >= 0.1) {
            EXPECT_NEAR(moved.y, 1.0 + (0.01 / -dx), 1e-5); // on the line from (1, 1) to (1 + dx, 2)
        }
        if (cosine <= 0.0) {
            EXPECT_NEAR(moved.y, 1.0, 1e-6);
        }
        if ((dx == -0.1004) || (dx == 0.01)) {
            EXPECT_NEAR(moved.y, last_y, 1e-3); // no step at a cosine of 0.1, nor at 0
        }
        last_y = moved.y;
        EXPECT_EQ(run.report.bent_vertices, 0u);
    }
}

// R3 over a fold: the cell c stands up as a wall, and its mesh boundary edge at (1, 1, 0) is at a right angle to the plate.
// The vertex stays in the plate and in the wall.
TEST(InsetReview, R3_flush_over_a_fold)
{
    Shape source;
    source.points = {Vec3{0, 0, 0}, Vec3{1, 0, 0}, Vec3{2, 0, 0}, Vec3{0, 1, 0}, Vec3{1, 1, 0}, Vec3{2, 1, 0}, Vec3{0, 1, 1}, Vec3{1, 1, 1}};
    source.add({0, 1, 4, 3}, "a");
    source.add({1, 2, 5, 4}, "b");
    source.add({3, 4, 7, 6}, "c");
    const Review_run run = inset(source, Facet_set{0, 2}, Inset_faces_options{.boundary = false, .thickness = 0.1f});
    for (const GEO::vec3f& direction : run.report.inset_directions) {
        EXPECT_LT(GEO::length(direction), 1.0f + 1e-5f);
    }
    EXPECT_EQ(run.report.bent_vertices, 0u);
    EXPECT_NONE(check_facets(run.result));
    EXPECT_GT(run.report.thickness_limit, 0.5f);
}

// R4, at the root: the weights of a point on a corner or an edge of a turned facet, as float positions have it, are those
// of the corner or the edge, at any size of the facet and at any distance from the origin; close to an edge they are right.
TEST(InsetReview, R4_mean_value_weights_on_corners_and_edges)
{
    const std::vector<Vec3> flat_corners{Vec3{0.0, 0.0, 0.0}, Vec3{2.0, 0.0, 0.0}, Vec3{2.3, 0.4, 0.0}, Vec3{1.0, 1.1, 0.0}, Vec3{-0.2, 0.6, 0.0}};
    const auto to_float = [](const Vec3& p) -> GEO::vec3f {
        return GEO::vec3f{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)};
    };
    for (const double size : {0.01, 1.0, 100.0}) {
        for (const double away : {0.0, 30.0}) {
            SCOPED_TRACE(size);
            SCOPED_TRACE(away);
            Shape turned_facet;
            for (const Vec3& corner : flat_corners) {
                turned_facet.points.push_back((corner * size) + Vec3{away, away, away});
            }
            turned_facet = turned_about(turned_facet, Vec3{1.0, 2.0, 3.0}, 0.7);
            std::vector<GEO::vec3f> polygon;
            for (const Vec3& corner : turned_facet.points) {
                polygon.push_back(to_float(corner));
            }
            const std::size_t  n      = polygon.size();
            const GEO::vec3f   normal = erhe::geometry::compute_newell_normal(polygon);
            const float        grid   = static_cast<float>(1.0e-7 * (size + (2.0 * away))); // about the float grid of the corners
            std::vector<float> weights;
            std::vector<float> precise;
            const auto position_of = [&polygon](const std::vector<float>& w) -> Vec3 {
                Vec3 sum{0.0, 0.0, 0.0};
                for (std::size_t i = 0; i < w.size(); ++i) {
                    sum += static_cast<double>(w[i]) * Vec3{polygon[i].x, polygon[i].y, polygon[i].z};
                }
                return sum;
            };
            for (std::size_t i = 0; i < n; ++i) {
                const std::size_t j = (i + 1) % n;
                // On the corner, and beside it by the float grid in the plane and off it.
                for (const GEO::vec3f& offset : {GEO::vec3f{0.0f, 0.0f, 0.0f}, grid * normal, -grid * normal, grid * GEO::normalize(polygon[j] - polygon[i])}) {
                    erhe::geometry::compute_mean_value_weights(polygon, normal, polygon[i] + offset, weights);
                    erhe::geometry::compute_precise_mean_value_weights(polygon, normal, polygon[i] + offset, precise);
                    for (std::size_t k = 0; k < n; ++k) {
                        EXPECT_EQ(weights[k], (k == i) ? 1.0f : 0.0f);
                        EXPECT_EQ(precise[k], (k == i) ? 1.0f : 0.0f);
                    }
                }
                // On the edge, a third of the way, and off the plane by the float grid.
                const GEO::vec3f on_edge = polygon[i] + ((1.0f / 3.0f) * (polygon[j] - polygon[i])) + (grid * normal);
                erhe::geometry::compute_mean_value_weights(polygon, normal, on_edge, weights);
                erhe::geometry::compute_precise_mean_value_weights(polygon, normal, on_edge, precise);
                const float slack = 2e-5f + (4.0f * grid / static_cast<float>(size)); // the point itself is on the float grid
                for (std::size_t k = 0; k < n; ++k) {
                    const float want = (k == i) ? (2.0f / 3.0f) : (k == j) ? (1.0f / 3.0f) : 0.0f;
                    EXPECT_NEAR(weights[k], want, slack);
                    EXPECT_NEAR(precise[k], want, slack);
                }
                // Inside, close to the edge: the weights give the point back.
                for (const float share : {1.0e-5f, 1.0e-4f, 1.0e-3f, 1.0e-2f}) {
                    const GEO::vec3f inward = GEO::normalize(GEO::cross(normal, polygon[j] - polygon[i]));
                    const GEO::vec3f close  = polygon[i] + (0.4f * (polygon[j] - polygon[i])) + ((share * static_cast<float>(size)) * inward);
                    erhe::geometry::compute_mean_value_weights(polygon, normal, close, weights);
                    const Vec3 back = position_of(weights);
                    EXPECT_LT(GEO::length(back - Vec3{close.x, close.y, close.z}), (2e-6 * size) + (4.0 * grid)) << share;
                }
            }
        }
    }
}

// R7. The four sides of a box as a region: the outline crosses the four uprights, and every inset vertex moves along its
// upright, so nothing bends and nothing is counted. On a hexagonal prism the top and one side bend at the two ends of their
// edge, and edge rail would take both.
TEST(InsetReview, R7_bent_vertices_are_the_vertices_that_bend_a_face)
{
    const Shape               box   = make_prism(rectangle(2.0, 1.0), 1.0, Caps::ngon);
    const Inset_faces_options plain{.thickness = 0.1f};
    const Inset_faces_options rail {.edge_rail = true, .thickness = 0.1f};
    const Review_run          sides = inset(box, facets_of(box, "s"), plain);
    ASSERT_EQ(sides.report.rim_facets.size(), 8u);
    EXPECT_EQ(sides.report.bent_vertices, 0u);
    EXPECT_EQ(sides.report.bent_rail_vertices, 0u);
    EXPECT_NONE(check_facets(sides.result));

    const Shape hexagon = make_prism(regular(6, 1.0), 1.0, Caps::ngon);
    Facet_set   folded  = facets_of(hexagon, "top");
    folded.merge(facets_of(hexagon, "s0"));
    const Review_run bent = inset(hexagon, folded, plain);
    EXPECT_EQ(bent.report.bent_vertices, 2u);
    EXPECT_EQ(bent.report.bent_rail_vertices, 2u);
    const Review_run railed = inset(hexagon, folded, rail);
    EXPECT_EQ(railed.report.bent_vertices, 0u);
    EXPECT_EQ(railed.report.bent_rail_vertices, 0u);
}

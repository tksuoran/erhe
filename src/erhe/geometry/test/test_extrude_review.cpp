// Cases of the review of the Extrude Faces repair: each failed before the findings of the review were repaired.
#include "solid_case_tools.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/operation/extrude_faces.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

using erhe::geometry::Geometry;
using erhe::geometry::operation::Extrude_faces_options;
using erhe::geometry::operation::Extrude_faces_result;
using erhe::geometry::operation::Extrude_mode;
using erhe::geometry::operation::Extrude_overlap;
using namespace solid_case;

namespace {

class Review_run
{
public:
    Shape                     source;
    Shape                     result;
    Extrude_faces_result      report;
    std::shared_ptr<Geometry> geometry; // the result
};

[[nodiscard]] auto extrude(const Shape& source, const Facet_set& facets, const Extrude_faces_options& options, const std::function<void(Geometry&)>& prepare = {}) -> Review_run
{
    Review_run                      run;
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    if (prepare) {
        prepare(*geometry);
    }
    run.geometry = std::make_shared<Geometry>("extrude");
    run.source   = to_shape(*geometry);
    erhe::geometry::operation::extrude_faces(*geometry, *run.geometry, facets, options, &run.report);
    run.result = to_shape(*run.geometry);
    return run;
}

[[nodiscard]] auto region(const double distance) -> Extrude_faces_options
{
    return Extrude_faces_options{.mode = Extrude_mode::region, .distance = static_cast<float>(distance)};
}

[[nodiscard]] auto individual(const double distance) -> Extrude_faces_options
{
    return Extrude_faces_options{.mode = Extrude_mode::individual, .distance = static_cast<float>(distance)};
}

[[nodiscard]] auto clamped(Extrude_faces_options options) -> Extrude_faces_options
{
    options.overlap = Extrude_overlap::clamp;
    return options;
}

[[nodiscard]] auto all_of(const Shape& shape) -> Facet_set
{
    Facet_set facets;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        facets.insert(static_cast<GEO::index_t>(f));
    }
    return facets;
}

// A box of nx x ny x height whose top and bottom are unit squares and whose sides are strips. Tags: p<i>_<j> for the
// square of the top from (i, j), b<i>_<j> below, front (y = 0), back, left, right.
[[nodiscard]] auto make_panel_grid(const int nx, const int ny, const double height) -> Shape
{
    Shape shape;
    std::map<std::array<int, 3>, int> index;
    const auto vertex = [&shape, &index, height](const int x, const int y, const int z) -> int {
        const std::map<std::array<int, 3>, int>::const_iterator i = index.find({x, y, z});
        if (i != index.end()) {
            return i->second;
        }
        shape.points.push_back(Vec3{static_cast<double>(x), static_cast<double>(y), height * z});
        index.emplace(std::array<int, 3>{x, y, z}, static_cast<int>(shape.points.size()) - 1);
        return static_cast<int>(shape.points.size()) - 1;
    };
    for (int i = 0; i < nx; ++i) {
        for (int j = 0; j < ny; ++j) {
            const std::string at = std::to_string(i) + "_" + std::to_string(j);
            shape.add({vertex(i, j, 1), vertex(i + 1, j, 1), vertex(i + 1, j + 1, 1), vertex(i, j + 1, 1)}, "p" + at);
            shape.add({vertex(i, j, 0), vertex(i, j + 1, 0), vertex(i + 1, j + 1, 0), vertex(i + 1, j, 0)}, "b" + at);
        }
        shape.add({vertex(i, 0, 0), vertex(i + 1, 0, 0), vertex(i + 1, 0, 1), vertex(i, 0, 1)}, "front");
        shape.add({vertex(i, ny, 0), vertex(i, ny, 1), vertex(i + 1, ny, 1), vertex(i + 1, ny, 0)}, "back");
    }
    for (int j = 0; j < ny; ++j) {
        shape.add({vertex(0, j, 0), vertex(0, j, 1), vertex(0, j + 1, 1), vertex(0, j + 1, 0)}, "left");
        shape.add({vertex(nx, j, 0), vertex(nx, j + 1, 0), vertex(nx, j + 1, 1), vertex(nx, j, 1)}, "right");
    }
    return shape;
}

[[nodiscard]] auto panels(const Shape& shape, const std::vector<std::string>& tags) -> Facet_set
{
    Facet_set facets;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        for (const std::string& tag : tags) {
            if (shape.tags[f].contains(tag)) {
                facets.insert(static_cast<GEO::index_t>(f));
            }
        }
    }
    return facets;
}

[[nodiscard]] auto find_point(const Shape& shape, const Vec3& at) -> int
{
    for (std::size_t v = 0; v < shape.points.size(); ++v) {
        if (GEO::length(shape.points[v] - at) < 1e-6) {
            return static_cast<int>(v);
        }
    }
    return -1;
}

// Pairs of facets in one plane that face each other's way and cover a common place: two surfaces on each other.
[[nodiscard]] auto count_facets_on_each_other(const Shape& shape) -> std::size_t
{
    std::size_t count = 0;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        const Vec3 normal = unit(newell(shape, shape.facets[f]));
        Vec3       centre{0.0, 0.0, 0.0};
        for (const int v : shape.facets[f]) {
            centre += shape.points[v] / static_cast<double>(shape.facets[f].size());
        }
        for (std::size_t g = 0; g < shape.facets.size(); ++g) {
            const std::vector<int>& other        = shape.facets[g];
            const Vec3              other_normal = unit(newell(shape, other));
            if ((g == f) || (GEO::dot(normal, other_normal) > -0.999) || (std::abs(GEO::dot(other_normal, centre - shape.points[other[0]])) > eps)) {
                continue;
            }
            // The centre of f is inside g: on the inner side of every edge of a convex g.
            bool is_inside = true;
            for (std::size_t i = 0; i < other.size(); ++i) {
                const Vec3& a = shape.points[other[i]];
                const Vec3& b = shape.points[other[(i + 1) % other.size()]];
                is_inside = is_inside && (GEO::dot(GEO::cross(b - a, centre - a), other_normal) > eps);
            }
            if (is_inside) {
                ++count;
            }
        }
    }
    return count;
}

} // anonymous namespace

// A ray that touches the corner of the floor of an older pit is taken for one that started outside the solid, and its way
// out through the bottom is dropped. With an older pit at each corner of a panel no ray is left: no limit at all.
// distance_limit is infinity, and the clamped result goes through the bottom.
TEST(ExtrudeReview, a_panel_between_four_sunk_panels_has_its_reach)
{
    const Shape      box   = make_panel_grid(5, 5, 2.0);
    const Review_run first = extrude(box, panels(box, {"p1_1", "p1_3", "p3_1", "p3_3"}), individual(-0.5));
    ASSERT_EQ(first.report.turned_wall_count, 0u);
    const Shape&     pitted = first.result;
    const Review_run probe  = extrude(pitted, panels(pitted, {"p2_2"}), region(-0.1));
    EXPECT_EQ(probe.report.turned_wall_count, 0u);
    EXPECT_NEAR(probe.report.distance_limit, 2.0f, 1e-3f) << "the bottom is 2 below the panel";
    const Review_run deep = extrude(pitted, panels(pitted, {"p2_2"}), clamped(region(-3.0)));
    EXPECT_NEAR(deep.report.distance_used, -1.998f, 1e-3f);
    EXPECT_NEAR(volume(deep.result), 50.0 - (4 * 0.5) - 1.998, 1e-3) << "the floor is below the bottom";
}

// The same with a pit at each side: the rays of the shared edges slide down the older walls and touch the older floors.
TEST(ExtrudeReview, a_panel_between_two_sunk_panels_has_its_reach)
{
    const Shape      box    = make_panel_grid(3, 1, 2.0);
    const Review_run first  = extrude(box, panels(box, {"p0_0", "p2_0"}), individual(-0.5));
    const Review_run second = extrude(first.result, panels(first.result, {"p1_0"}), region(-0.1));
    EXPECT_NEAR(second.report.distance_limit, 2.0f, 1e-3f);
}

// The other way around, too early: a ray that arrives at a corner of a facet of the far side counts as out of the solid,
// though the floor never gets into that facet. A pocket from below, diagonal to the panel, ends the reach at 1 for 2.
TEST(ExtrudeReview, a_pocket_that_the_panel_only_touches_in_a_corner_is_no_reach)
{
    const Shape      box    = make_panel_grid(3, 3, 2.0);
    const Review_run pocket = extrude(box, panels(box, {"b2_2"}), region(-1.0));
    const Review_run probe  = extrude(pocket.result, panels(pocket.result, {"p1_1"}), region(-0.1));
    EXPECT_EQ(probe.report.turned_wall_count, 0u);
    EXPECT_NEAR(probe.report.distance_limit, 2.0f, 1e-3f) << "the pocket is beside the pit, they share one upright line";
}

// A step with a notch below its riser: the whole top of the upper part sunk. The rays at the riser run down its plane, touch
// the tread (a front) and are dropped; the others arrive at the bottom at 2. The floor is through the notch at 1.5.
TEST(ExtrudeReview, the_reach_of_a_top_above_a_notch)
{
    const Outline    outline{{0.0, 0.0}, {0.5, 0.0}, {0.5, 0.5}, {2.0, 0.5}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}};
    const Shape      step = make_prism(outline, 1.0, Caps::ngon);
    const Review_run run  = extrude(step, facets_of(step, "s6"), region(-0.1));
    EXPECT_NEAR(run.report.distance_limit, 1.5f, 1e-3f);
}

// A wall on an edge that runs from a fold to a vertex away from it has two uprights that are not in one plane. The reach
// takes it for a plane, and an edge that the wall only touches at its upright then goes through that plane: 1.409 for 2.
TEST(ExtrudeReview, a_bent_wall_meets_no_edge_that_it_only_touches)
{
    Shape box;
    box.points = {{0, 0, 0}, {0, 0, 2}, {0, 2, 2}, {0, 2, 0}, {2, 0, 0}, {2, 2, 0}, {2, 2, 2}, {2, 0, 2}};
    box.add({3, 0, 1}, "x0"); box.add({1, 2, 3}, "x0");
    box.add({7, 4, 5}, "x1"); box.add({5, 6, 7}, "x1side");
    box.add({1, 0, 4}, "y0"); box.add({4, 7, 1}, "y0");
    box.add({5, 3, 2}, "y1"); box.add({2, 6, 5}, "y1");
    box.add({4, 0, 3}, "z0"); box.add({3, 5, 4}, "z0");
    box.add({2, 1, 7}, "z1"); box.add({7, 6, 2}, "z1top");
    ASSERT_TRUE(check_closed(box).empty());
    const Review_run run = extrude(box, panels(box, {"z1top", "x1side"}), region(-0.1));
    EXPECT_NEAR(run.report.distance_limit, 2.0f, 1e-3f) << "both triangles are used up at 2 and nothing is met before";
}

// The weld at the room joins the vertices of one facet: of a slab whose two faces meet flat it left the top, alone. The
// clamp stops short of the room where the weld leaves no sound mesh, so a thin slab is left.
TEST(ExtrudeReview, a_slab_that_is_used_up_leaves_a_thin_slab)
{
    const Shape      slab = make_prism(rectangle(2.0, 2.0), 1.0, Caps::ngon);
    const Review_run run  = extrude(slab, all_of(slab), clamped(region(-1.0)));
    EXPECT_NEAR(run.report.distance_limit, 0.5f, 1e-5f);
    EXPECT_NEAR(run.report.distance_used, -0.4995f, 1e-5f);
    EXPECT_EQ(run.result.facets.size(), 6u);
    EXPECT_TRUE(check_closed(run.result).empty());
    EXPECT_NEAR(volume(run.result), 1.001 * 1.001 * 0.001, 1e-6);
}

// A groove whose sides and floor move out closes at half its width. The weld left its two sides on each other; the
// clamp now stops short of the room there, and a groove of a thousandth of its width is left.
TEST(ExtrudeReview, a_groove_that_closes_leaves_no_faces_on_each_other)
{
    const Outline    outline{{0.0, 0.0}, {3.0, 0.0}, {3.0, 2.0}, {2.0, 2.0}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}};
    const Shape      u      = make_prism(outline, 1.0, Caps::ngon);
    const Facet_set  groove = both(both(facets_of(u, "s3"), facets_of(u, "s4")), facets_of(u, "s5"));
    const Review_run below  = extrude(u, groove, region(0.25));
    EXPECT_EQ(count_facets_on_each_other(below.result), 0u);
    const Review_run run    = extrude(u, groove, clamped(region(1.0)));
    EXPECT_NEAR(run.report.distance_limit, 0.5f, 1e-5f);
    EXPECT_NEAR(run.report.distance_used, 0.4995f, 1e-5f);
    EXPECT_TRUE(check_closed(run.result).empty());
    EXPECT_EQ(count_facets_on_each_other(run.result), 0u);
}

// All faces but one side of a prism sunk to their room: the edges of that side are used up, and the weld leaves an edge of
// four facets where the moved sides and the two walls meet.
TEST(ExtrudeReview, the_clamp_at_the_room_keeps_a_prism_closed)
{
    const Shape prism = make_prism(regular(6, 1.0), 1.25, Caps::ngon);
    Facet_set   facets = all_of(prism);
    for (const GEO::index_t facet : facets_of(prism, "s1")) {
        facets.erase(facet);
    }
    const Review_run run = extrude(prism, facets, clamped(region(-5.0)));
    EXPECT_GT(run.report.distance_limit, 0.1f);
    EXPECT_TRUE(check_closed(run.result).empty()) << join(check_closed(run.result));
}

// individual: a sharpness on one edge inside a face, between two vertices inside it, divides no face: the facets on its two
// sides are joined around its ends. A wall stands on each side of it all the same, on the same four vertices.
TEST(ExtrudeReview, a_sharpness_that_divides_no_face_gets_no_walls)
{
    const Shape      box = make_panel_grid(3, 2, 1.0);
    const int        a   = find_point(box, Vec3{1.0, 1.0, 1.0});
    const int        b   = find_point(box, Vec3{2.0, 1.0, 1.0});
    const Review_run run = extrude(
        box, panels(box, {"p0_0", "p1_0", "p2_0", "p0_1", "p1_1", "p2_1"}), individual(0.5),
        [a, b](Geometry& geometry) { geometry.set_edge_sharpness(static_cast<GEO::index_t>(a), static_cast<GEO::index_t>(b), 1.0f); }
    );
    EXPECT_TRUE(check_closed(run.result).empty()) << join(check_closed(run.result));
    EXPECT_EQ(run.report.wall_facets.size(), 10u);
}

// Two boxes that share one vertex: the three faces of one of them there are a whole fan, so the vertex gets no copy and
// moves with them. The facets of the other box, which are not taken, move too. (So before the repair.)
TEST(ExtrudeReview, a_vertex_shared_with_another_part_stays_there)
{
    Shape shape = make_prism(rectangle(1.0, 1.0), 1.0, Caps::ngon); // vertex 6 is (1, 1, 1)
    const int first = static_cast<int>(shape.points.size());
    for (const Vec3& p : {Vec3{2, 1, 1}, Vec3{2, 2, 1}, Vec3{1, 2, 1}, Vec3{1, 1, 2}, Vec3{2, 1, 2}, Vec3{2, 2, 2}, Vec3{1, 2, 2}}) {
        shape.points.push_back(p);
    }
    const std::array<int, 8> v{6, first, first + 1, first + 2, first + 3, first + 4, first + 5, first + 6};
    shape.add({v[0], v[3], v[2], v[1]}, "other"); shape.add({v[4], v[5], v[6], v[7]}, "other");
    shape.add({v[0], v[1], v[5], v[4]}, "other"); shape.add({v[1], v[2], v[6], v[5]}, "other");
    shape.add({v[2], v[3], v[7], v[6]}, "other"); shape.add({v[3], v[0], v[4], v[7]}, "other");
    const Review_run run = extrude(shape, both(both(facets_of(shape, "top"), facets_of(shape, "s1")), facets_of(shape, "s2")), region(0.25));
    for (const GEO::index_t facet : facets_of(shape, "other")) {
        for (std::size_t i = 0; i < run.source.facets[facet].size(); ++i) {
            EXPECT_LT(GEO::length(run.result.points[run.result.facets[facet][i]] - run.source.points[run.source.facets[facet][i]]), 1e-6) << "facet " << facet << " corner " << i;
        }
    }
}

// A facet that touches a sharp upright of the solid in one vertex, sunk: that vertex leaves the solid at once through the
// other face of the upright, which is beside no wall. Neither a turned wall nor a reach says so.
TEST(ExtrudeReview, a_corner_that_leaves_through_a_face_at_its_vertex_is_told)
{
    // A prism over a triangle with 30 degrees at A, 100 at B; P is a vertex in the middle of the upright at A.
    const double pi = std::numbers::pi;
    const Vec2   a{0.0, 0.0};
    const Vec2   b{2.0, 0.0};
    const double length = 2.0 * std::sin(100.0 * pi / 180.0) / std::sin(50.0 * pi / 180.0); // from A to C
    const Vec2   c{length * std::cos(30.0 * pi / 180.0), length * std::sin(30.0 * pi / 180.0)};
    Shape shape;
    shape.points = {{a.x, a.y, 0}, {b.x, b.y, 0}, {c.x, c.y, 0}, {a.x, a.y, 2}, {b.x, b.y, 2}, {c.x, c.y, 2}, {a.x, a.y, 1}};
    shape.add({0, 1, 6}, "s0"); shape.add({6, 1, 4}, "panel"); shape.add({6, 4, 3}, "s0");
    shape.add({1, 2, 5, 4}, "s1");
    shape.add({2, 0, 6, 3, 5}, "s2");
    shape.add({3, 4, 5}, "top"); shape.add({2, 1, 0}, "bottom");
    ASSERT_TRUE(check_closed(shape).empty());
    const Review_run run = extrude(shape, facets_of(shape, "panel"), region(-0.05));
    // P is at (0.05 sin 0, ...) moved by 0.05 along +y, and the face from C to A is the line y = x tan 30: P is outside.
    const Vec3 moved = run.result.points[run.result.facets[1][0]];
    EXPECT_GT(moved.y, moved.x * std::tan(30.0 * pi / 180.0)) << "the test is wrong";
    EXPECT_TRUE((run.report.turned_wall_count > 0u) || (run.report.distance_limit < 1e-3f))
        << "turned " << run.report.turned_wall_count << ", limit " << run.report.distance_limit;
}

// Where the clamp stops short of the room the result is the extrusion of the distance used, bit for bit: the weld that
// was tried leaves nothing behind.
TEST(ExtrudeReview, a_clamp_that_stops_short_is_the_extrusion_of_the_distance_used)
{
    const Outline    outline{{0.0, 0.0}, {3.0, 0.0}, {3.0, 2.0}, {2.0, 2.0}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}};
    const Shape      u      = make_prism(outline, 1.0, Caps::ngon);
    const Facet_set  groove = both(both(facets_of(u, "s3"), facets_of(u, "s4")), facets_of(u, "s5"));
    const Review_run stopped = extrude(u, groove, clamped(region(1.0)));
    const Review_run free    = extrude(u, groove, region(stopped.report.distance_used));
    ASSERT_LT(stopped.report.distance_used, stopped.report.distance_limit);
    EXPECT_EQ(stopped.report.distance_used, free.report.distance_used);
    EXPECT_EQ(stopped.report.wall_facets,    free.report.wall_facets);
    EXPECT_EQ(stopped.report.facet_sources,  free.report.facet_sources);
    EXPECT_EQ(stopped.report.corner_sources, free.report.corner_sources);
    EXPECT_EQ(stopped.result.facets, free.result.facets);
    EXPECT_EQ(stopped.result.tags,   free.result.tags);
    ASSERT_EQ(stopped.result.points.size(), free.result.points.size());
    for (std::size_t v = 0; v < free.result.points.size(); ++v) {
        EXPECT_EQ(GEO::length(stopped.result.points[v] - free.result.points[v]), 0.0) << v;
    }
    for (const GEO::index_t facet : free.geometry->get_mesh().facets) {
        const GEO::vec3f centroid = stopped.geometry->get_attributes().facet_centroid.get(facet);
        EXPECT_EQ(GEO::length(centroid - free.geometry->get_attributes().facet_centroid.get(facet)), 0.0f) << facet;
    }
    ASSERT_EQ(stopped.result.texcoords.size(), free.result.texcoords.size());
    for (std::size_t f = 0; f < free.result.texcoords.size(); ++f) {
        ASSERT_EQ(stopped.result.texcoords[f].size(), free.result.texcoords[f].size());
        for (std::size_t i = 0; i < free.result.texcoords[f].size(); ++i) {
            EXPECT_EQ(GEO::length(stopped.result.texcoords[f][i] - free.result.texcoords[f][i]), 0.0) << f << " " << i;
        }
    }
}

// The result names the facet and the corner of the source that each of its own comes from, also after a weld, which
// renumbers both. Both inner sides of an L moved out to where they are used up: a box is left.
TEST(ExtrudeReview, the_result_names_its_sources_after_a_weld)
{
    const Shape      ell   = make_prism(l_outline(), 2.0, Caps::ngon);
    const Facet_set  inner = both(facets_of(ell, "s2"), facets_of(ell, "s3"));
    const Review_run run   = extrude(ell, inner, clamped(region(1.5)));
    ASSERT_EQ(run.report.distance_used, run.report.distance_limit); // welded
    ASSERT_NE(run.result.facets.size(), ell.facets.size() + 6u);
    ASSERT_EQ(run.report.facet_sources.size(), run.result.facets.size());
    std::vector<std::pair<std::size_t, std::size_t>> source_corners; // facet and place in it
    for (std::size_t f = 0; f < run.source.facets.size(); ++f) {
        for (std::size_t i = 0; i < run.source.facets[f].size(); ++i) {
            source_corners.emplace_back(f, i);
        }
    }
    std::size_t corner = 0;
    for (std::size_t f = 0; f < run.result.facets.size(); ++f) {
        const GEO::index_t from    = run.report.facet_sources[f];
        const bool         is_wall = std::ranges::binary_search(run.report.wall_facets, static_cast<GEO::index_t>(f));
        ASSERT_LT(from, run.source.facets.size()) << f;
        if (is_wall) {
            EXPECT_TRUE(inner.contains(from)) << f;
            EXPECT_EQ(run.result.tags[f], std::set<std::string>{"side"}) << f;
        } else {
            EXPECT_EQ(run.result.tags[f], run.source.tags[from]) << f;
        }
        for (std::size_t i = 0; i < run.result.facets[f].size(); ++i, ++corner) {
            ASSERT_LT(corner, run.report.corner_sources.size());
            const GEO::index_t source_corner = run.report.corner_sources[corner];
            if (is_wall) {
                continue;
            }
            ASSERT_LT(source_corner, source_corners.size()) << f << " " << i;
            EXPECT_EQ(source_corners[source_corner].first, from) << f << " " << i;
            if (!inner.contains(from)) { // a facet that stays has its corners where they were
                const Vec3& before = run.source.points[run.source.facets[from][source_corners[source_corner].second]];
                EXPECT_LT(GEO::length(run.result.points[run.result.facets[f][i]] - before), 1e-6) << f << " " << i;
            }
        }
    }
    EXPECT_EQ(corner, run.report.corner_sources.size());
}

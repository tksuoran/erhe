// The cases of doc/plans/geometry_graph/inset_faces.md (A1, B2, ... are its rows); DISABLED_ ones wait for their step.
#include "solid_case_tools.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"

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
using erhe::geometry::operation::Inset_faces_options;
using erhe::geometry::operation::Inset_faces_result;
using namespace solid_case;

namespace {

using Facet_set = std::set<GEO::index_t>;

const std::string rim_tag{erhe::geometry::c_tag_rim};

// ---------------------------------------------------------------- shapes and selections

// The facets with a tag of the prefix (select_tag).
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

[[nodiscard]] auto both(Facet_set a, const Facet_set& b) -> Facet_set
{
    a.insert(b.begin(), b.end());
    return a;
}

// Every facet as a fan of triangles from its first corner: one flat edge or more ends at that corner.
[[nodiscard]] auto triangulated(const Shape& shape) -> Shape
{
    Shape result;
    result.points = shape.points;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        const std::vector<int>& facet = shape.facets[f];
        for (std::size_t i = 1; (i + 1) < facet.size(); ++i) {
            result.facets.push_back({facet[0], facet[i], facet[i + 1]});
            result.tags.push_back(shape.tags[f]);
        }
    }
    return result;
}

// The top of a prism of n sides drawn in toward its middle: a frustum, whose sides slope.
[[nodiscard]] auto tapered(Shape shape, const int n, const double factor) -> Shape
{
    Vec3 centre{0.0, 0.0, 0.0};
    for (int i = 0; i < n; ++i) {
        centre += shape.points[n + i] / static_cast<double>(n);
    }
    for (int i = 0; i < n; ++i) {
        shape.points[n + i] = centre + (factor * (shape.points[n + i] - centre));
    }
    return shape;
}

// A box of 2 whose top is two rectangles with a tag each (foot, leg), joined by a flat edge.
[[nodiscard]] auto make_two_tag_box() -> Shape
{
    Shape     shape = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const int m1    = split_edge(shape, 4, 5);
    const int m2    = split_edge(shape, 6, 7);
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        if (shape.tags[f].contains("top")) {
            shape.facets[f] = {4, m1, m2, 7};
            shape.tags[f]   = {"foot"};
        }
    }
    shape.add({m1, 5, 6, m2}, "leg");
    return shape;
}

// A plate of 2 x 2 x 1 whose top is four squares around a middle vertex, with the tags q0 .. q3 (counter-clockwise).
[[nodiscard]] auto make_four_square_plate() -> Shape
{
    Shape shape;
    shape.points = {
        {0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {2, 1, 0}, {2, 2, 0}, {1, 2, 0}, {0, 2, 0}, {0, 1, 0},
        {0, 0, 1}, {1, 0, 1}, {2, 0, 1}, {2, 1, 1}, {2, 2, 1}, {1, 2, 1}, {0, 2, 1}, {0, 1, 1}, {1, 1, 1}
    };
    for (int i = 0; i < 8; ++i) {
        const int j = (i + 1) % 8;
        shape.add({i, j, 8 + j, 8 + i}, "s" + std::to_string(i / 2));
    }
    shape.add({7, 6, 5, 4, 3, 2, 1, 0}, "bottom");
    shape.add({8, 9, 16, 15}, "q0"); shape.add({9, 10, 11, 16}, "q1"); shape.add({16, 11, 12, 13}, "q2"); shape.add({15, 16, 13, 14}, "q3");
    return shape;
}

// The shape without a tag: the source of a second operation, where the facets of that tag lie in many planes.
[[nodiscard]] auto without_tag(Shape shape, const std::string& tag) -> Shape
{
    for (std::set<std::string>& tags : shape.tags) {
        tags.erase(tag);
    }
    return shape;
}

// The outline of a facet that lies in a plane of constant z.
[[nodiscard]] auto outline_of(const Shape& shape, const std::size_t facet) -> Outline
{
    Outline outline;
    for (const int vertex : shape.facets[facet]) {
        outline.push_back(Vec2{shape.points[vertex].x, shape.points[vertex].y});
    }
    return outline;
}

// ---------------------------------------------------------------- formulas

// The area of an outline moved in by t with mitered corners (t below zero: out), while no edge of it is used up.
[[nodiscard]] auto inset_area(const Outline& outline, const double t) -> double
{
    double perimeter = 0.0;
    double corners   = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        perimeter += GEO::length(outline[(i + 1) % outline.size()] - outline[i]);
        corners   += 1.0 / std::tan(0.5 * interior_angle(outline, i));
    }
    return area(outline) - (perimeter * t) + (corners * t * t);
}

// The volume between an outline and its inset by t that is moved by depth along the normal: the area is quadratic in
// the height, so Simpson's rule is exact.
[[nodiscard]] auto inset_depth_volume(const Outline& outline, const double t, const double depth) -> double
{
    return depth * (inset_area(outline, 0.0) + (4.0 * inset_area(outline, 0.5 * t)) + inset_area(outline, t)) / 6.0;
}

// ---------------------------------------------------------------- running

class Case_run
{
public:
    Shape                     source;
    Shape                     result;
    Inset_faces_result        report;
    std::unique_ptr<Geometry> geometry;
};

[[nodiscard]] auto inset(const Shape& source, const Facet_set& facets, const Inset_faces_options& options) -> Case_run
{
    Case_run                        run;
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    run.source   = to_shape(*geometry); // float positions, as the operation sees them
    run.geometry = std::make_unique<Geometry>("inset");
    erhe::geometry::operation::inset_faces(*geometry, *run.geometry, facets, options, &run.report);
    run.result = to_shape(*run.geometry);
    return run;
}

[[nodiscard]] auto region(const float thickness, const float depth = 0.0f) -> Inset_faces_options
{
    return Inset_faces_options{.thickness = thickness, .depth = depth};
}

[[nodiscard]] auto individual(const float thickness, const float depth = 0.0f) -> Inset_faces_options
{
    return Inset_faces_options{.thickness = thickness, .depth = depth, .individual = true};
}

[[nodiscard]] auto with_thickness(Inset_faces_options options, const double thickness) -> Inset_faces_options
{
    options.thickness = static_cast<float>(thickness);
    return options;
}

// Over the room the thickness is the room.
[[nodiscard]] auto clamped(Inset_faces_options options) -> Inset_faces_options
{
    options.overlap = erhe::geometry::operation::Inset_overlap::clamp;
    return options;
}

// ---------------------------------------------------------------- checks

[[nodiscard]] auto is_rim(const Shape& shape, const std::size_t f) -> bool
{
    return shape.tags[f].contains(rim_tag);
}

enum class Part : unsigned int { inner, rim };

// The area of the result's facets with the tag that are rim facets or not, seen along the tag's plane of the source:
// a facet that is turned over counts below zero.
[[nodiscard]] auto tag_area(const Case_run& run, const std::string& tag, const Part part) -> double
{
    const Vec3 normal = tag_planes(run.source).at(tag).normal;
    double     sum    = 0.0;
    for (std::size_t f = 0; f < run.result.facets.size(); ++f) {
        if (run.result.tags[f].contains(tag) && (is_rim(run.result, f) == (part == Part::rim))) {
            sum += 0.5 * GEO::dot(newell(run.result, run.result.facets[f]), normal);
        }
    }
    return sum;
}

// Every rim facet has the tag rim and one edge of the outline (its two corners without a thickness direction); each
// other corner is `thickness` from the line of that edge, inside the face, measured in the plane of the face, and
// `depth` in front of that plane.
[[nodiscard]] auto check_rims(const Case_run& run, const double thickness, const double depth = 0.0) -> Problems
{
    Problems                           problems;
    const std::map<std::string, Plane> planes = tag_planes(run.source);
    std::set<GEO::index_t>             moved;
    for (std::size_t k = 0; k < run.report.inset_vertices.size(); ++k) {
        if (GEO::length(run.report.inset_directions[k]) > 0.0f) {
            moved.insert(run.report.inset_vertices[k]);
        }
    }
    for (const GEO::index_t f : run.report.rim_facets) {
        const std::vector<int>& facet = run.result.facets[f];
        const std::size_t       n     = facet.size();
        if (!is_rim(run.result, f)) {
            problems.push_back(describe(run.result, f) + ": a rim facet without the tag rim");
        }
        const Plane* plane = nullptr;
        for (const std::string& tag : run.result.tags[f]) {
            if ((tag != rim_tag) && planes.contains(tag)) {
                plane = &planes.at(tag);
            }
        }
        std::size_t outer = n;
        std::size_t count = 0;
        for (std::size_t i = 0; i < n; ++i) {
            const bool here = !moved.contains(static_cast<GEO::index_t>(facet[i]));
            const bool next = !moved.contains(static_cast<GEO::index_t>(facet[(i + 1) % n]));
            count += here ? 1 : 0;
            if (here && next) {
                outer = i;
            }
        }
        if ((plane == nullptr) || (outer == n) || (count != 2)) {
            problems.push_back(describe(run.result, f) + ": no face of the source, or not one outline edge");
            continue;
        }
        const Vec3& a      = run.result.points[facet[outer]];
        const Vec3& b      = run.result.points[facet[(outer + 1) % n]];
        const Vec3  along  = unit(b - a);
        const Vec3  inward = GEO::cross(plane->normal, along);
        for (std::size_t i = 0; i < n; ++i) {
            if (!moved.contains(static_cast<GEO::index_t>(facet[i]))) {
                continue;
            }
            const Vec3   v     = run.result.points[facet[i]] - a;
            const double in    = GEO::dot(v, inward);
            const double front = GEO::dot(v, plane->normal);
            if ((std::abs(in - thickness) > eps) || (std::abs(front - depth) > eps)) {
                problems.push_back(describe(run.result, f) + ": an inner corner is " + std::to_string(in) + " inside and " + std::to_string(front) + " in front of its outline edge");
                break;
            }
        }
    }
    return problems;
}

// The facets with a tag of the prefixes that are no rim lie in their tag's plane of the source moved by `depth` along
// its normal, and face the same way.
[[nodiscard]] auto check_moved_planes(const Case_run& run, const std::vector<std::string>& prefixes, const double depth) -> Problems
{
    Problems                           problems;
    const std::map<std::string, Plane> planes = tag_planes(run.source);
    for (std::size_t f = 0; f < run.result.facets.size(); ++f) {
        if (is_rim(run.result, f)) {
            continue;
        }
        for (const std::string& tag : run.result.tags[f]) {
            const bool is_moved = std::any_of(prefixes.begin(), prefixes.end(), [&tag](const std::string& prefix) { return tag.rfind(prefix, 0) == 0; });
            if (!is_moved || !planes.contains(tag)) {
                continue;
            }
            const Plane& plane = planes.at(tag);
            double       worst = 0.0;
            for (const int vertex : run.result.facets[f]) {
                worst = std::max(worst, std::abs(GEO::dot(run.result.points[vertex], plane.normal) - (plane.distance + depth)));
            }
            if ((worst > eps) || (GEO::dot(unit(newell(run.result, run.result.facets[f])), plane.normal) < 0.999)) {
                problems.push_back(describe(run.result, f) + ": off the moved plane of " + tag + " by " + std::to_string(worst));
            }
        }
    }
    return problems;
}

enum class In_planes : unsigned int { yes, no }; // no: depth, or a region whose faces move out of their planes

// What is wrong with a result as a mesh: open, or a facet that is degenerate, bent, crossed, out of its plane, turned
// over or with attributes that are not those of its plane.
[[nodiscard]] auto get_problems(const Case_run& run, const In_planes in_planes) -> Problems
{
    Problems problems = check_facets(run.result);
    if (check_closed(run.source).empty()) {
        const Problems open = check_closed(run.result);
        problems.insert(problems.end(), open.begin(), open.end());
    }
    if (in_planes == In_planes::yes) {
        const Problems planes = check_source_planes(run.result, run.source);
        problems.insert(problems.end(), planes.begin(), planes.end());
    }
    if (!run.geometry->validate().empty()) {
        problems.push_back(run.geometry->validate());
    }
    return problems;
}

void expect_sound(const Case_run& run, const In_planes in_planes = In_planes::yes)
{
    EXPECT_NONE(get_problems(run, in_planes));
    for (std::size_t f = 0; f < run.result.facets.size(); ++f) {
        EXPECT_FALSE(run.result.tags[f].empty()) << describe(run.result, f) << ": no tag";
    }
}

// A face given by a tag and its outline gets the inset of the outline: as many rim facets as the outline has edges,
// each at the thickness, and the areas of the formula.
void expect_face_inset(const Case_run& run, const std::string& tag, const Outline& outline, const std::size_t rim_count, const double thickness)
{
    expect_sound(run);
    EXPECT_EQ(run.report.rim_facets.size(), rim_count);
    EXPECT_NONE(check_rims(run, thickness));
    EXPECT_NEAR(tag_area(run, tag, Part::inner), inset_area(outline, thickness), 1e-4);
    EXPECT_NEAR(tag_area(run, tag, Part::rim), area(outline) - inset_area(outline, thickness), 1e-4);
}

// The room of a thickness: just below it the result is sound, just above it is not; the result reports it for any
// thickness, and with the clamp a thickness above it gives the closed result of the room.
void expect_room(const Shape& source, const Facet_set& facets, const Inset_faces_options& options, const double room)
{
    const Case_run below = inset(source, facets, with_thickness(options, 0.98 * room));
    const Case_run above = inset(source, facets, with_thickness(options, 1.02 * room));
    EXPECT_NONE(get_problems(below, In_planes::yes));
    EXPECT_FALSE(get_problems(above, In_planes::yes).empty()) << "sound above the room " << room;
    for (const Case_run* run : {&below, &above}) {
        EXPECT_NEAR(run->report.thickness_limit, room, 1e-5 * room);
        EXPECT_EQ(run->report.thickness_used, run->report.inset_vertices.empty() ? 0.0f : static_cast<float>(((run == &below) ? 0.98 : 1.02) * room));
        EXPECT_NE(run->report.limit_cause, erhe::geometry::operation::Limit_cause::none);
    }
    EXPECT_EQ(inset(source, facets, with_thickness(options, 0.0)).report.thickness_limit, below.report.thickness_limit);
    const Case_run at_room = inset(source, facets, clamped(with_thickness(options, 1.02 * room)));
    EXPECT_EQ(at_room.report.thickness_used, at_room.report.thickness_limit);
    EXPECT_NONE(get_problems(at_room, In_planes::yes));
}

// Thickness and depth 0 give the topology of any amounts, and a vertex sits at its place at 0 plus thickness and
// depth times its two directions (the mesh tool builds at 0 and drags).
void expect_fixed_topology(const Shape& source, const Facet_set& facets, const Inset_faces_options& options)
{
    Inset_faces_options at_zero = options;
    at_zero.thickness = 0.0f;
    at_zero.depth     = 0.0f;
    const Case_run zero = inset(source, facets, at_zero);
    const Case_run some = inset(source, facets, options);
    ASSERT_EQ(zero.result.facets, some.result.facets);
    ASSERT_EQ(zero.report.inset_vertices, some.report.inset_vertices);
    ASSERT_EQ(zero.report.rim_facets, some.report.rim_facets);
    for (std::size_t k = 0; k < zero.report.inset_vertices.size(); ++k) {
        const GEO::vec3f d        = zero.report.inset_directions[k];
        const GEO::vec3f e        = zero.report.depth_directions[k];
        const Vec3       expected = zero.result.points[zero.report.inset_vertices[k]] + (static_cast<double>(options.thickness) * Vec3{d.x, d.y, d.z}) + (static_cast<double>(options.depth) * Vec3{e.x, e.y, e.z});
        EXPECT_LT(GEO::length(some.result.points[some.report.inset_vertices[k]] - expected), 1e-5);
    }
}

// The length of the longest thickness direction.
[[nodiscard]] auto longest_direction(const Case_run& run) -> double
{
    double longest = 0.0;
    for (const GEO::vec3f& direction : run.report.inset_directions) {
        longest = std::max(longest, static_cast<double>(GEO::length(direction)));
    }
    return longest;
}

const double pi = std::numbers::pi;

} // anonymous namespace

// ============================================================ A: reference
// Faces of one facet, thickness the faces have room for.

// A1. One face, both modes: four rim facets at the thickness, the face keeps its plane, tags and texture coordinates.
TEST(InsetCases, A1_box_top)
{
    const Shape   source  = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Outline outline = rectangle(2.0, 2.0);
    for (const Inset_faces_options& options : {region(0.25f), individual(0.25f)}) {
        const Case_run run = inset(source, facets_of(source, "top"), options);
        expect_face_inset(run, "top", outline, 4, 0.25);
        EXPECT_EQ(run.report.inset_facets.size(), 1u);
    }
}

// A2. Corners that are not right: a hexagon, and an L and a cross with corners above 180 degrees, where the miter
// points out of the corner.
TEST(InsetCases, A2_ngon_tops)
{
    for (const Outline& outline : {regular(6, 1.0), l_outline(), cross_outline()}) {
        const Shape source = make_prism(outline, 1.0, Caps::ngon);
        for (const Inset_faces_options& options : {region(0.1f), individual(0.1f)}) {
            SCOPED_TRACE(outline.size());
            expect_face_inset(inset(source, facets_of(source, "top"), options), "top", outline, outline.size(), 0.1);
        }
    }
}

// A3. Depth, both signs, with a thickness and without: the face moves along its normal, the rim slopes, and the
// volume changes by the formula.
TEST(InsetCases, A3_depth)
{
    const Outline outline = l_outline();
    const Shape   source  = make_prism(outline, 1.0, Caps::ngon);
    for (const double thickness : {0.1, 0.0}) {
        for (const double depth : {0.2, -0.2}) {
            for (const bool is_individual : {false, true}) {
                SCOPED_TRACE(thickness);
                SCOPED_TRACE(depth);
                const Case_run run = inset(source, facets_of(source, "top"), Inset_faces_options{.thickness = static_cast<float>(thickness), .depth = static_cast<float>(depth), .individual = is_individual});
                expect_sound(run, In_planes::no);
                EXPECT_EQ(run.report.rim_facets.size(), 6u);
                EXPECT_NONE(check_rims(run, thickness, depth));
                EXPECT_NONE(check_moved_planes(run, {"top"}, depth));
                EXPECT_NONE(check_moved_planes(run, {"s", "bottom"}, 0.0));
                EXPECT_NEAR(tag_area(run, "top", Part::inner), inset_area(outline, thickness), 1e-4);
                EXPECT_NEAR(volume(run.result), area(outline) + inset_depth_volume(outline, thickness, depth), 1e-4);
            }
        }
    }
}

// A4. Two faces that share an edge. Individual: a rim in each, two rim facets at the shared edge. Region: one rim
// around both; at a box the fold between them is the bisector, so the faces stay planar.
TEST(InsetCases, A4_two_faces_of_a_box)
{
    const Shape     source = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Facet_set facets = both(facets_of(source, "top"), facets_of(source, "s0"));
    const Case_run  each   = inset(source, facets, individual(0.25f));
    expect_sound(each);
    EXPECT_EQ(each.report.rim_facets.size(), 8u);
    EXPECT_NONE(check_rims(each, 0.25));
    EXPECT_NEAR(tag_area(each, "top", Part::inner), 1.5 * 1.5, 1e-4);
    EXPECT_NEAR(tag_area(each, "s0", Part::inner), 1.5 * 1.5, 1e-4);
    const Case_run around = inset(source, facets, region(0.25f));
    expect_sound(around);
    EXPECT_EQ(around.report.rim_facets.size(), 6u);
    EXPECT_NONE(check_rims(around, 0.25));
    EXPECT_NEAR(tag_area(around, "top", Part::inner), 1.5 * 1.75, 1e-4);
    EXPECT_NEAR(tag_area(around, "s0", Part::inner), 1.5 * 1.75, 1e-4);
}

// A5. Outset: the rim goes around the top, into the sides.
TEST(InsetCases, A5_outset_box_top)
{
    const Shape    source = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Case_run run    = inset(source, facets_of(source, "top"), Inset_faces_options{.thickness = 0.25f, .outset = true});
    expect_sound(run);
    EXPECT_EQ(run.report.rim_facets.size(), 4u);
    EXPECT_NONE(check_rims(run, 0.25));
    EXPECT_NEAR(tag_area(run, "top", Part::inner), 4.0, 1e-4);
    for (const char* side : {"s0", "s1", "s2", "s3"}) {
        EXPECT_NEAR(tag_area(run, side, Part::rim), 0.5, 1e-4);
        EXPECT_NEAR(tag_area(run, side, Part::inner), 3.5, 1e-4);
    }
}

// A6. A box without its top, one side. Boundary on: a rim at the open edge too. Off: none there, and the inset ends
// flush on the open edge. Individual insets all four edges.
TEST(InsetCases, A6_open_box)
{
    Shape source = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    source.facets.erase(source.facets.begin() + 4);
    source.tags.erase(source.tags.begin() + 4);
    const Facet_set side = facets_of(source, "s0");
    const Case_run  on   = inset(source, side, Inset_faces_options{.boundary = true, .thickness = 0.25f});
    expect_sound(on);
    EXPECT_EQ(on.report.rim_facets.size(), 4u);
    EXPECT_NONE(check_rims(on, 0.25));
    EXPECT_NEAR(tag_area(on, "s0", Part::inner), 1.5 * 1.5, 1e-4);
    const Case_run off = inset(source, side, Inset_faces_options{.boundary = false, .thickness = 0.25f});
    expect_sound(off);
    EXPECT_EQ(off.report.rim_facets.size(), 3u);
    EXPECT_NONE(check_rims(off, 0.25));
    EXPECT_NEAR(tag_area(off, "s0", Part::inner), 1.5 * 1.75, 1e-4);
    const Case_run each = inset(source, side, individual(0.25f));
    expect_sound(each);
    EXPECT_EQ(each.report.rim_facets.size(), 4u);
}

// A7. Relative offset: the thickness is a share of the edges' length (2 here). Even offset off: the vertex moves the
// thickness along the bisector, which is thickness / sqrt(2) from each edge at a right corner.
TEST(InsetCases, A7_relative_and_uneven)
{
    const Shape    source   = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Case_run relative = inset(source, facets_of(source, "top"), Inset_faces_options{.relative_offset = true, .thickness = 0.1f});
    expect_sound(relative);
    EXPECT_NONE(check_rims(relative, 0.2));
    const Case_run uneven = inset(source, facets_of(source, "top"), Inset_faces_options{.even_offset = false, .thickness = 0.2f});
    expect_sound(uneven);
    EXPECT_NONE(check_rims(uneven, 0.2 / std::sqrt(2.0)));
}

// A8. A pinch: two squares of one plane that share a vertex only. Each gets its own inset vertex there.
TEST(InsetCases, A8_pinch)
{
    const Shape     source = make_four_square_plate();
    const Facet_set facets = both(facets_of(source, "q0"), facets_of(source, "q2"));
    for (const Inset_faces_options& options : {region(0.1f), individual(0.1f)}) {
        const Case_run run = inset(source, facets, options);
        expect_sound(run);
        EXPECT_EQ(run.report.rim_facets.size(), 8u);
        EXPECT_NONE(check_rims(run, 0.1));
        EXPECT_NEAR(tag_area(run, "q0", Part::inner), 0.64, 1e-4);
        EXPECT_NEAR(tag_area(run, "q2", Part::inner), 0.64, 1e-4);
    }
}

// A9. A vertex with two edges only in the middle of an outline edge: the inset runs through.
TEST(InsetCases, A9_collinear_outline_vertex)
{
    Shape source = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    static_cast<void>(split_edge(source, 4, 5, 2));
    for (const Inset_faces_options& options : {region(0.25f), individual(0.25f)}) {
        expect_face_inset(inset(source, facets_of(source, "top"), options), "top", rectangle(2.0, 2.0), 6, 0.25);
    }
}

// A10. Tags and sharpness: a rim facet has the tags of its face and the tag rim, the moved face keeps its tags, and
// the sharpness of an outline edge is on the outline edge and on its moved copy.
TEST(InsetCases, A10_tags_and_sharpness)
{
    const Shape                     shape  = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const std::unique_ptr<Geometry> source = to_geometry(shape);
    source->set_edge_sharpness(4, 5, 3.0f);
    Geometry           result{"inset"};
    Inset_faces_result report;
    erhe::geometry::operation::inset_faces(*source, result, facets_of(shape, "top"), region(0.25f), &report);
    const Shape after = to_shape(result);
    ASSERT_EQ(report.inset_facets.size(), 1u);
    EXPECT_EQ(after.tags[report.inset_facets[0]], std::set<std::string>{"top"});
    std::size_t sharp_edges = 0;
    for (const GEO::index_t f : report.rim_facets) {
        EXPECT_EQ(after.tags[f], (std::set<std::string>{"top", rim_tag}));
        const std::vector<int>& facet = after.facets[f];
        for (std::size_t i = 0; i < facet.size(); ++i) {
            const int  a        = facet[i];
            const int  b        = facet[(i + 1) % facet.size()];
            const bool is_outer = (std::min(a, b) == 4) && (std::max(a, b) == 5);
            const bool is_inner = std::abs(after.points[a].y - 0.25) < eps && std::abs(after.points[b].y - 0.25) < eps && (std::abs(after.points[a].z - 2.0) < eps);
            const float sharpness = result.get_edge_sharpness(static_cast<GEO::index_t>(a), static_cast<GEO::index_t>(b));
            EXPECT_EQ(sharpness, (is_outer || is_inner) ? 3.0f : 0.0f) << a << " - " << b;
            sharp_edges += (sharpness > 0.0f) ? 1 : 0;
        }
    }
    EXPECT_EQ(sharp_edges, 2u);
}

// ============================================================ B: faces of several facets
// A flat edge is no edge: the result is that of the face as one facet.

// B1. Individual, caps as triangles: one rim around the face, none inside it.
TEST(InsetCases, B1_individual_divided_caps)
{
    for (const Outline& outline : {rectangle(3.0, 1.0), regular(6, 1.0), l_outline_from_reflex()}) {
        for (const Caps caps : {Caps::fan, Caps::centre}) {
            if ((caps == Caps::centre) && (outline.size() == 6) && (outline[0].x == 1.0) && (outline[0].y == 1.0)) {
                continue; // the centre of the L is no place to see its outline from
            }
            SCOPED_TRACE(outline.size());
            const Shape source = make_prism(outline, 1.0, caps);
            expect_face_inset(inset(source, facets_of(source, "top"), individual(0.1f)), "top", outline, outline.size(), 0.1);
        }
    }
}

// B2. Individual, a top with a hole as quads, and the cross as three rectangles: rims at the outlines only, the
// hole's too.
TEST(InsetCases, B2_individual_hole_and_cross)
{
    const Outline  outer = regular(6, 1.0);
    const Outline  hole  = regular(6, 0.5);
    const Shape    ring  = make_ring_prism(outer, hole, 1.0);
    const Case_run run   = inset(ring, facets_of(ring, "top"), individual(0.1f));
    expect_sound(run);
    EXPECT_EQ(run.report.rim_facets.size(), 12u);
    EXPECT_NONE(check_rims(run, 0.1));
    EXPECT_NEAR(tag_area(run, "top", Part::inner), inset_area(outer, 0.1) - inset_area(hole, -0.1), 1e-4);
    const Shape cross = make_cross_prism();
    expect_face_inset(inset(cross, facets_of(cross, "top"), individual(0.1f)), "top", cross_outline(), 12, 0.1);
}

// B3. Region, the same divided faces: the result of the face as one facet, each piece with the texture coordinates
// of the plane.
TEST(InsetCases, B3_region_divided_caps)
{
    for (const Outline& outline : {rectangle(3.0, 1.0), regular(6, 1.0), l_outline_from_reflex()}) {
        SCOPED_TRACE(outline.size());
        const Shape source = make_prism(outline, 1.0, Caps::fan);
        expect_face_inset(inset(source, facets_of(source, "top"), region(0.1f)), "top", outline, outline.size(), 0.1);
    }
    const Outline  outer = regular(6, 1.0);
    const Outline  hole  = regular(6, 0.5);
    const Shape    ring  = make_ring_prism(outer, hole, 1.0);
    const Case_run run   = inset(ring, facets_of(ring, "top"), region(0.1f));
    expect_sound(run);
    EXPECT_EQ(run.report.rim_facets.size(), 12u);
    EXPECT_NONE(check_rims(run, 0.1));
    EXPECT_NEAR(tag_area(run, "top", Part::inner), inset_area(outer, 0.1) - inset_area(hole, -0.1), 1e-4);
    const Shape grids = make_box_of_grids();
    expect_face_inset(inset(grids, facets_of(grids, "top"), region(0.25f)), "top", rectangle(2.0, 2.0), 16, 0.25);
}

// B4. Two tags across a flat edge: one face, one rim, and each piece keeps its tag. A face ends where the selection
// does: two of four squares of one plane are a face of 2 x 1.
TEST(InsetCases, B4_individual_two_tags_in_a_face)
{
    const Shape    source = make_two_tag_box();
    const Case_run run    = inset(source, both(facets_of(source, "foot"), facets_of(source, "leg")), individual(0.25f));
    expect_sound(run);
    EXPECT_EQ(run.report.rim_facets.size(), 6u);
    EXPECT_NONE(check_rims(run, 0.25));
    for (const char* tag : {"foot", "leg"}) {
        EXPECT_NEAR(tag_area(run, tag, Part::inner), 0.75 * 1.5, 1e-4);
        EXPECT_NEAR(tag_area(run, tag, Part::rim), 2.0 - (0.75 * 1.5), 1e-4);
    }
    const Shape    plate = make_four_square_plate();
    const Case_run two   = inset(plate, both(facets_of(plate, "q0"), facets_of(plate, "q1")), individual(0.1f));
    expect_sound(two);
    EXPECT_EQ(two.report.rim_facets.size(), 6u);
    EXPECT_NONE(check_rims(two, 0.1));
    for (const char* tag : {"q0", "q1"}) {
        EXPECT_NEAR(tag_area(two, tag, Part::inner), 0.9 * 0.8, 1e-4);
    }
}

// B5. Individual, a face that is a grid: the rim runs along the outline, through the vertices in its edges.
TEST(InsetCases, B5_individual_grid)
{
    const Shape source = make_box_of_grids();
    expect_face_inset(inset(source, facets_of(source, "top"), individual(0.25f)), "top", rectangle(2.0, 2.0), 16, 0.25);
}

// B6. Edge rail in a face: a flat edge is no rail. The corner of the 3 x 1 top where the diagonal ends moves along
// the bisector, as the corner without a diagonal does.
TEST(InsetCases, B6_edge_rail_and_flat_edge)
{
    const Outline  outline = rectangle(3.0, 1.0);
    const Shape    source  = make_prism(outline, 1.0, Caps::fan);
    const Case_run run     = inset(source, facets_of(source, "top"), Inset_faces_options{.edge_rail = true, .thickness = 0.1f});
    expect_face_inset(run, "top", outline, 4, 0.1);
}

// B7 (found in step 3). A face with thin pieces (an outline of ten corners as ear triangles, two of them with areas
// 0.006 and 0.013 beside edges 0.2 and 0.7 long; the coordinates are those of a random probe): the float normal of a
// thin piece is off by 1e-4, and a tangent taken from it moved its vertex out of the plane of the face by that share of
// the thickness, so that two vertices that meet at the room stayed 3e-5 apart. The tangent of an outline edge is that of
// the face: the vertices stay in the plane, and the two are welded.
TEST(InsetCases, B7_thin_pieces_stay_in_the_plane)
{
    const Outline outline{
        {0.705131920, 0.105434985}, {0.698213841, 0.300928013}, {0.752165390, 1.026434620}, {0.095255921, 0.509614060}, {0.049369834, 0.671524697},
        {-0.392313779, 0.491727582}, {-1.059309674, 0.313962256}, {-0.873075385, -1.438176007}, {0.137134714, -1.012546104}, {0.604795963, -0.716178586}
    };
    const double height = 1.3352;
    Shape        shape  = make_prism(outline, height, Caps::ngon);
    const int    n      = static_cast<int>(outline.size());
    const std::vector<std::vector<int>> pieces{{9, 0, 1}, {9, 1, 2}, {9, 2, 3}, {3, 4, 5}, {9, 3, 5}, {9, 5, 6}, {9, 6, 7}, {7, 8, 9}};
    Shape divided;
    divided.points = shape.points;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        if (!shape.tags[f].contains("top")) {
            divided.add(shape.facets[f], *shape.tags[f].begin());
        }
    }
    for (const std::vector<int>& piece : pieces) {
        divided.add({n + piece[0], n + piece[1], n + piece[2]}, "top");
    }
    const Facet_set top = facets_of(divided, "top");
    for (const Inset_faces_options& options : {region(0.3f), individual(0.3f)}) {
        const Case_run run = inset(divided, top, options);
        EXPECT_NONE(get_problems(run, In_planes::yes));
        double off_plane = 0.0;
        for (const GEO::index_t vertex : run.report.inset_vertices) {
            off_plane = std::max(off_plane, std::abs(run.result.points[vertex].z - run.source.points[n].z));
        }
        EXPECT_LT(off_plane, 1e-6);
        const Case_run at_room = inset(divided, top, clamped(with_thickness(options, 1.0)));
        EXPECT_NEAR(at_room.report.thickness_used, 0.3285f, 1e-3f);
        EXPECT_NONE(get_problems(at_room, In_planes::yes));
    }
}

// ============================================================ C: corners

// C1. A 7 degree corner: the inset vertex is 16 thicknesses from the corner, and every rim is the thickness wide.
TEST(InsetCases, C1_blade_corner)
{
    const Outline outline{{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0 * std::tan(7.0 * pi / 180.0)}};
    const Shape   source = make_prism(outline, 1.0, Caps::ngon);
    for (const Inset_faces_options& options : {region(0.05f), individual(0.05f)}) {
        expect_face_inset(inset(source, facets_of(source, "top"), options), "top", outline, 3, 0.05);
    }
}

// C2. The outline turns back over a fold: the top of an L and the side s3 at its reflex corner. The two outline edges
// at that corner are edges of the side s2, which is left out; the rim of the one lies in the top, of the other in s3,
// on opposite sides of the corner, so no single vertex is at the thickness from both lines. The inset vertex stays
// on the corner: both rims narrow to nothing there (an edge without length), every face stays in its plane, and the
// result counts the vertex (and, without edge rail, the other end of the fold). The same at a reflex corner of the
// cross, and for the outset of s2 where the top is a fan: there the rim of the upright edge has no area.
TEST(InsetCases, C2_outline_turns_back_over_a_fold)
{
    const Shape l     = make_prism(l_outline(), 1.0, Caps::ngon);
    const Shape cross = make_prism(cross_outline(), 1.0, Caps::ngon);
    const Shape fan   = make_prism(l_outline(), 1.0, Caps::fan);
    // Only rims are named, and only for what the vertex on the corner does to them.
    const auto expect_tapered_rims = [](const Case_run& run, const std::size_t count) {
        const Problems problems = get_problems(run, In_planes::yes);
        EXPECT_EQ(problems.size(), count);
        for (const std::string& problem : problems) {
            const bool is_rim   = problem.find("rim") != std::string::npos;
            const bool is_taper = (problem.find("an edge of no length") != std::string::npos) || (problem.find("no area") != std::string::npos) || (problem.find("cosine 0.000000") != std::string::npos);
            EXPECT_TRUE(is_rim && is_taper) << problem;
        }
        EXPECT_LE(longest_direction(run), std::sqrt(2.0) + 1e-6);
    };
    for (const bool edge_rail : {false, true}) {
        SCOPED_TRACE(edge_rail);
        const Case_run of_l = inset(l, both(facets_of(l, "top"), facets_of(l, "s3")), Inset_faces_options{.edge_rail = edge_rail, .thickness = 0.1f});
        expect_tapered_rims(of_l, 2);
        EXPECT_EQ(of_l.report.bent_vertices, edge_rail ? 1u : 2u);
        EXPECT_NEAR(tag_area(of_l, "top", Part::rim), 0.05 + 0.095 + 0.19 + 0.19 + 0.09, 1e-4);
        EXPECT_NEAR(tag_area(of_l, "top", Part::inner), 3.0 - 0.615, 1e-4);
        const Case_run of_cross = inset(cross, both(facets_of(cross, "top"), facets_of(cross, "s2")), Inset_faces_options{.edge_rail = edge_rail, .thickness = 0.1f});
        expect_tapered_rims(of_cross, 2);
        EXPECT_EQ(of_cross.report.bent_vertices, edge_rail ? 1u : 2u);
        const Case_run outset = inset(fan, facets_of(fan, "s2"), Inset_faces_options{.edge_rail = edge_rail, .thickness = 0.1f, .outset = true});
        expect_tapered_rims(outset, 4);
        EXPECT_EQ(outset.report.bent_vertices, edge_rail ? 2u : 4u);
        // With the clamp the copy on the corner is welded to its vertex at any thickness: no rim is left without area.
        const Case_run welded_l      = inset(l, both(facets_of(l, "top"), facets_of(l, "s3")), clamped(Inset_faces_options{.edge_rail = edge_rail, .thickness = 0.1f}));
        const Case_run welded_cross  = inset(cross, both(facets_of(cross, "top"), facets_of(cross, "s2")), clamped(Inset_faces_options{.edge_rail = edge_rail, .thickness = 0.1f}));
        const Case_run welded_outset = inset(fan, facets_of(fan, "s2"), clamped(Inset_faces_options{.edge_rail = edge_rail, .thickness = 0.1f, .outset = true}));
        for (const Case_run* run : {&welded_l, &welded_cross, &welded_outset}) {
            EXPECT_NONE(get_problems(*run, In_planes::yes));
            EXPECT_EQ(run->report.thickness_used, 0.1f);
        }
        EXPECT_EQ(welded_l.report.rim_facets.size(), of_l.report.rim_facets.size());
        EXPECT_EQ(welded_outset.report.rim_facets.size() + 1, outset.report.rim_facets.size()); // the rim of the upright edge is gone
    }
}

// C3. The same at a reflex corner of 225 degrees (c = -sin 45): the vertex moves by (t1 + t2) / (1 - c), in the plane
// of the top, so both rims are (1 + c) / (1 - c) of the thickness wide there; the side leaves its plane, and the
// result counts the vertex.
TEST(InsetCases, C3_outline_turns_back_at_225_degrees)
{
    const Outline outline{{0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {1.0, 1.0}, {0.0, 2.0}};
    const Shape   source = make_prism(outline, 1.0, Caps::ngon);
    const double  c      = -std::sqrt(0.5);
    for (const bool edge_rail : {false, true}) {
        SCOPED_TRACE(edge_rail);
        const Case_run run = inset(source, both(facets_of(source, "top"), facets_of(source, "s3")), Inset_faces_options{.edge_rail = edge_rail, .thickness = 0.1f});
        EXPECT_NONE(check_closed(run.result));
        EXPECT_NONE(check_moved_planes(run, {"top"}, 0.0));
        EXPECT_EQ(run.report.bent_vertices, edge_rail ? 1u : 2u); // without edge rail the other end of the fold too
        EXPECT_LE(longest_direction(run), std::sqrt(2.0) + 1e-6);
        // Vertex 8 is the corner on the top: its copy is the only inset vertex there.
        std::size_t found = 0;
        for (std::size_t k = 0; k < run.report.inset_vertices.size(); ++k) {
            const Vec3 moved = run.result.points[run.report.inset_vertices[k]] - Vec3{1.0, 1.0, 1.0};
            if ((GEO::length(run.report.inset_directions[k]) == 0.0f) || (GEO::length(moved) > 0.09)) {
                continue;
            }
            ++found;
            EXPECT_NEAR(moved.y, -0.1 * (1.0 + c) / (1.0 - c), 1e-5); // from the line of the edge to s2, in the top
            EXPECT_NEAR(GEO::dot(moved, Vec3{-std::sqrt(0.5), std::sqrt(0.5), 0.0}), 0.1 * (1.0 + c) / (1.0 - c), 1e-5); // along s3
            EXPECT_NEAR(moved.z, 0.0, 1e-6);
        }
        EXPECT_EQ(found, 1u);
    }
}

// ============================================================ D: depth

// D1. A region over a fold of a box, depth alone: both faces move by the depth, and the fold with them.
TEST(InsetCases, D1_depth_over_a_fold)
{
    const Shape     source = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Facet_set facets = both(facets_of(source, "top"), facets_of(source, "s0"));
    const Case_run  run    = inset(source, facets, region(0.0f, 0.1f));
    expect_sound(run, In_planes::no);
    EXPECT_NONE(check_moved_planes(run, {"top", "s0"}, 0.1));
    EXPECT_NEAR(volume(run.result), 8.0 + (2.0 * 2.1 * 0.1) + (2.0 * 2.0 * 0.1), 1e-4);
}

// D2. The same with every face as two triangles: the depth of a face does not depend on how it is divided.
TEST(InsetCases, D2_depth_over_a_fold_of_triangles)
{
    const Shape     source = triangulated(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon));
    const Facet_set facets = both(facets_of(source, "top"), facets_of(source, "s0"));
    const Case_run  run    = inset(source, facets, region(0.0f, 0.1f));
    expect_sound(run, In_planes::no);
    EXPECT_NONE(check_moved_planes(run, {"top", "s0"}, 0.1));
}

// D3. Three faces at a vertex whose angles differ (the top and two sides of a hexagonal prism): one point is at the
// depth from all three planes, and the vertex goes there. Two rims of the top are bent: each joins an outline vertex
// of the top alone, which moves along its normal, to one of the top and a side, which moves along the sum of two
// normals, and that sum leaves the plane of the rim where the fold is not square to the outline (120 degrees here).
TEST(InsetCases, D3_depth_at_a_vertex_of_three_faces)
{
    const Shape     source = make_prism(regular(6, 1.0), 1.0, Caps::ngon);
    const Facet_set facets = both(facets_of(source, "top"), both(facets_of(source, "s0"), facets_of(source, "s1")));
    const Case_run  run    = inset(source, facets, region(0.0f, 0.1f));
    const Problems  problems = get_problems(run, In_planes::no);
    EXPECT_EQ(problems.size(), 2u);
    for (const std::string& problem : problems) {
        EXPECT_TRUE((problem.find("[rim top ]") != std::string::npos) && (problem.find("not planar") != std::string::npos)) << problem;
    }
    EXPECT_NONE(check_moved_planes(run, {"top", "s0", "s1"}, 0.1));
}

// D4. Outset with depth: the depth moves the faces taken, as without outset (decision 5). On a box the rim then lies
// in the sides, and the box is the depth higher.
TEST(InsetCases, D4_outset_depth_moves_the_faces_taken)
{
    const Shape    source = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Case_run run    = inset(source, facets_of(source, "top"), Inset_faces_options{.thickness = 0.25f, .depth = 0.2f, .outset = true});
    expect_sound(run, In_planes::no);
    EXPECT_NONE(check_moved_planes(run, {"top"}, 0.2));
    EXPECT_NONE(check_moved_planes(run, {"s", "bottom"}, 0.0));
    EXPECT_NEAR(volume(run.result), 8.8, 1e-4);
}

// D5. Outset with depth of two faces over a fold: both move by the depth, the fold with them, and the rims stay in
// the planes of the faces around.
TEST(InsetCases, D5_outset_depth_over_a_fold)
{
    const Shape     source = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Facet_set facets = both(facets_of(source, "top"), facets_of(source, "s0"));
    const Case_run  run    = inset(source, facets, Inset_faces_options{.thickness = 0.25f, .depth = 0.1f, .outset = true});
    expect_sound(run, In_planes::no);
    EXPECT_EQ(run.report.rim_facets.size(), 6u);
    EXPECT_NONE(check_moved_planes(run, {"top", "s0"}, 0.1));
    EXPECT_NONE(check_moved_planes(run, {"s1", "s2", "s3", "bottom"}, 0.0));
    EXPECT_NEAR(volume(run.result), 2.0 * 2.1 * 2.1, 1e-4);
}

// D6. Individual mode, a face of four squares with a vertex in its middle: every vertex of the face has the one
// depth direction of the face, and the rims are at the thickness and the depth.
TEST(InsetCases, D6_individual_depth_of_a_divided_face)
{
    const Shape     source = make_four_square_plate();
    const Facet_set facets = both(both(facets_of(source, "q0"), facets_of(source, "q1")), both(facets_of(source, "q2"), facets_of(source, "q3")));
    const Case_run  run    = inset(source, facets, individual(0.1f, 0.1f));
    expect_sound(run, In_planes::no);
    EXPECT_EQ(run.report.rim_facets.size(), 8u);
    EXPECT_NONE(check_rims(run, 0.1, 0.1));
    EXPECT_NONE(check_moved_planes(run, {"q"}, 0.1));
    ASSERT_EQ(run.report.depth_directions.size(), 9u);
    for (const GEO::vec3f& direction : run.report.depth_directions) {
        EXPECT_EQ(direction.x, 0.0f);
        EXPECT_EQ(direction.y, 0.0f);
        EXPECT_EQ(direction.z, 1.0f);
    }
}

// D7. Individual mode, two divided faces that share the vertex in their middle and nothing else: it goes to the
// point at the depth from both planes, so each face moves along its own normal.
TEST(InsetCases, D7_individual_depth_of_two_faces_at_one_vertex)
{
    Shape shape;
    shape.points = {{0, 0, 0}, {-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}, {0, -1, -1}, {0, 1, -1}, {0, 1, 1}, {0, -1, 1}};
    for (int i = 0; i < 4; ++i) {
        shape.add({0, 1 + i, 1 + ((i + 1) % 4)}, "a");
        shape.add({0, 5 + i, 5 + ((i + 1) % 4)}, "b");
    }
    Facet_set all;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        all.insert(static_cast<GEO::index_t>(f));
    }
    const Case_run run = inset(shape, all, individual(0.1f, 0.1f));
    EXPECT_EQ(run.report.rim_facets.size(), 8u);
    EXPECT_NONE(check_rims(run, 0.1, 0.1));
    EXPECT_NONE(check_moved_planes(run, {"a", "b"}, 0.1));
}

// ============================================================ E: the room of a thickness
// The least thickness at which a facet degenerates: an edge of the outline is used up, or the outline meets itself.

// E1. Faces of one facet: half the width of a 3 x 1 top and of the arms of an L, a short edge (0.1 * sqrt(2) between
// two corners of 135 degrees, used up at its length / (2 cot 67.5)), and a blade's inradius.
TEST(InsetCases, E1_room_of_ngons)
{
    const Shape slab = make_prism(rectangle(3.0, 1.0), 1.0, Caps::ngon);
    const Shape l    = make_prism(l_outline(), 1.0, Caps::ngon);
    const Shape cut  = make_prism(Outline{{0.0, 0.0}, {2.0, 0.0}, {2.0, 2.0}, {0.1, 2.0}, {0.0, 1.9}}, 1.0, Caps::ngon);
    for (const Inset_faces_options& options : {region(0.0f), individual(0.0f)}) {
        expect_room(slab, facets_of(slab, "top"), options, 0.5);
        expect_room(l,    facets_of(l, "top"),    options, 0.5);
        expect_room(cut,  facets_of(cut, "top"),  options, (0.1 * std::sqrt(2.0)) / (2.0 / std::tan(67.5 * pi / 180.0)));
    }
}

// E2. Region, divided faces: the room of the face as one facet where no vertex lies inside it (fan, a ring of quads:
// half the ring's width), and the first vertex inside the face where there is one (a grid of 0.5: 0.5, not 1).
TEST(InsetCases, E2_room_of_divided_faces)
{
    const Shape slab = make_prism(rectangle(3.0, 1.0), 1.0, Caps::fan);
    expect_room(slab, facets_of(slab, "top"), region(0.0f), 0.5);
    const Shape ring = make_ring_prism(regular(6, 1.0), regular(6, 0.5), 1.0);
    expect_room(ring, facets_of(ring, "top"), region(0.0f), 0.25 * std::cos(pi / 6.0));
    const Shape grids = make_box_of_grids();
    expect_room(grids, facets_of(grids, "top"), region(0.0f), 0.5);
}

// E3. The same faces in individual mode.
TEST(InsetCases, E3_room_of_divided_faces_individual)
{
    const Shape slab = make_prism(rectangle(3.0, 1.0), 1.0, Caps::fan);
    expect_room(slab, facets_of(slab, "top"), individual(0.0f), 0.5);
    const Shape ring = make_ring_prism(regular(6, 1.0), regular(6, 0.5), 1.0);
    expect_room(ring, facets_of(ring, "top"), individual(0.0f), 0.25 * std::cos(pi / 6.0));
    const Shape grids = make_box_of_grids();
    expect_room(grids, facets_of(grids, "top"), individual(0.0f), 0.5);
}

// E4. Over the room: the result of the room, with the vertices that meet there welded. A 3 x 1 top at 0.7 is used
// up at 0.5: no top is left, and the rim covers it.
TEST(InsetCases, E4_over_the_room)
{
    const Shape source = make_prism(rectangle(3.0, 1.0), 1.0, Caps::ngon);
    for (const Inset_faces_options& options : {region(0.7f), individual(0.7f)}) {
        const Case_run run = inset(source, facets_of(source, "top"), clamped(options));
        expect_sound(run);
        EXPECT_NEAR(tag_area(run, "top", Part::inner), 0.0, 1e-4);
        EXPECT_NEAR(tag_area(run, "top", Part::rim), 3.0, 1e-4);
        EXPECT_NEAR(volume(run.result), 3.0, 1e-4);
    }
}

// E5. Uneven and relative offset: the copies of the two ends of an outline edge are not at one distance from it, so a rim
// crosses itself before the moved facet does (the moved facets alone would give about 0.69 and 0.27). The reported room is right
// from both sides.
TEST(InsetCases, E5_a_rim_sets_the_room)
{
    const Shape pentagon = make_prism(Outline{{1.1, 1.2}, {-1.6, 0.3}, {-1.4, -0.6}, {0.35, -0.85}, {0.75, -0.7}}, 1.0, Caps::ngon);
    const Shape quad     = make_prism(Outline{{0.5, 0.45}, {0.5, 0.65}, {-1.2, -0.7}, {0.55, -0.85}}, 1.0, Caps::ngon);
    for (const bool is_individual : {false, true}) {
        const Inset_faces_options uneven  {.even_offset = false, .individual = is_individual};
        const Inset_faces_options relative{.relative_offset = true, .individual = is_individual};
        const Inset_faces_result report = inset(pentagon, facets_of(pentagon, "top"), uneven).report;
        EXPECT_EQ(report.limit_cause, erhe::geometry::operation::Limit_cause::facet); // no edge is used up
        EXPECT_EQ(report.limit_edge, (std::pair<GEO::index_t, GEO::index_t>{GEO::NO_INDEX, GEO::NO_INDEX}));
        EXPECT_EQ(report.limit_facet, *facets_of(pentagon, "top").begin());
        const double uneven_room   = report.thickness_limit;
        const double relative_room = inset(quad, facets_of(quad, "top"), relative).report.thickness_limit;
        EXPECT_NEAR(uneven_room, 0.60, 0.02);
        EXPECT_NEAR(relative_room, 0.11, 0.02);
        expect_room(pentagon, facets_of(pentagon, "top"), uneven, uneven_room);
        expect_room(quad, facets_of(quad, "top"), relative, relative_room);
    }
}

// E6. What sets the room, as the bevel names it: an edge of the source that is used up (its vertices and length), else a
// facet. The room is that of the depth asked for and does not read the thickness.
TEST(InsetCases, E6_what_sets_the_room)
{
    using erhe::geometry::operation::Limit_cause;
    const Shape     slab = make_prism(rectangle(3.0, 1.0), 1.0, Caps::ngon);
    const Facet_set top  = facets_of(slab, "top");
    for (const Inset_faces_options& options : {region(0.0f), individual(0.2f), region(0.7f, -0.3f), region(0.1f, 0.3f)}) {
        const Inset_faces_result report = inset(slab, top, options).report;
        EXPECT_NEAR(report.thickness_limit, 0.5f, 1e-6f);
        EXPECT_EQ(report.thickness_used, options.thickness);
        EXPECT_EQ(report.limit_cause, Limit_cause::edge);
        EXPECT_NEAR(report.limit_edge_length, 1.0f, 1e-6f);
        EXPECT_TRUE((report.limit_edge == key(5, 6)) || (report.limit_edge == key(4, 7)));
        EXPECT_EQ(report.limit_facet, *top.begin());
    }
    // An L: the two sides of an arm meet where the edge at its end is used up, and the edge is named.
    const Shape              l    = make_prism(l_outline(), 1.0, Caps::ngon);
    const Inset_faces_result of_l = inset(l, facets_of(l, "top"), region(0.1f)).report;
    EXPECT_NEAR(of_l.thickness_limit, 0.5f, 1e-6f);
    EXPECT_EQ(of_l.limit_cause, Limit_cause::edge);
    EXPECT_NEAR(of_l.limit_edge_length, 1.0f, 1e-6f);
    EXPECT_EQ(of_l.limit_facet, *facets_of(l, "top").begin());
    // A grid: the cell in the corner is used up, and the edge named is an edge of the outline.
    const Shape              grids   = make_box_of_grids();
    const Inset_faces_result of_grid = inset(grids, facets_of(grids, "top"), region(0.1f)).report;
    EXPECT_EQ(of_grid.limit_cause, Limit_cause::edge);
    EXPECT_NEAR(of_grid.limit_edge_length, 0.5f, 1e-6f);
    // Nothing moves: no limit.
    const Shape box = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    Facet_set   all;
    for (std::size_t f = 0; f < box.facets.size(); ++f) {
        all.insert(static_cast<GEO::index_t>(f));
    }
    const Inset_faces_result of_all = inset(box, all, region(0.1f)).report;
    EXPECT_EQ(of_all.limit_cause, Limit_cause::none);
    EXPECT_TRUE(std::isinf(of_all.thickness_limit));
}

// E7. The clamp below the room is the plain result; at thickness and depth 0 every copy lies on its vertex, and the
// welded result is the source. With a depth the copies are apart, and the rim stays.
TEST(InsetCases, E7_clamp_below_the_room)
{
    const Shape     source = make_prism(rectangle(3.0, 1.0), 1.0, Caps::fan);
    const Facet_set top    = facets_of(source, "top");
    for (const Inset_faces_options& options : {region(0.2f), individual(0.2f), region(0.2f, -0.1f)}) {
        const Case_run plain = inset(source, top, options);
        const Case_run limited = inset(source, top, clamped(options));
        EXPECT_EQ(plain.result.facets, limited.result.facets);
        EXPECT_EQ(plain.report.rim_facets, limited.report.rim_facets);
        EXPECT_EQ(limited.report.thickness_used, 0.2f);
    }
    const Case_run at_zero = inset(source, top, clamped(region(0.0f)));
    EXPECT_NONE(get_problems(at_zero, In_planes::yes));
    EXPECT_EQ(at_zero.result.facets.size(), at_zero.source.facets.size());
    EXPECT_TRUE(at_zero.report.rim_facets.empty());
    const Case_run sunk = inset(source, top, clamped(region(0.0f, -0.1f)));
    EXPECT_EQ(sunk.report.rim_facets.size(), 4u);
    EXPECT_NONE(check_closed(sunk.result));
}

// ============================================================ F: the outline crosses a fold of the region
// Two outline edges of different faces meet at a vertex; the region has sharp edges between them.

// F1. One sharp edge between, edge rail: the vertex moves along it, so both faces stay planar (without edge rail
// they bend, as the option says). Top and one side of a
// hexagonal prism, and the outset of a frustum's top, where every side is such a face.
TEST(InsetCases, F1_fold_with_edge_rail)
{
    const Shape    prism = make_prism(regular(6, 1.0), 1.0, Caps::ngon);
    const Case_run folded = inset(prism, both(facets_of(prism, "top"), facets_of(prism, "s0")), Inset_faces_options{.edge_rail = true, .thickness = 0.1f});
    expect_sound(folded);
    const Shape    frustum = tapered(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), 4, 0.5);
    const Case_run outset  = inset(frustum, facets_of(frustum, "top"), Inset_faces_options{.edge_rail = true, .thickness = 0.25f, .outset = true});
    expect_sound(outset);
    EXPECT_NONE(check_rims(outset, 0.25));
}

// F3. Without edge rail the faces at such a vertex bend, and the result counts those vertices; none with the rail
// and none in a flat region.
TEST(InsetCases, F3_bent_vertices)
{
    const Shape     prism   = make_prism(regular(6, 1.0), 1.0, Caps::ngon);
    const Facet_set folded  = both(facets_of(prism, "top"), facets_of(prism, "s0"));
    const Shape     frustum = triangulated(tapered(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), 4, 0.5));
    EXPECT_EQ(inset(prism, folded, Inset_faces_options{.edge_rail = true, .thickness = 0.1f}).report.bent_vertices, 0u);
    EXPECT_EQ(inset(prism, folded, region(0.1f)).report.bent_vertices, 2u);
    EXPECT_EQ(inset(prism, facets_of(prism, "top"), region(0.1f)).report.bent_vertices, 0u);
    EXPECT_EQ(inset(prism, folded, individual(0.1f)).report.bent_vertices, 0u);
    EXPECT_EQ(inset(frustum, facets_of(frustum, "top"), Inset_faces_options{.edge_rail = true, .thickness = 0.25f, .outset = true}).report.bent_vertices, 0u);
    EXPECT_EQ(inset(frustum, facets_of(frustum, "top"), Inset_faces_options{.thickness = 0.25f, .outset = true}).report.bent_vertices, 4u);
}

// F5 (found in step 3). A rail at a corner of the outline that is just over 180 degrees, where the side slopes: the
// tangents of the two outline edges have a cosine above zero, so it is no turn back, but the rail runs outside the top
// (its dot product with the tangent of the top's outline edge is -0.2), and the rim of that edge would be turned over at
// any thickness. The rail is not taken, and the vertex is counted as bent. A prism of a square with a notch of 0.1, its
// top drawn toward the corner at the origin.
TEST(InsetCases, F5_rail_outside_a_face)
{
    Shape shape = make_prism(Outline{{0.0, 0.0}, {2.0, 0.0}, {2.0, 2.0}, {1.0, 1.9}, {0.0, 2.0}}, 0.5, Caps::ngon);
    for (int i = 5; i < 10; ++i) {
        shape.points[i].x *= 0.7;
        shape.points[i].y *= 0.7;
    }
    const Case_run run = inset(shape, both(facets_of(shape, "top"), facets_of(shape, "s2")), Inset_faces_options{.edge_rail = true, .thickness = 0.05f});
    EXPECT_NONE(check_facets(run.result, Planarity::not_required));
    EXPECT_NONE(check_closed(run.result));
    EXPECT_EQ(run.report.bent_vertices, 1u); // the other end of the fold takes its rail
    for (const GEO::index_t rim : run.report.rim_facets) {
        EXPECT_GT(GEO::dot(newell(run.result, run.result.facets[rim]), tag_planes(run.source).at(run.result.tags[rim].contains("top") ? "top" : "s2").normal), 0.0) << describe(run.result, rim);
    }
}

// F6. The same in one plane: a sharp edge inside the top of an L, from its reflex corner to a corner of an arm. It is a
// rail, and it runs outside the face of one of the two outline edges at the reflex corner (dot product -0.7 with its
// tangent). It is not taken: the result is that without edge rail, and nothing is bent.
TEST(InsetCases, F6_sharp_edge_at_a_reflex_corner)
{
    Shape shape = make_prism(l_outline(), 1.0, Caps::ngon);
    shape.facets[6] = {6, 7, 8, 9, 11}; // the top, cut from its reflex corner 9 to the corner 11
    shape.add({9, 10, 11}, "top");
    const Facet_set top = facets_of(shape, "top");
    std::vector<Shape> results;
    for (const bool edge_rail : {false, true}) {
        const std::unique_ptr<Geometry> source = to_geometry(shape);
        source->set_edge_sharpness(9, 11, 1.0f);
        Geometry           result{"inset"};
        Inset_faces_result report;
        erhe::geometry::operation::inset_faces(*source, result, top, Inset_faces_options{.edge_rail = edge_rail, .thickness = 0.1f}, &report);
        results.push_back(to_shape(result));
        EXPECT_EQ(report.bent_vertices, 0u);
        EXPECT_EQ(report.rim_facets.size(), 6u);
        EXPECT_NONE(check_facets(results.back()));
        EXPECT_NONE(check_closed(results.back()));
        EXPECT_NONE(check_source_planes(results.back(), to_shape(*source)));
    }
    EXPECT_EQ(results[0].facets, results[1].facets);
    for (std::size_t i = 0; i < results[0].points.size(); ++i) {
        EXPECT_LT(GEO::length(results[0].points[i] - results[1].points[i]), 1e-6);
    }
}

// F2. Edge rail where the faces beside the fold are triangles: the flat edges are no rails, the fold is.
TEST(InsetCases, F2_fold_of_triangles)
{
    const Shape    frustum = triangulated(tapered(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), 4, 0.5));
    const Case_run outset  = inset(frustum, facets_of(frustum, "top"), Inset_faces_options{.edge_rail = true, .thickness = 0.25f, .outset = true});
    expect_sound(outset);
    EXPECT_NONE(check_rims(outset, 0.25));
}

// ============================================================ G: open and crowded meshes

// G1. Two boxes that share an edge: the face beside it is inset as any other.
TEST(InsetCases, G1_edge_of_four_faces)
{
    Shape shape = make_prism(rectangle(1.0, 1.0), 1.0, Caps::ngon);
    const Shape second = make_prism(Outline{{1.0, 1.0}, {2.0, 1.0}, {2.0, 2.0}, {1.0, 2.0}}, 1.0, Caps::ngon);
    const int   offset = static_cast<int>(shape.points.size());
    const int   remap[8] = {2, offset + 1, offset + 2, offset + 3, 6, offset + 5, offset + 6, offset + 7}; // its first upright is the other's third
    shape.points.insert(shape.points.end(), second.points.begin(), second.points.end());
    for (std::size_t f = 0; f < second.facets.size(); ++f) {
        std::vector<int> facet;
        for (const int vertex : second.facets[f]) {
            facet.push_back(remap[vertex]);
        }
        shape.add(facet, "o" + std::to_string(f));
    }
    for (const Inset_faces_options& options : {region(0.1f), individual(0.1f)}) {
        const Case_run run = inset(shape, facets_of(shape, "s1"), options);
        EXPECT_NONE(check_facets(run.result));
        EXPECT_NONE(check_source_planes(run.result, run.source));
        EXPECT_EQ(run.report.rim_facets.size(), 4u);
        EXPECT_NONE(check_rims(run, 0.1));
    }
}

// ============================================================ S: sequences

// S1. A second inset of the whole top after a first: the first rim is part of the face, so the new rim runs along
// the same outline, inside the old one, and its room is the first thickness.
TEST(InsetCases, S1_inset_of_an_inset_face)
{
    const Shape     box    = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Shape     first  = without_tag(inset(box, facets_of(box, "top"), region(0.3f)).result, rim_tag);
    const Facet_set top    = facets_of(first, "top");
    ASSERT_EQ(top.size(), 5u);
    expect_face_inset(inset(first, top, individual(0.1f)), "top", rectangle(2.0, 2.0), 4, 0.1);
    expect_room(first, top, individual(0.0f), 0.3);
}

// S2. The panel of a first inset, inset again and sunk (the demonstration graph): a slope around the sunk panel.
TEST(InsetCases, S2_sunk_panel)
{
    const Shape    box    = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Case_run first  = inset(box, facets_of(box, "top"), individual(0.25f));
    const Shape    framed = without_tag(first.result, rim_tag);
    const Case_run run    = inset(framed, Facet_set{first.report.inset_facets.begin(), first.report.inset_facets.end()}, individual(0.1f, -0.1f));
    expect_sound(run, In_planes::no);
    EXPECT_NONE(check_rims(run, 0.1, -0.1));
    EXPECT_NEAR(volume(run.result), 8.0 + inset_depth_volume(Outline{{0.25, 0.25}, {1.75, 0.25}, {1.75, 1.75}, {0.25, 1.75}}, 0.1, -0.1), 1e-4);
}

// S3. Uprights bevelled by 0.05, then the top inset: below the room as any face. The room is that of the short
// edges the bevel left (0.0854), where the face as a whole has room for 1.
TEST(InsetCases, S3_bevel_then_inset)
{
    const Shape               box = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const std::unique_ptr<Geometry> source = to_geometry(box);
    Geometry                  bevelled{"bevel"};
    erhe::geometry::operation::bevel_edges(*source, bevelled, uprights(4), erhe::geometry::operation::Bevel_edges_options{.amount = 0.05f});
    const Shape     shape = to_shape(bevelled);
    const Facet_set top   = facets_of(shape, "top");
    ASSERT_EQ(top.size(), 1u);
    const Outline outline = outline_of(shape, *top.begin());
    ASSERT_EQ(outline.size(), 8u);
    for (const Inset_faces_options& options : {region(0.05f), individual(0.05f)}) {
        expect_face_inset(inset(shape, top, options), "top", outline, 8, 0.05);
        expect_room(shape, top, options, (0.05 * std::sqrt(2.0)) / (2.0 / std::tan(67.5 * pi / 180.0)));
    }
}

// S4. The sides inset, then the top rim bevelled: the rims are pieces of the sides, so the bevel is that of the box.
TEST(InsetCases, S4_inset_then_bevel)
{
    const Shape               box    = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Shape               framed = without_tag(inset(box, facets_of(box, "s"), individual(0.3f)).result, rim_tag);
    const std::unique_ptr<Geometry> source = to_geometry(framed);
    Geometry                  bevelled{"bevel"};
    erhe::geometry::operation::bevel_edges(
        *source, bevelled, edges_between(framed, "top", "s"),
        erhe::geometry::operation::Bevel_edges_options{.amount = 0.1f, .loop_slide = false, .between = erhe::geometry::operation::Bevel_between::planar}
    );
    const Shape result = to_shape(bevelled);
    EXPECT_NONE(check_closed(result));
    EXPECT_NONE(check_facets(result));
    EXPECT_NONE(check_source_planes(result, to_shape(*source)));
    EXPECT_NONE(check_convex(result));
    EXPECT_NEAR(volume(result), rim_bevel_volume(rectangle(2.0, 2.0), 2.0, 0.1), 1e-4);
}

// ============================================================ H: the mesh tool's contract

// H1. Thickness and depth 0 give the topology of any amounts, and every vertex moves along its two directions.
TEST(InsetCases, H1_zero_and_directions)
{
    const Shape box   = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Shape fan   = make_prism(l_outline_from_reflex(), 1.0, Caps::fan);
    const Shape ring  = make_ring_prism(regular(6, 1.0), regular(6, 0.5), 1.0);
    const Shape plate = make_four_square_plate();
    const std::vector<std::pair<Shape, Facet_set>> cases = {
        {box,   facets_of(box, "top")},
        {box,   both(facets_of(box, "top"), facets_of(box, "s0"))},
        {fan,   facets_of(fan, "top")},
        {ring,  facets_of(ring, "top")},
        {plate, both(facets_of(plate, "q0"), facets_of(plate, "q2"))}
    };
    for (std::size_t i = 0; i < cases.size(); ++i) {
        SCOPED_TRACE(i);
        for (const Inset_faces_options& options : {
            region(0.05f, 0.1f), individual(0.05f, -0.1f),
            Inset_faces_options{.edge_rail = true, .thickness = 0.05f, .outset = true},
            Inset_faces_options{.thickness = 0.05f, .depth = 0.1f, .outset = true},
            Inset_faces_options{.even_offset = false, .relative_offset = true, .thickness = 0.05f}
        }) {
            expect_fixed_topology(cases[i].first, cases[i].second, options);
        }
    }
}

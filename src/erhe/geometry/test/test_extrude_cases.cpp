// The cases of doc/plans/geometry_graph/extrude_faces.md (A1, B2, ... are its rows).
#include "solid_case_tools.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/extrude_faces.hpp"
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
using erhe::geometry::operation::Extrude_faces_options;
using erhe::geometry::operation::Extrude_faces_result;
using erhe::geometry::operation::Extrude_mode;
using namespace solid_case;

namespace {

const std::string side_tag{erhe::geometry::c_tag_side};

// ---------------------------------------------------------------- shapes and selections

enum class Panels : unsigned int { top, top_and_bottom };

// A box of 2 with a square of 1 in the middle of its top (tag panel, in a frame of four quads with the tag top), and with
// Panels::top_and_bottom a square of 1.5 below (tags under and bottom). No edge of a panel touches a side.
[[nodiscard]] auto make_panel_box(const Panels panels) -> Shape
{
    Shape shape = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    shape.facets.resize(4);
    shape.tags.resize(4);
    for (const double inset : {0.5, 0.25}) {
        for (const Vec2& p : {Vec2{inset, inset}, Vec2{2.0 - inset, inset}, Vec2{2.0 - inset, 2.0 - inset}, Vec2{inset, 2.0 - inset}}) {
            shape.points.push_back(Vec3{p.x, p.y, (inset == 0.5) ? 2.0 : 0.0});
        }
    }
    for (int i = 0; i < 4; ++i) {
        const int j = (i + 1) % 4;
        shape.add({4 + i, 4 + j, 8 + j, 8 + i}, "top");
        if (panels == Panels::top_and_bottom) {
            shape.add({j, i, 12 + i, 12 + j}, "bottom");
        }
    }
    shape.add({8, 9, 10, 11}, "panel");
    if (panels == Panels::top_and_bottom) {
        shape.add({15, 14, 13, 12}, "under");
    } else {
        shape.add({3, 2, 1, 0}, "bottom");
    }
    return shape;
}

// ---------------------------------------------------------------- running

class Case_run
{
public:
    Shape                     source;
    Shape                     result;
    Extrude_faces_result      report;
    std::unique_ptr<Geometry> geometry;
};

[[nodiscard]] auto extrude(const Shape& source, const Facet_set& facets, const Extrude_faces_options& options) -> Case_run
{
    Case_run                        run;
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    run.source   = to_shape(*geometry); // float positions, as the operation sees them
    run.geometry = std::make_unique<Geometry>("extrude");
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

[[nodiscard]] auto along(const Vec3& direction, const double distance) -> Extrude_faces_options
{
    const Vec3 d = unit(direction);
    return Extrude_faces_options{.mode = Extrude_mode::vector, .distance = static_cast<float>(distance), .direction = GEO::vec3f{static_cast<float>(d.x), static_cast<float>(d.y), static_cast<float>(d.z)}};
}

[[nodiscard]] auto with_distance(Extrude_faces_options options, const double distance) -> Extrude_faces_options
{
    options.distance = static_cast<float>(distance);
    return options;
}

// Over the room the distance is the room. The step of the limit sets its option here.
[[nodiscard]] auto clamped(const Extrude_faces_options& options) -> Extrude_faces_options
{
    return options;
}

// ---------------------------------------------------------------- checks

// No edge of a facet goes through another facet (an edge that ends on it, or lies in it, touches and is none).
[[nodiscard]] auto check_no_crossing(const Shape& shape) -> Problems
{
    Problems problems;
    for (std::size_t g = 0; g < shape.facets.size(); ++g) {
        const std::vector<int>& target = shape.facets[g];
        const Vec3              normal = unit(newell(shape, target));
        const Vec3              u      = unit(GEO::cross(normal, (std::abs(normal.x) < 0.9) ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
        const Vec3              v      = GEO::cross(normal, u);
        const Vec3&             origin = shape.points[target[0]];
        for (std::size_t f = 0; (f < shape.facets.size()) && (GEO::length(normal) > 0.0); ++f) {
            const std::vector<int>& facet = shape.facets[f];
            for (std::size_t i = 0; (f != g) && (i < facet.size()); ++i) {
                const int a = facet[i];
                const int b = facet[(i + 1) % facet.size()];
                if ((std::find(target.begin(), target.end(), a) != target.end()) || (std::find(target.begin(), target.end(), b) != target.end())) {
                    continue;
                }
                const double da = GEO::dot(shape.points[a] - origin, normal);
                const double db = GEO::dot(shape.points[b] - origin, normal);
                if (!(((da > eps) && (db < -eps)) || ((da < -eps) && (db > eps)))) {
                    continue;
                }
                const Vec3 hit   = shape.points[a] + ((da / (da - db)) * (shape.points[b] - shape.points[a]));
                const Vec2 p     {GEO::dot(hit - origin, u), GEO::dot(hit - origin, v)};
                int        winds = 0;
                bool       edge  = false; // on the outline of the target
                for (std::size_t k = 0; k < target.size(); ++k) {
                    const Vec3& c = shape.points[target[k]];
                    const Vec3& d = shape.points[target[(k + 1) % target.size()]];
                    const Vec2  q {GEO::dot(c - origin, u), GEO::dot(c - origin, v)};
                    const Vec2  r {GEO::dot(d - origin, u), GEO::dot(d - origin, v)};
                    const double cross = ((r.x - q.x) * (p.y - q.y)) - ((r.y - q.y) * (p.x - q.x));
                    edge = edge || ((std::abs(cross) < (eps * GEO::length(r - q))) && (GEO::dot(p - q, r - q) > -eps) && (GEO::dot(p - r, q - r) > -eps));
                    if ((q.y <= p.y) != (r.y <= p.y)) {
                        winds += ((cross > 0.0) == (r.y > q.y)) ? ((r.y > q.y) ? 1 : -1) : 0;
                    }
                }
                if (!edge && (winds != 0)) {
                    problems.push_back(describe(shape, f) + ": an edge goes through " + describe(shape, g));
                }
            }
        }
    }
    return problems;
}

// No two facets at an edge lie back to back on each other.
[[nodiscard]] auto check_no_folds(const Shape& shape) -> Problems
{
    Problems                                 problems;
    std::map<std::pair<int, int>, std::size_t> directed;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        for (std::size_t i = 0; i < shape.facets[f].size(); ++i) {
            directed[{shape.facets[f][i], shape.facets[f][(i + 1) % shape.facets[f].size()]}] = f;
        }
    }
    for (const std::pair<const std::pair<int, int>, std::size_t>& entry : directed) {
        const std::map<std::pair<int, int>, std::size_t>::const_iterator twin = directed.find({entry.first.second, entry.first.first});
        if ((twin == directed.end()) || (twin->second <= entry.second)) {
            continue;
        }
        if (GEO::dot(unit(newell(shape, shape.facets[entry.second])), unit(newell(shape, shape.facets[twin->second]))) < -flat_cos) {
            problems.push_back(describe(shape, entry.second) + " lies back to back on " + describe(shape, twin->second));
        }
    }
    return problems;
}

// No facet of the source has turned over, and no edge of one has turned around.
[[nodiscard]] auto check_not_turned(const Case_run& run) -> Problems
{
    Problems problems;
    for (std::size_t f = 0; f < run.source.facets.size(); ++f) {
        const std::vector<int>& before = run.source.facets[f];
        const std::vector<int>& after  = run.result.facets[f];
        bool                    turned = GEO::dot(unit(newell(run.source, before)), unit(newell(run.result, after))) < 0.0;
        for (std::size_t i = 0; i < before.size(); ++i) {
            const std::size_t j = (i + 1) % before.size();
            turned = turned || (GEO::dot(run.source.points[before[j]] - run.source.points[before[i]], run.result.points[after[j]] - run.result.points[after[i]]) < 0.0);
        }
        if (turned) {
            problems.push_back(describe(run.result, f) + ": turned over or around");
        }
    }
    return problems;
}

// The facets of the source with a tag of the prefixes lie in their tag's plane moved by `distance` along its normal.
[[nodiscard]] auto check_moved_planes(const Case_run& run, const std::vector<std::string>& prefixes, const double distance) -> Problems
{
    Problems                           problems;
    const std::map<std::string, Plane> planes = tag_planes(run.source);
    for (std::size_t f = 0; f < run.source.facets.size(); ++f) {
        for (const std::string& tag : run.source.tags[f]) {
            if (!std::any_of(prefixes.begin(), prefixes.end(), [&tag](const std::string& prefix) { return tag.rfind(prefix, 0) == 0; })) {
                continue;
            }
            const Plane& plane = planes.at(tag);
            double       worst = 0.0;
            for (const int vertex : run.result.facets[f]) {
                worst = std::max(worst, std::abs(GEO::dot(run.result.points[vertex], plane.normal) - (plane.distance + distance)));
            }
            if ((worst > eps) || !run.result.tags[f].contains(tag)) {
                problems.push_back(describe(run.result, f) + ": off the moved plane of " + tag + " by " + std::to_string(worst));
            }
        }
    }
    return problems;
}

// Every wall is a quad with the tag side alone that stands at a facet of the source.
[[nodiscard]] auto check_walls(const Case_run& run) -> Problems
{
    Problems problems;
    for (const GEO::index_t wall : run.report.wall_facets) {
        const std::vector<int>& facet = run.result.facets[wall];
        bool                    stands = false;
        for (std::size_t f = 0; (f < run.source.facets.size()) && (facet.size() == 4); ++f) {
            const std::vector<int>& moved = run.result.facets[f];
            for (std::size_t i = 0; i < moved.size(); ++i) {
                stands = stands || ((moved[i] == facet[3]) && (moved[(i + 1) % moved.size()] == facet[2]));
            }
        }
        if (!stands || (run.result.tags[wall] != std::set<std::string>{side_tag})) {
            problems.push_back(describe(run.result, wall) + ": no quad with the tag side alone at a moved facet");
        }
    }
    return problems;
}

// The texture keeps its size: a facet of the source has as much texture for its area as before, and a wall as much as
// the facet it stands at, turned the same way (the facet folded over the edge).
[[nodiscard]] auto check_textures(const Case_run& run) -> Problems
{
    Problems problems;
    const auto expect = [&run, &problems](const std::size_t f, const std::size_t like) {
        const double expected = GEO::length(newell(run.result, run.result.facets[f])) * area(run.source.texcoords[like]) / GEO::length(newell(run.source, run.source.facets[like]));
        if (std::abs(area(run.result.texcoords[f]) - expected) > 1e-4) {
            problems.push_back(describe(run.result, f) + ": texture area " + std::to_string(area(run.result.texcoords[f])) + " for " + std::to_string(expected));
        }
    };
    for (std::size_t f = 0; f < run.source.facets.size(); ++f) {
        expect(f, f);
    }
    for (const GEO::index_t wall : run.report.wall_facets) {
        for (std::size_t f = 0; f < run.source.facets.size(); ++f) {
            const std::vector<int>& moved = run.result.facets[f];
            for (std::size_t i = 0; i < moved.size(); ++i) {
                if ((moved[i] == run.result.facets[wall][3]) && (moved[(i + 1) % moved.size()] == run.result.facets[wall][2])) {
                    expect(wall, f);
                }
            }
        }
    }
    return problems;
}

// What is wrong with a result as a mesh.
[[nodiscard]] auto get_problems(const Case_run& run, const Planarity planarity = Planarity::required) -> Problems
{
    Problems problems = check_facets(run.result, planarity);
    for (const Problems& more : {check_closed(run.result), check_no_crossing(run.result), check_no_folds(run.result), check_not_turned(run), check_walls(run)}) {
        problems.insert(problems.end(), more.begin(), more.end());
    }
    if (!run.geometry->validate().empty()) {
        problems.push_back(run.geometry->validate());
    }
    return problems;
}

// A sound result with as many walls, the volume, and the planes of the tags where they belong.
void expect_extrusion(const Case_run& run, const std::size_t wall_count, const double expected_volume, const std::vector<std::string>& moved, const double distance, const std::vector<std::string>& unmoved)
{
    EXPECT_NONE(get_problems(run));
    EXPECT_EQ(run.report.wall_facets.size(), wall_count);
    EXPECT_NEAR(volume(run.result), expected_volume, 1e-4);
    EXPECT_NONE(check_moved_planes(run, moved, distance));
    EXPECT_NONE(check_moved_planes(run, unmoved, 0.0));
}

// The room of a distance of the sign of `room`: just below it the result is sound, just above it is not. The step of the
// limit adds: the report names the room for any distance of that sign.
void expect_room(const Shape& source, const Facet_set& facets, const Extrude_faces_options& options, const double room)
{
    const Case_run below = extrude(source, facets, with_distance(options, 0.98 * room));
    const Case_run above = extrude(source, facets, with_distance(options, 1.02 * room));
    EXPECT_NONE(get_problems(below));
    EXPECT_FALSE(get_problems(above).empty()) << "sound above the room " << room;
}

const Shape   box         = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon); // s0 is y = 0, s1 x = 2, s2 y = 2, s3 x = 0
const Shape   frustum     = tapered(make_prism(rectangle(2.0, 2.0), 1.0, Caps::ngon), 4, 0.5); // top 1 x 1, volume 7 / 3
const Vec3    up          {0.0, 0.0, 1.0};
const std::vector<std::string> box_rest{"s", "bottom"};

} // anonymous namespace

// ============================================================ A: reference
// Faces of one facet, distances that the solid has room for.

// A1. One face out, every mode: four walls, the face at the distance, the rest where it was.
TEST(ExtrudeCases, A1_box_top)
{
    for (const Extrude_faces_options& options : {region(0.5), individual(0.5), along(up, 0.5)}) {
        const Case_run run = extrude(box, facets_of(box, "top"), options);
        expect_extrusion(run, 4, 8.0 + (4.0 * 0.5), {"top"}, 0.5, box_rest);
        EXPECT_NONE(check_textures(run));
    }
}

// A2. Corners above 180 degrees: a wall on every outline edge.
TEST(ExtrudeCases, A2_ngon_tops)
{
    for (const Outline& outline : {l_outline(), cross_outline()}) {
        const Shape source = make_prism(outline, 1.0, Caps::ngon);
        for (const Extrude_faces_options& options : {region(0.3), individual(0.3)}) {
            expect_extrusion(extrude(source, facets_of(source, "top"), options), outline.size(), area(outline) * 1.3, {"top"}, 0.3, box_rest);
        }
    }
}

// A3. A face sunk into a solid that widens below it: a pit with the volume of its prism. A distance below zero, and a
// direction against the face.
TEST(ExtrudeCases, A3_sunk_top)
{
    for (const Extrude_faces_options& options : {region(-0.4), individual(-0.4), along(up, -0.4), along(-1.0 * up, 0.4)}) {
        const Case_run run = extrude(frustum, facets_of(frustum, "top"), options);
        expect_extrusion(run, 4, (7.0 / 3.0) - 0.4, {"top"}, -0.4, box_rest);
        EXPECT_NONE(check_textures(run));
    }
}

// A4. A region over a fold: both planes move by the distance, and the walls stand on the outline of the two together.
TEST(ExtrudeCases, A4_region_over_a_fold)
{
    const Case_run run = extrude(box, both(facets_of(box, "top"), facets_of(box, "s0")), region(0.5));
    expect_extrusion(run, 6, 2.0 * 2.5 * 2.5, {"top", "s0"}, 0.5, {"s1", "s2", "s3", "bottom"});
}

// A5. A direction that leans: the face moves by the distance along it, its plane by the share along the normal.
TEST(ExtrudeCases, A5_vector_leaning)
{
    expect_extrusion(extrude(box, facets_of(box, "top"), along(Vec3{0.6, 0.0, 0.8}, 1.0)), 4, 8.0 + (4.0 * 0.8), {"top"}, 0.8, box_rest);
}

// A6. A face with a hole, in quads: walls at the outline and at the hole. Two faces that touch in a point: each its own.
TEST(ExtrudeCases, A6_hole_and_pinch)
{
    const Shape ring = make_ring_prism(regular(4, 2.0), regular(4, 1.0), 1.0);
    expect_extrusion(extrude(ring, facets_of(ring, "top"), region(0.25)), 8, 6.0 * 1.25, {"top"}, 0.25, {"s", "h", "bottom"});
    const Shape plate = make_four_square_plate();
    for (const Extrude_faces_options& options : {region(0.5), individual(0.5)}) {
        expect_extrusion(extrude(plate, both(facets_of(plate, "q0"), facets_of(plate, "q2")), options), 8, 4.0 + (2.0 * 0.5), {"q0", "q2"}, 0.5, {"q1", "q3", "s", "bottom"});
    }
}

// ============================================================ B: faces of several facets, individual mode
// A face is the facets of one plane joined by flat edges without sharpness: it moves as one, with walls at its outline.

// B1. Caps as triangles, from a corner and around a centre (the L from its corner above 180 degrees alone: its centre
// is that corner).
TEST(ExtrudeCases, B1_individual_triangulated_caps)
{
    for (const Outline& outline : {rectangle(3.0, 1.0), regular(6, 1.0), l_outline_from_reflex()}) {
        for (const Caps caps : {Caps::fan, Caps::centre}) {
            if ((caps == Caps::centre) && (outline.size() == l_outline_from_reflex().size()) && (outline[0].x == 1.0)) {
                continue;
            }
            const Shape source = make_prism(outline, 1.0, caps);
            SCOPED_TRACE(outline.size());
            expect_extrusion(extrude(source, facets_of(source, "top"), individual(0.3)), outline.size(), area(outline) * 1.3, {"top"}, 0.3, box_rest);
        }
    }
}

// B2. A face with a hole as quads, and a cross as three rectangles. Sunk, the walls of the cross lie flat on its sides,
// which are square to the top (out of scope: turned walls): closed, with the volume.
TEST(ExtrudeCases, B2_individual_divided_faces)
{
    const Shape ring = make_ring_prism(regular(4, 2.0), regular(4, 1.0), 1.0);
    expect_extrusion(extrude(ring, facets_of(ring, "top"), individual(0.25)), 8, 6.0 * 1.25, {"top"}, 0.25, {"s", "h", "bottom"});
    const Shape cross = make_cross_prism();
    expect_extrusion(extrude(cross, facets_of(cross, "top"), individual(0.25)), 12, 5.0 * 1.25, {"top"}, 0.25, {"bottom"});
    const Case_run sunk = extrude(cross, facets_of(cross, "top"), individual(-0.25));
    EXPECT_NONE(check_closed(sunk.result));
    EXPECT_NONE(check_walls(sunk));
    EXPECT_EQ(sunk.report.wall_facets.size(), 12u);
    EXPECT_NEAR(volume(sunk.result), 5.0 * 0.75, 1e-4);
    EXPECT_NONE(check_moved_planes(sunk, {"top"}, -0.25));
}

// B3. Two tags across a flat edge are one face, and each piece keeps its tag. Two of four squares of one plane: the
// face ends where the selection ends.
TEST(ExtrudeCases, B3_individual_tags_and_part_of_a_face)
{
    const Shape two = make_two_tag_box();
    expect_extrusion(extrude(two, both(facets_of(two, "foot"), facets_of(two, "leg")), individual(0.5)), 6, 8.0 + (4.0 * 0.5), {"foot", "leg"}, 0.5, box_rest);
    const Shape plate = make_four_square_plate();
    expect_extrusion(extrude(plate, both(facets_of(plate, "q0"), facets_of(plate, "q1")), individual(0.5)), 6, 4.0 + (2.0 * 0.5), {"q0", "q1"}, 0.5, {"q2", "q3", "s", "bottom"});
}

// B4. A grid: the same in both modes.
TEST(ExtrudeCases, B4_grid_top)
{
    const Shape grid = make_box_of_grids();
    for (const Extrude_faces_options& options : {region(0.5), individual(0.5)}) {
        expect_extrusion(extrude(grid, facets_of(grid, "top"), options), 16, 8.0 + (4.0 * 0.5), {"top"}, 0.5, box_rest);
    }
}

// B5. A sharpness on the flat edge divides the face: each piece has its walls all around.
TEST(ExtrudeCases, B5_sharp_flat_edge_divides)
{
    const Shape                     two    = make_two_tag_box();
    const std::unique_ptr<Geometry> source = to_geometry(two);
    source->set_edge_sharpness(8, 9, 1.0f);
    Geometry             result{"extrude"};
    Extrude_faces_result report;
    erhe::geometry::operation::extrude_faces(*source, result, both(facets_of(two, "foot"), facets_of(two, "leg")), individual(0.5), &report);
    EXPECT_EQ(report.wall_facets.size(), 8u);
    EXPECT_NONE(check_closed(to_shape(result)));
}

// B6. Faces of two planes that share an edge, out: a prism on each, and a gap over the edge.
TEST(ExtrudeCases, B6_individual_two_planes)
{
    const Case_run run = extrude(box, both(facets_of(box, "top"), facets_of(box, "s0")), individual(0.5));
    expect_extrusion(run, 8, 8.0 + (2.0 * 4.0 * 0.5), {"top", "s0"}, 0.5, {"s1", "s2", "s3", "bottom"});
}

// ============================================================ C: region mode, directions

// C1. The region of A4 with every face as two triangles.
TEST(ExtrudeCases, C1_region_triangulated)
{
    const Shape source = triangulated(box);
    expect_extrusion(extrude(source, both(facets_of(source, "top"), facets_of(source, "s0")), region(0.5)), 6, 2.0 * 2.5 * 2.5, {"top", "s0"}, 0.5, {"s1", "s2", "s3", "bottom"});
}

// C2. Two faces at an edge of 7 degrees: the edge moves 16.4 distances, and both planes are at the distance.
TEST(ExtrudeCases, C2_sharp_fold)
{
    const double  slope   = std::tan(7.0 * std::numbers::pi / 180.0);
    const Outline outline {{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0 * slope}};
    const Shape   source  = make_prism(outline, 1.0, Caps::ngon);
    const Case_run run    = extrude(source, both(facets_of(source, "s0"), facets_of(source, "s2")), region(0.05));
    EXPECT_NONE(get_problems(run));
    EXPECT_NONE(check_moved_planes(run, {"s0", "s2"}, 0.05));
}

// C3. The outline crosses a fold whose neighbour is not square to it (a hexagon's top and one side): the planes are at the
// distance; the two walls at each end of the fold are not planar (out of scope).
TEST(ExtrudeCases, C3_outline_crosses_a_fold)
{
    const Shape    source = make_prism(regular(6, 1.0), 1.0, Caps::ngon);
    const Case_run run    = extrude(source, both(facets_of(source, "top"), facets_of(source, "s0")), region(0.25));
    EXPECT_NONE(get_problems(run, Planarity::not_required));
    EXPECT_EQ(run.report.wall_facets.size(), 8u);
    EXPECT_NONE(check_moved_planes(run, {"top", "s0"}, 0.25));
    EXPECT_NONE(check_moved_planes(run, {"s1", "s2", "s3", "s4", "s5", "bottom"}, 0.0));
}

// C4. Textures of a region over a fold: a face that grows keeps the size of its texture, and so do the walls, also one
// whose moved edge is nearly used up (the inner sides of an L at 0.9 of their width).
TEST(ExtrudeCases, C4_textures_of_faces_that_change)
{
    EXPECT_NONE(check_textures(extrude(box, both(facets_of(box, "top"), facets_of(box, "s0")), region(0.5))));
    const Shape source = make_prism(l_outline(), 2.0, Caps::ngon);
    EXPECT_NONE(check_textures(extrude(source, both(facets_of(source, "s2"), facets_of(source, "s3")), region(0.9))));
}

// ============================================================ D: vector mode, faces along the direction

// D1. The top and a side, straight up: the side would slide in its own plane, so it stays, and the box is higher.
TEST(ExtrudeCases, D1_vector_along_a_face)
{
    const Case_run run = extrude(box, both(facets_of(box, "top"), facets_of(box, "s0")), along(up, 0.5));
    expect_extrusion(run, 4, 8.0 + (4.0 * 0.5), {"top"}, 0.5, box_rest);
}

// D2. Every face taken lies along the direction: nothing moves, and no wall is made.
TEST(ExtrudeCases, D2_vector_in_the_plane)
{
    const Case_run run = extrude(box, facets_of(box, "top"), along(Vec3{1.0, 0.0, 0.0}, 0.5));
    EXPECT_EQ(run.result.facets, run.source.facets);
    EXPECT_NONE(get_problems(run));
}

// ============================================================ E: the room

// E1. Two faces at a fold that turns in (the inner sides of an L), out: each loses the distance of its width of 1.
TEST(ExtrudeCases, E1_room_of_a_fold_that_turns_in)
{
    const Shape     source = make_prism(l_outline(), 2.0, Caps::ngon);
    const Facet_set facets = both(facets_of(source, "s2"), facets_of(source, "s3"));
    const Case_run  run    = extrude(source, facets, region(0.5));
    EXPECT_NEAR(volume(run.result), 2.0 * (3.0 + (2.0 * 0.5) - (0.5 * 0.5)), 1e-4);
    EXPECT_NONE(check_moved_planes(run, {"s2", "s3"}, 0.5));
    expect_room(source, facets, region(0.0), 1.0);
}

// E2. All faces of a box, in: at half its size nothing is left.
TEST(ExtrudeCases, E2_room_of_a_whole_box)
{
    Facet_set all;
    for (GEO::index_t f = 0; f < 6; ++f) {
        all.insert(f);
    }
    EXPECT_NEAR(volume(extrude(box, all, region(-0.5)).result), 1.0, 1e-4);
    expect_room(box, all, region(0.0), -1.0);
}

// E3. A panel sunk: its floor reaches the bottom at 2, and along a leaning direction a side at 5 / 6.
TEST(ExtrudeCases, E3_room_of_a_sunk_panel)
{
    const Shape     source = make_panel_box(Panels::top);
    const Facet_set panel  = facets_of(source, "panel");
    expect_extrusion(extrude(source, panel, region(-0.5)), 4, 8.0 - 0.5, {"panel"}, -0.5, {"top", "s", "bottom"});
    for (const Extrude_faces_options& options : {region(0.0), individual(0.0)}) {
        expect_room(source, panel, options, -2.0);
    }
    expect_room(source, panel, along(Vec3{0.6, 0.0, -0.8}, 0.0), 5.0 / 6.0);
}

// E4. A panel sunk from each side: the two floors meet at half the height.
TEST(ExtrudeCases, E4_room_of_two_sunk_panels)
{
    const Shape     source = make_panel_box(Panels::top_and_bottom);
    const Facet_set panels = both(facets_of(source, "panel"), facets_of(source, "under"));
    for (const Extrude_faces_options& options : {region(0.0), individual(0.0)}) {
        expect_room(source, panels, options, -1.0);
    }
}

// E5. Over the room with the clamp: the result of the room. The inner sides of the L are used up and leave a box.
TEST(ExtrudeCases, DISABLED_E5_over_the_room)
{
    const Shape    source = make_prism(l_outline(), 2.0, Caps::ngon);
    const Case_run run    = extrude(source, both(facets_of(source, "s2"), facets_of(source, "s3")), clamped(region(1.5)));
    EXPECT_NONE(check_closed(run.result));
    EXPECT_NONE(check_facets(run.result));
    EXPECT_NEAR(volume(run.result), 8.0, 1e-4);
}

// E6. Sunk past the bottom with the clamp: the floor of the panel stops just short of the bottom, a sound solid.
TEST(ExtrudeCases, DISABLED_E6_sunk_over_the_room)
{
    const Shape    source = make_panel_box(Panels::top);
    const Case_run run    = extrude(source, facets_of(source, "panel"), clamped(region(-3.0)));
    EXPECT_NONE(get_problems(run));
    EXPECT_NEAR(volume(run.result), 8.0 - (2.0 * 0.999), 1e-4);
}

// ============================================================ S: sequences

// S1. The top out twice: two walls of one plane, one over the other.
TEST(ExtrudeCases, S1_second_extrude)
{
    const Case_run first  = extrude(box, facets_of(box, "top"), region(0.5));
    const Case_run second = extrude(first.result, facets_of(first.result, "top"), region(0.5));
    EXPECT_NONE(get_problems(second));
    EXPECT_EQ(facets_of(second.result, side_tag).size(), 8u);
    EXPECT_NEAR(volume(second.result), 8.0 + 4.0, 1e-4);
}

// S2. The panel of an inset sunk; and an inset of a face that was moved out.
TEST(ExtrudeCases, S2_with_inset)
{
    const std::unique_ptr<Geometry> source = to_geometry(box);
    Geometry                        framed{"inset"};
    erhe::geometry::operation::Inset_faces_result inset_report;
    erhe::geometry::operation::inset_faces(*source, framed, facets_of(box, "top"), erhe::geometry::operation::Inset_faces_options{.thickness = 0.25f}, &inset_report);
    const Case_run sunk = extrude(to_shape(framed), Facet_set{inset_report.inset_facets.begin(), inset_report.inset_facets.end()}, region(-0.5));
    EXPECT_NONE(get_problems(sunk));
    EXPECT_NEAR(volume(sunk.result), 8.0 - (1.5 * 1.5 * 0.5), 1e-4);

    const Case_run raised = extrude(box, facets_of(box, "top"), region(0.5));
    Geometry       inset{"inset"};
    erhe::geometry::operation::inset_faces(*raised.geometry, inset, facets_of(raised.result, "top"), erhe::geometry::operation::Inset_faces_options{.thickness = 0.25f}, &inset_report);
    EXPECT_EQ(inset_report.rim_facets.size(), 4u);
    EXPECT_NONE(check_closed(to_shape(inset)));
    EXPECT_NONE(check_facets(to_shape(inset)));
}

// S3. The rim of a face that was moved out, bevelled: the bevel of a box of that height. Uprights bevelled, then the top
// out: a wall on each of its eight edges.
TEST(ExtrudeCases, S3_with_bevel)
{
    const Case_run raised = extrude(box, facets_of(box, "top"), region(0.5));
    Geometry       bevelled{"bevel"};
    erhe::geometry::operation::bevel_edges(*raised.geometry, bevelled, edges_between(raised.result, "top", side_tag), erhe::geometry::operation::Bevel_edges_options{.amount = 0.1f});
    EXPECT_NONE(check_closed(to_shape(bevelled)));
    EXPECT_NONE(check_facets(to_shape(bevelled)));
    EXPECT_NEAR(volume(to_shape(bevelled)), rim_bevel_volume(rectangle(2.0, 2.0), 2.5, 0.1), 1e-4);

    const std::unique_ptr<Geometry> source = to_geometry(box);
    Geometry                        rounded{"bevel"};
    erhe::geometry::operation::bevel_edges(*source, rounded, uprights(4), erhe::geometry::operation::Bevel_edges_options{.amount = 0.25f});
    const Shape  shape    = to_shape(rounded);
    const double top_area = 4.0 - (4.0 * 0.5 * 0.25 * 0.25);
    for (const Extrude_faces_options& options : {region(0.5), individual(0.5)}) {
        const Case_run run = extrude(shape, facets_of(shape, "top"), options);
        EXPECT_NONE(get_problems(run));
        EXPECT_EQ(run.report.wall_facets.size(), 8u);
        EXPECT_NEAR(volume(run.result), top_area * 2.5, 1e-4);
    }
}

// ============================================================ H: the mesh tool's contract

// H1. The distance does not change the topology, and a vertex moves on a straight line.
TEST(ExtrudeCases, H1_fixed_topology)
{
    const Shape     source = make_prism(regular(6, 1.0), 1.0, Caps::fan);
    const Facet_set facets = both(facets_of(source, "top"), facets_of(source, "s0"));
    for (const Extrude_faces_options& options : {region(0.0), individual(0.0), along(Vec3{0.6, 0.0, 0.8}, 0.0)}) {
        const Case_run zero = extrude(source, facets, options);
        const Case_run one  = extrude(source, facets, with_distance(options, 0.25));
        const Case_run two  = extrude(source, facets, with_distance(options, 0.5));
        ASSERT_EQ(zero.result.facets, two.result.facets);
        for (std::size_t v = 0; v < zero.result.points.size(); ++v) {
            EXPECT_LT(GEO::length((0.5 * (zero.result.points[v] + two.result.points[v])) - one.result.points[v]), 1e-5);
        }
    }
}

// ============================================================ T: attributes and faces of the first step

namespace {

// The texture of a facet of the source is still the affine function of its plane (planar_texcoord) at every corner.
[[nodiscard]] auto check_texture_function(const Case_run& run, const double distance) -> Problems
{
    Problems problems;
    for (std::size_t f = 0; f < run.source.facets.size(); ++f) {
        const Vec3 normal = unit(newell(run.source, run.source.facets[f]));
        const Vec3 result_normal = unit(newell(run.result, run.result.facets[f]));
        const bool is_moved = GEO::length(run.result.points[run.result.facets[f][0]] - run.source.points[run.source.facets[f][0]]) > 0.0;
        for (std::size_t i = 0; i < run.result.facets[f].size(); ++i) {
            const Vec3 in_source_plane = run.result.points[run.result.facets[f][i]] - ((is_moved ? distance : 0.0) * result_normal);
            const Vec2 expected        = planar_texcoord(in_source_plane, normal);
            if (GEO::length(run.result.texcoords[f][i] - expected) > 1e-4) {
                problems.push_back(describe(run.result, f) + ": texture off by " + std::to_string(GEO::length(run.result.texcoords[f][i] - expected)));
            }
        }
    }
    return problems;
}

} // anonymous namespace

// T1. Corners far outside their facet: at a fold of 7 degrees the edge moves 16.4 distances, 8 times the width of the
// facets. The texture is the same function of the plane there, and so on the faces of a box and of an L that shrink.
TEST(ExtrudeCases, T1_textures_far_outside_a_facet)
{
    const double   slope  = std::tan(7.0 * std::numbers::pi / 180.0);
    const Shape    wedge  = make_prism(Outline{{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0 * slope}}, 1.0, Caps::ngon);
    const Case_run far_out = extrude(wedge, both(facets_of(wedge, "s0"), facets_of(wedge, "s2")), region(2.0));
    EXPECT_NONE(check_moved_planes(far_out, {"s0", "s2"}, 2.0));
    EXPECT_NONE(check_texture_function(far_out, 2.0));
    EXPECT_EQ(far_out.report.limited_vertex_count, 0u);

    EXPECT_NONE(check_texture_function(extrude(box, both(facets_of(box, "top"), facets_of(box, "s0")), region(0.5)), 0.5));
    const Shape l = make_prism(l_outline(), 2.0, Caps::ngon); // a facet with a corner above 180 degrees (the caps) stays
    EXPECT_NONE(check_texture_function(extrude(l, both(facets_of(l, "s2"), facets_of(l, "s3")), region(0.9)), 0.9));
    const Shape collinear = make_two_tag_box(); // s0 and s2 have a vertex inside an edge
    EXPECT_NONE(check_texture_function(extrude(collinear, both(facets_of(collinear, "s0"), facets_of(collinear, "s1")), region(0.5)), 0.5));
    const Shape caps = make_prism(l_outline(), 2.0, Caps::ngon); // the concave top grows over its side
    EXPECT_NONE(check_texture_function(extrude(caps, both(facets_of(caps, "top"), facets_of(caps, "s0")), region(0.5)), 0.5));
}

// T2. Values that are no linear function of the place (a colour at one corner, a texture bent over a quad) do not run
// away when a corner moves 16 widths out: a colour stays within the colours of its facet, and a texture coordinate
// moves by the mean gradient of the facet, not more.
TEST(ExtrudeCases, T2_values_that_are_not_linear)
{
    const double                    slope  = std::tan(7.0 * std::numbers::pi / 180.0);
    const Shape                     wedge  = make_prism(Outline{{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0 * slope}}, 1.0, Caps::ngon);
    const std::unique_ptr<Geometry> source = to_geometry(wedge);
    const GEO::index_t              facet  = *facets_of(wedge, "s0").begin();
    const GEO::index_t              first  = source->get_mesh().facets.corners_begin(facet);
    const GEO::vec2f                bent[4] = {{0.0f, 0.0f}, {1.0f, 0.0f}, {3.0f, 2.0f}, {0.0f, 1.0f}};
    for (GEO::index_t i = 0; i < 4; ++i) {
        source->get_attributes().corner_color_0   .set(first + i, GEO::vec4f{(i == 1) ? 1.0f : 0.0f, 0.25f, 0.5f, 1.0f});
        source->get_attributes().corner_texcoord_1.set(first + i, bent[i]);
    }
    Geometry result{"extrude"};
    erhe::geometry::operation::extrude_faces(*source, result, both(facets_of(wedge, "s0"), facets_of(wedge, "s2")), region(2.0));
    float farthest = 0.0f;
    for (GEO::index_t i = 0; i < 4; ++i) {
        const GEO::vec4f colour = result.get_attributes().corner_color_0.get(first + i);
        EXPECT_GE(colour.x, 0.0f);
        EXPECT_LE(colour.x, 1.0f);
        EXPECT_EQ(colour.y, 0.25f);
        EXPECT_EQ(colour.w, 1.0f);
        farthest = std::max(farthest, GEO::length(result.get_attributes().corner_texcoord_1.get(first + i) - bent[i]));
    }
    // The facet is 4 x 1 and its corners at the fold move 16.4 * 2 along it: at most a gradient of 3 / 4 times that.
    EXPECT_GT(farthest, 1.0f);
    EXPECT_LT(farthest, 0.75f * 33.0f);
}

// T3. Normals, tangents and colours: a moved facet keeps them (its plane and its texture directions are the same), a wall
// has its own flat normal, no tangent, and the colours of the corners it stands at.
TEST(ExtrudeCases, T3_normals_tangents_colours)
{
    const std::unique_ptr<Geometry>  source     = to_geometry(triangulated(box));
    erhe::geometry::Mesh_attributes& attributes = source->get_attributes();
    const GEO::Mesh&                 source_mesh = source->get_mesh();
    for (const GEO::index_t facet : source_mesh.facets) {
        const GEO::vec3f normal = GEO::normalize(erhe::geometry::mesh_facet_normalf(source_mesh, facet));
        for (const GEO::index_t corner : source_mesh.facets.corners(facet)) {
            attributes.corner_normal .set(corner, normal);
            attributes.corner_tangent.set(corner, GEO::vec4f{1.0f, 0.0f, 0.0f, 1.0f});
            attributes.corner_color_0.set(corner, GEO::vec4f{0.125f * static_cast<float>(corner % 8), 0.5f, 0.0f, 1.0f});
        }
    }
    const Shape     shape = triangulated(box);
    const Facet_set taken = both(facets_of(shape, "top"), facets_of(shape, "s0"));
    for (const Extrude_faces_options& options : {region(0.5), individual(0.5), along(Vec3{0.0, -0.6, 0.8}, 0.5)}) {
        Geometry             result{"extrude"};
        Extrude_faces_result report;
        erhe::geometry::operation::extrude_faces(*source, result, taken, options, &report);
        const GEO::Mesh&                       mesh = result.get_mesh();
        const erhe::geometry::Mesh_attributes& made = result.get_attributes();
        for (const GEO::index_t corner : source_mesh.facet_corners) {
            EXPECT_EQ(GEO::length(made.corner_normal .get(corner) - attributes.corner_normal .get(corner)), 0.0f);
            EXPECT_EQ(GEO::length(made.corner_tangent.get(corner) - attributes.corner_tangent.get(corner)), 0.0f);
            if (options.mode != Extrude_mode::region) {
                EXPECT_EQ(GEO::length(made.corner_color_0.get(corner) - attributes.corner_color_0.get(corner)), 0.0f);
            }
            EXPECT_GE(made.corner_color_0.get(corner).x, 0.0f);
            EXPECT_LE(made.corner_color_0.get(corner).x, 0.875f);
        }
        EXPECT_EQ(report.wall_facets.size(), (options.mode == Extrude_mode::individual) ? 8u : 6u);
        for (const GEO::index_t wall : report.wall_facets) {
            const GEO::vec3f normal = GEO::normalize(erhe::geometry::mesh_facet_normalf(mesh, wall));
            const GEO::index_t first = mesh.facets.corners_begin(wall);
            for (GEO::index_t i = 0; i < 4; ++i) {
                EXPECT_LT(GEO::length(made.corner_normal.get(first + i) - normal), 1e-5f);
                EXPECT_FALSE(made.corner_tangent.has(first + i));
                EXPECT_EQ(made.corner_color_0.get(first + i).x, made.corner_color_0.get(first + (3 - i)).x); // as the corner above it
            }
        }
    }
}

// T4. Sharpness with whole faces: on the outline of a face it stays on the edge below and goes with the moved edge; an
// edge inside a face has none, and a wall's uprights have none.
TEST(ExtrudeCases, T4_sharpness_of_a_face)
{
    const Shape                     shape  = make_prism(rectangle(2.0, 2.0), 2.0, Caps::fan); // top: (4, 5, 6), (4, 6, 7)
    const std::unique_ptr<Geometry> source = to_geometry(shape);
    source->set_edge_sharpness(4, 5, 2.0f);
    source->set_edge_sharpness(6, 7, 3.0f);
    Geometry             result{"extrude"};
    Extrude_faces_result report;
    erhe::geometry::operation::extrude_faces(*source, result, facets_of(shape, "top"), individual(0.5), &report);
    ASSERT_EQ(report.wall_facets.size(), 4u);
    const GEO::Mesh& mesh  = result.get_mesh();
    const auto       moved = [&mesh, &source](const GEO::index_t vertex) -> GEO::index_t { // the copy of a vertex of the top
        for (const GEO::index_t corner : source->get_mesh().facet_corners) {
            if ((source->get_mesh().facet_corners.vertex(corner) == vertex) && (mesh.facet_corners.vertex(corner) != vertex)) {
                return mesh.facet_corners.vertex(corner);
            }
        }
        return GEO::NO_INDEX;
    };
    EXPECT_EQ(result.get_edge_sharpness(4, 5), 2.0f);
    EXPECT_EQ(result.get_edge_sharpness(6, 7), 3.0f);
    EXPECT_EQ(result.get_edge_sharpness(moved(4), moved(5)), 2.0f);
    EXPECT_EQ(result.get_edge_sharpness(moved(6), moved(7)), 3.0f);
    EXPECT_EQ(result.get_edge_sharpness(moved(5), moved(6)), 0.0f);
    EXPECT_EQ(result.get_edge_sharpness(moved(4), moved(6)), 0.0f); // inside the face
    EXPECT_EQ(result.get_edge_sharpness(4, moved(4)), 0.0f);
}

// T5. Individual faces that are no plain case. Two squares of one plane with a square between them that is not taken:
// two faces. An edge of three facets: no face goes over it. A facet without area in a cap: it has no normal, so it is a
// face of its own that stays, and the result is closed with the right volume.
TEST(ExtrudeCases, T5_faces_that_are_no_plain_case)
{
    Shape strip = make_prism(rectangle(3.0, 1.0), 1.0, Caps::ngon);
    const int a = split_edge(strip, 4, 5, 2);
    const int b = a + 1;
    const int c = split_edge(strip, 6, 7, 2);
    const int d = c + 1;
    for (std::size_t f = 0; f < strip.facets.size(); ++f) {
        if (strip.tags[f].contains("top")) {
            strip.facets[f] = {4, a, d, 7};
            strip.tags[f]   = {"q0"};
        }
    }
    strip.add({a, b, c, d}, "q1");
    strip.add({b, 5, 6, c}, "q2");
    const Case_run ends = extrude(strip, both(facets_of(strip, "q0"), facets_of(strip, "q2")), individual(0.5));
    expect_extrusion(ends, 8, 3.0 + (2.0 * 0.5), {"q0", "q2"}, 0.5, {"q1", "bottom"});

    Shape fin; // two squares in z = 0 and a third that stands on their common edge
    fin.points = {{0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {2, 1, 0}, {1, 1, 0}, {0, 1, 0}, {1, 0, 1}, {1, 1, 1}};
    fin.add({0, 1, 4, 5}, "left"); fin.add({1, 2, 3, 4}, "right"); fin.add({1, 4, 7, 6}, "fin");
    const Case_run over_fin = extrude(fin, both(facets_of(fin, "left"), facets_of(fin, "right")), individual(0.5));
    EXPECT_EQ(over_fin.report.wall_facets.size(), 8u);
    EXPECT_EQ(over_fin.report.unmoved_vertex_count, 0u);
    EXPECT_NONE(check_moved_planes(over_fin, {"left", "right"}, 0.5));
    EXPECT_NONE(check_moved_planes(over_fin, {"fin"}, 0.0));

    const Shape    sliver = make_prism(Outline{{0.0, 0.0}, {1.0, 0.0}, {2.0, 0.0}, {2.0, 2.0}, {0.0, 2.0}}, 1.0, Caps::fan); // (0, 1, 2) has no area
    const Case_run run    = extrude(sliver, facets_of(sliver, "top"), individual(0.5));
    EXPECT_NONE(check_closed(run.result));
    EXPECT_EQ(run.report.unmoved_vertex_count, 3u);
    EXPECT_EQ(run.report.wall_facets.size(), 7u);
    EXPECT_NEAR(volume(run.result), 4.0 * 1.5, 1e-4);
}

// T6. What the result counts: facets along the direction, and vertices that the longest move holds short (an edge of
// 0.1 degrees would move 1146 distances).
TEST(ExtrudeCases, T6_counts)
{
    EXPECT_EQ(extrude(box, both(facets_of(box, "top"), facets_of(box, "s0")), along(up, 0.5)).report.along_facet_count, 1u);
    EXPECT_EQ(extrude(box, facets_of(box, "top"), along(Vec3{1.0, 0.0, 0.0}, 0.5)).report.along_facet_count, 1u);
    EXPECT_EQ(extrude(box, facets_of(box, "top"), region(0.5)).report.along_facet_count, 0u);
    const double   slope = std::tan(0.1 * std::numbers::pi / 180.0);
    const Shape    blade = make_prism(Outline{{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0 * slope}}, 1.0, Caps::ngon);
    const Case_run run   = extrude(blade, both(facets_of(blade, "s0"), facets_of(blade, "s2")), region(0.001));
    EXPECT_EQ(run.report.limited_vertex_count, 2u);
    EXPECT_EQ(extrude(box, both(facets_of(box, "top"), facets_of(box, "s0")), region(0.5)).report.limited_vertex_count, 0u);
}

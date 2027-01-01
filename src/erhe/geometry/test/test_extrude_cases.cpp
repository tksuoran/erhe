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
#include <functional>
#include <limits>
#include <memory>
#include <numbers>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

using erhe::geometry::Geometry;
using erhe::geometry::operation::Extrude_faces_options;
using erhe::geometry::operation::Extrude_faces_result;
using erhe::geometry::operation::Extrude_mode;
using erhe::geometry::operation::Limit_cause;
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

// `prepare` gives the source what a Shape does not hold.
[[nodiscard]] auto extrude(const Shape& source, const Facet_set& facets, const Extrude_faces_options& options, const std::function<void(Geometry&)>& prepare = {}) -> Case_run
{
    Case_run                        run;
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    if (prepare) {
        prepare(*geometry);
    }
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

// Over the room the distance is the room.
[[nodiscard]] auto clamped(Extrude_faces_options options) -> Extrude_faces_options
{
    options.overlap = erhe::geometry::operation::Extrude_overlap::clamp;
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

enum class Room_of : unsigned int
{
    moved_facets, // a moved facet degenerates
    reach         // a face that moves into the solid leaves it
};

// The room of a distance of the sign of `room`: just below it the result is sound, just above it is not, and the report
// names it for any distance of that sign.
void expect_room(const Shape& source, const Facet_set& facets, const Extrude_faces_options& options, const double room, const Room_of room_of)
{
    const Case_run below = extrude(source, facets, with_distance(options, 0.98 * room));
    const Case_run above = extrude(source, facets, with_distance(options, 1.02 * room));
    EXPECT_NONE(get_problems(below));
    EXPECT_FALSE(get_problems(above).empty()) << "sound above the room " << room;
    for (const Case_run* const run : {&below, &above}) {
        EXPECT_NEAR(run->report.distance_limit, std::abs(room), 1e-5);
        EXPECT_EQ(run->report.limit_cause == Limit_cause::reach, room_of == Room_of::reach);
    }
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
    expect_room(source, facets, region(0.0), 1.0, Room_of::moved_facets);
}

// E2. All faces of a box, in: at half its size nothing is left.
TEST(ExtrudeCases, E2_room_of_a_whole_box)
{
    Facet_set all;
    for (GEO::index_t f = 0; f < 6; ++f) {
        all.insert(f);
    }
    EXPECT_NEAR(volume(extrude(box, all, region(-0.5)).result), 1.0, 1e-4);
    expect_room(box, all, region(0.0), -1.0, Room_of::moved_facets);
}

// E3. A panel sunk: its floor reaches the bottom at 2, and along a leaning direction a side at 5 / 6.
TEST(ExtrudeCases, E3_room_of_a_sunk_panel)
{
    const Shape     source = make_panel_box(Panels::top);
    const Facet_set panel  = facets_of(source, "panel");
    expect_extrusion(extrude(source, panel, region(-0.5)), 4, 8.0 - 0.5, {"panel"}, -0.5, {"top", "s", "bottom"});
    for (const Extrude_faces_options& options : {region(0.0), individual(0.0)}) {
        expect_room(source, panel, options, -2.0, Room_of::reach);
    }
    expect_room(source, panel, along(Vec3{0.6, 0.0, -0.8}, 0.0), 5.0 / 6.0, Room_of::reach);
}

// E4. A panel sunk from each side: the two floors meet at half the height.
TEST(ExtrudeCases, E4_room_of_two_sunk_panels)
{
    const Shape     source = make_panel_box(Panels::top_and_bottom);
    const Facet_set panels = both(facets_of(source, "panel"), facets_of(source, "under"));
    for (const Extrude_faces_options& options : {region(0.0), individual(0.0)}) {
        expect_room(source, panels, options, -1.0, Room_of::reach);
    }
}

// E5. Over the room with the clamp: the result of the room. The inner sides of the L are used up and leave a box.
TEST(ExtrudeCases, E5_over_the_room)
{
    const Shape    source = make_prism(l_outline(), 2.0, Caps::ngon);
    const Case_run run    = extrude(source, both(facets_of(source, "s2"), facets_of(source, "s3")), clamped(region(1.5)));
    EXPECT_NONE(check_closed(run.result));
    EXPECT_NONE(check_facets(run.result));
    EXPECT_NEAR(volume(run.result), 8.0, 1e-4);
}

// E6. Sunk past the bottom with the clamp: the floor of the panel stops just short of the bottom, a sound solid.
TEST(ExtrudeCases, E6_sunk_over_the_room)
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

// ============================================================ L: the limit of the moved facets, the clamp, turned walls

namespace {

const float no_limit = std::numeric_limits<float>::infinity();

// The shape scaled, turned about an axis that is none of the frame, and shifted.
[[nodiscard]] auto placed(Shape shape, const double scale, const double angle, const Vec3& offset) -> Shape
{
    const Vec3 axis = unit(Vec3{1.0, 2.0, 3.0});
    for (Vec3& p : shape.points) {
        const Vec3 q = scale * p;
        p = offset + (std::cos(angle) * q) + (std::sin(angle) * GEO::cross(axis, q)) + (((1.0 - std::cos(angle)) * GEO::dot(axis, q)) * axis);
    }
    return shape;
}

[[nodiscard]] auto get_limit(const Shape& source, const Facet_set& facets, const Extrude_faces_options& options) -> float
{
    return extrude(source, facets, options).report.distance_limit;
}

[[nodiscard]] auto get_turned(const Shape& source, const Facet_set& facets, const Extrude_faces_options& options) -> std::size_t
{
    return extrude(source, facets, options).report.turned_wall_count;
}

// An L whose inner sides have the widths 1 (s2) and 2 (s3).
[[nodiscard]] auto make_uneven_l() -> Shape
{
    return make_prism(Outline{{0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 3.0}, {0.0, 3.0}}, 2.0, Caps::ngon);
}

[[nodiscard]] auto all_facets(const Shape& shape) -> Facet_set
{
    Facet_set all;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        all.insert(static_cast<GEO::index_t>(f));
    }
    return all;
}

[[nodiscard]] auto find_vertex(const Geometry& geometry, const Vec3& at) -> GEO::index_t
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    for (GEO::index_t vertex = 0; vertex < mesh.vertices.nb(); ++vertex) {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, vertex);
        if (GEO::length(Vec3{p.x, p.y, p.z} - at) < eps) {
            return vertex;
        }
    }
    return GEO::NO_INDEX;
}

// The facets taken, as they are in an unwelded result: none is turned over or crosses itself, seen along its source normal.
// An edge may turn in the plane of its facet by any angle while the facet is sound, so edges are not looked at here.
[[nodiscard]] auto check_moved_facets(const Case_run& run, const Facet_set& facets) -> Problems
{
    Problems problems;
    for (const GEO::index_t f : facets) {
        const std::vector<int>& facet  = run.result.facets[f];
        const std::size_t       n      = facet.size();
        const Vec3              before = newell(run.source, run.source.facets[f]);
        if (GEO::length(before) < 1e-9) {
            continue;
        }
        const Vec3 normal = unit(before);
        if (GEO::dot(newell(run.result, facet), normal) <= (1e-6 * GEO::length(before))) {
            problems.push_back(describe(run.result, f) + ": turned over or without area");
            continue;
        }
        const Vec3 u = unit(GEO::cross(normal, (std::abs(normal.x) < 0.9) ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
        const Vec3 v = GEO::cross(normal, u);
        std::vector<Vec2> flat;
        for (const int vertex : facet) {
            flat.push_back(Vec2{GEO::dot(run.result.points[vertex], u), GEO::dot(run.result.points[vertex], v)});
        }
        bool crosses = false;
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = i + 2; j < n; ++j) {
                crosses = crosses || (!((i == 0) && (j == (n - 1))) && segments_cross(flat[i], flat[(i + 1) % n], flat[j], flat[(j + 1) % n]));
            }
        }
        if (crosses) {
            problems.push_back(describe(run.result, f) + ": crosses itself");
        }
    }
    return problems;
}

// An edge of a facet taken runs the other way in `above` than in `below`: between the two its ends have passed each
// other, head on (the edge is used up) or closely (it turns around while a corner goes over an edge of the facet).
[[nodiscard]] auto has_edge_turned_between(const Case_run& below, const Case_run& above, const Facet_set& facets) -> bool
{
    for (const GEO::index_t f : facets) {
        const std::vector<int>& low  = below.result.facets[f];
        const std::vector<int>& high = above.result.facets[f];
        for (std::size_t i = 0; i < low.size(); ++i) {
            const std::size_t j = (i + 1) % low.size();
            if (GEO::dot(below.result.points[low[j]] - below.result.points[low[i]], above.result.points[high[j]] - above.result.points[high[i]]) < 0.0) {
                return true;
            }
        }
    }
    return false;
}

class Gate_counts
{
public:
    int regions     {0};
    int with_limit  {0};
    int far_limit   {0}; // over 100, for solids of size 2
    int bad_below   {0}; // a moved facet is not sound at 0.98 of the limit
    int sound_above {0}; // at 1.02 of it every moved facet is sound and every edge runs as at 0.98
    int bad_clamp   {0}; // the clamped result is not closed, or has a degenerate facet
};

class Gate_case
{
public:
    Shape     source;
    Facet_set facets;
    double    sign{1.0};
};

// A random region of two faces or more over the folds of a random frustum, whose outline is convex or a star.
[[nodiscard]] auto make_gate_case(const unsigned seed, const int s) -> Gate_case
{
    {
        std::mt19937 rng{(seed * 7919u) + static_cast<unsigned>(s)};
        const auto real = [&rng](const double a, const double b) { return std::uniform_real_distribution<double>(a, b)(rng); };
        const int    n       = 3 + static_cast<int>(rng() % 6);
        const bool   is_star = (rng() % 2) == 0;
        const double flatness = real(0.6, 1.0);
        Outline      outline;
        for (int i = 0; i < n; ++i) {
            const double angle  = (2.0 * std::numbers::pi * (i + real(-0.3, 0.3))) / n;
            const double radius = is_star ? real(0.45, 1.0) : 1.0;
            outline.push_back(Vec2{radius * std::cos(angle), radius * flatness * std::sin(angle)});
        }
        const Caps  caps   = ((rng() % 3) == 0) ? Caps::ngon : (((rng() % 2) == 0) ? Caps::fan : Caps::centre);
        const Shape source = tapered(make_prism(outline, real(0.5, 1.5), caps), n, real(0.5, 1.3));
        const int   first  = static_cast<int>(rng() % n);
        const int   run_length = 1 + static_cast<int>(rng() % (n - 1));
        Facet_set   facets = ((rng() % 3) != 0) ? facets_of(source, "top") : Facet_set{};
        for (int i = 0; (i < run_length) || (facets.size() < 2); ++i) {
            for (std::size_t f = 0; f < source.facets.size(); ++f) {
                if (source.tags[f].contains("s" + std::to_string((first + i) % n))) {
                    facets.insert(static_cast<GEO::index_t>(f));
                }
            }
        }
        const double sign = ((rng() % 2) == 0) ? 1.0 : -1.0;
        return Gate_case{.source = source, .facets = facets, .sign = sign};
    }
}

[[nodiscard]] auto run_room_gate(const unsigned seed, const int count) -> Gate_counts
{
    Gate_counts counts;
    for (int s = 0; s < count; ++s) {
        const Gate_case  gate_case = make_gate_case(seed, s);
        const Shape&     source    = gate_case.source;
        const Facet_set& facets    = gate_case.facets;
        const double     sign      = gate_case.sign;
        const Extrude_faces_result report = extrude(source, facets, region(sign * 0.01)).report;
        const float                limit  = report.distance_limit;
        ++counts.regions;
        if ((limit == no_limit) || (report.limit_cause == Limit_cause::reach)) {
            continue; // the reach has its own gate
        }
        if (limit > 100.0f) {
            ++counts.far_limit; // 2 % of it is below what float directions tell at that distance
            continue;
        }
        ++counts.with_limit;
        const std::string what = "seed " + std::to_string(seed) + " case " + std::to_string(s) + " facets " + std::to_string(facets.size()) + " sign " + std::to_string(sign) + " limit " + std::to_string(limit);
        const Case_run below_run = extrude(source, facets, region(sign * 0.98 * limit));
        const Case_run above_run = extrude(source, facets, region(sign * 1.02 * limit));
        const Problems below     = check_moved_facets(below_run, facets);
        Problems       above     = check_moved_facets(above_run, facets);
        if (has_edge_turned_between(below_run, above_run, facets)) {
            above.push_back("an edge has turned around");
        }
        const Case_run clamp = extrude(source, facets, clamped(region(sign * 1.5 * limit)));
        Problems       welded = check_closed(clamp.result);
        for (const std::string& problem : check_facets(clamp.result, Planarity::not_required)) {
            if ((problem.find("a vertex twice") != std::string::npos) || (problem.find("no area") != std::string::npos)) {
                welded.push_back(problem);
            }
        }
        if (!clamp.geometry->validate().empty()) {
            welded.push_back(clamp.geometry->validate());
        }
        if (!below.empty() && (counts.bad_below++ < 3)) {
            ADD_FAILURE() << "below the limit: " << what << join(below);
        }
        if (above.empty() && (counts.sound_above++ < 3)) {
            ADD_FAILURE() << "sound above the limit: " << what;
        }
        if (!welded.empty() && (counts.bad_clamp++ < 3)) {
            ADD_FAILURE() << "clamped: " << what << join(welded);
        }
    }
    return counts;
}

} // anonymous namespace

// L1. The limit is that of the sign asked for, whatever the distance, and 0 asks for the side above 0.
TEST(ExtrudeCases, L1_limit_of_the_sign_asked)
{
    const Shape     source = make_prism(l_outline(), 2.0, Caps::ngon);
    const Facet_set facets = both(facets_of(source, "s2"), facets_of(source, "s3"));
    for (const double distance : {0.0, 0.25, 3.0}) {
        const Case_run run = extrude(source, facets, region(distance));
        EXPECT_NEAR(run.report.distance_limit, 1.0, 1e-5);
        EXPECT_EQ(run.report.distance_used, static_cast<float>(distance));
        EXPECT_EQ(run.report.limit_cause, Limit_cause::edge);
        EXPECT_NEAR(run.report.limit_edge_length, 1.0, 1e-6);
        EXPECT_TRUE(facets.contains(run.report.limit_facet));
        ASSERT_LT(run.report.limit_edge.second, source.points.size());
        EXPECT_NEAR(GEO::length(source.points[run.report.limit_edge.first] - source.points[run.report.limit_edge.second]), 1.0, 1e-6);
    }
    // In, no moved facet is used up: the arm of 1 behind s2 is, which is the reach.
    for (const double distance : {-0.25, -3.0}) {
        const Case_run run = extrude(source, facets, region(distance));
        EXPECT_NEAR(run.report.distance_limit, 1.0, 1e-5);
        EXPECT_EQ(run.report.limit_cause, Limit_cause::reach);
        EXPECT_TRUE(facets_of(source, "s0").contains(run.report.limit_facet));
        EXPECT_EQ(run.report.limit_edge.first, GEO::NO_INDEX);
    }
    // In individual and vector every corner of a facet moves alike: out no limit, in the reach (along the direction
    // 1 / 0.4 of its length).
    for (const Extrude_faces_options& options : {individual(0.5), along(Vec3{0.3, 0.4, 0.5}, 0.5)}) {
        EXPECT_EQ(get_limit(source, facets, options), no_limit);
    }
    EXPECT_NEAR(get_limit(source, facets, individual(-0.5)), 1.0, 1e-5);
    EXPECT_NEAR(get_limit(source, facets, along(Vec3{0.3, 0.4, 0.5}, -0.5)), std::sqrt(0.5) / 0.4, 1e-5);
    EXPECT_EQ(get_limit(box, all_facets(box), region(0.5)), no_limit);
    EXPECT_NEAR(get_limit(box, all_facets(box), region(-0.5)), 1.0, 1e-5);
    // A concave cap and a side, in: the arm of width 1 is used up.
    EXPECT_NEAR(get_limit(source, both(facets_of(source, "top"), facets_of(source, "s0")), region(-0.1)), 1.0, 1e-5);
}

// L2. What is no matter of the distance sets no limit, and none of 0: vertices that stay or are held short, a facet
// that is bent, without area or turned over in the source.
TEST(ExtrudeCases, L2_no_limit_by_accident)
{
    Shape sheet;
    sheet.points = {Vec3{0.0, 0.0, 0.0}, Vec3{1.0, 0.0, 0.0}, Vec3{0.0, 1.0, 0.0}};
    sheet.add({0, 1, 2}, "front");
    sheet.add({0, 2, 1}, "back");
    for (const double distance : {0.0, 0.5, -0.5}) {
        const Case_run run = extrude(sheet, all_facets(sheet), region(distance));
        EXPECT_EQ(run.report.unmoved_vertex_count, 3u);
        EXPECT_EQ(run.report.distance_limit, no_limit);
    }

    // An edge of 0.1 degrees: its vertices are held at 1000 distances, which uses up the width of 4 at 0.004.
    const double    slope  = std::tan(0.1 * std::numbers::pi / 180.0);
    const Shape     blade  = make_prism(Outline{{0.0, 0.0}, {4.0, 0.0}, {4.0, 4.0 * slope}}, 1.0, Caps::ngon);
    const Facet_set wedge  = both(facets_of(blade, "s0"), facets_of(blade, "s2"));
    EXPECT_EQ(get_limit(blade, wedge, region(0.001)), no_limit);
    // In, the two faces meet at the thick end of 0.007 at 0.0035, which the vertices held short tell to a tenth.
    EXPECT_NEAR(get_limit(blade, wedge, region(-0.001)), 0.00375, 0.0003);

    // A top that is no plane, a corner raised by 0.3.
    Shape bent = box;
    bent.points[4].z += 0.3;
    const Facet_set fold = both(facets_of(bent, "top"), facets_of(bent, "s0"));
    EXPECT_EQ(get_limit(bent, fold, region(0.1)), no_limit);
    EXPECT_GT(get_limit(bent, fold, region(-0.1)), 1.0);
    EXPECT_LT(get_limit(bent, fold, region(-0.1)), 2.5);

    // A triangle without area in the far upright of s3, taken with the inner sides of the L.
    Shape thin = make_prism(l_outline(), 2.0, Caps::ngon);
    thin.points.push_back(Vec3{1.0, 2.0, 1.0});
    thin.facets[3] = {3, 4, 12, 10, 9};
    thin.add({10, 12, 4}, "none");
    ASSERT_TRUE(check_closed(thin).empty());
    const Facet_set with_thin = both(both(facets_of(thin, "s2"), facets_of(thin, "s3")), facets_of(thin, "none"));
    for (const double distance : {0.0, 0.5}) {
        EXPECT_NEAR(get_limit(thin, with_thin, region(distance)), 1.0, 1e-5);
    }
    EXPECT_NEAR(get_limit(thin, with_thin, region(-0.5)), 1.0, 1e-5); // the reach

    // The top of a box the wrong way around: the normals at its corners cancel in part.
    Shape wrong = box;
    std::reverse(wrong.facets[4].begin(), wrong.facets[4].end());
    for (const double distance : {0.5, -0.5}) {
        EXPECT_GT(get_limit(wrong, both(facets_of(wrong, "top"), facets_of(wrong, "s0")), region(distance)), 0.5);
    }
}

// L3. Facets whose corners move alike set no limit wherever the mesh is, and a limit goes with the size of the mesh.
TEST(ExtrudeCases, L3_limit_away_from_the_origin)
{
    class Place
    {
    public:
        double scale;
        double angle;
        Vec3   offset;
    };
    const Shape grid = make_box_of_grids();
    const Shape ell  = make_prism(l_outline(), 2.0, Caps::ngon);
    for (const Place& place : {
        Place{1.0,   0.0, Vec3{0.0, 0.0, 0.0}},     Place{0.01,  0.0, Vec3{0.0, 0.0, 0.0}},   Place{100.0, 0.0, Vec3{0.0, 0.0, 0.0}},
        Place{1.0,   0.7, Vec3{100.0, 200.0, 300.0}}, Place{0.01, 0.7, Vec3{1.0, 2.0, 3.0}},  Place{100.0, 0.7, Vec3{1000.0, -2000.0, 3000.0}},
        Place{1.0,   2.1, Vec3{-1000.0, 500.0, 250.0}}
    }) {
        const Shape      flat   = placed(grid, place.scale, place.angle, place.offset);
        const Shape      folded = placed(ell,  place.scale, place.angle, place.offset);
        const Facet_set  inner  = both(facets_of(folded, "s2"), facets_of(folded, "s3"));
        const double     step   = 0.1 * place.scale;
        // Out no limit. In the reach: the whole top slides down the sides to the corners of the bottom, at the height
        // of 2; with the bottom taken too the two meet halfway.
        for (const Extrude_faces_options& options : {region(step), individual(step)}) {
            EXPECT_EQ(get_limit(flat, facets_of(flat, "top"), options), no_limit) << place.scale << " " << place.angle;
            EXPECT_EQ(get_limit(flat, both(facets_of(flat, "top"), facets_of(flat, "bottom")), options), no_limit) << place.scale << " " << place.angle;
        }
        for (const Extrude_faces_options& options : {region(-step), individual(-step)}) {
            EXPECT_NEAR(get_limit(flat, facets_of(flat, "top"), options) / place.scale, 2.0, 1e-4) << place.scale << " " << place.angle;
            EXPECT_NEAR(get_limit(flat, both(facets_of(flat, "top"), facets_of(flat, "bottom")), options) / place.scale, 1.0, 1e-4) << place.scale << " " << place.angle;
        }
        EXPECT_NEAR(get_limit(folded, inner, region(step)) / place.scale, 1.0, 1e-3) << place.scale << " " << place.angle;
        EXPECT_NEAR(get_limit(folded, inner, region(-step)) / place.scale, 1.0, 1e-4) << place.scale << " " << place.angle;
        // The grid's top and a side: the row of squares at the fold is used up at their width of 0.5.
        EXPECT_NEAR(get_limit(flat, both(facets_of(flat, "top"), facets_of(flat, "s0")), region(-step)) / place.scale, 0.5, 1e-3) << place.scale << " " << place.angle;
        EXPECT_EQ(get_limit(flat, both(facets_of(flat, "top"), facets_of(flat, "s0")), region(step)), no_limit) << place.scale << " " << place.angle;
    }
}

// L4. The clamp: below the limit the result of the distance, from the limit up that of the limit, welded. What the weld
// leaves keeps its order, tags, attributes (also ones the library does not know) and sharpness.
TEST(ExtrudeCases, L4_clamp_keeps_what_is_left)
{
    const Shape     source = make_uneven_l();
    const Facet_set facets = both(facets_of(source, "s2"), facets_of(source, "s3"));
    const auto prepare = [](Geometry& geometry) {
        GEO::Mesh& mesh = geometry.get_mesh();
        GEO::Attribute<GEO::index_t> own_facet {mesh.facets.attributes(),        "own_facet"};
        GEO::Attribute<GEO::index_t> own_corner{mesh.facet_corners.attributes(), "own_corner"};
        GEO::Attribute<GEO::index_t> own_vertex{mesh.vertices.attributes(),      "own_vertex"};
        for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
            own_facet[f] = 100 + f;
        }
        for (GEO::index_t c = 0; c < mesh.facet_corners.nb(); ++c) {
            own_corner[c] = 1000 + c;
        }
        for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
            own_vertex[v] = 5000 + v;
        }
        geometry.set_edge_sharpness(4, 10, 2.5f); // the far upright of s3
        geometry.set_edge_sharpness(0, 1, 1.5f);
    };

    const Case_run below_allow = extrude(source, facets, region(0.5), prepare);
    const Case_run below_clamp = extrude(source, facets, clamped(region(0.5)), prepare);
    EXPECT_EQ(below_clamp.report.distance_used, 0.5f);
    EXPECT_EQ(below_clamp.result.facets, below_allow.result.facets);
    ASSERT_EQ(below_clamp.result.points.size(), below_allow.result.points.size());
    for (std::size_t i = 0; i < below_allow.result.points.size(); ++i) {
        EXPECT_EQ(GEO::length(below_clamp.result.points[i] - below_allow.result.points[i]), 0.0);
    }

    const Case_run open = extrude(source, facets, region(1.0), prepare); // at the limit, not welded
    const Case_run run  = extrude(source, facets, clamped(region(1.5)), prepare);
    const Case_run more = extrude(source, facets, clamped(region(40.0)), prepare);
    EXPECT_NEAR(run.report.distance_limit, 1.0, 1e-5);
    EXPECT_EQ(run.report.distance_used, run.report.distance_limit);
    EXPECT_EQ(run.report.limit_cause, Limit_cause::edge);
    EXPECT_EQ(more.result.facets, run.result.facets);
    EXPECT_NONE(check_closed(run.result));
    EXPECT_NONE(check_facets(run.result));
    EXPECT_NONE(check_no_crossing(run.result));
    EXPECT_TRUE(run.geometry->validate().empty());
    EXPECT_NEAR(volume(run.result), 12.0, 1e-4);

    // s2 is used up; the other facets of the source come first, in their order, then the walls.
    const GEO::Mesh&                   mesh = run.geometry->get_mesh();
    const GEO::Attribute<GEO::index_t> own_facet {mesh.facets.attributes(),        "own_facet"};
    const GEO::Attribute<GEO::index_t> own_corner{mesh.facet_corners.attributes(), "own_corner"};
    const GEO::Attribute<GEO::index_t> own_vertex{mesh.vertices.attributes(),      "own_vertex"};
    const std::size_t                  kept = source.facets.size() - 1;
    ASSERT_GT(run.result.facets.size(), kept);
    ASSERT_FALSE(run.report.wall_facets.empty());
    EXPECT_EQ(run.report.wall_facets.front(), kept);
    EXPECT_EQ(run.report.wall_facets.size(), run.result.facets.size() - kept);
    EXPECT_TRUE(std::is_sorted(run.report.wall_facets.begin(), run.report.wall_facets.end()));
    for (std::size_t f = 0; f < run.result.facets.size(); ++f) {
        const GEO::index_t from = own_facet[static_cast<GEO::index_t>(f)] - 100;
        if (f >= kept) {
            EXPECT_TRUE((from == 2) || (from == 3)) << f; // a wall has the attributes of its facet
            EXPECT_EQ(run.result.tags[f], std::set<std::string>{side_tag}) << f;
            continue;
        }
        EXPECT_EQ(from, (f < 2) ? f : (f + 1)) << f;
        EXPECT_EQ(run.result.tags[f], source.tags[from]) << f;
        // Each corner has what the corner at its place has without the weld.
        for (std::size_t i = 0; i < run.result.facets[f].size(); ++i) {
            const GEO::index_t corner = mesh.facets.corners_begin(static_cast<GEO::index_t>(f)) + static_cast<GEO::index_t>(i);
            bool               found  = false;
            for (std::size_t j = 0; j < open.result.facets[from].size(); ++j) {
                if (GEO::length(open.result.points[open.result.facets[from][j]] - run.result.points[run.result.facets[f][i]]) < eps) {
                    found = true;
                    EXPECT_NEAR(GEO::length(run.result.texcoords[f][i] - open.result.texcoords[from][j]), 0.0, 1e-6) << f << " " << i;
                    EXPECT_EQ(own_corner[corner], 1000 + open.geometry->get_mesh().facets.corners_begin(from) + static_cast<GEO::index_t>(j)) << f << " " << i;
                }
            }
            EXPECT_TRUE(found) << f << " " << i;
        }
    }
    for (const GEO::index_t v : {GEO::index_t{0}, GEO::index_t{5}, GEO::index_t{11}}) { // vertices that no facet taken has
        const GEO::index_t vertex = find_vertex(*run.geometry, source.points[v]);
        ASSERT_NE(vertex, GEO::NO_INDEX);
        EXPECT_EQ(own_vertex[vertex], 5000 + v);
    }
    // The sharpness of an edge stays where it was and goes along with the facet.
    const auto sharpness = [&run](const Vec3& a, const Vec3& b) -> float {
        const GEO::index_t va = find_vertex(*run.geometry, a);
        const GEO::index_t vb = find_vertex(*run.geometry, b);
        return ((va == GEO::NO_INDEX) || (vb == GEO::NO_INDEX)) ? -1.0f : run.geometry->get_edge_sharpness(va, vb);
    };
    EXPECT_EQ(sharpness(Vec3{1.0, 3.0, 0.0}, Vec3{1.0, 3.0, 2.0}), 2.5f);
    EXPECT_EQ(sharpness(Vec3{2.0, 3.0, 0.0}, Vec3{2.0, 3.0, 2.0}), 2.5f);
    EXPECT_EQ(sharpness(Vec3{0.0, 0.0, 0.0}, Vec3{2.0, 0.0, 0.0}), 1.5f);
    EXPECT_EQ(sharpness(Vec3{2.0, 0.0, 0.0}, Vec3{2.0, 0.0, 2.0}), 0.0f);
}

// L5. A closed mesh stays closed when the weld uses up a facet or both facets at an edge. Where it would use up
// everything the clamp stops short of the room instead, and a thin rest is left.
TEST(ExtrudeCases, L5_closed_after_the_weld)
{
    // Both inner sides of the L at once (E5), with caps of one facet and of triangles.
    for (const Caps caps : {Caps::ngon, Caps::fan}) {
        const Shape    source = make_prism((caps == Caps::fan) ? l_outline_from_reflex() : l_outline(), 2.0, caps);
        const Case_run run    = extrude(source, both(facets_of(source, (caps == Caps::fan) ? "s5" : "s2"), facets_of(source, (caps == Caps::fan) ? "s0" : "s3")), clamped(region(1.5)));
        EXPECT_NONE(check_closed(run.result));
        EXPECT_NONE(check_facets(run.result));
        EXPECT_TRUE(run.geometry->validate().empty());
        EXPECT_NEAR(volume(run.result), 8.0, 1e-4);
    }

    // All faces of a frustum of height 3, in: the top is used up first, and a pyramid is left.
    const Shape    tall = tapered(make_prism(rectangle(2.0, 2.0), 3.0, Caps::ngon), 4, 0.5);
    const Case_run peak = extrude(tall, all_facets(tall), clamped(region(-5.0)));
    EXPECT_NEAR(peak.report.distance_limit, 0.5 / ((std::sqrt(37.0) / 6.0) - (1.0 / 6.0)), 1e-4);
    EXPECT_EQ(peak.report.distance_used, -peak.report.distance_limit);
    EXPECT_NONE(check_closed(peak.result));
    EXPECT_NONE(check_facets(peak.result));
    EXPECT_EQ(peak.result.facets.size(), 5u);
    EXPECT_EQ(peak.result.points.size(), 5u);
    EXPECT_TRUE(peak.report.wall_facets.empty());
    EXPECT_GT(volume(peak.result), 0.1);

    // All faces of a box, in: at half its size nothing would be left, so it stops at 0.999 of that.
    for (const double distance : {-0.9995, -1.0, -1.5, -40.0}) {
        const Case_run run = extrude(box, all_facets(box), clamped(region(distance)));
        EXPECT_EQ(run.report.distance_used, -0.999f);
        EXPECT_FLOAT_EQ(run.report.distance_limit, 1.0f);
        EXPECT_EQ(run.result.facets.size(), 6u);
        EXPECT_NONE(check_closed(run.result));
        EXPECT_NONE(check_facets(run.result));
        EXPECT_NEAR(volume(run.result), 8.0e-9, 1e-10);
        EXPECT_TRUE(run.report.wall_facets.empty());
        EXPECT_TRUE(run.geometry->validate().empty());
    }
    const Case_run half = extrude(box, all_facets(box), clamped(region(-0.5)));
    EXPECT_EQ(half.result.facets.size(), 6u);
    EXPECT_NEAR(volume(half.result), 1.0, 1e-4);
}

// L6. Turned walls: none in ordinary use, and a count for what no distance makes right (section 6 of the plan).
TEST(ExtrudeCases, L6_turned_walls)
{
    const Shape hexagon = make_prism(regular(6, 1.0), 1.0, Caps::ngon);
    const Shape slanted = tapered(make_prism(turned(regular(5, 1.0), 0.3), 1.5, Caps::ngon), 5, 0.6);
    const Shape ell     = make_prism(l_outline(), 2.0, Caps::ngon);
    const Shape panels  = make_panel_box(Panels::top);
    const Shape ring    = make_ring_prism(regular(4, 2.0), regular(4, 1.0), 1.0);
    const Shape grid    = make_box_of_grids();

    // One face out of a convex solid, any face and mode.
    for (const Shape* const solid : {&box, &frustum, &hexagon, &slanted}) {
        for (std::size_t f = 0; f < solid->facets.size(); ++f) {
            const Facet_set one{static_cast<GEO::index_t>(f)};
            for (const Extrude_faces_options& options : {region(0.3), individual(0.3), along(unit(newell(*solid, solid->facets[f])) + Vec3{0.1, 0.2, 0.05}, 0.3)}) {
                EXPECT_EQ(get_turned(*solid, one, options), 0u) << f;
            }
        }
    }
    // A panel in and out, also along a direction that leans; a frustum top, whose sides lean back, sunk.
    for (const Extrude_faces_options& options : {region(-0.5), individual(-0.5), region(0.5), individual(0.5), along(up, -0.5), along(Vec3{0.6, 0.0, -0.8}, 0.5)}) {
        EXPECT_EQ(get_turned(panels, facets_of(panels, "panel"), options), 0u);
    }
    EXPECT_EQ(get_turned(frustum, facets_of(frustum, "top"), region(-0.3)), 0u);
    // Regions over folds, out: two faces of a box, of a hexagon (C3), the top of a grid and a side, of an L with its caps.
    for (const Extrude_faces_options& options : {region(0.5), individual(0.5), region(0.0)}) {
        EXPECT_EQ(get_turned(box,     both(facets_of(box,     "top"), facets_of(box,     "s0")), options), 0u);
        EXPECT_EQ(get_turned(hexagon, both(facets_of(hexagon, "top"), facets_of(hexagon, "s0")), options), 0u);
        EXPECT_EQ(get_turned(grid,    both(facets_of(grid,    "top"), facets_of(grid,    "s0")), options), 0u);
        EXPECT_EQ(get_turned(ell,     both(facets_of(ell,     "top"), facets_of(ell,     "bottom")), options), 0u);
        EXPECT_EQ(get_turned(ring,    facets_of(ring, "top"), options), 0u); // a face with a hole
    }
    EXPECT_EQ(get_turned(ell, both(facets_of(ell, "s2"), facets_of(ell, "s3")), region(0.5)), 0u);
    EXPECT_EQ(get_turned(box, both(facets_of(box, "top"), facets_of(box, "s0")), along(up, 0.5)), 0u); // D1: the side stays
    // A sheet with a boundary: all of it, and a part.
    Shape sheet;
    for (int y = 0; y < 4; ++y) {
        for (int x = 0; x < 4; ++x) {
            sheet.points.push_back(Vec3{1.0 * x, 1.0 * y, 0.1 * x * y});
        }
    }
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            sheet.add({(4 * y) + x, (4 * y) + x + 1, (4 * y) + x + 5, (4 * y) + x + 4}, "q" + std::to_string((3 * y) + x));
        }
    }
    for (const Extrude_faces_options& options : {region(0.3), region(-0.3), along(up, 0.3), along(up, -0.3)}) {
        EXPECT_EQ(get_turned(sheet, all_facets(sheet), options), 0u);
        EXPECT_EQ(get_turned(sheet, both(facets_of(sheet, "q0"), facets_of(sheet, "q1")), options), 0u);
    }
    Shape flat_sheet = sheet;
    for (Vec3& p : flat_sheet.points) {
        p.z = 0.0;
    }
    for (const Extrude_faces_options& options : {individual(0.3), individual(-0.3)}) {
        EXPECT_EQ(get_turned(flat_sheet, all_facets(flat_sheet), options), 0u);
        EXPECT_EQ(get_turned(flat_sheet, both(facets_of(flat_sheet, "q0"), facets_of(flat_sheet, "q4")), options), 0u); // touch in a point
    }

    // Sunk straight down neighbours that are square to it: each wall lies on one.
    for (const Extrude_faces_options& options : {region(-0.5), individual(-0.5), along(up, -0.5)}) {
        EXPECT_EQ(get_turned(box, facets_of(box, "top"), options), 4u);
    }
    EXPECT_EQ(get_turned(ring, facets_of(ring, "top"), region(-0.25)), 8u);
    EXPECT_EQ(get_turned(ell, both(facets_of(ell, "s2"), facets_of(ell, "s3")), region(-0.5)), 6u); // on the caps and the outer sides
    // Out of a fold that turns in, beside the face taken: the wall at the fold lies on the other inner side.
    EXPECT_EQ(get_turned(ell, facets_of(ell, "s2"), region(0.3)), 1u);
    // A direction that leans into a neighbour: through a side of the box, flat on two; into the other inner side of the
    // L, which the walls on the caps go through as well, since their ends at the fold are inside the solid.
    EXPECT_EQ(get_turned(box, facets_of(box, "top"), along(Vec3{0.6, 0.0, -0.8}, 0.5)), 3u);
    EXPECT_EQ(get_turned(ell, facets_of(ell, "s2"), along(Vec3{-0.6, 0.8, 0.0}, 0.3)), 3u);
    // Sunk under neighbours at less than 90 degrees: the bottom of a frustum; one of its sides, whose lower vertices
    // leave through the bottom with the wall there and the two walls that end at them.
    EXPECT_EQ(get_turned(frustum, facets_of(frustum, "bottom"), region(-0.2)), 4u);
    EXPECT_EQ(get_turned(frustum, facets_of(frustum, "s0"), region(-0.2)), 3u);
    // Individual: two faces of a fold sunk, two out of a fold that turns in, pieces divided by a sharp flat edge (B5).
    EXPECT_EQ(get_turned(box, both(facets_of(box, "top"), facets_of(box, "s0")), individual(-0.5)), 8u);
    EXPECT_EQ(get_turned(ell, both(facets_of(ell, "s2"), facets_of(ell, "s3")), individual(0.3)), 2u);
    // Individual, out: the walls of two faces at a ridge part, those at a valley cross.
    Shape ridge = sheet;
    for (Vec3& p : ridge.points) {
        p.z = -0.2 * std::abs(p.x - 1.0);
    }
    EXPECT_EQ(get_turned(ridge, both(facets_of(ridge, "q0"), facets_of(ridge, "q1")), individual(0.3)), 0u);
    EXPECT_EQ(get_turned(ridge, both(facets_of(ridge, "q0"), facets_of(ridge, "q1")), individual(-0.3)), 2u);
    const Shape two = make_two_tag_box();
    const auto sharpen = [](Geometry& geometry) { geometry.set_edge_sharpness(8, 9, 1.0f); };
    for (const double distance : {0.5, -0.5}) {
        const Case_run divided = extrude(two, both(facets_of(two, "foot"), facets_of(two, "leg")), individual(distance), sharpen);
        EXPECT_EQ(divided.report.wall_facets.size(), 8u);
        EXPECT_EQ(divided.report.turned_wall_count, (distance > 0.0) ? 2u : 8u);
    }
}

// G1. The gate of the limit: random regions over folds of random solids, sound just below it and not above it.
TEST(ExtrudeCases, G1_random_rooms)
{
    const Gate_counts counts = run_room_gate(1, 400);
    EXPECT_GT(counts.with_limit, 100);
    EXPECT_EQ(counts.bad_below, 0);
    EXPECT_EQ(counts.sound_above, 0);
    EXPECT_EQ(counts.bad_clamp, 0);
}

// ============================================================ R: the reach of faces that move into the solid

namespace {

// The quad with the tag (its one facet, corners c0 to c3) becomes a frame of four quads with that tag around a panel
// from c0 + u0 (c1 - c0) + v0 (c3 - c0) to the same with u1 and v1.
[[nodiscard]] auto with_panel(Shape shape, const std::string& tag, const Vec2& from, const Vec2& to, const std::string& panel_tag) -> Shape
{
    const GEO::index_t     f     = *facets_of(shape, tag).begin();
    const std::vector<int> outer = shape.facets[f];
    const Vec3             c0    = shape.points[outer[0]];
    const Vec3             u     = shape.points[outer[1]] - c0;
    const Vec3             v     = shape.points[outer[3]] - c0;
    const int              first = static_cast<int>(shape.points.size());
    for (const Vec2& p : {Vec2{from.x, from.y}, Vec2{to.x, from.y}, Vec2{to.x, to.y}, Vec2{from.x, to.y}}) {
        shape.points.push_back(c0 + (p.x * u) + (p.y * v));
    }
    shape.facets[f] = {outer[0], outer[1], first + 1, first};
    for (int i = 1; i < 4; ++i) {
        const int j = (i + 1) % 4;
        shape.add({outer[i], outer[j], first + j, first + i}, tag);
    }
    shape.add({first, first + 1, first + 2, first + 3}, panel_tag);
    return shape;
}

[[nodiscard]] auto reversed(Shape shape) -> Shape
{
    for (std::vector<int>& facet : shape.facets) {
        std::reverse(facet.begin(), facet.end());
    }
    return shape;
}

// `other` as a second part of `shape`, moved by `offset`.
[[nodiscard]] auto joined(Shape shape, const Shape& other, const Vec3& offset) -> Shape
{
    const int first = static_cast<int>(shape.points.size());
    for (const Vec3& p : other.points) {
        shape.points.push_back(p + offset);
    }
    for (std::size_t f = 0; f < other.facets.size(); ++f) {
        std::vector<int> facet = other.facets[f];
        for (int& vertex : facet) {
            vertex += first;
        }
        shape.facets.push_back(facet);
        shape.tags.push_back({"part"});
    }
    return shape;
}

[[nodiscard]] auto get_report(const Shape& source, const Facet_set& facets, const Extrude_faces_options& options) -> Extrude_faces_result
{
    return extrude(source, facets, options).report;
}

class Reach_gate_counts
{
public:
    int cases       {0};
    int with_reach  {0};
    int grazing     {0}; // 2 % of the reach is under 0.001 across the facet reached: the checks tell nothing
    int bad_below   {0}; // one panel: not sound at 0.98 of the reach
    int late        {0}; // two panels: not sound at 0.98, the pits meet edge against edge
    int pairs       {0}; // two panels, with a reach
    int sound_above {0};
    int bad_clamp   {0};
};


class Reach_gate_case
{
public:
    Shape                 source;
    Facet_set             panel; // empty: no case
    Extrude_faces_options options;
    Vec3                  direction{0.0, 0.0, 0.0};
    double                sign   {1.0};
    int                   mode   {0};
    bool                  is_star{false};
    bool                  is_pair{false};
};

// A panel (an inset) in a side or the top of a random frustum, whose outline is convex or a star, sunk in a random mode;
// in one case of three a panel in each of two faces, and in one of three a panel in a solid that has a pit already.
[[nodiscard]] auto make_reach_gate_case(const unsigned seed, const int s) -> Reach_gate_case
{
    std::mt19937 rng{(seed * 104729u) + static_cast<unsigned>(s)};
    const auto real = [&rng](const double a, const double b) { return std::uniform_real_distribution<double>(a, b)(rng); };
    const int    n        = 3 + static_cast<int>(rng() % 6);
    const bool   is_star  = (rng() % 3) == 0;
    const double flatness = real(0.6, 1.0);
    Outline      outline;
    for (int i = 0; i < n; ++i) {
        const double angle  = (2.0 * std::numbers::pi * (i + real(-0.3, 0.3))) / n;
        const double radius = is_star ? real(0.45, 1.0) : 1.0;
        outline.push_back(Vec2{radius * std::cos(angle), radius * flatness * std::sin(angle)});
    }
    const Shape        solid = tapered(make_prism(outline, real(0.5, 1.5), Caps::ngon), n, real(0.6, 1.3));
    const GEO::index_t face  = (!is_star && ((rng() % 3) == 0)) ? static_cast<GEO::index_t>(n) : static_cast<GEO::index_t>(rng() % n);
    // Each panel with its own thickness, so that no edges of two pits lie in one plane by construction.
    const int          kind     = static_cast<int>(rng() % 3);
    const bool         is_pair  = (kind == 1);
    const bool         is_older = (kind == 2); // the first panel is sunk before the second is made
    const GEO::index_t second  = static_cast<GEO::index_t>((face + 1 + (rng() % n)) % (n + 1));
    Shape              source  = solid;
    Facet_set          panel;
    for (const GEO::index_t taken : (is_pair || is_older) ? std::vector<GEO::index_t>{face, second} : std::vector<GEO::index_t>{face}) {
        double least_edge = std::numeric_limits<double>::max();
        for (std::size_t i = 0; i < solid.facets[taken].size(); ++i) {
            least_edge = std::min(least_edge, GEO::length(solid.points[solid.facets[taken][(i + 1) % solid.facets[taken].size()]] - solid.points[solid.facets[taken][i]]));
        }
        const std::unique_ptr<Geometry>               geometry = to_geometry(source);
        Geometry                                      framed{"framed"};
        erhe::geometry::operation::Inset_faces_result inset;
        erhe::geometry::operation::inset_faces(*geometry, framed, Facet_set{taken}, erhe::geometry::operation::Inset_faces_options{.thickness = static_cast<float>(real(0.05, 0.2) * least_edge)}, &inset);
        source = to_shape(framed);
        if (inset.inset_facets != std::vector<GEO::index_t>{taken}) {
            return Reach_gate_case{}; // the panel keeps the index of its face
        }
        panel.insert(taken);
        if (is_older && (taken == face)) {
            const Extrude_faces_result report = extrude(source, panel, region(-0.01)).report;
            if (report.limit_cause != Limit_cause::reach) {
                return Reach_gate_case{};
            }
            const Case_run pit = extrude(source, panel, region(-real(0.3, 0.8) * report.distance_limit));
            if (!get_problems(pit).empty()) {
                return Reach_gate_case{};
            }
            source = pit.result;
            panel.clear();
        }
    }
    if (panel.empty() || !check_facets(source).empty()) {
        return Reach_gate_case{};
    }
    const Vec3                  normal    = unit(newell(source, source.facets[*panel.begin()]));
    const int                   mode      = static_cast<int>(rng() % (is_pair ? 2 : 3));
    const Vec3                  direction = (mode == 2) ? unit((-1.0 * normal) + (0.6 * Vec3{real(-1.0, 1.0), real(-1.0, 1.0), real(-1.0, 1.0)})) : (-1.0 * normal);
    const double                sign      = (mode == 2) ? 1.0 : -1.0;
    const Extrude_faces_options options   = (mode == 0) ? region(-0.01) : ((mode == 1) ? individual(-0.01) : along(direction, 0.01));
    return Reach_gate_case{.source = source, .panel = panel, .options = options, .direction = direction, .sign = sign, .mode = mode, .is_star = is_star, .is_pair = is_pair};
}

[[nodiscard]] auto run_reach_gate(const unsigned seed, const int count) -> Reach_gate_counts
{
    Reach_gate_counts counts;
    for (int s = 0; s < count; ++s) {
        const Reach_gate_case       gate_case = make_reach_gate_case(seed, s);
        const Shape&                source    = gate_case.source;
        const Facet_set&            panel     = gate_case.panel;
        const Extrude_faces_options options   = gate_case.options;
        const Vec3                  direction = gate_case.direction;
        const double                sign      = gate_case.sign;
        const int                   mode      = gate_case.mode;
        const bool                  is_pair   = gate_case.is_pair;
        ++counts.cases;
        if (panel.empty()) {
            continue;
        }
        const Extrude_faces_result  report    = get_report(source, panel, options);
        if (report.limit_cause != Limit_cause::reach) {
            continue;
        }
        ++counts.with_reach;
        const double reach = report.distance_limit;
        if (is_pair ? (reach < 0.25) : ((0.02 * reach * std::abs(GEO::dot(direction, unit(newell(source, source.facets[report.limit_facet]))))) < 0.001)) {
            ++counts.grazing;
            continue;
        }
        counts.pairs += is_pair ? 1 : 0;
        const std::string what  = "seed " + std::to_string(seed) + " case " + std::to_string(s) + " mode " + std::to_string(mode) + " reach " + std::to_string(reach) + (panel.contains(report.limit_facet) ? " of a panel" : " of the rest");
        const Problems    below = get_problems(extrude(source, panel, with_distance(options, sign * 0.98 * reach)));
        const Problems    above = get_problems(extrude(source, panel, with_distance(options, sign * 1.02 * reach)));
        const Case_run    clamp = extrude(source, panel, clamped(with_distance(options, sign * 1.5 * reach)));
        Problems          stopped = is_pair ? Problems{} : get_problems(clamp);
        if (std::abs(std::abs(clamp.report.distance_used) - (0.999 * reach)) > (1e-5 * reach)) {
            stopped.push_back("the distance used is " + std::to_string(clamp.report.distance_used));
        }
        if (!below.empty()) {
            if (is_pair) {
                ++counts.late;
            } else if (counts.bad_below++ < 3) {
                ADD_FAILURE() << "below the reach: " << what << join(below);
            }
        }
        if (above.empty() && (counts.sound_above++ < 3)) {
            ADD_FAILURE() << "sound above the reach: " << what;
        }
        if (!stopped.empty() && (counts.bad_clamp++ < 3)) {
            ADD_FAILURE() << "clamped: " << what << join(stopped);
        }
    }
    return counts;
}

} // anonymous namespace

// R1. The far side met at a vertex of it and at an edge inside it: the panel's corners are over the diagonal of a bottom
// of two triangles. At sizes of 0.01 and 100 and turned away from the origin as well.
TEST(ExtrudeCases, R1_far_side_at_its_edges)
{
    const Shape source = triangulated(make_panel_box(Panels::top));
    for (const Extrude_faces_options& options : {region(0.0), individual(0.0)}) {
        expect_room(source, facets_of(source, "panel"), options, -2.0, Room_of::reach);
        expect_room(placed(source, 1.0, 0.7, Vec3{1.0, 2.0, 3.0}), facets_of(source, "panel"), options, -2.0, Room_of::reach);
    }
    for (const double scale : {0.01, 100.0}) {
        const Shape                at     = placed(source, scale, 2.1, Vec3{30.0 * scale, -20.0 * scale, 10.0 * scale});
        const Extrude_faces_result report = get_report(at, facets_of(at, "panel"), region(-0.1 * scale));
        EXPECT_NEAR(report.distance_limit / scale, 2.0, 1e-4);
        EXPECT_EQ(report.limit_cause, Limit_cause::reach);
        EXPECT_TRUE(facets_of(at, "bottom").contains(report.limit_facet));
    }
}

// R2. A region over a fold along one direction: the top moves in and the side out. The far edge of the top crosses the
// solid to the edge of the bottom under the side, where its wall gets onto the wall of the side, in one plane; with a
// flatter direction it leaves where the side was, and the vertices at the fold leave at once: nothing is reached.
TEST(ExtrudeCases, R2_vector_in_and_out)
{
    const Facet_set fold = both(facets_of(box, "top"), facets_of(box, "s1"));
    for (const Extrude_faces_options& options : {along(Vec3{1.0, 0.0, -1.0}, 0.1), along(Vec3{-1.0, 0.0, 1.0}, -0.1)}) {
        const Extrude_faces_result report = get_report(box, fold, options);
        EXPECT_NEAR(report.distance_limit, 2.0 * std::sqrt(2.0), 1e-5);
        EXPECT_EQ(report.limit_cause, Limit_cause::reach);
        EXPECT_TRUE(facets_of(box, "s1").contains(report.limit_facet)); // the face whose wall is met
    }
    // A steeper direction: the vertices of the far edge leave through the bottom.
    const Extrude_faces_result steep = get_report(box, fold, along(Vec3{0.6, 0.0, -0.8}, 0.1));
    EXPECT_NEAR(steep.distance_limit, 2.5, 1e-5);
    EXPECT_TRUE(facets_of(box, "bottom").contains(steep.limit_facet));
    EXPECT_EQ(get_limit(box, fold, along(Vec3{1.0, 0.0, -0.2}, 0.1)), no_limit);
    EXPECT_EQ(get_limit(box, fold, along(Vec3{1.0, 0.0, 1.0}, 0.1)), no_limit); // both out
    // The top out and the side in: the lower edge of the side crosses to the upper edge of the side across.
    EXPECT_NEAR(get_limit(box, fold, along(Vec3{1.0, 0.0, -1.0}, -0.1)), 2.0 * std::sqrt(2.0), 1e-5);
    // One face along a direction that leans: out nothing, in the side it leans to (E3), whatever the sign says.
    const Shape source = make_panel_box(Panels::top);
    EXPECT_EQ(get_limit(source, facets_of(source, "panel"), along(Vec3{0.6, 0.0, 0.8}, 0.1)), no_limit);
    EXPECT_NEAR(get_limit(source, facets_of(source, "panel"), along(Vec3{-0.6, 0.0, 0.8}, -0.1)), 5.0 / 6.0, 1e-5);
}

// R3. Faces taken are where they are at the distance, and so are their walls. Two panels of the top and the bottom
// beside each other pass and reach the other side at 2; with a corner of each over the other they meet at 1. A panel of
// the top and a smaller one of a side: the corners of the side's floor reach the wall of the top's pit at 0.5, where no
// facet of the source is.
TEST(ExtrudeCases, R3_taken_faces_and_their_walls)
{
    const Shape above  = with_panel(box, "top", Vec2{0.125, 0.25}, Vec2{0.375, 0.75}, "panel"); // x 0.25 to 0.75, y 0.5 to 1.5
    const Shape beside = with_panel(above, "bottom", Vec2{0.625, 0.25}, Vec2{0.875, 0.75}, "under"); // x 1.25 to 1.75, y as above
    const Shape over   = with_panel(above, "bottom", Vec2{0.25, 0.125}, Vec2{0.75, 0.375}, "under"); // x 0.5 to 1.5, y 1.25 to 1.75
    const Shape corner = with_panel(make_panel_box(Panels::top), "s1", Vec2{0.375, 0.5}, Vec2{0.625, 0.875}, "window");
    for (const Extrude_faces_options& options : {region(0.0), individual(0.0)}) {
        expect_room(beside, both(facets_of(beside, "panel"), facets_of(beside, "under")), options, -2.0, Room_of::reach);
        expect_room(over, both(facets_of(over, "panel"), facets_of(over, "under")), options, -1.0, Room_of::reach);
        expect_room(corner, both(facets_of(corner, "panel"), facets_of(corner, "window")), options, -0.5, Room_of::reach);
        EXPECT_TRUE(facets_of(corner, "panel").contains(get_report(corner, both(facets_of(corner, "panel"), facets_of(corner, "window")), with_distance(options, -0.1)).limit_facet));
    }
    // The window alone crosses the box.
    expect_room(corner, facets_of(corner, "window"), region(0.0), -2.0, Room_of::reach);
}

// R4. Solids that turn in. A panel under a step reaches it with two of its corners; one in the outside of a tube reaches
// the wall of the hole when it is narrower than that wall. A wider one has its corners beside the hole: the upright edges
// of the hole go through the walls of its pit, and the pit gets to them at 1.5, also with one wall in the plane of a
// side of the hole, and along a direction that leans.
TEST(ExtrudeCases, R4_steps_and_holes)
{
    const Shape step  = with_panel(make_prism(l_outline(), 2.0, Caps::ngon), "s0", Vec2{0.125, 0.25}, Vec2{0.875, 0.75}, "panel");
    const Shape tube  = make_ring_prism(rectangle(4.0, 4.0), Outline{{1.5, 1.0}, {2.5, 1.0}, {2.5, 3.0}, {1.5, 3.0}}, 2.0);
    const Shape slim  = with_panel(tube, "s1", Vec2{0.375, 0.25}, Vec2{0.625, 0.75}, "panel"); // y 1.5 to 2.5, the hole 1 to 3
    const Shape wide  = with_panel(tube, "s1", Vec2{0.125, 0.25}, Vec2{0.875, 0.75}, "panel"); // y 0.5 to 3.5
    const Shape flush = with_panel(tube, "s1", Vec2{0.25,  0.25}, Vec2{0.875, 0.75}, "panel"); // y 1 to 3.5
    const Shape same  = with_panel(tube, "s1", Vec2{0.25,  0.25}, Vec2{0.75,  0.75}, "panel"); // y 1 to 3
    for (const Extrude_faces_options& options : {region(0.0), individual(0.0)}) {
        expect_room(step, facets_of(step, "panel"), options, -1.0, Room_of::reach);
        for (const Shape* const source : {&slim, &wide, &flush}) {
            expect_room(*source, facets_of(*source, "panel"), options, -1.5, Room_of::reach);
        }
        // As wide as the hole: beyond the reach the walls lie in the sides of the hole, which the checks do not see.
        EXPECT_NEAR(get_limit(same, facets_of(same, "panel"), with_distance(options, -0.1)), 1.5, 1e-5);
    }
    EXPECT_TRUE(facets_of(slim, "h").contains(get_report(slim, facets_of(slim, "panel"), region(-0.1)).limit_facet));
    EXPECT_TRUE(facets_of(wide, "panel").contains(get_report(wide, facets_of(wide, "panel"), region(-0.1)).limit_facet)); // its wall
    expect_room(wide, facets_of(wide, "panel"), along(Vec3{-1.0, 0.3, 0.0}, 0.0), 1.5 * std::sqrt(1.09), Room_of::reach);
}

// R7. What stays meets a floor between its corners. A pit 0.4 wide from below, 1 deep, and then a panel 1 wide over it:
// the corners of the pit's floor come through the panel's at 1, also along a direction that leans. The floor of a pit
// sunk again slides down walls in the planes of the old ones to the bottom. The whole top of a frustum that is wider
// above than below leaves the solid at once (4 turned walls) and is over the corners of the bottom at its height.
TEST(ExtrudeCases, R7_the_rest_against_floors)
{
    const Shape    both_sides = with_panel(make_panel_box(Panels::top), "bottom", Vec2{0.4, 0.4}, Vec2{0.6, 0.6}, "under");
    const Case_run older      = extrude(both_sides, facets_of(both_sides, "under"), region(-1.0));
    ASSERT_TRUE(get_problems(older).empty());
    const Shape&   pitted     = older.result;
    for (const Extrude_faces_options& options : {region(0.0), individual(0.0)}) {
        expect_room(pitted, facets_of(pitted, "panel"), options, -1.0, Room_of::reach);
        expect_room(pitted, facets_of(pitted, "under"), options, -1.0, Room_of::reach); // the old floor, to the top
    }
    expect_room(pitted, facets_of(pitted, "panel"), along(Vec3{0.2, 0.0, -1.0}, 0.0), std::sqrt(1.04), Room_of::reach);

    const Shape    top_panel = make_panel_box(Panels::top);
    const Case_run first     = extrude(top_panel, facets_of(top_panel, "panel"), region(-0.5));
    expect_room(first.result, facets_of(first.result, "panel"), region(0.0), -1.5, Room_of::reach);

    const Shape                overhang = tapered(make_prism(rectangle(2.0, 2.0), 1.0, Caps::ngon), 4, 1.5);
    const Extrude_faces_result report   = get_report(overhang, facets_of(overhang, "top"), region(-0.1));
    EXPECT_NEAR(report.distance_limit, 1.0, 1e-5);
    EXPECT_EQ(report.limit_cause, Limit_cause::reach);
    EXPECT_EQ(report.turned_wall_count, 4u);
}

// R5. What has no inside has no reach: a sheet, and a box whose facets face inwards. An open box has the reach its
// normals tell, and of two parts the one that is reached counts: the other box is not, a hollow is.
TEST(ExtrudeCases, R5_sheets_inward_facets_and_parts)
{
    Shape sheet;
    for (int y = 0; y < 3; ++y) {
        for (int x = 0; x < 3; ++x) {
            sheet.points.push_back(Vec3{static_cast<double>(x), static_cast<double>(y), 0.0});
        }
    }
    for (const int i : {0, 1, 3, 4}) {
        sheet.add({i, i + 1, i + 4, i + 3}, "q" + std::to_string(i));
    }
    const Shape inward = reversed(box);
    for (const Extrude_faces_options& options : {region(-0.5), individual(-0.5), region(0.5), along(Vec3{0.3, 0.0, -1.0}, 0.5)}) {
        EXPECT_EQ(get_limit(sheet, all_facets(sheet), options), no_limit);
        EXPECT_EQ(get_limit(sheet, facets_of(sheet, "q0"), options), no_limit);
        EXPECT_EQ(get_limit(inward, facets_of(inward, "top"), options), no_limit);
    }
    Shape open = box;
    open.facets.erase(open.facets.begin() + 4);
    open.tags.erase(open.tags.begin() + 4);
    EXPECT_NEAR(get_limit(open, facets_of(open, "s1"), region(-0.5)), 2.0, 1e-5);

    const Shape two = joined(box, box, Vec3{3.0, 0.0, 0.0});
    EXPECT_NEAR(get_limit(two, facets_of(two, "s1"), region(-0.5)), 2.0, 1e-5);
    EXPECT_NEAR(get_limit(two, facets_of(two, "s3"), region(-0.5)), 2.0, 1e-5);
    // The top in and the side out towards the other box: the rays leave where the side was, come into the other box from
    // its front and go out at its back, which is no reach.
    EXPECT_EQ(get_limit(two, both(facets_of(two, "top"), facets_of(two, "s1")), along(Vec3{1.0, 0.0, -0.2}, 0.1)), no_limit);
    Shape room = reversed(box);
    for (Vec3& p : room.points) {
        p = 0.5 * p;
    }
    const Shape hollow = joined(with_panel(box, "top", Vec2{0.375, 0.375}, Vec2{0.625, 0.625}, "panel"), room, Vec3{0.5, 0.5, 0.5});
    expect_room(hollow, facets_of(hollow, "panel"), region(0.0), -0.5, Room_of::reach);
}

// R6. The clamp at a reach: the distance asked up to 0.999 of it, then 0.999 of it, with nothing welded. A reach at the
// room of the moved facets is that room (all faces of a box meet at 1, where they are used up).
TEST(ExtrudeCases, R6_clamp_at_the_reach)
{
    const Shape     source = make_panel_box(Panels::top);
    const Facet_set panel  = facets_of(source, "panel");
    for (const Extrude_faces_options& options : {region(0.0), individual(0.0), along(Vec3{0.0, 0.0, 1.0}, 0.0)}) {
        for (const double distance : {-0.5, -1.99, -1.9985, -2.0, -3.0}) {
            const Case_run run  = extrude(source, panel, clamped(with_distance(options, distance)));
            const Case_run free = extrude(source, panel, with_distance(options, distance));
            const double   used = std::max(distance, -1.998);
            EXPECT_NONE(get_problems(run));
            EXPECT_NEAR(run.report.distance_used, used, 1e-6);
            EXPECT_EQ(run.report.distance_used == static_cast<float>(distance), distance > -1.998);
            EXPECT_NEAR(run.report.distance_limit, 2.0, 1e-6);
            EXPECT_EQ(run.report.limit_cause, Limit_cause::reach);
            EXPECT_EQ(run.report.wall_facets.size(), 4u);
            EXPECT_EQ(run.result.facets.size(), free.result.facets.size());
            EXPECT_NEAR(volume(run.result), 8.0 + used, 1e-4);
            EXPECT_EQ(free.report.distance_used, static_cast<float>(distance));
        }
    }
    const Extrude_faces_result all = get_report(box, all_facets(box), clamped(region(-3.0)));
    EXPECT_NE(all.limit_cause, Limit_cause::reach);
    EXPECT_NEAR(all.distance_limit, 1.0, 1e-6);
    EXPECT_NEAR(all.distance_used, -0.999, 1e-6); // the weld would leave nothing
}

// G2. The gate of the reach: a random panel sunk into a random solid, which may be a star or have an older pit, is sound
// just below the reach and through something just above it; two panels may meet edge against edge first, which is counted.
TEST(ExtrudeCases, G2_random_reaches)
{
    const Reach_gate_counts counts = run_reach_gate(1, 300);
    EXPECT_GT(counts.with_reach - counts.grazing, 150);
    EXPECT_EQ(counts.bad_below, 0);
    EXPECT_EQ(counts.sound_above, 0);
    EXPECT_EQ(counts.bad_clamp, 0);
}

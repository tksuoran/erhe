// The cases of Extrude Faces with `cut`, where faces that move into the solid take their swept volume out of it
// (doc/erhe/geometry.md "Extrude cut").
#include "solid_case_tools.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/operation/extrude_faces.hpp"
#include "erhe_geometry/operation/subdivision/catmull_clark_subdivision.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <limits>
#include <map>
#include <memory>
#include <numbers>
#include <numeric>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using erhe::geometry::Geometry;
using erhe::geometry::operation::Extrude_cut_state;
using erhe::geometry::operation::Extrude_faces_options;
using erhe::geometry::operation::Extrude_faces_result;
using erhe::geometry::operation::Extrude_inward;
using erhe::geometry::operation::Extrude_mode;
using erhe::geometry::operation::Extrude_overlap;
using namespace solid_case;

namespace {

// ---------------------------------------------------------------- shapes

// A prism along z whose every side is a panel (tag p<i>) in a frame of four quads (tag s<i>), `margin` wide.
[[nodiscard]] auto make_paneled_prism(const Outline& outline, const double height, const double margin) -> Shape
{
    Shape     shape;
    const int n = static_cast<int>(outline.size());
    for (int level = 0; level < 2; ++level) {
        for (const Vec2& p : outline) {
            shape.points.push_back(Vec3{p.x, p.y, (level == 0) ? 0.0 : height});
        }
    }
    for (int i = 0; i < n; ++i) {
        const int    j      = (i + 1) % n;
        const Vec2   along  = outline[j] - outline[i];
        const double length = GEO::length(along);
        const int    first  = static_cast<int>(shape.points.size());
        for (const Vec2& uv : {Vec2{margin, margin}, Vec2{length - margin, margin}, Vec2{length - margin, height - margin}, Vec2{margin, height - margin}}) {
            const Vec2 p = outline[i] + ((uv.x / length) * along);
            shape.points.push_back(Vec3{p.x, p.y, uv.y});
        }
        const std::string frame = "s" + std::to_string(i);
        shape.add({i, j, first + 1, first}, frame);
        shape.add({j, n + j, first + 2, first + 1}, frame);
        shape.add({n + j, n + i, first + 3, first + 2}, frame);
        shape.add({n + i, i, first, first + 3}, frame);
        shape.add({first, first + 1, first + 2, first + 3}, "p" + std::to_string(i));
    }
    std::vector<int> top;
    std::vector<int> bottom;
    for (int i = 0; i < n; ++i) {
        top.push_back(n + i);
        bottom.push_back(n - 1 - i);
    }
    shape.add(top, "top");
    shape.add(bottom, "bottom");
    return shape;
}

// A box of 2 whose top is n x n quads (tag top); the other faces are one quad each.
[[nodiscard]] auto make_box_with_grid_top(const int n) -> Shape
{
    Shape shape = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    shape.facets.erase(shape.facets.begin() + 4);
    shape.tags.erase(shape.tags.begin() + 4);
    std::map<std::pair<int, int>, int> index{{{0, 0}, 4}, {{n, 0}, 5}, {{n, n}, 6}, {{0, n}, 7}};
    const auto vertex = [&shape, &index, n](const int x, const int y) -> int {
        const std::map<std::pair<int, int>, int>::const_iterator i = index.find({x, y});
        if (i != index.end()) {
            return i->second;
        }
        shape.points.push_back(Vec3{(2.0 * x) / n, (2.0 * y) / n, 2.0});
        index.emplace(std::pair<int, int>{x, y}, static_cast<int>(shape.points.size()) - 1);
        return static_cast<int>(shape.points.size()) - 1;
    };
    // the sides get the vertices of the grid along their top edge
    for (int side = 0; side < 4; ++side) {
        std::vector<int> facet{shape.facets[side][0], shape.facets[side][1]};
        for (int i = 0; i <= n; ++i) {
            const int k = (side < 2) ? i : (n - i);
            facet.push_back(((side % 2) == 0) ? vertex(n - k, (side == 0) ? 0 : n) : vertex((side == 1) ? n : 0, n - k));
        }
        shape.facets[side] = facet;
    }
    for (int y = 0; y < n; ++y) {
        for (int x = 0; x < n; ++x) {
            shape.add({vertex(x, y), vertex(x + 1, y), vertex(x + 1, y + 1), vertex(x, y + 1)}, "top");
        }
    }
    return shape;
}

// s0 is y = 0, s1 x = 2, s2 y = 2, s3 x = 0; each panel is the middle square of 1.
[[nodiscard]] auto make_paneled_box() -> Shape
{
    return make_paneled_prism(rectangle(2.0, 2.0), 2.0, 0.5);
}

// Two arms of 1 x 2 on a base of 3 x 1, 2 high; side 7 is x = 0, the outer side of the first arm and the base.
[[nodiscard]] auto make_paneled_u() -> Shape
{
    return make_paneled_prism(Outline{{0.0, 0.0}, {3.0, 0.0}, {3.0, 3.0}, {2.0, 3.0}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 3.0}, {0.0, 3.0}}, 2.0, 0.25);
}

enum class Placement : unsigned int { aligned, turned };

// A turn about no axis of the shape and a move off the origin: no plane of the result is exact in float.
Vec3   g_turn_axis {1.0, 2.0, 3.0}; // a probe sets other turns
double g_turn_angle{0.7};
Vec3   g_turn_move {10.3, -4.1, 7.7};

[[nodiscard]] auto turn(const Vec3& p) -> Vec3
{
    const Vec3   axis  = unit(g_turn_axis);
    const double angle = g_turn_angle;
    return (std::cos(angle) * p) + (std::sin(angle) * GEO::cross(axis, p)) + ((1.0 - std::cos(angle)) * GEO::dot(axis, p) * axis);
}

[[nodiscard]] auto placed(Shape shape, const Placement placement) -> Shape
{
    if (placement == Placement::turned) {
        for (Vec3& p : shape.points) {
            p = turn(p) + g_turn_move;
        }
    }
    return shape;
}

[[nodiscard]] auto placed(const Vec3& direction, const Placement placement) -> Vec3
{
    return (placement == Placement::turned) ? turn(direction) : direction;
}

[[nodiscard]] auto facets_where(const Shape& shape, const std::function<bool(const Vec3&)>& is_taken, const std::string& tag) -> Facet_set
{
    Facet_set facets;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        Vec3 centre{0.0, 0.0, 0.0};
        for (const int vertex : shape.facets[f]) {
            centre += shape.points[vertex] / static_cast<double>(shape.facets[f].size());
        }
        if (shape.tags[f].contains(tag) && is_taken(centre)) {
            facets.insert(static_cast<GEO::index_t>(f));
        }
    }
    return facets;
}

// ---------------------------------------------------------------- running

// Points at one place become one, and those that no facet uses go.
[[nodiscard]] auto welded(const Shape& shape) -> Shape
{
    Shape                                           result;
    std::map<std::tuple<double, double, double>, int> index;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        std::vector<int> facet;
        for (const int vertex : shape.facets[f]) {
            const Vec3& p = shape.points[vertex];
            const std::pair<std::map<std::tuple<double, double, double>, int>::iterator, bool> at = index.emplace(std::tuple<double, double, double>{p.x, p.y, p.z}, static_cast<int>(result.points.size()));
            if (at.second) {
                result.points.push_back(p);
            }
            facet.push_back(at.first->second);
        }
        result.facets.push_back(std::move(facet));
        result.tags.push_back(shape.tags[f]);
    }
    return result;
}

class Cut_options
{
public:
    Extrude_mode mode     {Extrude_mode::region};
    double       distance {0.0};
    Vec3         direction{0.0, 0.0, 1.0};
    Extrude_overlap                  overlap{Extrude_overlap::clamp};  // as the node
    std::optional<Extrude_cut_state> state  {Extrude_cut_state::cut};  // what is to become of the cut; none: either
};

class Cut_run
{
public:
    Shape                     result;
    std::unique_ptr<Geometry> geometry;
    Extrude_faces_result      report;
};

// In the sweep a case that expects the cut and is given the walls ends here and is counted.
class Walls_given
{
};
bool         g_is_sweep{false};
unsigned int g_sweep_seed{0};

// extrude_faces() with `cut`.
[[nodiscard]] auto cut_extrude(const Geometry& source, const Facet_set& facets, const Cut_options& options) -> Cut_run
{
    Cut_run run;
    run.geometry = std::make_unique<Geometry>("cut");
    erhe::geometry::operation::extrude_faces(
        source, *run.geometry, facets,
        Extrude_faces_options{
            .mode      = options.mode,
            .distance  = static_cast<float>(options.distance),
            .direction = GEO::vec3f{static_cast<float>(options.direction.x), static_cast<float>(options.direction.y), static_cast<float>(options.direction.z)},
            .overlap   = options.overlap,
            .inward    = Extrude_inward::cut
        },
        &run.report
    );
    if (g_is_sweep && (options.state == Extrude_cut_state::cut) && (run.report.cut_state == Extrude_cut_state::unsound)) {
        throw Walls_given{};
    }
    if (options.state.has_value()) {
        EXPECT_EQ(run.report.cut_state, options.state.value());
    }
    run.result = to_shape(*run.geometry);
    return run;
}

[[nodiscard]] auto cut_extrude(const Shape& source, const Facet_set& facets, const Cut_options& options) -> Cut_run
{
    return cut_extrude(*to_geometry(source), facets, options);
}

// ---------------------------------------------------------------- checks

[[nodiscard]] auto facet_area(const Shape& shape, const std::size_t facet) -> double
{
    return 0.5 * GEO::length(newell(shape, shape.facets[facet]));
}

// The area of the facets with the tag; "" is the facets without any.
[[nodiscard]] auto area_of(const Shape& shape, const std::string& tag) -> double
{
    double sum = 0.0;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        if (tag.empty() ? shape.tags[f].empty() : shape.tags[f].contains(tag)) {
            sum += facet_area(shape, f);
        }
    }
    return sum;
}

// Vertices - edges + facets of the vertices in use: 2 for a ball, 0 with one hole through it.
[[nodiscard]] auto euler(const Shape& shape) -> int
{
    std::set<int>                 vertices;
    std::set<std::pair<int, int>> edges;
    for (const std::vector<int>& facet : shape.facets) {
        for (std::size_t i = 0; i < facet.size(); ++i) {
            vertices.insert(facet[i]);
            edges.insert(std::minmax(facet[i], facet[(i + 1) % facet.size()]));
        }
    }
    return static_cast<int>(vertices.size()) - static_cast<int>(edges.size()) + static_cast<int>(shape.facets.size());
}

// No leftovers of surfaces that met: a facet without area, a short edge, two vertices at nearly one place, a corner on
// the edge of another facet (a crack), two facets back to back.
[[nodiscard]] auto check_no_leftovers(const Shape& shape) -> Problems
{
    Problems      problems;
    std::set<int> used;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        const std::vector<int>& facet = shape.facets[f];
        used.insert(facet.begin(), facet.end());
        double longest = 0.0;
        for (std::size_t i = 0; i < facet.size(); ++i) {
            longest = std::max(longest, GEO::length(shape.points[facet[i]] - shape.points[facet[(i + 1) % facet.size()]]));
        }
        if (facet_area(shape, f) < (1e-4 * longest * longest)) {
            problems.push_back(describe(shape, f) + ": a sliver, area " + std::to_string(facet_area(shape, f)) + " with an edge of " + std::to_string(longest));
        }
    }
    const std::vector<int> vertices{used.begin(), used.end()};
    for (std::size_t i = 0; i < vertices.size(); ++i) {
        for (std::size_t j = i + 1; j < vertices.size(); ++j) {
            const double distance = GEO::length(shape.points[vertices[i]] - shape.points[vertices[j]]);
            if (distance < 1e-3) {
                problems.push_back("vertices " + std::to_string(vertices[i]) + " and " + std::to_string(vertices[j]) + " are " + std::to_string(distance) + " apart");
            }
        }
    }
    std::map<std::pair<int, int>, std::size_t> directed;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        for (std::size_t i = 0; i < shape.facets[f].size(); ++i) {
            directed[{shape.facets[f][i], shape.facets[f][(i + 1) % shape.facets[f].size()]}] = f;
        }
    }
    for (const std::pair<const std::pair<int, int>, std::size_t>& entry : directed) {
        const std::map<std::pair<int, int>, std::size_t>::const_iterator twin = directed.find({entry.first.second, entry.first.first});
        if ((twin != directed.end()) && (entry.second < twin->second)) {
            const Vec3 a = unit(newell(shape, shape.facets[entry.second]));
            const Vec3 b = unit(newell(shape, shape.facets[twin->second]));
            if (GEO::dot(a, b) < -flat_cos) {
                problems.push_back(describe(shape, entry.second) + " and " + describe(shape, twin->second) + " lie back to back");
            }
        }
    }
    return problems;
}

class Expected
{
public:
    double                        volume{0.0};
    int                           euler {2};
    std::map<std::string, double> areas; // by tag
};

// The solid: closed, its volume, its holes, the area of every tag named, no leftovers.
void expect_solid(const Shape& result, const Expected& expected)
{
    EXPECT_NONE(check_closed(result));
    EXPECT_NONE(check_no_leftovers(result));
    EXPECT_NEAR(volume(result), expected.volume, 1e-3);
    EXPECT_EQ(euler(result), expected.euler);
    for (const std::pair<const std::string, double>& entry : expected.areas) {
        EXPECT_NEAR(area_of(result, entry.first), entry.second, 1e-3) << "area of tag " << entry.first;
    }
}

// Walls have the tag `side` alone, and no facet has a tag of the cut (`seam`, `cap`).
[[nodiscard]] auto check_tags(const Shape& result) -> Problems
{
    Problems problems;
    for (std::size_t f = 0; f < result.facets.size(); ++f) {
        const std::set<std::string>& tags = result.tags[f];
        if (tags.contains("seam") || tags.contains("cap") || tags.empty() || (tags.contains("side") && (tags.size() != 1))) {
            problems.push_back(describe(result, f) + ": tags");
        }
    }
    return problems;
}

// Every corner has the texture of its place in the plane of its facet (walls go on from their face and are left out).
// A face that moved has the texture of where it was: `moved` is its tag and `move` how far it went.
[[nodiscard]] auto check_textures(const Shape& result, const std::string& moved = {}, const Vec3& move = Vec3{0.0, 0.0, 0.0}) -> Problems
{
    Problems problems;
    for (std::size_t f = 0; f < result.facets.size(); ++f) {
        if (result.tags[f].contains("side")) {
            continue;
        }
        const Vec3 normal = unit(newell(result, result.facets[f]));
        for (std::size_t i = 0; i < result.facets[f].size(); ++i) {
            const Vec3 back  = result.tags[f].contains(moved) ? move : Vec3{0.0, 0.0, 0.0};
            const Vec2 right = planar_texcoord(result.points[result.facets[f][i]] - back, normal);
            if (GEO::length(result.texcoords[f][i] - right) > 1e-3) {
                problems.push_back(describe(result, f) + ": texture of corner " + std::to_string(i));
                break;
            }
        }
    }
    return problems;
}

[[nodiscard]] auto count_corners(const Shape& shape, const std::size_t corners) -> std::size_t
{
    return static_cast<std::size_t>(std::ranges::count_if(shape.facets, [corners](const std::vector<int>& facet) { return facet.size() == corners; }));
}

void expect_bounds(const Shape& shape, const Vec3& low, const Vec3& high)
{
    std::set<int> used;
    for (const std::vector<int>& facet : shape.facets) {
        used.insert(facet.begin(), facet.end());
    }
    Vec3 lo = shape.points[*used.begin()];
    Vec3 hi = lo;
    for (const int vertex : used) {
        for (GEO::index_t c = 0; c < 3; ++c) {
            lo[c] = std::min(lo[c], shape.points[vertex][c]);
            hi[c] = std::max(hi[c], shape.points[vertex][c]);
        }
    }
    EXPECT_LT(GEO::length(lo - low), eps)  << lo.x << ' ' << lo.y << ' ' << lo.z;
    EXPECT_LT(GEO::length(hi - high), eps) << hi.x << ' ' << hi.y << ' ' << hi.z;
}

// The same mesh to the bit: places, facets, tags and textures.
void expect_same(const Shape& result, const Shape& expected)
{
    EXPECT_EQ(result.facets, expected.facets);
    EXPECT_EQ(result.tags, expected.tags);
    ASSERT_EQ(result.points.size(), expected.points.size());
    for (std::size_t i = 0; i < expected.points.size(); ++i) {
        EXPECT_EQ(GEO::length(result.points[i] - expected.points[i]), 0.0);
    }
    ASSERT_EQ(result.texcoords.size(), expected.texcoords.size());
    for (std::size_t f = 0; f < expected.texcoords.size(); ++f) {
        ASSERT_EQ(result.texcoords[f].size(), expected.texcoords[f].size());
        for (std::size_t i = 0; i < expected.texcoords[f].size(); ++i) {
            EXPECT_EQ(GEO::length(result.texcoords[f][i] - expected.texcoords[f][i]), 0.0);
        }
    }
}

// extrude_faces() without `cut`, with the clamp of the node.
[[nodiscard]] auto walls_of(const Shape& source, const Facet_set& facets, const Extrude_mode mode, const double distance) -> Shape
{
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    Geometry                        walls{"walls"};
    erhe::geometry::operation::extrude_faces(*geometry, walls, facets, Extrude_faces_options{.mode = mode, .distance = static_cast<float>(distance), .overlap = Extrude_overlap::clamp});
    return to_shape(walls);
}

// Of the top of make_box_with_grid_top(13): the cells at odd places, which do not touch.
[[nodiscard]] auto every_other_cell(const Shape& plain) -> Facet_set
{
    Facet_set taken;
    for (std::size_t f = 4; f < plain.facets.size(); ++f) {
        const Vec3 corner = plain.points[plain.facets[f][0]] * 6.5; // the cell of the facet
        if (plain.tags[f].contains("top") && ((static_cast<int>(std::lround(corner.x)) % 2) == 1) && ((static_cast<int>(std::lround(corner.y)) % 2) == 1)) {
            taken.insert(static_cast<GEO::index_t>(f));
        }
    }
    return taken;
}

// The facets of the result that are whole facets of the source: every corner is one of the source.
[[nodiscard]] auto whole_facets(const Cut_run& run) -> std::vector<GEO::index_t>
{
    std::vector<GEO::index_t> facets;
    const GEO::Mesh&          mesh = run.geometry->get_mesh();
    for (const GEO::index_t facet : mesh.facets) {
        bool is_whole = !std::ranges::binary_search(run.report.wall_facets, facet);
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            is_whole = is_whole && (run.report.corner_sources[corner] != GEO::NO_INDEX);
        }
        if (is_whole) {
            facets.push_back(facet);
        }
    }
    return facets;
}

// The two as one mesh of two parts; the second moved, its tags with the prefix.
[[nodiscard]] auto joined(const Shape& first, const Shape& second, const Vec3& move, const std::string& prefix) -> Shape
{
    Shape     shape = first;
    const int base  = static_cast<int>(first.points.size());
    for (const Vec3& p : second.points) {
        shape.points.push_back(p + move);
    }
    for (std::size_t f = 0; f < second.facets.size(); ++f) {
        std::vector<int> facet;
        for (const int vertex : second.facets[f]) {
            facet.push_back(vertex + base);
        }
        shape.add(facet, prefix + *second.tags[f].begin());
    }
    return shape;
}

[[nodiscard]] auto inside_out(Shape shape) -> Shape
{
    for (std::vector<int>& facet : shape.facets) {
        std::ranges::reverse(facet);
    }
    return shape;
}

// Radius 1 about the origin: triangles at the poles, quads between.
[[nodiscard]] auto make_uv_sphere(const int slices, const int stacks) -> Shape
{
    const double pi = 3.14159265358979323846;
    Shape        shape;
    shape.points.push_back(Vec3{0.0, 0.0, 1.0});
    for (int j = 1; j < stacks; ++j) {
        for (int i = 0; i < slices; ++i) {
            const double a = (2.0 * pi * i) / slices;
            const double b = (pi * j) / stacks;
            shape.points.push_back(Vec3{std::sin(b) * std::cos(a), std::sin(b) * std::sin(a), std::cos(b)});
        }
    }
    shape.points.push_back(Vec3{0.0, 0.0, -1.0});
    const int  last   = static_cast<int>(shape.points.size()) - 1;
    const auto vertex = [slices](const int i, const int j) -> int { return 1 + ((j - 1) * slices) + (i % slices); };
    for (int i = 0; i < slices; ++i) {
        shape.add({0, vertex(i, 1), vertex(i + 1, 1)}, "q");
    }
    for (int j = 1; (j + 1) < stacks; ++j) {
        for (int i = 0; i < slices; ++i) {
            shape.add({vertex(i, j), vertex(i, j + 1), vertex(i + 1, j + 1), vertex(i + 1, j)}, "q");
        }
    }
    for (int i = 0; i < slices; ++i) {
        shape.add({last, vertex(i + 1, stacks - 1), vertex(i, stacks - 1)}, "q");
    }
    return shape;
}

// About z: quads that are not planar.
[[nodiscard]] auto make_torus(const int major_count, const int minor_count, const double major_radius, const double minor_radius) -> Shape
{
    const double pi = 3.14159265358979323846;
    Shape        shape;
    for (int i = 0; i < major_count; ++i) {
        for (int j = 0; j < minor_count; ++j) {
            const double a = (2.0 * pi * i) / major_count;
            const double b = (2.0 * pi * j) / minor_count;
            const double r = major_radius + (minor_radius * std::cos(b));
            shape.points.push_back(Vec3{r * std::cos(a), r * std::sin(a), minor_radius * std::sin(b)});
        }
    }
    const auto vertex = [major_count, minor_count](const int i, const int j) -> int { return ((i % major_count) * minor_count) + (j % minor_count); };
    for (int i = 0; i < major_count; ++i) {
        for (int j = 0; j < minor_count; ++j) {
            shape.add({vertex(i, j), vertex(i + 1, j), vertex(i + 1, j + 1), vertex(i, j + 1)}, "q");
        }
    }
    return shape;
}

// A box of side 2 after two steps of Catmull-Clark: 96 quads that are not planar.
[[nodiscard]] auto make_subdivided_box() -> Shape
{
    const std::unique_ptr<Geometry> box = to_geometry(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon));
    Geometry                        one{"one"};
    Geometry                        two{"two"};
    erhe::geometry::operation::catmull_clark_subdivision(*box, one, nullptr, nullptr, edge_flags, 0);
    erhe::geometry::operation::catmull_clark_subdivision(one, two, nullptr, nullptr, edge_flags, 0);
    Shape shape = to_shape(two);
    for (std::set<std::string>& tags : shape.tags) {
        tags = {"q"};
    }
    return shape;
}

// A box of side 2 with n x n quads a side, all vertices shared.
[[nodiscard]] auto make_grid_box(const int n) -> Shape
{
    Shape                                    shape;
    std::map<std::tuple<int, int, int>, int> index;
    const double                             cell   = 2.0 / n;
    const auto                               vertex = [&shape, &index, cell](const int x, const int y, const int z) -> int {
        const std::map<std::tuple<int, int, int>, int>::const_iterator i = index.find({x, y, z});
        if (i != index.end()) {
            return i->second;
        }
        shape.points.push_back(Vec3{cell * x, cell * y, cell * z});
        index.emplace(std::tuple<int, int, int>{x, y, z}, static_cast<int>(shape.points.size()) - 1);
        return static_cast<int>(shape.points.size()) - 1;
    };
    for (int a = 0; a < n; ++a) {
        for (int b = 0; b < n; ++b) {
            shape.add({vertex(a, b, n), vertex(a + 1, b, n), vertex(a + 1, b + 1, n), vertex(a, b + 1, n)}, "top");
            shape.add({vertex(a, b, 0), vertex(a, b + 1, 0), vertex(a + 1, b + 1, 0), vertex(a + 1, b, 0)}, "bottom");
            shape.add({vertex(a, 0, b), vertex(a + 1, 0, b), vertex(a + 1, 0, b + 1), vertex(a, 0, b + 1)}, "s0");
            shape.add({vertex(a, n, b), vertex(a, n, b + 1), vertex(a + 1, n, b + 1), vertex(a + 1, n, b)}, "s2");
            shape.add({vertex(n, a, b), vertex(n, a + 1, b), vertex(n, a + 1, b + 1), vertex(n, a, b + 1)}, "s1");
            shape.add({vertex(0, a, b), vertex(0, a, b + 1), vertex(0, a + 1, b + 1), vertex(0, a + 1, b)}, "s3");
        }
    }
    return shape;
}

// A prism whose caps are ears cut off in turn, one from every other corner: the edges of the first ones are at the least
// angle to the sides. Tags: top, bottom, s<i>.
[[nodiscard]] auto make_eared_prism(const Outline& outline, const double height) -> Shape
{
    Shape            shape = make_prism(outline, height, Caps::ngon);
    const int        n     = static_cast<int>(outline.size());
    std::vector<int> ring(outline.size());
    std::iota(ring.begin(), ring.end(), 0);
    shape.facets.resize(outline.size());
    shape.tags  .resize(outline.size());
    const auto get_turn = [&outline](const int a, const int b, const int c) -> double {
        return ((outline[b].x - outline[a].x) * (outline[c].y - outline[a].y)) - ((outline[b].y - outline[a].y) * (outline[c].x - outline[a].x));
    };
    for (std::size_t at = 1; ring.size() >= 3; ++at) {
        const std::size_t i = at % ring.size();
        const int         a = ring[(i + ring.size() - 1) % ring.size()];
        const int         b = ring[i];
        const int         c = ring[(i + 1) % ring.size()];
        const bool is_free = std::ranges::none_of(ring, [&](const int k) {
            return (k != a) && (k != b) && (k != c) && (get_turn(a, b, k) >= 0.0) && (get_turn(b, c, k) >= 0.0) && (get_turn(c, a, k) >= 0.0);
        });
        if ((get_turn(a, b, c) > 0.0) && is_free) {
            shape.add({n + a, n + b, n + c}, "top");
            shape.add({c, b, a}, "bottom");
            ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(i));
        }
    }
    return shape;
}

// The facet and the facets around it, breadth first, `count` in all.
[[nodiscard]] auto patch_of(const Shape& shape, const std::size_t start, const std::size_t count) -> Facet_set
{
    std::map<std::pair<int, int>, std::size_t> facet_of_edge;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        const std::vector<int>& facet = shape.facets[f];
        for (std::size_t i = 0; i < facet.size(); ++i) {
            facet_of_edge[{facet[i], facet[(i + 1) % facet.size()]}] = f;
        }
    }
    Facet_set                taken{static_cast<GEO::index_t>(start)};
    std::vector<std::size_t> rim{start};
    for (std::size_t k = 0; (k < rim.size()) && (taken.size() < count); ++k) {
        const std::vector<int>& facet = shape.facets[rim[k]];
        for (std::size_t i = 0; (i < facet.size()) && (taken.size() < count); ++i) {
            const std::map<std::pair<int, int>, std::size_t>::const_iterator beside = facet_of_edge.find({facet[(i + 1) % facet.size()], facet[i]});
            if ((beside != facet_of_edge.end()) && taken.insert(static_cast<GEO::index_t>(beside->second)).second) {
                rim.push_back(beside->second);
            }
        }
    }
    return taken;
}

// Closed where parts may touch along an edge: every edge has as many facets one way as the other.
[[nodiscard]] auto check_balanced(const Shape& shape) -> Problems
{
    std::map<std::pair<int, int>, int> count;
    for (const std::vector<int>& facet : shape.facets) {
        for (std::size_t i = 0; i < facet.size(); ++i) {
            ++count[{facet[i], facet[(i + 1) % facet.size()]}];
        }
    }
    Problems problems;
    for (const std::pair<const std::pair<int, int>, int>& entry : count) {
        const std::map<std::pair<int, int>, int>::const_iterator back = count.find({entry.first.second, entry.first.first});
        if ((back == count.end()) || (back->second != entry.second)) {
            problems.push_back("edge " + std::to_string(entry.first.first) + " " + std::to_string(entry.first.second) + " is open");
        }
    }
    return problems;
}

// The facets of a tag that begins with the prefix are whole facets of the result.
void expect_whole(const Cut_run& run, const Shape& source, const std::string& prefix)
{
    const Facet_set                 expected = facets_of(source, prefix);
    const std::vector<GEO::index_t> whole    = whole_facets(run);
    std::size_t                     found    = 0;
    for (const GEO::index_t facet : whole) {
        found += expected.contains(run.report.facet_sources[facet]) ? 1 : 0;
    }
    EXPECT_EQ(found, expected.size()) << "whole facets of " << prefix;
}

// A cut that is not given: the walls, to the bit.
void expect_walls(const Cut_run& run, const Shape& source, const Facet_set& facets, const Cut_options& options)
{
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    Geometry                        walls{"walls"};
    erhe::geometry::operation::extrude_faces(
        *geometry, walls, facets,
        Extrude_faces_options{
            .mode      = options.mode,
            .distance  = static_cast<float>(options.distance),
            .direction = GEO::vec3f{static_cast<float>(options.direction.x), static_cast<float>(options.direction.y), static_cast<float>(options.direction.z)},
            .overlap   = options.overlap
        }
    );
    expect_same(run.result, to_shape(walls));
}

class Cut_case
{
public:
    const char* name{nullptr};
    void      (*run)(Placement){nullptr};
};

[[nodiscard]] auto get_cut_cases() -> std::vector<Cut_case>&
{
    static std::vector<Cut_case> cases;
    return cases;
}

class Cut_case_entry
{
public:
    Cut_case_entry(const char* const name, void (*const run)(Placement))
    {
        get_cut_cases().push_back(Cut_case{.name = name, .run = run});
    }
};

} // anonymous namespace

// Each case twice: as it is built, and turned and moved so that no plane is exact in float.
#define CUT_CASE(name) \
    void cut_case_##name(Placement placement); \
    const Cut_case_entry cut_case_entry_##name{#name, &cut_case_##name}; \
    TEST(CutCases, name)          { cut_case_##name(Placement::aligned); } \
    TEST(CutCases, name##_turned) { cut_case_##name(Placement::turned); } \
    void cut_case_##name([[maybe_unused]] const Placement placement)

// ---------------------------------------------------------------- the wish

// A1: a panel sunk past the far side is a hole through. The far side has a panel of the same outline, which goes whole.
CUT_CASE(A1_hole_through)
{
    const Shape   box = placed(make_paneled_box(), placement);
    const Cut_run run = cut_extrude(box, facets_of(box, "p0"), {.distance = -3.0});
    expect_solid(run.result, {.volume = 6.0, .euler = 0, .areas = {{"p0", 0.0}, {"p2", 0.0}, {"side", 8.0}, {"s0", 3.0}, {"s2", 3.0}, {"s1", 3.0}, {"p1", 1.0}, {"top", 4.0}}});
    if (placement == Placement::aligned) {
        expect_bounds(run.result, Vec3{0.0, 0.0, 0.0}, Vec3{2.0, 2.0, 2.0});
    }
}

// A2: a pocket that meets a tunnel opens into it. Two sides of the pocket lie in the planes of two sides of the tunnel.
CUT_CASE(A2_pocket_into_tunnel)
{
    const Shape   box    = placed(make_paneled_box(), placement);
    const Cut_run tunnel = cut_extrude(box, facets_of(box, "p0"), {.distance = -3.0});
    const Cut_run run    = cut_extrude(*tunnel.geometry, facets_of(tunnel.result, "p1"), {.distance = -0.75});
    // The floor of the pocket is inside the tunnel and goes; the tunnel loses 1 of its wall at x = 1.5.
    expect_solid(run.result, {.volume = 5.5, .euler = -2, .areas = {{"p1", 0.0}, {"s1", 3.0}, {"top", 4.0}}});
}

// A3: a pocket that meets an older pit, made with walls, opens into it: a way through from side to side. The part of
// its floor outside the pit stays.
CUT_CASE(A3_pocket_into_pit)
{
    const Shape               box    = placed(make_paneled_box(), placement);
    const std::unique_ptr<Geometry> source = to_geometry(box);
    Geometry                  pit{"pit"};
    erhe::geometry::operation::extrude_faces(*source, pit, facets_of(box, "p0"), Extrude_faces_options{.distance = -1.0f});
    const Cut_run run = cut_extrude(pit, facets_of(box, "p1"), {.distance = -0.75});
    expect_solid(run.result, {.volume = 6.375, .euler = 0, .areas = {{"p1", 0.5}, {"p0", 0.75}, {"s1", 3.0}, {"s0", 3.0}}});
}

// A4: the whole top sunk is a lower box: no wall is left, and the sides are shorter. The new top is level with the upper
// edge of the panels, which so come to lie in the rim.
CUT_CASE(A4_lower_box)
{
    const Shape   box = placed(make_paneled_box(), placement);
    const Cut_run run = cut_extrude(box, facets_of(box, "top"), {.distance = -0.5});
    expect_solid(run.result, {.volume = 6.0, .euler = 2, .areas = {{"top", 4.0}, {"side", 0.0}, {"s0", 2.0}, {"p0", 1.0}, {"bottom", 4.0}}});
    if (placement == Placement::aligned) {
        expect_bounds(run.result, Vec3{0.0, 0.0, 0.0}, Vec3{2.0, 2.0, 1.5});
    }
}

// A5: as A4, with the new top inside the faces of the sides (no edge of the source at its height).
CUT_CASE(A5_lower_box_between_edges)
{
    const Shape   box = placed(make_paneled_box(), placement);
    const Cut_run run = cut_extrude(box, facets_of(box, "top"), {.distance = -0.25});
    expect_solid(run.result, {.volume = 7.0, .euler = 2, .areas = {{"top", 4.0}, {"side", 0.0}, {"s0", 2.5}, {"p0", 1.0}}});
}

// A6: two pits of one extrude that meet join to a way through. Each floor loses the part inside the other pit.
CUT_CASE(A6_two_pits_join)
{
    const Shape   box = placed(make_paneled_box(), placement);
    const Cut_run run = cut_extrude(box, both(facets_of(box, "p0"), facets_of(box, "p1")), {.distance = -1.0});
    expect_solid(run.result, {.volume = 6.25, .euler = 0, .areas = {{"p0", 0.5}, {"p1", 0.5}, {"s0", 3.0}, {"s1", 3.0}}});
}

// A7: as A6 on two sides of a hexagon, which meet edge against edge at a skew angle: the reach does not see this.
CUT_CASE(A7_two_pits_skew)
{
    const Shape   prism = placed(make_paneled_prism(regular(6, 2.0), 2.0, 0.5), placement);
    const Cut_run walls = cut_extrude(prism, facets_of(prism, "p0"), {.distance = -1.2});
    const Cut_run run   = cut_extrude(prism, both(facets_of(prism, "p0"), facets_of(prism, "p1")), {.distance = -1.2});
    const double  whole = volume(prism);
    const double  one   = whole - volume(walls.result);
    EXPECT_NEAR(one, 1.2, 1e-3);
    EXPECT_NONE(check_closed(run.result));
    EXPECT_NONE(check_no_leftovers(run.result));
    EXPECT_EQ(euler(run.result), 0); // one way through, from side to side
    EXPECT_GT(volume(run.result), whole - (2.0 * one) + 1e-2); // the pits share a part
    EXPECT_LT(volume(run.result), whole - one - 1e-2);
}

// ---------------------------------------------------------------- modes

// B1: individual, the top and one side of a box: each takes a slab, and the slabs share a bar. A box of 1.5 x 2 x 1.5.
CUT_CASE(B1_individual_top_and_side)
{
    const Shape   box = placed(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), placement);
    const Cut_run run = cut_extrude(box, both(facets_of(box, "top"), facets_of(box, "s1")), {.mode = Extrude_mode::individual, .distance = -0.5});
    expect_solid(run.result, {.volume = 4.5, .euler = 2, .areas = {{"top", 3.0}, {"s1", 3.0}, {"s0", 2.25}, {"bottom", 3.0}, {"side", 0.0}}});
}

// B2: region, the same faces: the same box (each plane at the distance).
CUT_CASE(B2_region_top_and_side)
{
    const Shape   box = placed(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), placement);
    const Cut_run run = cut_extrude(box, both(facets_of(box, "top"), facets_of(box, "s1")), {.mode = Extrude_mode::region, .distance = -0.5});
    expect_solid(run.result, {.volume = 4.5, .euler = 2, .areas = {{"top", 3.0}, {"s1", 3.0}, {"s0", 2.25}, {"bottom", 3.0}, {"side", 0.0}}});
}

// B3: vector, a panel along a leaning direction through the box: a leaning hole.
CUT_CASE(B3_vector_leaning_hole)
{
    const Shape   box = placed(make_paneled_box(), placement);
    const Cut_run run = cut_extrude(box, facets_of(box, "p1"), {.mode = Extrude_mode::vector, .distance = 3.0, .direction = placed(unit(Vec3{-1.0, 0.0, 0.2}), placement)});
    expect_solid(run.result, {.volume = 6.0, .euler = 0, .areas = {{"p1", 0.0}, {"s1", 3.0}, {"s3", 2.6}, {"p3", 0.4}}});
}

// B4: vector, the top moves out and a side in, joined at their edge: the solid of the walls, as nothing is reached.
CUT_CASE(B4_vector_in_and_out)
{
    const Shape   box = placed(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), placement);
    const Cut_run run = cut_extrude(box, both(facets_of(box, "top"), facets_of(box, "s1")), {.mode = Extrude_mode::vector, .distance = std::sqrt(0.5), .direction = placed(unit(Vec3{-1.0, 0.0, 1.0}), placement)});
    expect_solid(run.result, {.volume = 8.0, .euler = 2, .areas = {{"top", 4.0}, {"s1", 4.0}, {"bottom", 4.0}, {"s3", 4.0}}});
    if (placement == Placement::aligned) {
        expect_bounds(run.result, Vec3{-0.5, 0.0, 0.0}, Vec3{2.0, 2.0, 2.5});
    }
}

// B5: vector straight down, top and bottom: the top moves in and the bottom out. The box, lower by the distance.
CUT_CASE(B5_vector_top_and_bottom)
{
    const Shape   box = placed(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), placement);
    const Cut_run run = cut_extrude(box, both(facets_of(box, "top"), facets_of(box, "bottom")), {.mode = Extrude_mode::vector, .distance = 0.5, .direction = placed(Vec3{0.0, 0.0, -1.0}, placement)});
    expect_solid(run.result, {.volume = 8.0, .euler = 2, .areas = {{"top", 4.0}, {"bottom", 4.0}}});
    if (placement == Placement::aligned) {
        expect_bounds(run.result, Vec3{0.0, 0.0, -0.5}, Vec3{2.0, 2.0, 1.5});
    }
}

// ---------------------------------------------------------------- exact contacts

// C1: the floor lands exactly on the far side: a hole through, with no skin left.
CUT_CASE(C1_floor_on_far_side)
{
    const Shape   box = placed(make_paneled_box(), placement);
    const Cut_run run = cut_extrude(box, facets_of(box, "p0"), {.distance = -2.0});
    expect_solid(run.result, {.volume = 6.0, .euler = 0, .areas = {{"p0", 0.0}, {"p2", 0.0}, {"side", 8.0}}});
}

// C2: the floor of a pocket lands exactly on the wall of a tunnel: the pocket opens into it.
CUT_CASE(C2_floor_on_tunnel_wall)
{
    const Shape   box    = placed(make_paneled_box(), placement);
    const Cut_run tunnel = cut_extrude(box, facets_of(box, "p0"), {.distance = -3.0});
    const Cut_run run    = cut_extrude(*tunnel.geometry, facets_of(tunnel.result, "p1"), {.distance = -0.5});
    expect_solid(run.result, {.volume = 5.5, .euler = -2, .areas = {{"p1", 0.0}, {"s1", 3.0}}});
}

// C3: the floor lands level with the floor of an older pit beside it (the pits share one wall plane): one floor level.
CUT_CASE(C3_floor_level_with_older_floor)
{
    const Shape               box    = placed(make_box_of_grids(), placement);
    const auto                in_x   = [](const double low, const double high) {
        return [low, high](const Vec3& centre) { return (centre.x > low) && (centre.x < high) && (centre.y > 0.5) && (centre.y < 1.5); };
    };
    const Shape               plain  = make_box_of_grids();
    const std::unique_ptr<Geometry> source = to_geometry(box);
    Geometry                  pit{"pit"};
    erhe::geometry::operation::extrude_faces(*source, pit, facets_where(plain, in_x(0.5, 1.0), "top"), Extrude_faces_options{.distance = -0.5f});
    const Cut_run run = cut_extrude(pit, facets_where(plain, in_x(1.0, 1.5), "top"), {.distance = -0.5});
    // One pit of 1 x 1 x 0.5; the wall between the two is gone.
    expect_solid(run.result, {.volume = 7.5, .euler = 2, .areas = {{"top", 4.0}, {"side", 2.0}}});
}

// ---------------------------------------------------------------- shapes of the sweep

// D1: the sweep leaves the solid and enters it again: through one arm of a U, over the gap, into the other arm, and
// along the base under both. A window through the first arm, a pocket in the second; the panels it passes go.
CUT_CASE(D1_leaves_and_enters_again)
{
    const Shape   u   = placed(make_paneled_u(), placement);
    const Cut_run run = cut_extrude(u, facets_of(u, "p7"), {.distance = -2.5});
    expect_solid(run.result, {.volume = 7.25, .euler = 0, .areas = {{"p7", 3.75}, {"s7", 2.25}, {"p5", 0.0}, {"p3", 0.0}, {"p4", 0.0}}});
}

// D2: a concave set: three cells of a top as an L, through the box.
CUT_CASE(D2_concave_set_through)
{
    const Shape     plain = make_box_of_grids();
    const Shape     box   = placed(plain, placement);
    const Facet_set taken = facets_where(plain, [](const Vec3& c) { return (c.x > 0.5) && (c.x < 1.5) && (c.y > 0.5) && (c.y < 1.5) && !((c.x > 1.0) && (c.y > 1.0)); }, "top");
    ASSERT_EQ(taken.size(), 3u);
    const Cut_run run = cut_extrude(box, taken, {.distance = -2.5});
    expect_solid(run.result, {.volume = 8.0 - 1.5, .euler = 0, .areas = {{"top", 3.25}, {"bottom", 3.25}, {"side", 8.0}}});
}

// D3: the inner sides of an L sunk as a region: every wall would lie on an end of an arm or on a cap. Thinner arms.
CUT_CASE(D3_fold_that_turns_in)
{
    const Shape   l   = placed(make_prism(l_outline(), 2.0, Caps::ngon), placement);
    const Cut_run all = cut_extrude(l, both(facets_of(l, "s2"), facets_of(l, "s3")), {.distance = -0.5});
    expect_solid(all.result, {.volume = 3.5, .euler = 2, .areas = {{"side", 0.0}, {"s2", 3.0}, {"s3", 3.0}, {"top", 1.75}}});
}

// D4: all faces of a box sunk: no outline, so no wall and nothing to cut: the smaller box of today.
CUT_CASE(D4_all_faces)
{
    const Shape     box = placed(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), placement);
    Facet_set       all;
    for (GEO::index_t f = 0; f < 6; ++f) {
        all.insert(f);
    }
    const Cut_run run = cut_extrude(box, all, {.distance = -0.5});
    expect_solid(run.result, {.volume = 1.0, .euler = 2, .areas = {{"top", 1.0}, {"s0", 1.0}}});
}

// ---------------------------------------------------------------- the faces of the result (what a node after it sees)

// F1: the faces of A1. Facets that the cut does not touch are the facets of the source; a wall is one quad with the tag
// `side` alone; the texture of every face is that of its place.
CUT_CASE(F1_faces_of_hole_through)
{
    const Shape   box = placed(make_paneled_box(), placement);
    const Cut_run run = cut_extrude(box, facets_of(box, "p0"), {.distance = -3.0});
    EXPECT_EQ(run.result.facets.size(), 24u); // 22 of the source, less two panels, and four walls
    EXPECT_EQ(count_corners(run.result, 4), 24u);
    EXPECT_NONE(check_tags(run.result));
    EXPECT_NONE(check_textures(run.result));
    EXPECT_NONE(check_facets(run.result));
}

// F2: the faces of A4: six faces of the source cut shorter, each one facet where it is convex, with its tag and texture.
CUT_CASE(F2_faces_of_lower_box)
{
    const Shape   box = placed(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), placement);
    const Cut_run run = cut_extrude(box, facets_of(box, "top"), {.distance = -0.5});
    EXPECT_EQ(run.result.facets.size(), 6u);
    EXPECT_EQ(count_corners(run.result, 4), 6u);
    EXPECT_NONE(check_tags(run.result));
    EXPECT_NONE(check_textures(run.result, "top", placed(Vec3{0.0, 0.0, -0.5}, placement)));
    EXPECT_NEAR(area_of(run.result, "top"), 4.0, 1e-3);
}

// F3: a pocket that reaches nothing is the result without `cut`, bit for bit.
CUT_CASE(F3_pocket_is_the_walls)
{
    const Shape   box = placed(make_paneled_box(), placement);
    const Cut_run run = cut_extrude(box, facets_of(box, "p0"), {.distance = -0.5});
    expect_same(run.result, walls_of(box, facets_of(box, "p0"), Extrude_mode::region, -0.5));
}

// F4: what the library does not know of a facet (the material slot of a kit shape) stays with every piece of it, a
// wall has that of its face, and the sharpness of an edge stays where the edge does; the new edges have none.
CUT_CASE(F4_slots_and_sharpness)
{
    const Shape                     box    = placed(make_paneled_box(), placement);
    const std::unique_ptr<Geometry> source = to_geometry(box);
    source->set_edge_sharpness(1, 5, 2.0f); // the upright between s0 and s1
    source->set_edge_sharpness(4, 5, 3.0f); // the top edge of s0, which the new top cuts away
    {
        GEO::Attribute<int> slot{source->get_mesh().facets.attributes(), "kit_slot"};
        for (const GEO::index_t facet : source->get_mesh().facets) {
            slot[facet] = box.tags[facet].contains("top") ? 2 : (box.tags[facet].contains("p0") ? 5 : 1);
        }
    }
    const Cut_run    run  = cut_extrude(*source, facets_of(box, "top"), {.distance = -0.25});
    const GEO::Mesh& mesh = run.geometry->get_mesh();
    ASSERT_TRUE(mesh.facets.attributes().is_defined("kit_slot"));
    const GEO::Attribute<int> slot{mesh.facets.attributes(), "kit_slot"};
    for (std::size_t f = 0; f < run.result.facets.size(); ++f) {
        EXPECT_EQ(slot[static_cast<GEO::index_t>(f)], run.result.tags[f].contains("top") ? 2 : (run.result.tags[f].contains("p0") ? 5 : 1)) << describe(run.result, f);
    }
    std::vector<float> sharp;
    for (const GEO::index_t edge : mesh.edges) {
        const std::optional<float> sharpness = run.geometry->get_attributes().edge_sharpness.try_get(edge);
        if (sharpness.has_value() && (sharpness.value() != 0.0f)) {
            sharp.push_back(sharpness.value());
            EXPECT_NEAR(GEO::length(run.result.points[mesh.edges.vertex(edge, 0)] - run.result.points[mesh.edges.vertex(edge, 1)]), 1.75, 1e-4); // the upright, shorter
        }
    }
    EXPECT_EQ(sharp, std::vector<float>{2.0f});
}

// ---------------------------------------------------------------- where `cut` changes nothing or cannot work

// B6: 36 pits of one extrude that do not meet: as many holes.
CUT_CASE(B6_many_pits)
{
    const Shape     plain = make_box_with_grid_top(13);
    const Shape     box   = placed(plain, placement);
    const Facet_set taken = every_other_cell(plain);
    ASSERT_EQ(taken.size(), 36u);
    const double  cell = 2.0 / 13.0;
    const Cut_run run  = cut_extrude(box, taken, {.distance = -2.5});
    expect_solid(run.result, {.volume = 8.0 - (36.0 * cell * cell * 2.0), .euler = 2 - (2 * 36), .areas = {{"top", 4.0 - (36.0 * cell * cell)}, {"bottom", 4.0 - (36.0 * cell * cell)}, {"side", 36.0 * 4.0 * cell * 2.0}}});
}

// E1: a mesh that is not closed has no inside to cut: the result without `cut` (the node says so).
CUT_CASE(E1_open_mesh)
{
    Shape box = make_paneled_box();
    box.facets.pop_back(); // no bottom
    box.tags.pop_back();
    box = placed(box, placement);
    const Cut_run run = cut_extrude(box, facets_of(box, "p0"), {.distance = -0.5, .state = Extrude_cut_state::open_source});
    expect_same(run.result, walls_of(box, facets_of(box, "p0"), Extrude_mode::region, -0.5));
}

// The whole top sunk past the bottom would take all of the solid: the result without `cut`, and a state of its own.
CUT_CASE(nothing_left)
{
    const Shape box = placed(make_paneled_box(), placement);
    for (const double distance : {-2.0, -3.0}) {
        const Cut_run run = cut_extrude(box, facets_of(box, "top"), {.distance = distance, .state = Extrude_cut_state::nothing_left});
        expect_same(run.result, walls_of(box, facets_of(box, "top"), Extrude_mode::region, distance));
    }
}

// E2: the room of faces that move joined is a limit with `cut` too: every face of a box sunk past its middle stops
// just short of it, as without `cut`.
CUT_CASE(E2_room_is_a_limit)
{
    const Shape box = placed(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), placement);
    Facet_set   all;
    for (GEO::index_t f = 0; f < 6; ++f) {
        all.insert(f);
    }
    const Cut_run run = cut_extrude(box, all, {.distance = -1.5});
    expect_same(run.result, walls_of(box, all, Extrude_mode::region, -1.5));
}

// ---------------------------------------------------------------- the rules

// Rule 3: a facet that the cut does not touch is the facet of the walls, to the bit: places, corners in their order,
// texture, normals and tags. A1 leaves 20 of its 22 facets whole.
CUT_CASE(rule_3_untouched_facets_stay)
{
    const Shape                     box    = placed(make_paneled_box(), placement);
    const std::unique_ptr<Geometry> source = to_geometry(box);
    const Cut_run                   run    = cut_extrude(*source, facets_of(box, "p0"), {.distance = -3.0});
    Geometry                        walls{"walls"};
    erhe::geometry::operation::extrude_faces(*source, walls, facets_of(box, "p0"), Extrude_faces_options{.distance = -3.0f});
    const GEO::Mesh&                       mesh     = run.geometry->get_mesh();
    const GEO::Mesh&                       was      = walls.get_mesh();
    const erhe::geometry::Mesh_attributes& now      = run.geometry->get_attributes();
    const erhe::geometry::Mesh_attributes& before   = walls.get_attributes();
    const std::vector<GEO::index_t>        untouched = whole_facets(run);
    EXPECT_EQ(untouched.size(), 20u);
    for (const GEO::index_t facet : untouched) {
        const GEO::index_t origin = run.report.facet_sources[facet];
        ASSERT_EQ(mesh.facets.nb_vertices(facet), was.facets.nb_vertices(origin));
        EXPECT_EQ(run.geometry->get_facet_tags()[facet], walls.get_facet_tags()[origin]);
        for (GEO::index_t i = 0; i < mesh.facets.nb_vertices(facet); ++i) {
            const GEO::index_t corner = mesh.facets.corner(facet, i);
            const GEO::index_t old    = was.facets.corner(origin, i);
            EXPECT_EQ(run.report.corner_sources[corner], old);
            EXPECT_EQ(GEO::length(erhe::geometry::get_pointf(mesh.vertices, mesh.facet_corners.vertex(corner)) - erhe::geometry::get_pointf(was.vertices, was.facet_corners.vertex(old))), 0.0f);
            EXPECT_EQ(now.corner_texcoord_0.has(corner), before.corner_texcoord_0.has(old));
            EXPECT_EQ(GEO::length(now.corner_texcoord_0.get(corner) - before.corner_texcoord_0.get(old)), 0.0f);
            EXPECT_EQ(now.corner_normal.has(corner), before.corner_normal.has(old));
        }
    }
}

// Rule 5: equal inputs give equal meshes to the bit, while geogram works on all its threads and numbers and
// triangulates anew each run. B6 has a face with 36 holes, D3 and A4 walls on their neighbours.
CUT_CASE(rule_5_equal_runs)
{
    class Input
    {
    public:
        Shape       shape;
        Facet_set   facets;
        Cut_options options;
    };
    const Shape        grid    = make_box_with_grid_top(13);
    const Shape        box     = placed(make_paneled_box(), placement);
    const Shape        l       = placed(make_prism(l_outline(), 2.0, Caps::ngon), placement);
    const Shape        prism   = placed(make_paneled_prism(regular(6, 2.0), 2.0, 0.5), placement);
    const std::vector<Input> inputs{
        Input{placed(grid, placement), every_other_cell(grid), {.distance = -2.5}},
        Input{box, facets_of(box, "top"), {.distance = -0.5}},
        Input{box, facets_of(box, "p1"), {.mode = Extrude_mode::vector, .distance = 3.0, .direction = placed(unit(Vec3{-1.0, 0.0, 0.2}), placement)}},
        Input{l, both(facets_of(l, "s2"), facets_of(l, "s3")), {.distance = -0.5}},
        Input{prism, both(facets_of(prism, "p0"), facets_of(prism, "p1")), {.distance = -1.2}}
    };
    for (const Input& input : inputs) {
        const std::unique_ptr<Geometry> source = to_geometry(input.shape);
        const Cut_run                   first  = cut_extrude(*source, input.facets, input.options);
        for (int i = 1, end = g_is_sweep ? 2 : 40; i < end; ++i) {
            const Cut_run run = cut_extrude(*source, input.facets, input.options);
            expect_same(run.result, first.result);
            EXPECT_EQ(run.report.facet_sources, first.report.facet_sources);
            EXPECT_EQ(run.report.corner_sources, first.report.corner_sources);
            if (testing::Test::HasFailure()) {
                return;
            }
        }
    }
}

// The reach is no limit and is named: the distance at which the panel gets to the far side, and the facet there.
CUT_CASE(reach_is_reported)
{
    const Shape   box  = placed(make_paneled_box(), placement);
    const Cut_run run  = cut_extrude(box, facets_of(box, "p0"), {.distance = -3.0});
    EXPECT_NEAR(run.report.reach, 2.0f, 1e-4f);
    EXPECT_TRUE(facets_of(box, "p2").contains(run.report.reach_facet));
    EXPECT_EQ(run.report.limit_cause, erhe::geometry::operation::Limit_cause::none);
    EXPECT_EQ(run.report.distance_used, -3.0f);
    EXPECT_TRUE(run.report.moved_vertices.empty());
    EXPECT_EQ(run.report.wall_facets.size(), 4u);
    // A floor at its reach goes through by a margin below the weld distance.
    const Cut_run at_reach = cut_extrude(box, facets_of(box, "p0"), {.distance = -2.0});
    EXPECT_LT(at_reach.report.distance_used, -2.0f);
    EXPECT_GT(at_reach.report.distance_used, -2.001f);
    // The room stays a limit, and nothing is welded at it.
    const Shape plain = placed(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), placement);
    const Cut_run over = cut_extrude(plain, facets_of(plain, ""), {.distance = -1.5});
    EXPECT_NEAR(over.report.distance_limit, 1.0f, 1e-4f);
    EXPECT_NEAR(over.report.distance_used, -0.999f, 1e-4f);
    EXPECT_NE(over.report.limit_cause, erhe::geometry::operation::Limit_cause::reach);
}

// More swept volumes that overlap than the intersection has operands: the walls, and the result says so.
CUT_CASE(too_many_volumes)
{
    const Shape   prism = placed(make_prism(regular(40, 2.0), 2.0, Caps::ngon), placement);
    const Cut_run run   = cut_extrude(prism, facets_of(prism, "s"), {.mode = Extrude_mode::individual, .distance = -1.99, .state = Extrude_cut_state::too_many_volumes});
    expect_same(run.result, walls_of(prism, facets_of(prism, "s"), Extrude_mode::individual, -1.99));
}

// Past the room without the clamp the moved facets fold, and a direction can lead a facet through its own solid: what
// comes out is a closed solid without leftovers, or the walls.
CUT_CASE(folded_sweeps_give_a_solid_or_the_walls)
{
    const Shape box = placed(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), placement);
    const Shape l   = placed(make_prism(l_outline(), 2.0, Caps::ngon), placement);
    const Shape hex = placed(make_paneled_prism(regular(6, 2.0), 2.0, 0.5), placement);
    class Input
    {
    public:
        const Shape& shape;
        Facet_set    facets;
        Cut_options  options;
    };
    const std::vector<Input> inputs{
        Input{box, facets_of(box, ""), {.distance = -1.5, .overlap = Extrude_overlap::allow, .state = std::nullopt}},
        Input{l, both(facets_of(l, "s2"), facets_of(l, "s3")), {.distance = -1.5, .overlap = Extrude_overlap::allow, .state = std::nullopt}},
        Input{l, facets_of(l, "s"), {.mode = Extrude_mode::individual, .distance = -0.75, .overlap = Extrude_overlap::allow, .state = std::nullopt}},
        Input{hex, facets_of(hex, "p"), {.distance = -2.5, .overlap = Extrude_overlap::allow, .state = std::nullopt}},
        Input{hex, facets_of(hex, ""), {.mode = Extrude_mode::vector, .distance = 5.0, .direction = placed(unit(Vec3{1.0, 0.3, 0.2}), placement), .state = std::nullopt}}
    };
    for (const Input& input : inputs) {
        const Cut_run run = cut_extrude(input.shape, input.facets, input.options);
        if (run.report.cut_state == Extrude_cut_state::cut) {
            EXPECT_NONE(check_closed(run.result));
            EXPECT_NONE(check_no_leftovers(run.result));
            EXPECT_GT(volume(run.result), 0.0);
        } else {
            const std::unique_ptr<Geometry> source = to_geometry(input.shape);
            Geometry                        walls{"walls"};
            erhe::geometry::operation::extrude_faces(
                *source, walls, input.facets,
                Extrude_faces_options{
                    .mode      = input.options.mode,
                    .distance  = static_cast<float>(input.options.distance),
                    .direction = GEO::vec3f{static_cast<float>(input.options.direction.x), static_cast<float>(input.options.direction.y), static_cast<float>(input.options.direction.z)},
                    .overlap   = input.options.overlap
                }
            );
            expect_same(run.result, to_shape(walls));
        }
    }
}

// ---------------------------------------------------------------- sources the wish does not have

// Two closed parts apart: the cut of one, and the other whole. Toward the other part the volume ends in its own.
CUT_CASE(S1_parts_apart)
{
    const Shape source = placed(joined(make_paneled_box(), make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), Vec3{3.0, 0.0, 0.0}, "b"), placement);
    for (const char* const panel : {"p3", "p1"}) {
        const Cut_run pocket = cut_extrude(source, facets_of(source, panel), {.distance = -0.5});
        EXPECT_NONE(check_closed(pocket.result));
        EXPECT_NEAR(volume(pocket.result), 15.5, 1e-3);
        expect_whole(pocket, source, "b");
    }
    const Cut_run through = cut_extrude(source, facets_of(source, "p0"), {.distance = -3.0});
    EXPECT_NONE(check_closed(through.result));
    EXPECT_NEAR(volume(through.result), 14.0, 1e-3);
    expect_whole(through, source, "b");
}

// Two parts through each other: a pit that stays clear of where they cross is cut, and the other part stays whole.
// A part that is met where it crosses another is refused, and the facet says where.
CUT_CASE(S2_parts_overlap)
{
    const Shape source = placed(joined(make_paneled_box(), make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), Vec3{1.5, 0.3, 0.3}, "b"), placement);
    const Cut_run clear = cut_extrude(source, facets_of(source, "p3"), {.distance = -0.5});
    EXPECT_NONE(check_closed(clear.result));
    EXPECT_NEAR(volume(clear.result), 15.5, 1e-3);
    expect_whole(clear, source, "b");
    EXPECT_EQ(clear.report.cut_facet, GEO::NO_INDEX);
    for (const Cut_options& options : {Cut_options{.distance = -1.8, .state = Extrude_cut_state::crossing_source}, Cut_options{.distance = -0.5, .state = Extrude_cut_state::crossing_source}}) {
        const Facet_set taken = (options.distance < -1.0) ? facets_of(source, "p3") : facets_of(source, "top");
        const Cut_run   run   = cut_extrude(source, taken, options);
        EXPECT_LT(run.report.cut_facet, source.facets.size());
        expect_walls(run, source, taken, options);
    }
}

// A closed mesh with its facets the other way round has no solid behind a face that moves in.
CUT_CASE(S3_inside_out)
{
    const Shape     source = placed(inside_out(make_paneled_box()), placement);
    const Facet_set taken  = facets_of(source, "p0");
    const Cut_options in{.distance = -0.5, .state = Extrude_cut_state::inside_out_source};
    const Cut_run   run    = cut_extrude(source, taken, in);
    EXPECT_TRUE(taken.contains(run.report.cut_facet));
    expect_walls(run, source, taken, in);
    const Cut_run out = cut_extrude(source, taken, {.distance = 0.5, .state = Extrude_cut_state::none});
    EXPECT_EQ(out.report.cut_facet, GEO::NO_INDEX);
}

// A source that goes through itself: the walls of a pit sunk past the far side without the cut.
CUT_CASE(S4_source_crosses_itself)
{
    const Shape                     box       = placed(make_paneled_box(), placement);
    const std::unique_ptr<Geometry> geometry  = to_geometry(box);
    const Vec3                      direction = placed(unit(Vec3{-1.0, 0.0, 0.2}), placement);
    Geometry                        crossing{"crossing"};
    erhe::geometry::operation::extrude_faces(
        *geometry, crossing, facets_of(box, "p1"),
        Extrude_faces_options{.mode = Extrude_mode::vector, .distance = 3.0f, .direction = GEO::vec3f{static_cast<float>(direction.x), static_cast<float>(direction.y), static_cast<float>(direction.z)}}
    );
    const Shape source = to_shape(crossing);
    for (const char* const tag : {"p0", "top"}) {
        const Facet_set   taken = facets_of(box, tag); // extrude_faces() keeps the facets of the source first
        const Cut_options options{.distance = -2.5, .overlap = Extrude_overlap::allow, .state = Extrude_cut_state::crossing_source}; // into the standing one
        const Cut_run     run   = cut_extrude(source, taken, options);
        EXPECT_LT(run.report.cut_facet, source.facets.size());
        expect_walls(run, source, taken, options);
    }
}

// Two boxes with one edge in common, which four facets share: closed, and cut as any solid.
CUT_CASE(S5_edge_of_four_facets)
{
    const Shape box    = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    Shape       source = joined(box, box, Vec3{2.0, 0.0, 2.0}, "b");
    for (std::vector<int>& facet : source.facets) {
        for (int& vertex : facet) {
            vertex = (vertex == 8) ? 5 : ((vertex == 11) ? 6 : vertex); // the edge x = 2, z = 2 of both
        }
    }
    source = placed(source, placement);
    for (const char* const tag : {"top", "s3", "bottom"}) {
        const Cut_run run = cut_extrude(source, facets_of(source, tag), {.distance = -0.5});
        EXPECT_NONE(check_balanced(run.result));
        EXPECT_NONE(check_no_leftovers(run.result));
        EXPECT_NEAR(volume(run.result), 14.0, 1e-3);
    }
}

// A pit whose edge comes to lie on a part of an edge of an older tunnel: the two edges stay apart, each of two facets,
// and the next cut takes that as its source.
CUT_CASE(S5_pit_edge_on_a_tunnel_edge)
{
    // The facet of the tag with its middle at the place, which is given as the box is built.
    const auto cell = [placement](const Shape& shape, const char* const tag, const Vec3& middle) -> Facet_set {
        const Vec3 place = (placement == Placement::turned) ? (turn(middle) + g_turn_move) : middle;
        return facets_where(shape, [&place](const Vec3& c) { return GEO::length(c - place) < 0.1; }, tag);
    };
    const Shape   box    = placed(make_grid_box(4), placement);
    const Cut_run tunnel = cut_extrude(box, cell(box, "s1", Vec3{2.0, 0.75, 0.75}), {.distance = -3.0});
    const Cut_run pit    = cut_extrude(*tunnel.geometry, cell(tunnel.result, "top", Vec3{0.75, 1.25, 2.0}), {.distance = -1.0});
    EXPECT_NONE(check_closed(pit.result)); // the edge of the tunnel stays whole, and the edge of the pit lies on it
    EXPECT_NEAR(volume(pit.result), 8.0 - 0.5 - 0.25, 1e-3);
    const Cut_run next = cut_extrude(*pit.geometry, cell(pit.result, "top", Vec3{0.25, 0.25, 2.0}), {.distance = -0.5});
    EXPECT_NONE(check_balanced(next.result));
    EXPECT_NEAR(volume(next.result), 8.0 - 0.5 - 0.25 - 0.125, 1e-3);
}

// Parts that touch with a face: a pit in one alone is cut. Where both are met the source lies on itself and is refused.
CUT_CASE(S6_parts_that_touch)
{
    const Shape source = placed(joined(make_paneled_box(), make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), Vec3{0.0, 0.0, 2.0}, "b"), placement);
    const Cut_run low = cut_extrude(source, facets_of(source, "p3"), {.distance = -0.5});
    EXPECT_NONE(check_closed(low.result));
    EXPECT_NEAR(volume(low.result), 15.5, 1e-3);
    expect_whole(low, source, "b");
    const Facet_set   taken = both(facets_of(source, "s1"), facets_of(source, "bs1"));
    const Cut_options options{.distance = -2.5, .overlap = Extrude_overlap::allow, .state = Extrude_cut_state::crossing_source}; // into the standing one
    const Cut_run     run   = cut_extrude(source, taken, options);
    EXPECT_LT(run.report.cut_facet, source.facets.size());
    expect_walls(run, source, taken, options);
}

// A cavity is a part inside out within its solid: a pit short of it, a pit into it, and a wall of the cavity moved in.
CUT_CASE(S7_cavity)
{
    const Shape source = placed(joined(make_paneled_box(), inside_out(make_prism(rectangle(1.0, 1.0), 1.0, Caps::ngon)), Vec3{0.5, 0.5, 0.5}, "c"), placement);
    const Cut_run shallow = cut_extrude(source, facets_of(source, "p0"), {.distance = -0.25});
    EXPECT_NONE(check_closed(shallow.result));
    EXPECT_NEAR(volume(shallow.result), 6.75, 1e-3);
    expect_whole(shallow, source, "c");
    const Cut_run into = cut_extrude(source, facets_of(source, "p0"), {.distance = -0.75});
    EXPECT_NONE(check_closed(into.result));
    EXPECT_NEAR(volume(into.result), 6.5, 1e-3);
    EXPECT_EQ(euler(into.result), 2);
    const Cut_run wider = cut_extrude(source, facets_of(source, "cs0"), {.distance = -0.25});
    EXPECT_NONE(check_closed(wider.result));
    EXPECT_NEAR(volume(wider.result), 6.75, 1e-3);
}

// Curved solids, with quads that are planar (sphere) and not (torus, subdivided box): a pit of one facet and of a
// patch is the walls in closed form, and through the solid it is closed and the same each run.
CUT_CASE(S8_curved_solids)
{
    const std::vector<Shape> shapes{make_uv_sphere(12, 8), make_torus(10, 8, 1.0, 0.4), make_subdivided_box(), triangulated(make_paneled_box())};
    for (const Shape& shape : shapes) {
        const Shape                     source   = placed(shape, placement);
        const std::unique_ptr<Geometry> geometry = to_geometry(source);
        const Facet_set                 panel    = facets_of(source, "p0"); // of the triangulated box: a triangle clear of the edges of the box
        const std::size_t               middle   = panel.empty() ? ((source.facets.size() / 2) + 1) : *panel.begin();
        SCOPED_TRACE("shape of " + std::to_string(source.facets.size()) + " facets");
        for (const std::size_t count : {std::size_t{1}, std::size_t{5}}) {
            const Facet_set taken = patch_of(source, middle, count);
            const Cut_run   pit   = cut_extrude(*geometry, taken, {.distance = -0.15});
            EXPECT_NONE(check_balanced(pit.result));
            EXPECT_NONE(check_no_leftovers(pit.result));
            EXPECT_NEAR(volume(pit.result), volume(walls_of(source, taken, Extrude_mode::region, -0.15)), 1e-3);
        }
        const Cut_run through = cut_extrude(*geometry, Facet_set{static_cast<GEO::index_t>(middle)}, {.distance = -3.0});
        const Cut_run again   = cut_extrude(*geometry, Facet_set{static_cast<GEO::index_t>(middle)}, {.distance = -3.0});
        EXPECT_NONE(check_balanced(through.result));
        EXPECT_NONE(check_no_leftovers(through.result));
        EXPECT_LT(volume(through.result), volume(source));
        EXPECT_GT(volume(through.result), 0.5 * volume(source));
        expect_same(again.result, through.result);
    }
}

// A facet that is not planar is cut as the triangles it is drawn with: the top of a box with one corner up. Its pieces
// stay on its two triangles, whether it moves in itself or a pit beside it takes a part of it.
CUT_CASE(S9_facets_that_are_not_planar)
{
    Shape bent = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    bent.points[6] = bent.points[6] + Vec3{0.0, 0.0, 0.8};
    const Shape source = placed(bent, placement);
    for (const char* const tag : {"top", "s1"}) {
        SCOPED_TRACE(tag);
        const Cut_run run = cut_extrude(source, facets_of(source, tag), {.distance = -0.25});
        EXPECT_NONE(check_closed(run.result));
        EXPECT_NONE(check_no_leftovers(run.result));
        EXPECT_GT(volume(run.result), 7.0);
        EXPECT_LT(volume(run.result), volume(source) - 0.5);
    }
    // A bent facet that the cut does not meet is the facet of the source, corner for corner.
    const Cut_run low = cut_extrude(source, facets_of(source, "bottom"), {.distance = -0.5});
    EXPECT_NONE(check_closed(low.result));
    expect_whole(low, source, "top");
}

// A swept volume that goes through itself is refused: a patch of a sphere sunk past where its walls meet.
CUT_CASE(swept_volume_crosses_itself)
{
    const Shape       source = placed(make_uv_sphere(12, 8), placement);
    const Facet_set   taken  = patch_of(source, (source.facets.size() / 2) + 1, 5);
    const Cut_options options{.distance = -3.0, .state = Extrude_cut_state::crossing_sweep};
    const Cut_run     run    = cut_extrude(source, taken, options);
    EXPECT_LT(run.report.cut_facet, source.facets.size());
    expect_walls(run, source, taken, options);
}

// An unsound result names the facet of the source near its first fault, and a cut names none.
CUT_CASE(cut_facet_is_near_the_fault)
{
    // The walls of a hole through without the cut go through the far panel; a pocket beside them meets both.
    const Shape                     box      = placed(make_paneled_box(), placement);
    const std::unique_ptr<Geometry> geometry = to_geometry(box);
    Geometry                        crossing{"crossing"};
    erhe::geometry::operation::extrude_faces(*geometry, crossing, facets_of(box, "p0"), Extrude_faces_options{.distance = -3.0f});
    const Shape       source = to_shape(crossing);
    const Facet_set   taken  = facets_of(box, "p1");
    const Cut_options options{.distance = -0.5, .state = std::nullopt};
    const Cut_run     run    = cut_extrude(source, taken, options);
    EXPECT_NE(run.report.cut_state, Extrude_cut_state::cut);
    EXPECT_NE(run.report.cut_state, Extrude_cut_state::none);
    ASSERT_LT(run.report.cut_facet, source.facets.size());
    expect_walls(run, source, taken, options);
    const Cut_run sound = cut_extrude(box, taken, {.distance = -0.5});
    EXPECT_EQ(sound.report.cut_facet, GEO::NO_INDEX);
}

// ---------------------------------------------------------------- after the review

// A cap of triangles sunk whole: the edges between its floors end at the corners of the solid, at whatever angle to its sides.
void expect_lower_prism(const Shape& plain, const double area, const Placement placement)
{
    Shape source = placed(plain, placement);
    for (std::set<std::string>& tags : source.tags) {
        if (!tags.contains("top") && !tags.contains("bottom")) {
            tags = {"s"}; // a mesh has 64 tags at most
        }
    }
    const Facet_set top = facets_of(source, "top");
    for (const Extrude_mode mode : {Extrude_mode::region, Extrude_mode::individual}) {
        SCOPED_TRACE(std::to_string(top.size()) + " triangles, mode " + std::to_string(static_cast<int>(mode)));
        const Cut_run run = cut_extrude(source, top, {.mode = mode, .distance = -0.5});
        expect_solid(run.result, {.volume = 1.5 * area, .euler = 2, .areas = {{"side", 0.0}, {"top", area}, {"bottom", area}}});
        EXPECT_EQ(run.result.facets.size(), source.facets.size());
    }
}

CUT_CASE(T1_cap_of_triangles_on_a_prism)
{
    const std::vector<int> all_sides{8, 12, 16, 24, 32, 48, 64};
    const std::vector<int> sides = g_is_sweep ? std::vector<int>{all_sides[g_sweep_seed % all_sides.size()]} : all_sides;
    for (const int n : sides) {
        const double area = 0.5 * n * std::sin((2.0 * std::numbers::pi) / n);
        SCOPED_TRACE(std::to_string(n) + " sides");
        expect_lower_prism(make_eared_prism(regular(n, 1.0), 2.0), area, placement);
        expect_lower_prism(make_prism(regular(n, 1.0), 2.0, Caps::fan), area, placement);
        expect_lower_prism(make_prism(regular(n, 1.0), 2.0, Caps::centre), area, placement);
    }
}

CUT_CASE(T2_cap_of_triangles_on_an_l)
{
    expect_lower_prism(make_prism(l_outline_from_reflex(), 2.0, Caps::fan), 3.0, placement);
    expect_lower_prism(make_eared_prism(l_outline_from_reflex(), 2.0), 3.0, placement);
}

// Coordinates of very different size in one mesh, as the sine of a half turn beside 15, and solids of any size: the exact
// numbers of geogram left the range of double and it threw.
CUT_CASE(T3_range_of_the_numbers)
{
    Shape diamond = make_prism(regular(4, 15.0), 8.0, Caps::fan);
    if (placement == Placement::turned) {
        diamond = placed(diamond, placement);
    }
    for (int i = 0; i < 12; ++i) {
        const Cut_run run = cut_extrude(diamond, facets_of(diamond, "top"), {.mode = Extrude_mode::individual, .distance = -1.0});
        EXPECT_NONE(check_closed(run.result));
        EXPECT_NEAR(volume(run.result), 450.0 * 7.0, 0.05);
    }
    for (const double scale : {1e-30, 1e-10, 1e10, 1e30}) {
        SCOPED_TRACE(scale);
        Shape box = make_paneled_box();
        for (Vec3& point : box.points) {
            point = scale * ((placement == Placement::turned) ? turn(point) : point);
        }
        const Cut_run run = cut_extrude(box, facets_of(box, "p0"), {.distance = -3.0 * scale});
        EXPECT_NONE(check_closed(run.result));
        EXPECT_EQ(euler(run.result), 0);
    }
}

// Faces beside each other in one flat face, each extruded alone: what they sweep is one volume, as that of the region.
CUT_CASE(T4_faces_side_by_side)
{
    const Shape     box   = placed(make_grid_box(7), placement);
    const Facet_set top   = facets_of(box, "top"); // 49, more than there are operands
    const Cut_run   each  = cut_extrude(box, top, {.mode = Extrude_mode::individual, .distance = -0.4});
    const Cut_run   whole = cut_extrude(box, top, {.distance = -0.4});
    expect_solid(each .result, {.volume = 6.4, .euler = 2, .areas = {{"side", 0.0}, {"top", 4.0}}});
    expect_solid(whole.result, {.volume = 6.4, .euler = 2, .areas = {{"side", 0.0}, {"top", 4.0}}});
    EXPECT_EQ(each.result.facets, whole.result.facets);
}

// A floor that lands exactly on a far side which is not the first thing reached: a side of an L, through its thin arm first.
CUT_CASE(T5_exactly_to_the_second_far_side)
{
    const Shape   l   = placed(make_prism(l_outline(), 2.0, Caps::ngon), placement);
    const Cut_run run = cut_extrude(l, facets_of(l, "s5"), {.distance = -2.0, .overlap = Extrude_overlap::allow, .state = std::nullopt});
    EXPECT_EQ(run.report.cut_state, Extrude_cut_state::nothing_left);
    const Shape   step  = placed(make_prism(Outline{{0.0, 0.0}, {3.0, 0.0}, {3.0, 1.0}, {2.0, 1.0}, {2.0, 2.0}, {0.0, 2.0}}, 2.0, Caps::ngon), placement);
    const Cut_run lower = cut_extrude(step, facets_of(step, "s4"), {.distance = -1.0}); // level with the step beside it
    expect_solid(lower.result, {.volume = 6.0, .euler = 2, .areas = {{"side", 0.0}, {"s2", 2.0}, {"s4", 4.0}}});
}

// Parts that touch along an edge: a cut of one leaves the facets of the other whole, also along that edge.
CUT_CASE(T6_parts_edge_on_edge)
{
    const Shape   box    = make_prism(rectangle(1.0, 1.0), 1.0, Caps::ngon);
    const Shape   source = placed(joined(box, box, Vec3{1.0, 1.0, 0.0}, "b"), placement);
    const Cut_run run    = cut_extrude(source, facets_of(source, "top"), {.distance = -0.25});
    EXPECT_NEAR(volume(run.result), 1.75, 1e-3);
    expect_whole(run, source, "b");
}

// A part in the solid of another, both facing out, is one in the place of the other: refused where the cut meets it.
CUT_CASE(T7_part_within_a_part)
{
    const Shape   source  = placed(joined(make_paneled_box(), make_prism(rectangle(1.0, 1.0), 1.0, Caps::ngon), Vec3{0.5, 0.5, 0.5}, "c"), placement);
    const Cut_run shallow = cut_extrude(source, facets_of(source, "p0"), {.distance = -0.25});
    EXPECT_NONE(check_closed(shallow.result));
    expect_whole(shallow, source, "c");
    const Cut_options options{.distance = -0.75, .state = Extrude_cut_state::crossing_source};
    const Cut_run     into = cut_extrude(source, facets_of(source, "p0"), options);
    EXPECT_LT(into.report.cut_facet, source.facets.size());
    expect_walls(into, source, facets_of(source, "p0"), options);
}

// A part that stands on a face of another one: what lies on each other in the source is no fault of a cut beside it.
CUT_CASE(T8_part_that_stands_on_another)
{
    const Shape   block  = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const Shape   source = placed(joined(block, make_prism(rectangle(1.0, 1.0), 1.0, Caps::ngon), Vec3{0.5, 0.5, 2.0}, "on "), placement);
    const Cut_run run    = cut_extrude(source, facets_of(source, "s1"), {.distance = -0.1});
    EXPECT_NONE(check_closed(run.result));
    EXPECT_NEAR(volume(run.result), 8.6, 1e-3);
    expect_whole(run, source, "on ");
}

// A lying bar and a standing one of three sides that go through each other. Every edge of one meets the other at an edge, or
// at the diagonal that a side is divided by: none goes through the inside of a triangle.
CUT_CASE(T9_source_crosses_itself_edge_on_edge)
{
    Shape lying = make_prism(rectangle(5.0, 1.0), 1.0, Caps::ngon);
    for (Vec3& point : lying.points) {
        point += Vec3{-2.0, 0.0, 2.0};
    }
    const Shape       standing = make_prism(Outline{{0.0, 0.0}, {0.5, 0.5}, {0.0, 1.0}}, 5.0, Caps::ngon);
    const Shape       source   = placed(joined(lying, standing, Vec3{0.0, 0.0, 0.0}, "b"), placement);
    const Facet_set   taken    = facets_of(source, "s3"); // an end of the lying bar
    const Cut_options options{.distance = -2.25, .overlap = Extrude_overlap::allow, .state = Extrude_cut_state::crossing_source}; // into the standing one
    const Cut_run     run      = cut_extrude(source, taken, options);
    expect_walls(run, source, taken, options);
}

// Walls that are no higher than what the cut takes for one place: the walls are given, not a solid without its pit.
CUT_CASE(T10_lower_than_the_weld_distance)
{
    const Shape       box = placed(make_paneled_box(), placement);
    const Cut_options options{.distance = (placement == Placement::turned) ? -1e-4 : -1e-5, .state = Extrude_cut_state::unsound};
    if (!g_is_sweep) {
        expect_walls(cut_extrude(box, facets_of(box, "p0"), options), box, facets_of(box, "p0"), options);
    }
    const Cut_run low = cut_extrude(box, facets_of(box, "p0"), {.distance = -2e-3}); // a few of them are enough
    EXPECT_NONE(check_closed(low.result));
    EXPECT_NEAR(area_of(low.result, "side"), 8e-3, 1e-4);
}

// A place that is not finite is refused as such.
CUT_CASE(T12_place_that_is_not_finite)
{
    for (const double value : {std::numeric_limits<double>::quiet_NaN(), std::numeric_limits<double>::infinity()}) {
        Shape box = placed(make_paneled_box(), placement);
        box.points.front().x = value;
        EXPECT_THROW(static_cast<void>(cut_extrude(box, facets_of(box, "p0"), {.distance = -0.5, .state = std::nullopt})), erhe::geometry::Geogram_input_error);
    }
}

// A wall that goes on past the corner of a notch crosses the flat edges that end there: the cut adds no vertex beside it.
CUT_CASE(T13_wall_past_the_corner_of_a_notch)
{
    Shape shape;
    shape.points = {
        {-1.0, -1.0, -1.0}, {1.0, -1.0, -1.0}, {1.0, 1.0, -1.0}, {-1.0, 1.0, -1.0}, {-1.0, -1.0, 1.0}, {1.0, -1.0, 1.0}, {-1.0, 1.0, 1.0},
        {1.0, 0.5, 1.0}, {0.5, 0.5, 1.0}, {0.5, 1.0, 1.0}, {1.0, 0.5, 0.5}, {0.5, 0.5, 0.5}, {0.5, 1.0, 0.5}, {1.0, 1.0, 0.5}
    };
    shape.add({4, 5, 7, 8}, "top");     shape.add({4, 8, 9, 6}, "top");
    shape.add({0, 3, 2, 1}, "bottom");  shape.add({0, 1, 5, 4}, "front");  shape.add({0, 4, 6, 3}, "left");
    shape.add({1, 10, 5}, "right");     shape.add({1, 2, 10}, "right");    shape.add({5, 10, 7}, "right");  shape.add({10, 2, 13}, "right");
    shape.add({3, 6, 12}, "back");      shape.add({3, 12, 2}, "back");     shape.add({6, 9, 12}, "back");   shape.add({12, 13, 2}, "back");
    shape.add({8, 7, 10, 11}, "notch"); shape.add({9, 8, 11, 12}, "notch"); shape.add({11, 10, 13, 12}, "floor");
    const Shape   source = placed(shape, placement);
    const Cut_run run    = cut_extrude(source, facets_of(source, "top"), {.distance = -1.0});
    expect_solid(run.result, {.volume = 4.125, .euler = 2, .areas = {{"top", 3.75}, {"floor", 0.25}, {"side", 0.5}, {"notch", 0.0}}});
}

// Equal inputs give equal meshes to the bit, the sign of a zero too.
CUT_CASE(T11_sign_of_zero)
{
    Shape box = make_grid_box(4);
    for (Vec3& point : box.points) {
        point -= Vec3{1.0, 1.0, 1.0};
    }
    const Shape     source = placed(box, placement);
    const Facet_set taken  = facets_where(source, [placement](const Vec3& c) { return GEO::length(c - ((placement == Placement::turned) ? (turn(Vec3{0.25, 0.25, 1.0}) + g_turn_move) : Vec3{0.25, 0.25, 1.0})) < 0.6; }, "top");
    for (int i = 0; i < (g_is_sweep ? 1 : 10); ++i) {
        const Cut_run run = cut_extrude(source, taken, {.mode = Extrude_mode::vector, .distance = 3.0, .direction = placed(unit(Vec3{-0.5, -0.25, -2.0}), placement)});
        for (const Vec3& point : run.result.points) {
            EXPECT_FALSE(((point.x == 0.0) && std::signbit(point.x)) || ((point.y == 0.0) && std::signbit(point.y)) || ((point.z == 0.0) && std::signbit(point.z)));
        }
    }
}

// Faces sunk in a mesh of 9600 facets, through an older pit: many triangles of the caps are shared, and the facets
// they are of are found by place.
TEST(CutCases, faces_in_a_large_mesh)
{
    const Shape box  = make_grid_box(40);
    const auto  take = [&box](const char* const tag, const std::function<bool(const Vec3&)>& is_taken) -> Facet_set {
        return facets_where(box, is_taken, tag);
    };
    const Facet_set top  = take("top", [](const Vec3& c) { return (c.x > 0.5) && (c.x < 1.5) && (c.y > 0.5) && (c.y < 1.5); });
    const Facet_set side = take("s1",  [](const Vec3& c) { return (c.y > 0.5) && (c.y < 1.5) && (c.z > 1.0) && (c.z < 1.5); });
    ASSERT_EQ(top.size(), 400u);
    ASSERT_EQ(side.size(), 200u);
    const std::unique_ptr<Geometry> source = to_geometry(box);
    Geometry                        pit{"pit"};
    erhe::geometry::operation::extrude_faces(*source, pit, top, Extrude_faces_options{.distance = -1.0f});
    const Cut_run run = cut_extrude(pit, side, {.distance = -1.5});
    EXPECT_NONE(check_closed(run.result));
    EXPECT_NEAR(volume(run.result), 8.0 - 1.0 - 0.25, 1e-3);
}

// The gate of the near contacts: every case at placements of fixed seeds. No unsound result is given (the checks of
// the cases), and the walls in at most 1 % of the runs.
TEST(CutSweep, turned_placements)
{
    const Vec3   axis  = g_turn_axis;
    const double angle = g_turn_angle;
    const Vec3   move  = g_turn_move;
    int          runs  = 0;
    int          walls = 0;
    std::string  given;
    g_is_sweep = true;
    for (unsigned int seed = 1; (seed <= 32) && !testing::Test::HasFailure(); ++seed) {
        g_sweep_seed = seed;
        std::mt19937                           engine{seed};
        std::uniform_real_distribution<double> range{-1.0, 1.0};
        g_turn_axis  = Vec3{range(engine), range(engine), range(engine)};
        g_turn_angle = 3.0 * range(engine);
        g_turn_move  = Vec3{20.0 * range(engine), 20.0 * range(engine), 20.0 * range(engine)};
        for (const Cut_case& cut_case : get_cut_cases()) {
            SCOPED_TRACE(std::string{cut_case.name} + " at seed " + std::to_string(seed));
            ++runs;
            try {
                cut_case.run(Placement::turned);
            } catch (const Walls_given&) {
                ++walls;
                given += std::string{" "} + cut_case.name + "@" + std::to_string(seed);
            }
        }
    }
    g_is_sweep   = false;
    g_turn_axis  = axis;
    g_turn_angle = angle;
    g_turn_move  = move;
    RecordProperty("walls", walls);
    RecordProperty("runs", runs);
    EXPECT_LE(100 * walls, runs) << walls << " of " << runs << " runs gave the walls:" << given;
}

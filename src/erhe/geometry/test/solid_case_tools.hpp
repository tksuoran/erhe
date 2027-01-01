#pragma once

// Solids with one tag per plane and the checks of a right result, shared by test_bevel_cases.cpp, test_inset_cases.cpp and test_extrude_cases.cpp.

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/facet_tags.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <span>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

namespace solid_case {

using erhe::geometry::Geometry;

using Edge_set  = std::set<std::pair<GEO::index_t, GEO::index_t>>;
using Facet_set = std::set<GEO::index_t>;
using Vec3     = GEO::vec3;  // double
using Vec2     = GEO::vec2;
using Outline  = std::vector<Vec2>;

constexpr uint64_t edge_flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges;
constexpr double   eps        = 1e-4;  // positions are float
constexpr double   flat_cos   = 0.9999985; // cos(0.1 degrees), selection_angle_slack_degrees

// ---------------------------------------------------------------- shapes

// A polygon mesh with one tag per facet; facets of one plane share a tag.
class Shape
{
public:
    std::vector<Vec3>                  points;
    std::vector<std::vector<int>>      facets;
    std::vector<std::set<std::string>> tags;      // per facet
    std::vector<std::vector<Vec2>>     texcoords; // per facet corner (read back only)

    void add(std::vector<int> facet, const std::string& tag)
    {
        facets.push_back(std::move(facet));
        tags.push_back({tag});
    }
};

[[nodiscard]] inline auto newell(const Shape& shape, const std::vector<int>& facet) -> Vec3
{
    Vec3 n{0.0, 0.0, 0.0};
    for (std::size_t i = 0; i < facet.size(); ++i) {
        const Vec3& a = shape.points[facet[i]];
        const Vec3& b = shape.points[facet[(i + 1) % facet.size()]];
        n += GEO::cross(a, b);
    }
    return n; // twice the area vector
}

[[nodiscard]] inline auto unit(const Vec3& v) -> Vec3
{
    const double length = GEO::length(v);
    return (length > 0.0) ? (v / length) : Vec3{0.0, 0.0, 0.0};
}

// One affine function of the position per plane direction: a corner that moves in its plane has a known right value.
[[nodiscard]] inline auto planar_texcoord(const Vec3& p, const Vec3& normal) -> Vec2
{
    const double ax = std::abs(normal.x);
    const double ay = std::abs(normal.y);
    const double az = std::abs(normal.z);
    if ((az >= ax) && (az >= ay)) {
        return Vec2{0.25 * p.x, 0.25 * p.y};
    }
    if (ay >= ax) {
        return Vec2{0.25 * p.x + 0.5, 0.25 * p.z};
    }
    return Vec2{0.25 * p.y, 0.25 * p.z + 0.5};
}

[[nodiscard]] inline auto to_geometry(const Shape& shape) -> std::unique_ptr<Geometry>
{
    std::unique_ptr<Geometry> geometry = std::make_unique<Geometry>("case");
    GEO::Mesh& mesh = geometry->get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(static_cast<GEO::index_t>(shape.points.size()));
    for (std::size_t i = 0; i < shape.points.size(); ++i) {
        const Vec3& p = shape.points[i];
        erhe::geometry::set_pointf(mesh.vertices, static_cast<GEO::index_t>(i), GEO::vec3f{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
    }
    std::map<std::string, std::vector<GEO::index_t>> by_tag;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        const std::vector<int>& facet = shape.facets[f];
        const GEO::index_t      dst   = mesh.facets.create_polygon(static_cast<GEO::index_t>(facet.size()));
        for (std::size_t i = 0; i < facet.size(); ++i) {
            mesh.facets.set_vertex(dst, static_cast<GEO::index_t>(i), static_cast<GEO::index_t>(facet[i]));
        }
        for (const std::string& tag : shape.tags[f]) {
            by_tag[tag].push_back(dst);
        }
    }
    for (const std::pair<const std::string, std::vector<GEO::index_t>>& entry : by_tag) {
        static_cast<void>(geometry->add_facet_tag(entry.second, entry.first));
    }
    erhe::geometry::Mesh_attributes& attributes = geometry->get_attributes();
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        const Vec3 normal = unit(newell(shape, shape.facets[f]));
        for (std::size_t i = 0; i < shape.facets[f].size(); ++i) {
            const Vec2 uv = planar_texcoord(shape.points[shape.facets[f][i]], normal);
            attributes.corner_texcoord_0.set(mesh.facets.corners_begin(static_cast<GEO::index_t>(f)) + static_cast<GEO::index_t>(i), GEO::vec2f{static_cast<float>(uv.x), static_cast<float>(uv.y)});
        }
    }
    geometry->process({.flags = edge_flags});
    return geometry;
}

[[nodiscard]] inline auto to_shape(const Geometry& geometry) -> Shape
{
    Shape shape;
    const GEO::Mesh& mesh = geometry.get_mesh();
    for (GEO::index_t v = 0; v < mesh.vertices.nb(); ++v) {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh.vertices, v);
        shape.points.push_back(Vec3{p.x, p.y, p.z});
    }
    const std::span<const uint64_t>        tags       = geometry.get_facet_tags();
    const std::span<const std::string>     names      = geometry.get_facet_tag_names().get_names();
    const erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();
    for (GEO::index_t f = 0; f < mesh.facets.nb(); ++f) {
        std::vector<int>  facet;
        std::vector<Vec2> uvs;
        for (GEO::index_t corner = mesh.facets.corners_begin(f); corner < mesh.facets.corners_end(f); ++corner) {
            facet.push_back(static_cast<int>(mesh.facet_corners.vertex(corner)));
            const GEO::vec2f uv = attributes.corner_texcoord_0.has(corner) ? attributes.corner_texcoord_0.get(corner) : GEO::vec2f{-99.0f, -99.0f};
            uvs.push_back(Vec2{uv.x, uv.y});
        }
        std::set<std::string> facet_tags;
        for (std::size_t i = 0; (i < names.size()) && !tags.empty(); ++i) {
            if ((tags[f] & (uint64_t{1} << i)) != 0) {
                facet_tags.insert(names[i]);
            }
        }
        shape.facets.push_back(std::move(facet));
        shape.tags.push_back(std::move(facet_tags));
        shape.texcoords.push_back(std::move(uvs));
    }
    return shape;
}

enum class Caps : unsigned int
{
    ngon,   // one facet
    fan,    // triangles from outline vertex 0: flat edges end at the rim vertices
    centre  // triangles around a centre vertex: one flat edge ends at every rim vertex
};

// A prism along z: bottom vertex i, top vertex n + i; outline counter-clockwise
// seen from +z. Tags: top, bottom, s<i> for the side from outline vertex i.
[[nodiscard]] inline auto make_prism(const Outline& outline, const double height, const Caps caps) -> Shape
{
    Shape     shape;
    const int n = static_cast<int>(outline.size());
    for (int level = 0; level < 2; ++level) {
        for (const Vec2& p : outline) {
            shape.points.push_back(Vec3{p.x, p.y, (level == 0) ? 0.0 : height});
        }
    }
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        shape.add({i, j, n + j, n + i}, "s" + std::to_string(i));
    }
    if (caps == Caps::ngon) {
        std::vector<int> top;
        std::vector<int> bottom;
        for (int i = 0; i < n; ++i) {
            top.push_back(n + i);
            bottom.push_back(n - 1 - i);
        }
        shape.add(top, "top");
        shape.add(bottom, "bottom");
    } else if (caps == Caps::fan) {
        for (int i = 1; (i + 1) < n; ++i) {
            shape.add({n, n + i, n + i + 1}, "top");
            shape.add({0, i + 1, i}, "bottom");
        }
    } else {
        Vec2 centre{0.0, 0.0};
        for (const Vec2& p : outline) {
            centre += p / static_cast<double>(n);
        }
        shape.points.push_back(Vec3{centre.x, centre.y, 0.0});
        shape.points.push_back(Vec3{centre.x, centre.y, height});
        for (int i = 0; i < n; ++i) {
            const int j = (i + 1) % n;
            shape.add({(2 * n) + 1, n + i, n + j}, "top");
            shape.add({2 * n, j, i}, "bottom");
        }
    }
    return shape;
}

[[nodiscard]] inline auto regular(const int n, const double radius) -> Outline
{
    Outline outline;
    for (int i = 0; i < n; ++i) {
        const double angle = (2.0 * std::numbers::pi * static_cast<double>(i)) / static_cast<double>(n);
        outline.push_back(Vec2{radius * std::cos(angle), radius * std::sin(angle)});
    }
    return outline;
}

[[nodiscard]] inline auto turned(const Outline& outline, const double angle) -> Outline
{
    Outline result;
    for (const Vec2& p : outline) {
        result.push_back(Vec2{(std::cos(angle) * p.x) - (std::sin(angle) * p.y), (std::sin(angle) * p.x) + (std::cos(angle) * p.y)});
    }
    return result;
}

[[nodiscard]] inline auto rectangle(const double x, const double y) -> Outline
{
    return Outline{{0.0, 0.0}, {x, 0.0}, {x, y}, {0.0, y}};
}

// A cross of three 1 x 1 arms: the reflex corners are outline vertices 2, 5, 8 and 11.
[[nodiscard]] inline auto cross_outline() -> Outline
{
    return Outline{{1.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {3.0, 1.0}, {3.0, 2.0}, {2.0, 2.0}, {2.0, 3.0}, {1.0, 3.0}, {1.0, 2.0}, {0.0, 2.0}, {0.0, 1.0}, {1.0, 1.0}};
}

// The cross prism with each cap as three rectangles: both flat edges of a cap join two reflex vertices.
[[nodiscard]] inline auto make_cross_prism() -> Shape
{
    Shape shape = make_prism(cross_outline(), 1.0, Caps::ngon);
    shape.facets.resize(12);
    shape.tags.resize(12);
    shape.add({12, 13, 14, 23}, "top");    shape.add({23, 14, 15, 16, 17, 20, 21, 22}, "top"); shape.add({20, 17, 18, 19}, "top");
    shape.add({11, 2, 1, 0}, "bottom");    shape.add({10, 9, 8, 5, 4, 3, 2, 11}, "bottom");    shape.add({7, 6, 5, 8}, "bottom");
    return shape;
}

// The L with its reflex corner as outline vertex 0, so that the flat edges of fan caps end there.
[[nodiscard]] inline auto l_outline_from_reflex() -> Outline
{
    return Outline{{1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}, {0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}};
}

// An L: the reflex corner is outline vertex 3.
[[nodiscard]] inline auto l_outline() -> Outline
{
    return Outline{{0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}};
}

// A prism with a hole of as many corners: outer bottom i, outer top n + i, hole bottom 2n + i, hole top 3n + i.
// The caps are n quads, so one flat edge ends at every rim vertex. Tags: top, bottom, s<i>, h<i>.
[[nodiscard]] inline auto make_ring_prism(const Outline& outer, const Outline& hole, const double height) -> Shape
{
    Shape     shape;
    const int n = static_cast<int>(outer.size());
    for (const Outline* outline : {&outer, &hole}) {
        for (int level = 0; level < 2; ++level) {
            for (const Vec2& p : *outline) {
                shape.points.push_back(Vec3{p.x, p.y, (level == 0) ? 0.0 : height});
            }
        }
    }
    for (int i = 0; i < n; ++i) {
        const int j = (i + 1) % n;
        shape.add({i, j, n + j, n + i}, "s" + std::to_string(i));
        shape.add({(2 * n) + j, (2 * n) + i, (3 * n) + i, (3 * n) + j}, "h" + std::to_string(i));
        shape.add({n + i, n + j, (3 * n) + j, (3 * n) + i}, "top");
        shape.add({j, i, (2 * n) + i, (2 * n) + j}, "bottom");
    }
    return shape;
}

// Adds `count` vertices evenly on edge (a, b): each has two edges only. Returns the first new vertex.
inline auto split_edge(Shape& shape, const int a, const int b, const int count = 1) -> int
{
    const int first = static_cast<int>(shape.points.size());
    for (int i = 1; i <= count; ++i) {
        const double t = static_cast<double>(i) / static_cast<double>(count + 1);
        shape.points.push_back(((1.0 - t) * shape.points[a]) + (t * shape.points[b]));
    }
    for (std::vector<int>& facet : shape.facets) {
        for (std::size_t i = 0; i < facet.size(); ++i) {
            const int here = facet[i];
            const int next = facet[(i + 1) % facet.size()];
            if (((here != a) || (next != b)) && ((here != b) || (next != a))) {
                continue;
            }
            std::vector<int> added;
            for (int k = 0; k < count; ++k) {
                added.push_back((here == a) ? (first + k) : (first + count - 1 - k));
            }
            facet.insert(facet.begin() + static_cast<std::ptrdiff_t>(i + 1), added.begin(), added.end());
            break;
        }
    }
    return first;
}

// ---------------------------------------------------------------- selections

[[nodiscard]] inline auto key(const int a, const int b) -> std::pair<GEO::index_t, GEO::index_t>
{
    return {static_cast<GEO::index_t>(std::min(a, b)), static_cast<GEO::index_t>(std::max(a, b))};
}

[[nodiscard]] inline auto has_tag_prefix(const std::set<std::string>& tags, const std::string& prefix) -> bool
{
    for (const std::string& tag : tags) {
        if (tag.rfind(prefix, 0) == 0) {
            return true;
        }
    }
    return false;
}

// The edges between a facet with a tag of prefix a and one of prefix b with other tags, flat edges left out
// (select_between); with b empty, the edges of the facets of prefix a (select_tag as edges).
[[nodiscard]] inline auto edges_between(const Shape& shape, const std::string& a, const std::string& b) -> Edge_set
{
    std::map<std::pair<GEO::index_t, GEO::index_t>, std::vector<std::size_t>> edge_facets;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        const std::vector<int>& facet = shape.facets[f];
        for (std::size_t i = 0; i < facet.size(); ++i) {
            edge_facets[key(facet[i], facet[(i + 1) % facet.size()])].push_back(f);
        }
    }
    Edge_set edges;
    for (const std::pair<const std::pair<GEO::index_t, GEO::index_t>, std::vector<std::size_t>>& entry : edge_facets) {
        if (entry.second.size() != 2) {
            continue;
        }
        const std::size_t f0 = entry.second[0];
        const std::size_t f1 = entry.second[1];
        if (GEO::dot(unit(newell(shape, shape.facets[f0])), unit(newell(shape, shape.facets[f1]))) >= flat_cos) {
            continue; // a flat edge is no edge for a selection
        }
        const bool a0 = has_tag_prefix(shape.tags[f0], a);
        const bool a1 = has_tag_prefix(shape.tags[f1], a);
        const bool b0 = has_tag_prefix(shape.tags[f0], b);
        const bool b1 = has_tag_prefix(shape.tags[f1], b);
        const bool selected = b.empty() ? (a0 || a1) : (((a0 && b1) || (a1 && b0)) && (shape.tags[f0] != shape.tags[f1]));
        if (selected) {
            edges.insert(entry.first);
        }
    }
    return edges;
}

[[nodiscard]] inline auto uprights(const int n) -> Edge_set
{
    Edge_set edges;
    for (int i = 0; i < n; ++i) {
        edges.insert(key(i, n + i));
    }
    return edges;
}

[[nodiscard]] inline auto top_rim(const int n) -> Edge_set
{
    Edge_set edges;
    for (int i = 0; i < n; ++i) {
        edges.insert(key(n + i, n + ((i + 1) % n)));
    }
    return edges;
}

// ---------------------------------------------------------------- invariants

using Problems = std::vector<std::string>;

[[nodiscard]] inline auto join(const Problems& problems) -> std::string
{
    std::ostringstream text;
    for (std::size_t i = 0; (i < problems.size()) && (i < 6); ++i) {
        text << "\n    " << problems[i];
    }
    if (problems.size() > 6) {
        text << "\n    ... " << (problems.size() - 6) << " more";
    }
    return text.str();
}

[[nodiscard]] inline auto describe(const Shape& shape, const std::size_t f) -> std::string
{
    std::ostringstream text;
    text << "facet " << f << " [";
    for (const std::string& tag : shape.tags[f]) {
        text << tag << ' ';
    }
    text << "] " << shape.facets[f].size() << " corners";
    return text.str();
}

// Every edge has two facets that run along it in opposite directions.
[[nodiscard]] inline auto check_closed(const Shape& shape) -> Problems
{
    Problems problems;
    std::map<std::pair<int, int>, int> directed;
    for (const std::vector<int>& facet : shape.facets) {
        for (std::size_t i = 0; i < facet.size(); ++i) {
            ++directed[{facet[i], facet[(i + 1) % facet.size()]}];
        }
    }
    for (const std::pair<const std::pair<int, int>, int>& entry : directed) {
        const std::map<std::pair<int, int>, int>::const_iterator twin = directed.find({entry.first.second, entry.first.first});
        if ((entry.second != 1) || (twin == directed.end()) || (twin->second != 1)) {
            std::ostringstream text;
            text << "edge " << entry.first.first << " -> " << entry.first.second << ": " << entry.second << " times, twin " << ((twin == directed.end()) ? 0 : twin->second);
            problems.push_back(text.str());
        }
    }
    return problems;
}

[[nodiscard]] inline auto segments_cross(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) -> bool
{
    const auto side = [](const Vec2& p, const Vec2& q, const Vec2& r) -> double {
        return ((q.x - p.x) * (r.y - p.y)) - ((q.y - p.y) * (r.x - p.x));
    };
    const double d1 = side(a, b, c);
    const double d2 = side(a, b, d);
    const double d3 = side(c, d, a);
    const double d4 = side(c, d, b);
    const double t  = 1e-9;
    return (((d1 > t) && (d2 < -t)) || ((d1 < -t) && (d2 > t))) && (((d3 > t) && (d4 < -t)) || ((d3 < -t) && (d4 > t)));
}

enum class Planarity : unsigned int { required, not_required };

// No facet is degenerate (a corner twice, an edge of no length, no area),
// bent (when required) or crosses itself.
[[nodiscard]] inline auto check_facets(const Shape& shape, const Planarity planarity = Planarity::required) -> Problems
{
    Problems problems;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        const std::vector<int>& facet = shape.facets[f];
        const std::size_t       n     = facet.size();
        const Vec3              area  = newell(shape, facet);
        const Vec3              normal = unit(area);
        if (std::set<int>(facet.begin(), facet.end()).size() != n) {
            problems.push_back(describe(shape, f) + ": a vertex twice");
            continue;
        }
        if (GEO::length(area) < 1e-9) {
            problems.push_back(describe(shape, f) + ": no area");
            continue;
        }
        bool is_short = false;
        double bend   = 0.0;
        for (std::size_t i = 0; i < n; ++i) {
            is_short = is_short || (GEO::length(shape.points[facet[i]] - shape.points[facet[(i + 1) % n]]) < eps);
            bend     = std::max(bend, std::abs(GEO::dot(shape.points[facet[i]] - shape.points[facet[0]], normal)));
        }
        if (is_short) {
            problems.push_back(describe(shape, f) + ": an edge of no length");
        }
        if ((planarity == Planarity::required) && (bend > eps)) {
            problems.push_back(describe(shape, f) + ": not planar, off by " + std::to_string(bend));
        }
        const Vec3 u = unit(GEO::cross(normal, (std::abs(normal.x) < 0.9) ? Vec3{1.0, 0.0, 0.0} : Vec3{0.0, 1.0, 0.0}));
        const Vec3 v = GEO::cross(normal, u);
        std::vector<Vec2> flat;
        for (const int vertex : facet) {
            flat.push_back(Vec2{GEO::dot(shape.points[vertex], u), GEO::dot(shape.points[vertex], v)});
        }
        bool crosses = false;
        for (std::size_t i = 0; i < n; ++i) {
            for (std::size_t j = i + 2; j < n; ++j) {
                if ((i == 0) && (j == (n - 1))) {
                    continue;
                }
                crosses = crosses || segments_cross(flat[i], flat[(i + 1) % n], flat[j], flat[(j + 1) % n]);
            }
        }
        if (crosses) {
            problems.push_back(describe(shape, f) + ": crosses itself");
        }
    }
    return problems;
}

class Plane
{
public:
    Vec3   normal;
    double distance{0.0};
};

// One plane per tag of the source (the tag "bevel" has none).
[[nodiscard]] inline auto tag_planes(const Shape& source) -> std::map<std::string, Plane>
{
    std::map<std::string, Plane> planes;
    for (std::size_t f = 0; f < source.facets.size(); ++f) {
        const Vec3 normal = unit(newell(source, source.facets[f]));
        for (const std::string& tag : source.tags[f]) {
            if (tag != erhe::geometry::c_tag_bevel) {
                planes.emplace(tag, Plane{normal, GEO::dot(normal, source.points[source.facets[f][0]])});
            }
        }
    }
    return planes;
}

// A facet with a tag of the source lies in that tag's plane, faces the same way and has the plane's texture coordinates.
[[nodiscard]] inline auto check_source_planes(const Shape& result, const Shape& source) -> Problems
{
    Problems                           problems;
    const std::map<std::string, Plane> planes = tag_planes(source);
    for (std::size_t f = 0; f < result.facets.size(); ++f) {
        const Vec3 normal = unit(newell(result, result.facets[f]));
        for (const std::string& tag : result.tags[f]) {
            const std::map<std::string, Plane>::const_iterator plane = planes.find(tag);
            if (plane == planes.end()) {
                continue;
            }
            if (GEO::dot(normal, plane->second.normal) < 0.999) {
                problems.push_back(describe(result, f) + ": turned against the plane of " + tag + ", cosine " + std::to_string(GEO::dot(normal, plane->second.normal)));
                continue;
            }
            for (std::size_t i = 0; i < result.facets[f].size(); ++i) {
                const Vec3& p = result.points[result.facets[f][i]];
                if (std::abs(GEO::dot(p, plane->second.normal) - plane->second.distance) > eps) {
                    problems.push_back(describe(result, f) + ": left the plane of " + tag);
                    break;
                }
                const Vec2 expected = planar_texcoord(p, plane->second.normal);
                if (GEO::length(result.texcoords[f][i] - expected) > 1e-3) {
                    problems.push_back(describe(result, f) + ": texture coordinate off by " + std::to_string(GEO::length(result.texcoords[f][i] - expected)));
                    break;
                }
            }
        }
    }
    return problems;
}


// For a convex source: the result is convex (no notch, no fold) ...
[[nodiscard]] inline auto check_convex(const Shape& shape) -> Problems
{
    Problems problems;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        const Vec3   normal   = unit(newell(shape, shape.facets[f]));
        const double distance = GEO::dot(normal, shape.points[shape.facets[f][0]]);
        double       worst    = 0.0;
        for (const Vec3& p : shape.points) {
            worst = std::max(worst, GEO::dot(normal, p) - distance);
        }
        if (worst > (3.0 * eps)) {
            problems.push_back(describe(shape, f) + ": a point lies " + std::to_string(worst) + " in front of it");
        }
    }
    return problems;
}

// ... and no point of it lies outside of the source.
[[nodiscard]] inline auto check_inside_convex(const Shape& result, const Shape& source) -> Problems
{
    Problems problems;
    for (std::size_t f = 0; f < source.facets.size(); ++f) {
        const Vec3   normal   = unit(newell(source, source.facets[f]));
        const double distance = GEO::dot(normal, source.points[source.facets[f][0]]);
        double       worst    = 0.0;
        for (const Vec3& p : result.points) {
            worst = std::max(worst, GEO::dot(normal, p) - distance);
        }
        if (worst > eps) {
            problems.push_back("a point lies " + std::to_string(worst) + " outside of source " + describe(source, f));
        }
    }
    return problems;
}

// The facets with a tag of the prefix are convex: no corner turns inward.
[[nodiscard]] inline auto check_convex_facets(const Shape& shape, const std::string& prefix) -> Problems
{
    Problems problems;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        if (!has_tag_prefix(shape.tags[f], prefix)) {
            continue;
        }
        const std::vector<int>& facet  = shape.facets[f];
        const std::size_t       n      = facet.size();
        const Vec3              normal = unit(newell(shape, facet));
        for (std::size_t i = 0; i < n; ++i) {
            const Vec3 in  = shape.points[facet[i]] - shape.points[facet[(i + n - 1) % n]];
            const Vec3 out = shape.points[facet[(i + 1) % n]] - shape.points[facet[i]];
            if (GEO::dot(GEO::cross(in, out), normal) < (-1e-6 * GEO::length(in) * GEO::length(out))) {
                problems.push_back(describe(shape, f) + ": corner " + std::to_string(i) + " turns inward");
                break;
            }
        }
    }
    return problems;
}

[[nodiscard]] inline auto volume(const Shape& shape) -> double
{
    double six = 0.0;
    for (const std::vector<int>& facet : shape.facets) {
        for (std::size_t i = 1; (i + 1) < facet.size(); ++i) {
            six += GEO::dot(shape.points[facet[0]], GEO::cross(shape.points[facet[i]], shape.points[facet[i + 1]]));
        }
    }
    return six / 6.0;
}

[[nodiscard]] inline auto distance_to_line(const Vec3& p, const Vec3& a, const Vec3& b) -> double
{
    const Vec3 d = unit(b - a);
    return GEO::length((p - a) - (GEO::dot(p - a, d) * d));
}



// ---------------------------------------------------------------- formulas

[[nodiscard]] inline auto area(const Outline& outline) -> double
{
    double twice = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        const Vec2& a = outline[i];
        const Vec2& b = outline[(i + 1) % outline.size()];
        twice += (a.x * b.y) - (a.y * b.x);
    }
    return 0.5 * twice;
}

// The interior angle at outline vertex i (above pi at a reflex corner).
[[nodiscard]] inline auto interior_angle(const Outline& outline, const std::size_t i) -> double
{
    const std::size_t n    = outline.size();
    const Vec2        in   = outline[i] - outline[(i + n - 1) % n];
    const Vec2        out  = outline[(i + 1) % n] - outline[i];
    const double      turn = std::atan2((in.x * out.y) - (in.y * out.x), (in.x * out.x) + (in.y * out.y));
    return std::numbers::pi - turn;
}

// The area an outline loses when every corner is cut by a chamfer whose ends
// are `amount` along the two edges (a reflex corner gains).
[[nodiscard]] inline auto corner_cut_area(const Outline& outline, const double amount) -> double
{
    double sum = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        sum += 0.5 * amount * amount * std::sin(interior_angle(outline, i));
    }
    return sum;
}

// The volume of a convex prism whose whole top rim is bevelled by offset `amount` (a 45 degree chamfer).
[[nodiscard]] inline auto rim_bevel_volume(const Outline& outline, const double height, const double amount) -> double
{
    double perimeter = 0.0;
    double corners   = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        perimeter += GEO::length(outline[(i + 1) % outline.size()] - outline[i]);
        corners   += 1.0 / std::tan(0.5 * interior_angle(outline, i));
    }
    const double a = area(outline);
    return (a * (height - amount)) + (a * amount) - (0.5 * perimeter * amount * amount) + (corners * amount * amount * amount / 3.0);
}

// A box of 2 whose faces are grids of 0.5: collinear vertices in every edge, flat vertices inside every face.
[[nodiscard]] inline auto make_box_of_grids() -> Shape
{
    Shape shape;
    std::map<std::tuple<int, int, int>, int> index;
    const auto vertex = [&shape, &index](const int x, const int y, const int z) -> int {
        const std::map<std::tuple<int, int, int>, int>::const_iterator i = index.find({x, y, z});
        if (i != index.end()) {
            return i->second;
        }
        shape.points.push_back(Vec3{0.5 * x, 0.5 * y, 0.5 * z});
        index.emplace(std::tuple<int, int, int>{x, y, z}, static_cast<int>(shape.points.size()) - 1);
        return static_cast<int>(shape.points.size()) - 1;
    };
    const int n = 4;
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

// The facets with a tag of the prefix (select_tag).
[[nodiscard]] inline auto facets_of(const Shape& shape, const std::string& prefix) -> Facet_set
{
    Facet_set facets;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        if (has_tag_prefix(shape.tags[f], prefix)) {
            facets.insert(static_cast<GEO::index_t>(f));
        }
    }
    return facets;
}

[[nodiscard]] inline auto both(Facet_set a, const Facet_set& b) -> Facet_set
{
    a.insert(b.begin(), b.end());
    return a;
}

// Every facet as a fan of triangles from its first corner: one flat edge or more ends at that corner.
[[nodiscard]] inline auto triangulated(const Shape& shape) -> Shape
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
[[nodiscard]] inline auto tapered(Shape shape, const int n, const double factor) -> Shape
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
[[nodiscard]] inline auto make_two_tag_box() -> Shape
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
[[nodiscard]] inline auto make_four_square_plate() -> Shape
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

#define EXPECT_NONE(problems) { const solid_case::Problems p_ = (problems); EXPECT_TRUE(p_.empty()) << #problems << solid_case::join(p_); }

} // namespace solid_case

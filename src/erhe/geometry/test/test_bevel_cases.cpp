// The cases of doc/plans/geometry_graph/bevel_edges.md (A1, B2, ... are its rows); DISABLED_ ones wait for their step.
#include "bevel_limit_tools.hpp"

#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"
#include "erhe_geometry/operation/inset_faces.hpp"

#include <geogram/mesh/mesh.h>

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <numbers>
#include <set>
#include <sstream>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

using erhe::geometry::Geometry;
using erhe::geometry::operation::Bevel_between;
using erhe::geometry::operation::Bevel_edges_options;
using erhe::geometry::operation::Bevel_edges_result;
using erhe::geometry::operation::Bevel_limit_cause;
using erhe::geometry::operation::Bevel_offset_type;
using erhe::geometry::operation::Bevel_overlap;

namespace {

using Edge_set = std::set<std::pair<GEO::index_t, GEO::index_t>>;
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

[[nodiscard]] auto newell(const Shape& shape, const std::vector<int>& facet) -> Vec3
{
    Vec3 n{0.0, 0.0, 0.0};
    for (std::size_t i = 0; i < facet.size(); ++i) {
        const Vec3& a = shape.points[facet[i]];
        const Vec3& b = shape.points[facet[(i + 1) % facet.size()]];
        n += GEO::cross(a, b);
    }
    return n; // twice the area vector
}

[[nodiscard]] auto unit(const Vec3& v) -> Vec3
{
    const double length = GEO::length(v);
    return (length > 0.0) ? (v / length) : Vec3{0.0, 0.0, 0.0};
}

// One affine function of the position per plane direction: a corner that moves in its plane has a known right value.
[[nodiscard]] auto planar_texcoord(const Vec3& p, const Vec3& normal) -> Vec2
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

[[nodiscard]] auto to_geometry(const Shape& shape) -> std::unique_ptr<Geometry>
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

[[nodiscard]] auto to_shape(const Geometry& geometry) -> Shape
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
[[nodiscard]] auto make_prism(const Outline& outline, const double height, const Caps caps) -> Shape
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

[[nodiscard]] auto regular(const int n, const double radius) -> Outline
{
    Outline outline;
    for (int i = 0; i < n; ++i) {
        const double angle = (2.0 * std::numbers::pi * static_cast<double>(i)) / static_cast<double>(n);
        outline.push_back(Vec2{radius * std::cos(angle), radius * std::sin(angle)});
    }
    return outline;
}

[[nodiscard]] auto turned(const Outline& outline, const double angle) -> Outline
{
    Outline result;
    for (const Vec2& p : outline) {
        result.push_back(Vec2{(std::cos(angle) * p.x) - (std::sin(angle) * p.y), (std::sin(angle) * p.x) + (std::cos(angle) * p.y)});
    }
    return result;
}

[[nodiscard]] auto rectangle(const double x, const double y) -> Outline
{
    return Outline{{0.0, 0.0}, {x, 0.0}, {x, y}, {0.0, y}};
}

// A cross of three 1 x 1 arms: the reflex corners are outline vertices 2, 5, 8 and 11.
[[nodiscard]] auto cross_outline() -> Outline
{
    return Outline{{1.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {3.0, 1.0}, {3.0, 2.0}, {2.0, 2.0}, {2.0, 3.0}, {1.0, 3.0}, {1.0, 2.0}, {0.0, 2.0}, {0.0, 1.0}, {1.0, 1.0}};
}

// The cross prism with each cap as three rectangles: both flat edges of a cap join two reflex vertices.
[[nodiscard]] auto make_cross_prism() -> Shape
{
    Shape shape = make_prism(cross_outline(), 1.0, Caps::ngon);
    shape.facets.resize(12);
    shape.tags.resize(12);
    shape.add({12, 13, 14, 23}, "top");    shape.add({23, 14, 15, 16, 17, 20, 21, 22}, "top"); shape.add({20, 17, 18, 19}, "top");
    shape.add({11, 2, 1, 0}, "bottom");    shape.add({10, 9, 8, 5, 4, 3, 2, 11}, "bottom");    shape.add({7, 6, 5, 8}, "bottom");
    return shape;
}

// The L with its reflex corner as outline vertex 0, so that the flat edges of fan caps end there.
[[nodiscard]] auto l_outline_from_reflex() -> Outline
{
    return Outline{{1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}, {0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}};
}

// An L: the reflex corner is outline vertex 3.
[[nodiscard]] auto l_outline() -> Outline
{
    return Outline{{0.0, 0.0}, {2.0, 0.0}, {2.0, 1.0}, {1.0, 1.0}, {1.0, 2.0}, {0.0, 2.0}};
}

// A prism with a hole of as many corners: outer bottom i, outer top n + i, hole bottom 2n + i, hole top 3n + i.
// The caps are n quads, so one flat edge ends at every rim vertex. Tags: top, bottom, s<i>, h<i>.
[[nodiscard]] auto make_ring_prism(const Outline& outer, const Outline& hole, const double height) -> Shape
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
auto split_edge(Shape& shape, const int a, const int b, const int count = 1) -> int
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

[[nodiscard]] auto key(const int a, const int b) -> std::pair<GEO::index_t, GEO::index_t>
{
    return {static_cast<GEO::index_t>(std::min(a, b)), static_cast<GEO::index_t>(std::max(a, b))};
}

[[nodiscard]] auto has_tag_prefix(const std::set<std::string>& tags, const std::string& prefix) -> bool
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
[[nodiscard]] auto edges_between(const Shape& shape, const std::string& a, const std::string& b) -> Edge_set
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

[[nodiscard]] auto uprights(const int n) -> Edge_set
{
    Edge_set edges;
    for (int i = 0; i < n; ++i) {
        edges.insert(key(i, n + i));
    }
    return edges;
}

[[nodiscard]] auto top_rim(const int n) -> Edge_set
{
    Edge_set edges;
    for (int i = 0; i < n; ++i) {
        edges.insert(key(n + i, n + ((i + 1) % n)));
    }
    return edges;
}

// ---------------------------------------------------------------- invariants

using Problems = std::vector<std::string>;

[[nodiscard]] auto join(const Problems& problems) -> std::string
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

[[nodiscard]] auto describe(const Shape& shape, const std::size_t f) -> std::string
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
[[nodiscard]] auto check_closed(const Shape& shape) -> Problems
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

[[nodiscard]] auto segments_cross(const Vec2& a, const Vec2& b, const Vec2& c, const Vec2& d) -> bool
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
[[nodiscard]] auto check_facets(const Shape& shape, const Planarity planarity = Planarity::required) -> Problems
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
[[nodiscard]] auto tag_planes(const Shape& source) -> std::map<std::string, Plane>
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
[[nodiscard]] auto check_source_planes(const Shape& result, const Shape& source) -> Problems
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

// Every facet has a tag, and one with the tag bevel alone lies in no plane of the source.
[[nodiscard]] auto check_bevel_tags(const Shape& result, const Shape& source) -> Problems
{
    Problems                           problems;
    const std::map<std::string, Plane> planes = tag_planes(source);
    for (std::size_t f = 0; f < result.facets.size(); ++f) {
        if (result.tags[f].empty()) {
            problems.push_back(describe(result, f) + ": no tag");
        }
    }
    for (std::size_t f = 0; f < result.facets.size(); ++f) {
        if (result.tags[f] != std::set<std::string>{erhe::geometry::c_tag_bevel}) {
            continue;
        }
        const Vec3 normal = unit(newell(result, result.facets[f]));
        for (const std::pair<const std::string, Plane>& plane : planes) {
            bool in_plane = (GEO::dot(normal, plane.second.normal) > 0.9999);
            for (const int vertex : result.facets[f]) {
                in_plane = in_plane && (std::abs(GEO::dot(result.points[vertex], plane.second.normal) - plane.second.distance) < eps);
            }
            if (in_plane) {
                problems.push_back(describe(result, f) + ": a piece of the face " + plane.first + " has the tag bevel");
                break;
            }
        }
    }
    return problems;
}

// For a convex source: the result is convex (no notch, no fold) ...
[[nodiscard]] auto check_convex(const Shape& shape) -> Problems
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
[[nodiscard]] auto check_inside_convex(const Shape& result, const Shape& source) -> Problems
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
[[nodiscard]] auto check_convex_facets(const Shape& shape, const std::string& prefix) -> Problems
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

[[nodiscard]] auto volume(const Shape& shape) -> double
{
    double six = 0.0;
    for (const std::vector<int>& facet : shape.facets) {
        for (std::size_t i = 1; (i + 1) < facet.size(); ++i) {
            six += GEO::dot(shape.points[facet[0]], GEO::cross(shape.points[facet[i]], shape.points[facet[i + 1]]));
        }
    }
    return six / 6.0;
}

[[nodiscard]] auto distance_to_line(const Vec3& p, const Vec3& a, const Vec3& b) -> double
{
    const Vec3 d = unit(b - a);
    return GEO::length((p - a) - (GEO::dot(p - a, d) * d));
}

// Offset type offset, one segment: the four corners of every edge facet are
// at the amount from the line of one selected edge.
[[nodiscard]] auto check_offset(const Shape& result, const Bevel_edges_result& report, const Shape& source, const Edge_set& selected, const double amount) -> Problems
{
    Problems problems;
    for (const GEO::index_t f : report.edge_facets) {
        double best = 1e9;
        for (const std::pair<GEO::index_t, GEO::index_t>& edge : selected) {
            double worst = 0.0;
            for (const int vertex : result.facets[f]) {
                worst = std::max(worst, std::abs(distance_to_line(result.points[vertex], source.points[edge.first], source.points[edge.second]) - amount));
            }
            best = std::min(best, worst);
        }
        if (best > eps) {
            problems.push_back(describe(result, f) + ": a corner is off the stated distance by " + std::to_string(best));
        }
    }
    return problems;
}

// Every vertex facet is a triangle in the plane of an edge facet beside it: where two bevels end at two places of one edge,
// one of them cuts the end of the other.
[[nodiscard]] auto check_vertex_facets_in_bevel_planes(const Shape& result, const Bevel_edges_result& report) -> Problems
{
    Problems problems;
    for (const GEO::index_t f : report.vertex_facets) {
        const std::vector<int>& facet  = result.facets[f];
        const Vec3              normal = unit(newell(result, facet));
        bool                    found  = false;
        for (const GEO::index_t e : report.edge_facets) {
            int shared = 0;
            for (const int vertex : result.facets[e]) {
                shared += (std::find(facet.begin(), facet.end(), vertex) != facet.end()) ? 1 : 0;
            }
            found = found || ((shared == 2) && (GEO::dot(normal, unit(newell(result, result.facets[e]))) > 0.99999));
        }
        if ((facet.size() != 3) || !found) {
            problems.push_back(describe(result, f) + ": in the plane of no edge facet beside it");
        }
    }
    return problems;
}

// ---------------------------------------------------------------- formulas

[[nodiscard]] auto area(const Outline& outline) -> double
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
[[nodiscard]] auto interior_angle(const Outline& outline, const std::size_t i) -> double
{
    const std::size_t n    = outline.size();
    const Vec2        in   = outline[i] - outline[(i + n - 1) % n];
    const Vec2        out  = outline[(i + 1) % n] - outline[i];
    const double      turn = std::atan2((in.x * out.y) - (in.y * out.x), (in.x * out.x) + (in.y * out.y));
    return std::numbers::pi - turn;
}

// The area an outline loses when every corner is cut by a chamfer whose ends
// are `amount` along the two edges (a reflex corner gains).
[[nodiscard]] auto corner_cut_area(const Outline& outline, const double amount) -> double
{
    double sum = 0.0;
    for (std::size_t i = 0; i < outline.size(); ++i) {
        sum += 0.5 * amount * amount * std::sin(interior_angle(outline, i));
    }
    return sum;
}

// The volume of a convex prism whose whole top rim is bevelled by offset `amount` (a 45 degree chamfer).
[[nodiscard]] auto rim_bevel_volume(const Outline& outline, const double height, const double amount) -> double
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

// ---------------------------------------------------------------- running

class Case_run
{
public:
    Shape                     source;
    Shape                     result;
    Bevel_edges_result        report;
    std::unique_ptr<Geometry> geometry;
};

[[nodiscard]] auto bevel(const Shape& source, const Edge_set& edges, const Bevel_edges_options& options) -> Case_run
{
    Case_run                             run;
    const std::unique_ptr<Geometry> geometry = to_geometry(source);
    run.source   = to_shape(*geometry); // float positions, as the operation sees them
    run.geometry = std::make_unique<Geometry>("bevel");
    erhe::geometry::operation::bevel_edges(*geometry, *run.geometry, edges, options, &run.report);
    run.result = to_shape(*run.geometry);
    return run;
}

// The result as the source of a second bevel: every bevel facet gets a tag of its own (b<i>), so its plane is tracked.
[[nodiscard]] auto retagged(const Shape& result) -> Shape
{
    Shape shape = result;
    int   next  = 0;
    for (std::set<std::string>& tags : shape.tags) {
        if (tags.contains(erhe::geometry::c_tag_bevel)) {
            tags.erase(erhe::geometry::c_tag_bevel);
            tags.insert("b" + std::to_string(next++));
        }
    }
    return shape;
}

#define EXPECT_NONE(problems) { const Problems p_ = (problems); EXPECT_TRUE(p_.empty()) << #problems << join(p_); }

enum class Convexity : unsigned int { convex, not_convex };
enum class Bevel_tags : unsigned int { off_the_source_planes, anywhere }; // anywhere: profile 1, whose strips lie on the faces

// What holds for every right result.
void expect_sound(const Case_run& run, const Convexity convexity, const Planarity planarity = Planarity::required, const Bevel_tags bevel_tags = Bevel_tags::off_the_source_planes)
{
    EXPECT_EQ(run.geometry->validate(), std::string{});
    EXPECT_NONE(check_closed(run.result));
    EXPECT_NONE(check_facets(run.result, planarity));
    EXPECT_NONE(check_source_planes(run.result, run.source));
    if (bevel_tags == Bevel_tags::off_the_source_planes) {
        EXPECT_NONE(check_bevel_tags(run.result, run.source));
    }
    if (convexity == Convexity::convex) {
        EXPECT_LE(volume(run.result), volume(run.source) + 1e-6);
    }
    if (convexity == Convexity::convex) {
        EXPECT_NONE(check_convex(run.result));
        EXPECT_NONE(check_inside_convex(run.result, run.source));
    }
}

const Bevel_edges_options slide   {.amount = 0.25f, .loop_slide = true};
const Bevel_edges_options no_slide{.amount = 0.25f, .loop_slide = false};

[[nodiscard]] auto with_amount(Bevel_edges_options options, const float amount) -> Bevel_edges_options
{
    options.amount = amount;
    return options;
}

// The corners that keep every face in its plane (doc/erhe/geometry.md "Bevel corners").
[[nodiscard]] auto planar(Bevel_edges_options options, const float amount) -> Bevel_edges_options
{
    options.amount  = amount;
    options.between = Bevel_between::planar;
    return options;
}

[[nodiscard]] auto clamped(Bevel_edges_options options, const float amount) -> Bevel_edges_options
{
    options.amount  = amount;
    options.overlap = Bevel_overlap::clamp;
    return options;
}

// The limit is an edge of this length, used up at this amount.
void expect_edge_limit(const Case_run& run, const double limit, const double length)
{
    EXPECT_NEAR(run.report.amount_limit, limit, 1e-5);
    EXPECT_EQ(run.report.limit_cause, Bevel_limit_cause::edge);
    EXPECT_NEAR(run.report.limit_edge_length, length, 1e-5);
    ASSERT_LT(run.report.limit_edge.second, run.source.points.size());
    EXPECT_NEAR(GEO::length(run.source.points[run.report.limit_edge.first] - run.source.points[run.report.limit_edge.second]), length, 1e-5);
}

} // anonymous namespace

// ============================================================ A: reference
// Solids without flat edges, widths the faces have room for.

// A1. All uprights of a box; the caps lose a triangle per corner.
TEST(BevelCases, A1_box_uprights)
{
    const Outline outline = rectangle(2.0, 2.0);
    for (const Bevel_edges_options& options : {slide, no_slide}) {
        const Case_run run = bevel(make_prism(outline, 2.0, Caps::ngon), uprights(4), options);
        EXPECT_EQ(run.report.beveled_edges, 4u);
        expect_sound(run, Convexity::convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, uprights(4), 0.25));
        EXPECT_NEAR(volume(run.result), (area(outline) - corner_cut_area(outline, 0.25)) * 2.0, 1e-4);
    }
}

// A2. The whole top rim of a box: the top moves in by the amount, the new
// vertices sit on the uprights with and without loop slide.
TEST(BevelCases, A2_box_top_rim)
{
    const Outline outline = rectangle(2.0, 2.0);
    for (const Bevel_edges_options& options : {slide, no_slide}) {
        const Case_run run = bevel(make_prism(outline, 2.0, Caps::ngon), top_rim(4), options);
        EXPECT_EQ(run.report.beveled_edges, 4u);
        expect_sound(run, Convexity::convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, top_rim(4), 0.25));
        EXPECT_NEAR(volume(run.result), rim_bevel_volume(outline, 2.0, 0.25), 1e-4);
    }
}

// A3. Rim and uprights of a hexagonal prism in one bevel: three bevelled
// edges at each top vertex, a vertex facet there.
TEST(BevelCases, A3_hexagon_rim_and_uprights)
{
    const Shape source = make_prism(regular(6, 1.0), 1.0, Caps::ngon);
    Edge_set    edges  = uprights(6);
    edges.merge(top_rim(6));
    const Case_run run = bevel(source, edges, with_amount(slide, 0.1f));
    EXPECT_EQ(run.report.beveled_edges, 12u);
    expect_sound(run, Convexity::convex);
    EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.1));
}

// A4. One upright of a box: the bevel ends at three-valent vertices, the
// caps lose a corner, no vertex facet.
TEST(BevelCases, A4_box_one_upright)
{
    const Case_run run = bevel(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), {key(0, 4)}, slide);
    expect_sound(run, Convexity::convex);
    EXPECT_TRUE(run.report.vertex_facets.empty());
    EXPECT_NEAR(volume(run.result), 8.0 - (0.5 * 0.25 * 0.25 * 2.0), 1e-4);
}

// A5. Uprights of an L prism with n-gon caps: five convex corners lose a
// triangle, the reflex one gains one.
TEST(BevelCases, A5_l_prism_uprights)
{
    const Outline outline = l_outline();
    const Case_run     run     = bevel(make_prism(outline, 1.0, Caps::ngon), uprights(6), with_amount(slide, 0.1f));
    EXPECT_EQ(run.report.beveled_edges, 6u);
    expect_sound(run, Convexity::not_convex);
    EXPECT_NONE(check_offset(run.result, run.report, run.source, uprights(6), 0.1));
    EXPECT_NEAR(volume(run.result), (area(outline) - corner_cut_area(outline, 0.1)) * 1.0, 1e-4);
}

// A6. The top rim of the L prism: convex and concave edges meet at the
// reflex vertex.
TEST(BevelCases, A6_l_prism_top_rim)
{
    for (const Bevel_edges_options& options : {with_amount(slide, 0.1f), with_amount(no_slide, 0.1f)}) {
        const Case_run run = bevel(make_prism(l_outline(), 1.0, Caps::ngon), top_rim(6), options);
        EXPECT_EQ(run.report.beveled_edges, 6u);
        expect_sound(run, Convexity::not_convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, top_rim(6), 0.1));
    }
}

// A7. Width type width on a 120 degree edge: the bevel face is the amount wide.
TEST(BevelCases, A7_width_type)
{
    const Case_run run = bevel(make_prism(regular(6, 1.0), 1.0, Caps::ngon), {key(0, 6)}, Bevel_edges_options{.offset_type = Bevel_offset_type::width, .amount = 0.1f});
    expect_sound(run, Convexity::convex);
    ASSERT_EQ(run.report.edge_facets.size(), 1u);
    const std::vector<int>& quad = run.result.facets[run.report.edge_facets[0]];
    EXPECT_NEAR(GEO::length(run.result.points[quad[0]] - run.result.points[quad[1]]), 0.1, eps);
}

// A8. Segments and profile on whole loops: the strips stay inside, the
// source planes stay.
TEST(BevelCases, A8_segments_on_loops)
{
    for (const float profile : {0.0f, 0.5f, 1.0f}) {
        Bevel_edges_options options{.amount = 0.25f, .segments = 4, .profile = profile};
        const Case_run rim = bevel(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), top_rim(4), options);
        EXPECT_EQ(rim.report.edge_facets.size(), 16u);
        const Bevel_tags tags = (profile < 0.9f) ? Bevel_tags::off_the_source_planes : Bevel_tags::anywhere;
        expect_sound(rim, Convexity::convex, Planarity::required, tags);
        const Case_run up = bevel(make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon), uprights(4), options);
        expect_sound(up, Convexity::convex, Planarity::required, tags);
    }
}

// ============================================================ B: flat edges
// A flat edge is inside one face: the result is the solid of the same source with that face as one facet.

// B1. Top rim, one flat edge ends at each of two rim vertices (a box whose
// top is two triangles). Same solid as A2.
TEST(BevelCases, B1_rim_one_flat_edge_at_vertex)
{
    const Outline outline = rectangle(2.0, 2.0);
    for (const Bevel_edges_options& options : {slide, no_slide}) {
        const Case_run run = bevel(make_prism(outline, 2.0, Caps::fan), top_rim(4), options);
        EXPECT_EQ(run.report.beveled_edges, 4u);
        expect_sound(run, Convexity::convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, top_rim(4), 0.25));
        EXPECT_NEAR(volume(run.result), rim_bevel_volume(outline, 2.0, 0.25), 1e-4);
    }
}

// B2. Top rim of a rectangle that is not square, fan caps: the diagonal is
// not the bisector, so a slide along it shows as an uneven bevel (defect 1).
TEST(BevelCases, B2_rim_flat_edge_not_bisector)
{
    const Outline outline = rectangle(3.0, 1.0);
    for (const Bevel_edges_options& options : {with_amount(slide, 0.2f), with_amount(no_slide, 0.2f)}) {
        const Case_run run = bevel(make_prism(outline, 1.0, Caps::fan), top_rim(4), options);
        expect_sound(run, Convexity::convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, top_rim(4), 0.2));
        EXPECT_NEAR(volume(run.result), rim_bevel_volume(outline, 1.0, 0.2), 1e-4);
    }
}

// B3. Top rim of a hexagon with fan caps: three flat edges end at vertex 0,
// one at vertices 2, 3, 4, none at 1 and 5.
TEST(BevelCases, B3_rim_several_flat_edges_at_vertex)
{
    const Outline outline = regular(6, 1.0);
    for (const Bevel_edges_options& options : {with_amount(slide, 0.1f), with_amount(no_slide, 0.1f)}) {
        const Case_run run = bevel(make_prism(outline, 1.0, Caps::fan), top_rim(6), options);
        expect_sound(run, Convexity::convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, top_rim(6), 0.1));
        EXPECT_NEAR(volume(run.result), rim_bevel_volume(outline, 1.0, 0.1), 1e-4);
    }
}

// B4. Uprights, a flat edge ends at the bevelled vertex (the bevel ends at a
// vertex of more than three edges). Same solid as A1: the cap loses the
// corner triangle and no piece of the cap gets the tag bevel.
TEST(BevelCases, B4_upright_ends_at_flat_edges)
{
    const Outline outline = regular(6, 1.0);
    for (const Caps caps : {Caps::fan, Caps::centre}) {
        const Case_run run = bevel(make_prism(outline, 1.0, caps), uprights(6), with_amount(slide, 0.1f));
        EXPECT_EQ(run.report.beveled_edges, 6u);
        expect_sound(run, Convexity::convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, uprights(6), 0.1));
        EXPECT_NEAR(volume(run.result), (area(outline) - corner_cut_area(outline, 0.1)) * 1.0, 1e-4);
    }
}

// B5. Rim and uprights in one bevel with fan caps: three bevelled edges and
// flat edges at one vertex. Same solid as A3.
TEST(BevelCases, B5_rim_and_uprights_flat_edges)
{
    const Shape with_ngon = make_prism(regular(6, 1.0), 1.0, Caps::ngon);
    const Shape with_fan  = make_prism(regular(6, 1.0), 1.0, Caps::fan);
    Edge_set    edges     = uprights(6);
    edges.merge(top_rim(6));
    const Case_run reference = bevel(with_ngon, edges, with_amount(slide, 0.1f));
    const Case_run run       = bevel(with_fan,  edges, with_amount(slide, 0.1f));
    expect_sound(run, Convexity::convex);
    EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.1));
    EXPECT_NEAR(volume(run.result), volume(reference.result), 1e-4);
}

// B6. A prism with a hole, caps of quads: bevel the outer and the hole rim
// of the top (select_tag top as edges; script x2). Convex rim, concave hole
// rim, a flat edge from every rim vertex to the other rim.
TEST(BevelCases, B6_ring_top_rims)
{
    const Shape    source = make_ring_prism(regular(6, 1.0), turned(regular(6, 0.4), 0.35), 0.5);
    const Edge_set edges  = edges_between(source, "top", "");
    EXPECT_EQ(edges.size(), 12u);
    for (const Bevel_edges_options& options : {with_amount(slide, 0.05f), with_amount(no_slide, 0.05f)}) {
        const Case_run run = bevel(source, edges, options);
        EXPECT_EQ(run.report.beveled_edges, 12u);
        expect_sound(run, Convexity::not_convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.05));
        // The outer rim loses, the hole rim loses too (its chamfer widens the hole).
        const double outer = rim_bevel_volume(regular(6, 1.0), 0.5, 0.05);
        const double inner = (2.0 * area(regular(6, 0.4)) * 0.5) - rim_bevel_volume(regular(6, 0.4), 0.5, -0.05);
        EXPECT_NEAR(volume(run.result), outer - inner, 1e-4);
    }
}

// B7. A bevelled edge with a vertex in its middle where a flat edge of the
// top ends (a T vertex): the bevel runs through, straight.
TEST(BevelCases, B7_collinear_vertex_with_flat_edge)
{
    Shape shape;
    shape.points = {
        {0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {2, 2, 0}, {1, 2, 0}, {0, 2, 0},
        {0, 0, 2}, {1, 0, 2}, {2, 0, 2}, {2, 2, 2}, {1, 2, 2}, {0, 2, 2}
    };
    shape.add({0, 1, 7, 6}, "s0");  shape.add({1, 2, 8, 7}, "s0");
    shape.add({2, 3, 9, 8}, "s1");
    shape.add({3, 4, 10, 9}, "s2"); shape.add({4, 5, 11, 10}, "s2");
    shape.add({5, 0, 6, 11}, "s3");
    shape.add({6, 7, 10, 11}, "top");   shape.add({7, 8, 9, 10}, "top");
    shape.add({5, 4, 1, 0}, "bottom");  shape.add({4, 3, 2, 1}, "bottom");
    const Edge_set edges = edges_between(shape, "top", "");
    EXPECT_EQ(edges.size(), 6u);
    for (const Bevel_edges_options& options : {slide, no_slide}) {
        const Case_run run = bevel(shape, edges, options);
        EXPECT_EQ(run.report.beveled_edges, 6u);
        expect_sound(run, Convexity::convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.25));
        EXPECT_NEAR(volume(run.result), rim_bevel_volume(rectangle(2.0, 2.0), 2.0, 0.25), 1e-4);
    }
}

// B8. A collinear vertex with only two edges in the middle of a bevelled edge: the bevel runs through.
TEST(BevelCases, B8_collinear_vertex_two_edges)
{
    Shape shape;
    shape.points = {{0, 0, 0}, {2, 0, 0}, {2, 2, 0}, {0, 2, 0}, {0, 0, 2}, {2, 0, 2}, {2, 2, 2}, {0, 2, 2}, {1, 0, 2}};
    shape.add({0, 1, 5, 8, 4}, "s0");
    shape.add({1, 2, 6, 5}, "s1");
    shape.add({2, 3, 7, 6}, "s2");
    shape.add({3, 0, 4, 7}, "s3");
    shape.add({4, 8, 5, 6, 7}, "top");
    shape.add({3, 2, 1, 0}, "bottom");
    const Edge_set edges = edges_between(shape, "top", "");
    EXPECT_EQ(edges.size(), 5u);
    const Case_run run = bevel(shape, edges, slide);
    EXPECT_EQ(run.report.beveled_edges, 5u);
    expect_sound(run, Convexity::convex);
    EXPECT_NEAR(volume(run.result), rim_bevel_volume(rectangle(2.0, 2.0), 2.0, 0.25), 1e-4);
}

// B9. A bevel that ends in the middle of a straight crease (one half of a split top edge): sound and inside the source.
TEST(BevelCases, B9_bevel_ends_mid_crease)
{
    Shape shape;
    shape.points = {
        {0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {2, 2, 0}, {1, 2, 0}, {0, 2, 0},
        {0, 0, 2}, {1, 0, 2}, {2, 0, 2}, {2, 2, 2}, {1, 2, 2}, {0, 2, 2}
    };
    shape.add({0, 1, 7, 6}, "s0");  shape.add({1, 2, 8, 7}, "s0");
    shape.add({2, 3, 9, 8}, "s1");
    shape.add({3, 4, 10, 9}, "s2"); shape.add({4, 5, 11, 10}, "s2");
    shape.add({5, 0, 6, 11}, "s3");
    shape.add({6, 7, 10, 11}, "top");   shape.add({7, 8, 9, 10}, "top");
    shape.add({5, 4, 1, 0}, "bottom");  shape.add({4, 3, 2, 1}, "bottom");
    const Case_run run = bevel(shape, {key(6, 7)}, slide);
    expect_sound(run, Convexity::not_convex);
    EXPECT_NONE(check_inside_convex(run.result, run.source));
}

// B11. Two tags in one flat top (a box whose top is two rectangles, `foot`
// and `leg`): the rim bevel is the one of A2, and each piece keeps its tag.
TEST(BevelCases, B11_two_tags_across_a_flat_edge)
{
    Shape shape;
    shape.points = {
        {0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {2, 2, 0}, {1, 2, 0}, {0, 2, 0},
        {0, 0, 2}, {1, 0, 2}, {2, 0, 2}, {2, 2, 2}, {1, 2, 2}, {0, 2, 2}
    };
    shape.add({0, 1, 2, 8, 7, 6}, "s0");
    shape.add({2, 3, 9, 8}, "s1");
    shape.add({3, 4, 5, 11, 10, 9}, "s2");
    shape.add({5, 0, 6, 11}, "s3");
    shape.add({6, 7, 10, 11}, "foot");  shape.add({7, 8, 9, 10}, "leg");
    shape.add({5, 4, 3, 2, 1, 0}, "bottom");
    Edge_set edges = edges_between(shape, "foot", "");
    edges.merge(edges_between(shape, "leg", ""));
    EXPECT_EQ(edges.size(), 6u);
    for (const Bevel_edges_options& options : {slide, no_slide}) {
        const Case_run run = bevel(shape, edges, options);
        EXPECT_EQ(run.report.beveled_edges, 6u);
        expect_sound(run, Convexity::convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.25));
        EXPECT_NEAR(volume(run.result), rim_bevel_volume(rectangle(2.0, 2.0), 2.0, 0.25), 1e-4);
        double foot = 0.0;
        double leg  = 0.0;
        for (std::size_t f = 0; f < run.result.facets.size(); ++f) {
            const double facet_area = 0.5 * GEO::length(newell(run.result, run.result.facets[f]));
            foot += run.result.tags[f].contains("foot") ? facet_area : 0.0;
            leg  += run.result.tags[f].contains("leg")  ? facet_area : 0.0;
        }
        EXPECT_NEAR(foot, 0.75 * 1.5, 1e-4);
        EXPECT_NEAR(leg,  0.75 * 1.5, 1e-4);
    }
}

// B12. A box whose faces are grids of 0.5: rim, uprights and all edges give the solids of the plain box.
[[nodiscard]] auto make_box_of_grids() -> Shape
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

void expect_box_of_grids(const std::vector<float>& amounts)
{
    const Shape    shape   = make_box_of_grids();
    const Outline  outline = rectangle(2.0, 2.0);
    const Edge_set rim     = edges_between(shape, "top", "");
    const Edge_set all     = edges_between(shape, "", "");
    Edge_set       up      = edges_between(shape, "s", "s");
    EXPECT_EQ(rim.size(), 16u);
    EXPECT_EQ(up.size(),  16u);
    EXPECT_EQ(all.size(), 48u);
    for (const float amount : amounts) {
        SCOPED_TRACE(amount);
        for (const Bevel_edges_options& options : {with_amount(slide, amount), with_amount(no_slide, amount)}) {
            SCOPED_TRACE(options.loop_slide ? "slide" : "no slide");
            const Case_run of_rim = bevel(shape, rim, options);
            { SCOPED_TRACE("rim"); expect_sound(of_rim, Convexity::convex); }
            EXPECT_NONE(check_offset(of_rim.result, of_rim.report, of_rim.source, rim, amount));
            EXPECT_NEAR(volume(of_rim.result), rim_bevel_volume(outline, 2.0, amount), 1e-4);
            const Case_run of_up = bevel(shape, up, options);
            { SCOPED_TRACE("uprights"); expect_sound(of_up, Convexity::convex); }
            EXPECT_NEAR(volume(of_up.result), (area(outline) - corner_cut_area(outline, amount)) * 2.0, 1e-4);
            const Case_run of_all = bevel(shape, all, options);
            { SCOPED_TRACE("all"); expect_sound(of_all, Convexity::convex); }
            EXPECT_NONE(check_offset(of_all.result, of_all.report, of_all.source, all, amount));
        }
    }
}

TEST(BevelCases, B12_box_of_grids)
{
    expect_box_of_grids({0.1f, 0.3f});
}

// B13. The same with an amount past the first grid line (0.5): still the solid of the plain box (plan, section 6).
TEST(BevelCases, DISABLED_B13_box_of_grids_past_a_grid_line)
{
    expect_box_of_grids({0.6f});
}

// What the same gives without events: the limit is the grid line, and a clamped bevel is the plain box's at 0.5.
TEST(BevelCases, B13_limit_of_box_of_grids)
{
    const Shape   shape   = make_box_of_grids();
    const Outline outline = rectangle(2.0, 2.0);
    for (const Bevel_edges_options& options : {clamped(slide, 0.6f), clamped(no_slide, 0.6f), clamped(slide, 0.5f)}) {
        SCOPED_TRACE(options.loop_slide ? "slide" : "no slide");
        const Case_run of_rim = bevel(shape, edges_between(shape, "top", ""), options);
        expect_edge_limit(of_rim, 0.5, 0.5);
        EXPECT_EQ(of_rim.report.amount_used, of_rim.report.amount_limit);
        expect_sound(of_rim, Convexity::convex);
        EXPECT_NEAR(volume(of_rim.result), rim_bevel_volume(outline, 2.0, 0.5), 1e-4);
        const Case_run of_up = bevel(shape, edges_between(shape, "s", "s"), options);
        expect_edge_limit(of_up, 0.5, 0.5);
        expect_sound(of_up, Convexity::convex);
        EXPECT_NEAR(volume(of_up.result), (area(outline) - corner_cut_area(outline, 0.5)) * 2.0, 1e-4);
    }
}

// B10. The end of B9 at a vertex with two edges only (n-gon faces); plan, decision 4.
TEST(BevelCases, B10_bevel_ends_mid_crease_two_edges)
{
    Shape shape;
    shape.points = {{0, 0, 0}, {2, 0, 0}, {2, 2, 0}, {0, 2, 0}, {0, 0, 2}, {2, 0, 2}, {2, 2, 2}, {0, 2, 2}, {1, 0, 2}};
    shape.add({0, 1, 5, 8, 4}, "s0");
    shape.add({1, 2, 6, 5}, "s1");
    shape.add({2, 3, 7, 6}, "s2");
    shape.add({3, 0, 4, 7}, "s3");
    shape.add({4, 8, 5, 6, 7}, "top");
    shape.add({3, 2, 1, 0}, "bottom");
    const Case_run run = bevel(shape, {key(4, 8)}, slide);
    EXPECT_EQ(run.report.beveled_edges, 1u);
    expect_sound(run, Convexity::not_convex);
    EXPECT_NONE(check_inside_convex(run.result, run.source));
    EXPECT_LT(volume(run.result), volume(run.source) - 1e-3);
}

// B14. B8 for every option: a rim edge and an upright of the box with one and two vertices of two edges. Solid of the plain box.
TEST(BevelCases, B14_two_edge_vertices_all_options)
{
    const Shape plain = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    Shape       shape = plain;
    const int   on_rim     = split_edge(shape, 4, 5);
    const int   on_upright = split_edge(shape, 1, 5, 2);
    Edge_set plain_edges = top_rim(4);
    plain_edges.merge(uprights(4));
    Edge_set edges = plain_edges;
    edges.erase(key(4, 5));
    edges.erase(key(1, 5));
    edges.merge(Edge_set{key(4, on_rim), key(on_rim, 5), key(1, on_upright), key(on_upright, on_upright + 1), key(on_upright + 1, 5)});
    for (const Bevel_offset_type type : {Bevel_offset_type::offset, Bevel_offset_type::width}) {
        for (const bool loop_slide : {true, false}) {
            for (const int segments : {1, 3, 4}) {
                for (const float profile : {0.0f, 0.5f}) {
                    SCOPED_TRACE(std::to_string(static_cast<int>(type)) + " slide " + std::to_string(loop_slide) + " segments " + std::to_string(segments) + " profile " + std::to_string(profile));
                    const Bevel_edges_options options{.offset_type = type, .amount = 0.25f, .loop_slide = loop_slide, .segments = segments, .profile = profile};
                    const Case_run run       = bevel(shape, edges, options);
                    const Case_run reference = bevel(plain, plain_edges, options);
                    EXPECT_EQ(run.report.beveled_edges, edges.size());
                    expect_sound(run, Convexity::convex);
                    EXPECT_NEAR(volume(run.result), volume(reference.result), 1e-4);
                    EXPECT_EQ(run.report.edge_facets.size(), reference.report.edge_facets.size() + (3u * static_cast<std::size_t>(segments)));
                    EXPECT_EQ(run.report.vertex_facets.size(), reference.report.vertex_facets.size());
                    if (segments == 1) {
                        EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, (type == Bevel_offset_type::offset) ? 0.25 : (0.25 / std::numbers::sqrt2)));
                    }
                }
            }
        }
    }
}

// B15. B10 for every option, at a convex and at a concave crease (the upright at the reflex corner of the L).
TEST(BevelCases, B15_bevel_ends_at_two_edge_vertex_all_options)
{
    Shape     box       = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const int box_mid   = split_edge(box, 1, 5);
    Shape     l_prism   = make_prism(l_outline(), 1.0, Caps::ngon);
    const int l_mid     = split_edge(l_prism, 3, 9);
    const std::vector<std::pair<Shape, Edge_set>> cases = {{box, {key(1, box_mid)}}, {l_prism, {key(3, l_mid)}}};
    for (std::size_t i = 0; i < cases.size(); ++i) {
        for (const Bevel_offset_type type : {Bevel_offset_type::offset, Bevel_offset_type::width}) {
            for (const int segments : {1, 2, 3}) {
                for (const float profile : {0.0f, 0.5f}) {
                    SCOPED_TRACE(std::to_string(i) + " type " + std::to_string(static_cast<int>(type)) + " segments " + std::to_string(segments) + " profile " + std::to_string(profile));
                    const Case_run run = bevel(cases[i].first, cases[i].second, Bevel_edges_options{.offset_type = type, .amount = 0.1f, .segments = segments, .profile = profile});
                    EXPECT_EQ(run.report.beveled_edges, 1u);
                    expect_sound(run, Convexity::not_convex);
                    if (i == 0) {
                        EXPECT_NONE(check_inside_convex(run.result, run.source));
                        EXPECT_LT(volume(run.result), volume(run.source) - 1e-4);
                    } else {
                        EXPECT_GT(volume(run.result), volume(run.source) + 1e-4);
                    }
                }
            }
        }
    }
}

// B16. B9 with segments: the end is sound for a profile too.
TEST(BevelCases, B16_bevel_ends_mid_crease_segments)
{
    Shape shape;
    shape.points = {
        {0, 0, 0}, {1, 0, 0}, {2, 0, 0}, {2, 2, 0}, {1, 2, 0}, {0, 2, 0},
        {0, 0, 2}, {1, 0, 2}, {2, 0, 2}, {2, 2, 2}, {1, 2, 2}, {0, 2, 2}
    };
    shape.add({0, 1, 7, 6}, "s0");  shape.add({1, 2, 8, 7}, "s0");
    shape.add({2, 3, 9, 8}, "s1");
    shape.add({3, 4, 10, 9}, "s2"); shape.add({4, 5, 11, 10}, "s2");
    shape.add({5, 0, 6, 11}, "s3");
    shape.add({6, 7, 10, 11}, "top");   shape.add({7, 8, 9, 10}, "top");
    shape.add({5, 4, 1, 0}, "bottom");  shape.add({4, 3, 2, 1}, "bottom");
    for (const int segments : {2, 3}) {
        for (const float profile : {0.0f, 0.5f}) {
            SCOPED_TRACE(std::to_string(segments) + " segments, profile " + std::to_string(profile));
            const Case_run run = bevel(shape, {key(6, 7)}, Bevel_edges_options{.amount = 0.25f, .segments = segments, .profile = profile});
            expect_sound(run, Convexity::not_convex);
            EXPECT_NONE(check_inside_convex(run.result, run.source));
        }
    }
}

// B17. Every edge of a prism with a vertex of two edges: rim, uprights and both give the solid of the plain prism,
// and each half alone ends soundly.
TEST(BevelCases, B17_every_edge_split)
{
    for (const Outline& outline : {rectangle(2.0, 2.0), regular(6, 1.0), l_outline()}) {
        const int   n     = static_cast<int>(outline.size());
        const Shape plain = make_prism(outline, 1.0, Caps::ngon);
        Shape       shape = plain;
        std::map<std::pair<GEO::index_t, GEO::index_t>, int> middle;
        Edge_set all = top_rim(n);
        all.merge(uprights(n));
        for (int i = 0; i < n; ++i) {
            all.insert(key(i, (i + 1) % n));
        }
        for (const std::pair<GEO::index_t, GEO::index_t>& edge : all) {
            middle[edge] = split_edge(shape, static_cast<int>(edge.first), static_cast<int>(edge.second));
        }
        const auto halves = [&middle](const Edge_set& edges) -> Edge_set {
            Edge_set result;
            for (const std::pair<GEO::index_t, GEO::index_t>& edge : edges) {
                result.insert(key(static_cast<int>(edge.first), middle.at(edge)));
                result.insert(key(middle.at(edge), static_cast<int>(edge.second)));
            }
            return result;
        };
        Edge_set both = top_rim(n);
        both.merge(uprights(n));
        for (const Edge_set& edges : {top_rim(n), uprights(n), both}) {
            for (const Bevel_edges_options& options : {with_amount(slide, 0.1f), with_amount(no_slide, 0.1f), Bevel_edges_options{.amount = 0.1f, .segments = 3}}) {
                SCOPED_TRACE(std::to_string(n) + " sides, " + std::to_string(edges.size()) + " edges, segments " + std::to_string(options.segments));
                const Case_run run       = bevel(shape, halves(edges), options);
                const Case_run reference = bevel(plain, edges, options);
                EXPECT_EQ(run.report.beveled_edges, 2u * edges.size());
                expect_sound(run, Convexity::not_convex);
                EXPECT_NEAR(volume(run.result), volume(reference.result), 1e-4);
            }
        }
        for (const std::pair<GEO::index_t, GEO::index_t>& half : halves(both)) {
            for (const int segments : {1, 3}) {
                SCOPED_TRACE(std::to_string(n) + " sides, half " + std::to_string(half.first) + " " + std::to_string(half.second) + " segments " + std::to_string(segments));
                const Case_run run = bevel(shape, {half}, Bevel_edges_options{.amount = 0.1f, .segments = segments});
                EXPECT_EQ(run.report.beveled_edges, 1u);
                expect_sound(run, Convexity::not_convex);
            }
        }
    }
}

// ============================================================ C: corners

// C1. A pyramid: 1, 2 adjacent, 2 opposite, 3 and 4 of the 4 edges at the apex. Faces stay planar with loop slide.
TEST(BevelCases, C1_pyramid_apex_edge_counts)
{
    Shape shape;
    shape.points = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}, {0, 0, 1.5}};
    for (int i = 0; i < 4; ++i) {
        shape.add({i, (i + 1) % 4, 4}, "s" + std::to_string(i));
    }
    shape.add({3, 2, 1, 0}, "bottom");
    const std::vector<Edge_set> selections = {
        {key(0, 4)},
        {key(0, 4), key(1, 4)},
        {key(0, 4), key(2, 4)},
        {key(0, 4), key(1, 4), key(2, 4)},
        {key(0, 4), key(1, 4), key(2, 4), key(3, 4)}
    };
    for (const Edge_set& edges : selections) {
        SCOPED_TRACE(edges.size());
        const Case_run run = bevel(shape, edges, planar(slide, 0.1f));
        EXPECT_EQ(run.report.beveled_edges, edges.size());
        expect_sound(run, Convexity::convex);
    }
}

// C2. Two rim edges at a frustum corner whose sides slope differently. With loop slide the source faces stay
// planar and the widths give; without it widths and planes are kept (plan, decision 3).
TEST(BevelCases, C2_frustum_corner_two_edges)
{
    Shape shape;
    shape.points = {{-2, -1, 0}, {2, -1, 0}, {2, 1, 0}, {-2, 1, 0}, {-1, -0.5, 1}, {1, -0.5, 1}, {1, 0.5, 1}, {-1, 0.5, 1}};
    for (int i = 0; i < 4; ++i) {
        shape.add({i, (i + 1) % 4, 4 + ((i + 1) % 4), 4 + i}, "s" + std::to_string(i));
    }
    shape.add({4, 5, 6, 7}, "top");
    shape.add({3, 2, 1, 0}, "bottom");
    const Edge_set edges = {key(4, 5), key(5, 6)};
    const Case_run with_slide = bevel(shape, edges, planar(slide, 0.1f));
    expect_sound(with_slide, Convexity::convex, Planarity::not_required); // the bevel facets twist
    const Case_run without = bevel(shape, edges, planar(no_slide, 0.1f));
    expect_sound(without, Convexity::convex);
    EXPECT_NONE(check_offset(without.result, without.report, without.source, edges, 0.1));
}

// C3. All edges of a tetrahedron (sharp, 70.5 degrees) and of a nearly flat
// roof (a 4 degree fold).
TEST(BevelCases, C3_sharp_and_nearly_flat_angles)
{
    Shape tetrahedron;
    tetrahedron.points = {{1, 1, 1}, {1, -1, -1}, {-1, 1, -1}, {-1, -1, 1}};
    tetrahedron.add({0, 1, 2}, "s0"); tetrahedron.add({0, 3, 1}, "s1"); tetrahedron.add({0, 2, 3}, "s2"); tetrahedron.add({1, 3, 2}, "s3");
    for (const Bevel_offset_type type : {Bevel_offset_type::offset, Bevel_offset_type::width}) {
        const Edge_set all = {key(0, 1), key(0, 2), key(0, 3), key(1, 2), key(1, 3), key(2, 3)};
        const Case_run run = bevel(tetrahedron, all, Bevel_edges_options{.offset_type = type, .amount = 0.2f});
        EXPECT_EQ(run.report.beveled_edges, 6u);
        expect_sound(run, Convexity::convex);
    }
    // A box whose top is a roof with a ridge 0.035 high (a fold of 4 degrees).
    Shape roof;
    roof.points = {{0, 0, 0}, {2, 0, 0}, {2, 2, 0}, {0, 2, 0}, {0, 0, 1}, {2, 0, 1}, {2, 2, 1}, {0, 2, 1}, {1, 0, 1.035}, {1, 2, 1.035}};
    roof.add({0, 1, 5, 8, 4}, "s0"); roof.add({1, 2, 6, 5}, "s1"); roof.add({2, 3, 7, 9, 6}, "s2"); roof.add({3, 0, 4, 7}, "s3");
    roof.add({4, 8, 9, 7}, "roof0"); roof.add({8, 5, 6, 9}, "roof1"); roof.add({3, 2, 1, 0}, "bottom");
    for (const Bevel_offset_type type : {Bevel_offset_type::offset, Bevel_offset_type::width}) {
        const Case_run run = bevel(roof, {key(8, 9)}, Bevel_edges_options{.offset_type = type, .amount = 0.2f});
        EXPECT_EQ(run.report.beveled_edges, 1u);
        expect_sound(run, Convexity::convex);
    }
}

// C6. Rim edges of the L prism that end at the reflex vertex: the bevel ends in the plane of the next side.
TEST(BevelCases, C6_l_prism_rim_ends_at_reflex_vertex)
{
    for (const Edge_set& edges : {Edge_set{key(8, 9)}, Edge_set{key(8, 9), key(9, 10)}, Edge_set{key(9, 10), key(10, 11)}}) {
        SCOPED_TRACE(edges.size());
        const Case_run run = bevel(make_prism(l_outline(), 1.0, Caps::ngon), edges, with_amount(slide, 0.1f));
        EXPECT_EQ(run.report.beveled_edges, edges.size());
        expect_sound(run, Convexity::not_convex);
        EXPECT_NONE(check_inside_convex(run.result, make_prism(rectangle(2.0, 2.0), 1.0, Caps::ngon)));
    }
}

// C11. C6 with segments: the next side gains the end of the groove, between the profile and its own plane.
TEST(BevelCases, C11_segments_end_at_reflex_vertex)
{
    for (const int segments : {2, 6}) {
        for (const float profile : {0.0f, 0.5f}) {
            SCOPED_TRACE(std::to_string(segments) + " segments, profile " + std::to_string(profile));
            const Case_run run = bevel(make_prism(l_outline(), 1.0, Caps::ngon), {key(8, 9)}, Bevel_edges_options{.amount = 0.1f, .segments = segments, .profile = profile});
            EXPECT_EQ(run.report.beveled_edges, 1u);
            EXPECT_NONE(check_closed(run.result));
            EXPECT_NONE(check_facets(run.result));
        }
    }
}

// C12. A rim edge and the upright at the reflex vertex of the L: the other rim edge is between them, and the two
// offset lines reach its line on opposite sides of the vertex.
TEST(BevelCases, C12_rim_and_upright_at_reflex_vertex)
{
    for (const Bevel_edges_options& options : {planar(slide, 0.1f), planar(no_slide, 0.1f)}) {
        SCOPED_TRACE(options.loop_slide ? "slide" : "no slide");
        const Edge_set edges = {key(8, 9), key(3, 9)};
        const Case_run run   = bevel(make_prism(l_outline(), 1.0, Caps::ngon), edges, options);
        EXPECT_EQ(run.report.beveled_edges, 2u);
        expect_sound(run, Convexity::not_convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.1));
    }
}

// C7. Rim and uprights of the L prism in one bevel: three bevelled edges at
// the reflex vertex, the upright concave and the two rims convex.
TEST(BevelCases, C7_l_prism_rim_and_uprights)
{
    Edge_set edges = uprights(6);
    edges.merge(top_rim(6));
    for (const Caps caps : {Caps::ngon, Caps::fan}) {
        SCOPED_TRACE(static_cast<int>(caps));
        const Case_run run = bevel(make_prism(l_outline(), 1.0, caps), edges, with_amount(slide, 0.1f));
        EXPECT_EQ(run.report.beveled_edges, 12u);
        expect_sound(run, Convexity::not_convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.1));
    }
}

// C8. A blade: the uprights of a thin triangle (7 degrees at one corner), offset and width (clamped at 5 amounts).
TEST(BevelCases, C8_very_sharp_edge)
{
    const Outline outline{{0.0, 0.0}, {4.0, 0.0}, {0.0, 0.5}};
    for (const Bevel_offset_type type : {Bevel_offset_type::offset, Bevel_offset_type::width}) {
        SCOPED_TRACE(static_cast<int>(type));
        const Case_run run = bevel(make_prism(outline, 1.0, Caps::ngon), uprights(3), Bevel_edges_options{.offset_type = type, .amount = 0.05f});
        EXPECT_EQ(run.report.beveled_edges, 3u);
        expect_sound(run, Convexity::convex);
    }
}

// C13. The sharp upright of the blade and one rim edge at its top, three segments, slide. The two offset lines reach the
// other rim edge at 1 and 8 amounts from the vertex: one vertex at 4.5 makes a strip that crosses itself at any amount, so
// with Bevel_between::planar slide gives way to the corner of C14.
TEST(BevelCases, C13_blade_upright_and_rim_with_segments)
{
    const Outline  outline{{0.0, 0.0}, {4.0, 0.0}, {0.0, 0.5}};
    const Case_run run = bevel(make_prism(outline, 1.0, Caps::ngon), {key(1, 4), key(3, 4)}, planar(Bevel_edges_options{.loop_slide = true, .segments = 3}, 0.005f));
    expect_sound(run, Convexity::not_convex, Planarity::not_required);
}

// C14. The same without slide, with the corners that keep the planes: the bevel of the rim cuts the end of the upright's.
TEST(BevelCases, C14_blade_upright_and_rim_planar)
{
    const Outline outline{{0.0, 0.0}, {4.0, 0.0}, {0.0, 0.5}};
    for (const int segments : {1, 2, 3}) {
        SCOPED_TRACE(segments);
        const Edge_set edges = {key(1, 4), key(3, 4)};
        Bevel_edges_options options = planar(no_slide, 0.005f);
        options.segments = segments;
        const Case_run run = bevel(make_prism(outline, 1.0, Caps::ngon), edges, options);
        EXPECT_EQ(run.report.beveled_edges, 2u);
        expect_sound(run, (segments == 1) ? Convexity::convex : Convexity::not_convex, (segments == 1) ? Planarity::required : Planarity::not_required);
        if (segments == 1) {
            EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.005));
        }
    }
}

// C15. The pyramid of C1 with segments: the new vertices on the edges between, and the profiles that end at them.
TEST(BevelCases, C15_pyramid_apex_segments)
{
    Shape shape;
    shape.points = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}, {0, 0, 1.5}};
    for (int i = 0; i < 4; ++i) {
        shape.add({i, (i + 1) % 4, 4}, "s" + std::to_string(i));
    }
    shape.add({3, 2, 1, 0}, "bottom");
    const std::vector<Edge_set> selections = {
        {key(0, 4)},
        {key(0, 4), key(1, 4)},
        {key(0, 4), key(2, 4)},
        {key(0, 4), key(1, 4), key(2, 4)},
        {key(0, 4), key(1, 4), key(2, 4), key(3, 4)}
    };
    for (const Edge_set& edges : selections) {
        for (const int segments : {2, 3}) {
            for (const float profile : {0.0f, 0.5f}) {
                SCOPED_TRACE(std::to_string(edges.size()) + " edges, " + std::to_string(segments) + " segments, profile " + std::to_string(profile));
                Bevel_edges_options options = planar(no_slide, 0.1f);
                options.segments = segments;
                options.profile  = profile;
                const Case_run run = bevel(shape, edges, options);
                EXPECT_EQ(run.report.beveled_edges, edges.size());
                expect_sound(run, Convexity::not_convex, Planarity::not_required);
            }
        }
    }
}

// C16. The frustum of C2, every way: all of the top rim, faces of triangles, turned inside out, the limit, and amount 0.
TEST(BevelCases, C16_frustum_planar_corners)
{
    Shape shape;
    shape.points = {{-2, -1, 0}, {2, -1, 0}, {2, 1, 0}, {-2, 1, 0}, {-1, -0.5, 1}, {1, -0.5, 1}, {1, 0.5, 1}, {-1, 0.5, 1}};
    for (int i = 0; i < 4; ++i) {
        shape.add({i, (i + 1) % 4, 4 + ((i + 1) % 4), 4 + i}, "s" + std::to_string(i));
    }
    shape.add({4, 5, 6, 7}, "top");
    shape.add({3, 2, 1, 0}, "bottom");
    Shape triangles;
    triangles.points = shape.points;
    Shape inside_out;
    inside_out.points = shape.points;
    for (std::size_t f = 0; f < shape.facets.size(); ++f) {
        const std::vector<int>& facet = shape.facets[f];
        triangles.add({facet[1], facet[2], facet[3]}, *shape.tags[f].begin());
        triangles.add({facet[1], facet[3], facet[0]}, *shape.tags[f].begin());
        inside_out.add({facet[3], facet[2], facet[1], facet[0]}, *shape.tags[f].begin());
    }
    const Edge_set rim = {key(4, 5), key(5, 6), key(6, 7), key(7, 4)};
    const Case_run whole = bevel(shape, rim, planar(no_slide, 0.1f));
    EXPECT_EQ(whole.report.beveled_edges, 4u);
    expect_sound(whole, Convexity::convex);
    EXPECT_NONE(check_offset(whole.result, whole.report, whole.source, rim, 0.1));
    // The top is the rectangle 0.1 inside of its rim, and each corner has the triangle of the deeper bevel.
    EXPECT_EQ(whole.report.vertex_facets.size(), 4u);
    EXPECT_EQ(whole.result.facets.size(), 6u + 4u + 4u);
    EXPECT_NONE(check_vertex_facets_in_bevel_planes(whole.result, whole.report));

    const Case_run parts = bevel(triangles, rim, planar(no_slide, 0.1f));
    expect_sound(parts, Convexity::convex);
    EXPECT_NEAR(volume(parts.result), volume(whole.result), 1e-6);

    const Case_run hollow = bevel(inside_out, rim, planar(no_slide, 0.1f));
    expect_sound(hollow, Convexity::not_convex);
    EXPECT_NONE(check_offset(hollow.result, hollow.report, hollow.source, rim, 0.1));
    EXPECT_NEAR(volume(hollow.result), -volume(whole.result), 1e-6);

    // The sharpness of a sloped edge stays on what is left of it: from the new vertex on it down to its lower end.
    {
        const std::unique_ptr<Geometry> creased = to_geometry(shape);
        creased->set_edge_sharpness(1, 5, 3.0f);
        Geometry result{"bevel"};
        erhe::geometry::operation::bevel_edges(*creased, result, rim, planar(no_slide, 0.1f));
        const GEO::Mesh& mesh  = result.get_mesh();
        int              count = 0;
        for (const GEO::index_t edge : mesh.edges) {
            if (!result.get_attributes().edge_sharpness.has(edge) || !(result.get_attributes().edge_sharpness.get(edge) > 0.0f)) {
                continue;
            }
            ++count;
            EXPECT_EQ(result.get_attributes().edge_sharpness.get(edge), 3.0f);
            const GEO::vec3f p      = erhe::geometry::get_pointf(mesh.vertices, mesh.edges.vertex(edge, 0));
            const GEO::vec3f q      = erhe::geometry::get_pointf(mesh.vertices, mesh.edges.vertex(edge, 1));
            const Vec3       lower  = shape.points[1];
            const Vec3       upper  = shape.points[5];
            const double     length = GEO::length(Vec3{p.x, p.y, p.z} - Vec3{q.x, q.y, q.z});
            EXPECT_LT(std::min(GEO::length(Vec3{p.x, p.y, p.z} - lower), GEO::length(Vec3{q.x, q.y, q.z} - lower)), eps);
            EXPECT_LT(distance_to_line(Vec3{p.x, p.y, p.z}, lower, upper) + distance_to_line(Vec3{q.x, q.y, q.z}, lower, upper), eps);
            EXPECT_NEAR(length, GEO::length(upper - lower) - (0.1 * 1.5 / std::sqrt(1.25)), eps); // the deeper bevel: of the rim along x
        }
        EXPECT_EQ(count, 1);
    }

    for (const Bevel_edges_options& options : {planar(no_slide, 0.0f), planar(slide, 0.0f)}) {
        for (const int segments : {1, 3}) {
            SCOPED_TRACE(std::string{options.loop_slide ? "slide, " : "no slide, "} + std::to_string(segments) + " segments");
            Bevel_edges_options with_segments = options;
            with_segments.segments = segments;
            for (const Shape* const source : {&shape, &triangles}) {
                const std::unique_ptr<Geometry>      geometry = to_geometry(*source);
                const bevel_limit_test::Limit_check check    = bevel_limit_test::check_limit(*geometry, rim, with_segments);
                ASSERT_TRUE(check.has_limit);
                EXPECT_EQ(check.problem, std::string{});
                EXPECT_FALSE(check.is_careful);
            }
            const Case_run zero = bevel(shape, rim, with_segments);
            with_segments.amount = 0.05f;
            const Case_run some = bevel(shape, rim, with_segments);
            ASSERT_EQ(zero.result.facets, some.result.facets);
            ASSERT_EQ(zero.report.boundary_vertices, some.report.boundary_vertices);
            for (std::size_t k = 0; k < zero.report.boundary_vertices.size(); ++k) {
                const GEO::vec3f d        = zero.report.boundary_directions[k];
                const Vec3       expected = zero.result.points[zero.report.boundary_vertices[k]] + (0.05 * Vec3{d.x, d.y, d.z});
                EXPECT_LT(GEO::length(some.result.points[some.report.boundary_vertices[k]] - expected), 1e-5);
            }
        }
    }
}

// C18. A hole whose walls slope, each by its own angle: its rim edges are convex and the edge between two walls concave.
// There the bevel that reaches less far down that edge cuts the end of the other one: the wall of the deeper bevel keeps
// the piece above it.
TEST(BevelCases, C18_rim_of_a_hole_with_sloped_walls)
{
    Shape source = make_ring_prism(rectangle(4.0, 4.0), Outline{{1.0, 1.5}, {3.0, 1.5}, {3.0, 2.5}, {1.0, 2.5}}, 1.0);
    for (int i = 8; i < 12; ++i) { // the lower end of the hole, scaled about a point beside its middle
        const Vec3 center{1.7, 2.1, 0.0};
        source.points[i] = center + (0.6 * (source.points[i] - center));
    }
    Edge_set edges;
    for (int i = 0; i < 4; ++i) {
        edges.insert(key(12 + i, 12 + ((i + 1) % 4)));
    }
    const Case_run run = bevel(source, edges, planar(no_slide, 0.1f));
    EXPECT_EQ(run.report.beveled_edges, 4u);
    expect_sound(run, Convexity::not_convex);
    EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.1));
    EXPECT_EQ(run.report.vertex_facets.size(), 4u);
    EXPECT_NONE(check_vertex_facets_in_bevel_planes(run.result, run.report));
    EXPECT_LT(volume(run.result), volume(run.source));
    const std::unique_ptr<Geometry>      geometry = to_geometry(source);
    const bevel_limit_test::Limit_check check    = bevel_limit_test::check_limit(*geometry, edges, planar(no_slide, 0.0f));
    ASSERT_TRUE(check.has_limit);
    EXPECT_EQ(check.problem, std::string{});
}

// The corners of the vertex facets that are on no edge facet, so on an edge that no offset line reaches: in the planes of
// the edge facets at their vertex facet.
[[nodiscard]] auto check_inner_corners_in_bevel_planes(const Shape& result, const Bevel_edges_result& report) -> Problems
{
    Problems      problems;
    std::set<int> on_edge_facets;
    for (const GEO::index_t e : report.edge_facets) {
        on_edge_facets.insert(result.facets[e].begin(), result.facets[e].end());
    }
    for (const GEO::index_t f : report.vertex_facets) {
        const std::vector<int>& facet = result.facets[f];
        for (const int corner : facet) {
            if (on_edge_facets.contains(corner)) {
                continue;
            }
            for (const GEO::index_t e : report.edge_facets) {
                const std::vector<int>& edge_facet = result.facets[e];
                const bool              is_beside  = std::any_of(edge_facet.begin(), edge_facet.end(), [&facet](const int v) { return std::find(facet.begin(), facet.end(), v) != facet.end(); });
                const double            off        = GEO::dot(unit(newell(result, edge_facet)), result.points[corner] - result.points[edge_facet[0]]);
                if (is_beside && (std::abs(off) > eps)) {
                    problems.push_back(describe(result, f) + ": vertex " + std::to_string(corner) + " is " + std::to_string(off) + " off the plane of an edge facet");
                }
            }
        }
    }
    return problems;
}

// C19. The sides of a hexagonal prism inset one by one and sunk, then its top rim: three edges between the two rim edges
// of a vertex. The vertex on the upright is where the two bevel planes cut it, not at the amount along it, and the vertex
// facet is two triangles in those planes.
TEST(BevelCases, C19_rim_after_inset_sides)
{
    const Shape                     prism_shape = make_prism(regular(6, 1.0), 1.0, Caps::ngon);
    const std::unique_ptr<Geometry> prism       = to_geometry(prism_shape);
    std::set<GEO::index_t>          sides;
    for (std::size_t f = 0; f < prism_shape.facets.size(); ++f) {
        if (has_tag_prefix(prism_shape.tags[f], "s")) {
            sides.insert(static_cast<GEO::index_t>(f));
        }
    }
    Geometry inset{"inset"};
    erhe::geometry::operation::inset_faces(*prism, inset, sides, {.thickness = 0.06f, .depth = -0.03f, .individual = true});
    inset.process({.flags = edge_flags});
    Shape source = to_shape(inset);
    ASSERT_EQ(source.facets.size(), 32u);
    const Edge_set rim = edges_between(source, "top", "");
    ASSERT_EQ(rim.size(), 6u);
    for (std::size_t f = 0; f < source.facets.size(); ++f) {
        if (!source.tags[f].contains("top")) {
            source.tags[f] = {"f" + std::to_string(f)}; // a plane each
        }
    }
    const Case_run run = bevel(source, rim, planar(no_slide, 0.04f));
    EXPECT_EQ(run.report.beveled_edges, 6u);
    EXPECT_NONE(check_closed(run.result));
    EXPECT_NONE(check_source_planes(run.result, run.source));
    EXPECT_NONE(check_offset(run.result, run.report, run.source, rim, 0.04));
    EXPECT_NONE(check_inner_corners_in_bevel_planes(run.result, run.report));
    EXPECT_NONE(check_facets(run.result));
    EXPECT_EQ(run.report.vertex_facets.size(), 12u);
    EXPECT_NONE(check_vertex_facets_in_bevel_planes(run.result, run.report));
}

// C20. One edge of a pyramid's apex: the plane of its bevel cuts the three other edges, and the vertex facet lies in it.
TEST(BevelCases, C20_bevel_ends_at_an_apex_in_its_plane)
{
    Shape shape;
    shape.points = {{-1, -1, 0}, {1, -1, 0}, {1, 1, 0}, {-1, 1, 0}, {0.2, 0.1, 1.5}};
    for (int i = 0; i < 4; ++i) {
        shape.add({i, (i + 1) % 4, 4}, "s" + std::to_string(i));
    }
    shape.add({3, 2, 1, 0}, "bottom");
    const Case_run run = bevel(shape, {key(0, 4)}, planar(no_slide, 0.1f));
    EXPECT_EQ(run.report.beveled_edges, 1u);
    expect_sound(run, Convexity::convex);
    ASSERT_EQ(run.report.vertex_facets.size(), 1u);
    ASSERT_EQ(run.report.edge_facets.size(), 1u);
    EXPECT_EQ(run.result.facets[run.report.vertex_facets.front()].size(), 3u);
    const Vec3 edge_normal   = unit(newell(run.result, run.result.facets[run.report.edge_facets.front()]));
    const Vec3 vertex_normal = unit(newell(run.result, run.result.facets[run.report.vertex_facets.front()]));
    EXPECT_GT(GEO::dot(edge_normal, vertex_normal), 0.999999);
}

// C17. A star as the base of a pyramid: every second edge at the apex is concave. With three of the six beveled the vertex
// facet has five corners, 0.018 out of one plane: it is divided into triangles.
TEST(BevelCases, C17_star_apex_vertex_facet)
{
    Shape star;
    star.points = {{-0.0702, 1.0517, 0}, {-0.3827, 0.2569, 0}, {-0.9451, -0.4470, 0}, {0.0478, -0.3753, 0}, {0.7564, -0.5025, 0}, {0.3315, 0.1827, 0}, {-0.1282, 0.0111, 0.7113}};
    for (int i = 0; i < 6; ++i) {
        star.add({i, (i + 1) % 6, 6}, "s" + std::to_string(i));
    }
    star.add({5, 4, 3, 2, 1, 0}, "base");
    const Case_run run = bevel(star, {key(0, 6), key(1, 6), key(3, 6)}, planar(no_slide, 0.05f));
    EXPECT_EQ(run.report.beveled_edges, 3u);
    expect_sound(run, Convexity::not_convex);
}

// C4. Triangulated faces everywhere (every face of a box is two triangles):
// rim, uprights and both. Same solids as A1, A2 and the all-edges bevel.
TEST(BevelCases, C4_triangulated_box)
{
    Shape shape;
    shape.points = {{0, 0, 0}, {2, 0, 0}, {2, 2, 0}, {0, 2, 0}, {0, 0, 2}, {2, 0, 2}, {2, 2, 2}, {0, 2, 2}};
    const auto add_quad = [&shape](const int a, const int b, const int c, const int d, const std::string& tag) {
        shape.add({a, b, c}, tag);
        shape.add({a, c, d}, tag);
    };
    add_quad(0, 1, 5, 4, "s0"); add_quad(1, 2, 6, 5, "s1"); add_quad(2, 3, 7, 6, "s2"); add_quad(3, 0, 4, 7, "s3");
    add_quad(4, 5, 6, 7, "top"); add_quad(3, 2, 1, 0, "bottom");
    const Outline outline = rectangle(2.0, 2.0);
    for (const Bevel_edges_options& options : {slide, no_slide}) {
        SCOPED_TRACE(options.loop_slide ? "slide" : "no slide");
        const Case_run rim = bevel(shape, top_rim(4), options);
        { SCOPED_TRACE("rim"); expect_sound(rim, Convexity::convex); }
        EXPECT_NONE(check_offset(rim.result, rim.report, rim.source, top_rim(4), 0.25));
        EXPECT_NEAR(volume(rim.result), rim_bevel_volume(outline, 2.0, 0.25), 1e-4);
        const Case_run up = bevel(shape, uprights(4), options);
        { SCOPED_TRACE("uprights"); expect_sound(up, Convexity::convex); }
        EXPECT_NONE(check_offset(up.result, up.report, up.source, uprights(4), 0.25));
        EXPECT_NEAR(volume(up.result), (area(outline) - corner_cut_area(outline, 0.25)) * 2.0, 1e-4);
        const Edge_set all = edges_between(shape, "", "");
        EXPECT_EQ(all.size(), 12u);
        const Case_run everything = bevel(shape, all, options);
        { SCOPED_TRACE("all"); expect_sound(everything, Convexity::convex); }
        EXPECT_NONE(check_offset(everything.result, everything.report, everything.source, all, 0.25));
    }
}

// C5. Concave caps divided into convex pieces: the L prism with its caps as
// two quads: a flat edge ends at the reflex vertex. Same solids as A5 and A6.
TEST(BevelCases, C5_l_prism_divided_caps)
{
    Shape shape = make_prism(l_outline(), 1.0, Caps::ngon);
    shape.facets.resize(6);
    shape.tags.resize(6);
    // Top: vertices 6 .. 11, the reflex one is 9; an extra vertex is not needed.
    shape.add({6, 7, 8, 9}, "top");  shape.add({6, 9, 10, 11}, "top");
    shape.add({3, 2, 1, 0}, "bottom"); shape.add({5, 4, 3, 0}, "bottom");
    const Outline outline = l_outline();
    const Case_run up = bevel(shape, uprights(6), with_amount(slide, 0.1f));
    expect_sound(up, Convexity::not_convex);
    EXPECT_NONE(check_convex_facets(up.result, "top")); // the flat edge goes to both ends of the chamfer
    EXPECT_NONE(check_convex_facets(up.result, "bottom"));
    EXPECT_NONE(check_offset(up.result, up.report, up.source, uprights(6), 0.1));
    EXPECT_NEAR(volume(up.result), (area(outline) - corner_cut_area(outline, 0.1)) * 1.0, 1e-4);
    for (const Bevel_edges_options& options : {with_amount(slide, 0.1f), with_amount(no_slide, 0.1f)}) {
        const Case_run rim = bevel(shape, top_rim(6), options);
        expect_sound(rim, Convexity::not_convex);
        EXPECT_NONE(check_offset(rim.result, rim.report, rim.source, top_rim(6), 0.1));
        const Case_run reference = bevel(make_prism(l_outline(), 1.0, Caps::ngon), top_rim(6), options);
        EXPECT_NEAR(volume(rim.result), volume(reference.result), 1e-4);
    }
}

// C9. The flat edges of a cap join two reflex vertices (a cross of three rectangles): uprights, rim and both.
TEST(BevelCases, C9_flat_edge_between_reflex_vertices)
{
    const Outline outline = cross_outline();
    const Shape   shape   = make_cross_prism();
    for (const int segments : {1, 3}) {
        SCOPED_TRACE(segments);
        const Case_run up = bevel(shape, uprights(12), Bevel_edges_options{.amount = 0.1f, .segments = segments});
        EXPECT_EQ(up.report.beveled_edges, 12u);
        expect_sound(up, Convexity::not_convex);
        EXPECT_NONE(check_convex_facets(up.result, "top"));
        EXPECT_NONE(check_convex_facets(up.result, "bottom"));
        if (segments == 1) {
            EXPECT_NONE(check_offset(up.result, up.report, up.source, uprights(12), 0.1));
            EXPECT_NEAR(volume(up.result), (area(outline) - corner_cut_area(outline, 0.1)) * 1.0, 1e-4);
        }
    }
    Edge_set all = uprights(12);
    all.merge(top_rim(12));
    for (const Edge_set& edges : {top_rim(12), all}) {
        SCOPED_TRACE(edges.size());
        const Case_run run       = bevel(shape, edges, with_amount(slide, 0.1f));
        const Case_run reference = bevel(make_prism(outline, 1.0, Caps::ngon), edges, with_amount(slide, 0.1f));
        EXPECT_EQ(run.report.beveled_edges, edges.size());
        expect_sound(run, Convexity::not_convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.1));
        EXPECT_NEAR(volume(run.result), volume(reference.result), 1e-4);
    }
}

// C10. Three flat edges end at the reflex vertex of the L (fan caps from it), two of them on the chamfer's line.
TEST(BevelCases, C10_flat_edges_at_reflex_vertex)
{
    const Outline outline = l_outline_from_reflex();
    const Shape   shape   = make_prism(outline, 1.0, Caps::fan);
    for (const int segments : {1, 3}) {
        SCOPED_TRACE(segments);
        const Case_run up = bevel(shape, uprights(6), Bevel_edges_options{.amount = 0.1f, .segments = segments});
        EXPECT_EQ(up.report.beveled_edges, 6u);
        expect_sound(up, Convexity::not_convex);
        EXPECT_NONE(check_convex_facets(up.result, "top"));
        EXPECT_NONE(check_convex_facets(up.result, "bottom"));
        if (segments == 1) {
            EXPECT_NEAR(volume(up.result), (area(outline) - corner_cut_area(outline, 0.1)) * 1.0, 1e-4);
        }
    }
    Edge_set all = uprights(6);
    all.merge(top_rim(6));
    for (const Edge_set& edges : {top_rim(6), all}) {
        SCOPED_TRACE(edges.size());
        const Case_run run       = bevel(shape, edges, with_amount(slide, 0.1f));
        const Case_run reference = bevel(make_prism(outline, 1.0, Caps::ngon), edges, with_amount(slide, 0.1f));
        expect_sound(run, Convexity::not_convex);
        EXPECT_NONE(check_offset(run.result, run.report, run.source, edges, 0.1));
        EXPECT_NEAR(volume(run.result), volume(reference.result), 1e-4);
    }
}

// ============================================================ D: segments

// D1. Segments where a bevel ends at flat edges: the cap's pieces take the profile's samples, none has the tag bevel.
TEST(BevelCases, D1_segments_end_at_flat_edges)
{
    for (const Caps caps : {Caps::ngon, Caps::fan}) {
        SCOPED_TRACE(static_cast<int>(caps));
        const Case_run run = bevel(make_prism(regular(6, 1.0), 1.0, caps), uprights(6), Bevel_edges_options{.amount = 0.1f, .segments = 4});
        EXPECT_EQ(run.report.edge_facets.size(), 24u);
        expect_sound(run, Convexity::convex);
    }
}

// D2. Segments on a rim with flat edges at its vertices. Same solid for
// fan caps as for n-gon caps.
TEST(BevelCases, D2_segments_rim_flat_edges)
{
    const Bevel_edges_options options{.amount = 0.1f, .segments = 3};
    const Case_run reference = bevel(make_prism(regular(6, 1.0), 1.0, Caps::ngon), top_rim(6), options);
    const Case_run run       = bevel(make_prism(regular(6, 1.0), 1.0, Caps::fan),  top_rim(6), options);
    expect_sound(reference, Convexity::convex);
    expect_sound(run, Convexity::convex);
    EXPECT_NEAR(volume(run.result), volume(reference.result), 1e-4);
}

// ============================================================ E: widths

// E1. Amounts at and above what the faces have room for (plan, decision 5): clamped to the limit, where the faces that
// ran out are gone.
TEST(BevelCases, E1_wider_than_the_faces)
{
    // A slab 2 x 2 and 0.4 high: the bevels of the top and bottom rim meet at 0.2 on the uprights.
    for (const float amount : {0.2f, 0.3f}) {
        SCOPED_TRACE(amount);
        Edge_set edges = top_rim(4);
        for (int i = 0; i < 4; ++i) {
            edges.insert(key(i, (i + 1) % 4));
        }
        const Case_run run = bevel(make_prism(rectangle(2.0, 2.0), 0.4, Caps::ngon), edges, clamped(slide, amount));
        expect_edge_limit(run, 0.2, 0.4);
        EXPECT_EQ(run.report.amount_used, run.report.amount_limit);
        expect_sound(run, Convexity::convex);
        EXPECT_EQ(run.result.facets.size(), 2u + 8u); // the sides are gone: caps and edge facets
    }
    // The rim bevels of a 2 x 0.6 top meet at 0.3 on its short edges: the top is gone.
    for (const float amount : {0.3f, 0.45f}) {
        SCOPED_TRACE(amount);
        const Shape    source = make_prism(rectangle(2.0, 0.6), 1.0, Caps::ngon);
        const Case_run run    = bevel(source, top_rim(4), clamped(slide, amount));
        expect_edge_limit(run, 0.3, 0.6);
        expect_sound(run, Convexity::convex);
        EXPECT_TRUE(edges_between(run.result, "top", "").empty());
        EXPECT_NEAR(volume(run.result), rim_bevel_volume(rectangle(2.0, 0.6), 1.0, 0.3), 1e-5);
    }
    // Uprights of a hexagon of edge 1: neighbours meet at 0.5, where the sides are gone.
    for (const float amount : {0.5f, 0.7f}) {
        SCOPED_TRACE(amount);
        const Outline  outline = regular(6, 1.0);
        const Case_run run     = bevel(make_prism(outline, 1.0, Caps::ngon), uprights(6), clamped(slide, amount));
        expect_edge_limit(run, 0.5, 1.0);
        expect_sound(run, Convexity::convex);
        EXPECT_EQ(run.result.facets.size(), 2u + 6u);
        EXPECT_NEAR(volume(run.result), area(outline) - corner_cut_area(outline, 0.5), 1e-5);
    }
    // Below the limit nothing is clamped.
    const Shape    hexagon = make_prism(regular(6, 1.0), 1.0, Caps::ngon);
    const Case_run below   = bevel(hexagon, uprights(6), clamped(slide, 0.4f));
    EXPECT_EQ(below.report.amount_used, 0.4f);
    EXPECT_TRUE(bevel_limit_test::is_same_mesh(*below.geometry, *bevel(hexagon, uprights(6), with_amount(slide, 0.4f)).geometry));
    // At the limit the lists of the result name what is left.
    const Case_run at_limit = bevel(hexagon, uprights(6), clamped(slide, 0.6f));
    EXPECT_EQ(at_limit.report.edge_facets.size(), 6u);
    for (const GEO::index_t facet : at_limit.report.edge_facets) {
        ASSERT_LT(facet, at_limit.result.facets.size());
        EXPECT_TRUE(at_limit.result.tags[facet].contains(erhe::geometry::c_tag_bevel));
    }
    EXPECT_EQ(at_limit.report.boundary_vertices.size(), at_limit.report.boundary_directions.size());
    for (const GEO::index_t vertex : at_limit.report.boundary_vertices) {
        EXPECT_LT(vertex, at_limit.result.points.size());
    }
}

// E2. A short edge beside the bevelled one: the bevel of one upright stops at the next upright.
TEST(BevelCases, E2_short_neighbour_edge)
{
    const Shape    source = make_prism(rectangle(2.0, 0.1), 1.0, Caps::ngon);
    const Case_run run    = bevel(source, {key(0, 4)}, clamped(slide, 0.25f));
    expect_edge_limit(run, 0.1, 0.1);
    EXPECT_EQ(run.report.amount_used, run.report.amount_limit);
    expect_sound(run, Convexity::convex);
    EXPECT_NEAR(volume(run.result), volume(source) - (0.5 * 0.1 * 0.1), 1e-5);
    // Without the clamp the amount is taken as it is: the mesh folds, and the limit says so.
    const Case_run folded = bevel(source, {key(0, 4)}, slide);
    expect_edge_limit(folded, 0.1, 0.1);
    EXPECT_EQ(folded.report.amount_used, 0.25f);
    EXPECT_FALSE(check_facets(folded.result).empty());
}

// E3. The limit from both sides on the shapes of the cases: sound just below it, not just above, and a clamped bevel is a
// closed mesh that no amount above the limit changes.
TEST(BevelCases, E3_limit_from_both_sides)
{
    Shape     split = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const int mid   = split_edge(split, 4, 5);
    const Shape grids = make_box_of_grids();
    std::vector<std::pair<Shape, Edge_set>> cases = {
        {make_prism(regular(6, 1.0), 1.0, Caps::ngon),         top_rim(6)},
        {make_prism(regular(6, 1.0), 1.0, Caps::ngon),         uprights(6)},
        {make_prism(regular(6, 1.0), 1.0, Caps::fan),          top_rim(6)},
        {make_prism(regular(6, 1.0), 1.0, Caps::fan),          uprights(6)},
        {make_prism(regular(6, 1.0), 1.0, Caps::centre),       top_rim(6)},
        {make_prism(regular(6, 1.0), 1.0, Caps::centre),       uprights(6)},
        {make_prism(rectangle(3.0, 1.0), 1.0, Caps::fan),      top_rim(4)},
        {make_prism(rectangle(3.0, 1.0), 1.0, Caps::fan),      uprights(4)},
        {make_prism(rectangle(2.0, 0.1), 1.0, Caps::ngon),     {key(0, 4)}},
        {make_prism(l_outline(), 1.0, Caps::ngon),             top_rim(6)},
        {make_prism(l_outline(), 1.0, Caps::ngon),             uprights(6)},
        {make_prism(l_outline(), 1.0, Caps::fan),              top_rim(6)},
        {make_prism(l_outline(), 1.0, Caps::fan),              uprights(6)},
        {make_prism(l_outline_from_reflex(), 1.0, Caps::fan),  top_rim(6)},
        {make_prism(l_outline_from_reflex(), 1.0, Caps::fan),  uprights(6)},
        {make_cross_prism(),                                   uprights(12)},
        {make_cross_prism(),                                   top_rim(12)},
        {make_ring_prism(regular(6, 0.55), regular(6, 0.15), 0.5), uprights(6)},
        {split,                                                {key(4, mid), key(mid, 5), key(5, 6)}},
        {split,                                                {key(4, mid)}},
        {grids,                                                edges_between(grids, "top", "")},
        {grids,                                                edges_between(grids, "s", "s")},
        {grids,                                                edges_between(grids, "", "")}
    };
    {
        const Shape ring = make_ring_prism(regular(6, 0.55), regular(6, 0.15), 0.5);
        cases.push_back({ring, edges_between(ring, "top", "")});
    }
    int careful_count = 0;
    for (std::size_t i = 0; i < cases.size(); ++i) {
        const std::unique_ptr<Geometry> source = to_geometry(cases[i].first);
        for (const bool loop_slide : {true, false}) {
            for (const int segments : {1, 3}) {
                SCOPED_TRACE(testing::Message{} << "case " << i << (loop_slide ? ", slide" : ", no slide") << ", segments " << segments);
                const bevel_limit_test::Limit_check check = bevel_limit_test::check_limit(*source, cases[i].second, Bevel_edges_options{.loop_slide = loop_slide, .segments = segments});
                EXPECT_TRUE(check.has_limit);
                EXPECT_EQ(check.problem, std::string{});
                EXPECT_FALSE(check.is_careful) << "sound at 1.01 of the limit " << check.report.amount_limit;
                careful_count += check.is_careful ? 1 : 0;
            }
        }
    }
    EXPECT_EQ(careful_count, 0);
}

// E4. A flat edge is joined to the end of the chamfer that leaves the larger limit: divided caps have the limit of n-gon caps.
TEST(BevelCases, E4_limit_of_divided_caps)
{
    const std::vector<Outline> outlines = {regular(6, 1.0), regular(5, 1.0), rectangle(3.0, 1.0), rectangle(1.0, 3.0), turned(rectangle(3.0, 1.0), 0.3), l_outline(), l_outline_from_reflex(), Outline{{0.0, 0.0}, {4.0, 0.0}, {4.5, 1.0}, {1.0, 1.5}, {-0.5, 1.0}}};
    for (std::size_t i = 0; i < outlines.size(); ++i) {
        const int n = static_cast<int>(outlines[i].size());
        for (const bool is_rim : {false, true}) {
            const Edge_set edges = is_rim ? top_rim(n) : uprights(n);
            const Case_run whole = bevel(make_prism(outlines[i], 1.0, Caps::ngon), edges, Bevel_edges_options{});
            for (const Caps caps : {Caps::fan, Caps::centre}) {
                if ((caps == Caps::centre) && ((i == 5) || (i == 6))) {
                    continue; // the mean of the corners of the L is its reflex corner
                }
                SCOPED_TRACE(testing::Message{} << "outline " << i << (is_rim ? ", rim" : ", uprights") << ((caps == Caps::fan) ? ", fan" : ", centre"));
                const Case_run divided = bevel(make_prism(outlines[i], 1.0, caps), edges, Bevel_edges_options{});
                EXPECT_NEAR(divided.report.amount_limit, whole.report.amount_limit, 1e-5);
            }
        }
    }
}

// E5. With loop slide an edge facet turns over below the limit: at the tip of a star (vertex 0) the two offset lines reach
// the rim edge between them at places far apart, the one vertex at their mean twists the facet of the rim edge, and the limit
// looks at the faces only (the cause is that of C13).
TEST(BevelCases, E5_slide_turns_an_edge_facet_below_the_limit)
{
    Shape star;
    star.points = {{-0.0702, 1.0517, 0}, {-0.3827, 0.2569, 0}, {-0.9451, -0.4470, 0}, {0.0478, -0.3753, 0}, {0.7564, -0.5025, 0}, {0.3315, 0.1827, 0}, {-0.1282, 0.0111, 0.7113}};
    for (int i = 0; i < 6; ++i) {
        star.add({i, (i + 1) % 6, 6}, "s" + std::to_string(i));
    }
    star.add({5, 4, 3, 2, 1, 0}, "base");
    const std::unique_ptr<Geometry>      geometry = to_geometry(star);
    const bevel_limit_test::Limit_check check    = bevel_limit_test::check_limit(*geometry, {key(0, 1), key(0, 6)}, Bevel_edges_options{.loop_slide = true});
    ASSERT_TRUE(check.has_limit);
    EXPECT_EQ(check.problem, std::string{});
}

// ============================================================ F: second bevel

enum class Rim_edges : unsigned int { of_tag_top, between_top_and_sides };

// F1. Uprights, then the rim, on n-gon and on fan caps: convex, inside the first result, whose faces keep their planes.
void expect_uprights_then_rim(const Rim_edges rim_edges)
{
    const bool is_between = (rim_edges == Rim_edges::between_top_and_sides);
    for (const Caps caps : {Caps::ngon, Caps::fan}) {
        for (const Bevel_edges_options& options : {with_amount(slide, 0.04f), with_amount(no_slide, 0.04f)}) {
            SCOPED_TRACE(std::string{(caps == Caps::ngon) ? "ngon" : "fan"} + (options.loop_slide ? " slide" : " no slide"));
            const Case_run first  = bevel(make_prism(regular(6, 0.55), 0.5, caps), uprights(6), options);
            const Shape    middle = retagged(first.result);
            const Edge_set edges  = is_between ? edges_between(middle, "top", "s") : edges_between(middle, "top", "");
            EXPECT_EQ(edges.size(), is_between ? 6u : 12u);
            const Case_run second = bevel(middle, edges, is_between ? clamped(options, 0.04f) : options);
            EXPECT_EQ(second.report.beveled_edges, edges.size());
            expect_sound(second, Convexity::convex);
            if (is_between) {
                // Each end needs amount / sin(30 degrees) of an edge of 2 * 0.04 * sin(60 degrees), from both ends.
                const double short_edge = 0.08 * std::sin(std::numbers::pi / 3.0);
                expect_edge_limit(second, 0.25 * short_edge, short_edge);
                EXPECT_EQ(second.report.amount_used, second.report.amount_limit);
            } else {
                EXPECT_GT(second.report.amount_limit, 0.04f);
            }
            const bevel_limit_test::Limit_check check = bevel_limit_test::check_limit(*to_geometry(middle), edges, options);
            EXPECT_EQ(check.problem, std::string{});
            EXPECT_FALSE(check.is_careful);
        }
    }
}

// The rim by the tag top (script x4).
TEST(BevelCases, F1_uprights_then_rim_by_tag)
{
    expect_uprights_then_rim(Rim_edges::of_tag_top);
}

// The rim between top and sides (script x3 d): each end wants more of a short edge than it has, so the bevel is clamped.
TEST(BevelCases, F1_uprights_then_rim_between)
{
    expect_uprights_then_rim(Rim_edges::between_top_and_sides);
}

// F2. The same on a prism with a hole (script x4, "hole").
TEST(BevelCases, F2_uprights_then_rim_with_hole)
{
    for (const bool is_slide : {true, false}) {
        SCOPED_TRACE(is_slide);
        const Bevel_edges_options options = with_amount(is_slide ? slide : no_slide, 0.04f);
        const Shape source = make_ring_prism(regular(6, 0.55), regular(6, 0.15), 0.5);
        const Case_run   first  = bevel(source, uprights(6), options);
        expect_sound(first, Convexity::not_convex);
        const Shape    middle = retagged(first.result);
        const Edge_set edges  = edges_between(middle, "top", "");
        EXPECT_EQ(edges.size(), 18u); // 12 of the outer rim, 6 of the hole
        const Case_run second = bevel(middle, edges, options);
        EXPECT_EQ(second.report.beveled_edges, edges.size());
        expect_sound(second, Convexity::not_convex);
        EXPECT_NONE(check_inside_convex(second.result, make_prism(regular(6, 0.55), 0.5, Caps::ngon)));
    }
}

// ============================================================ H: the caller's contract

// H1. Amount 0 gives the topology of any amount, and a new vertex of amount a sits at its place at 0 plus a times
// its direction (the mesh tool builds at 0 and drags).
TEST(BevelCases, H1_amount_zero_and_directions)
{
    std::vector<std::pair<Shape, Edge_set>> cases = {
        {make_prism(regular(6, 1.0), 1.0, Caps::ngon), top_rim(6)},
        {make_prism(regular(6, 1.0), 1.0, Caps::fan),  top_rim(6)},
        {make_prism(regular(6, 1.0), 1.0, Caps::fan),  uprights(6)},
        {make_prism(l_outline(),     1.0, Caps::fan),  uprights(6)},
        {make_cross_prism(),                           uprights(12)},
        {make_prism(l_outline_from_reflex(), 1.0, Caps::fan), uprights(6)}
    };
    Shape     split = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    const int mid   = split_edge(split, 4, 5);
    cases.push_back({split, {key(4, mid), key(mid, 5), key(5, 6)}});
    cases.push_back({split, {key(4, mid)}});
    for (std::size_t i = 0; i < cases.size(); ++i) {
        SCOPED_TRACE(i);
        for (const int segments : {1, 3}) {
            const Case_run zero = bevel(cases[i].first, cases[i].second, Bevel_edges_options{.amount = 0.0f,  .segments = segments});
            const Case_run some = bevel(cases[i].first, cases[i].second, Bevel_edges_options{.amount = 0.05f, .segments = segments});
            ASSERT_EQ(zero.result.facets, some.result.facets);
            ASSERT_EQ(zero.report.boundary_vertices, some.report.boundary_vertices);
            EXPECT_NONE(check_closed(zero.result));
            for (std::size_t k = 0; k < zero.report.boundary_vertices.size(); ++k) {
                const GEO::vec3f d        = zero.report.boundary_directions[k];
                const Vec3       expected = zero.result.points[zero.report.boundary_vertices[k]] + (0.05 * Vec3{d.x, d.y, d.z});
                EXPECT_LT(GEO::length(some.result.points[some.report.boundary_vertices[k]] - expected), 1e-5);
            }
        }
    }
}

// ============================================================ G: open and non-manifold

// G1. An open box (no top): the rim is a boundary and is skipped; an upright that ends at the boundary is bevelled.
TEST(BevelCases, G1_open_box)
{
    Shape shape = make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon);
    shape.facets.erase(shape.facets.begin() + 4);
    shape.tags.erase(shape.tags.begin() + 4);
    Edge_set edges = top_rim(4);
    edges.insert(key(0, 4));
    const Case_run run = bevel(shape, edges, slide);
    EXPECT_EQ(run.report.beveled_edges, 1u);
    EXPECT_EQ(run.report.skipped_boundary_edges, 4u);
    EXPECT_EQ(run.report.skipped_crowded_edges + run.report.skipped_opposed_edges + run.report.skipped_fan_edges, 0u);
    EXPECT_EQ(run.geometry->validate(), std::string{});
    EXPECT_NONE(check_facets(run.result));
    EXPECT_NONE(check_source_planes(run.result, run.source));
    EXPECT_EQ(check_closed(run.result).size(), 5u); // the boundary: 4 edges and the end of the bevel
    EXPECT_NONE(check_inside_convex(run.result, make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon)));
}

// G3. An open box whose sides are triangles: an upright ends at the
// boundary, where a flat edge of a side ends too. Same solid as G1.
TEST(BevelCases, G3_open_box_flat_edges)
{
    Shape shape;
    shape.points = {{0, 0, 0}, {2, 0, 0}, {2, 2, 0}, {0, 2, 0}, {0, 0, 2}, {2, 0, 2}, {2, 2, 2}, {0, 2, 2}};
    const auto add_quad = [&shape](const int a, const int b, const int c, const int d, const std::string& tag) {
        shape.add({a, b, d}, tag);
        shape.add({b, c, d}, tag);
    };
    add_quad(0, 1, 5, 4, "s0"); add_quad(1, 2, 6, 5, "s1"); add_quad(2, 3, 7, 6, "s2"); add_quad(3, 0, 4, 7, "s3");
    add_quad(3, 2, 1, 0, "bottom");
    const Case_run run = bevel(shape, uprights(4), slide);
    EXPECT_EQ(run.report.beveled_edges, 4u);
    EXPECT_EQ(run.geometry->validate(), std::string{});
    EXPECT_NONE(check_facets(run.result));
    EXPECT_NONE(check_source_planes(run.result, run.source));
    EXPECT_NONE(check_bevel_tags(run.result, run.source));
    EXPECT_NONE(check_offset(run.result, run.report, run.source, uprights(4), 0.25));
    EXPECT_NONE(check_inside_convex(run.result, make_prism(rectangle(2.0, 2.0), 2.0, Caps::ngon)));
}

// G2. Two boxes that share one upright edge: it and the edges at its two vertices are skipped, the others bevelled.
TEST(BevelCases, G2_non_manifold_edge)
{
    Shape shape = make_prism(rectangle(1.0, 1.0), 1.0, Caps::ngon);
    const Shape other = make_prism(Outline{{1.0, 1.0}, {2.0, 1.0}, {2.0, 2.0}, {1.0, 2.0}}, 1.0, Caps::ngon);
    // The second box: its vertices 0 and 4 are vertices 2 and 6 of the first.
    const auto map = [](const int v) -> int { return (v == 0) ? 2 : (v == 4) ? 6 : (v + 8); };
    for (const Vec3& p : other.points) {
        shape.points.push_back(p);
    }
    for (std::size_t f = 0; f < other.facets.size(); ++f) {
        std::vector<int> facet;
        for (const int v : other.facets[f]) {
            facet.push_back(map(v));
        }
        shape.add(facet, "o" + *other.tags[f].begin());
    }
    Edge_set edges = uprights(4);
    edges.insert(key(5, 6)); // a rim edge that ends at the shared upright
    const Case_run run = bevel(shape, edges, with_amount(slide, 0.1f));
    EXPECT_EQ(run.report.beveled_edges, 3u);
    EXPECT_EQ(run.report.skipped_crowded_edges, 1u);
    EXPECT_EQ(run.report.skipped_fan_edges, 1u);
    EXPECT_EQ(run.report.skipped_boundary_edges + run.report.skipped_opposed_edges, 0u);
    EXPECT_NONE(check_facets(run.result));
    EXPECT_NONE(check_source_planes(run.result, run.source));
    EXPECT_NONE(check_bevel_tags(run.result, run.source));
}

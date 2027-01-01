#include "bevel_limit_tools.hpp"

#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <map>
#include <memory>
#include <numbers>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>

// Random solids with sloped sides: a soak of Bevel_between::planar (doc/erhe/geometry.md "Bevel corners").
namespace {

using erhe::geometry::Geometry;
using erhe::geometry::operation::Bevel_between;
using erhe::geometry::operation::Bevel_edges_options;
using erhe::geometry::operation::Bevel_edges_result;
using erhe::geometry::operation::Bevel_offset_type;
using bevel_limit_test::Edge_set;
using bevel_limit_test::get_facet_points;
using bevel_limit_test::get_point;
using bevel_limit_test::get_vector_area;
using bevel_limit_test::is_bevel_facet;

using Geometry_ptr = std::unique_ptr<Geometry>;

constexpr double c_epsilon = 1.0e-5; // positions are float, the solids about 2 m

constexpr double c_width_epsilon = 3.0e-5; // a new vertex on an edge at a thin corner is that much less exact

// A polygon mesh; the facets of one face (one plane) share its number.
class Solid
{
public:
    std::vector<glm::dvec3>       points;
    std::vector<std::vector<int>> facets;
    std::vector<int>              faces; // per facet

    void add(std::vector<int> facet, const int face)
    {
        facets.push_back(std::move(facet));
        faces.push_back(face);
    }
};

class Random
{
public:
    explicit Random(const uint32_t seed) : m_engine{seed} {}

    [[nodiscard]] auto get(const double low, const double high) -> double
    {
        return low + ((high - low) * (static_cast<double>(m_engine()) / 4294967296.0));
    }
    [[nodiscard]] auto get_int(const int count) -> int
    {
        return static_cast<int>(m_engine() % static_cast<uint32_t>(count));
    }

private:
    std::mt19937 m_engine;
};

[[nodiscard]] auto get_tag(const int face) -> std::string
{
    return "f" + std::to_string(face);
}

enum class Facing : unsigned int { outward, inward }; // inward: the solid is the space around the shape

[[nodiscard]] auto to_geometry(const Solid& solid, const Facing facing) -> Geometry_ptr
{
    Geometry_ptr geometry = std::make_unique<Geometry>("solid");
    GEO::Mesh&   mesh     = geometry->get_mesh();
    mesh.vertices.set_single_precision();
    mesh.vertices.create_vertices(static_cast<GEO::index_t>(solid.points.size()));
    for (std::size_t i = 0; i < solid.points.size(); ++i) {
        const glm::dvec3& p = solid.points[i];
        erhe::geometry::set_pointf(mesh.vertices, static_cast<GEO::index_t>(i), GEO::vec3f{static_cast<float>(p.x), static_cast<float>(p.y), static_cast<float>(p.z)});
    }
    std::map<int, std::vector<GEO::index_t>> by_face;
    for (std::size_t f = 0; f < solid.facets.size(); ++f) {
        const std::vector<int>& facet = solid.facets[f];
        const std::size_t       n     = facet.size();
        const GEO::index_t      dst   = mesh.facets.create_polygon(static_cast<GEO::index_t>(n));
        for (std::size_t i = 0; i < n; ++i) {
            mesh.facets.set_vertex(dst, static_cast<GEO::index_t>(i), static_cast<GEO::index_t>(facet[(facing == Facing::outward) ? i : (n - 1 - i)]));
        }
        by_face[solid.faces[f]].push_back(dst);
    }
    for (const std::pair<const int, std::vector<GEO::index_t>>& entry : by_face) {
        static_cast<void>(geometry->add_facet_tag(entry.second, get_tag(entry.first)));
    }
    geometry->process({.flags = Geometry::process_flag_connect | Geometry::process_flag_build_edges});
    return geometry;
}

[[nodiscard]] auto make_box(const glm::dvec3& half) -> Solid
{
    Solid solid;
    for (int i = 0; i < 8; ++i) {
        solid.points.push_back(glm::dvec3{((i & 1) != 0) ? half.x : -half.x, ((i & 2) != 0) ? half.y : -half.y, ((i & 4) != 0) ? half.z : -half.z});
    }
    solid.add({0, 2, 3, 1}, 0);
    solid.add({4, 5, 7, 6}, 1);
    solid.add({0, 1, 5, 4}, 2);
    solid.add({2, 6, 7, 3}, 3);
    solid.add({0, 4, 6, 2}, 4);
    solid.add({1, 3, 7, 5}, 5);
    return solid;
}

// The part of a convex solid behind the plane, with the cut as a new face.
[[nodiscard]] auto clip(const Solid& solid, const glm::dvec3& normal, const double distance, const int face) -> Solid
{
    Solid                           result;
    std::vector<int>                kept(solid.points.size(), -1);
    std::map<std::pair<int, int>, int> cuts;
    std::map<int, int>              cut_next; // along the cut, as the new face runs
    const auto side = [&](const int point) -> double { return glm::dot(solid.points[point], normal) - distance; };
    const auto keep = [&](const int point) -> int {
        if (kept[point] < 0) {
            kept[point] = static_cast<int>(result.points.size());
            result.points.push_back(solid.points[point]);
        }
        return kept[point];
    };
    const auto cut = [&](const int a, const int b) -> int {
        const std::pair<int, int> key{std::min(a, b), std::max(a, b)};
        const std::map<std::pair<int, int>, int>::const_iterator found = cuts.find(key);
        if (found != cuts.end()) {
            return found->second;
        }
        const double t = side(key.first) / (side(key.first) - side(key.second));
        result.points.push_back(glm::mix(solid.points[key.first], solid.points[key.second], t));
        cuts.emplace(key, static_cast<int>(result.points.size()) - 1);
        return static_cast<int>(result.points.size()) - 1;
    };
    for (std::size_t f = 0; f < solid.facets.size(); ++f) {
        const std::vector<int>& facet = solid.facets[f];
        std::vector<int>        clipped;
        int                     leave = -1;
        int                     enter = -1;
        for (std::size_t i = 0; i < facet.size(); ++i) {
            const int  a    = facet[i];
            const int  b    = facet[(i + 1) % facet.size()];
            const bool in_a = side(a) <= 0.0;
            const bool in_b = side(b) <= 0.0;
            if (in_a) {
                clipped.push_back(keep(a));
            }
            if (in_a != in_b) {
                clipped.push_back(cut(a, b));
                (in_a ? leave : enter) = clipped.back();
            }
        }
        if (clipped.size() >= 3) {
            result.add(clipped, solid.faces[f]);
        }
        if ((leave >= 0) && (enter >= 0)) {
            cut_next[enter] = leave;
        }
    }
    if (cut_next.size() >= 3) {
        std::vector<int> cap;
        int              at = cut_next.begin()->first;
        for (std::size_t i = 0; i < cut_next.size(); ++i) {
            cap.push_back(at);
            at = cut_next.at(at);
        }
        result.add(cap, face);
    }
    return result;
}

[[nodiscard]] auto get_shortest_edge(const Solid& solid) -> double
{
    double shortest = 1.0e9;
    for (const std::vector<int>& facet : solid.facets) {
        for (std::size_t i = 0; i < facet.size(); ++i) {
            shortest = std::min(shortest, glm::distance(solid.points[facet[i]], solid.points[facet[(i + 1) % facet.size()]]));
        }
    }
    return shortest;
}

// A box cut by planes of any direction: sloped faces, three at each vertex.
[[nodiscard]] auto make_clipped_box(Random& random) -> Solid
{
    for (;;) {
        Solid     solid = make_box(glm::dvec3{random.get(0.6, 1.0), random.get(0.6, 1.0), random.get(0.6, 1.0)});
        const int count = 1 + random.get_int(5);
        for (int i = 0; i < count; ++i) {
            const glm::dvec3 normal = glm::normalize(glm::dvec3{random.get(-1.0, 1.0), random.get(-1.0, 1.0), random.get(-1.0, 1.0)});
            solid = clip(solid, normal, random.get(0.45, 0.8), 6 + i);
        }
        if ((solid.facets.size() >= 5) && (get_shortest_edge(solid) > 0.12)) {
            return solid;
        }
    }
}

enum class Base : unsigned int { convex, star };

// A pyramid with sides of unequal slopes: as many edges at its apex as its base has corners.
[[nodiscard]] auto make_pyramid(Random& random, const int count, const Base base) -> Solid
{
    Solid        solid;
    const double start = random.get(0.0, 1.0);
    for (int i = 0; i < count; ++i) {
        const double turn   = 2.0 * std::numbers::pi * (start + ((static_cast<double>(i) + random.get(-0.2, 0.2)) / static_cast<double>(count)));
        const double radius = ((base == Base::star) && ((i % 2) == 1)) ? random.get(0.35, 0.5) : random.get(0.9, 1.1);
        solid.points.push_back(glm::dvec3{radius * std::cos(turn), radius * std::sin(turn), 0.0});
    }
    solid.points.push_back(glm::dvec3{random.get(-0.15, 0.15), random.get(-0.15, 0.15), random.get(0.6, 1.6)});
    std::vector<int> bottom;
    for (int i = 0; i < count; ++i) {
        solid.add({i, (i + 1) % count, count}, i);
        bottom.push_back(count - 1 - i);
    }
    solid.add(bottom, count);
    return solid;
}

// Every facet as a fan of triangles: flat edges in every face of more than three corners.
[[nodiscard]] auto triangulated(const Solid& solid, Random& random) -> Solid
{
    Solid result;
    result.points = solid.points;
    for (std::size_t f = 0; f < solid.facets.size(); ++f) {
        const std::vector<int>& facet = solid.facets[f];
        const std::size_t       n     = facet.size();
        const std::size_t       first = static_cast<std::size_t>(random.get_int(static_cast<int>(n)));
        glm::dvec3              area{0.0};
        for (std::size_t i = 1; (i + 1) < n; ++i) {
            area += glm::cross(solid.points[facet[i]] - solid.points[facet[0]], solid.points[facet[i + 1]] - solid.points[facet[0]]);
        }
        bool is_convex = true;
        for (std::size_t i = 0; i < n; ++i) {
            const glm::dvec3 in  = solid.points[facet[(i + 1) % n]] - solid.points[facet[i]];
            const glm::dvec3 out = solid.points[facet[(i + 2) % n]] - solid.points[facet[(i + 1) % n]];
            is_convex = is_convex && (glm::dot(glm::cross(in, out), area) > 0.0);
        }
        if (!is_convex) {
            result.add(facet, solid.faces[f]); // a fan would fold
            continue;
        }
        for (std::size_t i = 1; (i + 1) < n; ++i) {
            result.add({facet[first], facet[(first + i) % n], facet[(first + i + 1) % n]}, solid.faces[f]);
        }
    }
    return result;
}

[[nodiscard]] auto get_edges(const Solid& solid) -> std::vector<std::pair<int, int>>
{
    // The edges between two faces: not the flat ones of a triangulated face.
    std::map<std::pair<int, int>, std::set<int>> faces;
    for (std::size_t f = 0; f < solid.facets.size(); ++f) {
        const std::vector<int>& facet = solid.facets[f];
        for (std::size_t i = 0; i < facet.size(); ++i) {
            const int a = facet[i];
            const int b = facet[(i + 1) % facet.size()];
            faces[{std::min(a, b), std::max(a, b)}].insert(solid.faces[f]);
        }
    }
    std::vector<std::pair<int, int>> edges;
    for (const std::pair<const std::pair<int, int>, std::set<int>>& entry : faces) {
        if (entry.second.size() == 2) {
            edges.push_back(entry.first);
        }
    }
    return edges;
}

[[nodiscard]] auto get_volume(const Geometry& geometry) -> double
{
    double six = 0.0;
    for (const GEO::index_t facet : geometry.get_mesh().facets) {
        const std::vector<glm::dvec3> points = get_facet_points(geometry, facet);
        for (std::size_t i = 1; (i + 1) < points.size(); ++i) {
            six += glm::dot(points[0], glm::cross(points[i], points[i + 1]));
        }
    }
    return six / 6.0;
}

class Plane
{
public:
    glm::dvec3 normal  {0.0};
    double     distance{0.0};
};

[[nodiscard]] auto get_plane(const Geometry& geometry, const GEO::index_t facet) -> Plane
{
    const std::vector<glm::dvec3> points = get_facet_points(geometry, facet);
    const glm::dvec3              normal = glm::normalize(get_vector_area(points));
    double                        sum    = 0.0;
    for (const glm::dvec3& p : points) {
        sum += glm::dot(p, normal);
    }
    return Plane{.normal = normal, .distance = sum / static_cast<double>(points.size())};
}

[[nodiscard]] auto get_bend(const Geometry& geometry, const GEO::index_t facet) -> double
{
    const Plane plane = get_plane(geometry, facet);
    double      bend  = 0.0;
    for (const glm::dvec3& p : get_facet_points(geometry, facet)) {
        bend = std::max(bend, std::abs(glm::dot(p, plane.normal) - plane.distance));
    }
    return bend;
}

// The volume between the two ways of dividing the quads that are in no plane: what a volume of the mesh is unsure by.
[[nodiscard]] auto get_twist_volume(const Geometry& geometry) -> double
{
    double six = 0.0;
    for (const GEO::index_t facet : geometry.get_mesh().facets) {
        const std::vector<glm::dvec3> points = get_facet_points(geometry, facet);
        if (points.size() == 4) {
            six += std::abs(glm::dot(points[1] - points[0], glm::cross(points[2] - points[0], points[3] - points[0])));
        }
    }
    return six / 6.0;
}

class Checks
{
public:
    bool is_convex{false}; // the source is convex: so is the result, inside of it
    bool has_width{true};  // the edge facets are planar and as wide as the amount
    float least_limit{0.0f}; // no bevel below it: float positions do not resolve a hundredth of it
};

class Counts
{
public:
    int         runs              {0};
    int         limits            {0};
    std::size_t bent_vertex_facets{0};
    std::size_t slivers           {0};
};

// What is wrong with a bevel of `source`, whose faces have a tag each; empty when nothing is. Vertex facets that are in no
// plane are left out.
[[nodiscard]] auto describe_problem(
    const Geometry&           source,
    const Edge_set&           edges,
    const Geometry&           result,
    const Bevel_edges_result& report,
    const double              amount,
    const Checks&             checks
) -> std::string
{
    const GEO::Mesh& mesh = result.get_mesh();
    if (!result.validate().empty()) {
        return "not valid: " + result.validate();
    }
    if (!bevel_limit_test::is_closed(result)) {
        return "not closed";
    }
    const std::set<GEO::index_t> bent = bevel_limit_test::get_bent_vertex_facets(result, report);
    const std::string unsound = bevel_limit_test::describe_unsound(result, result, bent);
    if (!unsound.empty()) {
        return unsound;
    }
    std::map<uint64_t, Plane> planes;
    std::map<uint64_t, double> areas;
    std::map<uint64_t, double> bends; // a face of a beveled source is a bevel facet, which may be bent
    for (const GEO::index_t facet : source.get_mesh().facets) {
        const uint64_t tags = source.get_facet_tags()[facet];
        const double   area = glm::length(get_vector_area(get_facet_points(source, facet)));
        bends[tags] = std::max(bends[tags], get_bend(source, facet));
        if (area > areas[tags]) { // the largest facet of a face has the best plane
            areas[tags]  = area;
            planes[tags] = get_plane(source, facet);
        }
    }
    const std::set<GEO::index_t> edge_facets{report.edge_facets.begin(), report.edge_facets.end()};
    for (const GEO::index_t facet : mesh.facets) {
        const std::vector<glm::dvec3> points = get_facet_points(result, facet);
        const Plane                   own    = get_plane(result, facet);
        if (!is_bevel_facet(result, facet)) {
            const std::map<uint64_t, Plane>::const_iterator plane = planes.find(result.get_facet_tags()[facet]);
            if (plane == planes.end()) {
                return "facet " + std::to_string(facet) + " has tags of no face";
            }
            if (glm::dot(own.normal, plane->second.normal) < 0.999) {
                return "facet " + std::to_string(facet) + " is turned against its face";
            }
            for (const glm::dvec3& p : points) {
                const double off = std::abs(glm::dot(p, plane->second.normal) - plane->second.distance);
                if (off > (c_epsilon + (2.0 * bends.at(result.get_facet_tags()[facet])))) {
                    return "facet " + std::to_string(facet) + " has left the plane of its face by " + std::to_string(off);
                }
            }
            continue;
        }
        if (!edge_facets.contains(facet) || !checks.has_width) {
            continue;
        }
        const double bend = get_bend(result, facet);
        if (bend > (c_epsilon + (bevel_limit_test::c_one_place_turn * amount))) { // half of the turn of a facet two amounts wide
            return "edge facet " + std::to_string(facet) + " is bent by " + std::to_string(bend);
        }
        double least = 1.0e9;
        for (const std::pair<GEO::index_t, GEO::index_t>& edge : edges) {
            const glm::dvec3 a     = get_point(source, edge.first);
            const glm::dvec3 along = glm::normalize(get_point(source, edge.second) - a);
            double           error = 0.0;
            for (const glm::dvec3& p : points) {
                error = std::max(error, std::abs(glm::length(glm::cross(p - a, along)) - amount));
            }
            least = std::min(least, error);
        }
        if (least > (c_width_epsilon + (bevel_limit_test::c_one_place_width * amount))) {
            return "edge facet " + std::to_string(facet) + " is off its width by " + std::to_string(least);
        }
    }
    if (checks.is_convex) {
        for (const GEO::index_t vertex : mesh.vertices) {
            const glm::dvec3 p = get_point(result, vertex);
            for (const std::pair<const uint64_t, Plane>& plane : planes) {
                if ((glm::dot(p, plane.second.normal) - plane.second.distance) > c_epsilon) {
                    return "vertex " + std::to_string(vertex) + " is outside of the source";
                }
            }
        }
        // Convex at every edge, which is all that a closed surface needs. A facet is as exact as float positions make its least height.
        std::map<std::pair<GEO::index_t, GEO::index_t>, GEO::index_t> facet_of;
        std::vector<Plane>                                            facet_planes;
        std::vector<double>                                           slack;
        for (const GEO::index_t facet : mesh.facets) {
            const std::vector<glm::dvec3> points  = get_facet_points(result, facet);
            double                        longest = 0.0;
            for (std::size_t i = 0; i < points.size(); ++i) {
                facet_of[{mesh.facets.vertex(facet, static_cast<GEO::index_t>(i)), mesh.facets.vertex(facet, static_cast<GEO::index_t>((i + 1) % points.size()))}] = facet;
                longest = std::max(longest, glm::distance(points[i], points[(i + 1) % points.size()]));
            }
            facet_planes.push_back(get_plane(result, facet));
            slack.push_back(1.0e-6 * longest / (2.0 * glm::length(get_vector_area(points))));
        }
        for (const GEO::index_t facet : mesh.facets) {
            for (GEO::index_t i = 0; i < mesh.facets.nb_corners(facet); ++i) {
                const GEO::index_t a      = mesh.facets.vertex(facet, i);
                const GEO::index_t b      = mesh.facets.vertex(facet, (i + 1) % mesh.facets.nb_corners(facet));
                const GEO::index_t across = facet_of.at({b, a});
                if (bent.contains(facet) || bent.contains(across)) {
                    continue;
                }
                const double       sine   = glm::dot(glm::cross(facet_planes[facet].normal, facet_planes[across].normal), glm::normalize(get_point(result, b) - get_point(result, a)));
                if (sine < -(1.0e-4 + bevel_limit_test::c_one_place_turn + slack[facet] + slack[across])) {
                    return "the edge of facets " + std::to_string(facet) + " and " + std::to_string(across) + " turns inward, sine " + std::to_string(sine);
                }
            }
        }
    }
    return {};
}

[[nodiscard]] auto bevel(const Geometry& source, const Edge_set& edges, const Bevel_edges_options& options, Bevel_edges_result& report) -> Geometry_ptr
{
    Geometry_ptr result = std::make_unique<Geometry>("bevel");
    erhe::geometry::operation::bevel_edges(source, *result, edges, options, &report);
    return result;
}

// Amount 0 has the facets of any amount, and each new vertex is at its place there plus the amount times its direction.
[[nodiscard]] auto describe_topology_change(const Geometry& zero, const Bevel_edges_result& zero_report, const Geometry& some, const Bevel_edges_result& some_report, const double amount) -> std::string
{
    const GEO::Mesh& mesh_zero = zero.get_mesh();
    const GEO::Mesh& mesh_some = some.get_mesh();
    if ((mesh_zero.facets.nb() != mesh_some.facets.nb()) || (mesh_zero.vertices.nb() != mesh_some.vertices.nb()) || (zero_report.boundary_vertices != some_report.boundary_vertices)) {
        return "the counts differ from amount 0";
    }
    for (const GEO::index_t facet : mesh_zero.facets) {
        if (mesh_zero.facets.nb_corners(facet) != mesh_some.facets.nb_corners(facet)) {
            return "facet " + std::to_string(facet) + " has other corners than at amount 0";
        }
        for (GEO::index_t i = 0; i < mesh_zero.facets.nb_corners(facet); ++i) {
            if (mesh_zero.facets.vertex(facet, i) != mesh_some.facets.vertex(facet, i)) {
                return "facet " + std::to_string(facet) + " has other vertices than at amount 0";
            }
        }
    }
    for (std::size_t i = 0; i < zero_report.boundary_vertices.size(); ++i) {
        const GEO::vec3f d        = zero_report.boundary_directions[i];
        const glm::dvec3 expected = get_point(zero, zero_report.boundary_vertices[i]) + (amount * glm::dvec3{d.x, d.y, d.z});
        if (glm::distance(get_point(some, some_report.boundary_vertices[i]), expected) > c_epsilon) {
            return "vertex " + std::to_string(some_report.boundary_vertices[i]) + " is not at its direction";
        }
    }
    return {};
}

[[nodiscard]] auto to_edge_set(const std::vector<std::pair<int, int>>& edges) -> Edge_set
{
    Edge_set set;
    for (const std::pair<int, int>& edge : edges) {
        set.insert({static_cast<GEO::index_t>(edge.first), static_cast<GEO::index_t>(edge.second)});
    }
    return set;
}

[[nodiscard]] auto pick_edges(const Solid& solid, Random& random, const double share) -> std::vector<std::pair<int, int>>
{
    std::vector<std::pair<int, int>> edges;
    for (const std::pair<int, int>& edge : get_edges(solid)) {
        if (random.get(0.0, 1.0) < share) {
            edges.push_back(edge);
        }
    }
    return edges;
}

// The bevel with Bevel_between::planar at 0.3 and 0.9 of its limit (0.2 at most): sound, the faces in their planes, the
// topology of amount 0; and the limit from both sides. Returns the first of the two, null when its checks failed.
auto expect_planar_bevels(const Geometry& source, const Edge_set& edges, Bevel_edges_options options, const Checks& checks, Counts& counts) -> Geometry_ptr
{
    options.between = Bevel_between::planar;
    Bevel_edges_result zero_report;
    const Geometry_ptr zero = bevel(source, edges, options, zero_report);
    if (zero_report.amount_limit < checks.least_limit) {
        return {};
    }
    {
        const bevel_limit_test::Limit_check check = bevel_limit_test::check_limit(source, edges, options, bevel_limit_test::Vertex_facets::planar);
        EXPECT_TRUE(check.has_limit);
        EXPECT_EQ(check.problem, std::string{});
        if (!check.has_limit || !check.problem.empty()) {
            return {};
        }
        counts.bent_vertex_facets += check.bent_vertex_facets;
        counts.slivers            += check.slivers;
        ++counts.limits;
    }
    Geometry_ptr first;
    for (const float share : {0.3f, 0.9f}) {
        options.amount = std::min(0.2f, share * zero_report.amount_limit);
        Bevel_edges_result report;
        Geometry_ptr       result  = bevel(source, edges, options, report);
        const std::string  problem = describe_problem(source, edges, *result, report, static_cast<double>(options.amount), checks);
        EXPECT_EQ(report.beveled_edges, edges.size());
        EXPECT_EQ(problem, std::string{}) << "amount " << options.amount << " of limit " << zero_report.amount_limit;
        EXPECT_EQ(describe_topology_change(*zero, zero_report, *result, report, static_cast<double>(options.amount)), std::string{});
        ++counts.runs;
        if ((share == 0.3f) && problem.empty()) {
            first = std::move(result);
        }
    }
    return first;
}

[[nodiscard]] auto get_name(const Facing facing) -> const char*
{
    return (facing == Facing::outward) ? "outward" : "inward";
}

// The solid behind the bevel planes of the edges: for a convex solid with three faces at each vertex, of which at most two
// edges are beveled, this is the bevel.
[[nodiscard]] auto get_chamfered_volume(const Solid& solid, const std::vector<std::pair<int, int>>& edges, const double amount) -> double
{
    Solid cut  = solid;
    int   face = 1000;
    for (const std::pair<int, int>& edge : edges) {
        const glm::dvec3        a     = solid.points[edge.first];
        const glm::dvec3        along = glm::normalize(solid.points[edge.second] - a);
        std::vector<glm::dvec3> on_lines; // a point of the offset line in each of the two faces
        for (const std::vector<int>& facet : solid.facets) {
            for (std::size_t i = 0; i < facet.size(); ++i) {
                const bool is_forward = (facet[i] == edge.first) && (facet[(i + 1) % facet.size()] == edge.second);
                const bool is_back    = (facet[i] == edge.second) && (facet[(i + 1) % facet.size()] == edge.first);
                if (is_forward || is_back) {
                    glm::dvec3 area{0.0};
                    for (std::size_t k = 1; (k + 1) < facet.size(); ++k) {
                        area += glm::cross(solid.points[facet[k]] - solid.points[facet[0]], solid.points[facet[k + 1]] - solid.points[facet[0]]);
                    }
                    on_lines.push_back(a + (amount * glm::normalize(glm::cross(glm::normalize(area), is_forward ? along : -along))));
                }
            }
        }
        glm::dvec3 normal = glm::normalize(glm::cross(along, on_lines[1] - on_lines[0]));
        if (glm::dot(normal, a - on_lines[0]) < 0.0) {
            normal = -normal;
        }
        cut = clip(cut, normal, glm::dot(normal, on_lines[0]), face++);
    }
    double six = 0.0;
    for (const std::vector<int>& facet : cut.facets) {
        for (std::size_t i = 1; (i + 1) < facet.size(); ++i) {
            six += glm::dot(cut.points[facet[0]], glm::cross(cut.points[facet[i]], cut.points[facet[i + 1]]));
        }
    }
    return six / 6.0;
}

// The sharp edges of a mesh, and a number for each of its faces: facets across a flat edge are one face.
[[nodiscard]] auto to_solid(const Geometry& geometry, std::vector<std::pair<int, int>>& out_sharp_edges) -> Solid
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    Solid            solid;
    for (const GEO::index_t vertex : mesh.vertices) {
        solid.points.push_back(get_point(geometry, vertex));
    }
    std::vector<int>                                     face(mesh.facets.nb());
    std::map<std::pair<GEO::index_t, GEO::index_t>, int> facet_of;
    std::vector<glm::dvec3>                              normals;
    for (const GEO::index_t facet : mesh.facets) {
        face[facet] = static_cast<int>(facet);
        normals.push_back(get_plane(geometry, facet).normal);
        for (GEO::index_t i = 0; i < mesh.facets.nb_corners(facet); ++i) {
            facet_of[{mesh.facets.vertex(facet, i), mesh.facets.vertex(facet, (i + 1) % mesh.facets.nb_corners(facet))}] = static_cast<int>(facet);
        }
    }
    const auto find = [&face](int f) -> int {
        while (face[f] != f) {
            f = face[f];
        }
        return f;
    };
    out_sharp_edges.clear();
    for (const std::pair<const std::pair<GEO::index_t, GEO::index_t>, int>& entry : facet_of) {
        if (entry.first.first > entry.first.second) {
            continue;
        }
        const int    across = facet_of.at({entry.first.second, entry.first.first});
        const double cosine = glm::dot(normals[entry.second], normals[across]);
        if (cosine > std::cos(glm::radians(0.05))) {
            face[find(entry.second)] = find(across);
        } else if (cosine < std::cos(glm::radians(10.0))) {
            out_sharp_edges.push_back({static_cast<int>(entry.first.first), static_cast<int>(entry.first.second)});
        }
    }
    for (const GEO::index_t facet : mesh.facets) {
        std::vector<int> corners;
        for (GEO::index_t i = 0; i < mesh.facets.nb_corners(facet); ++i) {
            corners.push_back(static_cast<int>(mesh.facets.vertex(facet, i)));
        }
        solid.add(corners, find(static_cast<int>(facet)));
    }
    return solid;
}

} // anonymous namespace

// Convex solids with three faces at each vertex. Where at most two edges of a vertex are beveled the result is the solid
// behind the bevel planes; turned inside out, the same corners are concave.
TEST(BevelCorners, clipped_boxes)
{
    Random random{5};
    Counts counts;
    int    exact_count = 0;
    for (int i = 0; i < 60; ++i) {
        const Solid solid = make_clipped_box(random);
        for (const double share : {0.3, 0.6, 1.0}) {
            std::vector<std::pair<int, int>> picked = pick_edges(solid, random, share);
            if (picked.empty()) {
                continue;
            }
            std::map<int, int> count_at;
            bool               is_exact = true;
            for (const std::pair<int, int>& edge : picked) {
                is_exact = is_exact && (++count_at[edge.first] <= 2) && (++count_at[edge.second] <= 2);
            }
            const Edge_set edges  = to_edge_set(picked);
            double         volume = 0.0;
            double         twist  = 0.0;
            for (const Facing facing : {Facing::outward, Facing::inward}) {
                SCOPED_TRACE(testing::Message{} << "box " << i << ", share " << share << ", " << get_name(facing));
                const Geometry_ptr source = to_geometry(solid, facing);
                const Geometry_ptr result = expect_planar_bevels(*source, edges, {.loop_slide = false}, {.is_convex = (facing == Facing::outward)}, counts);
                if (result) {
                    // The space around the solid gets the same bevel.
                    volume = (facing == Facing::outward) ? get_volume(*result) : (volume + get_volume(*result));
                    twist += get_twist_volume(*result);
                    EXPECT_NEAR((facing == Facing::outward) ? 0.0 : volume, 0.0, 2.0e-6 + twist);
                }
                if (is_exact && (facing == Facing::outward) && result) {
                    Bevel_edges_result report;
                    const Geometry_ptr again = bevel(*source, edges, {.amount = 0.02f, .loop_slide = false, .between = Bevel_between::planar}, report);
                    if (report.amount_limit > 0.03f) {
                        EXPECT_NEAR(get_volume(*again), get_chamfered_volume(solid, picked, 0.02), 2.0e-6);
                        ++exact_count;
                    }
                }
            }
        }
    }
    EXPECT_GT(counts.runs, 600);
    EXPECT_GT(exact_count, 40);
    EXPECT_EQ(counts.bent_vertex_facets, 0u);
}

// The same with other options: the planes hold with loop slide, segments and the width type, which give up the width.
TEST(BevelCorners, clipped_boxes_options)
{
    Random random{6};
    Counts counts;
    for (int i = 0; i < 40; ++i) {
        const Solid    solid = make_clipped_box(random);
        const Edge_set edges = to_edge_set(pick_edges(solid, random, 0.5));
        if (edges.empty()) {
            continue;
        }
        for (const Facing facing : {Facing::outward, Facing::inward}) {
            const Geometry_ptr source = to_geometry(solid, facing);
            for (const Bevel_edges_options& options : {
                Bevel_edges_options{.loop_slide = true},
                Bevel_edges_options{.loop_slide = false, .segments = 2 + random.get_int(3)},
                Bevel_edges_options{.loop_slide = false, .segments = 2, .profile = 0.0f},
                Bevel_edges_options{.offset_type = Bevel_offset_type::width, .loop_slide = false}
            }) {
                SCOPED_TRACE(testing::Message{} << "box " << i << ", " << get_name(facing) << ", slide " << options.loop_slide << ", segments " << options.segments << ", type " << static_cast<int>(options.offset_type));
                const bool is_chamfer = (options.segments == 1) || (options.profile == 0.0f);
                static_cast<void>(expect_planar_bevels(*source, edges, options, {.is_convex = (facing == Facing::outward) && !options.loop_slide && is_chamfer, .has_width = false}, counts));
            }
        }
    }
    EXPECT_GT(counts.runs, 500);
}

// Every face as a fan of triangles: the solid of the faces as they were.
TEST(BevelCorners, clipped_boxes_of_triangles)
{
    Random random{8};
    Counts counts;
    for (int i = 0; i < 40; ++i) {
        const Solid                            solid  = make_clipped_box(random);
        const Solid                            fans   = triangulated(solid, random);
        const Edge_set                         edges  = to_edge_set(pick_edges(solid, random, 0.5));
        if (edges.empty()) {
            continue;
        }
        for (const Facing facing : {Facing::outward, Facing::inward}) {
            SCOPED_TRACE(testing::Message{} << "box " << i << ", " << get_name(facing));
            const Geometry_ptr source = to_geometry(fans, facing);
            static_cast<void>(expect_planar_bevels(*source, edges, {.loop_slide = false}, {.is_convex = (facing == Facing::outward)}, counts));
            Bevel_edges_result report;
            Bevel_edges_result fan_report;
            const Bevel_edges_options options{.amount = 0.01f, .loop_slide = false, .between = Bevel_between::planar};
            const Geometry_ptr whole = bevel(*to_geometry(solid, facing), edges, options, report);
            const Geometry_ptr parts = bevel(*source,                     edges, options, fan_report);
            if ((report.amount_limit > 0.02f) && (fan_report.amount_limit > 0.02f)) {
                EXPECT_NEAR(get_volume(*parts), get_volume(*whole), 1.0e-6);
            }
        }
    }
    EXPECT_GT(counts.runs, 120);
    EXPECT_EQ(counts.bent_vertex_facets, 0u);
}

// A second bevel of the beveled solid: its vertices have three to five edges, of all the kinds of the first bevel.
TEST(BevelCorners, second_bevels)
{
    Random random{9};
    Counts counts;
    Counts second_counts;
    for (int i = 0; i < 100; ++i) {
        const Solid    solid = make_clipped_box(random);
        const Edge_set edges = to_edge_set(pick_edges(solid, random, 0.5));
        if (edges.empty()) {
            continue;
        }
        for (const Facing facing : {Facing::outward, Facing::inward}) {
            SCOPED_TRACE(testing::Message{} << "box " << i << ", " << get_name(facing));
            const Geometry_ptr first = expect_planar_bevels(*to_geometry(solid, facing), edges, {.loop_slide = false}, {.is_convex = (facing == Facing::outward)}, counts);
            if (!first) {
                continue;
            }
            std::vector<std::pair<int, int>> sharp_edges;
            const Solid                      beveled = to_solid(*first, sharp_edges);
            Edge_set                         second_edges;
            for (const std::pair<int, int>& edge : sharp_edges) {
                if (random.get(0.0, 1.0) < 0.4) {
                    second_edges.insert({static_cast<GEO::index_t>(edge.first), static_cast<GEO::index_t>(edge.second)});
                }
            }
            if (second_edges.empty()) {
                continue;
            }
            SCOPED_TRACE("the second bevel");
            static_cast<void>(expect_planar_bevels(*to_geometry(beveled, Facing::outward), second_edges, {.loop_slide = false}, {.least_limit = 0.003f}, second_counts));
        }
    }
    EXPECT_GT(second_counts.runs, 120);
}

// Four to eight faces at the apex, so none, one, two and more unbeveled edges between two beveled ones; with a star as the
// base every second edge at the apex is concave.
TEST(BevelCorners, pyramids)
{
    Random random{7};
    Counts counts;
    for (int i = 0; i < 80; ++i) {
        const int   count = 4 + random.get_int(4);
        const Base  base  = ((i % 2) == 0) ? Base::convex : Base::star;
        const Solid solid = make_pyramid(random, (base == Base::star) ? (2 * ((count / 2) + 1)) : count, base);
        const int   apex  = static_cast<int>(solid.points.size()) - 1;
        const Solid fans  = triangulated(solid, random);
        for (int round = 0; round < 4; ++round) {
            Edge_set edges;
            for (const std::pair<int, int>& edge : get_edges(solid)) {
                if (random.get(0.0, 1.0) < ((edge.second == apex) ? 0.5 : 0.15)) {
                    edges.insert({static_cast<GEO::index_t>(edge.first), static_cast<GEO::index_t>(edge.second)});
                }
            }
            if (edges.empty()) {
                continue;
            }
            for (const Facing facing : {Facing::outward, Facing::inward}) {
                SCOPED_TRACE(testing::Message{} << "pyramid " << i << ", round " << round << ", " << get_name(facing));
                const Bevel_edges_options options{.loop_slide = ((round % 2) == 1)};
                static_cast<void>(expect_planar_bevels(*to_geometry((round < 2) ? solid : fans, facing), edges, options, {.is_convex = (base == Base::convex) && (facing == Facing::outward) && !options.loop_slide, .has_width = !options.loop_slide}, counts));
            }
        }
    }
    EXPECT_GT(counts.runs, 900);
    EXPECT_GT(counts.limits, 300);
    EXPECT_EQ(counts.bent_vertex_facets, 0u); // those of more than three corners in no plane are divided
}

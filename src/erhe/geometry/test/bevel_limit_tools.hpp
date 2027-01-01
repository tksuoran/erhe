#pragma once

// Checks of Bevel_edges_result::amount_limit from both sides (doc/erhe/geometry.md "Bevel limit"), shared by the bevel tests.

#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/bevel_edges.hpp"

#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace bevel_limit_test {

using erhe::geometry::Geometry;
using erhe::geometry::operation::Bevel_edges_options;
using erhe::geometry::operation::Bevel_edges_result;
using erhe::geometry::operation::Bevel_overlap;

using Edge_set = std::set<std::pair<GEO::index_t, GEO::index_t>>;

[[nodiscard]] inline auto get_point(const Geometry& geometry, const GEO::index_t vertex) -> glm::dvec3
{
    const GEO::vec3f p = erhe::geometry::get_pointf(geometry.get_mesh().vertices, vertex);
    return glm::dvec3{p.x, p.y, p.z};
}

[[nodiscard]] inline auto get_facet_points(const Geometry& geometry, const GEO::index_t facet) -> std::vector<glm::dvec3>
{
    std::vector<glm::dvec3> points;
    for (GEO::index_t i = 0; i < geometry.get_mesh().facets.nb_corners(facet); ++i) {
        points.push_back(get_point(geometry, geometry.get_mesh().facets.vertex(facet, i)));
    }
    return points;
}

[[nodiscard]] inline auto get_vector_area(const std::vector<glm::dvec3>& points) -> glm::dvec3
{
    glm::dvec3 sum{0.0};
    for (std::size_t i = 1; (i + 1) < points.size(); ++i) {
        sum += glm::cross(points[i] - points[0], points[i + 1] - points[0]);
    }
    return 0.5 * sum;
}

[[nodiscard]] inline auto is_bevel_facet(const Geometry& geometry, const GEO::index_t facet) -> bool
{
    const std::span<const uint64_t> tags = geometry.get_facet_tags();
    return (facet < tags.size()) && ((tags[facet] & geometry.get_facet_tag_names().get_mask(erhe::geometry::c_tag_bevel)) != 0);
}

// What is wrong with a facet that faces along `normal`: an edge without length, a corner folded back, turned over, or
// crossing itself. Empty when it is sound.
[[nodiscard]] inline auto describe_unsound_facet(const std::vector<glm::dvec3>& points, const glm::dvec3& normal) -> std::string
{
    const std::size_t n = points.size();
    if (n < 3) {
        return "fewer than three corners";
    }
    const glm::dvec3 u = glm::normalize(glm::cross(normal, (std::abs(normal.x) < 0.9) ? glm::dvec3{1.0, 0.0, 0.0} : glm::dvec3{0.0, 1.0, 0.0}));
    const glm::dvec3 v = glm::cross(normal, u);
    std::vector<glm::dvec2> flat;
    for (const glm::dvec3& p : points) {
        flat.push_back(glm::dvec2{glm::dot(p, u), glm::dot(p, v)});
    }
    const auto cross = [](const glm::dvec2& a, const glm::dvec2& b) -> double { return (a.x * b.y) - (a.y * b.x); };
    for (std::size_t i = 0; i < n; ++i) {
        const glm::dvec2 in  = flat[i] - flat[(i + n - 1) % n];
        const glm::dvec2 out = flat[(i + 1) % n] - flat[i];
        if (glm::length(out) == 0.0) {
            return "an edge without length";
        }
        if ((glm::dot(in, out) < 0.0) && (std::abs(cross(in, out)) <= (1.0e-6 * glm::length(in) * glm::length(out)))) {
            return "a corner folded back";
        }
    }
    if (!(glm::dot(get_vector_area(points), normal) > 0.0)) {
        return "turned over";
    }
    for (std::size_t i = 0; i < n; ++i) {
        for (std::size_t j = i + 2; j < n; ++j) {
            if ((i == 0) && (j == (n - 1))) {
                continue;
            }
            const glm::dvec2& a  = flat[i];
            const glm::dvec2& b  = flat[(i + 1) % n];
            const glm::dvec2& c  = flat[j];
            const glm::dvec2& d  = flat[(j + 1) % n];
            const double      d1 = cross(b - a, c - a);
            const double      d2 = cross(b - a, d - a);
            const double      d3 = cross(d - c, a - c);
            const double      d4 = cross(d - c, b - c);
            const double      t  = 1.0e-12 * glm::length(b - a) * glm::length(d - c);
            if ((((d1 > t) && (d2 < -t)) || ((d1 < -t) && (d2 > t))) && (((d3 > t) && (d4 < -t)) || ((d3 < -t) && (d4 > t)))) {
                return "crosses itself";
            }
        }
    }
    return {};
}

// The first facet that is unsound, each against the way it faces in `reference` (the same bevel at a small amount, so the
// same facets).
[[nodiscard]] inline auto describe_unsound(const Geometry& reference, const Geometry& result, const std::set<GEO::index_t>& skipped = {}) -> std::string
{
    const GEO::Mesh& mesh = result.get_mesh();
    if (mesh.facets.nb() != reference.get_mesh().facets.nb()) {
        return "the facet count differs from the one at a small amount";
    }
    for (const GEO::index_t facet : mesh.facets) {
        if (mesh.facets.nb_corners(facet) != reference.get_mesh().facets.nb_corners(facet)) {
            return "facet " + std::to_string(facet) + " has other corners than at a small amount";
        }
        const glm::dvec3 area = get_vector_area(get_facet_points(reference, facet));
        if (!(glm::length(area) > 0.0) || skipped.contains(facet)) {
            continue;
        }
        const std::string problem = describe_unsound_facet(get_facet_points(result, facet), glm::normalize(area));
        if (!problem.empty()) {
            return "facet " + std::to_string(facet) + (is_bevel_facet(result, facet) ? " (bevel): " : ": ") + problem;
        }
    }
    return {};
}

enum class Closed : unsigned int { required, not_required };

// A vertex facet of more than three corners is bent where they are in no plane: all: looked at as any facet; planar: only
// those that are planar, and no slivers.
enum class Vertex_facets : unsigned int { all, planar };

// Two bevels that end almost at one place of an edge share a vertex there (doc/erhe/geometry.md "Bevel corners"): a corner of
// an edge facet is up to this share of the amount off its width, and the end of the facet turns by up to this tangent.
constexpr double c_one_place_width = 1.0e-2;
constexpr double c_one_place_turn  = 1.7453e-3; // 0.1 degrees, selection_angle_slack_degrees

// A triangle whose height is below this share of its longest side is a sliver.
constexpr double c_sliver = 1.0e-3;

// The vertex facets of a report whose corners are in no plane, and its slivers.
[[nodiscard]] inline auto get_bent_vertex_facets(const Geometry& geometry, const Bevel_edges_result& report, std::size_t* const out_sliver_count = nullptr) -> std::set<GEO::index_t>
{
    std::set<GEO::index_t> bent;
    std::size_t            sliver_count = 0;
    for (const GEO::index_t facet : report.vertex_facets) {
        const std::vector<glm::dvec3> points = get_facet_points(geometry, facet);
        const glm::dvec3              area   = get_vector_area(points);
        if (points.size() == 3) {
            // A triangle between two bevels that end almost at one place is thinner than float positions can tell.
            const double longest = std::max({glm::distance(points[0], points[1]), glm::distance(points[1], points[2]), glm::distance(points[2], points[0])});
            if ((2.0 * glm::length(area)) < (c_sliver * longest * longest)) {
                bent.insert(facet);
                ++sliver_count;
            }
        }
        if ((points.size() < 4) || !(glm::length(area) > 0.0)) {
            continue;
        }
        const glm::dvec3 normal = glm::normalize(area);
        double           low    = 0.0;
        double           high   = 0.0;
        double           size   = 0.0;
        for (const glm::dvec3& p : points) {
            low  = std::min(low,  glm::dot(p - points[0], normal));
            high = std::max(high, glm::dot(p - points[0], normal));
            size = std::max(size, glm::distance(p, points[0]));
        }
        if ((high - low) > (1.0e-3 * size)) {
            bent.insert(facet);
        }
    }
    if (out_sliver_count != nullptr) {
        *out_sliver_count = sliver_count;
    }
    return bent;
}

[[nodiscard]] inline auto is_closed(const Geometry& geometry) -> bool
{
    const GEO::Mesh&                                     mesh = geometry.get_mesh();
    std::map<std::pair<GEO::index_t, GEO::index_t>, int> directed;
    for (const GEO::index_t facet : mesh.facets) {
        for (GEO::index_t i = 0; i < mesh.facets.nb_corners(facet); ++i) {
            ++directed[{mesh.facets.vertex(facet, i), mesh.facets.vertex(facet, (i + 1) % mesh.facets.nb_corners(facet))}];
        }
    }
    for (const std::pair<const std::pair<GEO::index_t, GEO::index_t>, int>& entry : directed) {
        const std::map<std::pair<GEO::index_t, GEO::index_t>, int>::const_iterator twin = directed.find({entry.first.second, entry.first.first});
        if ((entry.second != 1) || (twin == directed.end()) || (twin->second != 1)) {
            return false;
        }
    }
    return true;
}

// Closed when required (every edge twice, in opposite directions), and no facet with a vertex twice, an edge without length
// or no area.
[[nodiscard]] inline auto describe_open_or_flat(const Geometry& geometry, const Closed closed) -> std::string
{
    const GEO::Mesh&                                    mesh = geometry.get_mesh();
    std::map<std::pair<GEO::index_t, GEO::index_t>, int> directed;
    for (const GEO::index_t facet : mesh.facets) {
        const GEO::index_t            n      = mesh.facets.nb_corners(facet);
        const std::vector<glm::dvec3> points = get_facet_points(geometry, facet);
        std::set<GEO::index_t>        vertices;
        double                        around = 0.0;
        for (GEO::index_t i = 0; i < n; ++i) {
            const GEO::index_t a = mesh.facets.vertex(facet, i);
            const GEO::index_t b = mesh.facets.vertex(facet, (i + 1) % n);
            ++directed[{a, b}];
            if (!vertices.insert(a).second) {
                return "facet " + std::to_string(facet) + ": a vertex twice";
            }
            const double length = glm::distance(points[i], points[(i + 1) % n]);
            if (length == 0.0) {
                return "facet " + std::to_string(facet) + ": an edge without length";
            }
            around += length;
        }
        if (!is_bevel_facet(geometry, facet) && (glm::length(get_vector_area(points)) < (1.0e-9 * around * around))) {
            return "facet " + std::to_string(facet) + ": no area";
        }
    }
    for (const std::pair<const std::pair<GEO::index_t, GEO::index_t>, int>& entry : directed) {
        if (closed == Closed::not_required) {
            break;
        }
        const std::map<std::pair<GEO::index_t, GEO::index_t>, int>::const_iterator twin = directed.find({entry.first.second, entry.first.first});
        if ((entry.second != 1) || (twin == directed.end()) || (twin->second != 1)) {
            return "edge " + std::to_string(entry.first.first) + " -> " + std::to_string(entry.first.second) + " is not shared by two facets";
        }
    }
    return {};
}

[[nodiscard]] inline auto is_same_mesh(const Geometry& a, const Geometry& b) -> bool
{
    const GEO::Mesh& mesh_a = a.get_mesh();
    const GEO::Mesh& mesh_b = b.get_mesh();
    if ((mesh_a.vertices.nb() != mesh_b.vertices.nb()) || (mesh_a.facets.nb() != mesh_b.facets.nb())) {
        return false;
    }
    for (const GEO::index_t vertex : mesh_a.vertices) {
        const GEO::vec3f p = erhe::geometry::get_pointf(mesh_a.vertices, vertex);
        const GEO::vec3f q = erhe::geometry::get_pointf(mesh_b.vertices, vertex);
        if (std::memcmp(&p, &q, sizeof(p)) != 0) {
            return false;
        }
    }
    for (const GEO::index_t facet : mesh_a.facets) {
        if (mesh_a.facets.nb_corners(facet) != mesh_b.facets.nb_corners(facet)) {
            return false;
        }
        for (GEO::index_t i = 0; i < mesh_a.facets.nb_corners(facet); ++i) {
            if (mesh_a.facets.vertex(facet, i) != mesh_b.facets.vertex(facet, i)) {
                return false;
            }
        }
    }
    return true;
}

class Limit_check
{
public:
    Bevel_edges_result report;             // of amount 0
    bool               has_limit   {false};
    bool               is_careful  {false}; // sound at 1.01 of the limit too
    bool               is_unsound_at_start{false}; // a facet is unsound at any amount
    std::size_t        bent_vertex_facets{0}; // left out with Vertex_facets::planar
    std::size_t        slivers{0};            // left out too
    std::string        problem;             // empty: the limit is right from both sides, and the clamped mesh is good
    std::unique_ptr<Geometry> clamped;      // with Bevel_overlap::clamp above the limit
};

// The limit from both sides: sound at 0.99 of it, not at 1.01 (or is_careful), and with clamp a mesh without facets of no
// area, closed as the source is, that is the same for every amount above.
[[nodiscard]] inline auto check_limit(const Geometry& source, const Edge_set& edges, Bevel_edges_options options, const Vertex_facets vertex_facets = Vertex_facets::all) -> Limit_check
{
    Limit_check check;
    const auto run = [&source, &edges, &options](const float amount, const Bevel_overlap overlap, Bevel_edges_result& report) -> std::unique_ptr<Geometry> {
        std::unique_ptr<Geometry> result = std::make_unique<Geometry>("bevel");
        options.amount  = amount;
        options.overlap = overlap;
        erhe::geometry::operation::bevel_edges(source, *result, edges, options, &report);
        return result;
    };
    const std::unique_ptr<Geometry> zero = run(0.0f, Bevel_overlap::allow, check.report);
    const float limit = check.report.amount_limit;
    check.has_limit = std::isfinite(limit);
    if (!check.has_limit) {
        return check;
    }
    if (!(limit > 0.0f)) {
        check.problem = "the limit is not above zero";
        return check;
    }
    Bevel_edges_result              report;
    const std::unique_ptr<Geometry> reference = run(0.01f * limit, Bevel_overlap::allow, report);
    const std::unique_ptr<Geometry> below     = run(0.99f * limit, Bevel_overlap::allow, report);
    if (report.amount_limit != limit) {
        check.problem = "the limit depends on the amount";
        return check;
    }
    const std::set<GEO::index_t> skipped = (vertex_facets == Vertex_facets::planar) ? get_bent_vertex_facets(*reference, report, &check.slivers) : std::set<GEO::index_t>{};
    check.bent_vertex_facets = skipped.size() - check.slivers;
    const std::string start_problem = describe_unsound(*reference, *reference, skipped);
    if (!start_problem.empty()) {
        check.is_unsound_at_start = true; // no matter of the limit
        check.problem             = "at 0.01 of the limit " + std::to_string(limit) + ": " + start_problem;
        return check;
    }
    const std::string below_problem = describe_unsound(*reference, *below, skipped);
    if (!below_problem.empty()) {
        check.problem = "at 0.99 of the limit " + std::to_string(limit) + ": " + below_problem;
        return check;
    }
    const std::unique_ptr<Geometry> above = run(1.01f * limit, Bevel_overlap::allow, report);
    check.is_careful = describe_unsound(*reference, *above, skipped).empty();

    Bevel_edges_result clamped_report;
    check.clamped = run(1.5f * limit, Bevel_overlap::clamp, clamped_report);
    const std::unique_ptr<Geometry> far_above = run(3.0f * limit, Bevel_overlap::clamp, report);
    if (clamped_report.amount_used != limit) {
        check.problem = "the clamped amount " + std::to_string(clamped_report.amount_used) + " is not the limit " + std::to_string(limit);
    } else if (!is_same_mesh(*check.clamped, *far_above)) {
        check.problem = "the clamped mesh depends on the amount";
    } else {
        const std::string clamped_problem = describe_open_or_flat(*check.clamped, is_closed(source) ? Closed::required : Closed::not_required);
        if (!clamped_problem.empty()) {
            check.problem = "clamped at the limit " + std::to_string(limit) + ": " + clamped_problem;
        }
    }
    return check;
}

} // namespace bevel_limit_test

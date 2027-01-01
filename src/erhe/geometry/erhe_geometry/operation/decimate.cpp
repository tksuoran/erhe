#include "erhe_geometry/operation/decimate.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/facet_tags.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/geogram_input.hpp"
#include "erhe_geometry/mesh_report.hpp"

#include <fmt/format.h>
#include <geogram/mesh/mesh.h>
#include <glm/glm.hpp>
#include <meshoptimizer.h>

#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <cmath>
#include <map>
#include <numeric>
#include <optional>
#include <set>
#include <vector>

namespace erhe::geometry::operation {

using surface::get_position;
using surface::Sharp_edge;

namespace {

constexpr float c_texcoord_weight = 0.5f; // of a texture coordinate beside a distance of the size of the mesh

// A vertex of the simplifier: a point as one group of facets sees it.
using Wedge_key = std::array<uint64_t, 5>; // vertex, tags, group, texture coordinate, side of a crease

// Triangles of a facet by ear clipping in its plane, as corner numbers within the facet.
void triangulate_facet(const GEO::Mesh& mesh, const GEO::index_t facet, std::vector<glm::dvec2>& points, std::vector<GEO::index_t>& ring, std::vector<GEO::index_t>& out_corners)
{
    const GEO::index_t count = mesh.facets.nb_corners(facet);
    const GEO::index_t first = mesh.facets.corners_begin(facet);
    if (count == 3) {
        for (GEO::index_t i = 0; i < 3; ++i) {
            out_corners.push_back(first + i);
        }
        return;
    }
    glm::dvec3 normal{0.0};
    for (GEO::index_t i = 0; i < count; ++i) {
        normal += glm::cross(get_position(mesh, mesh.facet_corners.vertex(first + i)), get_position(mesh, mesh.facet_corners.vertex(first + ((i + 1) % count))));
    }
    const glm::dvec3 size = glm::abs(normal);
    const int        drop = (size.x > size.y) ? ((size.x > size.z) ? 0 : 2) : ((size.y > size.z) ? 1 : 2);
    const double     flip = (normal[drop] < 0.0) ? -1.0 : 1.0;
    points.clear();
    ring  .clear();
    for (GEO::index_t i = 0; i < count; ++i) {
        const glm::dvec3 p = get_position(mesh, mesh.facet_corners.vertex(first + i));
        points.emplace_back(p[(drop + 1) % 3], flip * p[(drop + 2) % 3]);
        ring.push_back(i);
    }
    const auto cross = [](const glm::dvec2& a, const glm::dvec2& b, const glm::dvec2& c) { return ((b.x - a.x) * (c.y - a.y)) - ((b.y - a.y) * (c.x - a.x)); };
    while (ring.size() > 3) {
        std::size_t ear = 0; // a facet without an ear is not simple; any corner then
        for (std::size_t i = 0, n = ring.size(); i < n; ++i) {
            const glm::dvec2& a = points[ring[(i + n - 1) % n]];
            const glm::dvec2& b = points[ring[i]];
            const glm::dvec2& c = points[ring[(i + 1) % n]];
            if (!(cross(a, b, c) > 0.0)) {
                continue;
            }
            const bool is_free = std::ranges::none_of(ring, [&](const GEO::index_t k) {
                const glm::dvec2& p = points[k];
                return (p != a) && (p != b) && (p != c) && (cross(a, b, p) >= 0.0) && (cross(b, c, p) >= 0.0) && (cross(c, a, p) >= 0.0);
            });
            if (is_free) {
                ear = i;
                break;
            }
        }
        const std::size_t n = ring.size();
        out_corners.push_back(first + ring[(ear + n - 1) % n]);
        out_corners.push_back(first + ring[ear]);
        out_corners.push_back(first + ring[(ear + 1) % n]);
        ring.erase(ring.begin() + static_cast<std::ptrdiff_t>(ear));
    }
    for (const GEO::index_t i : ring) {
        out_corners.push_back(first + i);
    }
}

[[nodiscard]] auto check_input(const Geometry& source, const Decimate_options& options, const std::span<const uint32_t> facet_groups) -> std::string
{
    if ((options.target == Decimate_target::ratio) && !((options.ratio > 0.0f) && (options.ratio <= 1.0f))) {
        return fmt::format("The ratio is {}; it takes more than 0 and at most 1", options.ratio);
    }
    if ((options.target == Decimate_target::error) && !(std::isfinite(options.error) && (options.error >= 0.0f))) {
        return fmt::format("The error is {}; it takes 0 or more", options.error);
    }
    if (!facet_groups.empty() && (facet_groups.size() != source.get_mesh().facets.nb())) {
        return "The facet groups are not one for each facet";
    }
    if (find_non_finite_vertex(source.get_mesh()) != GEO::NO_INDEX) {
        return "The mesh has a point that is not finite";
    }
    return {};
}

[[nodiscard]] auto find_root(std::vector<GEO::index_t>& parents, GEO::index_t item) -> GEO::index_t
{
    while (parents[item] != item) {
        parents[item] = parents[parents[item]];
        item = parents[item];
    }
    return item;
}

// The normals the source shows: which side of a crease each corner is on, and the smooth normals.
class Source_normals
{
public:
    // Without corner normals in the source nothing is filled and is_used stays false.
    void read(const Geometry& source);

    [[nodiscard]] auto get_side  (GEO::index_t vertex, GEO::index_t corner) -> uint64_t;
    [[nodiscard]] auto get_smooth(GEO::index_t vertex, uint64_t side) const -> std::optional<glm::vec3>; // none: flat

    bool is_used{false};

private:
    std::vector<GEO::index_t>                             m_parents;   // of corners, joined across edges that are not creases
    std::vector<bool>                                     m_is_creased; // by vertex
    std::map<std::pair<GEO::index_t, uint64_t>, glm::vec3> m_smooth;     // sum over the corners of smooth facets
};

void Source_normals::read(const Geometry& source)
{
    const GEO::Mesh&       mesh       = source.get_mesh();
    const Mesh_attributes& attributes = source.get_attributes();
    for (const GEO::index_t corner : mesh.facet_corners) {
        is_used = is_used || attributes.corner_normal.try_get(corner).has_value();
    }
    if (!is_used) {
        return;
    }
    std::vector<GEO::vec3f> shown  (mesh.facet_corners.nb(), GEO::vec3f{0.0f, 0.0f, 0.0f});
    std::vector<bool>       is_flat(mesh.facets.nb(), true); // every corner shows the normal of the facet
    m_parents.resize(mesh.facet_corners.nb());
    std::iota(m_parents.begin(), m_parents.end(), GEO::index_t{0});
    m_is_creased.assign(mesh.vertices.nb(), false);
    for (const GEO::index_t facet : mesh.facets) {
        const glm::dvec3 n = surface::get_unit_normal(mesh, facet);
        const GEO::vec3f facet_normal{static_cast<float>(n.x), static_cast<float>(n.y), static_cast<float>(n.z)};
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            shown[corner] = resolve_raw_corner_frame(mesh, attributes, facet, corner, Normal_style::corner_normals).normal;
            is_flat[facet] = is_flat[facet] && are_normals_welded(shown[corner], facet_normal);
        }
    }
    std::vector<GEO::index_t> at_end;
    for (const GEO::index_t edge : mesh.edges) {
        bool is_any_smooth = false;
        for (const GEO::index_t facet : source.get_edge_facets(edge)) {
            is_any_smooth = is_any_smooth || !is_flat[facet];
        }
        // A hard edge between two flat facets needs no seam: the result facets are flat there anyway.
        const bool is_crease = is_any_smooth && is_hard_edge(source, edge, shown);
        for (GEO::index_t end = 0; end < 2; ++end) {
            const GEO::index_t vertex = mesh.edges.vertex(edge, end);
            if (is_crease) {
                m_is_creased[vertex] = true;
                continue;
            }
            at_end.clear();
            for (const GEO::index_t facet : source.get_edge_facets(edge)) {
                for (const GEO::index_t corner : mesh.facets.corners(facet)) {
                    if (mesh.facet_corners.vertex(corner) == vertex) {
                        at_end.push_back(corner);
                    }
                }
            }
            for (const GEO::index_t corner : at_end) {
                m_parents[find_root(m_parents, corner)] = find_root(m_parents, at_end.front());
            }
        }
    }
    for (const GEO::index_t facet : mesh.facets) {
        if (is_flat[facet]) {
            continue;
        }
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
            m_smooth[{vertex, get_side(vertex, corner)}] += glm::vec3{shown[corner].x, shown[corner].y, shown[corner].z};
        }
    }
}

auto Source_normals::get_side(const GEO::index_t vertex, const GEO::index_t corner) -> uint64_t
{
    return (is_used && m_is_creased[vertex]) ? (uint64_t{find_root(m_parents, corner)} + 1) : 0;
}

auto Source_normals::get_smooth(const GEO::index_t vertex, const uint64_t side) const -> std::optional<glm::vec3>
{
    const auto i = m_smooth.find({vertex, side});
    if ((i == m_smooth.end()) || !(glm::length(i->second) > 0.0f)) {
        return {};
    }
    return glm::normalize(i->second);
}

class Topology
{
public:
    bool        is_closed      {false}; // every edge in two triangles that run opposite ways
    std::size_t component_count{0};
    std::size_t vertex_count   {0};
    std::size_t edge_count     {0};
    std::size_t triangle_count {0};

    // The same surface: closed, as many components and the same Euler characteristic.
    [[nodiscard]] auto keeps(const Topology& source) const -> bool
    {
        return
            is_closed &&
            (component_count == source.component_count) &&
            ((vertex_count + triangle_count + source.edge_count) == (source.vertex_count + source.triangle_count + edge_count));
    }
};

[[nodiscard]] auto get_topology(const std::span<const GEO::index_t> triangle_vertices) -> Topology
{
    std::map<std::pair<GEO::index_t, GEO::index_t>, std::pair<int, int>> uses; // count, sum of directions
    std::map<GEO::index_t, GEO::index_t>                                 index_of;
    std::vector<GEO::index_t>                                            parents;
    const auto get_index = [&](const GEO::index_t vertex) {
        const auto [entry, is_new] = index_of.try_emplace(vertex, static_cast<GEO::index_t>(parents.size()));
        if (is_new) {
            parents.push_back(entry->second);
        }
        return entry->second;
    };
    std::set<std::array<GEO::index_t, 3>> triangles;
    bool is_doubled = false; // two triangles of the same vertices enclose nothing
    for (std::size_t i = 0; (i + 2) < triangle_vertices.size(); i += 3) {
        std::array<GEO::index_t, 3> sorted{triangle_vertices[i], triangle_vertices[i + 1], triangle_vertices[i + 2]};
        std::ranges::sort(sorted);
        is_doubled = !triangles.insert(sorted).second || is_doubled;
        for (std::size_t k = 0; k < 3; ++k) {
            const GEO::index_t a = triangle_vertices[i + k];
            const GEO::index_t b = triangle_vertices[i + ((k + 1) % 3)];
            std::pair<int, int>& use = uses[{std::min(a, b), std::max(a, b)}];
            ++use.first;
            use.second += (a < b) ? 1 : -1;
            const GEO::index_t a_index = get_index(a);
            const GEO::index_t b_index = get_index(b);
            parents[find_root(parents, a_index)] = find_root(parents, b_index);
        }
    }
    Topology topology;
    topology.is_closed = !is_doubled && !uses.empty() && std::ranges::all_of(uses, [](const auto& entry) { return (entry.second.first == 2) && (entry.second.second == 0); });
    for (GEO::index_t i = 0, end = static_cast<GEO::index_t>(parents.size()); i < end; ++i) {
        topology.component_count += (find_root(parents, i) == i) ? 1 : 0;
    }
    topology.vertex_count   = parents.size();
    topology.edge_count     = uses.size();
    topology.triangle_count = triangle_vertices.size() / 3;
    return topology;
}

} // anonymous namespace

void decimate_by_simplification(
    const Geometry&                 source,
    Geometry&                       destination,
    const Decimate_options&         options,
    const std::span<const uint32_t> facet_groups,
    Decimate_result* const          result
)
{
    Decimate_result report;
    const auto finish = [&]() {
        if (result != nullptr) {
            *result = std::move(report);
        }
    };
    report.refusal = check_input(source, options, facet_groups);
    if (!report.refusal.empty()) {
        finish();
        return;
    }
    const GEO::Mesh&                source_mesh  = source.get_mesh();
    const std::span<const uint64_t> tags         = source.get_facet_tags();
    const GEO::index_t              facet_count  = source_mesh.facets.nb();

    std::vector<glm::dvec2>        points;
    std::vector<GEO::index_t>      ring;
    std::vector<GEO::index_t>      corners;        // three for each triangle
    std::vector<GEO::index_t>      corner_facets;  // of each of them
    for (const GEO::index_t facet : source_mesh.facets) {
        if (source_mesh.facets.nb_corners(facet) < 3) {
            continue;
        }
        triangulate_facet(source_mesh, facet, points, ring, corners);
        corner_facets.resize(corners.size(), facet);
    }
    report.source_triangle_count = corners.size() / 3;

    Source_normals normals;
    if (source.has_edge_connectivity()) {
        normals.read(source);
    }

    std::map<Wedge_key, unsigned int> wedge_of;
    std::vector<unsigned int>         indices;
    std::vector<std::size_t>          wedge_corner;  // the first place in `corners` of each wedge
    std::vector<float>                positions;
    std::vector<float>                texcoords;
    for (std::size_t i = 0, end = corners.size(); i < end; ++i) {
        const GEO::index_t              corner = corners[i];
        const GEO::index_t              facet  = corner_facets[i];
        const GEO::index_t              vertex = source_mesh.facet_corners.vertex(corner);
        const std::optional<GEO::vec2f> uv     = source.get_attributes().corner_texcoord_0.try_get(corner);
        const GEO::vec2f                read   = uv.value_or(GEO::vec2f{0.0f, 0.0f});
        const GEO::vec2f                value  {read.x + 0.0f, read.y + 0.0f}; // -0 is 0, not a seam
        const Wedge_key key{
            vertex,
            tags.empty() ? 0 : tags[facet],
            facet_groups.empty() ? 0 : facet_groups[facet],
            (static_cast<uint64_t>(std::bit_cast<uint32_t>(value.x)) << 32) | std::bit_cast<uint32_t>(value.y),
            normals.get_side(vertex, corner)
        };
        const auto [entry, is_new] = wedge_of.try_emplace(key, static_cast<unsigned int>(wedge_corner.size()));
        if (is_new) {
            wedge_corner.push_back(i);
            const GEO::vec3f p = get_pointf(source_mesh.vertices, vertex);
            positions.insert(positions.end(), {p.x, p.y, p.z});
            texcoords.insert(texcoords.end(), {value.x, value.y});
        }
        indices.push_back(entry->second);
    }

    std::size_t target_index_count = 0;
    float       target_error       = FLT_MAX;
    unsigned int flags             = 0;
    if (options.target == Decimate_target::ratio) {
        target_index_count = 3 * static_cast<std::size_t>(std::llround(static_cast<double>(options.ratio) * static_cast<double>(report.source_triangle_count)));
    } else {
        target_error = options.error;
        flags |= meshopt_SimplifyErrorAbsolute;
    }
    if (options.borders == Decimate_borders::locked) {
        flags |= meshopt_SimplifyLockBorder;
    }
    if (options.target == Decimate_target::ratio) {
        report.target_triangle_count = target_index_count / 3;
    }

    std::vector<GEO::index_t> triangle_vertices;
    const auto get_vertex_topology = [&](const std::span<const unsigned int> wedges) {
        triangle_vertices.clear();
        for (const unsigned int wedge : wedges) {
            triangle_vertices.push_back(source_mesh.facet_corners.vertex(corners[wedge_corner[wedge]]));
        }
        return get_topology(triangle_vertices);
    };
    std::vector<unsigned int> simplified;
    const auto simplify = [&](const std::size_t index_count) {
        const std::array<float, 2> weights{c_texcoord_weight, c_texcoord_weight};
        simplified.resize(indices.size());
        simplified.resize(
            meshopt_simplifyWithAttributes(
                simplified.data(), indices.data(), indices.size(),
                positions.data(), wedge_corner.size(), 3 * sizeof(float),
                texcoords.data(), 2 * sizeof(float), weights.data(), weights.size(),
                nullptr, std::min(index_count, indices.size()), target_error, flags, nullptr
            )
        );
    };
    if (!indices.empty()) {
        simplify(target_index_count);
        const Topology source_topology = get_vertex_topology(indices);
        // The collapses of meshoptimizer do not check the link condition, so they can pinch a closed surface.
        if (source_topology.is_closed && !get_vertex_topology(simplified).keeps(source_topology)) {
            // The count reached is not monotonic in the count asked, so counts are asked from below in small steps
            // until they pass the smallest surface found.
            std::vector<unsigned int> kept = indices;
            // With a distance as the target, every count up to the one reached gives the same result.
            const std::size_t asked = (options.target == Decimate_target::error) ? simplified.size() : std::min(target_index_count, indices.size());
            const auto        next  = [](const std::size_t count) { return count + std::max<std::size_t>(2, count / 16); };
            for (std::size_t count = next(asked / 3); count < (kept.size() / 3); count = next(count)) {
                simplify(3 * count);
                if ((simplified.size() < kept.size()) && get_vertex_topology(simplified).keeps(source_topology)) {
                    kept = simplified;
                }
            }
            simplified.swap(kept);
        }
    }

    Geometry made{"decimate"}; // the destination stays empty when the result is refused
    made.copy_with_transform(source, GEO::create_scaling_matrix(1.0f));
    GEO::Mesh&       mesh       = made.get_mesh();
    Mesh_attributes& attributes = made.get_attributes();
    for (std::size_t i = 0; (i + 2) < simplified.size(); i += 3) {
        const GEO::index_t triangle = mesh.facets.create_polygon(3);
        mesh.facets.attributes().copy_item(triangle, corner_facets[wedge_corner[simplified[i]]]);
        attributes.facet_normal   .unset(triangle);
        attributes.facet_tangent  .unset(triangle);
        attributes.facet_bitangent.unset(triangle);
        for (GEO::index_t k = 0; k < 3; ++k) {
            const std::size_t  from   = wedge_corner[simplified[i + k]];
            const GEO::index_t corner = mesh.facets.corner(triangle, k);
            mesh.facets.set_vertex(triangle, k, source_mesh.facet_corners.vertex(corners[from]));
            mesh.facet_corners.attributes().copy_item(corner, corners[from]);
            attributes.corner_normal   .unset(corner);
            attributes.corner_tangent  .unset(corner);
            attributes.corner_bitangent.unset(corner);
        }
        if (!normals.is_used) {
            continue;
        }
        const glm::dvec3 facet_normal = surface::get_unit_normal(mesh, triangle);
        for (GEO::index_t k = 0; k < 3; ++k) {
            const std::size_t  from   = wedge_corner[simplified[i + k]];
            const GEO::index_t vertex = source_mesh.facet_corners.vertex(corners[from]);
            const glm::vec3    normal = normals.get_smooth(vertex, normals.get_side(vertex, corners[from])).value_or(glm::vec3{facet_normal});
            if (glm::length(normal) > 0.0f) {
                attributes.corner_normal.set(mesh.facets.corner(triangle, k), GEO::vec3f{normal.x, normal.y, normal.z});
            }
        }
    }
    report.triangle_count = simplified.size() / 3;
    for (const GEO::index_t vertex : mesh.vertices) {
        attributes.vertex_normal.unset(vertex);
    }

    std::vector<Sharp_edge> sharp_edges;
    if (source.has_edge_connectivity()) {
        for (const GEO::index_t edge : source_mesh.edges) {
            const std::optional<float> sharpness = source.get_attributes().edge_sharpness.try_get(edge);
            if (sharpness.has_value()) {
                sharp_edges.push_back(Sharp_edge{.a = source_mesh.edges.vertex(edge, 0), .b = source_mesh.edges.vertex(edge, 1), .sharpness = sharpness.value()});
            }
        }
    }
    std::set<GEO::index_t> old_facets;
    for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
        old_facets.insert(facet);
    }
    static_cast<void>(surface::finish_surface(made, old_facets, sharp_edges));

    Mesh_report_scratch scratch;
    Mesh_report         before;
    Mesh_report         after;
    compute_mesh_report(source,      scratch, before);
    compute_mesh_report(made,   scratch, after);
    if (before.closed && !after.closed) {
        report.refusal = "The simplifier opened the closed mesh";
    } else {
        destination.copy_with_transform(made, GEO::create_scaling_matrix(1.0f));
    }
    finish();
}

} // namespace erhe::geometry::operation

#include "erhe_geometry/operation/decimate.hpp"
#include "erhe_geometry/operation/surface_tools.hpp"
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
#include <set>
#include <vector>

namespace erhe::geometry::operation {

using surface::get_position;
using surface::Sharp_edge;

namespace {

constexpr float c_texcoord_weight = 0.5f; // of a texture coordinate beside a distance of the size of the mesh

// A vertex of the simplifier: a point as one group of facets sees it.
using Wedge_key = std::array<uint64_t, 4>; // vertex, tags, group, texture coordinate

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
        const GEO::vec2f                value  = uv.value_or(GEO::vec2f{0.0f, 0.0f});
        const Wedge_key key{
            vertex,
            tags.empty() ? 0 : tags[facet],
            facet_groups.empty() ? 0 : facet_groups[facet],
            (static_cast<uint64_t>(std::bit_cast<uint32_t>(value.x)) << 32) | std::bit_cast<uint32_t>(value.y)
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
    std::vector<unsigned int> simplified(indices.size());
    if (!indices.empty()) {
        const std::array<float, 2> weights{c_texcoord_weight, c_texcoord_weight};
        simplified.resize(
            meshopt_simplifyWithAttributes(
                simplified.data(), indices.data(), indices.size(),
                positions.data(), wedge_corner.size(), 3 * sizeof(float),
                texcoords.data(), 2 * sizeof(float), weights.data(), weights.size(),
                nullptr, std::min(target_index_count, indices.size()), target_error, flags, nullptr
            )
        );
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

#include "erhe_geometry/mesh_report.hpp"

#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <limits>
#include <tuple>

namespace erhe::geometry {

namespace {

[[nodiscard]] auto find_root(std::vector<uint32_t>& parents, uint32_t i) -> uint32_t
{
    while (parents[i] != i) {
        parents[i] = parents[parents[i]];
        i = parents[i];
    }
    return i;
}

// The smaller index is the root, so the roots do not depend on the order of the joins.
void join(std::vector<uint32_t>& parents, const uint32_t a, const uint32_t b)
{
    const uint32_t root_a = find_root(parents, a);
    const uint32_t root_b = find_root(parents, b);
    parents[std::max(root_a, root_b)] = std::min(root_a, root_b);
}

[[nodiscard]] auto get_position(const GEO::Mesh& mesh, const GEO::index_t vertex) -> glm::dvec3
{
    const GEO::vec3f p = get_pointf(mesh.vertices, vertex);
    return glm::dvec3{p.x, p.y, p.z};
}

} // anonymous namespace

void compute_mesh_report(const Geometry& geometry, Mesh_report_scratch& scratch, Mesh_report& out_report)
{
    const GEO::Mesh&   mesh        = geometry.get_mesh();
    const GEO::index_t facet_count = mesh.facets.nb();

    out_report.closed                   = false;
    out_report.facet_count              = facet_count;
    out_report.boundary_edge_count      = 0;
    out_report.non_manifold_edge_count  = 0;
    out_report.inconsistent_edge_count  = 0;
    out_report.facet_without_area_count = 0;
    out_report.genus.reset();
    out_report.volume.reset();
    out_report.area       = 0.0;
    out_report.bounds_min = glm::vec3{0.0f};
    out_report.bounds_max = glm::vec3{0.0f};
    out_report.components.clear();

    scratch.edge_uses       .clear();
    scratch.corner_vertices .clear();
    scratch.corner_facets   .clear();
    scratch.facet_parents   .clear();
    scratch.corner_parents  .clear();
    scratch.facet_components.clear();
    scratch.component_last_edges.clear();

    glm::dvec3 bounds_min{ std::numeric_limits<double>::max()};
    glm::dvec3 bounds_max{-std::numeric_limits<double>::max()};
    for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
        scratch.facet_parents.push_back(facet);
        const uint32_t     first        = static_cast<uint32_t>(scratch.corner_vertices.size());
        const GEO::index_t corner_count = mesh.facets.nb_vertices(facet);
        for (GEO::index_t i = 0; i < corner_count; ++i) {
            const GEO::index_t vertex = mesh.facets.vertex(facet, i);
            scratch.corner_vertices.push_back(vertex);
            scratch.corner_facets  .push_back(facet);
            scratch.corner_parents .push_back(first + i);
            const glm::dvec3 p = get_position(mesh, vertex);
            bounds_min = glm::min(bounds_min, p);
            bounds_max = glm::max(bounds_max, p);
        }
    }
    if (scratch.corner_vertices.empty()) {
        bounds_min = glm::dvec3{0.0};
        bounds_max = glm::dvec3{0.0};
    }
    out_report.bounds_min = glm::vec3{bounds_min};
    out_report.bounds_max = glm::vec3{bounds_max};

    // Area, facets without area, volume and the edge uses. Tetrahedra against a point of the mesh keep the precision.
    const glm::dvec3 reference = 0.5 * (bounds_min + bounds_max);
    double           volume    = 0.0;
    uint32_t         first     = 0;
    for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
        const uint32_t corner_count = mesh.facets.nb_vertices(facet);
        glm::dvec3 vector_area{0.0};
        if (corner_count >= 3) {
            const glm::dvec3 origin = get_position(mesh, scratch.corner_vertices[first]);
            for (uint32_t i = 1; (i + 1) < corner_count; ++i) {
                const glm::dvec3 b = get_position(mesh, scratch.corner_vertices[first + i]);
                const glm::dvec3 c = get_position(mesh, scratch.corner_vertices[first + i + 1]);
                vector_area += glm::cross(b - origin, c - origin);
                volume      += glm::dot(origin - reference, glm::cross(b - reference, c - reference));
            }
        }
        const double length = glm::length(vector_area);
        out_report.area += 0.5 * length;
        if (length == 0.0) {
            ++out_report.facet_without_area_count;
        }
        for (uint32_t i = 0; i < corner_count; ++i) {
            const uint32_t     corner = first + i;
            const uint32_t     next   = first + ((i + 1) % corner_count);
            const GEO::index_t a      = scratch.corner_vertices[corner];
            const GEO::index_t b      = scratch.corner_vertices[next];
            if (a == b) { // a repeated corner is no edge: the two corners are one
                join(scratch.corner_parents, corner, next);
                continue;
            }
            scratch.edge_uses.push_back(
                Mesh_report_scratch::Edge_use{
                    .low_vertex  = std::min(a, b),
                    .high_vertex = std::max(a, b),
                    .corner      = corner,
                    .next_corner = next,
                    .facet       = facet
                }
            );
        }
        first += corner_count;
    }

    std::sort(
        scratch.edge_uses.begin(), scratch.edge_uses.end(),
        [](const Mesh_report_scratch::Edge_use& a, const Mesh_report_scratch::Edge_use& b) -> bool {
            return std::tie(a.low_vertex, a.high_vertex, a.corner) < std::tie(b.low_vertex, b.high_vertex, b.corner);
        }
    );
    const std::size_t use_count = scratch.edge_uses.size();
    const auto find_edge_end = [&scratch, use_count](const std::size_t begin) -> std::size_t {
        std::size_t end = begin + 1;
        while (
            (end < use_count) &&
            (scratch.edge_uses[end].low_vertex  == scratch.edge_uses[begin].low_vertex) &&
            (scratch.edge_uses[end].high_vertex == scratch.edge_uses[begin].high_vertex)
        ) {
            ++end;
        }
        return end;
    };

    // Facets are joined across edges with two uses, and the corners at each end of those into vertex fans.
    for (std::size_t begin = 0; begin < use_count; ) {
        const std::size_t end = find_edge_end(begin);
        if ((end - begin) == 2) {
            const Mesh_report_scratch::Edge_use& a = scratch.edge_uses[begin];
            const Mesh_report_scratch::Edge_use& b = scratch.edge_uses[begin + 1];
            join(scratch.facet_parents, a.facet, b.facet);
            const bool same_direction = scratch.corner_vertices[a.corner] == scratch.corner_vertices[b.corner];
            join(scratch.corner_parents, a.corner,      same_direction ? b.corner      : b.next_corner);
            join(scratch.corner_parents, a.next_corner, same_direction ? b.next_corner : b.corner);
        }
        begin = end;
    }

    for (GEO::index_t facet = 0; facet < facet_count; ++facet) {
        const uint32_t root = find_root(scratch.facet_parents, facet);
        if (root == facet) {
            scratch.facet_components.push_back(static_cast<uint32_t>(out_report.components.size()));
            out_report.components.push_back(Mesh_report_component{.closed = true});
        } else {
            scratch.facet_components.push_back(scratch.facet_components[root]); // the root is an earlier facet
        }
        ++out_report.components[scratch.facet_components[facet]].facet_count;
    }
    for (uint32_t corner = 0, end = static_cast<uint32_t>(scratch.corner_vertices.size()); corner < end; ++corner) {
        if (find_root(scratch.corner_parents, corner) == corner) {
            ++out_report.components[scratch.facet_components[scratch.corner_facets[corner]]].vertex_count;
        }
    }

    scratch.component_last_edges.assign(out_report.components.size(), std::numeric_limits<std::size_t>::max());
    for (std::size_t begin = 0; begin < use_count; ) {
        const std::size_t end   = find_edge_end(begin);
        const std::size_t count = end - begin;
        bool is_closed_edge = false;
        if (count == 1) {
            ++out_report.boundary_edge_count;
        } else if (count > 2) {
            ++out_report.non_manifold_edge_count;
        } else if (scratch.corner_vertices[scratch.edge_uses[begin].corner] == scratch.corner_vertices[scratch.edge_uses[begin + 1].corner]) {
            ++out_report.inconsistent_edge_count;
        } else {
            is_closed_edge = true;
        }
        for (std::size_t i = begin; i < end; ++i) {
            const uint32_t         component_index = scratch.facet_components[scratch.edge_uses[i].facet];
            Mesh_report_component& component       = out_report.components[component_index];
            if (!is_closed_edge) {
                component.closed = false;
            }
            if (scratch.component_last_edges[component_index] != begin) {
                scratch.component_last_edges[component_index] = begin;
                ++component.edge_count;
            }
        }
        begin = end;
    }

    out_report.closed = (facet_count > 0) &&
        (out_report.boundary_edge_count     == 0) &&
        (out_report.non_manifold_edge_count == 0) &&
        (out_report.inconsistent_edge_count == 0);

    int genus_sum = 0;
    for (Mesh_report_component& component : out_report.components) {
        if (!component.closed) {
            continue;
        }
        const int euler =
            static_cast<int>(component.vertex_count) - static_cast<int>(component.edge_count) + static_cast<int>(component.facet_count);
        component.genus = (2 - euler) / 2;
        genus_sum += component.genus.value();
    }
    if (out_report.closed) {
        out_report.genus  = genus_sum;
        out_report.volume = volume / 6.0;
    }
}

} // namespace erhe::geometry

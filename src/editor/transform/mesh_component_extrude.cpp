#include "transform/mesh_component_extrude.hpp"

#include "erhe_geometry/corner_frame.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/extrude_faces.hpp"
#include "erhe_verify/verify.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cmath>
#include <mutex>
#include <shared_mutex>
#include <unordered_map>
#include <utility>

namespace editor {

using erhe::geometry::Geometry;
using erhe::geometry::get_pointf;
using erhe::geometry::set_pointf;
using erhe::geometry::mesh_facet_normalf;

namespace {

// Orient (a, b) to match the traversal direction of an adjacent source facet, so the
// bridge quad (a, b, dup[b], dup[a]) winds consistently with the surrounding surface.
// Leaves (a, b) unchanged for a wholly free edge with no adjacent facet.
void orient_edge_with_facet(const Geometry& source, GEO::index_t& a, GEO::index_t& b)
{
    const GEO::index_t edge = source.get_edge(a, b);
    if (edge == GEO::NO_EDGE) {
        return;
    }
    const std::span<const GEO::index_t> facets = source.get_edge_facets(edge);
    if (facets.empty()) {
        return;
    }
    const GEO::Mesh&   mesh         = source.get_mesh();
    const GEO::index_t facet        = facets.front();
    const GEO::index_t corner_begin = mesh.facets.corners_begin(facet);
    const GEO::index_t corner_end   = mesh.facets.corners_end(facet);
    const GEO::index_t corner_count = corner_end - corner_begin;
    for (GEO::index_t i = 0; i < corner_count; ++i) {
        const GEO::index_t v0 = mesh.facet_corners.vertex(corner_begin + i);
        const GEO::index_t v1 = mesh.facet_corners.vertex(corner_begin + ((i + 1) % corner_count));
        if (((v0 == a) && (v1 == b)) || ((v0 == b) && (v1 == a))) {
            a = v0;
            b = v1;
            return;
        }
    }
}

auto length2(const GEO::vec3f& v) -> float
{
    return (v.x * v.x) + (v.y * v.y) + (v.z * v.z);
}

// Normalize, or return `fallback` when the input is (near) zero length. Used for both
// per-element normals and the accumulated subset normal.
auto normalized_or(const GEO::vec3f& v, const GEO::vec3f& fallback) -> GEO::vec3f
{
    const float len2 = length2(v);
    if (len2 < 1e-20f) {
        return fallback;
    }
    const float inv = 1.0f / std::sqrt(len2);
    return GEO::vec3f{v.x * inv, v.y * inv, v.z * inv};
}

// Unit facet normal, or zero for a degenerate facet (so it contributes nothing to a
// subset sum). mesh_facet_normalf returns an area-weighted normal; we normalize per
// facet so the subset average is a mean of unit normals (matching the smooth-normal
// convention used elsewhere in the editor).
auto facet_unit_normal_or_zero(const GEO::Mesh& mesh, const GEO::index_t facet) -> GEO::vec3f
{
    return normalized_or(mesh_facet_normalf(mesh, facet), GEO::vec3f{0.0f, 0.0f, 0.0f});
}

// Unit normal of an edge: the mean of the unit normals of the (one or two) facets that
// share it. Zero when the edge has no adjacent facet.
auto edge_unit_normal_or_zero(const Geometry& source, const GEO::index_t v0, const GEO::index_t v1) -> GEO::vec3f
{
    const GEO::index_t edge = source.get_edge(v0, v1);
    if (edge == GEO::NO_EDGE) {
        return GEO::vec3f{0.0f, 0.0f, 0.0f};
    }
    const GEO::Mesh& mesh = source.get_mesh();
    GEO::vec3f       sum{0.0f, 0.0f, 0.0f};
    for (const GEO::index_t facet : source.get_edge_facets(edge)) {
        sum = sum + facet_unit_normal_or_zero(mesh, facet);
    }
    return normalized_or(sum, GEO::vec3f{0.0f, 0.0f, 0.0f});
}

// Unit normal of a vertex: the stored vertex normal if present, else the mean of the
// unit normals of the incident facets.
auto vertex_unit_normal_or_zero(
    const Geometry&                        source,
    const erhe::geometry::Mesh_attributes& attributes,
    const GEO::index_t                     vertex
) -> GEO::vec3f
{
    if (attributes.vertex_normal.has(vertex)) {
        return normalized_or(attributes.vertex_normal.get(vertex), GEO::vec3f{0.0f, 0.0f, 0.0f});
    }
    if (attributes.vertex_normal_smooth.has(vertex)) {
        return normalized_or(attributes.vertex_normal_smooth.get(vertex), GEO::vec3f{0.0f, 0.0f, 0.0f});
    }
    const GEO::Mesh& mesh = source.get_mesh();
    GEO::vec3f       sum{0.0f, 0.0f, 0.0f};
    for (const GEO::index_t corner : source.get_vertex_corners(vertex)) {
        sum = sum + facet_unit_normal_or_zero(mesh, source.get_corner_facet(corner));
    }
    return normalized_or(sum, GEO::vec3f{0.0f, 0.0f, 0.0f});
}

// Partition the edge or vertex selection into disjoint connected subsets, compute each
// subset's unit average normal, and map every ORIGINAL vertex that the extrude will move to
// the unit normal of the subset it belongs to (geometry-local space). The fallback for a
// vertex with no usable normal (or that maps to no subset) is +Y.
auto compute_subset_directions(
    const Geometry&                source,
    const Mesh_component_mode      mode,
    const std::set<GEO::index_t>&  selected_vertices,
    const std::set<Mesh_edge_key>& selected_edges
) -> std::unordered_map<GEO::index_t, GEO::vec3f>
{
    std::unordered_map<GEO::index_t, GEO::vec3f> directions;
    const GEO::vec3f                             up{0.0f, 1.0f, 0.0f};
    const GEO::Mesh&                             mesh       = source.get_mesh();
    const erhe::geometry::Mesh_attributes&       attributes = source.get_attributes();

    switch (mode) {
        case Mesh_component_mode::face: // extrude_facets_along_normals()
        case Mesh_component_mode::object:
        default: {
            break;
        }
        case Mesh_component_mode::edge: {
            // Connected components of selected edges, joined at shared vertices.
            const std::vector<Mesh_edge_key>                  edges(selected_edges.begin(), selected_edges.end());
            std::unordered_map<GEO::index_t, std::vector<int>> vertex_to_edges;
            for (int i = 0; i < static_cast<int>(edges.size()); ++i) {
                vertex_to_edges[edges[i].first ].push_back(i);
                vertex_to_edges[edges[i].second].push_back(i);
            }
            std::vector<int>        comp_of_edge(edges.size(), -1);
            std::vector<GEO::vec3f> comp_normal;
            std::vector<int>        stack;
            for (int seed = 0; seed < static_cast<int>(edges.size()); ++seed) {
                if (comp_of_edge[seed] != -1) {
                    continue;
                }
                const int comp = static_cast<int>(comp_normal.size());
                comp_normal.push_back(GEO::vec3f{0.0f, 0.0f, 0.0f});
                comp_of_edge[seed] = comp;
                stack.clear();
                stack.push_back(seed);
                while (!stack.empty()) {
                    const int edge = stack.back();
                    stack.pop_back();
                    comp_normal[comp] = comp_normal[comp] + edge_unit_normal_or_zero(source, edges[edge].first, edges[edge].second);
                    const GEO::index_t endpoints[2] = {edges[edge].first, edges[edge].second};
                    for (const GEO::index_t endpoint : endpoints) {
                        for (const int neighbor : vertex_to_edges[endpoint]) {
                            if (comp_of_edge[neighbor] != -1) {
                                continue;
                            }
                            comp_of_edge[neighbor] = comp;
                            stack.push_back(neighbor);
                        }
                    }
                }
            }
            for (GEO::vec3f& normal : comp_normal) {
                normal = normalized_or(normal, up);
            }
            // Both endpoints of an edge belong to that edge's subset.
            for (int i = 0; i < static_cast<int>(edges.size()); ++i) {
                const GEO::vec3f normal = comp_normal[comp_of_edge[i]];
                directions[edges[i].first ] = normal;
                directions[edges[i].second] = normal;
            }
            break;
        }
        case Mesh_component_mode::vertex: {
            // Connected components of selected vertices, joined by a mesh edge whose other
            // endpoint is also selected.
            std::unordered_map<GEO::index_t, int> comp_of_vertex;
            std::vector<GEO::vec3f>               comp_normal;
            std::vector<GEO::index_t>             stack;
            for (const GEO::index_t seed : selected_vertices) {
                if (comp_of_vertex.count(seed) != 0) {
                    continue;
                }
                const int comp = static_cast<int>(comp_normal.size());
                comp_normal.push_back(GEO::vec3f{0.0f, 0.0f, 0.0f});
                comp_of_vertex.emplace(seed, comp);
                stack.clear();
                stack.push_back(seed);
                while (!stack.empty()) {
                    const GEO::index_t vertex = stack.back();
                    stack.pop_back();
                    comp_normal[comp] = comp_normal[comp] + vertex_unit_normal_or_zero(source, attributes, vertex);
                    for (const GEO::index_t edge : source.get_vertex_edges(vertex)) {
                        for (GEO::index_t which = 0; which < 2; ++which) {
                            const GEO::index_t other = mesh.edges.vertex(edge, which);
                            if ((other == vertex) || (selected_vertices.count(other) == 0) || (comp_of_vertex.count(other) != 0)) {
                                continue;
                            }
                            comp_of_vertex.emplace(other, comp);
                            stack.push_back(other);
                        }
                    }
                }
            }
            for (GEO::vec3f& normal : comp_normal) {
                normal = normalized_or(normal, up);
            }
            for (const auto& [vertex, comp] : comp_of_vertex) {
                directions.emplace(vertex, comp_normal[comp]);
            }
            break;
        }
    }

    return directions;
}

} // anonymous namespace

namespace {

using erhe::geometry::operation::Extrude_faces_result;
using erhe::geometry::operation::Extrude_mode;
using erhe::geometry::operation::Extrude_overlap;

[[nodiscard]] auto make_limit(const Geometry& source, const std::set<GEO::index_t>& facets, const Extrude_faces_result& report, const float sign) -> Component_edit_limit
{
    Component_edit_limit limit{
        .limit        = report.distance_limit,
        .stop         = report.distance_limit,
        .cause        = report.limit_cause,
        .edge_length  = report.limit_edge_length,
        .facet        = report.limit_facet,
        .turned_walls = report.turned_wall_count
    };
    if (std::isfinite(report.distance_limit)) {
        // Where the clamp of the commit ends a distance beyond the limit: at it, or just short of it.
        Geometry             scratch{"extrude limit"};
        Extrude_faces_result clamped;
        erhe::geometry::operation::extrude_faces(
            source, scratch, facets,
            {.mode = Extrude_mode::region, .distance = std::copysign((2.0f * report.distance_limit) + 1.0f, sign), .overlap = Extrude_overlap::clamp},
            &clamped
        );
        limit.stop = std::abs(clamped.distance_used);
    }
    return limit;
}

} // anonymous namespace

auto extrude_facets_along_normals(const Geometry& source, const std::set<GEO::index_t>& facets) -> Normal_extrude
{
    Normal_extrude       result;
    Extrude_faces_result report;
    result.geometry = std::make_shared<Geometry>(source.get_name() + " (extrude)");
    erhe::geometry::operation::extrude_faces(source, *result.geometry, facets, {.mode = Extrude_mode::region, .distance = 0.0f, .overlap = Extrude_overlap::allow}, &report);
    if (report.moved_vertices.empty()) {
        result.geometry.reset();
        return result;
    }
    result.limit           = make_limit(source, facets, report, 1.0f);
    result.moved_vertices  = std::move(report.moved_vertices);
    result.move_directions = std::move(report.move_directions);
    // A stored facet normal is what the live move recomputes (Frame_carry).
    const std::unique_lock<std::shared_mutex> content_lock = result.geometry->lock_content_for_edit();
    for (const GEO::index_t facet : report.wall_facets) {
        result.geometry->get_attributes().facet_normal.set(facet, GEO::vec3f{0.0f, 0.0f, 0.0f});
    }
    return result;
}

auto get_normal_extrude_limit(const Geometry& source, const std::set<GEO::index_t>& facets, const float sign) -> Component_edit_limit
{
    Geometry             scratch{"extrude limit"};
    Extrude_faces_result report;
    erhe::geometry::operation::extrude_faces(source, scratch, facets, {.mode = Extrude_mode::region, .distance = std::copysign(1.0f, sign), .overlap = Extrude_overlap::allow}, &report);
    return make_limit(source, facets, report, sign);
}

auto commit_normal_extrude(const Geometry& source, const std::set<GEO::index_t>& facets, const float distance, const erhe::primitive::Normal_style normal_style) -> Normal_extrude_commit
{
    Normal_extrude_commit result;
    Extrude_faces_result  report;
    result.geometry = std::make_shared<Geometry>(source.get_name() + " (extrude)");
    erhe::geometry::operation::extrude_faces(source, *result.geometry, facets, {.mode = Extrude_mode::region, .distance = distance, .overlap = Extrude_overlap::clamp}, &report);
    result.is_welded = report.moved_vertices.empty();
    for (GEO::index_t facet = 0, end = static_cast<GEO::index_t>(report.facet_sources.size()); facet < end; ++facet) {
        if (!std::binary_search(report.wall_facets.begin(), report.wall_facets.end(), facet) && facets.contains(report.facet_sources[facet])) {
            result.selected_facets.insert(facet);
        }
    }
    if (result.is_welded) {
        // By vertex of the result: the vertex of the source its corners come from, and whether they come from several.
        const GEO::Mesh&          mesh        = result.geometry->get_mesh();
        const GEO::Mesh&          source_mesh = source.get_mesh();
        std::vector<GEO::index_t> origin   (mesh.vertices.nb(), GEO::NO_INDEX);
        std::vector<bool>         is_joined(mesh.vertices.nb(), false);
        for (GEO::index_t corner = 0, end = static_cast<GEO::index_t>(report.corner_sources.size()); corner < end; ++corner) {
            if (report.corner_sources[corner] == GEO::NO_INDEX) {
                continue;
            }
            const GEO::index_t vertex        = mesh.facet_corners.vertex(corner);
            const GEO::index_t source_vertex = source_mesh.facet_corners.vertex(report.corner_sources[corner]);
            is_joined[vertex] = is_joined[vertex] || ((origin[vertex] != GEO::NO_INDEX) && (origin[vertex] != source_vertex));
            origin[vertex]    = source_vertex;
        }
        const std::unique_lock<std::shared_mutex> content_lock = result.geometry->lock_content_for_edit();
        erhe::geometry::Mesh_attributes&          attributes   = result.geometry->get_attributes();
        for (GEO::index_t corner = 0, end = static_cast<GEO::index_t>(report.corner_sources.size()); corner < end; ++corner) {
            const GEO::index_t source_corner = report.corner_sources[corner];
            if ((source_corner == GEO::NO_INDEX) || !is_joined[mesh.facet_corners.vertex(corner)] || attributes.corner_normal.has(corner)) {
                continue;
            }
            const GEO::vec3f normal = erhe::geometry::resolve_raw_corner_frame(source_mesh, source.get_attributes(), source.get_corner_facet(source_corner), source_corner, normal_style).normal;
            if (GEO::length(normal) > 0.0f) {
                attributes.corner_normal.set(corner, normal);
            }
        }
    }
    return result;
}

auto extrude_mesh_components(
    const Geometry&                source,
    const Mesh_component_mode      mode,
    const std::set<GEO::index_t>&  selected_vertices,
    const std::set<Mesh_edge_key>& selected_edges,
    const std::set<GEO::index_t>&  selected_facets,
    const Extrude_normal_mode      normal_mode
) -> Extrude_result
{
    ERHE_VERIFY((mode != Mesh_component_mode::face) || (normal_mode != Extrude_normal_mode::group)); // extrude_facets_along_normals()
    Extrude_result result;
    result.geometry = std::make_shared<Geometry>(source.get_name() + " (extrude)");
    result.geometry->copy_with_transform(source, GEO::create_scaling_matrix(1.0f));
    GEO::Mesh& mesh = result.geometry->get_mesh();

    // The ORIGINAL source vertex each moved vertex derives from, parallel to
    // result.moved_vertices. Used (in a normal mode) to look up the moved vertex's slide
    // normal, which is keyed by original vertex (its subset's average, or its own).
    std::vector<GEO::index_t> moved_origin;

    // Original vertex -> its single duplicate (shared across all uses).
    std::unordered_map<GEO::index_t, GEO::index_t> duplicate_of;
    const auto duplicate = [&](const GEO::index_t vertex) -> GEO::index_t {
        const auto i = duplicate_of.find(vertex);
        if (i != duplicate_of.end()) {
            return i->second;
        }
        const GEO::index_t new_vertex = mesh.vertices.create_vertices(1);
        set_pointf(mesh.vertices, new_vertex, get_pointf(mesh.vertices, vertex));
        duplicate_of.emplace(vertex, new_vertex);
        result.moved_vertices.push_back(new_vertex);
        moved_origin.push_back(vertex);
        return new_vertex;
    };

    switch (mode) {
        case Mesh_component_mode::vertex: {
            for (const GEO::index_t vertex : selected_vertices) {
                const GEO::index_t vertex_dup = duplicate(vertex);
                const GEO::index_t facet      = mesh.facets.create_polygon(2);
                mesh.facets.set_vertex(facet, 0, vertex);
                mesh.facets.set_vertex(facet, 1, vertex_dup);
                result.selection_vertices.insert(vertex_dup);
            }
            break;
        }
        case Mesh_component_mode::edge: {
            for (const Mesh_edge_key& edge : selected_edges) {
                GEO::index_t a = edge.first;
                GEO::index_t b = edge.second;
                orient_edge_with_facet(source, a, b);
                const GEO::index_t a_dup = duplicate(a);
                const GEO::index_t b_dup = duplicate(b);
                const GEO::index_t facet = mesh.facets.create_polygon(4);
                mesh.facets.set_vertex(facet, 0, a);
                mesh.facets.set_vertex(facet, 1, b);
                mesh.facets.set_vertex(facet, 2, b_dup);
                mesh.facets.set_vertex(facet, 3, a_dup);
                result.selection_edges.insert(make_edge_key(a_dup, b_dup));
            }
            break;
        }
        case Mesh_component_mode::face: {
            erhe::geometry::operation::Detached_facets detached = erhe::geometry::operation::detach_facets_with_walls(
                source, *result.geometry, selected_facets, erhe::geometry::operation::Extrude_sharing::vertex
            );
            result.moved_vertices   = detached.moved_vertices;
            moved_origin            = detached.origins;
            result.selection_facets = selected_facets;
            result.detached         = std::move(detached);
            break;
        }
        case Mesh_component_mode::object:
        default: {
            break;
        }
    }

    if (result.moved_vertices.empty()) {
        result.geometry.reset();
        return result;
    }
    if ((mode != Mesh_component_mode::face) && source.has_facet_tags()) {
        static_cast<void>(result.geometry->add_facet_tag({.first = source.get_mesh().facets.nb(), .end = mesh.facets.nb()}, erhe::geometry::c_tag_side));
    }

    // Extrude-along-normal: resolve each moved vertex's slide direction from its original
    // vertex. Computed on the source connectivity (the result geometry's new faces are
    // degenerate here, so its normals are not yet meaningful). The +Y fallback covers a
    // vertex with no usable normal (or, in group mode, one that maps to no subset).
    const GEO::vec3f up{0.0f, 1.0f, 0.0f};
    switch (normal_mode) {
        case Extrude_normal_mode::group: {
            const std::unordered_map<GEO::index_t, GEO::vec3f> vertex_direction =
                compute_subset_directions(source, mode, selected_vertices, selected_edges);
            result.move_directions.reserve(moved_origin.size());
            for (const GEO::index_t origin : moved_origin) {
                const auto i = vertex_direction.find(origin);
                result.move_directions.push_back((i != vertex_direction.end()) ? i->second : up);
            }
            break;
        }
        case Extrude_normal_mode::vertex: {
            const erhe::geometry::Mesh_attributes& attributes = source.get_attributes();
            result.move_directions.reserve(moved_origin.size());
            for (const GEO::index_t origin : moved_origin) {
                const GEO::vec3f normal = vertex_unit_normal_or_zero(source, attributes, origin);
                result.move_directions.push_back((length2(normal) > 1e-20f) ? normal : up);
            }
            break;
        }
        case Extrude_normal_mode::none:
        default: {
            break;
        }
    }

    // Connectivity, edges and centroids. The walls of a face extrude get attributes, tag and
    // sharpness now; normal and texture at the commit, when they have an area.
    if (mode == Mesh_component_mode::face) {
        erhe::geometry::operation::finish_detached_walls(source, *result.geometry, selected_facets, result.detached);
    } else {
        result.geometry->process({.flags =
            Geometry::process_flag_build_edges |
            Geometry::process_flag_compute_facet_centroids
        });
    }

    // A stored facet normal is what the live move recomputes (Frame_carry).
    erhe::geometry::Mesh_attributes& result_attributes = result.geometry->get_attributes();
    for (GEO::index_t facet = source.get_mesh().facets.nb(), end = mesh.facets.nb(); facet < end; ++facet) {
        result_attributes.facet_normal.set(facet, GEO::vec3f{0.0f, 0.0f, 0.0f});
    }

    return result;
}

void finalize_extrude_normals(Geometry& geometry)
{
    const GEO::Mesh&                 mesh       = geometry.get_mesh();
    erhe::geometry::Mesh_attributes& attributes = geometry.get_attributes();

    const std::unique_lock<std::shared_mutex> content_lock = geometry.lock_content_for_edit();
    // A new wall reads as a flat face with a hard crease. A degenerate new
    // face (the vertex-extrude 2-gons) stays without a corner normal.
    for (const GEO::index_t facet : mesh.facets) {
        const std::optional<GEO::vec3f> facet_normal = attributes.facet_normal.try_get(facet);
        if (!facet_normal.has_value() || (length2(facet_normal.value()) < 1e-20f)) {
            continue;
        }
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            if (!attributes.corner_normal.has(corner)) {
                attributes.corner_normal.set(corner, facet_normal.value());
            }
        }
    }
}

void finish_extrude_walls(Geometry& geometry, const Extrude_walls& walls)
{
    const std::unique_lock<std::shared_mutex> content_lock = geometry.lock_content_for_edit();
    erhe::geometry::Mesh_attributes&          attributes   = geometry.get_attributes();
    const GEO::Mesh&                          mesh         = geometry.get_mesh();

    // The drag showed the stored facet normal of each wall.
    std::vector<GEO::vec3f> shown;
    shown.reserve(walls.detached.walls.size());
    for (const erhe::geometry::operation::Extrude_wall& wall : walls.detached.walls) {
        shown.push_back(attributes.facet_normal.try_get(wall.facet).value_or(GEO::vec3f{0.0f, 0.0f, 0.0f}));
    }
    erhe::geometry::operation::finish_detached_walls(*walls.source, geometry, walls.facets, walls.detached);
    // The library's normal is the shown one but for the last bit: the commit keeps the bits of the drag.
    for (std::size_t i = 0, end = walls.detached.walls.size(); i < end; ++i) {
        const GEO::index_t facet = walls.detached.walls[i].facet;
        if ((length2(shown[i]) < 1e-20f) || !attributes.corner_normal.has(mesh.facets.corners_begin(facet))) {
            continue;
        }
        attributes.facet_normal.set(facet, shown[i]);
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            attributes.corner_normal.set(corner, shown[i]);
        }
    }
}

} // namespace editor

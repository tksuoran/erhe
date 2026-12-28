#include "erhe_geometry/geogram_input.hpp"

#include <fmt/format.h>

#include <geogram/mesh/mesh.h>

#include <cmath>

namespace erhe::geometry {

namespace {

template <typename T>
[[nodiscard]] auto is_finite(const T* const point, const GEO::index_t dimension) -> bool
{
    for (GEO::index_t i = 0; i < dimension; ++i) {
        if (!std::isfinite(point[i])) {
            return false;
        }
    }
    return true;
}

} // anonymous namespace

auto find_non_finite_vertex(const GEO::Mesh& mesh) -> GEO::index_t
{
    const GEO::index_t dimension = mesh.vertices.dimension();
    const bool         is_single = mesh.vertices.single_precision();
    for (const GEO::index_t vertex : mesh.vertices) {
        const bool finite = is_single
            ? is_finite(mesh.vertices.single_precision_point_ptr(vertex), dimension)
            : is_finite(mesh.vertices.point_ptr(vertex), dimension);
        if (!finite) {
            return vertex;
        }
    }
    return GEO::NO_INDEX;
}

void check_geogram_input(const GEO::Mesh& mesh, const std::string_view mesh_name)
{
    const GEO::index_t non_finite_vertex = find_non_finite_vertex(mesh);
    if (non_finite_vertex != GEO::NO_INDEX) {
        throw Geogram_input_error{fmt::format("{} has a point that is not finite (vertex {})", mesh_name, non_finite_vertex)};
    }
    const GEO::index_t vertex_count = mesh.vertices.nb();
    for (const GEO::index_t facet : mesh.facets) {
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
            if (vertex >= vertex_count) {
                throw Geogram_input_error{fmt::format("{} has {} vertices, and its facet {} names vertex {}", mesh_name, vertex_count, facet, vertex)};
            }
        }
    }
}

void check_no_repeated_vertices(const GEO::Mesh& mesh, const GEO::index_t min_corner_count, const std::string_view mesh_name)
{
    for (const GEO::index_t facet : mesh.facets) {
        if (mesh.facets.nb_corners(facet) < min_corner_count) {
            continue;
        }
        for (const GEO::index_t corner : mesh.facets.corners(facet)) {
            const GEO::index_t vertex = mesh.facet_corners.vertex(corner);
            if (vertex == mesh.facet_corners.vertex(mesh.facets.next_corner_around_facet(facet, corner))) {
                throw Geogram_input_error{fmt::format("{} has a facet {} with vertex {} at two corners in a row", mesh_name, facet, vertex)};
            }
        }
    }
}

} // namespace erhe::geometry

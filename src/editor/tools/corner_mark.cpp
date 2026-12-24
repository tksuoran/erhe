#include "tools/corner_mark.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <limits>

using erhe::geometry::get_pointf;
using erhe::geometry::to_glm_vec3;

namespace editor {

namespace {

constexpr float c_corner_inset      {0.036f}; // of the distance to the camera
constexpr float c_corner_inset_limit{0.35f};  // of the way from the point to the facet's centre
constexpr float c_corner_wedge_fill {0.7f};   // a mark's radius against the wedge at its position
constexpr float c_corner_min_wedge  {0.05f};  // sine of half the facet's angle at the point

} // anonymous namespace

Corner_mark_transform::Corner_mark_transform(const glm::mat4& world_from_node, const glm::vec3& camera_position, const float mark_size)
    : world_from_node {world_from_node}
    , normal_from_node{glm::transpose(glm::inverse(glm::mat3{world_from_node}))}
    , camera_position {camera_position}
    , mark_size       {mark_size}
{
}

auto make_corner_mark(const GEO::Mesh& geo_mesh, const GEO::index_t facet, const GEO::index_t corner, const Corner_mark_transform& transform) -> Corner_mark
{
    const GEO::index_t corner_begin = geo_mesh.facets.corners_begin(facet);
    const GEO::index_t corner_count = geo_mesh.facets.nb_corners(facet);
    const GEO::index_t local_corner = corner - corner_begin;
    const auto get_position = [&](const GEO::index_t local) -> glm::vec3 {
        return to_glm_vec3(get_pointf(geo_mesh.vertices, geo_mesh.facet_corners.vertex(corner_begin + (local % corner_count))));
    };
    const glm::vec3 point_in_mesh = get_position(local_corner);
    glm::vec3       centre_offset{0.0f};
    glm::vec3       facet_area   {0.0f}; // along the facet's normal; zero for a degenerate facet
    glm::vec3       previous = get_position(corner_count - 1) - point_in_mesh;
    for (GEO::index_t local = 0; local < corner_count; ++local) {
        const glm::vec3 position = get_position(local) - point_in_mesh;
        centre_offset += position / static_cast<float>(corner_count);
        facet_area    += glm::cross(previous, position);
        previous = position;
    }

    const glm::mat3 vector_from_node{transform.world_from_node};
    const glm::vec3 point        = glm::vec3{transform.world_from_node * glm::vec4{point_in_mesh, 1.0f}};
    const glm::vec3 to_centre    = vector_from_node * centre_offset;
    const glm::vec3 area         = transform.normal_from_node * facet_area;
    const float     area_length  = glm::length(area);
    const glm::vec3 normal       = (area_length > 0.0f) ? (area / area_length) : glm::vec3{0.0f};
    const float     centre_reach = glm::length(to_centre);
    const float     distance     = glm::distance(transform.camera_position, point);
    const float     full_radius  = transform.mark_size * distance;
    if (!(centre_reach > 0.0f)) {
        return Corner_mark{.position = point, .normal = normal, .radius = full_radius};
    }
    const glm::vec3 to_next     = vector_from_node * (get_position(local_corner + 1) - point_in_mesh);
    const glm::vec3 to_previous = vector_from_node * (get_position(local_corner + corner_count - 1) - point_in_mesh);
    const float     lengths     = glm::length(to_next) * glm::length(to_previous);
    const float     cosine      = (lengths > 0.0f) ? std::clamp(glm::dot(to_next, to_previous) / lengths, -1.0f, 1.0f) : 0.0f;
    const float     wedge       = c_corner_wedge_fill * std::max(std::sqrt(0.5f * (1.0f - cosine)), c_corner_min_wedge);
    const float     inset       = std::min(std::max(c_corner_inset * distance, full_radius / wedge), c_corner_inset_limit * centre_reach);
    return Corner_mark{
        .position = point + ((inset / centre_reach) * to_centre),
        .normal   = normal,
        .radius   = std::min(full_radius, wedge * inset)
    };
}

auto make_shared_mark(
    const GEO::Mesh&                    geo_mesh,
    const std::span<const GEO::index_t> facets,
    const std::span<const GEO::index_t> corners,
    const Mark_place                    place,
    const Corner_mark_transform&        transform
) -> Corner_mark
{
    if (corners.size() == 1) {
        return make_corner_mark(geo_mesh, facets.front(), corners.front(), transform);
    }
    const glm::vec3 point_in_mesh = to_glm_vec3(get_pointf(geo_mesh.vertices, geo_mesh.facet_corners.vertex(corners.front())));
    const glm::vec3 point         = glm::vec3{transform.world_from_node * glm::vec4{point_in_mesh, 1.0f}};
    const glm::vec3 to_camera     = transform.camera_position - point;
    glm::vec3       offset    {0.0f};
    glm::vec3       normal_sum{0.0f};
    float           best_cosine{std::numeric_limits<float>::lowest()};
    Corner_mark     mark{};
    for (std::size_t i = 0, end = corners.size(); i < end; ++i) {
        const Corner_mark corner_mark = make_corner_mark(geo_mesh, facets[i], corners[i], transform);
        const float       cosine      = glm::dot(corner_mark.normal, to_camera);
        offset     += (corner_mark.position - point) / static_cast<float>(end);
        normal_sum += corner_mark.normal;
        mark.radius = glm::max(mark.radius, corner_mark.radius);
        if (cosine > best_cosine) { // the facet that faces the camera most
            best_cosine = cosine;
            mark.normal = corner_mark.normal;
        }
    }
    const float normal_length = glm::length(normal_sum);
    if (place == Mark_place::on_point) {
        offset = glm::vec3{0.0f};
    } else if (normal_length > 1.0e-6f) {
        const glm::vec3 normal = normal_sum / normal_length;
        offset -= glm::dot(offset, normal) * normal; // the mean of marks on a convex edge lies below the edge
    }
    mark.position = point + offset;
    return mark;
}

} // namespace editor

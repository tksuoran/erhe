#include "tools/corner_mark.hpp"

#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <cmath>

using erhe::geometry::get_pointf;
using erhe::geometry::to_glm_vec3;

namespace editor {

namespace {

constexpr float c_corner_inset_marks{3.0f};  // inset, in mark half sizes
constexpr float c_corner_inset_limit{0.35f}; // of the way from the point to the facet's centre
constexpr float c_corner_wedge_fill {0.7f};  // a mark's half size against the wedge at its position
constexpr float c_corner_min_wedge  {0.05f}; // sine of half the facet's angle at the point

} // anonymous namespace

auto make_corner_shape(const GEO::Mesh& geo_mesh, const GEO::index_t facet, const GEO::index_t corner) -> Corner_shape
{
    const GEO::index_t corner_begin = geo_mesh.facets.corners_begin(facet);
    const GEO::index_t corner_count = geo_mesh.facets.nb_corners(facet);
    const GEO::index_t local_corner = corner - corner_begin;
    const auto get_position = [&](const GEO::index_t local) -> glm::vec3 {
        return to_glm_vec3(get_pointf(geo_mesh.vertices, geo_mesh.facet_corners.vertex(corner_begin + (local % corner_count))));
    };
    Corner_shape shape{.point = get_position(local_corner)};
    glm::vec3    previous = get_position(corner_count - 1) - shape.point;
    for (GEO::index_t local = 0; local < corner_count; ++local) {
        const glm::vec3 position = get_position(local) - shape.point;
        shape.to_centre += position;
        shape.area      += glm::cross(previous, position);
        previous = position;
    }
    shape.to_centre  /= static_cast<float>(corner_count);
    shape.to_next     = get_position(local_corner + 1) - shape.point;
    shape.to_previous = get_position(local_corner + corner_count - 1) - shape.point;
    return shape;
}

Corner_mark_transform::Corner_mark_transform(const glm::mat4& world_from_node, const glm::vec3& camera_position, const float vertex_size)
    : world_from_node {world_from_node}
    , normal_from_node{glm::transpose(glm::inverse(glm::mat3{world_from_node}))}
    , camera_position {camera_position}
    , vertex_size     {vertex_size}
{
}

auto make_corner_mark(const Corner_shape& shape, const Corner_mark_transform& transform) -> Corner_mark
{
    const glm::mat3 vector_from_node{transform.world_from_node};
    const glm::vec3 point        = glm::vec3{transform.world_from_node * glm::vec4{shape.point, 1.0f}};
    const glm::vec3 to_centre    = vector_from_node * shape.to_centre;
    const glm::vec3 area         = transform.normal_from_node * shape.area;
    const float     area_length  = glm::length(area);
    const glm::vec3 normal       = (area_length > 0.0f) ? (area / area_length) : glm::vec3{0.0f};
    const float     centre_reach = glm::length(to_centre);
    const float     full_size    = transform.vertex_size * glm::distance(transform.camera_position, point);
    if (!(centre_reach > 0.0f)) {
        return Corner_mark{.position = point, .normal = normal, .half_size = full_size};
    }
    const glm::vec3 to_next     = vector_from_node * shape.to_next;
    const glm::vec3 to_previous = vector_from_node * shape.to_previous;
    const float     lengths     = glm::length(to_next) * glm::length(to_previous);
    const float     cosine      = (lengths > 0.0f) ? std::clamp(glm::dot(to_next, to_previous) / lengths, -1.0f, 1.0f) : 0.0f;
    const float     wedge       = c_corner_wedge_fill * std::max(std::sqrt(0.5f * (1.0f - cosine)), c_corner_min_wedge);
    const float     inset       = std::min(full_size * std::max(c_corner_inset_marks, 1.0f / wedge), c_corner_inset_limit * centre_reach);
    return Corner_mark{
        .position  = point + ((inset / centre_reach) * to_centre),
        .normal    = normal,
        .half_size = std::min(full_size, wedge * inset)
    };
}

} // namespace editor

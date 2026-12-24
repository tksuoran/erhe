#pragma once

#include "erhe_geometry/geometry.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <limits>

// Where a corner's mark is on its facet (doc/editor/mesh_component_selection.md "Corner marks").

namespace editor {

// What the place of a corner's mark depends on, in mesh space: it holds until the facet's points move.
class Corner_shape
{
public:
    glm::vec3 point      {0.0f};
    glm::vec3 to_next    {0.0f}; // the facet's neighbour points, from the point
    glm::vec3 to_previous{0.0f};
    glm::vec3 to_centre  {0.0f}; // the mean of the facet's points, from the point
    glm::vec3 area       {0.0f}; // along the facet's normal; zero for a degenerate facet
};

[[nodiscard]] auto make_corner_shape(const GEO::Mesh& geo_mesh, GEO::index_t facet, GEO::index_t corner) -> Corner_shape;

class Corner_mark_transform
{
public:
    Corner_mark_transform() = default;
    Corner_mark_transform(const glm::mat4& world_from_node, const glm::vec3& camera_position, float vertex_size);

    glm::mat4 world_from_node {1.0f};
    glm::mat3 normal_from_node{1.0f}; // inverse transpose
    glm::vec3 camera_position {0.0f};
    float     vertex_size     {0.0f}; // Mesh_component_style::vertex_size
};

class Corner_mark
{
public:
    glm::vec3 position {0.0f}; // on the surface, in world space
    glm::vec3 normal   {0.0f}; // of the facet, in world space; zero for a degenerate facet
    float     half_size{0.0f};
};

[[nodiscard]] auto make_corner_mark(const Corner_shape& shape, const Corner_mark_transform& transform) -> Corner_mark;

enum class Mark_place : unsigned int
{
    between_facets = 0, // some of the point's corners: on the surface between their facets
    on_point       = 1  // all of them
};

// One mark for `count` corners of a point; get_shape(i) is the Corner_shape of corner i.
template <typename F>
[[nodiscard]] auto make_shared_mark(const std::size_t count, const Mark_place place, const Corner_mark_transform& transform, F&& get_shape) -> Corner_mark
{
    if (count == 1) {
        return make_corner_mark(get_shape(std::size_t{0}), transform);
    }
    const glm::vec3 point     = glm::vec3{transform.world_from_node * glm::vec4{get_shape(std::size_t{0}).point, 1.0f}};
    const glm::vec3 to_camera = transform.camera_position - point;
    glm::vec3       offset    {0.0f};
    glm::vec3       normal_sum{0.0f};
    float           best_cosine{std::numeric_limits<float>::lowest()};
    Corner_mark     mark{};
    for (std::size_t i = 0; i < count; ++i) {
        const Corner_mark corner_mark = make_corner_mark(get_shape(i), transform);
        const float       cosine      = glm::dot(corner_mark.normal, to_camera);
        offset     += (corner_mark.position - point) / static_cast<float>(count);
        normal_sum += corner_mark.normal;
        mark.half_size = glm::max(mark.half_size, corner_mark.half_size);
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

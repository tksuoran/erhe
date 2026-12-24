#pragma once

#include "erhe_geometry/geometry.hpp"

#include <glm/glm.hpp>

#include <span>

// Where a corner's mark is on its facet (doc/editor/mesh_component_selection.md "Marks").

namespace editor {

class Corner_mark_transform
{
public:
    Corner_mark_transform() = default;
    Corner_mark_transform(const glm::mat4& world_from_node, const glm::vec3& camera_position, float mark_size);

    glm::mat4 world_from_node {1.0f};
    glm::mat3 normal_from_node{1.0f}; // inverse transpose
    glm::vec3 camera_position {0.0f};
    float     mark_size       {0.0f}; // Mesh_component_style::mark_size
};

class Corner_mark
{
public:
    glm::vec3 position{0.0f}; // on the surface, in world space
    glm::vec3 normal  {0.0f}; // of the facet, in world space; zero for a degenerate facet
    float     radius  {0.0f};
};

[[nodiscard]] auto make_corner_mark(const GEO::Mesh& geo_mesh, GEO::index_t facet, GEO::index_t corner, const Corner_mark_transform& transform) -> Corner_mark;

enum class Mark_place : unsigned int
{
    between_facets = 0, // some of the point's corners: on the surface between their facets
    on_point       = 1  // all of them
};

// One mark for corners of a point; facets are theirs.
[[nodiscard]] auto make_shared_mark(
    const GEO::Mesh&              geo_mesh,
    std::span<const GEO::index_t> facets,
    std::span<const GEO::index_t> corners,
    Mark_place                    place,
    const Corner_mark_transform&  transform
) -> Corner_mark;

} // namespace editor

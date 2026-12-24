#pragma once

#include "level/kit_part_list.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <memory>
#include <span>
#include <string>
#include <vector>

// A solid under or behind a grid of points, a block of the level kit (doc/editor/level_kit_shapes.md "Building blocks").

namespace editor {

class Kit_mesh_builder;

// What the grid is of the solid.
enum class Kit_grid_side : unsigned int {
    wall = 0, // it stands and faces +z: rows from the base up, each along +x; the solid goes back to a plane, its top is level
    ground    // it lies and faces +y: rows along +x, each toward +z; the solid goes down to a plane
};
[[nodiscard]] auto c_str(Kit_grid_side side) -> const char*;

class Kit_grid_solid
{
public:
    std::span<const glm::vec3> points{};               // row after row
    int                        row_points{2};
    Kit_grid_side              side      {Kit_grid_side::wall};
    float                      end       {0.0f};       // where the solid ends: the z of the back of a wall, the y of the underside of ground
    uint32_t                   top_slot  {0};          // of the top of a wall
};

// The grid in triangles whose diagonals alternate, one patch of texture; the other faces are flat and meet it at hard edges.
[[nodiscard]] auto check_kit_grid_solid(const Kit_grid_solid& solid) -> std::string;
void add_kit_grid_solid(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_grid_solid& solid);

class Kit_grid_solid_part : public Kit_part_block
{
public:
    // The points of the solid are not read.
    Kit_grid_solid_part(const std::shared_ptr<const std::vector<glm::vec3>>& points, const Kit_grid_solid& solid);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;
    [[nodiscard]] auto get_slot_count() const -> std::size_t override;

private:
    std::shared_ptr<const std::vector<glm::vec3>> m_points;
    Kit_grid_solid                                m_solid;
};

} // namespace editor

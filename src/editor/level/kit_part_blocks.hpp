#pragma once

#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"

#include <glm/glm.hpp>

namespace editor {

// Kit_mesh_builder::add_box(frame, lo, hi, map).
class Kit_box_part : public Kit_part_block
{
public:
    Kit_box_part(const glm::vec3& lo, const glm::vec3& hi, const Kit_box_map& map);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    glm::vec3   m_lo;
    glm::vec3   m_hi;
    Kit_box_map m_map;
};

// add_prism(frame, segments, radius, y0, y1, phase).
class Kit_prism_part : public Kit_part_block
{
public:
    Kit_prism_part(int segments, float radius, float y0, float y1, Kit_lathe_phase phase);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    int             m_segments;
    float           m_radius;
    float           m_y0;
    float           m_y1;
    Kit_lathe_phase m_phase;
};

} // namespace editor

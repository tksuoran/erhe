#pragma once

#include "level/kit_blocks.hpp"
#include "level/kit_mesh_builder.hpp"
#include "level/kit_part_list.hpp"

#include <glm/glm.hpp>

namespace editor {

// What the texture frame of a part is in.
enum class Kit_map_space : unsigned int {
    part = 0, // the part's coordinates: every copy of the part has the same map
    piece     // the piece's coordinates: one map runs on over the copies; the piece's own axes when no frame is given
};
[[nodiscard]] auto c_str(Kit_map_space space) -> const char*;

// Kit_mesh_builder::add_box(frame, lo, hi, map).
class Kit_box_part : public Kit_part_block
{
public:
    Kit_box_part(const glm::vec3& lo, const glm::vec3& hi, const Kit_box_map& map, Kit_map_space map_space);
    void add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const override;

private:
    glm::vec3     m_lo;
    glm::vec3     m_hi;
    Kit_box_map   m_map;
    Kit_map_space m_map_space;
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

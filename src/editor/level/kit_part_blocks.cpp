#include "level/kit_part_blocks.hpp"

namespace editor {

Kit_box_part::Kit_box_part(const glm::vec3& lo, const glm::vec3& hi, const Kit_box_map& map)
    : m_lo {lo}
    , m_hi {hi}
    , m_map{map}
{
}

void Kit_box_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const
{
    Kit_box_map map = m_map;
    if (map.texture_frame.has_value()) {
        map.texture_frame = placement.place(map.texture_frame.value());
    }
    builder.add_box(frame, m_lo, m_hi, map);
}

Kit_prism_part::Kit_prism_part(const int segments, const float radius, const float y0, const float y1, const Kit_lathe_phase phase)
    : m_segments{segments}
    , m_radius  {radius}
    , m_y0      {y0}
    , m_y1      {y1}
    , m_phase   {phase}
{
}

// The seam of the texture follows from the placed frame.
void Kit_prism_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    static_cast<void>(add_prism(builder, frame, m_segments, m_radius, m_y0, m_y1, m_phase));
}

} // namespace editor

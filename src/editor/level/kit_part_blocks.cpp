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

} // namespace editor

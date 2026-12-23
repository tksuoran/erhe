#include "level/kit_part_blocks.hpp"
#include "level/kit_profile.hpp"

#include <utility>

namespace editor {

auto c_str(const Kit_map_space space) -> const char*
{
    switch (space) {
        case Kit_map_space::part:  return "part";
        case Kit_map_space::piece: return "piece";
        default:                   return "?";
    }
}

Kit_box_part::Kit_box_part(const glm::vec3& lo, const glm::vec3& hi, const Kit_box_map& map, const Kit_map_space map_space)
    : m_lo       {lo}
    , m_hi       {hi}
    , m_map      {map}
    , m_map_space{map_space}
{
    if ((m_map_space == Kit_map_space::piece) && !m_map.texture_frame.has_value()) {
        m_map.texture_frame = Kit_texture_frame{};
    }
}

void Kit_box_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement& placement) const
{
    Kit_box_map map = m_map;
    if ((m_map_space == Kit_map_space::part) && map.texture_frame.has_value()) {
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

Kit_lathe_part::Kit_lathe_part(const std::shared_ptr<const Kit_profile>& profile, const std::shared_ptr<const Kit_profile>& plan, const Kit_lathe& lathe)
    : m_plan {plan}
    , m_lathe{
        .segments = lathe.segments,
        .phase    = lathe.phase,
        .bottom   = lathe.bottom,
        .top      = lathe.top,
        .bottom_y = lathe.bottom_y,
        .top_y    = lathe.top_y
    }
{
    m_rings.reserve(profile->points.size());
    for (const glm::vec2& point : profile->points) {
        m_rings.push_back(Kit_lathe_ring{.radius = point.x, .y = point.y});
    }
}

void Kit_lathe_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    Kit_lathe lathe = m_lathe;
    lathe.rings = m_rings;
    if (m_plan) {
        lathe.plan = m_plan->points;
    }
    static_cast<void>(add_lathe(builder, frame, lathe));
}

Kit_mesh_part::Kit_mesh_part(Kit_mesh_copy&& mesh)
    : m_mesh{std::move(mesh)}
{
}

void Kit_mesh_part::add_to(Kit_mesh_builder& builder, const Kit_frame& frame, const Kit_part_placement&) const
{
    builder.add_mesh(m_mesh, frame);
}

} // namespace editor

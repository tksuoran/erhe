#include "level/kit_piece_handle_drag.hpp"

#include <cmath>
#include <optional>

namespace editor {

auto Kit_piece_handle_drag::begin(
    const Kit_parameter_values&  start_values,
    const erhe::math::Aabb&      start_bounds,
    const std::size_t            handle_index,
    const float                  world_scale,
    const Kit_handle_drag_source source
) -> bool
{
    const std::optional<Kit_handle_shape> start_shape = get_kit_handle_shape(start_values, start_bounds, handle_index);
    if (!start_shape.has_value() || !std::isfinite(world_scale) || !(world_scale > 0.0f)) {
        return false;
    }
    m_source           = source;
    m_handle_index     = handle_index;
    m_world_scale      = world_scale;
    m_start_reach      = start_shape.value().reach;
    m_start_values     = start_values;
    m_tried_values     = start_values;
    m_step_values      = start_values;
    m_step_translation = glm::vec3{0.0f};
    accept();
    return true;
}

auto Kit_piece_handle_drag::step(const float world_offset, const Kit_handle_drag_options& options) -> Kit_handle_step
{
    const Kit_parameter_handle& handle = m_start_values.get_shape()->handles[m_handle_index];
    const std::optional<glm::vec3> translation = apply_kit_handle_drag(handle, m_start_values, m_start_reach, world_offset / m_world_scale, options, m_tried_values);
    if (!translation.has_value()) {
        return Kit_handle_step::refused;
    }
    m_step_values      = m_tried_values;
    m_step_translation = translation.value();
    m_step_anchor      = options.anchor;
    if ((m_step_values == m_values) && (m_step_translation == m_translation)) {
        m_anchor = m_step_anchor;
        return Kit_handle_step::held;
    }
    return Kit_handle_step::changed;
}

void Kit_piece_handle_drag::accept()
{
    m_values      = m_step_values;
    m_translation = m_step_translation;
    m_anchor      = m_step_anchor;
}

auto Kit_piece_handle_drag::get_source() const -> Kit_handle_drag_source
{
    return m_source;
}

auto Kit_piece_handle_drag::get_handle_index() const -> std::size_t
{
    return m_handle_index;
}

auto Kit_piece_handle_drag::get_anchor() const -> Kit_handle_anchor
{
    return m_anchor;
}

auto Kit_piece_handle_drag::get_start_values() const -> const Kit_parameter_values&
{
    return m_start_values;
}

auto Kit_piece_handle_drag::get_step_values() const -> const Kit_parameter_values&
{
    return m_step_values;
}

auto Kit_piece_handle_drag::get_tried_values() const -> const Kit_parameter_values&
{
    return m_tried_values;
}

auto Kit_piece_handle_drag::get_step_translation() const -> glm::vec3
{
    return m_step_translation;
}

auto Kit_piece_handle_drag::get_values() const -> const Kit_parameter_values&
{
    return m_values;
}

auto Kit_piece_handle_drag::get_translation() const -> glm::vec3
{
    return m_translation;
}

} // namespace editor

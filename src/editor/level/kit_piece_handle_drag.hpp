#pragma once

#include "level/kit_parameter_handle.hpp"
#include "level/kit_shape.hpp"

#include <glm/glm.hpp>

#include <cstddef>

namespace editor {

enum class Kit_handle_step : unsigned int {
    changed = 0, // the step differs from the shown one: accept() takes it once it is shown
    held,        // the step is the shown one
    refused      // the shape refuses the step's values: the shown step stays
};

enum class Kit_handle_drag_source : unsigned int {
    pointer = 0, // Kit_piece_handle_tool
    script       // MCP level_drag_piece_handle
};

// The state of one drag of a parameter handle, pointer or scripted (doc/editor/level_kit_shapes.md "Parameter handles").
class Kit_piece_handle_drag
{
public:
    // start_bounds: of the mesh shown at the start values; world_scale: the world length of a local meter along the handle.
    // False when the shape has no such handle at the start values.
    [[nodiscard]] auto begin(
        const Kit_parameter_values& start_values,
        const erhe::math::Aabb&     start_bounds,
        std::size_t                 handle_index,
        float                       world_scale,
        Kit_handle_drag_source      source
    ) -> bool;

    // world_offset: the whole motion since the begin along the handle's world direction.
    [[nodiscard]] auto step(float world_offset, const Kit_handle_drag_options& options) -> Kit_handle_step;

    // The last step is the shown one.
    void accept();

    [[nodiscard]] auto get_source          () const -> Kit_handle_drag_source;
    [[nodiscard]] auto get_handle_index    () const -> std::size_t;
    [[nodiscard]] auto get_anchor          () const -> Kit_handle_anchor;           // of the shown step
    [[nodiscard]] auto get_start_values    () const -> const Kit_parameter_values&;
    [[nodiscard]] auto get_step_values     () const -> const Kit_parameter_values&; // of the last changed step
    [[nodiscard]] auto get_tried_values    () const -> const Kit_parameter_values&; // of the last step, a refused one included
    [[nodiscard]] auto get_step_translation() const -> glm::vec3;                   // in the piece's local frame, from the start
    [[nodiscard]] auto get_values          () const -> const Kit_parameter_values&; // shown
    [[nodiscard]] auto get_translation     () const -> glm::vec3;                   // shown

private:
    Kit_handle_drag_source m_source        {Kit_handle_drag_source::pointer};
    std::size_t          m_handle_index    {0};
    float                m_world_scale     {1.0f};
    float                m_start_reach     {0.0f};
    Kit_parameter_values m_start_values;
    Kit_parameter_values m_tried_values;
    Kit_parameter_values m_step_values;
    glm::vec3            m_step_translation{0.0f};
    Kit_handle_anchor    m_step_anchor     {Kit_handle_anchor::opposite_held};
    Kit_parameter_values m_values;
    glm::vec3            m_translation     {0.0f};
    Kit_handle_anchor    m_anchor          {Kit_handle_anchor::opposite_held};
};

} // namespace editor

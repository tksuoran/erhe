#pragma once

#include "erhe_renderer/primitive_renderer.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>

#include <cstdint>
#include <vector>

namespace editor {

class App_context;
class Render_context;

// The angle of a rotation about an axis (swing-twist decomposition), in (-pi, pi].
[[nodiscard]] auto get_twist(const glm::quat& rotation, const glm::vec3& unit_axis) -> float;

// By the Rotate tool's snap settings and Ctrl; initial_twist is the angle before the drag, for absolute snapping.
[[nodiscard]] auto snap_rotation(const App_context& context, float angle, float initial_twist) -> float;

// What is drawn of a rotate drag, in world space.
class Protractor
{
public:
    glm::vec3    center                {0.0f};
    glm::vec3    axis                  {0.0f}; // unit
    glm::vec3    side                  {0.0f}; // unit: the direction of angle 0
    float        start_angle           {0.0f}; // of the sector
    float        turn                  {0.0f}; // of the drag, signed
    float        initial_twist         {0.0f}; // the angle readouts begin at it
    float        radius                {0.0f};
    float        sector_inner          {0.0f}; // radius
    float        axis_inner            {0.0f}; // where the line along the axis begins
    float        inner_readout_radius  {0.0f}; // of the angles when the current one is outside the view; 0: they stay outside
    glm::vec4    axis_color            {1.0f};
    glm::vec4    sector_color          {1.0f, 1.0f, 0.0f, 1.0f};
    unsigned int line_stencil_reference{2};
    unsigned int fill_stencil_reference{2};
};

class Protractor_renderer
{
public:
    void render(const Render_context& context, const Protractor& protractor);

private:
    // Scratch, cleared at use so the capacity is kept.
    std::vector<glm::vec3>            m_render_positions;
    std::vector<uint32_t>             m_render_indices;
    std::vector<erhe::renderer::Line> m_render_lines_a;
    std::vector<erhe::renderer::Line> m_render_lines_b;
};

} // namespace editor

#include "game/player_driver.hpp"

#include <glm/glm.hpp>

#include <cmath>

namespace editor {

void Player_driver::set_controls(const Player_controls& controls)
{
    m_controls              = controls;
    m_controls.jump_pressed = false;
    if (controls.jump_pressed) {
        m_jump_pending = true;
    }
}

auto Player_driver::get_controls() const -> const Player_controls&
{
    return m_controls;
}

void Player_driver::update(const Character_state&, float, Character_input& input)
{
    const float     forward_axis = (m_controls.move_forward ? 1.0f : 0.0f) - (m_controls.move_backward ? 1.0f : 0.0f);
    const float     right_axis   = (m_controls.move_right   ? 1.0f : 0.0f) - (m_controls.move_left     ? 1.0f : 0.0f);
    const glm::vec3 forward      = direction_of_yaw(m_controls.camera_yaw);
    const glm::vec3 right{-forward.z, 0.0f, forward.x};
    glm::vec3       move         = (forward_axis * forward) + (right_axis * right);
    const float     length       = glm::length(move);
    if (length > 1.0f) {
        move = move / length;
    }
    input.move_direction = move;
    input.facing_yaw     = (length > 0.0f) ? std::optional<float>{yaw_of_direction(move)} : std::optional<float>{};
    input.speed_scale    = 1.0f;
    input.jump_pressed   = m_jump_pending;
    m_jump_pending       = false;
}

void Player_driver::describe(const glm::vec3&, Character_driver_description& out_description) const
{
    out_description.name = "player";
    out_description.bot.reset();
}

} // namespace editor

#include "game/scripted_driver.hpp"

namespace editor {

void Scripted_driver::set_input(const Character_input& input)
{
    m_input              = input;
    m_input.jump_pressed = false;
    if (input.jump_pressed) {
        m_jump_pending = true;
    }
}

auto Scripted_driver::get_input() const -> const Character_input&
{
    return m_input;
}

void Scripted_driver::update(const Character_state&, float, Character_input& input)
{
    input              = m_input;
    input.jump_pressed = m_jump_pending;
    m_jump_pending     = false;
}

void Scripted_driver::describe(const glm::vec3&, Character_driver_description& out_description) const
{
    out_description.name = "scripted";
    out_description.bot.reset();
}

} // namespace editor

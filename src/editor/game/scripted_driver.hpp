#pragma once

#include "game/character_driver.hpp"
#include "game/character_input.hpp"

namespace editor {

// Asks for an input set from outside (MCP character_set_input) until the next
// set; a jump request is delivered as one edge, on the next step.
class Scripted_driver : public Character_driver
{
public:
    // jump_pressed requests one jump; the next update() delivers it and clears the request.
    void set_input(const Character_input& input);

    [[nodiscard]] auto get_input() const -> const Character_input&;

    // Implements Character_driver
    void update(const Character_state& state, float dt, Character_input& input) override;
    void describe(const glm::vec3& position, Character_driver_description& out_description) const override;

private:
    Character_input m_input       {};
    bool            m_jump_pending{false};
};

} // namespace editor

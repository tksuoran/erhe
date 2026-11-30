#pragma once

namespace editor {

class Character_input;
class Character_state;

// Fills a character's input once per fixed step, before Character_controller::update_fixed_step().
class Character_driver
{
public:
    virtual ~Character_driver() noexcept = default;

    virtual void update(const Character_state& state, Character_input& input) = 0;
};

} // namespace editor

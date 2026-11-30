#pragma once

#include "game/character_driver.hpp"
#include "game/character_input.hpp"

namespace editor {

// What the player's input commands hold (doc/editor/game.md "Player input").
class Player_controls
{
public:
    bool  move_forward {false};
    bool  move_backward{false};
    bool  move_left    {false};
    bool  move_right   {false};
    bool  jump_pressed {false}; // one press; Player_driver::set_controls() latches it
    float camera_yaw   {0.0f};  // radians, direction_of_yaw(); the moves are relative to it
};

// Fills a character's input from the player's controls: moves relative to the camera's yaw, faces the move and
// delivers each jump press as one edge.
class Player_driver : public Character_driver
{
public:
    // jump_pressed requests one jump; the next update() delivers it and clears the request.
    void set_controls(const Player_controls& controls);

    [[nodiscard]] auto get_controls() const -> const Player_controls&;

    // Implements Character_driver
    void update(const Character_state& state, float dt, Character_input& input) override;
    void describe(const glm::vec3& position, Character_driver_description& out_description) const override;

private:
    Player_controls m_controls    {};
    bool            m_jump_pending{false};
};

} // namespace editor

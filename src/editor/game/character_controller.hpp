#pragma once

#include "game/character_settings.hpp"
#include "game/character_state.hpp"

#include "erhe_physics/iworld.hpp"

#include <glm/glm.hpp>

#include <memory>
#include <optional>

namespace erhe::physics {
    class Collision_filter;
    class ICharacter;
}

namespace editor {

class Character_input;

// The game-facing layer over erhe::physics::ICharacter (doc/editor/character_controller.md).
class Character_controller
{
public:
    Character_controller(
        erhe::physics::IWorld&                                   world,
        const Character_settings&                                settings,
        const glm::vec3&                                         position,
        float                                                    yaw,
        const std::shared_ptr<erhe::physics::Collision_filter>& collision_filter    = {},
        std::optional<float>                                     touch_sensor_margin = {} // the character's touch sensor
    );
    ~Character_controller() noexcept;

    Character_controller(const Character_controller&)            = delete;
    Character_controller& operator=(const Character_controller&) = delete;

    // Before IWorld::update_fixed_step() of the same step, never concurrently with it; dt > 0.
    void update_fixed_step(const Character_input& input, float dt);

    // Places the feet without sweeping and stops the character.
    void teleport(const glm::vec3& position, float yaw);

    [[nodiscard]] auto get_state    () const -> const Character_state&;
    [[nodiscard]] auto get_settings () const -> const Character_settings&;
    [[nodiscard]] auto get_character() -> erhe::physics::ICharacter&;
    [[nodiscard]] auto get_character() const -> const erhe::physics::ICharacter&;

private:
    [[nodiscard]] auto find_walkable_ground() -> bool; // sets m_walk_normal when it finds it
    void refresh_state();

    erhe::physics::IWorld&                     m_world;
    Character_settings                         m_settings;
    std::unique_ptr<erhe::physics::ICharacter> m_character;
    glm::vec3                                  m_move_velocity        {0.0f}; // horizontal, relative to the ground
    float                                      m_vertical_velocity    {0.0f}; // relative to the ground; 0 while grounded
    float                                      m_yaw                  {0.0f};
    glm::vec3                                  m_walk_normal          {0.0f, 1.0f, 0.0f}; // of the walkable ground while grounded
    int                                        m_jump_buffer_steps    {0};    // steps the last jump request stays live
    bool                                       m_jumped_since_grounded{false};
    Character_state                            m_state;
};

} // namespace editor

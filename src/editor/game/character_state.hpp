#pragma once

#include "erhe_physics/icharacter.hpp"

#include <glm/glm.hpp>

#include <limits>

namespace editor {

// steps_since_grounded of a character that has not stood on walkable ground since its last teleport.
inline constexpr int c_character_never_grounded = std::numeric_limits<int>::max();

// A character after its last fixed step (doc/editor/character_controller.md "Types").
class Character_state
{
public:
    glm::vec3                              position            {0.0f}; // feet, world space
    glm::vec3                              velocity            {0.0f}; // achieved in the last step
    float                                  yaw                 {0.0f}; // radians, direction_of_yaw()
    erhe::physics::Character_ground_state  ground_state        {erhe::physics::Character_ground_state::in_air};
    glm::vec3                              ground_normal       {0.0f, 1.0f, 0.0f};
    glm::vec3                              ground_velocity     {0.0f};
    erhe::physics::IRigid_body*            ground_body         {nullptr};
    int                                    steps_since_grounded{c_character_never_grounded}; // 0 while grounded

    [[nodiscard]] auto is_grounded() const -> bool { return steps_since_grounded == 0; }
    [[nodiscard]] auto is_airborne() const -> bool { return steps_since_grounded != 0; }
};

} // namespace editor

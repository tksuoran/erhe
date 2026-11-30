#pragma once

#include "game/bot_types.hpp"

#include "erhe_physics/icharacter.hpp"

#include <glm/glm.hpp>

#include <cstddef>

namespace editor {

// The debug visualization of one character: its controller's state while
// playing, its node's pose and resolved settings otherwise.
class Character_debug_shape
{
public:
    glm::vec3                             position     {0.0f};
    float                                 yaw          {0.0f};
    float                                 radius       {0.3f};
    float                                 height       {1.8f};
    glm::vec3                             ground_normal{0.0f, 1.0f, 0.0f};
    erhe::physics::Character_ground_state ground_state {erhe::physics::Character_ground_state::in_air};
    bool                                  grounded     {false};
    bool                                  playing      {false};
    // A bot's path: corners [path_first, path_first + path_count) of the collected path points.
    bool                                  bot          {false};
    Bot_state                             bot_state    {Bot_state::idle};
    std::size_t                           path_first   {0};
    std::size_t                           path_count   {0};
    std::size_t                           path_corner  {0}; // the corner the bot walks toward, relative to path_first
};

} // namespace editor

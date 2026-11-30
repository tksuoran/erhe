#pragma once

#include <glm/glm.hpp>

#include <cmath>
#include <optional>

namespace editor {

// What a driver asks of a character for one fixed step (doc/editor/character_controller.md "Types").
class Character_input
{
public:
    glm::vec3            move_direction{0.0f}; // world space on the ground plane; y is ignored, a length over 1 is clamped to 1
    std::optional<float> facing_yaw    {};     // radians (direction_of_yaw()); empty keeps the facing
    float                speed_scale   {1.0f}; // 1 walks; clamped to [0, Character_settings::max_speed_scale]
    bool                 jump_pressed  {false}; // true on the one step the jump is asked for, an edge, not a held state
};

// Yaw 0 faces -Z; a positive yaw turns counterclockwise seen from above (about +Y).
[[nodiscard]] inline auto direction_of_yaw(const float yaw) -> glm::vec3
{
    return glm::vec3{-std::sin(yaw), 0.0f, -std::cos(yaw)};
}

[[nodiscard]] inline auto yaw_of_direction(const glm::vec3& direction) -> float
{
    return std::atan2(-direction.x, -direction.z);
}

} // namespace editor

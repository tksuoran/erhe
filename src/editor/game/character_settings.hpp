#pragma once

namespace editor {

// Meters, seconds and degrees unless named otherwise (doc/editor/character_controller.md "Settings").
class Character_settings
{
public:
    float radius             {0.3f};
    float height             {1.8f};
    float max_slope          {45.0f};  // degrees from up
    float max_climb          {0.4f};
    float mass               {70.0f};  // kg
    float max_push_force     {100.0f}; // N
    float walk_speed         {4.0f};   // m/s at speed scale 1
    float max_speed_scale    {2.0f};
    float ground_acceleration{20.0f};  // m/s^2
    float ground_braking     {30.0f};  // m/s^2
    float air_control        {0.25f};  // fraction of ground_acceleration in the air
    float jump_height        {1.0f};
    float coyote_time        {0.1f};
    float jump_buffer_time   {0.1f};
    float turn_rate          {720.0f}; // degrees per second
    float terminal_fall_speed{50.0f};  // m/s
};

} // namespace editor

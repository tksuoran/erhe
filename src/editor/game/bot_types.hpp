#pragma once

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>

namespace editor {

// A bot's behaviour values: the Character group's bot values (doc/editor/character_controller.md "Bots").
class Bot_settings
{
public:
    float speed_scale{1.0f}; // the speed scale the bot walks its path at; clamped to [0, max_speed_scale]
};

enum class Bot_state : unsigned int {
    idle = 0,  // no goal
    following, // walking its path
    arrived,   // at its goal
    no_path,   // the last plan found no path; the bot stands
    stuck      // made no progress toward its corner for the stuck time; the bot stands
};

enum class Bot_failure : unsigned int {
    none = 0,
    no_navigation_mesh,
    no_start_polygon,
    no_end_polygon,
    different_islands,
    search_failed,
    partial_path_exhausted // a partial path's plan from its own end gets no closer
};

[[nodiscard]] auto c_str(Bot_state state) -> const char*;
[[nodiscard]] auto c_str(Bot_failure failure) -> const char*;

// What get_character_state reports of a bot driver (doc/editor/character_controller.md "Bots").
class Bot_report
{
public:
    Bot_state                state               {Bot_state::idle};
    Bot_failure              failure             {Bot_failure::none};
    std::optional<glm::vec3> goal                {};     // as requested
    bool                     plan_pending        {false};
    std::size_t              corner_index        {0};    // into the path's corners: the corner the bot walks toward
    std::size_t              corner_count        {0};
    bool                     path_complete       {false};
    float                    path_length         {0.0f}; // of the last plan, meters
    float                    remaining_length    {0.0f}; // from the position along the corners left, meters
    std::optional<float>     distance_to_goal    {};     // from the position to the requested goal
    std::optional<float>     distance_to_path_end{};     // from the position to the path's last corner (the goal snapped onto the mesh)
    uint64_t                 plan_count          {0};
    uint64_t                 stuck_count         {0};
    float                    arrival_radius      {0.0f};
    float                    reach_height        {0.0f};
    float                    fall_height         {0.0f};
    float                    stuck_time          {0.0f}; // seconds, before the step rounding; infinite when the bot cannot move
    float                    leave_distance      {0.0f};
    float                    speed_scale         {1.0f};
};

} // namespace editor

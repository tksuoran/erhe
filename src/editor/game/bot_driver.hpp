#pragma once

#include "game/bot_types.hpp"
#include "game/character_driver.hpp"
#include "game/character_settings.hpp"
#include "navigation/navigation_mesh.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>

namespace editor {

// Where a bot's plans come from: the scene's navigation mesh in the editor, a hand-built path in tests.
class Bot_path_source
{
public:
    virtual ~Bot_path_source() noexcept = default;

    // Clears and fills out_path from start to goal; false when there is no navigation mesh to plan on.
    [[nodiscard]] virtual auto find_path(const glm::vec3& start, const glm::vec3& goal, Navigation_path_result& out_path) -> bool = 0;
    // The height resolution of the paths, meters: the navigation mesh's cell height.
    [[nodiscard]] virtual auto get_cell_height() const -> float = 0;
};

class Bot_driver;

// Told when a bot driver stops following: it arrived, found no path or is stuck. Called from Bot_driver::update().
class Bot_listener
{
public:
    virtual ~Bot_listener() noexcept = default;
    virtual void on_bot_stopped(const Bot_driver& driver, Bot_state state) = 0;
};

// Fills a character's input from a path to its goal (doc/editor/character_controller.md "Bots"). Plans run at the
// events listed there, never per step.
class Bot_driver : public Character_driver
{
public:
    // character_settings: the controller's settings, from which the following radii and times are derived.
    // listener, when given, is told each stop and must outlive the driver.
    Bot_driver(Bot_path_source& path_source, const Character_settings& character_settings, const Bot_settings& bot_settings, Bot_listener* listener = nullptr);

    // Plans at the next update() unless the bot follows (or has arrived by) a path planned for a goal within the
    // arrival radius of `goal`.
    void set_goal(const glm::vec3& goal);
    // Idle: no goal, no path.
    void clear_goal();

    // Implements Character_driver
    void update               (const Character_state& state, float dt, Character_input& input) override;
    void on_teleported        () override;
    void on_navigation_changed() override;
    void describe             (const glm::vec3& position, Character_driver_description& out_description) const override;
    [[nodiscard]] auto get_path_corners() const -> std::span<const glm::vec3> override;

    [[nodiscard]] auto get_state         () const -> Bot_state;
    [[nodiscard]] auto get_failure       () const -> Bot_failure;
    [[nodiscard]] auto get_goal          () const -> std::optional<glm::vec3>;
    [[nodiscard]] auto get_path          () const -> const Navigation_path_result&;
    [[nodiscard]] auto get_corner_index  () const -> std::size_t;
    [[nodiscard]] auto get_plan_count    () const -> uint64_t;
    [[nodiscard]] auto get_arrival_radius() const -> float;
    [[nodiscard]] auto get_reach_height  () const -> float;
    [[nodiscard]] auto get_fall_height   () const -> float;
    [[nodiscard]] auto get_stuck_time    () const -> float;
    [[nodiscard]] auto get_leave_distance() const -> float;
    // Along the corners from `position` to the path's end; 0 without a path.
    [[nodiscard]] auto get_remaining_length(const glm::vec3& position) const -> float;
    void get_report(const glm::vec3& position, Bot_report& out_report) const;

private:
    void plan            (const glm::vec3& position);
    void restart_progress(const glm::vec3& position);
    void stop            (Bot_state state, Bot_failure failure);
    // Within the arrival radius seen from above and the reach height of the corner.
    [[nodiscard]] auto reaches(const glm::vec3& position, const glm::vec3& corner) const -> bool;
    // At the path's end: arrived, or for a partial path a plan from here (no_path when it ends here too).
    void reach_end(const glm::vec3& position);
    void follow   (const Character_state& state, float dt, Character_input& input);

    Bot_path_source&         m_path_source;
    Bot_listener*            m_listener         {nullptr};
    Character_settings       m_character_settings;
    float                    m_speed_scale      {1.0f};
    float                    m_arrival_radius   {0.0f}; // also the corner reach radius
    float                    m_climb_rise       {0.0f}; // the walkable rise within the arrival radius plus max_climb
    float                    m_reach_height     {0.0f}; // m_climb_rise plus the path's cell height
    float                    m_fall_height      {0.0f}; // max_climb plus the path's cell height
    float                    m_stuck_time       {0.0f};
    float                    m_leave_distance   {0.0f};
    Bot_state                m_state            {Bot_state::idle};
    Bot_failure              m_failure          {Bot_failure::none};
    std::optional<glm::vec3> m_goal             {};
    glm::vec3                m_planned_goal     {0.0f}; // the goal of the last plan
    bool                     m_plan_pending     {false};
    Navigation_path_result   m_path;                    // persistent: find_path() refills its corners without allocating once grown
    std::size_t              m_corner_index     {0};
    float                    m_progress_distance{0.0f}; // horizontal distance to the corner at the progress window's start
    float                    m_progress_time    {0.0f}; // seconds since the window's start
    std::optional<float>     m_ground_height    {};     // feet height at the last grounded step
    uint64_t                 m_plan_count       {0};
    uint64_t                 m_stuck_count      {0};
};

} // namespace editor

#pragma once

#include "erhe_profile/profile.hpp"
#include "erhe_scene/trs_transform.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

class Time;
class App_message_bus;

// Simulation clock source (MCP advance_time). wall_clock is the normal
// editor behavior; paused and manual freeze simulation time except for
// explicitly requested manual advances (request_simulation_advance).
enum class Time_mode : int {
    wall_clock = 0,
    paused     = 1,
    manual     = 2
};

class Time_context
{
public:
    float    simulation_dt_s    {0.0};
    int64_t  simulation_dt_ns   {0};
    int64_t  simulation_time_ns {0};
    float    host_system_dt_s   {0.0};
    int64_t  host_system_dt_ns  {0};
    int64_t  host_system_time_ns{0};
    uint64_t frame_number       {0};
    uint64_t subframe           {0};
};

class Transform_animation_entry
{
public:
    std::shared_ptr<erhe::scene::Node> node;
    erhe::scene::Trs_transform         parent_from_node_before;
    erhe::scene::Trs_transform         parent_from_node_after;
    int64_t                            time_duration_ns;
    int64_t                            start_time_ns;
};

class Time
{
public:
    // The deterministic clock's frame step: four fixed simulation steps of
    // 1/240 s, so every frame runs exactly four.
    static constexpr int64_t c_deterministic_frame_duration_ns{4 * (1'000'000'000 / 240)};

    // > 0: the host clock advances by exactly this much per frame instead of
    // reading the wall clock (doc/editor/editor.md "Clock").
    void set_fixed_frame_duration_ns(int64_t duration_ns);
    [[nodiscard]] auto get_fixed_frame_duration_ns           () const -> int64_t;
    // The host clock at the start of the current frame.
    [[nodiscard]] auto get_frame_start_time_ns               () const -> int64_t;
    // The advance of this frame that simulation and animation playback run on: the display
    // advance prepare_update was given, else the host frame duration (always the latter on
    // the deterministic clock).
    [[nodiscard]] auto get_frame_advance_ns                  () const -> int64_t;
    [[nodiscard]] auto get_simulation_time_ns                () const -> int64_t;
    // Simulation time plus the fixed-step accumulator remainder: advances by the frame's simulation advance.
    [[nodiscard]] auto get_smooth_simulation_time_ns         () const -> int64_t;
    [[nodiscard]] auto get_host_system_time_ns               () const -> int64_t;
    [[nodiscard]] auto get_host_system_last_frame_duration_ns() const -> int64_t;
    [[nodiscard]] auto get_frame_number                      () const -> uint64_t { return m_frame_number; }
    [[nodiscard]] auto get_frame_time_average_ms             () const -> float;
    [[nodiscard]] auto has_transform_animations              () const -> bool;

    // advance_simulation == false pauses the fixed-step simulation (physics,
    // fly-camera and headset fixed updates) without losing wall-clock time:
    // no fixed steps are produced this frame and the accumulator is frozen, so
    // resuming does not replay a catch-up burst.
    //
    // simulation_advance_ns >= 0 advances the simulation by exactly that
    // duration instead of the sampled wall-clock frame delta (FR4 routing,
    // frame pacing step P2.4: the caller passes the delta between successive
    // predicted display times, so simulated state is sampled at the time each
    // frame is shown rather than the time it is produced). Negative keeps the
    // wall-clock path. The 25 ms dilation cap applies to both sources. On the
    // deterministic clock (set_fixed_frame_duration_ns) the advance is ignored.
    void prepare_update     (bool advance_simulation = true, int64_t simulation_advance_ns = -1);
    void for_each_fixed_step(std::function<void(const Time_context&)> callback);

    // Manual simulation-time control (MCP advance_time): a queued manual
    // advance replaces the frame's simulation delta - wall clock / predicted
    // display delta, the 25 ms dilation cap and the hidden-window pause all
    // yield to it, so batch settling runs deterministically at
    // max_step_per_frame_ns of simulation time per rendered frame until the
    // queue drains. With no pending advance, paused and manual modes produce
    // zero fixed steps per frame.
    void set_time_mode(Time_mode mode);
    [[nodiscard]] auto get_time_mode() const -> Time_mode;
    void request_simulation_advance(int64_t advance_ns, int64_t max_step_per_frame_ns = 0);
    [[nodiscard]] auto get_pending_simulation_advance_ns() const -> int64_t;

    void update_transform_animations(App_message_bus& app_message_bus);
    void finish_all_transform_animations(App_message_bus& app_message_bus);
    void clear_transform_animations();
    void begin_transform_animation(
        std::shared_ptr<erhe::scene::Node> node,
        erhe::scene::Trs_transform         parent_from_node_before,
        erhe::scene::Trs_transform         parent_from_node_after,
        float                              time_duration
    );

private:
    int64_t  m_fixed_frame_duration_ns           {0};
    int64_t  m_frame_advance_ns                  {0};
    int64_t  m_host_system_last_frame_start_time {0};
    int64_t  m_host_system_time_ns               {0};
    int64_t  m_host_system_last_frame_duration_ns{0};
    int64_t  m_simulation_time_accumulator       {0};
    int64_t  m_simulation_dt_ns                  {0};
    int64_t  m_simulation_time_ns                {0};
    uint64_t m_frame_number                      {0};
    Time_mode m_time_mode                        {Time_mode::wall_clock};
    int64_t  m_pending_manual_advance_ns         {0};
    int64_t  m_manual_max_step_per_frame_ns      {250'000'000};

    ERHE_PROFILE_MUTEX(std::mutex,         m_mutex);
    std::vector<Time_context>              m_this_frame_fixed_steps;
    std::vector<Transform_animation_entry> m_transform_animations;
    static constexpr double                s_frame_time_average_tau_s{0.25}; // status bar average time constant
    float                                  m_frame_time_average_ms{0.0f};
};

}

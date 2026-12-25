#include "time.hpp"

#include "app_message_bus.hpp"
#include "renderers/indirect_diffuse.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <chrono>
#include <cmath>

namespace editor {

auto Time::get_frame_time_average_ms() const -> float
{
    return m_frame_time_average_ms;
}

void Time::prepare_update(bool advance_simulation, int64_t simulation_advance_ns)
{
    ERHE_PROFILE_FUNCTION();

    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};

    ++m_frame_number;
    const int64_t host_system_frame_start_time_ns = (m_fixed_frame_duration_ns > 0)
        ? (m_host_system_last_frame_start_time + m_fixed_frame_duration_ns)
        : std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    int64_t host_system_frame_duration_ns   = host_system_frame_start_time_ns - m_host_system_last_frame_start_time;
    // The deterministic clock's fixed step wins over a display (pacer, benchmark) advance.
    const bool use_display_advance          = (simulation_advance_ns >= 0) && (m_fixed_frame_duration_ns == 0);
    m_frame_advance_ns                      = use_display_advance ? simulation_advance_ns : host_system_frame_duration_ns;
    int64_t simulation_frame_duration_ns    = m_frame_advance_ns;

    // Frame time average for the status bar: an exponential moving average
    // whose weight follows the elapsed time (time constant
    // s_frame_time_average_tau_s), so it settles within about a second at
    // any frame rate - a sample window of N frames takes N frames to follow
    // a change.
    if ((m_host_system_last_frame_start_time != 0) && (host_system_frame_duration_ns > 0)) {
        const double frame_ms = static_cast<double>(host_system_frame_duration_ns) / 1'000'000.0;
        if (m_frame_time_average_ms <= 0.0f) {
            m_frame_time_average_ms = static_cast<float>(frame_ms);
        } else {
            const double dt_s   = frame_ms / 1000.0;
            const double weight = 1.0 - std::exp(-dt_s / s_frame_time_average_tau_s);
            const double average = static_cast<double>(m_frame_time_average_ms);
            m_frame_time_average_ms = static_cast<float>(average + (weight * (frame_ms - average)));
        }
    }

    m_host_system_last_frame_duration_ns = host_system_frame_duration_ns;

    // Cap frame duration to 25ms. This causes time dilation
    if (simulation_frame_duration_ns > 25'000'000) {
        simulation_frame_duration_ns = 25'000'000;
    }

    // When the simulation is paused (e.g. the window is not visible), do not
    // advance simulation time at all. The accumulator stays frozen, the fixed
    // step loop below produces zero steps, and no wall-clock time piles up to
    // be replayed as a catch-up burst when the simulation resumes. The frame
    // number and host-time baseline still advance (below), so the first active
    // frame after resume measures a normal small dt.
    if (!advance_simulation) {
        simulation_frame_duration_ns = 0;
    }

    // Manual time control (MCP advance_time): a pending manual advance
    // replaces this frame's simulation delta outright - the wall-clock /
    // display delta, the 25 ms dilation cap and the hidden-window pause
    // above all yield to it (an explicit request must run even when the
    // window is hidden, and exceeding the cap is the point of batch
    // settling). With nothing pending, paused and manual modes freeze
    // simulation time the same way the hidden pause does.
    if (m_pending_manual_advance_ns > 0) {
        const int64_t step = std::min(m_pending_manual_advance_ns, m_manual_max_step_per_frame_ns);
        simulation_frame_duration_ns = step;
        m_pending_manual_advance_ns -= step;
    } else if (m_time_mode != Time_mode::wall_clock) {
        simulation_frame_duration_ns = 0;
    }

    //m_current_time = new_time;
    m_simulation_time_accumulator += simulation_frame_duration_ns;
    m_simulation_dt_ns = 1'000'000'000 / 240;
    const float simulation_dt_s = 1.0f / 240.0f;
    m_this_frame_fixed_steps.clear();
    uint64_t subframe = 0;
    while (m_simulation_time_accumulator >= m_simulation_dt_ns) {
        m_this_frame_fixed_steps.push_back(
            Time_context{
                .simulation_dt_s     = simulation_dt_s,
                .simulation_dt_ns    = m_simulation_dt_ns,
                .simulation_time_ns  = m_simulation_time_ns,
                .frame_number        = m_frame_number,
                .subframe            = subframe
            }
        );
        m_simulation_time_accumulator -= m_simulation_dt_ns;
        m_simulation_time_ns += m_simulation_dt_ns;
        ++subframe;
    }
    m_host_system_time_ns = m_host_system_last_frame_start_time;
    if (subframe > 0) {
        int64_t host_system_dt_ns = host_system_frame_duration_ns / subframe;
        double  host_system_dt_s_ = static_cast<double>(host_system_frame_duration_ns) / static_cast<double>(subframe * 1'000'000'000.0);
        float   host_system_dt_s  = static_cast<float>(host_system_dt_s_);
        for (Time_context& time_context : m_this_frame_fixed_steps) {
            time_context.host_system_dt_s    = host_system_dt_s;
            time_context.host_system_dt_ns   = host_system_dt_ns,
            time_context.host_system_time_ns = m_host_system_time_ns;
            m_host_system_time_ns += host_system_dt_ns;
        }
    }

    m_host_system_last_frame_start_time = host_system_frame_start_time_ns;
}

void Time::set_fixed_frame_duration_ns(const int64_t duration_ns)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_fixed_frame_duration_ns = std::max(int64_t{0}, duration_ns);
}

auto Time::get_fixed_frame_duration_ns() const -> int64_t
{
    return m_fixed_frame_duration_ns;
}

auto Time::get_frame_advance_ns() const -> int64_t
{
    return m_frame_advance_ns;
}

auto Time::get_frame_start_time_ns() const -> int64_t
{
    return m_host_system_last_frame_start_time;
}

void Time::for_each_fixed_step(std::function<void(const Time_context&)> callback)
{
    for (const Time_context& time_context : m_this_frame_fixed_steps) {
        callback(time_context);
    }
}

void Time::set_time_mode(Time_mode mode)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_time_mode = mode;
}

auto Time::get_time_mode() const -> Time_mode
{
    return m_time_mode;
}

void Time::request_simulation_advance(int64_t advance_ns, int64_t max_step_per_frame_ns)
{
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (advance_ns > 0) {
        m_pending_manual_advance_ns += advance_ns;
    }
    if (max_step_per_frame_ns > 0) {
        m_manual_max_step_per_frame_ns = max_step_per_frame_ns;
    }
}

auto Time::get_pending_simulation_advance_ns() const -> int64_t
{
    return m_pending_manual_advance_ns;
}

auto Time::get_simulation_time_ns() const -> int64_t
{
    return m_simulation_time_ns;
}

auto Time::get_smooth_simulation_time_ns() const -> int64_t
{
    return m_simulation_time_ns + m_simulation_time_accumulator;
}

auto Time::get_host_system_time_ns() const -> int64_t
{
    return m_host_system_time_ns;
}

auto Time::get_host_system_last_frame_duration_ns() const -> int64_t
{
    return m_host_system_last_frame_duration_ns;
}

void Time::begin_transform_animation(
    std::shared_ptr<erhe::scene::Node> node,
    erhe::scene::Trs_transform         parent_from_node_before,
    erhe::scene::Trs_transform         parent_from_node_after,
    const float                        time_duration
)
{
    int64_t time_duration_ns = static_cast<int64_t>(std::round(static_cast<double>(time_duration) * 1e9));
    std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_transform_animations.emplace_back(
        node, parent_from_node_before, parent_from_node_after, time_duration_ns, m_host_system_last_frame_start_time
    );
}

void Time::finish_all_transform_animations(App_message_bus& app_message_bus)
{
    for (Transform_animation_entry& entry : m_transform_animations) {
        entry.node->set_parent_from_node(entry.parent_from_node_after);
        app_message_bus.node_touched.send_message(
            Node_touched_message{
                .source = Node_touch_source::operation_stack,
                .node   = entry.node.get()
            }
        );
        announce_committed_node_transform(app_message_bus, *entry.node);
    }
}

void Time::clear_transform_animations()
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_transform_animations.clear();
}

auto Time::has_transform_animations() const -> bool
{
    return !m_transform_animations.empty();
}

void Time::update_transform_animations(App_message_bus& app_message_bus)
{
    // Finish completed animations
    m_transform_animations.erase(
        std::remove_if(
            m_transform_animations.begin(),
            m_transform_animations.end(),
            [this, &app_message_bus](const Transform_animation_entry& entry) {
                const int64_t time_position = m_host_system_last_frame_start_time - entry.start_time_ns;
                if (time_position >= entry.time_duration_ns) {
                    entry.node->set_parent_from_node(entry.parent_from_node_after);
                    app_message_bus.node_touched.send_message(
                        Node_touched_message{
                            .source = Node_touch_source::operation_stack,
                            .node   = entry.node.get()
                        }
                    );
                    // The animated operation's pose is reached: committed.
                    announce_committed_node_transform(app_message_bus, *entry.node);
                    return true;
                }
                return false;
            }
        ),
        m_transform_animations.end()
    );

    for (Transform_animation_entry& entry : m_transform_animations) {
        const int64_t time_position = m_host_system_last_frame_start_time - entry.start_time_ns;
        ERHE_VERIFY(time_position < entry.time_duration_ns);
        const float t = static_cast<float>(
            static_cast<double>(time_position) / static_cast<double>(entry.time_duration_ns)
        );
        ERHE_VERIFY(t >= 0.0f);
        const float t_ = glm::smoothstep(0.0f, 1.0f, t);
        const erhe::scene::Trs_transform transform = erhe::scene::interpolate(
            entry.parent_from_node_before,
            entry.parent_from_node_after,
            t_
        );
        entry.node->set_parent_from_node(transform);
        app_message_bus.node_touched.send_message(
            Node_touched_message{
                .source = Node_touch_source::operation_stack,
                .node   = entry.node.get()
            }
        );
    }
}


}  // namespace editor


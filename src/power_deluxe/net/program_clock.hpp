#pragma once

#include "erhe_time/manual_clock.hpp"

#include <chrono>
#include <condition_variable>
#include <mutex>
#include <optional>

namespace power_deluxe {

enum class Clock_mode : unsigned int {
    wall_clock = 0,
    deterministic // a fixed step for each frame, for tests
};

// Whose time the deterministic clock is
enum class Clock_scope : unsigned int {
    process = 0, // the others have clocks of their own
    all_ends     // of a test that has every end of the connections in it
};

[[nodiscard]] auto make_clock_mode(const char* deterministic_clock) -> Clock_mode; // nullptr and "0" are the wall clock
[[nodiscard]] auto make_clock_mode() -> Clock_mode; // of this process: the environment variable ERHE_DETERMINISTIC_CLOCK

// Stands until advance(), and goes on with the system after end_frames(). For any thread.
class Limit_clock final : public erhe::time::Clock
{
public:
    // Implements Clock
    [[nodiscard]] auto now() const -> Time_point override;
    void wait_until(std::condition_variable& condition, std::unique_lock<std::mutex>& lock, Time_point deadline) const override;

    void advance   (std::chrono::steady_clock::duration duration);
    void end_frames();

private:
    [[nodiscard]] auto get_time_after_frames() const -> std::chrono::steady_clock::duration;

    erhe::time::Manual_clock  m_clock;
    mutable std::mutex        m_mutex;
    std::optional<Time_point> m_end; // of the system
};

// What a process reads the time from (doc/power_deluxe.md "Clock"). On the wall clock both times are that of the system.
class Program_clock
{
public:
    using Duration   = std::chrono::steady_clock::duration;
    using Time_point = std::chrono::steady_clock::time_point;

    static constexpr std::chrono::nanoseconds frame_duration{4 * (1'000'000'000 / 240)}; // as Time::c_deterministic_frame_duration_ns of the editor

    explicit Program_clock(Clock_mode mode, Clock_scope scope = Clock_scope::process);
    Program_clock(const Program_clock&) = delete;
    auto operator=(const Program_clock&) -> Program_clock& = delete;

    void begin_frame();                  // does nothing on the wall clock
    void advance    (Duration duration); // both times, in the next begin_frame(); only on the deterministic clock
    void end_frames ();                  // nothing can advance the limits from here on, so that they go on with the system

    [[nodiscard]] auto get_mode() const -> Clock_mode;

    // For what this process does by itself: frames, animation, retries, signs of life
    [[nodiscard]] auto get_time() const -> Time_point;

    // For limits on what another process or person does. Frames do not move it: they can come much faster than the others act.
    [[nodiscard]] auto get_limit_time() const -> Time_point;

    // The limit time, for erhe::net
    [[nodiscard]] auto get_limit_clock() const -> const erhe::time::Clock&;

    // The limit time of a message that has arrived now: it was sent before the time that advance() has added
    [[nodiscard]] auto get_arrival_time() const -> Time_point;

    // When a sign of life is due: the limit of the other process can run on the clock of the system
    [[nodiscard]] auto get_time_of_others() const -> Time_point;

    // Whether a sign of life ends a silence: not when it comes at a time of the system and the silence is one of the script
    [[nodiscard]] auto counts_signs_of_life() const -> bool;

private:
    static constexpr Time_point first_time{std::chrono::seconds{1}}; // a Time_point{} is always in the past

    // Of the deterministic clock
    Clock_mode  m_mode;
    Clock_scope m_scope;
    Limit_clock m_limit_clock;
    Time_point  m_time        {first_time};
    Time_point  m_arrival_time{m_limit_clock.now()};
    Duration    m_advance     {};
};

[[nodiscard]] auto to_seconds(Program_clock::Time_point time) -> double;

} // namespace power_deluxe

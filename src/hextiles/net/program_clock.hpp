#pragma once

#include <chrono>

namespace hextiles {

enum class Clock_mode : unsigned int {
    wall_clock = 0,
    deterministic // a fixed step for each frame, for tests
};

[[nodiscard]] auto make_clock_mode(const char* deterministic_clock) -> Clock_mode; // nullptr and "0" are the wall clock
[[nodiscard]] auto make_clock_mode() -> Clock_mode; // of this process: the environment variable ERHE_DETERMINISTIC_CLOCK

// What a process reads the time from (doc/hextiles.md "Clock"). On the wall clock both times are that of the system.
class Program_clock
{
public:
    using Duration   = std::chrono::steady_clock::duration;
    using Time_point = std::chrono::steady_clock::time_point;

    static constexpr std::chrono::nanoseconds frame_duration{4 * (1'000'000'000 / 240)}; // as Time::c_deterministic_frame_duration_ns of the editor

    explicit Program_clock(Clock_mode mode);
    Program_clock(const Program_clock&) = delete;
    auto operator=(const Program_clock&) -> Program_clock& = delete;

    void begin_frame();                  // does nothing on the wall clock
    void advance    (Duration duration); // both times, in the next begin_frame(); only on the deterministic clock

    [[nodiscard]] auto get_mode() const -> Clock_mode;

    // For what this process does by itself: frames, animation, retries, signs of life
    [[nodiscard]] auto get_time() const -> Time_point;

    // For limits on what another process or person does. Frames do not move it: they can come much faster than the others act.
    [[nodiscard]] auto get_limit_time() const -> Time_point;

    // The limit time of a message that has arrived now: it was sent before the time that advance() has added
    [[nodiscard]] auto get_arrival_time() const -> Time_point;

    // For signs of life: the limit of the other process can run on the clock of the system
    [[nodiscard]] auto get_time_of_others() const -> Time_point;

private:
    static constexpr Time_point first_time{std::chrono::seconds{1}}; // a Time_point{} is always in the past

    // Of the deterministic clock
    Clock_mode m_mode;
    Time_point m_time        {first_time};
    Time_point m_limit_time  {first_time};
    Time_point m_arrival_time{first_time};
    Duration   m_advance     {};
};

[[nodiscard]] auto to_seconds(Program_clock::Time_point time) -> double;

} // namespace hextiles

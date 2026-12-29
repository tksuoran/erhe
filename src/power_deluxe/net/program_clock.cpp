#include "program_clock.hpp"

#include "erhe_verify/verify.hpp"

#include <cstdlib>
#include <string_view>

namespace power_deluxe {

auto make_clock_mode(const char* const deterministic_clock) -> Clock_mode
{
    const bool is_deterministic = (deterministic_clock != nullptr) && (std::string_view{deterministic_clock} != "0");
    return is_deterministic ? Clock_mode::deterministic : Clock_mode::wall_clock;
}

auto make_clock_mode() -> Clock_mode
{
    return make_clock_mode(std::getenv("ERHE_DETERMINISTIC_CLOCK"));
}

auto Limit_clock::now() const -> Time_point
{
    return m_clock.now() + get_time_after_frames();
}

void Limit_clock::wait_until(std::condition_variable& condition, std::unique_lock<std::mutex>& lock, const Time_point deadline) const
{
    const std::chrono::steady_clock::duration time_after_frames = get_time_after_frames();
    if (time_after_frames > std::chrono::steady_clock::duration{}) {
        Clock::wait_until(condition, lock, std::chrono::steady_clock::now() + (deadline - now()));
    } else {
        m_clock.wait_until(condition, lock, deadline);
    }
}

void Limit_clock::advance(const std::chrono::steady_clock::duration duration)
{
    m_clock.advance(duration);
}

void Limit_clock::end_frames()
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_end = std::chrono::steady_clock::now();
    }
    m_clock.advance(std::chrono::steady_clock::duration{}); // wakes who waits for the clock that stood
}

auto Limit_clock::get_time_after_frames() const -> std::chrono::steady_clock::duration
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    return m_end.has_value() ? (std::chrono::steady_clock::now() - m_end.value()) : std::chrono::steady_clock::duration{};
}

Program_clock::Program_clock(const Clock_mode mode, const Clock_scope scope)
    : m_mode {mode}
    , m_scope{scope}
{
}

void Program_clock::begin_frame()
{
    if (m_mode == Clock_mode::deterministic) {
        m_arrival_time = m_limit_clock.now();
        if (m_advance > Duration{}) {
            m_limit_clock.advance(m_advance);
        }
        m_time        += m_advance + std::chrono::duration_cast<Duration>(frame_duration);
        m_advance      = Duration{};
    }
}

void Program_clock::advance(const Duration duration)
{
    ERHE_VERIFY(m_mode == Clock_mode::deterministic);
    m_advance += duration;
}

void Program_clock::end_frames()
{
    m_limit_clock.end_frames();
}

auto Program_clock::get_mode() const -> Clock_mode
{
    return m_mode;
}

auto Program_clock::get_time() const -> Time_point
{
    return (m_mode == Clock_mode::deterministic) ? m_time : std::chrono::steady_clock::now();
}

auto Program_clock::get_limit_time() const -> Time_point
{
    return get_limit_clock().now();
}

auto Program_clock::get_limit_clock() const -> const erhe::time::Clock&
{
    return (m_mode == Clock_mode::deterministic) ? m_limit_clock : erhe::time::get_steady_clock();
}

auto Program_clock::get_arrival_time() const -> Time_point
{
    return (m_mode == Clock_mode::deterministic) ? m_arrival_time : std::chrono::steady_clock::now();
}

auto Program_clock::get_time_of_others() const -> Time_point
{
    return (m_scope == Clock_scope::all_ends) ? get_limit_time() : std::chrono::steady_clock::now();
}

auto Program_clock::counts_signs_of_life() const -> bool
{
    return (m_mode == Clock_mode::wall_clock) || (m_scope == Clock_scope::all_ends);
}

auto to_seconds(const Program_clock::Time_point time) -> double
{
    return std::chrono::duration<double>{time.time_since_epoch()}.count();
}

} // namespace power_deluxe

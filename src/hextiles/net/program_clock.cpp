#include "program_clock.hpp"

#include "erhe_verify/verify.hpp"

#include <cstdlib>
#include <string_view>

namespace hextiles {

auto make_clock_mode(const char* const deterministic_clock) -> Clock_mode
{
    const bool is_deterministic = (deterministic_clock != nullptr) && (std::string_view{deterministic_clock} != "0");
    return is_deterministic ? Clock_mode::deterministic : Clock_mode::wall_clock;
}

auto make_clock_mode() -> Clock_mode
{
    return make_clock_mode(std::getenv("ERHE_DETERMINISTIC_CLOCK"));
}

Program_clock::Program_clock(const Clock_mode mode)
    : m_mode{mode}
{
}

void Program_clock::begin_frame()
{
    if (m_mode == Clock_mode::deterministic) {
        m_arrival_time = m_limit_time;
        m_limit_time  += m_advance;
        m_time        += m_advance + std::chrono::duration_cast<Duration>(frame_duration);
        m_advance      = Duration{};
    }
}

void Program_clock::advance(const Duration duration)
{
    ERHE_VERIFY(m_mode == Clock_mode::deterministic);
    m_advance += duration;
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
    return (m_mode == Clock_mode::deterministic) ? m_limit_time : std::chrono::steady_clock::now();
}

auto Program_clock::get_arrival_time() const -> Time_point
{
    return (m_mode == Clock_mode::deterministic) ? m_arrival_time : std::chrono::steady_clock::now();
}

auto Program_clock::get_time_of_others() const -> Time_point
{
    return std::chrono::steady_clock::now();
}

auto to_seconds(const Program_clock::Time_point time) -> double
{
    return std::chrono::duration<double>{time.time_since_epoch()}.count();
}

} // namespace hextiles

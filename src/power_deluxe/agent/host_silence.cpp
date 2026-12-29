#include "host_silence.hpp"

#include <fmt/format.h>

namespace power_deluxe {

Host_silence::Host_silence(const Program_clock& clock, const std::chrono::milliseconds limit)
    : m_clock      {clock}
    , m_limit      {limit}
    , m_last_answer{clock.get_limit_time()}
{
}

void Host_silence::on_answer()
{
    m_last_answer = m_clock.get_limit_time();
}

auto Host_silence::is_over_limit() const -> bool
{
    return (m_clock.get_limit_time() - m_last_answer) >= m_limit;
}

auto Host_silence::get_text() const -> std::string
{
    return fmt::format("The host gave no answer for {} seconds", std::chrono::duration_cast<std::chrono::seconds>(m_limit).count());
}

} // namespace power_deluxe

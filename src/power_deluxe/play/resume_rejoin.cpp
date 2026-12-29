#include "resume_rejoin.hpp"

namespace power_deluxe {

Resume_rejoin::Resume_rejoin(const Program_clock& clock)
    : m_clock{clock}
{
}

void Resume_rejoin::on_start()
{
    m_is_wanted = true;
}

void Resume_rejoin::on_resume()
{
    m_end       = m_clock.get_limit_time() + window;
    m_has_tried = false;
}

void Resume_rejoin::on_lost()
{
    const Program_clock::Duration delay = m_has_tried ? Program_clock::Duration{retry_delay} : Program_clock::Duration{};
    if (m_is_wanted && m_end.has_value() && ((m_clock.get_limit_time() + delay) < m_end.value())) {
        m_next = m_clock.get_time() + delay;
    }
}

void Resume_rejoin::stop()
{
    m_is_wanted = false;
    m_end.reset();
    m_next.reset();
}

auto Resume_rejoin::take_due() -> bool
{
    if (!m_next.has_value() || (m_clock.get_time() < m_next.value())) {
        return false;
    }
    m_next.reset();
    m_has_tried = true;
    return true;
}

} // namespace power_deluxe

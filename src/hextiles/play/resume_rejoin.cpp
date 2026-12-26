#include "resume_rejoin.hpp"

namespace hextiles {

void Resume_rejoin::on_start()
{
    m_is_wanted = true;
}

void Resume_rejoin::on_resume(const double time_s)
{
    m_end_s     = time_s + window_s;
    m_has_tried = false;
}

void Resume_rejoin::on_lost(const double time_s)
{
    const double next_s = m_has_tried ? (time_s + retry_s) : time_s;
    if (m_is_wanted && (next_s < m_end_s)) {
        m_next_s = next_s;
    }
}

void Resume_rejoin::stop()
{
    m_is_wanted = false;
    m_end_s     = 0.0;
    m_next_s.reset();
}

auto Resume_rejoin::take_due(const double time_s) -> bool
{
    if (!m_next_s.has_value() || (time_s < m_next_s.value())) {
        return false;
    }
    m_next_s.reset();
    m_has_tried = true;
    return true;
}

} // namespace hextiles

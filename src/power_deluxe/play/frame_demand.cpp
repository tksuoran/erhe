#include "frame_demand.hpp"

#include <algorithm>

namespace power_deluxe {

void Frame_demand::set_time(const double time_s)
{
    m_time_s = time_s;
}

void Frame_demand::request()
{
    m_is_requested = true;
}

void Frame_demand::on_drawn(const std::optional<double> seconds_to_change)
{
    if (m_is_requested) {
        m_is_requested   = false;
        m_active_until_s = m_time_s + rest_s;
    }
    m_next_s = seconds_to_change.has_value() ? std::optional<double>{m_time_s + seconds_to_change.value()} : std::nullopt;
}

auto Frame_demand::is_due() const -> bool
{
    return m_is_requested || (m_time_s < m_active_until_s) || (m_next_s.has_value() && (m_time_s >= m_next_s.value()));
}

auto Frame_demand::get_wait(const double longest_s) const -> double
{
    if (is_due()) {
        return 0.0;
    }
    return m_next_s.has_value() ? std::min(longest_s, m_next_s.value() - m_time_s) : longest_s;
}

} // namespace power_deluxe

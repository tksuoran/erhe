#include "erhe_net/request_limit.hpp"

#include <algorithm>

namespace erhe::net {

Request_limit::Request_limit(const erhe::time::Clock& clock)
    : m_clock{clock}
{
}

auto Request_limit::now() const -> std::chrono::steady_clock::time_point
{
    return m_clock.now();
}

void Request_limit::start()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_mode = Mode::running;
}

void Request_limit::start_last(const std::chrono::milliseconds time)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_mode     = Mode::last;
    m_deadline = m_clock.now() + time;
}

void Request_limit::stop()
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    if (m_mode == Mode::running) {
        m_mode = Mode::stopped;
    }
}

auto Request_limit::get_time(const std::chrono::milliseconds time) const -> std::chrono::milliseconds
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    switch (m_mode) {
        case Mode::running: return time;
        case Mode::stopped: return std::chrono::milliseconds{0};
        case Mode::last:    break;
    }
    const std::chrono::milliseconds rest = std::chrono::duration_cast<std::chrono::milliseconds>(m_deadline - m_clock.now());
    return std::clamp(rest, std::chrono::milliseconds{0}, time);
}

} // namespace erhe::net

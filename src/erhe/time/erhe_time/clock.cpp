#include "erhe_time/clock.hpp"

namespace erhe::time {

Clock::~Clock() noexcept = default;

auto Clock::now() const -> Time_point
{
    return std::chrono::steady_clock::now();
}

void Clock::wait_until(std::condition_variable& condition, std::unique_lock<std::mutex>& lock, const Time_point deadline) const
{
    static_cast<void>(condition.wait_until(lock, deadline));
}

auto get_steady_clock() -> const Clock&
{
    static const Clock clock{};
    return clock;
}

} // namespace erhe::time

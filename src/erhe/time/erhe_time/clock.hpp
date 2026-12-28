#pragma once

#include <chrono>
#include <condition_variable>
#include <mutex>

namespace erhe::time {

// The time that a class with a time limit reads and waits for: the steady clock, or a Manual_clock in a test
class Clock
{
public:
    using Time_point = std::chrono::steady_clock::time_point;

    Clock() = default;
    virtual ~Clock() noexcept;
    Clock(const Clock&) = delete;
    auto operator=(const Clock&) -> Clock& = delete;

    [[nodiscard]] virtual auto now() const -> Time_point;

    // Returns at a notification, at the deadline or before it: the caller looks at its condition and at now() again
    virtual void wait_until(std::condition_variable& condition, std::unique_lock<std::mutex>& lock, Time_point deadline) const;
};

[[nodiscard]] auto get_steady_clock() -> const Clock&;

} // namespace erhe::time

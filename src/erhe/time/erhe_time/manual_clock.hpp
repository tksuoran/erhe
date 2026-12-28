#pragma once

#include "erhe_time/clock.hpp"

#include <vector>

namespace erhe::time {

// A clock that stands until a test moves it (doc/erhe/time.md "Clock"). All calls are safe from any thread.
class Manual_clock final : public Clock
{
public:
    Manual_clock();
    ~Manual_clock() noexcept override;

    // Implements Clock
    [[nodiscard]] auto now() const -> Time_point override;
    void wait_until(std::condition_variable& condition, std::unique_lock<std::mutex>& lock, Time_point deadline) const override;

    // Wakes who waits. The caller holds no mutex that a waiting thread needs.
    void advance(std::chrono::steady_clock::duration time);

    // Moves the clock at one of the next calls of now(), 1 being the first: for a thread that looks at the clock again and
    // again while it waits for something else. Does not wake who is in wait_until().
    void advance_at_read(int read, std::chrono::steady_clock::duration time);

    // Blocks until a thread waits for a later time, and moves the clock to the earliest of these times
    void advance_to_next_deadline();

private:
    class Waiter
    {
    public:
        std::condition_variable* condition{nullptr};
        std::mutex*              mutex    {nullptr};
        Time_point               deadline;
    };

    void wake(std::unique_lock<std::mutex>& lock);

    mutable std::mutex              m_mutex; // never held while the mutex of a waiter is taken
    mutable std::condition_variable m_changed;
    mutable std::vector<Waiter*>    m_waiters;
    mutable Time_point              m_now;
    mutable int                     m_reads_left{0}; // until m_time_at_read is added
    std::chrono::steady_clock::duration m_time_at_read{0};
    int                             m_wake_count{0}; // calls of wake() that run: they use the waiters
};

} // namespace erhe::time

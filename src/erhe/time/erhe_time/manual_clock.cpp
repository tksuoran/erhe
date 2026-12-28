#include "erhe_time/manual_clock.hpp"

#include <algorithm>

namespace erhe::time {

Manual_clock::Manual_clock()
    : m_now{std::chrono::steady_clock::now()}
{
}

Manual_clock::~Manual_clock() noexcept = default;

auto Manual_clock::now() const -> Time_point
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    if (m_reads_left > 0) {
        --m_reads_left;
        if (m_reads_left == 0) {
            m_now += m_time_at_read;
        }
    }
    return m_now;
}

void Manual_clock::wait_until(std::condition_variable& condition, std::unique_lock<std::mutex>& lock, const Time_point deadline) const
{
    Waiter waiter{.condition = &condition, .mutex = lock.mutex(), .deadline = deadline};
    {
        const std::lock_guard<std::mutex> own_lock{m_mutex};
        if (m_now >= deadline) {
            return;
        }
        m_waiters.push_back(&waiter);
    }
    m_changed.notify_all();
    condition.wait(lock);

    // wake() can be about to take the mutex of the caller
    lock.unlock();
    {
        std::unique_lock<std::mutex> own_lock{m_mutex};
        m_changed.wait(own_lock, [this]() -> bool { return m_wake_count == 0; });
        std::erase(m_waiters, &waiter);
    }
    lock.lock();
}

void Manual_clock::advance(const std::chrono::steady_clock::duration time)
{
    std::unique_lock<std::mutex> lock{m_mutex};
    m_now += time;
    wake(lock);
}

void Manual_clock::advance_at_read(const int read, const std::chrono::steady_clock::duration time)
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    m_reads_left   = read;
    m_time_at_read = time;
}

void Manual_clock::advance_to_next_deadline()
{
    std::unique_lock<std::mutex> lock{m_mutex};
    const auto is_later = [this](const Waiter* const waiter) -> bool { return waiter->deadline > m_now; };
    m_changed.wait(lock, [this, &is_later]() -> bool { return std::any_of(m_waiters.begin(), m_waiters.end(), is_later); });
    Time_point next = Time_point::max();
    for (const Waiter* const waiter : m_waiters) {
        if (is_later(waiter)) {
            next = std::min(next, waiter->deadline);
        }
    }
    m_now = next;
    wake(lock);
}

void Manual_clock::wake(std::unique_lock<std::mutex>& lock)
{
    const std::vector<Waiter*> waiters = m_waiters;
    ++m_wake_count;
    lock.unlock();
    for (const Waiter* const waiter : waiters) {
        {
            const std::lock_guard<std::mutex> waiter_lock{*waiter->mutex}; // it waits now, and gets the notification
        }
        waiter->condition->notify_all();
    }
    lock.lock();
    --m_wake_count;
    lock.unlock();
    m_changed.notify_all();
}

} // namespace erhe::time

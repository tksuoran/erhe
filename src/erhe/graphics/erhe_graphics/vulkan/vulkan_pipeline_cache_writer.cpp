#include "erhe_graphics/vulkan/vulkan_pipeline_cache_writer.hpp"

#include "erhe_profile/profile.hpp"

#include <algorithm>
#include <utility>

namespace erhe::graphics {

Pipeline_cache_writer::Pipeline_cache_writer(std::function<void()>&& write, const Delays& delays)
    : m_write {std::move(write)}
    , m_delays{delays}
{
    m_thread = std::thread{[this]() { run(); }};
}

Pipeline_cache_writer::~Pipeline_cache_writer() noexcept
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_stop = true;
    }
    m_condition.notify_one();
    m_thread.join();
    if (m_pending) {
        m_write();
    }
}

void Pipeline_cache_writer::on_pipeline_created()
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_latest = Clock::now();
        if (m_pending) {
            return; // the thread waits for the quiet period already
        }
        m_pending = true;
        m_first   = m_latest;
    }
    m_condition.notify_one();
}

void Pipeline_cache_writer::run()
{
    ERHE_PROFILE_THREAD_NAME("Pipeline_cache_writer");

    std::unique_lock<std::mutex> lock{m_mutex};
    for (;;) {
        m_condition.wait(lock, [this]() -> bool { return m_stop || m_pending; });
        while (!m_stop) {
            const Clock::time_point due = std::min(m_latest + m_delays.quiet, m_first + m_delays.limit);
            if (Clock::now() >= due) {
                break;
            }
            m_condition.wait_until(lock, due, [this]() -> bool { return m_stop; });
        }
        if (m_stop) {
            return; // the destructor writes
        }
        m_pending = false; // a pipeline created during the write asks for another one
        lock.unlock();
        m_write();
        lock.lock();
    }
}

} // namespace erhe::graphics

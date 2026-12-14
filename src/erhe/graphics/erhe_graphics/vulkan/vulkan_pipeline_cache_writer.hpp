#pragma once

#include <chrono>
#include <condition_variable>
#include <functional>
#include <mutex>
#include <thread>

namespace erhe::graphics {

// Writes the pipeline cache while the process runs (doc/erhe/vulkan_backend.md "Pipeline cache persistence"): a process
// the system ends never reaches the device's destructor. No Vulkan handles, so it is tested without a device.
class Pipeline_cache_writer
{
public:
    class Delays
    {
    public:
        std::chrono::milliseconds quiet{1000}; // without a new pipeline
        std::chrono::milliseconds limit{5000}; // since the first pipeline the file may lack
    };

    // write runs on the writer's thread, and on the destroying thread.
    Pipeline_cache_writer(std::function<void()>&& write, const Delays& delays);
    // Writes what is not written yet.
    ~Pipeline_cache_writer() noexcept;
    Pipeline_cache_writer(const Pipeline_cache_writer&) = delete;
    void operator=       (const Pipeline_cache_writer&) = delete;

    // Any thread.
    void on_pipeline_created();

private:
    using Clock = std::chrono::steady_clock;

    void run();

    std::function<void()>   m_write;
    Delays                  m_delays;
    std::mutex              m_mutex;
    std::condition_variable m_condition;
    bool                    m_pending{false}; // guarded by m_mutex, with the members below
    bool                    m_stop   {false};
    Clock::time_point       m_first  {};
    Clock::time_point       m_latest {};
    std::thread             m_thread;
};

} // namespace erhe::graphics

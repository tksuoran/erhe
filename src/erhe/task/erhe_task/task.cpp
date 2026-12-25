#include "erhe_task/task.hpp"
#include "erhe_task/task_log.hpp"

#include "erhe_graphics/scoped_worker_context.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <condition_variable>
#include <exception>
#include <memory>
#include <mutex>

namespace erhe::task {

void verify_thread_may_spawn(const std::source_location& location)
{
    if (!erhe::graphics::thread_holds_worker_context()) {
        return;
    }
    const std::source_location* const acquire_site = erhe::graphics::thread_worker_context_acquire_site();
    ERHE_FATAL(
        "task spawn at %s:%u on a thread holding GL worker context slot %d (context acquired at %s:%u)",
        location.file_name(),
        static_cast<unsigned int>(location.line()),
        erhe::graphics::thread_worker_context_slot(),
        (acquire_site != nullptr) ? acquire_site->file_name() : "?",
        (acquire_site != nullptr) ? static_cast<unsigned int>(acquire_site->line()) : 0u
    );
}

auto log_task_exception(const std::source_location& location) -> std::string
{
    std::string message;
    try {
        throw;
    } catch (const std::exception& e) {
        message = e.what();
    } catch (...) {
        message = "unknown exception";
    }
    log_task->error("{}:{}: task failed: {}", location.file_name(), location.line(), message);
    return message;
}

void run_and_wait(tf::Executor& executor, tf::Taskflow& taskflow, const std::source_location location)
{
    run(executor, taskflow, location).get();
}

namespace {

class Index_loop
{
public:
    Index_loop(const std::size_t count, const std::function<void(std::size_t)>& f)
        : m_count{count}
        , m_f    {&f}
    {
    }

    // A worker that arrives after the last index was taken touches nothing of the caller.
    void run()
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        while (m_next < m_count) {
            const std::size_t index = m_next++;
            lock.unlock();
            std::exception_ptr exception;
            try {
                (*m_f)(index);
            } catch (...) {
                exception = std::current_exception();
            }
            lock.lock();
            ++m_finished;
            if (exception) {
                if (!m_exception) {
                    m_exception = exception;
                }
                m_finished += m_count - m_next; // skipped
                m_next      = m_count;
            }
        }
        if (m_finished == m_count) {
            m_all_finished.notify_all();
        }
    }

    void wait()
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        m_all_finished.wait(lock, [this]() -> bool { return m_finished == m_count; });
        if (m_exception) {
            std::rethrow_exception(m_exception);
        }
    }

private:
    std::mutex                              m_mutex;
    std::condition_variable                 m_all_finished;
    const std::size_t                       m_count;
    const std::function<void(std::size_t)>* m_f; // the caller's, valid until wait() returns
    std::size_t                             m_next    {0};
    std::size_t                             m_finished{0}; // or skipped
    std::exception_ptr                      m_exception;    // the first one
};

} // anonymous namespace

void for_each_index(
    tf::Executor&                           executor,
    const std::size_t                       count,
    const std::function<void(std::size_t)>& f,
    const std::source_location              location
)
{
    if (count == 0) {
        return;
    }
    if (count == 1) {
        f(0);
        return;
    }
    // Shared: a worker may reach run() after the caller has returned.
    const std::shared_ptr<Index_loop> loop         = std::make_shared<Index_loop>(count, f);
    const std::size_t                 helper_count = std::min(count - 1, executor.num_workers());
    for (std::size_t i = 0; i < helper_count; ++i) {
        spawn(executor, [loop]() { loop->run(); }, location);
    }
    loop->run();
    loop->wait();
}

} // namespace erhe::task

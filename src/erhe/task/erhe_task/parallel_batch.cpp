#include "erhe_task/parallel_batch.hpp"
#include "erhe_task/task.hpp"
#include "erhe_task/task_log.hpp"

#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <chrono>
#include <condition_variable>
#include <exception>
#include <utility>

namespace erhe::task {

// The builds of a started batch; a worker that arrives after the last build was taken touches nothing else.
class Parallel_batch::Background
{
public:
    Background(std::vector<Entry>&& entries, const std::string_view name)
        : m_entries{std::move(entries)}
        , m_name   {name}
        , m_start  {std::chrono::steady_clock::now()}
    {
    }

    // Builds until none is left to take; returns the number this thread built.
    auto run_builds(const char* const thread_label) -> std::size_t
    {
        std::size_t built = 0;
        std::unique_lock<std::mutex> lock{m_mutex};
        while (!m_stopped && (m_next < m_entries.size())) {
            const std::size_t index = m_next++;
            ++m_running;
            lock.unlock();
            std::exception_ptr exception;
            try {
                if (m_entries[index].build) {
                    m_entries[index].build();
                }
            } catch (...) {
                exception = std::current_exception();
            }
            ++built;
            lock.lock();
            --m_running;
            ++m_finished;
            if (exception && !m_exception) {
                m_exception = exception;
            }
            if (m_finished == m_entries.size()) {
                const std::chrono::duration<double, std::milli> elapsed = std::chrono::steady_clock::now() - m_start;
                log_task->info("{}: {} builds done in {:.1f} ms (last on the {})", m_name, m_entries.size(), elapsed.count(), thread_label);
            }
        }
        if (m_running == 0) {
            m_idle.notify_all();
        }
        return built;
    }

    // Waits for the running builds; returns the entries and the first build exception.
    auto take(std::vector<Entry>& out_entries) -> std::exception_ptr
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        m_idle.wait(lock, [this]() -> bool { return m_running == 0; });
        out_entries = std::move(m_entries);
        m_entries.clear();
        m_next = 0;
        return m_exception;
    }

    void stop()
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        m_stopped = true;
        m_idle.wait(lock, [this]() -> bool { return m_running == 0; });
        m_entries.clear();
        m_next = 0;
    }

    [[nodiscard]] auto get_name () const -> const std::string& { return m_name; }
    [[nodiscard]] auto get_start() const -> std::chrono::steady_clock::time_point { return m_start; }

private:
    std::mutex                            m_mutex;
    std::condition_variable               m_idle;
    std::vector<Entry>                    m_entries;
    std::string                           m_name;
    std::chrono::steady_clock::time_point m_start;
    std::size_t                           m_next    {0};
    std::size_t                           m_running {0};
    std::size_t                           m_finished{0};
    bool                                  m_stopped {false};
    std::exception_ptr                    m_exception; // the first one
};

Parallel_batch::Parallel_batch() = default;

Parallel_batch::~Parallel_batch() noexcept
{
    stop();
}

void Parallel_batch::add(std::function<void()> build, std::function<void()> finish)
{
    m_entries.push_back(Entry{.build = std::move(build), .finish = std::move(finish)});
}

void Parallel_batch::run(tf::Executor& executor, const std::source_location location)
{
    ERHE_PROFILE_FUNCTION();

    // Entries added by a finish go to the next run.
    std::vector<Entry> entries = std::move(m_entries);
    m_entries.clear();
    for_each_index(
        executor,
        entries.size(),
        [&entries](const std::size_t index) -> void {
            if (entries[index].build) {
                entries[index].build();
            }
        },
        location
    );
    finish(entries);
}

void Parallel_batch::run_on_calling_thread()
{
    ERHE_PROFILE_FUNCTION();

    std::vector<Entry> entries = std::move(m_entries);
    m_entries.clear();
    for (Entry& entry : entries) {
        if (entry.build) {
            entry.build();
        }
    }
    finish(entries);
}

void Parallel_batch::verify_not_in_join() const
{
    const std::lock_guard<std::mutex> lock{m_join_thread_mutex};
    ERHE_VERIFY(m_join_thread != std::this_thread::get_id()); // a finish calling join(), start() or stop() would deadlock
}

void Parallel_batch::start(tf::Executor& executor, const std::string_view name, const std::source_location location)
{
    verify_not_in_join();
    const std::lock_guard<std::mutex> lock{m_join_mutex};
    if (m_entries.empty()) {
        return;
    }
    const std::size_t task_count = std::min(m_entries.size(), std::max(executor.num_workers(), std::size_t{1}));
    m_background = std::make_shared<Background>(std::move(m_entries), name);
    m_entries.clear();
    for (std::size_t i = 0; i < task_count; ++i) {
        spawn(executor, [background = m_background]() { static_cast<void>(background->run_builds("worker")); }, location);
    }
}

void Parallel_batch::join()
{
    ERHE_PROFILE_FUNCTION();

    verify_not_in_join();
    const std::lock_guard<std::mutex> lock{m_join_mutex};
    class Join_thread_scope
    {
    public:
        explicit Join_thread_scope(Parallel_batch& batch) : m_batch{batch}
        {
            const std::lock_guard<std::mutex> lock{m_batch.m_join_thread_mutex};
            m_batch.m_join_thread = std::this_thread::get_id();
        }
        ~Join_thread_scope() noexcept
        {
            const std::lock_guard<std::mutex> lock{m_batch.m_join_thread_mutex};
            m_batch.m_join_thread = std::thread::id{};
        }
        Join_thread_scope(const Join_thread_scope&) = delete;
        void operator=   (const Join_thread_scope&) = delete;
    private:
        Parallel_batch& m_batch;
    };
    const Join_thread_scope join_thread_scope{*this};
    if (!m_background) {
        if (!m_entries.empty()) {
            run_on_calling_thread();
        }
        return;
    }
    const std::chrono::steady_clock::time_point join_start = std::chrono::steady_clock::now();
    const std::size_t        built_here = m_background->run_builds("joining thread");
    std::vector<Entry>       entries;
    const std::exception_ptr exception  = m_background->take(entries);
    const std::chrono::steady_clock::time_point now = std::chrono::steady_clock::now();
    log_task->info(
        "{}: joined {:.1f} ms after start, waited {:.1f} ms, {} of {} builds on the joining thread",
        m_background->get_name(),
        std::chrono::duration<double, std::milli>(now - m_background->get_start()).count(),
        std::chrono::duration<double, std::milli>(now - join_start).count(),
        built_here,
        entries.size()
    );
    m_background.reset();
    if (exception) {
        std::rethrow_exception(exception);
    }
    finish(entries);
}

void Parallel_batch::stop()
{
    verify_not_in_join();
    const std::lock_guard<std::mutex> lock{m_join_mutex};
    if (m_background) {
        m_background->stop();
        m_background.reset();
    }
    m_entries.clear();
}

void Parallel_batch::finish(std::vector<Entry>& entries)
{
    for (Entry& entry : entries) {
        if (entry.finish) {
            entry.finish();
        }
    }
}

auto Parallel_batch::size() const -> std::size_t
{
    return m_entries.size();
}

} // namespace erhe::task

#pragma once

#include <taskflow/taskflow.hpp>

#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <source_location>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace erhe::task {

// Work gathered from several owners, run in one parallel pass (doc/erhe/task.md "Parallel batch").
class Parallel_batch
{
public:
    Parallel_batch();
    ~Parallel_batch() noexcept; // stop()
    Parallel_batch(const Parallel_batch&) = delete;
    void operator= (const Parallel_batch&) = delete;

    // build runs on any thread of run(); finish runs on the thread of run() after every build, in add order.
    void add(std::function<void()> build, std::function<void()> finish = {});

    // Runs every build on the executor's workers and the calling thread, then every finish; empties the batch.
    void run(tf::Executor& executor, const std::source_location location = std::source_location::current());

    // As run(), with every build on the calling thread.
    void run_on_calling_thread();

    // Starts every build on the executor's workers and returns at once; join() ends the batch (doc/erhe/task.md
    // "Background batch").
    void start(tf::Executor& executor, std::string_view name, const std::source_location location = std::source_location::current());

    // Takes the started builds no worker has begun, waits for the others, then runs every finish on the calling thread;
    // without start(), as run_on_calling_thread(). Any thread; returns at once when nothing is left.
    void join();

    // Drops the started builds no worker has begun, and every finish; waits for the running builds.
    void stop();

    [[nodiscard]] auto size() const -> std::size_t;

private:
    class Entry
    {
    public:
        std::function<void()> build;
        std::function<void()> finish;
    };
    class Background;

    static void finish(std::vector<Entry>& entries);
    void verify_not_in_join() const;

    std::vector<Entry>          m_entries;
    mutable std::mutex          m_join_mutex; // held by join() and stop() until they return
    mutable std::mutex          m_join_thread_mutex;
    std::thread::id             m_join_thread; // m_join_thread_mutex; the thread in join(), which runs the finishes
    std::shared_ptr<Background> m_background; // shared with the workers' tasks
};

} // namespace erhe::task

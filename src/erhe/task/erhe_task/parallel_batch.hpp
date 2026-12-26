#pragma once

#include <taskflow/taskflow.hpp>

#include <cstddef>
#include <functional>
#include <source_location>
#include <vector>

namespace erhe::task {

// Work gathered from several owners, run in one parallel pass (doc/erhe/task.md "Parallel batch").
class Parallel_batch
{
public:
    Parallel_batch();
    ~Parallel_batch() noexcept;
    Parallel_batch(const Parallel_batch&) = delete;
    void operator= (const Parallel_batch&) = delete;

    // build runs on any thread of run(); finish runs on the thread of run() after every build, in add order.
    void add(std::function<void()> build, std::function<void()> finish = {});

    // Runs every build on the executor's workers and the calling thread, then every finish; empties the batch.
    void run(tf::Executor& executor, const std::source_location location = std::source_location::current());

    // As run(), with every build on the calling thread.
    void run_on_calling_thread();

    [[nodiscard]] auto size() const -> std::size_t;

private:
    class Entry
    {
    public:
        std::function<void()> build;
        std::function<void()> finish;
    };

    static void finish(std::vector<Entry>& entries);

    std::vector<Entry> m_entries;
};

} // namespace erhe::task

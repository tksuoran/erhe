#include "erhe_task/executor.hpp"
#include "erhe_task/task.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <future>
#include <memory>
#include <vector>

namespace {

[[nodiscard]] auto make_test_executor() -> std::unique_ptr<tf::Executor>
{
    return erhe::task::make_executor(
        erhe::task::Executor_create_info{.name = "Test fg", .thread_count = 3, .priority = erhe::task::Worker_priority::normal}
    );
}

TEST(For_each_index, calls_every_index_once)
{
    const std::unique_ptr<tf::Executor> executor = make_test_executor();
    for (const std::size_t count : {std::size_t{0}, std::size_t{1}, std::size_t{2}, std::size_t{5}, std::size_t{1000}}) {
        for (int repeat = 0; repeat < 100; ++repeat) {
            std::vector<int> calls(count, 0); // one element per call: no two calls write the same one
            erhe::task::for_each_index(*executor, count, [&calls](const std::size_t i) { ++calls[i]; });
            ASSERT_EQ(std::count(calls.begin(), calls.end(), 1), static_cast<std::ptrdiff_t>(count));
        }
    }
    executor->wait_for_all();
}

TEST(For_each_index, returns_while_every_worker_is_blocked)
{
    const std::unique_ptr<tf::Executor> executor = make_test_executor();
    std::promise<void>       release;
    std::shared_future<void> released = release.get_future().share();
    for (std::size_t i = 0; i < executor->num_workers(); ++i) {
        erhe::task::spawn(*executor, [released]() { released.wait(); });
    }
    std::vector<int> calls(10, 0);
    erhe::task::for_each_index(*executor, calls.size(), [&calls](const std::size_t i) { ++calls[i]; });
    EXPECT_EQ(std::count(calls.begin(), calls.end(), 1), 10);
    release.set_value();
    executor->wait_for_all(); // the late workers run after the call has returned
    EXPECT_EQ(std::count(calls.begin(), calls.end(), 1), 10);
}

TEST(For_each_index, runs_on_a_worker_of_its_own_executor)
{
    const std::unique_ptr<tf::Executor> executor = make_test_executor();
    std::vector<int> calls(100, 0);
    erhe::task::spawn(*executor, [&executor, &calls]() {
        erhe::task::for_each_index(*executor, calls.size(), [&calls](const std::size_t i) { ++calls[i]; });
    });
    executor->wait_for_all();
    EXPECT_EQ(std::count(calls.begin(), calls.end(), 1), 100);
}

} // anonymous namespace

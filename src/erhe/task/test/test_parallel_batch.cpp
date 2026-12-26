#include "erhe_task/executor.hpp"
#include "erhe_task/parallel_batch.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <thread>
#include <vector>

namespace {

[[nodiscard]] auto make_test_executor() -> std::unique_ptr<tf::Executor>
{
    return erhe::task::make_executor(
        erhe::task::Executor_create_info{.name = "Test fg", .thread_count = 3, .priority = erhe::task::Worker_priority::normal}
    );
}

TEST(Parallel_batch, builds_each_entry_once_then_finishes_in_add_order_on_the_caller)
{
    const std::unique_ptr<tf::Executor> executor = make_test_executor();
    for (const bool on_executor : {true, false}) {
        constexpr std::size_t count = 50;
        std::vector<int>      builds(count, 0); // one element per entry: no two builds write the same one
        std::vector<int>      builds_seen_by_finish(count, 0);
        std::vector<std::size_t> finish_order;
        const std::thread::id caller = std::this_thread::get_id();
        bool finish_off_caller = false;
        erhe::task::Parallel_batch batch;
        for (std::size_t i = 0; i < count; ++i) {
            batch.add(
                [&builds, i]() { ++builds[i]; },
                [&, i]() {
                    builds_seen_by_finish[i] = static_cast<int>(std::count(builds.begin(), builds.end(), 1));
                    finish_order.push_back(i);
                    finish_off_caller = finish_off_caller || (std::this_thread::get_id() != caller);
                }
            );
        }
        EXPECT_EQ(batch.size(), count);
        if (on_executor) {
            batch.run(*executor);
        } else {
            batch.run_on_calling_thread();
        }
        EXPECT_EQ(batch.size(), 0);
        EXPECT_EQ(std::count(builds.begin(), builds.end(), 1), static_cast<std::ptrdiff_t>(count));
        EXPECT_EQ(std::count(builds_seen_by_finish.begin(), builds_seen_by_finish.end(), static_cast<int>(count)), static_cast<std::ptrdiff_t>(count));
        ASSERT_EQ(finish_order.size(), count);
        EXPECT_TRUE(std::is_sorted(finish_order.begin(), finish_order.end()));
        EXPECT_FALSE(finish_off_caller);
    }
    executor->wait_for_all();
}

TEST(Parallel_batch, rethrows_a_build_exception_and_runs_no_finish)
{
    const std::unique_ptr<tf::Executor> executor = make_test_executor();
    erhe::task::Parallel_batch batch;
    int finishes = 0;
    batch.add([]() {}, [&finishes]() { ++finishes; });
    batch.add([]() { throw std::runtime_error{"build failed"}; }, [&finishes]() { ++finishes; });
    EXPECT_THROW(batch.run(*executor), std::runtime_error);
    EXPECT_EQ(finishes, 0);
    executor->wait_for_all();
}

} // anonymous namespace

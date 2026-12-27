#include "erhe_task/executor.hpp"
#include "erhe_task/parallel_batch.hpp"
#include "erhe_task/task.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstddef>
#include <memory>
#include <future>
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

TEST(Parallel_batch, start_then_join_builds_each_entry_once_and_finishes_on_the_joining_thread)
{
    const std::unique_ptr<tf::Executor> executor = make_test_executor();
    constexpr std::size_t    count = 50;
    std::vector<int>         builds(count, 0);
    std::vector<std::size_t> finish_order;
    const std::thread::id    caller = std::this_thread::get_id();
    bool finish_off_caller = false;
    erhe::task::Parallel_batch batch;
    for (std::size_t i = 0; i < count; ++i) {
        batch.add(
            [&builds, i]() { ++builds[i]; },
            [&, i]() {
                finish_order.push_back(i);
                finish_off_caller = finish_off_caller || (std::this_thread::get_id() != caller);
            }
        );
    }
    batch.start(*executor, "test");
    EXPECT_EQ(batch.size(), 0);
    batch.join();
    EXPECT_EQ(std::count(builds.begin(), builds.end(), 1), static_cast<std::ptrdiff_t>(count));
    ASSERT_EQ(finish_order.size(), count);
    EXPECT_TRUE(std::is_sorted(finish_order.begin(), finish_order.end()));
    EXPECT_FALSE(finish_off_caller);
    batch.join(); // nothing left: no finish runs again
    EXPECT_EQ(finish_order.size(), count);
    executor->wait_for_all();
}

TEST(Parallel_batch, join_takes_the_builds_no_worker_started)
{
    const std::unique_ptr<tf::Executor> executor = erhe::task::make_executor(
        erhe::task::Executor_create_info{.name = "Test one", .thread_count = 1, .priority = erhe::task::Worker_priority::normal}
    );
    std::promise<void>       release;
    std::shared_future<void> released = release.get_future().share();
    erhe::task::spawn(*executor, [released]() { released.wait(); }); // holds the only worker
    int builds   = 0;
    int finishes = 0;
    erhe::task::Parallel_batch batch;
    batch.add([&builds]() { ++builds; }, [&finishes]() { ++finishes; });
    batch.add([&builds]() { ++builds; }, [&finishes]() { ++finishes; });
    batch.start(*executor, "test");
    batch.join(); // the only worker is held: the joining thread builds both
    EXPECT_EQ(builds, 2);
    EXPECT_EQ(finishes, 2);
    release.set_value();
    executor->wait_for_all();
    EXPECT_EQ(builds, 2);
}

TEST(Parallel_batch, stop_drops_the_builds_no_worker_started)
{
    const std::unique_ptr<tf::Executor> executor = erhe::task::make_executor(
        erhe::task::Executor_create_info{.name = "Test one", .thread_count = 1, .priority = erhe::task::Worker_priority::normal}
    );
    std::promise<void>       release;
    std::shared_future<void> released = release.get_future().share();
    erhe::task::spawn(*executor, [released]() { released.wait(); }); // holds the only worker
    int builds   = 0;
    int finishes = 0;
    erhe::task::Parallel_batch batch;
    batch.add([&builds]() { ++builds; }, [&finishes]() { ++finishes; });
    batch.start(*executor, "test");
    batch.stop();
    release.set_value();
    executor->wait_for_all();
    batch.join();
    EXPECT_EQ(builds, 0);
    EXPECT_EQ(finishes, 0);
}

TEST(Parallel_batch, join_rethrows_a_started_build_exception_and_runs_no_finish)
{
    const std::unique_ptr<tf::Executor> executor = make_test_executor();
    erhe::task::Parallel_batch batch;
    int finishes = 0;
    batch.add([]() {}, [&finishes]() { ++finishes; });
    batch.add([]() { throw std::runtime_error{"build failed"}; }, [&finishes]() { ++finishes; });
    batch.start(*executor, "test");
    EXPECT_THROW(batch.join(), std::runtime_error);
    EXPECT_EQ(finishes, 0);
    executor->wait_for_all();
}

} // anonymous namespace

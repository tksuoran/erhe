#include "erhe_task/executor.hpp"
#include "erhe_task/task.hpp"

#include <gtest/gtest.h>

#include <cstddef>
#include <future>
#include <memory>
#include <mutex>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {

[[nodiscard]] auto make_test_executor(const std::size_t thread_count) -> std::unique_ptr<tf::Executor>
{
    return erhe::task::make_executor(
        erhe::task::Executor_create_info{.name = "Test fg", .thread_count = thread_count, .priority = erhe::task::Worker_priority::normal}
    );
}

TEST(Task_exceptions, run_caught_returns_the_message)
{
    EXPECT_FALSE(erhe::task::run_caught([]() {}).has_value());
    EXPECT_EQ(erhe::task::run_caught([]() { throw std::runtime_error{"no data"}; }), std::optional<std::string>{"no data"});
    EXPECT_EQ(erhe::task::run_caught([]() { throw 1; }), std::optional<std::string>{"unknown exception"});
}

TEST(Task_exceptions, a_batch_gives_the_exception_to_the_caller)
{
    const std::unique_ptr<tf::Executor> executor = make_test_executor(1);
    tf::Taskflow taskflow;
    bool         later = false;
    tf::Task throws = taskflow.emplace([]() { throw std::runtime_error{"batch"}; });
    tf::Task after  = taskflow.emplace([&later]() { later = true; });
    throws.precede(after);
    EXPECT_THROW(erhe::task::run_and_wait(*executor, taskflow), std::runtime_error);
    EXPECT_FALSE(later);
}

TEST(Task_exceptions, an_index_loop_ends_and_gives_the_exception_to_the_caller)
{
    const std::unique_ptr<tf::Executor> executor = make_test_executor(3);
    for (int repeat = 0; repeat < 100; ++repeat) {
        for (const std::size_t count : {std::size_t{1}, std::size_t{2}, std::size_t{200}}) {
            std::vector<int> calls(count, 0); // one element per call
            EXPECT_THROW(
                erhe::task::for_each_index(*executor, count, [&calls, count](const std::size_t i) {
                    ++calls[i];
                    if (i == (count / 2)) {
                        throw std::runtime_error{"index"};
                    }
                }),
                std::runtime_error
            );
            EXPECT_EQ(calls[count / 2], 1);
        }
    }
    executor->wait_for_all();
}

TEST(Task_exceptions, the_tasks_after_a_failed_one_run)
{
    const std::unique_ptr<tf::Executor> executor = make_test_executor(1);
    std::promise<void>       release;
    std::shared_future<void> released = release.get_future().share();
    erhe::task::spawn(*executor, [released]() { released.wait(); });
    erhe::task::spawn(*executor, []() { throw std::runtime_error{"spawned"}; });

    std::vector<tf::AsyncTask> none;
    std::vector<tf::AsyncTask> first{
        erhe::task::spawn_dependent(*executor, []() { throw std::runtime_error{"first"}; }, none.begin(), none.end())
    };
    std::promise<void> second_ran;
    static_cast<void>(erhe::task::spawn_dependent(*executor, [&second_ran]() { second_ran.set_value(); }, first.begin(), first.end()));
    release.set_value();
    second_ran.get_future().get();
    executor->wait_for_all();
}

} // anonymous namespace

#pragma once

#include <taskflow/taskflow.hpp>

#include <cstddef>
#include <functional>
#include <optional>
#include <source_location>
#include <string>
#include <utility>

namespace erhe::task {

// Spawn-site guard for the GL worker-context blocking invariant - proposal A
// of doc/erhe/gl_worker_context_enforcement.md. All task SCHEDULING goes through
// these wrappers, which assert that the calling thread holds no worker GL
// context: a thread holding one of the four pool slots must never spawn
// tasks, because parking on them while holding wedges the fixed-size pool
// (and a fire-and-forget spawn is forbidden too - whether the spawner also
// waits is not something the guard can see).
//
// Graph CONSTRUCTION is not scheduling: tf::Taskflow::emplace only appends
// to a graph and is deliberately not wrapped - run() is the schedule point
// and is. tf::Subflow::emplace IS wrapped: its schedule point is the join
// that always follows in the same task body, and the emplace is the
// checkable proxy for it.
//
// The guard is a proxy, not the invariant. It misses: waiting on tasks
// spawned before the context was acquired, blocking on non-task primitives,
// call sites reaching tf::Executor directly (a CI grep polices those), and
// non-taskflow pools (BVH, geogram, xatlas). The taskflow observer (B) and
// the acquire watchdog (E) cover part of that gap.

// Aborts when the calling thread holds a worker GL context slot. Active in
// Release, like the ERHE_VERIFY_GL_THREAD_* guards.
void verify_thread_may_spawn(const std::source_location& location);

// Aborts when a worker of a Worker_priority::lowered executor made by
// make_executor() spawns onto another executor. Active in Release.
void verify_executor_may_spawn(const tf::Executor& target, const std::source_location& location);

// Inside a catch block: logs the exception with the location and returns its message.
[[nodiscard]] auto log_task_exception(const std::source_location& location) -> std::string;

// Where the work of a task ends (doc/erhe/task.md "Exceptions"): calls f(); an exception that leaves it is logged and
// its message returned, for the caller to end the state that waits for the work.
template <typename F>
[[nodiscard]] auto run_caught(
    F&&                        f,
    const std::source_location location = std::source_location::current()
) -> std::optional<std::string>
{
    try {
        std::forward<F>(f)();
    } catch (...) {
        return log_task_exception(location);
    }
    return {};
}

// executor.silent_async: schedules immediately. An exception that leaves f is logged and ends there.
template <typename F>
void spawn(
    tf::Executor&              executor,
    F&&                        f,
    const std::source_location location = std::source_location::current()
)
{
    verify_thread_may_spawn(location);
    verify_executor_may_spawn(executor, location);
    executor.silent_async(
        [f = std::forward<F>(f), location]() mutable {
            static_cast<void>(run_caught(f, location));
        }
    );
}

// executor.silent_dependent_async: schedules once the predecessors finish -
// the join counter is armed at call time, so the call is the schedule point.
// An exception that leaves f is logged and ends there; the tasks after it run.
template <typename F, typename I>
[[nodiscard]] auto spawn_dependent(
    tf::Executor&              executor,
    F&&                        f,
    I                          first,
    I                          last,
    const std::source_location location = std::source_location::current()
) -> tf::AsyncTask
{
    verify_thread_may_spawn(location);
    verify_executor_may_spawn(executor, location);
    return executor.silent_dependent_async(
        [f = std::forward<F>(f), location]() mutable {
            static_cast<void>(run_caught(f, location));
        },
        first,
        last
    );
}

// Calls f(0) .. f(count - 1) once each, in no order, on the calling thread and the executor's workers; returns when
// every call has returned. The caller takes indices too, so busy or blocked workers delay it and never stop it.
// The first exception of f skips the indices not started and is rethrown here.
void for_each_index(
    tf::Executor&                            executor,
    std::size_t                              count,
    const std::function<void(std::size_t)>&  f,
    const std::source_location               location = std::source_location::current()
);

// Runs a built tf::Taskflow and returns when it has ended. The first exception of a task skips the tasks not
// started and is rethrown here.
void run_and_wait(
    tf::Executor&              executor,
    tf::Taskflow&              taskflow,
    const std::source_location location = std::source_location::current()
);

// executor.run: the schedule point for a built tf::Taskflow. The future holds the first exception of a task: the
// owner takes it with get(), since wait() drops it. A caller that only waits uses run_and_wait().
[[nodiscard]] inline auto run(
    tf::Executor&              executor,
    tf::Taskflow&              taskflow,
    const std::source_location location = std::source_location::current()
) -> tf::Future<void>
{
    verify_thread_may_spawn(location);
    verify_executor_may_spawn(executor, location);
    return executor.run(taskflow);
}

// subflow.emplace: proxy for the Subflow::join that schedules the children.
template <typename F>
auto emplace(
    tf::Subflow&               subflow,
    F&&                        f,
    const std::source_location location = std::source_location::current()
) -> tf::Task
{
    verify_thread_may_spawn(location);
    verify_executor_may_spawn(subflow.executor(), location);
    return subflow.emplace(std::forward<F>(f));
}

} // namespace erhe::task

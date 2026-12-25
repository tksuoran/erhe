#pragma once

#include <functional>
#include <utility>

namespace erhe::defer {

// Runs the callback at the end of the scope; ERHE_DEFER() makes one.
class Defer
{
public:
    explicit Defer(std::function<void()> callback)
        : m_callback{std::move(callback)}
    {
    }

    ~Defer() noexcept
    {
        m_callback();
    }

    Defer         (const Defer&) = delete;
    void operator=(const Defer&) = delete;
    Defer         (Defer&&)      = delete;
    void operator=(Defer&&)      = delete;

private:
    std::function<void()> m_callback;
};

} // namespace erhe::defer

#define ERHE_DEFER_2(fun, count) erhe::defer::Defer defer_ ## count(fun)
#define ERHE_DEFER_1(fun, count) ERHE_DEFER_2(fun, count)
#define ERHE_DEFER_FUN(fun) ERHE_DEFER_1(fun, __COUNTER__)
#define ERHE_DEFER(statements) ERHE_DEFER_FUN( [&]() { statements } )

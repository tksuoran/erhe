# erhe_time

Stability: stable

## Purpose
Time-related utilities providing high-precision sleep, scoped timers for profiling initialization and frame phases, and timestamp string formatting. The sleep implementation uses platform-specific high-resolution timers (Windows waitable timers) for sub-millisecond accuracy.

## Key Types
- `Timer` -- Named timer that records start/end time points. All timers register in a global list accessible via `Timer::all_timers()`. Provides `format_duration()` for human-readable output.
- `Scoped_timer` -- RAII wrapper that calls `Timer::begin()` on construction and `Timer::end()` on destruction.

- `Clock` (`clock.hpp`) -- The time that a class with a time limit reads and waits for; `Manual_clock` (`manual_clock.hpp`) is the one of a test. See "Clock".

## Public API
- `sleep_initialize()` -- Must be called once before using sleep functions. Returns success.
- `sleep_for(duration)` -- Sleeps for the given `std::chrono` duration with high precision.
- `sleep_for_100ns(count)` -- Sleeps for the given number of 100-nanosecond intervals.
- `timestamp()` / `timestamp_short()` -- Returns current date/time as a formatted string.
- `format_duration(duration)` -- Formats a `steady_clock::duration` as a human-readable string.

## Clock

A class whose behavior depends on time (a timeout, a retry, a renewal) takes a `const Clock&`, `get_steady_clock()` by default, and
calls `now()` and `wait_until()` in place of `std::chrono::steady_clock` and `std::condition_variable::wait_until()`. Its test
passes a `Manual_clock`, so the result does not depend on how fast the computer is:

- The clock stands until the test moves it. A test in which it stands proves that something else than the time ended a wait.
- `advance(time)` moves it and wakes who waits in `wait_until()`.
- `advance_to_next_deadline()` blocks until a thread waits, then moves the clock to the time it waits for. Use it when the thread
  under test computes the deadline by itself.
- `advance_at_read(read, time)` moves it at a later call of `now()`. It is for a thread that waits for something else, such as a
  socket, and looks at the clock before each try: by the given call it has tried again.

A wait for something that does come (a thread, a loopback connection) uses the real clock, with a limit of minutes that only a hang reaches.

## Dependencies
- fmt (string formatting)
- erhe::log (private, for logging)
- erhe::profile (private, for profiling mutex)

## Notes
- On Windows, `sleep_for` uses `CreateWaitableTimerExW` with `CREATE_WAITABLE_TIMER_HIGH_RESOLUTION` for better than 1ms precision.
- The global timer list is thread-safe (mutex-protected).

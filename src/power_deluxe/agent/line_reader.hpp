#pragma once

#include <chrono>
#include <condition_variable>
#include <cstddef>
#include <deque>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

namespace power_deluxe {

constexpr std::size_t max_line_bytes = 64 * 1024;

class Input_line
{
public:
    std::string text;
    bool        is_too_long{false}; // the text is empty; the line was dropped
};

// A thread that reads the lines of a file descriptor into a queue (doc/power_deluxe.md "Agent program"). The thread can be blocked in
// read() when the reader is destroyed: it is detached and holds the shared state, so nothing it uses goes away.
class Line_reader
{
public:
    // The reader reads from this descriptor; 0 is standard input
    explicit Line_reader(int descriptor);
    ~Line_reader() noexcept;
    Line_reader(const Line_reader&) = delete;
    auto operator=(const Line_reader&) -> Line_reader& = delete;

    // The queue is at most queue_limit lines; the thread waits for the main thread when it is full
    void start();

    // Appends the queued lines to the result, after waiting for one at most the time
    void take_lines(std::vector<Input_line>& result, std::chrono::milliseconds wait);

    // The input has ended and all lines were taken
    [[nodiscard]] auto is_at_end() const -> bool;

    static constexpr std::size_t queue_limit = 64;

private:
    class Shared
    {
    public:
        std::mutex              mutex;
        std::condition_variable changed;
        std::deque<Input_line>  lines;
        bool                    has_ended{false};
    };

    static void run(const std::shared_ptr<Shared>& shared, int descriptor);

    int                     m_descriptor;
    std::shared_ptr<Shared> m_shared;
    bool                    m_has_started{false};
};

} // namespace power_deluxe

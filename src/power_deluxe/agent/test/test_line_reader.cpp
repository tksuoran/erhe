#include "line_reader.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <string>
#include <vector>

#if !defined(_WIN32)
#   include <unistd.h>

namespace power_deluxe::test {

namespace {

constexpr std::chrono::minutes time_limit{10}; // ends a test that hangs; no test waits for it

class Pipe
{
public:
    Pipe() { EXPECT_EQ(pipe(m_descriptors), 0); }
    ~Pipe() { close_write(); close_read(); }

    void write_text(const std::string& text)
    {
        std::size_t done = 0;
        while (done < text.size()) {
            const long long count = write(m_descriptors[1], text.data() + done, text.size() - done);
            ASSERT_GT(count, 0);
            done += static_cast<std::size_t>(count);
        }
    }

    void close_write()
    {
        if (m_descriptors[1] >= 0) {
            close(m_descriptors[1]);
            m_descriptors[1] = -1;
        }
    }

    // A thread that is still reading would read what the next pipe gets with the same number
    void leave_read_open() { m_descriptors[0] = -1; }

    [[nodiscard]] auto get_read() const -> int { return m_descriptors[0]; }

private:
    void close_read()
    {
        if (m_descriptors[0] >= 0) {
            close(m_descriptors[0]);
        }
    }

    int m_descriptors[2]{-1, -1};
};

// Takes lines until there are count of them or the input ended
[[nodiscard]] auto take(Line_reader& reader, const std::size_t count) -> std::vector<Input_line>
{
    std::vector<Input_line>               lines;
    const std::chrono::steady_clock::time_point limit = std::chrono::steady_clock::now() + time_limit;
    while ((lines.size() < count) && !reader.is_at_end() && (std::chrono::steady_clock::now() < limit)) {
        reader.take_lines(lines, std::chrono::milliseconds{50});
    }
    return lines;
}

// The thread no longer uses the pipe after this
[[nodiscard]] auto reaches_end(Line_reader& reader) -> bool
{
    std::vector<Input_line> lines;
    const std::chrono::steady_clock::time_point limit = std::chrono::steady_clock::now() + time_limit;
    while (!reader.is_at_end() && (std::chrono::steady_clock::now() < limit)) {
        reader.take_lines(lines, std::chrono::milliseconds{50});
    }
    return reader.is_at_end() && lines.empty();
}

}

TEST(Line_reader, lines_come_in_order_and_the_end_is_told)
{
    Pipe        pipe;
    Line_reader reader{pipe.get_read()};
    reader.start();
    pipe.write_text("one\ntw");
    pipe.write_text("o\n\nlast without a line end");
    pipe.close_write();
    const std::vector<Input_line> lines = take(reader, 4);
    ASSERT_TRUE(reaches_end(reader));
    ASSERT_EQ(lines.size(), 4u);
    EXPECT_EQ(lines[0].text, "one");
    EXPECT_EQ(lines[1].text, "two");
    EXPECT_EQ(lines[2].text, "");
    EXPECT_EQ(lines[3].text, "last without a line end");
}

TEST(Line_reader, a_line_over_the_limit_is_dropped_and_the_next_one_is_read)
{
    Pipe        pipe;
    Line_reader reader{pipe.get_read()};
    reader.start();
    pipe.write_text(std::string(max_line_bytes, 'a') + "\n");     // exactly the limit
    pipe.write_text(std::string(max_line_bytes + 1, 'b') + "\n"); // over it
    pipe.write_text(std::string(5 * max_line_bytes, 'c') + "\nafter\n");
    pipe.close_write();
    const std::vector<Input_line> lines = take(reader, 4);
    ASSERT_TRUE(reaches_end(reader));
    ASSERT_EQ(lines.size(), 4u);
    EXPECT_FALSE(lines[0].is_too_long);
    EXPECT_EQ(lines[0].text.size(), max_line_bytes);
    EXPECT_TRUE(lines[1].is_too_long);
    EXPECT_TRUE(lines[1].text.empty());
    EXPECT_TRUE(lines[2].is_too_long);
    EXPECT_EQ(lines[3].text, "after");
}

TEST(Line_reader, more_lines_than_the_queue_holds_all_arrive)
{
    Pipe        pipe;
    Line_reader reader{pipe.get_read()};
    reader.start();
    const std::size_t count = 3 * Line_reader::queue_limit;
    std::string       text;
    for (std::size_t i = 0; i < count; ++i) {
        text += std::to_string(i) + "\n";
    }
    pipe.write_text(text);
    pipe.close_write();
    const std::vector<Input_line> lines = take(reader, count);
    ASSERT_TRUE(reaches_end(reader));
    ASSERT_EQ(lines.size(), count);
    EXPECT_EQ(lines.back().text, std::to_string(count - 1));
}

TEST(Line_reader, a_reader_that_goes_while_the_thread_is_blocked_in_read_is_harmless)
{
    Pipe pipe; // one line is written, and the write end stays open
    const int descriptor = pipe.get_read();
    pipe.leave_read_open();
    {
        Line_reader reader{descriptor};
        reader.start();
        pipe.write_text("first\n");
        EXPECT_EQ(take(reader, 1).size(), 1u); // the thread goes on to read what does not come
        EXPECT_FALSE(reader.is_at_end());
    }
    pipe.write_text("late\n"); // the thread wakes up, finds the state of the gone reader and ends by itself
    pipe.close_write();
}

} // namespace power_deluxe::test

#endif

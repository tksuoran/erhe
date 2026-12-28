// When the pipeline cache is written while the process runs; no Vulkan device involved.

#include "erhe_graphics/vulkan/vulkan_pipeline_cache_writer.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <condition_variable>
#include <memory>
#include <mutex>

namespace {

using erhe::graphics::Pipeline_cache_writer;
using std::chrono::milliseconds;

constexpr std::chrono::minutes c_never{60};
constexpr std::chrono::minutes c_hang_limit{5};

class Write_counter
{
public:
    void add()
    {
        {
            const std::lock_guard<std::mutex> lock{m_mutex};
            ++m_count;
        }
        m_condition.notify_all();
    }
    [[nodiscard]] auto wait_for(const int count) -> bool
    {
        std::unique_lock<std::mutex> lock{m_mutex};
        return m_condition.wait_for(lock, c_hang_limit, [this, count]() -> bool { return m_count >= count; });
    }
    [[nodiscard]] auto get() -> int
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        return m_count;
    }

private:
    std::mutex              m_mutex;
    std::condition_variable m_condition;
    int                     m_count{0};
};

TEST(Pipeline_cache_writer, writes_after_a_quiet_period_without_being_destroyed)
{
    Write_counter counter;
    Pipeline_cache_writer writer{[&counter]() { counter.add(); }, {.quiet = milliseconds{1}, .limit = c_never}};
    writer.on_pipeline_created();
    EXPECT_TRUE(counter.wait_for(1));
    writer.on_pipeline_created();
    EXPECT_TRUE(counter.wait_for(2));
}

TEST(Pipeline_cache_writer, the_limit_ends_a_wait_for_quiet)
{
    Write_counter counter;
    Pipeline_cache_writer writer{[&counter]() { counter.add(); }, {.quiet = c_never, .limit = milliseconds{1}}};
    writer.on_pipeline_created();
    EXPECT_TRUE(counter.wait_for(1));
}

TEST(Pipeline_cache_writer, destruction_writes_what_is_pending)
{
    Write_counter counter;
    std::unique_ptr<Pipeline_cache_writer> writer = std::make_unique<Pipeline_cache_writer>(
        [&counter]() { counter.add(); }, Pipeline_cache_writer::Delays{.quiet = c_never, .limit = c_never}
    );
    writer->on_pipeline_created();
    writer->on_pipeline_created();
    EXPECT_EQ(counter.get(), 0);
    writer.reset();
    EXPECT_EQ(counter.get(), 1);
}

TEST(Pipeline_cache_writer, nothing_created_writes_nothing)
{
    Write_counter counter;
    {
        Pipeline_cache_writer writer{[&counter]() { counter.add(); }, {}};
    }
    EXPECT_EQ(counter.get(), 0);
}

} // anonymous namespace

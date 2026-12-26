#include "erhe_graphics/shader_monitor.hpp"

#include <gtest/gtest.h>

#include <array>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>

namespace erhe::graphics::test {

class Shader_monitor_watch : public ::testing::Test
{
public:
    void SetUp() override
    {
        m_directory = std::filesystem::temp_directory_path() / ("erhe_shader_monitor_watch_" + std::string{::testing::UnitTest::GetInstance()->current_test_info()->name()});
        std::filesystem::create_directories(m_directory);
        m_a = write("a.glsl");
        m_b = write("b.glsl");
        m_c = write("c.glsl");
    }

    void TearDown() override
    {
        std::error_code error_code;
        std::filesystem::remove_all(m_directory, error_code);
    }

    auto write(const char* name) const -> std::filesystem::path
    {
        const std::filesystem::path path = m_directory / name;
        std::ofstream file{path};
        file << "// " << name << "\n";
        return path;
    }

    // A change the monitor sees whatever the file system's time resolution.
    static void touch(const std::filesystem::path& path)
    {
        std::filesystem::last_write_time(path, std::filesystem::last_write_time(path) + std::chrono::seconds{2});
    }

    // Updates until the monitor's poll has delivered count calls.
    static void update_until(Shader_monitor& monitor, const int& calls, const int count)
    {
        const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds{20};
        while ((calls < count) && (std::chrono::steady_clock::now() < deadline)) {
            monitor.update_once_per_frame();
            std::this_thread::yield();
        }
    }

    std::filesystem::path m_directory;
    std::filesystem::path m_a;
    std::filesystem::path m_b;
    std::filesystem::path m_c;
};

TEST_F(Shader_monitor_watch, a_stopped_monitor_registers_nothing)
{
    Shader_monitor monitor;
    const std::array<std::filesystem::path, 1> paths{m_a};
    EXPECT_EQ(monitor.add_watch(paths, []() {}), 0u);
}

TEST_F(Shader_monitor_watch, a_change_calls_each_watch_of_the_file_once)
{
    Shader_monitor monitor;
    monitor.begin();
    int both_calls {0};
    int other_calls{0};
    int c_calls    {0};
    const std::array<std::filesystem::path, 2> both {m_a, m_b};
    const std::array<std::filesystem::path, 1> other{m_a};
    const std::array<std::filesystem::path, 1> only_c{m_c};
    EXPECT_NE(monitor.add_watch(both,   [&]() { ++both_calls;  }), 0u);
    EXPECT_NE(monitor.add_watch(other,  [&]() { ++other_calls; }), 0u);
    EXPECT_NE(monitor.add_watch(only_c, [&]() { ++c_calls;     }), 0u);
    monitor.update_once_per_frame();
    EXPECT_EQ(both_calls, 0);

    touch(m_a);
    update_until(monitor, both_calls, 1);
    EXPECT_EQ(both_calls,  1);
    EXPECT_EQ(other_calls, 1);
    EXPECT_EQ(c_calls,     0);

    // Handled: only the next change calls again.
    touch(m_c);
    update_until(monitor, c_calls, 1);
    EXPECT_EQ(both_calls,  1);
    EXPECT_EQ(other_calls, 1);

    touch(m_b);
    update_until(monitor, both_calls, 2);
    EXPECT_EQ(both_calls,  2);
    EXPECT_EQ(other_calls, 1);
}

TEST_F(Shader_monitor_watch, a_removed_watch_is_not_called_and_a_later_watch_keeps_a_pending_change)
{
    Shader_monitor monitor;
    monitor.begin();
    int removed_calls{0};
    int first_calls  {0};
    int late_calls   {0};
    const std::array<std::filesystem::path, 1> paths{m_a};
    const uint64_t removed = monitor.add_watch(paths, [&]() { ++removed_calls; });
    EXPECT_NE(monitor.add_watch(paths, [&]() { ++first_calls; }), 0u);
    monitor.remove_watch(removed);

    touch(m_a);
    EXPECT_NE(monitor.add_watch(paths, [&]() { ++late_calls; }), 0u);
    update_until(monitor, first_calls, 1);
    EXPECT_EQ(first_calls,   1);
    EXPECT_EQ(removed_calls, 0);
}

} // namespace erhe::graphics::test

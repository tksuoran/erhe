#include "erhe_graphics/shader_monitor.hpp"
#include "erhe_graphics/shader_source_cache.hpp"

#include <gtest/gtest.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <string>
#include <thread>
#include <vector>

#if defined(_WIN32)
#   include <process.h>
#else
#   include <unistd.h>
#endif

namespace erhe::graphics::test {

namespace {

// Suites of two build trees run at the same time.
auto process_id() -> long
{
#if defined(_WIN32)
    return static_cast<long>(_getpid());
#else
    return static_cast<long>(getpid());
#endif
}

} // anonymous namespace

class Shader_monitor_watch : public ::testing::Test
{
public:
    void SetUp() override
    {
        m_directory = std::filesystem::temp_directory_path() / ("erhe_shader_monitor_watch_" + std::string{::testing::UnitTest::GetInstance()->current_test_info()->name()} + "_" + std::to_string(process_id()));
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

    // What a build that reads the files now records.
    static auto read(std::initializer_list<std::filesystem::path> paths) -> std::vector<Shader_dependency>
    {
        Shader_source_cache            cache;
        std::vector<Shader_dependency> dependencies;
        for (const std::filesystem::path& path : paths) {
            const std::optional<Shader_source> source = cache.find_or_read(path);
            EXPECT_TRUE(source.has_value());
            if (source.has_value()) {
                dependencies.push_back(Shader_dependency{.path = path, .write_time = source->write_time});
            }
        }
        return dependencies;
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
    const std::vector<Shader_dependency> paths = read({m_a});
    EXPECT_EQ(monitor.add_watch(paths, []() {}), 0u);
}

TEST_F(Shader_monitor_watch, a_change_calls_each_watch_of_the_file_once)
{
    Shader_monitor monitor;
    monitor.begin();
    int both_calls {0};
    int other_calls{0};
    int c_calls    {0};
    const std::vector<Shader_dependency> both  = read({m_a, m_b});
    const std::vector<Shader_dependency> other = read({m_a});
    const std::vector<Shader_dependency> only_c = read({m_c});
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
    const std::vector<Shader_dependency> paths = read({m_a});
    const uint64_t removed = monitor.add_watch(paths, [&]() { ++removed_calls; });
    EXPECT_NE(monitor.add_watch(paths, [&]() { ++first_calls; }), 0u);
    monitor.remove_watch(removed);

    touch(m_a);
    EXPECT_NE(monitor.add_watch(paths, [&]() { ++late_calls; }), 0u);
    update_until(monitor, first_calls, 1);
    EXPECT_EQ(first_calls,   1);
    EXPECT_EQ(removed_calls, 0);
}

TEST_F(Shader_monitor_watch, a_save_between_the_read_and_the_watch_is_reported)
{
    Shader_monitor monitor;
    monitor.begin();
    int calls{0};
    const std::vector<Shader_dependency> dependencies = read({m_a});
    touch(m_a);
    EXPECT_NE(monitor.add_watch(dependencies, [&]() { ++calls; }), 0u);
    update_until(monitor, calls, 1);
    EXPECT_EQ(calls, 1);
}

TEST_F(Shader_monitor_watch, an_outdated_read_of_a_watched_file_is_reported)
{
    Shader_monitor monitor;
    monitor.begin();
    int calls{0};
    const std::vector<Shader_dependency> old_read = read({m_a});
    touch(m_a);
    const std::vector<Shader_dependency> new_read = read({m_a});
    EXPECT_NE(monitor.add_watch(new_read, [&]() { ++calls; }), 0u);
    monitor.note_reads(old_read);
    update_until(monitor, calls, 1);
    EXPECT_EQ(calls, 1);

    // Handled, and an up to date read reports nothing: the next call is the next save's.
    monitor.note_reads(new_read);
    int other_calls{0};
    const std::vector<Shader_dependency> other = read({m_b});
    EXPECT_NE(monitor.add_watch(other, [&]() { ++other_calls; }), 0u);
    touch(m_b);
    update_until(monitor, other_calls, 1);
    EXPECT_EQ(calls, 1);
}

} // namespace erhe::graphics::test

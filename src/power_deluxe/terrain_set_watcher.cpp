#include "terrain_set_watcher.hpp"

#include <chrono>
#include <string>
#include <system_error>
#include <utility>

namespace power_deluxe {

Terrain_set_watcher::Terrain_set_watcher()
    : m_thread{&Terrain_set_watcher::run, this}
{
}

Terrain_set_watcher::~Terrain_set_watcher() noexcept
{
    {
        const std::lock_guard<std::mutex> lock{m_mutex};
        m_stop = true;
    }
    m_stop_condition.notify_one();
    m_thread.join();
}

void Terrain_set_watcher::watch(const std::filesystem::path& directory)
{
    File_states states = read_file_states(directory);
    const std::lock_guard<std::mutex> lock{m_mutex};
    ++m_watch_count;
    m_directory  = directory;
    m_reported   = std::move(states);
    m_previous   = m_reported;
    m_has_change = false;
}

auto Terrain_set_watcher::take_change() -> bool
{
    const std::lock_guard<std::mutex> lock{m_mutex};
    const bool has_change = m_has_change;
    m_has_change = false;
    return has_change;
}

auto Terrain_set_watcher::read_file_states(const std::filesystem::path& directory) -> File_states
{
    File_states     states;
    std::error_code error;
    for (std::filesystem::directory_iterator i{directory, error}, end; !error && (i != end); i.increment(error)) {
        const std::filesystem::path& path = i->path();
        if ((path.extension() != ".png") || !path.filename().string().starts_with("terrain_")) {
            continue;
        }
        std::error_code                       file_error;
        const std::filesystem::file_time_type write_time = std::filesystem::last_write_time(path, file_error);
        if (file_error) {
            continue; // replaced at this moment
        }
        const std::uintmax_t size = std::filesystem::file_size(path, file_error);
        if (file_error) {
            continue;
        }
        states.emplace(path, File_state{.write_time = write_time, .size = size});
    }
    return states;
}

void Terrain_set_watcher::run()
{
    constexpr std::chrono::milliseconds interval{250};

    std::unique_lock<std::mutex> lock{m_mutex};
    while (!m_stop_condition.wait_for(lock, interval, [this]() -> bool { return m_stop; })) {
        const std::filesystem::path directory   = m_directory;
        const std::uint64_t         watch_count = m_watch_count;
        lock.unlock(); // a slow disk must not hold up a frame
        File_states states = read_file_states(directory);
        lock.lock();
        if (m_watch_count != watch_count) {
            continue; // the look was at the directory before
        }
        // Two equal looks: the program that saves has finished writing
        if ((states == m_previous) && (states != m_reported)) {
            m_reported   = states;
            m_has_change = true;
        }
        m_previous = std::move(states);
    }
}

} // namespace power_deluxe

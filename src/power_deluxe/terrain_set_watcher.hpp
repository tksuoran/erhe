#pragma once

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <map>
#include <mutex>
#include <thread>

namespace power_deluxe {

// Tells when an image of the terrain set in use was saved (doc/power_deluxe.md "Drawing the map")
class Terrain_set_watcher
{
public:
    Terrain_set_watcher();
    ~Terrain_set_watcher() noexcept;

    Terrain_set_watcher(const Terrain_set_watcher&) = delete;
    auto operator=(const Terrain_set_watcher&) -> Terrain_set_watcher& = delete;

    void watch(const std::filesystem::path& directory); // call before the images are read, so that a later save is seen
    [[nodiscard]] auto take_change() -> bool; // true once after each change

private:
    class File_state
    {
    public:
        [[nodiscard]] auto operator==(const File_state&) const -> bool = default;

        std::filesystem::file_time_type write_time;
        std::uintmax_t                  size{0};
    };
    using File_states = std::map<std::filesystem::path, File_state>;

    [[nodiscard]] static auto read_file_states(const std::filesystem::path& directory) -> File_states;
    void run();

    std::mutex              m_mutex;
    std::condition_variable m_stop_condition;
    std::filesystem::path   m_directory;
    File_states             m_reported; // as of watch() or the last change
    File_states             m_previous; // as of the last look
    std::uint64_t           m_watch_count{0}; // calls of watch()
    bool                    m_has_change{false};
    bool                    m_stop      {false};
    std::thread             m_thread;   // last: run() uses the members above
};

} // namespace power_deluxe

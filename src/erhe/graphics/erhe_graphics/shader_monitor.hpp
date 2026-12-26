#pragma once

#include "erhe_graphics/shader_stages.hpp"
#include "erhe_profile/profile.hpp"

#include <condition_variable>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <mutex>
#include <set>
#include <span>
#include <thread>
#include <vector>

namespace erhe::graphics {

class Device_impl;
class Shader_stages;

class Shader_monitor
{
public:
    explicit Shader_monitor(Device& device);
    // Watches only (add_watch()): without a device no stages can be added.
    Shader_monitor();
    ~Shader_monitor() noexcept;

    void begin(bool enabled = true);

    void update_once_per_frame();

    // Public API
    void set_enabled(bool enabled);
    void add(Shader_stages_create_info create_info, Shader_stages* program);
    void add(Reloadable_shader_stages& reloadable_shader_stages);
    // For a caller that already knows the source files the stages were
    // built from (Shader_stages_prototype::get_dependency_paths): watches
    // those, without reading the sources again to find the includes.
    void add(Reloadable_shader_stages& reloadable_shader_stages, const std::vector<std::filesystem::path>& dependency_paths);

    // Drop every reload entry that points at this shader_stages.
    // Use before destroying a Reloadable_shader_stages whose lifetime is
    // shorter than the Shader_monitor (e.g. a variant cache entry being
    // evicted on cache invalidate-all). After this call the monitor will
    // not attempt to reload() the freed object on the next file change.
    void remove(Reloadable_shader_stages& reloadable_shader_stages);
    void remove(Shader_stages* shader_stages);

    // update_once_per_frame() calls callback once when one of the files has
    // changed, and rebuilds nothing for it. Returns the id for remove_watch(),
    // 0 while the monitor is not running (nothing is registered).
    [[nodiscard]] auto add_watch(std::span<const std::filesystem::path> dependency_paths, std::function<void()> callback) -> uint64_t;

    // Call on the thread that calls update_once_per_frame().
    void remove_watch(uint64_t watch_id);

private:
    void set_run(bool value)
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        m_run = value;
        m_run_changed.notify_all();
    }

    // The monitor runs from begin(true) on, and begin() is called while the
    // Device is constructed, before any shader stages exist. While it is not
    // running nothing polls the watched files, so add() registers nothing.
    [[nodiscard]] auto is_running() -> bool
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        return m_run;
    }

    void poll_thread();

    void add(
        const std::filesystem::path&     path,
        const Shader_stages_create_info& create_info,
        Shader_stages*                   program
    );

    class Reload_entry
    {
    public:
        Reload_entry(const Shader_stages_create_info& create_info, Shader_stages* shader_stages)
            : shader_stages{shader_stages}
            , create_info  {create_info}
        {
        }

        Shader_stages*            shader_stages;
        Shader_stages_create_info create_info;
    };

    class Compare_object
    {
    public:
        [[nodiscard]] auto operator()(const Reload_entry& lhs, const Reload_entry& rhs) const -> bool
        {
            return lhs.shader_stages < rhs.shader_stages;
        }
    };

    class File
    {
    public:
        std::filesystem::file_time_type        last_time;
        std::filesystem::path                  path;
        std::set<Reload_entry, Compare_object> reload_entries;
        std::vector<uint64_t>                  watch_ids;
    };

    // The File of path, its change time taken when it is first watched. m_mutex held.
    [[nodiscard]] auto get_file(const std::filesystem::path& path) -> File&;

    Device*                               m_device{nullptr};
    bool                                  m_run{false}; // m_mutex
    std::condition_variable_any           m_run_changed;
    std::map<std::filesystem::path, File> m_files;
    ERHE_PROFILE_MUTEX(std::mutex,        m_mutex);
    std::thread                           m_poll_filesystem_thread;
    std::vector<File*>                    m_reload_list;
    std::map<uint64_t, std::function<void()>> m_watches;     // m_mutex
    uint64_t                              m_next_watch_id{1}; // m_mutex
};

} // namespace erhe::graphics

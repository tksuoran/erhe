#include "erhe_graphics/shader_monitor.hpp"

#if defined(ERHE_GRAPHICS_API_OPENGL)
# include "erhe_graphics/gl/gl_device.hpp"
#endif
#if defined(ERHE_GRAPHICS_API_VULKAN)
# include "erhe_graphics/vulkan/vulkan_device.hpp"
#endif
#if defined(ERHE_GRAPHICS_API_METAL4)
# include "erhe_graphics/metal4/metal4_device.hpp"
#elif defined(ERHE_GRAPHICS_API_METAL)
# include "erhe_graphics/metal/metal_device.hpp"
#endif
#if defined(ERHE_GRAPHICS_API_NONE)
# include "erhe_graphics/null/null_device.hpp"
#endif

#include "erhe_graphics/device.hpp"
#include "erhe_graphics/graphics_log.hpp"
#include "erhe_graphics/glsl_file_loader.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_file/file.hpp"
#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <optional>
#include <sstream>

namespace erhe::graphics {

using std::string;

void Shader_monitor::begin(const bool enabled)
{
#if defined(ERHE_OS_ANDROID)
    // Shader hot-reload watches files on disk; APK assets are not real
    // filesystem entries and any rebuild would require a full APK
    // reinstall anyway. Disable the whole feature on Android.
    (void)enabled;
    m_run = false;
    log_shader_monitor->info("Shader monitor disabled on Android");
    return;
#else
    m_run = enabled;

    if (!m_run) {
        log_shader_monitor->info("Shader monitor disabled due to config setting");
        return;
    }

    m_poll_filesystem_thread = std::thread(&Shader_monitor::poll_thread, this);
#endif
}

Shader_monitor::Shader_monitor(Device& device)
    : m_device{&device}
{
}

Shader_monitor::Shader_monitor() = default;

IShader_reload_observer::~IShader_reload_observer() noexcept = default;

void Shader_monitor::add_reload_observer(IShader_reload_observer& observer)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_reload_observers.push_back(&observer);
}

void Shader_monitor::remove_reload_observer(IShader_reload_observer& observer)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    std::erase(m_reload_observers, &observer);
}

Shader_monitor::~Shader_monitor() noexcept
{
    log_shader_monitor->info("Shader_monitor shutting down");
    set_run(false);
    log_shader_monitor->info("Joining shader monitor poll thread");
    if (m_poll_filesystem_thread.joinable()) {
        m_poll_filesystem_thread.join();
    }
    log_shader_monitor->info("Shader_monitor shut down complete");
    m_files.clear();
    m_reload_list.clear();
}

void Shader_monitor::set_enabled(const bool enabled)
{
    set_run(enabled);
}

void Shader_monitor::add(Shader_stages_create_info create_info, erhe::graphics::Shader_stages* shader_stages, const Shader_reload_errors errors)
{
    ERHE_VERIFY(shader_stages != nullptr);
    ERHE_VERIFY(m_device != nullptr);
#if defined(ERHE_OS_ANDROID)
    // Disabled on Android - see Shader_monitor::begin().
    (void)create_info;
    (void)errors;
    return;
#else
    if (!is_running()) {
        return;
    }
    for (const Shader_dependency& dependency : shader_stages->get_dependencies()) {
        add(dependency, create_info, shader_stages, errors);
    }
    if (shader_stages->is_valid()) {
        return;
    }
    // A failed build stops before it has read every stage: the other stage files are watched too.
    for (const auto& shader : create_info.shaders) {
        for (const std::filesystem::path& path : shader.paths) {
            if (erhe::file::check_is_existing_non_empty_regular_file("Shader_monitor::add", path)) {
                Glsl_file_loader loader{*m_device};
                static_cast<void>(loader.read_shader_source_file(path, create_info.extra_include_paths));
                for (const Shader_dependency& dependency : loader.get_dependencies()) {
                    add(dependency, create_info, shader_stages, errors);
                }
            }
        }
    }
#endif
}

void Shader_monitor::add(Reloadable_shader_stages& reloadable_shader_stages, const Shader_reload_errors errors)
{
    add(reloadable_shader_stages.create_info, &reloadable_shader_stages.shader_stages, errors);
}

void Shader_monitor::remove(Reloadable_shader_stages& reloadable_shader_stages)
{
    remove(&reloadable_shader_stages.shader_stages);
}

void Shader_monitor::remove(Shader_stages* shader_stages)
{
    if (shader_stages == nullptr) {
        return;
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};

    // Walk every watched file and drop reload entries whose shader_stages
    // pointer matches. The set is keyed on the same pointer so equal-key
    // entries are unique per (file, shader_stages); a single linear pass
    // per file finds at most one match. Empty File entries are left in
    // m_files -- update_once_per_frame iterates each file's reload_entries
    // and an empty set does no work. Pruning the File map would also
    // require pruning m_reload_list which can hold a now-stale File*.
    for (auto& [path, file] : m_files) {
        auto& entries = file.reload_entries;
        for (auto it = entries.begin(); it != entries.end();) {
            if (it->shader_stages == shader_stages) {
                it = entries.erase(it);
            } else {
                ++it;
            }
        }
    }
}

void Shader_monitor::add(
    const Shader_dependency&         dependency,
    const Shader_stages_create_info& create_info,
    Shader_stages*                   shader_stages,
    const Shader_reload_errors       errors
)
{
    ERHE_VERIFY(shader_stages != nullptr);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};

    get_file(dependency).reload_entries.emplace(create_info, shader_stages, errors);
}

auto Shader_monitor::get_file(const Shader_dependency& dependency) -> File&
{
    File& f = m_files[dependency.path];
    if (f.path.empty()) {
        f.path      = dependency.path;
        f.last_time = dependency.write_time;
    } else if (dependency.write_time != get_shader_file_write_time(dependency.path)) {
        f.last_time = dependency.write_time; // this read is out of date: differs from disk, so the poll reports it
    }
    // A read that is up to date keeps the baseline: a change not yet handled stays detected.
    return f;
}

auto Shader_monitor::add_watch(const std::span<const Shader_dependency> dependencies, std::function<void()> callback) -> uint64_t
{
#if defined(ERHE_OS_ANDROID)
    // Disabled on Android - see Shader_monitor::begin().
    static_cast<void>(dependencies);
    static_cast<void>(callback);
    return 0;
#else
    if (!is_running()) {
        return 0;
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    const uint64_t watch_id = m_next_watch_id++;
    m_watches.emplace(watch_id, std::move(callback));
    for (const Shader_dependency& dependency : dependencies) {
        get_file(dependency).watch_ids.push_back(watch_id);
    }
    return watch_id;
#endif
}

void Shader_monitor::note_reads(const std::span<const Shader_dependency> dependencies)
{
    if (!is_running()) {
        return;
    }
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const Shader_dependency& dependency : dependencies) {
        static_cast<void>(get_file(dependency));
    }
}

void Shader_monitor::remove_watch(const uint64_t watch_id)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_watches.erase(watch_id);
    for (auto& [path, file] : m_files) {
        std::erase(file.watch_ids, watch_id);
    }
}

void Shader_monitor::poll_thread()
{
    std::unique_lock<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    while (!m_run_changed.wait_for(lock, std::chrono::milliseconds{500}, [this]() { return !m_run; })) {
        ERHE_PROFILE_SCOPE("Shader_monitor::poll_thread");

        for (auto& i : m_files) {
            auto& f = i.second;

            const bool ok = erhe::file::check_is_existing_non_empty_regular_file("Shader_monitor::poll_thread", f.path);
            if (ok) {
                std::error_code error_code{};
                const auto time = std::filesystem::last_write_time(f.path, error_code);
                if (error_code) {
                    log_shader_monitor->warn(
                        "{}: std::filesystem::last_write_time('{}') returned error code {}: {}",
                        __func__,
                        erhe::file::to_string(f.path),
                        error_code.value(),
                        error_code.message()
                    );
                    continue;
                }

                if ((f.last_time != time) && (std::find(m_reload_list.begin(), m_reload_list.end(), &f) == m_reload_list.end())) {
                    m_reload_list.emplace_back(&f);
                }
            }
        }
    }
    log_shader_monitor->info("Exiting shader monitor poll thread");
}

void Shader_monitor::update_once_per_frame()
{
    ERHE_PROFILE_FUNCTION();

    std::vector<uint64_t> changed_watch_ids; // allocates only when a watched file changed
    std::unique_lock<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};

    bool any_reloaded = false;
    for (auto* f : m_reload_list) {
        // Taken before the rebuilds read the file: a save during them is detected.
        std::error_code error_code;
        const std::filesystem::file_time_type last_time = std::filesystem::last_write_time(f->path, error_code);
        for (auto& entry : f->reload_entries) {
            std::optional<Shader_error_capture> error_capture;
            if (entry.errors == Shader_reload_errors::log) {
                error_capture.emplace(*m_device);
            }
            Shader_stages_prototype prototype = build_shader_stages(*m_device, entry.create_info);
            for (IShader_reload_observer* const observer : m_reload_observers) {
                observer->begin_reload(*entry.shader_stages);
            }
            if (prototype.is_valid()) {
                entry.shader_stages->reload(std::move(prototype));
                any_reloaded = true;
            } else {
                entry.shader_stages->invalidate();
            }
            for (IShader_reload_observer* const observer : m_reload_observers) {
                observer->end_reload(*entry.shader_stages);
            }
            if (entry.shader_stages->is_valid()) {
                log_shader_monitor->info("Shader program reload OK {}", entry.create_info.get_description());
            } else if (error_capture.has_value()) {
                log_shader_monitor->warn("Shader reload FAIL {}\n{}", entry.create_info.get_description(), error_capture->get_errors());
            } else {
                log_shader_monitor->warn("Shader reload FAIL {}", entry.create_info.get_description());
            }
        }
        changed_watch_ids.insert(changed_watch_ids.end(), f->watch_ids.begin(), f->watch_ids.end());
        if (!error_code) {
            f->last_time = last_time;
        }
    }
    m_reload_list.clear();

    // Reloading a Shader_stages re-creates its underlying
    // VkShaderModule but leaves the Base_render_pipeline format-hashed
    // VkPipeline cache holding pipelines that still reference the old
    // module. Flush the pipeline cache so next-frame renders pick up
    // the new shader modules. (The variant cache invalidates its own
    // pipeline cache on clear(); this mirrors that for monitor-driven
    // hot-reloads.)
    if (any_reloaded) {
        m_device->clear_render_pipeline_cache();
    }

    // A watch of several changed files is called once. Callbacks run without
    // m_mutex, so they may add and remove watches.
    std::sort(changed_watch_ids.begin(), changed_watch_ids.end());
    changed_watch_ids.erase(std::unique(changed_watch_ids.begin(), changed_watch_ids.end()), changed_watch_ids.end());
    for (const uint64_t watch_id : changed_watch_ids) {
        const std::map<uint64_t, std::function<void()>>::const_iterator i = m_watches.find(watch_id);
        if (i == m_watches.end()) {
            continue;
        }
        const std::function<void()> callback = i->second;
        lock.unlock();
        callback();
        lock.lock();
    }
}

} // namespace erhe::graphics

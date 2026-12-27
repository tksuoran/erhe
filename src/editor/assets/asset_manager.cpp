#include "assets/asset_manager.hpp"

#include "animation/scene_animation.hpp"
#include "app_context.hpp"
#include "assets/load_memory_budget.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "assets/asset_load_task.hpp"
#include "assets/asset_load_tick_context.hpp"
#include "assets/gltf_load_task.hpp"
#include "assets/asset_paths.hpp"
#include "assets/asset_workflow.hpp"
#include "content_library/content_library.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "editor_log.hpp"
#include "operations/operation_stack.hpp"
#include "parsers/gltf.hpp"
#include "parsers/gltf_extensions_import.hpp"
#include "prefabs/prefab_library.hpp"
#include "scene/scene_root.hpp"

#include "erhe_file/file.hpp"
#include "erhe_gltf/gltf_animation.hpp"
#include "erhe_gltf/image_transfer.hpp"
#include "erhe_scene_renderer/mesh_memory.hpp"
#include "erhe_graphics/texture.hpp"
#include "erhe_item/item.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/animation_sequence.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <chrono>
#include <thread>
#include <utility>

namespace editor {

auto Asset_container_record::get_type_entries(const Asset_type type) -> Type_entries*
{
    switch (type) {
        case Asset_type::material:  return &materials;
        case Asset_type::animation: return &animations;
        default:                    return nullptr;
    }
}

auto Asset_container_record::get_type_entries(const Asset_type type) const -> const Type_entries*
{
    switch (type) {
        case Asset_type::material:  return &materials;
        case Asset_type::animation: return &animations;
        default:                    return nullptr;
    }
}

auto Asset_container_record::get_scene_entries(const Asset_type type) -> Scene_entries*
{
    switch (type) {
        case Asset_type::brush:     return &scene_brushes;
        case Asset_type::material:  return &scene_materials;
        case Asset_type::animation: return &scene_animations;
        default:                    return nullptr;
    }
}

auto Asset_container_record::get_scene_entries(const Asset_type type) const -> const Scene_entries*
{
    switch (type) {
        case Asset_type::brush:     return &scene_brushes;
        case Asset_type::material:  return &scene_materials;
        case Asset_type::animation: return &scene_animations;
        default:                    return nullptr;
    }
}

namespace {

// Builds the per-type resolution maps for one managed asset type of a
// freshly parsed container, validating identifiability per plan decision
// 11: an asset must carry a uid or a non-empty name that is unique within
// (container, type); anything else is recorded as an error and cannot be
// acquired - no tie-breaking, no guessing. Note on "conforming": the glTF
// 2.1 identifier charset is a pre-ratification open question (recommended
// alphanumeric); uniqueness is enforced here, the charset rule is
// re-checked against the normative text at ratification.
template <typename T>
void build_type_entries(Asset_container_record& record, const Asset_type type, const std::vector<std::shared_ptr<T>>& items)
{
    Asset_container_record::Type_entries* entries = record.get_type_entries(type);
    ERHE_VERIFY(entries != nullptr);
    const char* type_name = c_str(type);

    for (const std::shared_ptr<T>& item : items) {
        if (!item) {
            continue;
        }
        const std::string& name = item->get_name();
        if (!name.empty()) {
            ++entries->name_counts[name];
        }
    }

    for (const std::shared_ptr<T>& item : items) {
        if (!item) {
            continue;
        }
        const std::string& uid  = item->get_gltf_uid();
        const std::string& name = item->get_name();
        const bool name_unique  = !name.empty() && (entries->name_counts[name] == 1);
        if (!uid.empty()) {
            const auto [existing, inserted] = entries->by_uid.try_emplace(uid, item);
            if (!inserted) {
                record.errors.push_back(
                    fmt::format("{} uid '{}' is declared more than once - only the first occurrence is addressable", type_name, uid)
                );
                continue;
            }
        } else if (!name_unique) {
            record.errors.push_back(
                name.empty()
                    ? fmt::format("a {} has no uid and no name and cannot be addressed (decision 11: stamp uids into the file or name it in the DCC tool)", type_name)
                    : fmt::format(
                        "{} name '{}' matches {} {}s and none of them can be addressed by name without a uid (decision 11: stamp uids into the file or rename in the DCC tool)",
                        type_name, name, entries->name_counts[name], type_name
                    )
            );
            continue;
        }
        if (name_unique) {
            entries->by_unique_name.emplace(name, item);
        }
        entries->items.push_back(item);
    }
}

[[nodiscard]] auto describe_scene_record(const Asset_container_record& record) -> std::string
{
    return record.display_path.empty()
        ? fmt::format("scene '{}' (session)", record.scene_name)
        : fmt::format("scene '{}' ('{}')", record.scene_name, record.display_path);
}

// Resolution within a scene record - the scene's own library objects, held
// strongly by the record since the R5.6 flip. Same precedence as the parsed
// container path (uid wins, unique name is the fallback, ambiguity is an
// error), but names are read LIVE from the items: scene content is mutable,
// so there are no prebuilt name maps and uniqueness is evaluated against
// current names.
auto resolve_in_scene_record(const Asset_container_record& record, const Asset_key& key, std::string& out_error) -> std::shared_ptr<erhe::Item_base>
{
    const Asset_container_record::Scene_entries* entries = record.get_scene_entries(key.type);
    if (entries == nullptr) {
        out_error = fmt::format(
            "acquisition of type '{}' from a scene is not supported (scene records serve brushes, materials and animations)",
            c_str(key.type)
        );
        return {};
    }
    if (!key.uid.empty()) {
        for (const std::shared_ptr<erhe::Item_base>& item : entries->items) {
            if (item->get_gltf_uid() == key.uid) {
                return item;
            }
        }
        // Fall through to the name fallback, matching resolve_in_container:
        // the uid may predate a re-authored scene.
    }
    if (!key.name.empty()) {
        std::shared_ptr<erhe::Item_base> match;
        std::size_t                      match_count = 0;
        for (const std::shared_ptr<erhe::Item_base>& item : entries->items) {
            if (item->get_name() == key.name) {
                ++match_count;
                if (!match) {
                    match = item;
                }
            }
        }
        if (match_count == 1) {
            if (!key.uid.empty()) {
                log_asset->warn(
                    "{}: uid '{}' not found; {} resolved by name '{}' instead",
                    describe_scene_record(record), key.uid, c_str(key.type), key.name
                );
            }
            return match;
        }
        if (match_count > 1) {
            out_error = fmt::format(
                "{} name '{}' is ambiguous in {} ({} matches); addressing requires a uid (decision 11)",
                c_str(key.type), key.name, describe_scene_record(record), match_count
            );
            return {};
        }
    }
    out_error = fmt::format(
        "no {} with{}{} in {}",
        c_str(key.type),
        key.uid.empty()  ? "" : fmt::format(" uid '{}'", key.uid),
        key.name.empty() ? (key.uid.empty() ? " an empty key" : "") : fmt::format(" name '{}'", key.name),
        describe_scene_record(record)
    );
    return {};
}

// Unique-current-name lookup over a scene record's entries, the scene-record
// counterpart of Type_entries::by_unique_name used by resolve_scene_local.
// Null when absent or ambiguous.
auto find_scene_entry_by_unique_name(const Asset_container_record& record, const Asset_type type, const std::string& name) -> std::shared_ptr<erhe::Item_base>
{
    const Asset_container_record::Scene_entries* entries = record.get_scene_entries(type);
    if (entries == nullptr) {
        return {};
    }
    std::shared_ptr<erhe::Item_base> match;
    std::size_t                      match_count = 0;
    for (const std::shared_ptr<erhe::Item_base>& item : entries->items) {
        if (item->get_name() == name) {
            ++match_count;
            if (!match) {
                match = item;
            }
        }
    }
    return (match_count == 1) ? match : std::shared_ptr<erhe::Item_base>{};
}

// Applies fn(type_info, item) to every managed asset the record keeps
// alive: the parsed container entries and (for scene records) the strong
// scene entries.
template <typename Fn>
void visit_record_assets(const Asset_container_record& record, Fn&& fn)
{
    for (const Asset_type_info& info : get_asset_type_infos()) {
        const Asset_container_record::Type_entries* type_entries = record.get_type_entries(info.type);
        if (type_entries != nullptr) {
            for (const std::shared_ptr<erhe::Item_base>& item : type_entries->items) {
                fn(info, item);
            }
        }
        const Asset_container_record::Scene_entries* scene_entries = record.get_scene_entries(info.type);
        if (scene_entries != nullptr) {
            for (const std::shared_ptr<erhe::Item_base>& item : scene_entries->items) {
                fn(info, item);
            }
        }
    }
}

}

Asset_manager::Asset_manager(App_context& context, App_message_bus& app_message_bus, App_scenes& app_scenes)
    : m_context           {context}
    , m_app_message_bus   {app_message_bus}
    , m_app_scenes        {app_scenes}
    , m_load_memory_budget{std::make_shared<erhe::utility::Memory_budget>(get_max_in_flight_bytes(0))}
{
    m_close_scene_subscription = m_app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            on_close_scene(message.scene_root.get());
        }
    );
}

void Asset_manager::cancel_and_reap_load_tasks()
{
    if (m_load_tasks.empty()) {
        return;
    }
    // Plan 2.11 second reap point: application exit. A task's worker
    // lambdas hold Build_infos whose Buffer_info carries REFERENCES to
    // Mesh_memory's buffer sinks, so returning from here while a worker is
    // still running would leave it writing through references into objects
    // that are about to be destroyed. Cancellation is cooperative and cannot
    // interrupt a running parse or build, so this genuinely has to wait -
    // and unlike the scene-close reap (which must not block), blocking at
    // exit is the correct trade.
    log_asset->info("cancelling {} in-flight asset load task(s) at teardown", m_load_tasks.size());
    for (const std::unique_ptr<Asset_load_task>& task : m_load_tasks) {
        task->get_handle()->request_cancel();
    }
    const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds{30};
    while (
        std::any_of(
            m_load_tasks.begin(),
            m_load_tasks.end(),
            [](const std::unique_ptr<Asset_load_task>& task) { return !task->is_worker_idle(); }
        )
    ) {
        if (std::chrono::steady_clock::now() > deadline) {
            // Never observed; if it happens, leaking the tasks is strictly
            // safer than destroying them under a live worker.
            log_asset->error("asset load workers did not finish within 30 s at teardown - leaking the tasks");
            for (std::unique_ptr<Asset_load_task>& task : m_load_tasks) {
                static_cast<void>(task.release());
            }
            break;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds{1});
    }
    m_load_tasks.clear();
    m_load_task_count.store(0, std::memory_order_relaxed);
}

Asset_manager::~Asset_manager() noexcept
{
    // Before anything else: no worker may still be running when the objects
    // its Build_info references start being torn down.
    cancel_and_reap_load_tasks();

    // Unhook the content libraries' bookkeeping pointers: libraries (and
    // their scenes) can outlive this manager during editor teardown, and
    // their claim/release walks must not call into a destroyed manager.
    for (const auto& [container_id, record] : m_containers) {
        const std::shared_ptr<Scene_root> scene_root = record->scene_root.lock();
        if (scene_root) {
            const std::shared_ptr<Content_library> library = scene_root->get_content_library();
            if (library) {
                library->set_asset_manager(nullptr);
            }
        }
    }
    // Debug holds unregister into m_users on destruction; drop them while
    // every registry map is still fully alive.
    m_debug_holds.clear();
    // Detach every still-registered Asset_reference: teardown order lets
    // scene-owned holders (library entry userships, graph nodes) outlive
    // this manager, and their destructors must not unregister into a
    // destroyed registry.
    for (auto& [item, references] : m_users) {
        for (Asset_reference* reference : references) {
            reference->on_manager_teardown();
        }
    }
    m_users.clear();
}

void Asset_manager::verify_main_thread() const
{
    ERHE_VERIFY(std::this_thread::get_id() == m_context.main_thread_id);
}

auto Asset_manager::queue_load(
    const std::filesystem::path&                  path,
    std::function<void(const Asset_load_result&)> on_done
) -> std::shared_ptr<Asset_load_handle>
{
    return queue_load(Asset_load_request{.path = path}, std::move(on_done));
}

auto Asset_manager::queue_load(
    Asset_load_request                            request,
    std::function<void(const Asset_load_result&)> on_done
) -> std::shared_ptr<Asset_load_handle>
{
    verify_main_thread();
    if ((m_context.editor_settings == nullptr) || !m_context.editor_settings->load.async_gltf_load) {
        return {};
    }
    request.path = find_asset_file(request.path);
    const std::filesystem::path path = request.path;
    const bool                  is_import = !request.import_target.expired();
    auto handle = std::make_shared<Asset_load_handle>(path);
    m_load_tasks.push_back(
        std::make_unique<Gltf_load_task>(m_context, std::move(request), handle, std::move(on_done))
    );
    m_load_task_count.store(m_load_tasks.size(), std::memory_order_relaxed);
    set_upload_phase(Upload_phase::loading);
    log_asset->info(
        "queued async {} '{}' ({} in flight)",
        is_import ? "import" : "load",
        erhe::file::to_string(path),
        m_load_tasks.size()
    );
    return handle;
}

auto Asset_manager::get_load_handles() const -> std::vector<std::shared_ptr<Asset_load_handle>>
{
    std::vector<std::shared_ptr<Asset_load_handle>> handles;
    handles.reserve(m_load_tasks.size());
    for (const std::unique_ptr<Asset_load_task>& task : m_load_tasks) {
        handles.push_back(task->get_handle());
    }
    return handles;
}

auto Asset_manager::get_failed_loads() const -> const std::vector<Asset_load_failure>&
{
    return m_failed_loads;
}

void Asset_manager::clear_failed_loads()
{
    verify_main_thread();
    m_failed_loads.clear();
}

void Asset_manager::report_failed_load(const std::filesystem::path& path, const std::string_view error)
{
    verify_main_thread();
    if (m_failed_loads.size() >= c_max_failed_loads) {
        m_failed_loads.erase(m_failed_loads.begin());
    }
    m_failed_loads.push_back(Asset_load_failure{.path = path, .error = error.empty() ? std::string{"failed"} : std::string{error}});
    // A copy: a subscriber may start another load.
    const Asset_load_failure failure = m_failed_loads.back();
    m_app_message_bus.asset_load_failed.send_message(
        Asset_load_failed_message{.path = failure.path, .error = failure.error}
    );
}

void Asset_manager::cancel_loads_for_scene(const Scene_root* const scene_root)
{
    verify_main_thread();
    if ((scene_root == nullptr) || m_load_tasks.empty()) {
        return;
    }
    std::size_t cancelled = 0;
    for (const std::unique_ptr<Asset_load_task>& task : m_load_tasks) {
        const std::shared_ptr<Scene_root> target = task->get_import_target().lock();
        if (target.get() == scene_root) {
            task->get_handle()->request_cancel();
            ++cancelled;
        }
    }
    if (cancelled > 0) {
        log_asset->info("scene close cancelled {} in-flight asset import(s)", cancelled);
    }
}

void Asset_manager::tick(Asset_load_tick_context& tick_context)
{
    verify_main_thread();

    // Budgeted drain of the LOADER transfer queue, and the only call site of
    // flush_budgeted (plan 2.6). The interactive queue keeps its full drain
    // in Mesh_memory::flush, later in the tick. This runs BEFORE the tasks
    // below so a task whose build bytes finish draining this frame can
    // publish in the same tick rather than waiting for the next one; it is
    // what advances the loader watermark that the publish gate and the
    // pool-free gate read.
    // The load memory budget follows load.max_in_flight_bytes (read with the
    // other load settings each tick); leases already held stay.
    m_load_memory_budget->set_capacity(get_max_in_flight_bytes(tick_context.max_in_flight_bytes));
    tick_context.load_memory_budget = m_load_memory_budget;

    erhe::scene_renderer::Mesh_memory* const mesh_memory = m_context.mesh_memory;
    if (mesh_memory != nullptr) {
        const std::size_t granted = tick_context.budget.take_gpu_upload_bytes(
            tick_context.budget.get_remaining_gpu_upload_bytes()
        );
        if (granted > 0) {
            const std::size_t recorded = mesh_memory->flush_budgeted(tick_context.command_buffer, granted, tick_context.max_upload_staging_bytes);
            // Hand back what the drain did not use, so texture residency in
            // the same tick can spend it.
            tick_context.budget.give_back_gpu_upload_bytes(granted - recorded);
        }
    }

    // Advance every live task, sharing one Frame_load_budget round-robin, so
    // N concurrent loads degrade gracefully instead of multiplying per-frame
    // cost (plan 2.1). A task whose phase is main-thread-bound spends budget;
    // one waiting on a worker returns immediately and costs nothing.
    for (const std::unique_ptr<Asset_load_task>& task : m_load_tasks) {
        if (task->get_state() == Asset_load_state::queued || !editor::is_settled(task->get_state())) {
            task->tick(tick_context);
        }
    }

    // Reap: settled AND no worker still writing into the task's result
    // (plan 2.3 invariant 4). A failed load's outcome is recorded here, as
    // its handle leaves get_load_handles() with the task.
    const std::size_t before = m_load_tasks.size();
    std::vector<std::shared_ptr<Asset_load_handle>> failed_handles;
    std::erase_if(
        m_load_tasks,
        [&failed_handles](const std::unique_ptr<Asset_load_task>& task) {
            if (!editor::is_settled(task->get_state()) || !task->is_worker_idle()) {
                return false;
            }
            if (task->get_state() == Asset_load_state::failed) {
                failed_handles.push_back(task->get_handle());
            }
            return true;
        }
    );
    // Sent after the reap: a subscriber may queue another load.
    for (const std::shared_ptr<Asset_load_handle>& handle : failed_handles) {
        report_failed_load(handle->get_path(), handle->get_error());
    }
    if (m_load_tasks.size() != before) {
        m_load_task_count.store(m_load_tasks.size(), std::memory_order_relaxed);
        if (m_load_tasks.empty()) {
            set_upload_phase(Upload_phase::idle);
        }
    }
}

namespace {

// load.gpu_upload_bytes_per_frame_while_loading = 0 resolves to half of the
// platform's upload staging cap (config/editor: 64 MiB desktop, 32 MiB
// OpenXR), so two frames of uploads fit the staging ring. A device config
// written before the setting existed reads 0 and gets this default.
constexpr std::size_t c_desktop_upload_bytes_while_loading = 32u * 1024u * 1024u;
constexpr std::size_t c_openxr_upload_bytes_while_loading  = 16u * 1024u * 1024u;

} // anonymous namespace

auto Asset_manager::get_gpu_upload_bytes_per_frame() const -> std::size_t
{
    if (m_context.editor_settings == nullptr) {
        return 0;
    }
    const Load_config& load = m_context.editor_settings->load;
    if (m_upload_phase == Upload_phase::idle) {
        return static_cast<std::size_t>(std::max(0, load.gpu_upload_bytes_per_frame));
    }
    if (load.gpu_upload_bytes_per_frame_while_loading > 0) {
        return static_cast<std::size_t>(load.gpu_upload_bytes_per_frame_while_loading);
    }
    return m_context.OpenXR ? c_openxr_upload_bytes_while_loading : c_desktop_upload_bytes_while_loading;
}

constexpr std::size_t c_desktop_max_in_flight_bytes = 128u * 1024u * 1024u;
constexpr std::size_t c_openxr_max_in_flight_bytes  =  64u * 1024u * 1024u;

auto Asset_manager::get_max_in_flight_bytes(const std::size_t configured_byte_count) const -> std::size_t
{
    if (configured_byte_count > 0) {
        return configured_byte_count;
    }
    return m_context.OpenXR ? c_openxr_max_in_flight_bytes : c_desktop_max_in_flight_bytes;
}

void Asset_manager::set_upload_phase(const Upload_phase phase)
{
    if (m_upload_phase == phase) {
        return;
    }
    m_upload_phase = phase;
    if (phase == Upload_phase::loading) {
        // The high-water marks the load's "resident" log line reports.
        m_load_memory_budget->reset_statistics();
    }
    log_asset->info(
        "GPU upload budget: {} bytes per frame ({})",
        get_gpu_upload_bytes_per_frame(),
        (phase == Upload_phase::loading) ? "load in progress" : "no load in progress"
    );
}

auto c_str(const Asset_acquire_state state) -> const char*
{
    switch (state) {
        case Asset_acquire_state::resolved: return "resolved";
        case Asset_acquire_state::pending:  return "pending";
        case Asset_acquire_state::failed:
        default:                            return "failed";
    }
}

auto Asset_manager::get_load_task_count() const -> std::size_t
{
    return m_load_task_count.load(std::memory_order_relaxed);
}

auto Asset_manager::acquire_or_pending(const Asset_key& key, const Scene_root* const own_scene) -> Asset_acquire_result
{
    verify_main_thread();
    Asset_acquire_result result{};
    result.item = acquire(key, result.error, own_scene);
    if (result.item) {
        result.state = Asset_acquire_state::resolved;
        return result;
    }
    // No load spans frames yet: get_or_load_container still parses inline
    // (Gltf_load_task is step 6 of doc/editor/async_asset_loading_design.md 3), so a
    // null item here is always a real failure. Once container loads become
    // tasks this is where `pending` starts coming back, and the callers below
    // already treat it as "retry" rather than "give up".
    result.state = Asset_acquire_state::failed;
    return result;
}

auto Asset_manager::acquire(const Asset_key& key) -> std::shared_ptr<erhe::Item_base>
{
    std::string error;
    std::shared_ptr<erhe::Item_base> item = acquire(key, error);
    if (!item) {
        log_asset->warn("Asset_manager::acquire failed for {}: {}", key.describe(), error);
    }
    return item;
}

auto Asset_manager::acquire(const Asset_key& key, std::string& out_error, const Scene_root* const own_scene) -> std::shared_ptr<erhe::Item_base>
{
    verify_main_thread();
    switch (key.scope) {
        case Asset_scope::builtin: {
            return resolve_builtin(key, out_error);
        }
        case Asset_scope::file: {
            if (key.path.empty()) {
                out_error = "file-scope key has no path";
                return {};
            }
            const std::shared_ptr<Asset_container_record> record = get_or_load_container(std::filesystem::path{key.path}, out_error);
            if (!record) {
                return {};
            }
            return resolve_in_container(*record, key, out_error);
        }
        case Asset_scope::scene_local: {
            return resolve_scene_local(key, out_error, own_scene);
        }
        case Asset_scope::none:
        default: {
            out_error = "key has no scope";
            return {};
        }
    }
}

auto Asset_manager::resolve_builtin(const Asset_key& key, std::string& out_error) const -> std::shared_ptr<erhe::Item_base>
{
    const auto type_it = m_builtins.find(key.type);
    if (type_it != m_builtins.end()) {
        const auto item_it = type_it->second.find(key.name);
        if (item_it != type_it->second.end()) {
            return item_it->second;
        }
    }
    out_error = fmt::format("no builtin {} named '{}' is registered", c_str(key.type), key.name);
    return {};
}

auto Asset_manager::resolve_in_container(const Asset_container_record& record, const Asset_key& key, std::string& out_error) const -> std::shared_ptr<erhe::Item_base>
{
    if (record.is_scene_record()) {
        // A scene record serves THE scene's objects through its strong
        // entries - one object regardless of which direction reached it
        // first, and also after the scene closed with a refused courtesy
        // unload (the record then survives as a plain loaded container).
        return resolve_in_scene_record(record, key, out_error);
    }
    const Asset_container_record::Type_entries* entries = record.get_type_entries(key.type);
    if (entries == nullptr) {
        out_error = fmt::format(
            "file-scope acquisition of type '{}' is not supported yet (containers serve materials and animations until the R5 single-loader flip)",
            c_str(key.type)
        );
        return {};
    }
    if (!key.uid.empty()) {
        const auto uid_it = entries->by_uid.find(key.uid);
        if (uid_it != entries->by_uid.end()) {
            return uid_it->second;
        }
        // Fall through to the name fallback: the uid may predate a re-authored
        // container. A name hit is logged so the drift is visible.
    }
    if (!key.name.empty()) {
        const auto name_it = entries->by_unique_name.find(key.name);
        if (name_it != entries->by_unique_name.end()) {
            if (!key.uid.empty()) {
                log_asset->warn(
                    "Asset container '{}': uid '{}' not found; {} resolved by name '{}' instead",
                    record.display_path, key.uid, c_str(key.type), key.name
                );
            }
            return name_it->second;
        }
        const auto count_it = entries->name_counts.find(key.name);
        if ((count_it != entries->name_counts.end()) && (count_it->second > 1)) {
            out_error = fmt::format(
                "{} name '{}' is ambiguous in container '{}' ({} matches); addressing requires a uid (decision 11)",
                c_str(key.type), key.name, record.display_path, count_it->second
            );
            return {};
        }
    }
    out_error = fmt::format(
        "no {} with{}{} in container '{}'",
        c_str(key.type),
        key.uid.empty()  ? "" : fmt::format(" uid '{}'", key.uid),
        key.name.empty() ? (key.uid.empty() ? " an empty key" : "") : fmt::format(" name '{}'", key.name),
        record.display_path
    );
    return {};
}

auto Asset_manager::resolve_scene_local(const Asset_key& key, std::string& out_error, const Scene_root* const own_scene) const -> std::shared_ptr<erhe::Item_base>
{
    const Asset_type_info* info = get_asset_type_info(key.type);
    if (info == nullptr) {
        out_error = fmt::format("'{}' is not a managed asset type", c_str(key.type));
        return {};
    }
    if (key.name.empty()) {
        out_error = "scene_local key has no name";
        return {};
    }

    // Deterministic resolution order (plan risk 6): the reference's own
    // scene first, then the manager registry (builtins, then containers in
    // path order), then the open scenes in registration order; the first match wins and
    // multi-matches are debug-logged. Match counting dedupes by object
    // identity (R5.5): a path-bound open scene's record entries and the
    // scene library walk below find the SAME object - one object is one
    // candidate.
    std::shared_ptr<erhe::Item_base> match;
    std::size_t                      match_count = 0;
    static thread_local std::vector<const erhe::Item_base*> s_seen;
    s_seen.clear();
    const auto consider = [&match, &match_count](const std::shared_ptr<erhe::Item_base>& candidate) {
        if (!candidate) {
            return;
        }
        if (std::find(s_seen.begin(), s_seen.end(), candidate.get()) != s_seen.end()) {
            return;
        }
        s_seen.push_back(candidate.get());
        ++match_count;
        if (!match) {
            match = candidate;
        }
    };

    const auto consider_scene = [&key, &consider, info](const Scene_root& scene_root) {
        if (key.type == Asset_type::mesh) {
            // Meshes are scene content, not library entries: match by the
            // mesh prim's name over the scene's nodes.
            scene_root.get_scene().for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
                const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
                if (mesh && (mesh->get_name() == key.name)) {
                    consider(mesh);
                }
                return true;
            });
            return;
        }
        if (key.type == Asset_type::node) {
            // Scene nodes are scene content, not library entries: match by
            // node name over the scene's nodes.
            scene_root.get_scene().for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
                if (node && (node->get_name() == key.name)) {
                    consider(node);
                }
                return true;
            });
            return;
        }
        const std::shared_ptr<Content_library> library = scene_root.get_content_library();
        const uint64_t kind_type_bit = Content_library::get_kind_type_bit_of_type(info->item_type_bit);
        if (!library || (kind_type_bit == 0)) {
            return;
        }
        for (const std::shared_ptr<erhe::Item_base>& item : library->get_all_of_kind(kind_type_bit)) {
            if (item && (item->get_name() == key.name)) {
                consider(item);
            }
        }
    };

    if (own_scene != nullptr) {
        consider_scene(*own_scene);
    }
    {
        const auto type_it = m_builtins.find(key.type);
        if (type_it != m_builtins.end()) {
            const auto item_it = type_it->second.find(key.name);
            if (item_it != type_it->second.end()) {
                consider(item_it->second);
            }
        }
    }
    for (const auto& [path, container_id] : m_path_index) {
        const std::shared_ptr<Asset_container_record> record = m_containers.at(container_id);
        if (record->is_scene_record()) {
            // Path-bound scene records participate through their strong
            // entries (unique-current-name semantics, the mutable
            // counterpart of by_unique_name).
            consider(find_scene_entry_by_unique_name(*record, key.type, key.name));
            continue;
        }
        const Asset_container_record::Type_entries* entries = record->get_type_entries(key.type);
        if (entries == nullptr) {
            continue;
        }
        const auto name_it = entries->by_unique_name.find(key.name);
        if (name_it != entries->by_unique_name.end()) {
            consider(name_it->second);
        }
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_app_scenes.get_scene_roots()) {
        consider_scene(*scene_root);
    }

    if (!match) {
        out_error = fmt::format("no {} named '{}' found in the registry or any open scene", c_str(key.type), key.name);
        return {};
    }
    if (match_count > 1) {
        log_asset->debug(
            "scene_local {} '{}' matched {} candidates; resolved to the first in deterministic order",
            c_str(key.type), key.name, match_count
        );
    }
    return match;
}

void Asset_manager::register_builtin(const Asset_type type, const std::shared_ptr<erhe::Item_base>& item)
{
    verify_main_thread();
    ERHE_VERIFY(item);
    const auto [existing, inserted] = m_builtins[type].try_emplace(item->get_name(), item);
    if (!inserted) {
        log_asset->warn("builtin {} '{}' is already registered - keeping the first registration", c_str(type), item->get_name());
        return;
    }
    log_asset->trace("registered builtin {} '{}'", c_str(type), item->get_name());
}

auto Asset_manager::is_builtin_asset(const erhe::Item_base& item) const -> bool
{
    for (const auto& [type, by_name] : m_builtins) {
        for (const auto& [name, builtin_item] : by_name) {
            if (builtin_item.get() == &item) {
                return true;
            }
        }
    }
    return false;
}

auto Asset_manager::find_loaded(const Asset_key& key) const -> std::shared_ptr<erhe::Item_base>
{
    std::string ignored_error;
    switch (key.scope) {
        case Asset_scope::builtin: {
            return resolve_builtin(key, ignored_error);
        }
        case Asset_scope::file: {
            const std::shared_ptr<Asset_container_record> record = find_record_by_path(make_asset_path_key(std::filesystem::path{key.path}));
            if (!record) {
                return {};
            }
            return resolve_in_container(*record, key, ignored_error);
        }
        case Asset_scope::scene_local: {
            return resolve_scene_local(key, ignored_error);
        }
        case Asset_scope::none:
        default: {
            return {};
        }
    }
}

auto Asset_manager::find_loaded_by_id(const std::size_t item_id) const -> std::shared_ptr<erhe::Item_base>
{
    for (const auto& [type, by_name] : m_builtins) {
        for (const auto& [name, item] : by_name) {
            if (item->get_id() == item_id) {
                return item;
            }
        }
    }
    // visit_record_assets covers both the parsed container entries and the
    // strong scene entries, so scene-defined assets are id-addressable too.
    std::shared_ptr<erhe::Item_base> found;
    for (const auto& [container_id, record] : m_containers) {
        visit_record_assets(
            *record,
            [item_id, &found](const Asset_type_info&, const std::shared_ptr<erhe::Item_base>& item) {
                if (!found && (item->get_id() == item_id)) {
                    found = item;
                }
            }
        );
        if (found) {
            return found;
        }
    }
    return {};
}

auto Asset_manager::make_key(const erhe::Item_base& item) const -> Asset_key
{
    Asset_key key;
    key.type = asset_type_from_item(item);
    key.uid  = item.get_gltf_uid();
    key.name = item.get_name();
    for (const auto& [type, by_name] : m_builtins) {
        for (const auto& [name, builtin_item] : by_name) {
            if (builtin_item.get() == &item) {
                // Builtins are addressed by name; their uids are random per session.
                key.scope = Asset_scope::builtin;
                key.uid.clear();
                return key;
            }
        }
    }
    for (const auto& [container_id, record] : m_containers) {
        const Asset_container_record::Type_entries* entries = record->get_type_entries(key.type);
        if (entries != nullptr) {
            for (const std::shared_ptr<erhe::Item_base>& container_item : entries->items) {
                if (container_item.get() == &item) {
                    key.scope = Asset_scope::file;
                    key.path  = record->display_path;
                    return key;
                }
            }
        }
        // R5.7 key flip (resolution 8): assets DEFINED in a path-bound scene
        // record produce durable file keys {path, uid, name} - exact
        // identity, resolvable through record adoption whether the file is
        // later loaded as a container or opened as a scene. Restricted to
        // the types a loaded container can serve WITHOUT its scene open
        // (materials, animations): brushes only materialize when the
        // editor-state import consumes ERHE_brushes, so a brush file key
        // could not resolve against a plain container load (a startup slot
        // resolve would latch failed) - brushes keep scene_local keys until
        // containers serve them (R5.9 / R7 territory). Session (never-saved)
        // scene records have no path to serialize and stay scene_local too.
        if (
            record->is_scene_record()          &&
            !record->canonical_path.empty()    &&
            ((key.type == Asset_type::material) || (key.type == Asset_type::animation))
        ) {
            const Asset_container_record::Scene_entries* scene_entries = record->get_scene_entries(key.type);
            if (scene_entries != nullptr) {
                for (const std::shared_ptr<erhe::Item_base>& scene_item : scene_entries->items) {
                    if (scene_item.get() == &item) {
                        key.scope = Asset_scope::file;
                        key.path  = record->display_path;
                        return key;
                    }
                }
            }
        }
    }
    key.scope = Asset_scope::scene_local;
    return key;
}

auto Asset_manager::get_users(const Asset_key& key) const -> std::vector<Asset_user_info>
{
    std::vector<Asset_user_info> result;
    const std::shared_ptr<erhe::Item_base> item = find_loaded(key);
    if (!item) {
        return result;
    }
    for (std::string& label : get_user_labels(item.get(), User_filter::all)) {
        result.push_back(Asset_user_info{std::move(label), item->get_name()});
    }
    return result;
}

void Asset_manager::mark_item_dirty(const erhe::Item_base& item)
{
    verify_main_thread();
    // Own scan instead of find_defining_record: that helper matches SCENE
    // records only (the defining-scene lookups depend on it), while an edit
    // can just as well hit a plain loaded container's asset (a slot-held or
    // debug-held material edited while no scene has the file open).
    for (const auto& [container_id, record] : m_containers) {
        bool holds_item = false;
        visit_record_assets(
            *record,
            [&item, &holds_item](const Asset_type_info&, const std::shared_ptr<erhe::Item_base>& entry) {
                holds_item = holds_item || (entry.get() == &item);
            }
        );
        if (!holds_item) {
            continue;
        }
        if (!record->dirty) {
            record->dirty = true;
            log_asset->info(
                "container record {} ({}) marked dirty by edit of {} '{}'",
                record->id,
                record->is_scene_record() ? describe_scene_record(*record) : record->display_path,
                c_str(asset_type_from_item(item)), item.get_name()
            );
        }
        return;
    }
    // A sequence and the scene item are content of the scene's own file, which no record lists as an asset.
    if (erhe::is<erhe::scene::Animation_sequence>(&item) || erhe::is<erhe::scene::Scene>(&item)) {
        const std::shared_ptr<Asset_container_record> record = find_scene_record(dynamic_cast<const Scene_root*>(item.get_item_host()));
        if (record && !record->dirty) {
            record->dirty = true;
            log_asset->info("container record {} ({}) marked dirty by edit of {} '{}'", record->id, describe_scene_record(*record), item.get_type_name(), item.get_name());
        }
    }
}

void Asset_manager::on_scene_saved(Scene_root& scene_root)
{
    verify_main_thread();
    const std::shared_ptr<Asset_container_record> record = find_scene_record(&scene_root);
    if (!record || !record->dirty) {
        return;
    }
    record->dirty = false;
    log_asset->info("scene '{}' saved; container record {} is clean", scene_root.get_name(), record->id);
}

auto Asset_manager::find_open_scene(const std::filesystem::path& path) const -> std::shared_ptr<Scene_root>
{
    verify_main_thread();
    const std::shared_ptr<Asset_container_record> record = find_record_by_path(make_asset_path_key(path));
    return (record && record->is_open_as_scene()) ? record->scene_root.lock() : std::shared_ptr<Scene_root>{};
}

auto Asset_manager::save_container(const std::filesystem::path& path, std::string& out_error) -> bool
{
    verify_main_thread();
    const std::shared_ptr<Asset_container_record> record = find_record_by_path(make_asset_path_key(path));
    if (!record) {
        out_error = fmt::format("container '{}' is not loaded", asset_path_to_string(make_asset_path_key(path)));
        return false;
    }
    if (record->is_open_as_scene()) {
        out_error = fmt::format("container '{}' is open as scene '{}', which saves through Scene_save_service", record->display_path, record->scene_name);
        return false;
    }
    // R7 asset-file save. Rewritable containers: records authored by
    // make-external (live objects, no parse), and parsed containers whose
    // file holds ONLY material-domain content (materials + their textures -
    // e.g. a make-external file reopened in a later session); a materials-only
    // rewrite cannot destroy anything there. Containers with any other
    // content (nodes, meshes, animations, skins, cameras, lights) stay
    // read-only - the manager does not manage that content and a rewrite
    // would silently drop it.
    const erhe::gltf::Gltf_data& gltf_data = record->gltf_data;
    const bool parsed_pure_material_container =
        !record->authored_material_container &&
        !record->materials.items.empty()     &&
        gltf_data.nodes.empty()              &&
        gltf_data.meshes.empty()             &&
        gltf_data.animations.empty()         &&
        gltf_data.sequences.empty()          &&
        gltf_data.skins.empty()              &&
        gltf_data.cameras.empty()            &&
        gltf_data.lights.empty();
    if (record->authored_material_container || parsed_pure_material_container) {
        std::vector<std::shared_ptr<erhe::primitive::Material>> materials;
        for (const std::shared_ptr<erhe::Item_base>& item : record->materials.items) {
            const std::shared_ptr<erhe::primitive::Material> material = std::dynamic_pointer_cast<erhe::primitive::Material>(item);
            if (material) {
                materials.push_back(material);
            }
        }
        // Texture sources: a parsed container retained its encoded image
        // streams; an authored record has none (its materials' textures are
        // covered by the source-path fallback inside the exporter, and
        // sources embedded in another glTF are skipped with a warning).
        const bool ok = write_material_container_file(
            materials,
            record->canonical_path,
            parsed_pure_material_container
                ? make_gltf_data_image_source_provider(gltf_data)
                : Gltf_image_source_provider{},
            out_error
        );
        if (ok) {
            record->dirty = false;
            log_asset->info(
                "{} container '{}' saved ({} materials)",
                record->authored_material_container ? "authored" : "material",
                record->display_path, materials.size()
            );
        }
        return ok;
    }
    out_error = record->dirty
        ? fmt::format("dirty parsed container '{}' cannot be written back (its file holds unmanaged content); unload with discard to drop the edits", record->display_path)
        : fmt::format("parsed container '{}' is read-only (its file holds content beyond materials)", record->display_path);
    return false;
}

auto Asset_manager::request_unload(const Asset_key& key, const bool discard) -> Unload_result
{
    verify_main_thread();
    Unload_result result;
    switch (key.scope) {
        case Asset_scope::builtin: {
            result.message = "builtin assets are not unloadable";
            return result;
        }
        case Asset_scope::scene_local: {
            result.message = "scene-local assets are owned by their scene, not the asset manager";
            return result;
        }
        case Asset_scope::file: {
            break;
        }
        case Asset_scope::none:
        default: {
            result.message = "key has no scope";
            return result;
        }
    }
    if (key.path.empty()) {
        result.message = "file-scope key has no path";
        return result;
    }
    const std::filesystem::path canonical_path = make_asset_path_key(std::filesystem::path{key.path});
    std::shared_ptr<Asset_container_record> record = find_record_by_path(canonical_path);
    if (!record) {
        result.message = fmt::format("container '{}' is not loaded", asset_path_to_string(canonical_path));
        return result;
    }
    if (record->is_open_as_scene()) {
        result.message = fmt::format(
            "'{}' is open as scene '{}'; close the scene instead of unloading its identity record",
            record->display_path, record->scene_name
        );
        return result;
    }
    // R5.8 dirty-unload policy: unloading a dirty container silently drops
    // live edits, so it is refused with a reason; discard=true is the
    // explicit opt-in. The courtesy unload at scene close deliberately does
    // NOT take this path - closing a scene discards its unsaved state by
    // design (the close itself is the user's decision).
    if (record->dirty && !discard) {
        result.message = fmt::format(
            "container '{}' has unsaved changes; save it first, or pass discard to drop the edits",
            record->display_path
        );
        return result;
    }
    return unload_record(std::move(record));
}

auto Asset_manager::unload_record(std::shared_ptr<Asset_container_record> record) -> Unload_result
{
    Unload_result result;
    const std::string description = record->is_scene_record()
        ? describe_scene_record(*record)
        : fmt::format("container '{}'", record->display_path);

    // Refuse while any asset of the record has users, naming them. Direct
    // holders are declared users (Asset_reference); the undo/redo history's
    // INDIRECT pins - retained node subtrees whose mesh primitives hold
    // materials - are consulted through
    // Operation_stack::collect_item_references (R5.4, resolution 7
    // mechanism b) and refuse with a collective label.
    std::unordered_set<const erhe::Item_base*> history_items;
    if (m_context.operation_stack != nullptr) {
        m_context.operation_stack->collect_item_references(history_items);
    }
    std::vector<std::pair<std::weak_ptr<erhe::Item_base>, std::string>> weak_assets;
    visit_record_assets(
        *record,
        [this, &result, &history_items, &weak_assets](const Asset_type_info& info, const std::shared_ptr<erhe::Item_base>& item) {
            for (std::string& label : get_user_labels(item.get(), User_filter::owning)) {
                result.users.push_back(Asset_user_info{std::move(label), item->get_name()});
            }
            if (history_items.contains(item.get())) {
                result.users.push_back(Asset_user_info{"undo/redo history (clear history to release)", item->get_name()});
            }
            weak_assets.emplace_back(item, fmt::format("{} '{}'", info.name, item->get_name()));
        }
    );
    if (!result.users.empty()) {
        std::string user_list;
        for (const Asset_user_info& user : result.users) {
            if (!user_list.empty()) {
                user_list += ", ";
            }
            user_list += fmt::format("{} ({} '{}')", user.label, "using", user.asset_name);
        }
        result.message = fmt::format("{} is in use by: {}", description, user_list);
        return result;
    }

    if (!record->canonical_path.empty()) {
        const auto index_it = m_path_index.find(record->canonical_path);
        if ((index_it != m_path_index.end()) && (index_it->second == record->id)) {
            m_path_index.erase(index_it);
        }
    }
    m_containers.erase(record->id);
    record.reset(); // drop the last strong reference before verifying exclusivity

    // Exclusivity verification: a managed asset still lockable after the
    // record dropped means a raw shared_ptr bypassed Asset_reference - an
    // undeclared user (plan decision 2).
    for (const auto& [weak_item, item_description] : weak_assets) {
        if (weak_item.lock()) {
            ++result.undeclared_survivors;
            log_asset->warn(
                "undeclared asset user: {} of unloaded {} is still alive (a raw shared_ptr bypassed Asset_reference)",
                item_description, description
            );
        }
    }
    result.ok = true;
    result.message = (result.undeclared_survivors == 0)
        ? fmt::format("{} unloaded; all {} managed assets released", description, weak_assets.size())
        : fmt::format("{} unloaded with {} undeclared surviving assets (see log)", description, result.undeclared_survivors);
    log_asset->info("{}", result.message);
    return result;
}

void Asset_manager::courtesy_unload_container(const std::uint64_t record_id)
{
    verify_main_thread();
    const auto record_it = m_containers.find(record_id);
    if (record_it == m_containers.end()) {
        return;
    }
    std::shared_ptr<Asset_container_record> record = record_it->second;
    const std::string description = record->is_scene_record()
        ? describe_scene_record(*record)
        : fmt::format("container '{}'", record->display_path);
    const Unload_result result = unload_record(std::move(record));
    if (!result.ok) {
        // Refusal is the normal path when declared users remain (slots,
        // other scenes' reference entries, debug holds): the container
        // stays loaded with the refusing users intact - teardown symmetry,
        // not eviction policy (plan resolution 4). unload_record already
        // logged the success case.
        log_asset->info("courtesy unload (scene close) refused; {} stays loaded: {}", description, result.message);
    }
}

auto Asset_manager::get_or_load_container(const std::filesystem::path& path, std::string& out_error) -> std::shared_ptr<Asset_container_record>
{
    verify_main_thread();
    const std::filesystem::path canonical_path = make_asset_path_key(path);
    const std::shared_ptr<Asset_container_record> existing = find_record_by_path(canonical_path);
    if (existing) {
        // A scene's record IS the container for its path - file-scope
        // acquisition against a path open as a scene serves THE scene's
        // objects through the record's strong entries. The remaining
        // pre-single-loader seam is the open direction (opening a scene
        // over an already-loaded container), which still warns in
        // bind_record_path until the R5.7 record adoption.
        return existing;
    }

    const std::filesystem::path file = find_asset_file(path);
    std::error_code error_code;
    const bool exists = std::filesystem::exists(file, error_code);
    if (!exists || error_code) {
        out_error = fmt::format("asset container file not found: {}", asset_path_to_string(canonical_path));
        return {};
    }

    ERHE_VERIFY(m_context.graphics_device != nullptr);
    ERHE_VERIFY(m_context.foreground_executor != nullptr);
    ERHE_VERIFY(m_context.current_command_buffer != nullptr);

    std::shared_ptr<Asset_container_record> record = std::make_shared<Asset_container_record>();
    record->id             = m_next_container_id++;
    record->canonical_path = canonical_path;
    record->display_path   = asset_path_to_string(canonical_path);
    // Parsed nodes are parented under a free root node - no holding scene:
    // container node trees serve asset acquisition and are never rendered.
    record->root_node = std::make_shared<erhe::scene::Xform>(fmt::format("asset container: {}", record->display_path));

    erhe::gltf::Image_transfer image_transfer{*m_context.graphics_device};
    erhe::gltf::Gltf_parse_arguments parse_arguments{
        .executor        = *m_context.foreground_executor,
        .device_options  = make_gltf_device_options(m_context, *m_context.graphics_device),
        .root_node       = record->root_node,
        .mesh_layer_id   = 0,
        .path            = file,
        .fix_spot_lights = m_context.fix_gltf_spot_lights,
        .content_hashes         = erhe::gltf::Gltf_content_hash_load::compute,
        .triangle_soup_reload   = get_triangle_soup_reload(m_context)
    };
    record->gltf_data = erhe::gltf::parse_gltf(parse_arguments);
    // parse_gltf creates no GPU objects (async-asset-loading plan step 3);
    // container loads are still fully synchronous, so drain residency here.
    record->gltf_data.image_residency.drain(record->gltf_data, *m_context.graphics_device, image_transfer);

    const bool has_content =
        !record->gltf_data.nodes.empty()     ||
        !record->gltf_data.materials.empty() ||
        !record->gltf_data.animations.empty();
    if (!has_content) {
        out_error = fmt::format("asset container '{}' produced no content - not cached", record->display_path);
        return {};
    }

    // R6 documented v1 restriction: container loads do NOT resolve
    // ERHE_asset_reference proxies transitively (which also makes reference
    // cycles impossible by construction). A contained proxy is served with
    // its stub fallback appearance; opening the file as a scene resolves
    // its proxies properly.
    for (std::size_t i = 0; i < record->gltf_data.material_extensions.size(); ++i) {
        for (const auto& [extension_name, extension_json] : record->gltf_data.material_extensions[i].entries) {
            if ((extension_name == "ERHE_asset_reference") && (i < record->gltf_data.materials.size()) && record->gltf_data.materials[i]) {
                log_asset->warn(
                    "asset container '{}': material '{}' is a cross-container reference proxy; nested reference resolution is not supported - serving the stub fallback",
                    record->display_path, record->gltf_data.materials[i]->get_name()
                );
            }
        }
    }

    // As the proxies above: a channel on the scene item or on an item by path needs a scene, which a container is not.
    Lost_animation_channels lost_channels;
    for (const erhe::gltf::Unresolved_animation_channel& channel : record->gltf_data.unresolved_animation_channels) {
        const bool is_scene = (channel.target_kind == erhe::gltf::Animation_target_kind::scene);
        lost_channels.add(channel, is_scene ? std::string_view{"the scene"} : std::string_view{channel.target_path}, "an asset container has no scene");
    }
    for (const std::string& warning : lost_channels.get_warnings()) {
        log_asset->warn("asset container '{}': {}", record->display_path, warning);
    }
    for (const erhe::scene::Loaded_animation_sequence& loaded : record->gltf_data.sequences) {
        log_asset->info("asset container '{}': the sequence '{}' is not served - it plays in the scene the file opens as", record->display_path, loaded.sequence->get_name());
    }

    build_type_entries(*record, Asset_type::material,  record->gltf_data.materials);
    build_type_entries(*record, Asset_type::animation, record->gltf_data.animations);
    for (const std::string& error : record->errors) {
        log_asset->warn("asset container '{}': {}", record->display_path, error);
    }
    log_asset->info(
        "asset container loaded: '{}' ({} materials, {} animations, {} identifiability errors)",
        record->display_path, record->materials.items.size(), record->animations.items.size(), record->errors.size()
    );
    m_containers.emplace(record->id, record);
    const auto [index_it, index_inserted] = m_path_index.try_emplace(canonical_path, record->id);
    // Any record already bound to this path (scene identity or loaded
    // container) returned at the top, so the slot must be free here.
    ERHE_VERIFY(index_inserted);
    return record;
}

auto Asset_manager::can_bind_container_path(const std::filesystem::path& path, std::string& out_error) const -> bool
{
    const std::filesystem::path canonical_path = make_asset_path_key(path);
    const std::shared_ptr<Asset_container_record> existing = find_record_by_path(canonical_path);
    if (existing) {
        out_error = existing->is_open_as_scene()
            ? fmt::format("'{}' is open as scene '{}'", existing->display_path, existing->scene_name)
            : fmt::format("'{}' is already loaded as a container (record {})", existing->display_path, existing->id);
        return false;
    }
    return true;
}

auto Asset_manager::rehome_definition_to_container(const std::shared_ptr<erhe::Item_base>& item, const std::filesystem::path& path, std::string& out_error) -> bool
{
    verify_main_thread();
    ERHE_VERIFY(item);
    const Asset_type type = asset_type_from_item(*item);
    if (type != Asset_type::material) {
        out_error = fmt::format("make-external supports materials only in v1 (got {})", c_str(type));
        return false;
    }
    const std::string& uid = item->get_gltf_uid();
    if (uid.empty()) {
        out_error = fmt::format("{} '{}' has no glTF uid - write the container file first (export stamps one)", c_str(type), item->get_name());
        return false;
    }
    if (!can_bind_container_path(path, out_error)) {
        return false;
    }
    const std::filesystem::path canonical_path = make_asset_path_key(path);

    // Remove the item from its defining scene record's strong entries: the
    // scene stops being the definition site. The library node's usership
    // (declared user) is untouched - the entry keeps the object alive and
    // named in unload refusals, now as a reference.
    const std::shared_ptr<Asset_container_record> defining = find_defining_record(*item);
    if (defining) {
        Asset_container_record::Scene_entries* entries = defining->get_scene_entries(type);
        if (entries != nullptr) {
            const auto i = std::remove(entries->items.begin(), entries->items.end(), item);
            entries->items.erase(i, entries->items.end());
        }
    }

    // Path-bound record around THE live object - no parse, no gltf_data.
    // Meshes, slots and references keep pointing at the same object
    // (single-loader axiom: the definition moved, the object did not).
    std::shared_ptr<Asset_container_record> record = std::make_shared<Asset_container_record>();
    record->id                          = m_next_container_id++;
    record->canonical_path              = canonical_path;
    record->display_path                = asset_path_to_string(canonical_path);
    record->authored_material_container = true;
    Asset_container_record::Type_entries* type_entries = record->get_type_entries(type);
    ERHE_VERIFY(type_entries != nullptr);
    ++type_entries->name_counts[item->get_name()];
    type_entries->by_uid.emplace(uid, item);
    if (!item->get_name().empty()) {
        type_entries->by_unique_name.emplace(item->get_name(), item);
    }
    type_entries->items.push_back(item);
    m_containers.emplace(record->id, record);
    const auto [index_it, index_inserted] = m_path_index.try_emplace(canonical_path, record->id);
    ERHE_VERIFY(index_inserted); // can_bind_container_path checked above
    log_asset->info(
        "make-external: {} '{}' (uid '{}') re-homed from {} to authored container '{}' (record {})",
        c_str(type), item->get_name(), uid,
        defining ? describe_scene_record(*defining) : std::string{"no defining record"},
        record->display_path, record->id
    );
    return true;
}

auto Asset_manager::find_record_by_path(const std::filesystem::path& canonical_path) const -> std::shared_ptr<Asset_container_record>
{
    const auto index_it = m_path_index.find(canonical_path);
    if (index_it == m_path_index.end()) {
        return {};
    }
    const auto record_it = m_containers.find(index_it->second);
    ERHE_VERIFY(record_it != m_containers.end());
    return record_it->second;
}

auto Asset_manager::find_scene_record(const Scene_root* scene_root) const -> std::shared_ptr<Asset_container_record>
{
    if (scene_root == nullptr) {
        return {};
    }
    for (const auto& [container_id, record] : m_containers) {
        if (record->scene_root_identity == scene_root) {
            return record;
        }
    }
    return {};
}

void Asset_manager::bind_record_path(Asset_container_record& record, const std::filesystem::path& path)
{
    if (!record.canonical_path.empty()) {
        const auto index_it = m_path_index.find(record.canonical_path);
        if ((index_it != m_path_index.end()) && (index_it->second == record.id)) {
            m_path_index.erase(index_it);
        }
    }
    record.canonical_path.clear();
    record.display_path.clear();
    if (path.empty()) {
        return;
    }
    record.canonical_path = make_asset_path_key(path);
    record.display_path   = asset_path_to_string(record.canonical_path);
    const auto [index_it, inserted] = m_path_index.try_emplace(record.canonical_path, record.id);
    if (!inserted && (index_it->second != record.id)) {
        // Scene open no longer collides here (R5.7 registration adopts the
        // bound record or takes its slot); what remains is save-as onto a
        // path some OTHER record already serves (a loaded container or
        // another open scene) - two records then share one path and the
        // established one keeps the index slot.
        log_asset->warn(
            "path '{}' is already bound to container record {}; record {} keeps the path but not the index slot (save-as onto an already-served path)",
            record.display_path, index_it->second, record.id
        );
    }
}

void Asset_manager::on_scene_registered(const std::shared_ptr<Scene_root>& scene_root)
{
    verify_main_thread();
    ERHE_VERIFY(scene_root);
    const std::shared_ptr<Asset_container_record> existing = find_scene_record(scene_root.get());
    if (existing) {
        if (existing->is_open_as_scene()) {
            log_asset->warn("scene '{}' already has container record {}", scene_root->get_name(), existing->id);
            return;
        }
        if (existing->scene_root.lock() == scene_root) {
            // The SAME living Scene_root re-registers (redo of a scene open /
            // create re-registers without re-importing): re-open its record.
            existing->scene_open = true;
            existing->scene_name = scene_root->get_name();
            log_asset->info(
                "scene '{}' re-registered, container record {} re-opened ({})",
                scene_root->get_name(), existing->id,
                existing->canonical_path.empty() ? std::string{"session"} : existing->display_path
            );
            arm_scene_library(scene_root);
            return;
        }
        // A closed-but-surviving record whose identity pointer matches this
        // scene's address but whose weak link is dead: the address was
        // reused after an unregistration that never reached the
        // courtesy-unload detach (a teardown path). Sever the stale identity
        // so the survivor cannot masquerade as the new scene, then register
        // the new scene normally.
        log_asset->warn(
            "container record {} held a stale scene identity matching new scene '{}'; severing it",
            existing->id, scene_root->get_name()
        );
        existing->scene_root_identity = nullptr;
        existing->scene_root.reset();
    }

    // R5.7 record adoption (plan resolution 3): a record already bound to
    // this scene's source path becomes THE scene's record - one record, one
    // parse, both directions. A loaded container record carries its parse
    // for the import to take (take_adopted_parse); a surviving closed scene
    // record (refused courtesy unload) has no parse to give, so it releases
    // the path-index slot to the reopening scene instead and lives on as an
    // unaddressable session survivor (its objects stay pinned for the
    // slots / references that refused the unload).
    const std::filesystem::path source_path = scene_root->get_source_path();
    if (!source_path.empty()) {
        const std::shared_ptr<Asset_container_record> bound = find_record_by_path(make_asset_path_key(source_path));
        if (bound && !bound->is_open_as_scene()) {
            if (!bound->is_scene_record()) {
                bound->scene_record        = true;
                bound->scene_open          = true;
                bound->scene_name          = scene_root->get_name();
                bound->scene_root          = scene_root;
                bound->scene_root_identity = scene_root.get();
                log_asset->info(
                    "scene '{}' adopted loaded container record {} ('{}')",
                    scene_root->get_name(), bound->id, bound->display_path
                );
                arm_scene_library(scene_root);
                return;
            }
            log_asset->info(
                "surviving scene record {} ('{}') released its path binding to reopening scene '{}'",
                bound->id, bound->display_path, scene_root->get_name()
            );
            bind_record_path(*bound, std::filesystem::path{});
        }
    }

    std::shared_ptr<Asset_container_record> record = std::make_shared<Asset_container_record>();
    record->id                  = m_next_container_id++;
    record->scene_record        = true;
    record->scene_open          = true;
    record->scene_name          = scene_root->get_name();
    record->scene_root          = scene_root;
    record->scene_root_identity = scene_root.get();
    m_containers.emplace(record->id, record);
    // An opened scene arrives with its source path already set (open paths
    // call set_source_path before registering); a created scene is a
    // session record (empty path) until its first save.
    bind_record_path(*record, scene_root->get_source_path());
    log_asset->info(
        "scene '{}' registered as container record {} ({})",
        scene_root->get_name(), record->id,
        record->canonical_path.empty() ? std::string{"session"} : record->display_path
    );

    arm_scene_library(scene_root);
}

// Sweep the scene's already-present library entries into its record (a
// scene can register fully populated - e.g. redo of a scene open
// re-registers without re-importing), then arm the library's claim/release
// hooks for changes from here on. The hook gives owning entries their
// strong record entry and every asset-typed entry its usership; both are
// idempotent, so re-arming on re-registration is safe.
void Asset_manager::arm_scene_library(const std::shared_ptr<Scene_root>& scene_root)
{
    const std::shared_ptr<Content_library> library = scene_root->get_content_library();
    if (!library) {
        return;
    }
    library->set_asset_manager(this);
    library->announce_all_listed();
}

auto Asset_manager::find_adoptable_container(const std::filesystem::path& path) const -> std::shared_ptr<Asset_container_record>
{
    if (path.empty()) {
        return {};
    }
    const std::shared_ptr<Asset_container_record> record = find_record_by_path(make_asset_path_key(path));
    if (!record || record->is_scene_record() || record->is_open_as_scene()) {
        return {};
    }
    const bool has_parse =
        !record->gltf_data.nodes.empty()     ||
        !record->gltf_data.materials.empty() ||
        !record->gltf_data.animations.empty();
    if (!has_parse || !record->root_node) {
        return {};
    }
    return record;
}

auto Asset_manager::take_adopted_parse(const Scene_root& scene_root, const std::filesystem::path& path) -> std::optional<Adopted_container_parse>
{
    verify_main_thread();
    const std::shared_ptr<Asset_container_record> record = find_scene_record(&scene_root);
    if (!record || record->canonical_path.empty()) {
        return std::nullopt;
    }
    if (record->canonical_path != make_asset_path_key(path)) {
        return std::nullopt;
    }
    const bool has_parse =
        !record->gltf_data.nodes.empty()     ||
        !record->gltf_data.materials.empty() ||
        !record->gltf_data.animations.empty();
    if (!has_parse || !record->root_node) {
        return std::nullopt;
    }
    Adopted_container_parse parse;
    parse.gltf_data = std::move(record->gltf_data);
    parse.root_node = std::move(record->root_node);
    // Structure pins are gone (resolution 3: adopted nodes must die with
    // the scene). The parsed Type_entries go too: the import attaches the
    // SAME asset objects to the scene's library, and the attach hooks hand
    // the record its strong scene entries - keeping the Type_entries would
    // pin objects the scene later deletes from its library.
    record->gltf_data = erhe::gltf::Gltf_data{};
    record->materials  = Asset_container_record::Type_entries{};
    record->animations = Asset_container_record::Type_entries{};
    log_asset->info(
        "scene '{}' took adopted parse of container record {} ('{}')",
        record->scene_name, record->id, record->display_path
    );
    return parse;
}

void Asset_manager::on_scene_unregistered(Scene_root* scene_root)
{
    verify_main_thread();
    // Disarm the library hooks. Safe also mid-~Scene_root (the fallback
    // unregistration path): the destructor body has not touched the
    // members yet when it unregisters.
    if (scene_root != nullptr) {
        const std::shared_ptr<Content_library> library = scene_root->get_content_library();
        if (library) {
            library->set_asset_manager(nullptr);
            // Drop the declared userships of this scene's resources here: the
            // library's detach hook is disarmed from this point on, and a
            // usership holds its resource strongly, so one left behind would
            // pin the resource for the manager's lifetime and the
            // scene-close watchdog would report it.
            for (const uint64_t kind_type_bit : Content_library::get_kind_type_bits()) {
                for (const std::shared_ptr<erhe::Item_base>& item : library->get_all_of_kind(kind_type_bit)) {
                    if (item) {
                        m_library_userships.erase(item.get());
                    }
                }
            }
        }
    }
    const std::shared_ptr<Asset_container_record> record = find_scene_record(scene_root);
    if (!record) {
        // Scenes registered before the Asset_manager existed have no record;
        // in practice every registration happens at runtime (startup script
        // or later), so this indicates a bookkeeping bug.
        log_asset->warn("unregistered scene has no container record");
        return;
    }
    // R5.6: the record survives unregistration - it owns the scene's assets
    // until the courtesy unload at the watchdog arming point releases them
    // (or declared users keep the container loaded). The identity pointers
    // stay matchable through the close dispatch so every close_scene
    // subscriber's defining-scene lookups keep working regardless of
    // subscription order; the Editor severs them via detach_scene_record.
    record->scene_open = false;
    std::size_t asset_count = 0;
    for (const Asset_type_info& info : get_asset_type_infos()) {
        const Asset_container_record::Scene_entries* entries = record->get_scene_entries(info.type);
        if (entries != nullptr) {
            asset_count += entries->items.size();
        }
    }
    // The scene left the editor registry: undoing Scene_open_operation gets
    // here without closing the scene and without publishing any message at
    // all, so this is the only notice the editor parts holding this scene's
    // assets ever get (doc/editor/import_undo_reference_clearing.md). Redo
    // re-registers and re-arms the record, but does not restore a window's
    // selection - intended.
    visit_record_assets(
        *record,
        [this](const Asset_type_info&, const std::shared_ptr<erhe::Item_base>& item) {
            note_item_detached(item);
        }
    );
    log_asset->info(
        "scene '{}' container record {} closed ({}; keeps {} assets until the courtesy unload)",
        record->scene_name, record->id,
        record->canonical_path.empty() ? std::string{"session"} : record->display_path,
        asset_count
    );
}

auto Asset_manager::detach_scene_record(Scene_root* const scene_root) -> std::uint64_t
{
    verify_main_thread();
    const std::shared_ptr<Asset_container_record> record = find_scene_record(scene_root);
    if (!record) {
        return 0;
    }
    record->scene_open          = false;
    record->scene_root_identity = nullptr;
    record->scene_root.reset();
    return record->id;
}

void Asset_manager::on_scene_source_path_changed(Scene_root& scene_root)
{
    verify_main_thread();
    const std::shared_ptr<Asset_container_record> record = find_scene_record(&scene_root);
    if (!record) {
        log_asset->warn("scene '{}' changed source path but has no container record", scene_root.get_name());
        return;
    }
    const bool was_session = record->canonical_path.empty();
    bind_record_path(*record, scene_root.get_source_path());
    if (record->canonical_path.empty()) {
        log_asset->info("scene '{}' container record {} unbound (session)", scene_root.get_name(), record->id);
    } else {
        log_asset->info(
            "scene '{}' container record {} {} '{}'",
            scene_root.get_name(), record->id,
            was_session ? "bound to" : "re-homed to",
            record->display_path
        );
    }
}

void Asset_manager::on_close_scene(Scene_root* scene_root)
{
    verify_main_thread();
    if (scene_root == nullptr) {
        return;
    }
    // An import into this scene has nowhere left to land (plan 2.11).
    cancel_loads_for_scene(scene_root);
    // Resolution 5: a surviving animation must not pin the closing scene's
    // nodes (nodes must die with their scene; the watchdog's must-die half
    // would flag them). Reset every channel target pointing into the
    // closing scene on every manager-known animation - channels keep their
    // sampler data, the target becomes null and drives nothing.
    erhe::Item_host* const closing_host = static_cast<erhe::Item_host*>(scene_root);
    std::size_t dropped_target_count = 0;
    for (const auto& [container_id, record] : m_containers) {
        visit_record_assets(
            *record,
            [this, closing_host, &dropped_target_count](const Asset_type_info& info, const std::shared_ptr<erhe::Item_base>& item) {
                if (info.type != Asset_type::animation) {
                    return;
                }
                const std::shared_ptr<erhe::scene::Animation> animation = std::dynamic_pointer_cast<erhe::scene::Animation>(item);
                if (!animation) {
                    return;
                }
                const std::size_t dropped_before = dropped_target_count;
                for (erhe::scene::Animation_channel& channel : animation->channels) {
                    if (channel.target && (channel.target->get_item_host() == closing_host)) {
                        channel.target.reset();
                        ++dropped_target_count;
                    }
                }
                if (dropped_target_count != dropped_before) {
                    on_animation_edited(m_context, animation, Pose_after_edit::as_shown);
                }
            }
        );
    }
    if (dropped_target_count > 0) {
        log_asset->info(
            "scene '{}' closing: dropped {} animation channel node target(s)",
            scene_root->get_name(), dropped_target_count
        );
    }
}

auto Asset_manager::find_record_by_owner(const erhe::Item_host* owner) const -> std::shared_ptr<Asset_container_record>
{
    if (owner == nullptr) {
        return {};
    }
    for (const auto& [container_id, record] : m_containers) {
        if (
            (record->scene_root_identity != nullptr) &&
            (static_cast<const erhe::Item_host*>(record->scene_root_identity) == owner)
        ) {
            return record;
        }
    }
    return {};
}

void Asset_manager::on_library_prim_attached(
    erhe::Item_host* const                  owner,
    const std::shared_ptr<erhe::Item_base>& item,
    const std::optional<Asset_key>&         recorded_key
)
{
    verify_main_thread();
    if (!item) {
        return;
    }
    const Asset_type type = asset_type_from_item(*item);
    if (!is_manager_owned_asset_type(type)) {
        return;
    }
    const std::shared_ptr<Asset_container_record> record = find_record_by_owner(owner);
    if (!record) {
        return;
    }
    // Builtin-scope assets (the bone-visualization materials, the default
    // brushes) are editor-owned and shared by every scene's library. They
    // belong to the builtin registry, not to the container of whichever scene
    // lists them: registering them as a scene record's assets makes the
    // record's unload visit them, find the OTHER scenes' listings as users,
    // and refuse - so a saved scene's container could never unload once a
    // second scene listed the same builtin. They are never unloaded, so no
    // usership is needed either.
    if (is_builtin_asset(*item)) {
        return;
    }
    Asset_container_record::Scene_entries* entries = record->get_scene_entries(type);
    ERHE_VERIFY(entries != nullptr);
    // Idempotent: the registration sweep can re-visit an already-listed
    // resource; one object is one entry.
    const auto listed = std::find(entries->items.begin(), entries->items.end(), item);
    if (listed == entries->items.end()) {
        // A scene DEFINES a resource only when no container already does: a
        // resource this scene lists but another container defines - a
        // material referenced into the scene (R6), a prefab template's - is
        // not this scene's to define, and claiming it would make the R6
        // exporter write its full data instead of a proxy. A recorded
        // file-scope key naming another container says the same thing while
        // that container is missing and the resource is a stub. Ownership is
        // recorded manager state, never derived from listing.
        const bool key_names_another_container =
            recorded_key.has_value() &&
            (recorded_key->scope == Asset_scope::file) &&
            !recorded_key->path.empty() &&
            (make_asset_path_key(std::filesystem::path{recorded_key->path}) != record->canonical_path);
        if (is_managed(*item) || key_names_another_container) {
            log_asset->trace(
                "scene container record {}: {} '{}' is listed but defined by another container",
                record->id, c_str(type), item->get_name()
            );
        } else {
            entries->items.push_back(item);
            log_asset->trace("scene container record {}: registered {} '{}'", record->id, c_str(type), item->get_name());
        }
    }
    // Every asset-typed library resource is a declared user (R5.6), so an
    // unload refusal names the library that holds it. The usership lives here
    // rather than beside the resource: a resource is listed by exactly one
    // library, so one entry per resource, and the weak guard says whether a
    // pointer key is still that resource's.
    Library_usership& usership = m_library_userships[item.get()];
    if (usership.resource.expired() || (usership.resource.lock() != item)) {
        usership = Library_usership{};
        usership.resource = item;
    }
    if (!usership.reference) {
        usership.reference = std::make_unique<Asset_reference>();
    }
    if (usership.reference->get() != item) {
        usership.reference->set_user_label(
            fmt::format("scene '{}' library {} '{}'", record->scene_name, c_str(type), item->get_name())
        );
        usership.reference->adopt(*this, item);
    }
}

void Asset_manager::note_item_detached(const std::shared_ptr<erhe::Item_base>& item)
{
    verify_main_thread();
    m_pending_removals.note_detached(item);
}

void Asset_manager::note_item_attached(const erhe::Item_base* const item)
{
    verify_main_thread();
    m_pending_removals.note_attached(item);
}

void Asset_manager::flush_pending_removals()
{
    verify_main_thread();
    ERHE_VERIFY(!m_in_flush);
    const std::shared_ptr<const Removed_items> removed = m_pending_removals.take();
    if (!removed) {
        return; // nothing was removed since the last frame
    }
    log_asset->trace("announcing {} removed item(s)", removed->owners.size());
    ++m_items_removed_announcement_count;
    m_last_announced_uids.clear();
    m_last_announced_uids.reserve(removed->owners.size());
    for (const std::shared_ptr<erhe::Item_base>& item : removed->owners) {
        m_last_announced_uids.push_back(item->get_id());
    }
    m_in_flush = true;
    m_app_message_bus.items_removed.send_message(Items_removed_message{removed});
    m_in_flush = false;
}

auto Asset_manager::get_items_removed_announcement_count() const -> std::size_t
{
    return m_items_removed_announcement_count;
}

auto Asset_manager::get_last_announced_uids() const -> const std::vector<std::size_t>&
{
    return m_last_announced_uids;
}

void Asset_manager::on_library_prim_detached(erhe::Item_host* const owner, const std::shared_ptr<erhe::Item_base>& item)
{
    verify_main_thread();
    if (!item) {
        return;
    }
    const Asset_type type = asset_type_from_item(*item);
    if (!is_manager_owned_asset_type(type)) {
        return;
    }
    m_library_userships.erase(item.get());
    const std::shared_ptr<Asset_container_record> record = find_record_by_owner(owner);
    if (!record) {
        return;
    }
    Asset_container_record::Scene_entries* entries = record->get_scene_entries(type);
    ERHE_VERIFY(entries != nullptr);
    const auto listed = std::remove(entries->items.begin(), entries->items.end(), item);
    if (listed != entries->items.end()) {
        entries->items.erase(listed, entries->items.end());
        log_asset->trace("scene container record {}: unregistered {} '{}'", record->id, c_str(type), item->get_name());
    }
}

void Asset_manager::register_created(const std::shared_ptr<erhe::Item_base>& item, Scene_root& defining_scene)
{
    verify_main_thread();
    ERHE_VERIFY(item);
    const Asset_type type = asset_type_from_item(*item);
    if (type == Asset_type::none) {
        log_asset->warn(
            "Asset_manager::create() called for '{}' which is not a managed asset type",
            item->get_name()
        );
        return;
    }
    const std::shared_ptr<Asset_container_record> record = find_scene_record(&defining_scene);
    if (!record) {
        // Scenes outside the App_scenes registry (previews, the tool scene)
        // have no record; their assets stay invisible to the manager.
        log_asset->debug(
            "created {} '{}' in unregistered scene '{}'",
            c_str(type), item->get_name(), defining_scene.get_name()
        );
        return;
    }
    log_asset->trace(
        "created {} '{}' in scene '{}' (container record {})",
        c_str(type), item->get_name(), defining_scene.get_name(), record->id
    );
}

auto Asset_manager::inspect_assets() const -> std::vector<Asset_info>
{
    std::vector<Asset_info> result;
    std::unordered_map<const erhe::Item_base*, bool> covered;
    for (const auto& [type, by_name] : m_builtins) {
        for (const auto& [name, item] : by_name) {
            Asset_info info;
            info.key.scope   = Asset_scope::builtin;
            info.key.type    = type;
            info.key.name    = name;
            info.user_labels = get_user_labels(item.get(), User_filter::all);
            covered.emplace(item.get(), true);
            result.push_back(std::move(info));
        }
    }
    for (const auto& [container_id, record] : m_containers) {
        if (record->is_scene_record()) {
            // Scene records list their strong entries. Path-bound records
            // report file keys (acquirable through the record); session
            // records have no path, so their objects are reported with the
            // scene_local keys that resolve them.
            for (const Asset_type_info& type_info : get_asset_type_infos()) {
                const Asset_container_record::Scene_entries* entries = record->get_scene_entries(type_info.type);
                if (entries == nullptr) {
                    continue;
                }
                for (const std::shared_ptr<erhe::Item_base>& item : entries->items) {
                    Asset_info info;
                    info.key.scope   = record->canonical_path.empty() ? Asset_scope::scene_local : Asset_scope::file;
                    info.key.type    = type_info.type;
                    info.key.path    = record->display_path;
                    info.key.uid     = item->get_gltf_uid();
                    info.key.name    = item->get_name();
                    info.user_labels = get_user_labels(item.get(), User_filter::all);
                    covered.emplace(item.get(), true);
                    result.push_back(std::move(info));
                }
            }
            continue;
        }
        for (const Asset_type_info& type_info : get_asset_type_infos()) {
            const Asset_container_record::Type_entries* entries = record->get_type_entries(type_info.type);
            if (entries == nullptr) {
                continue;
            }
            for (const std::shared_ptr<erhe::Item_base>& item : entries->items) {
                Asset_info info;
                info.key.scope   = Asset_scope::file;
                info.key.type    = type_info.type;
                info.key.path    = record->display_path;
                info.key.uid     = item->get_gltf_uid();
                info.key.name    = item->get_name();
                info.user_labels = get_user_labels(item.get(), User_filter::all);
                covered.emplace(item.get(), true);
                result.push_back(std::move(info));
            }
        }
    }
    // Declared userships of items the manager does not own (scene_local
    // resolutions): visible so where-used stays truthful.
    for (const auto& [item, references] : m_users) {
        std::vector<std::string> labels = get_user_labels(item, User_filter::all);
        if (covered.contains(item) || labels.empty()) {
            continue; // no label: the item is gone, only observing references name it
        }
        Asset_info info;
        info.key         = make_key(*item);
        info.user_labels = std::move(labels);
        result.push_back(std::move(info));
    }
    return result;
}

void Asset_manager::add_retained_image_bytes(std::unordered_set<const void*>& counted, std::size_t& out_source_bytes, std::size_t& out_decoded_pixel_bytes) const
{
    for (const auto& [container_id, record] : m_containers) {
        static_cast<void>(container_id);
        if (!record) {
            continue;
        }
        const erhe::gltf::Gltf_data& gltf_data = record->gltf_data;
        for (const std::shared_ptr<erhe::gltf::Gltf_image_source>& source : gltf_data.image_sources) {
            if (source && counted.insert(source.get()).second) {
                out_source_bytes += source->encoded_bytes.capacity();
            }
        }
        for (const erhe::gltf::Gltf_decoded_image& decoded : gltf_data.image_residency.decoded_images) {
            out_decoded_pixel_bytes += decoded.pixels.capacity();
            if (decoded.source && counted.insert(decoded.source.get()).second) {
                out_source_bytes += decoded.source->encoded_bytes.capacity();
            }
        }
    }
}

auto Asset_manager::inspect_containers() const -> std::vector<Asset_container_info>
{
    std::vector<Asset_container_info> result;
    for (const auto& [container_id, record] : m_containers) {
        Asset_container_info info;
        info.id              = record->id;
        info.path            = record->display_path;
        if (record->is_scene_record()) {
            info.brush_count     = record->scene_brushes.items.size();
            info.material_count  = record->scene_materials.items.size();
            info.animation_count = record->scene_animations.items.size();
        } else {
            info.material_count  = record->materials.items.size();
            info.animation_count = record->animations.items.size();
        }
        info.errors          = record->errors;
        info.dirty           = record->dirty;
        info.open_as_scene   = record->is_open_as_scene();
        info.session         = record->canonical_path.empty();
        if (record->is_scene_record()) {
            info.scene_name = record->scene_name;
        }
        result.push_back(std::move(info));
    }
    return result;
}

void visit_items_kept_by(const erhe::Item_base& item, const std::function<void(const erhe::Item_base&)>& visitor)
{
    const erhe::primitive::Material* const material = dynamic_cast<const erhe::primitive::Material*>(&item);
    if (material != nullptr) {
        const erhe::primitive::Material_texture_samplers& samplers = material->get_data().texture_samplers;
        for (const erhe::primitive::Material_texture_sampler* sampler :
             {&samplers.base_color, &samplers.metallic_roughness, &samplers.normal, &samplers.occlusion, &samplers.emissive, &samplers.detail_blend})
        {
            const erhe::Item_base* const texture_item = dynamic_cast<const erhe::Item_base*>(sampler->texture_reference.get());
            if (texture_item != nullptr) {
                visitor(*texture_item);
            }
        }
    }
    // A style may have a style of its own; a style that is not an item (Property_style) is not reported.
    for (const erhe::property::Dependency_object* style = item.get_style().get(); style != nullptr; style = style->get_style().get()) {
        const erhe::Item_base* const style_item = dynamic_cast<const erhe::Item_base*>(style);
        if (style_item != nullptr) {
            visitor(*style_item);
        }
    }
}

auto Asset_manager::is_pinned(const erhe::Item_base* item) const -> bool
{
    if (item == nullptr) {
        return false;
    }
    const auto user_it = m_users.find(item);
    if (
        (user_it != m_users.end()) &&
        std::any_of(user_it->second.begin(), user_it->second.end(), [item](const Asset_reference* reference) -> bool { return reference->m_resolved.get() == item; })
    ) {
        return true; // an observing reference keeps nothing alive
    }
    if (is_builtin_asset(*item)) {
        return true;
    }
    bool pinned = false;
    const auto match = [item, &pinned](const erhe::Item_base& kept_item) {
        pinned = pinned || (&kept_item == item);
    };
    for (const auto& [container_id, record] : m_containers) {
        visit_record_assets(
            *record,
            [item, &pinned, &match](const Asset_type_info&, const std::shared_ptr<erhe::Item_base>& record_item) {
                if (pinned) {
                    return;
                }
                if (record_item.get() == item) {
                    pinned = true;
                    return;
                }
                // Record-transitive pins (doc/editor/asset_manager.md "The ownership flip").
                visit_items_kept_by(*record_item, match);
            }
        );
        if (pinned) {
            return true;
        }
    }
    return false;
}

auto Asset_manager::find_defining_record(const erhe::Item_base& item) const -> std::shared_ptr<Asset_container_record>
{
    const Asset_type type = asset_type_from_item(item);
    if (!is_manager_owned_asset_type(type)) {
        return {};
    }
    for (const auto& [container_id, record] : m_containers) {
        if (!record->is_scene_record()) {
            continue;
        }
        const Asset_container_record::Scene_entries* entries = record->get_scene_entries(type);
        if (entries == nullptr) {
            continue;
        }
        for (const std::shared_ptr<erhe::Item_base>& entry : entries->items) {
            if (entry.get() == &item) {
                return record;
            }
        }
    }
    return {};
}

auto Asset_manager::get_defining_container_path(const erhe::Item_base& item) const -> std::filesystem::path
{
    const Asset_type type = asset_type_from_item(item);
    if (!is_manager_owned_asset_type(type)) {
        return {};
    }
    for (const auto& [container_id, record] : m_containers) {
        static_cast<void>(container_id);
        const std::vector<std::shared_ptr<erhe::Item_base>>* items = nullptr;
        if (record->is_scene_record()) {
            const Asset_container_record::Scene_entries* entries = record->get_scene_entries(type);
            items = (entries != nullptr) ? &entries->items : nullptr;
        } else {
            const Asset_container_record::Type_entries* entries = record->get_type_entries(type);
            items = (entries != nullptr) ? &entries->items : nullptr;
        }
        if (items == nullptr) {
            continue;
        }
        for (const std::shared_ptr<erhe::Item_base>& entry : *items) {
            if (entry.get() == &item) {
                return record->canonical_path;
            }
        }
    }
    return {};
}

void Asset_manager::collect_container_image_sources(
    std::unordered_map<const erhe::graphics::Texture*, std::shared_ptr<const erhe::gltf::Gltf_image_source>>& out_sources
) const
{
    for (const auto& [container_id, record] : m_containers) {
        static_cast<void>(container_id);
        const erhe::gltf::Gltf_data& gltf_data = record->gltf_data;
        for (std::size_t i = 0, end = std::min(gltf_data.images.size(), gltf_data.image_sources.size()); i < end; ++i) {
            if (gltf_data.images[i] && gltf_data.image_sources[i]) {
                out_sources.try_emplace(gltf_data.images[i].get(), gltf_data.image_sources[i]);
            }
        }
    }
}

auto Asset_manager::get_defining_scene_root(const erhe::Item_base& item) const -> std::shared_ptr<Scene_root>
{
    const std::shared_ptr<Asset_container_record> record = find_defining_record(item);
    if (!record) {
        return {};
    }
    return record->scene_root.lock();
}

auto Asset_manager::is_defined_by(const erhe::Item_base& item, const erhe::Item_host* const host) const -> bool
{
    if (host == nullptr) {
        return false;
    }
    const std::shared_ptr<Asset_container_record> record = find_defining_record(item);
    return record && (static_cast<const erhe::Item_host*>(record->scene_root_identity) == host);
}

auto Asset_manager::is_hosted_or_defined_by(const erhe::Item_base& item, const erhe::Item_host* const host) const -> bool
{
    const std::shared_ptr<Asset_container_record> record = find_defining_record(item);
    if (record) {
        // A detached record (scene closed, container surviving) has a null
        // identity: its assets belong to no host, matching a null host
        // exactly like an unhosted item does.
        return static_cast<const erhe::Item_host*>(record->scene_root_identity) == host;
    }
    return item.get_item_host() == host;
}

auto Asset_manager::is_prefab_template_material(const erhe::primitive::Material& material) const -> bool
{
    return (m_context.prefab_library != nullptr) && m_context.prefab_library->owns_material(material);
}

auto Asset_manager::is_managed(const erhe::Item_base& item) const -> bool
{
    for (const auto& [type, by_name] : m_builtins) {
        for (const auto& [name, builtin_item] : by_name) {
            if (builtin_item.get() == &item) {
                return true;
            }
        }
    }
    bool found = false;
    for (const auto& [container_id, record] : m_containers) {
        visit_record_assets(
            *record,
            [&item, &found](const Asset_type_info&, const std::shared_ptr<erhe::Item_base>& record_item) {
                if (record_item.get() == &item) {
                    found = true;
                }
            }
        );
        if (found) {
            return true;
        }
    }
    return false;
}

auto Asset_manager::is_cross_scene_referenceable(const erhe::Item_base& item) const -> bool
{
    // Resolution 11: accepted when the defining container is path-bound -
    // exactly the condition under which make_key can produce a durable
    // file-scope key, so the reference can always be serialized and
    // re-resolved. Session-only scene assets are rejected. Builtins and
    // items without a defining record (loaded containers' assets, shared
    // prefab template resources) are trivially referenceable.
    const std::shared_ptr<Asset_container_record> record = find_defining_record(item);
    if (record) {
        return !record->canonical_path.empty();
    }
    return true;
}

auto Asset_manager::debug_acquire(const std::string_view hold_name, const Asset_key& key, std::string& out_error) -> std::shared_ptr<erhe::Item_base>
{
    verify_main_thread();
    if (hold_name.empty()) {
        out_error = "hold_name must not be empty";
        return {};
    }
    std::shared_ptr<erhe::Item_base> item = acquire(key, out_error);
    if (!item) {
        return {};
    }
    const std::string name{hold_name};
    const std::string label = fmt::format("debug hold '{}'", name);
    auto [it, inserted] = m_debug_holds.try_emplace(name, key, label);
    if (!inserted) {
        it->second.set_key(key); // releases the previous usership
        it->second.set_user_label(label);
    }
    it->second.resolve(*this); // same key, same object; registers the hold as a user
    return item;
}

auto Asset_manager::debug_release(const std::string_view hold_name) -> bool
{
    verify_main_thread();
    return m_debug_holds.erase(std::string{hold_name}) > 0;
}

auto Asset_manager::get_debug_holds() const -> const std::map<std::string, Asset_reference>&
{
    return m_debug_holds;
}

auto Asset_manager::get_user_labels(const erhe::Item_base* const item, const User_filter filter) const -> std::vector<std::string>
{
    std::vector<std::string> labels;
    const auto user_it = m_users.find(item);
    if (user_it != m_users.end()) {
        for (const Asset_reference* reference : user_it->second) {
            const bool is_counted = (filter == User_filter::all) || (reference->m_hold == Asset_hold::owning);
            if (is_counted && (reference->get().get() == item)) { // not an observing reference to an earlier item at this address
                labels.push_back(reference->get_user_label());
            }
        }
    }
    return labels;
}

void Asset_manager::register_user(Asset_reference* reference)
{
    ERHE_VERIFY(reference != nullptr);
    ERHE_VERIFY(reference->get());
    m_users[reference->m_item].push_back(reference);
}

void Asset_manager::replace_user(Asset_reference* moved_from, Asset_reference* moved_to)
{
    ERHE_VERIFY(moved_from != nullptr);
    ERHE_VERIFY(moved_to != nullptr);
    ERHE_VERIFY(moved_to->m_item != nullptr);
    std::vector<Asset_reference*>& references = m_users[moved_to->m_item];
    const std::vector<Asset_reference*>::iterator i = std::find(references.begin(), references.end(), moved_from);
    if (i != references.end()) {
        *i = moved_to;
        return;
    }
    references.push_back(moved_to);
}

void Asset_manager::unregister_user(Asset_reference* reference)
{
    ERHE_VERIFY(reference != nullptr);
    const auto user_it = m_users.find(reference->m_item);
    if (user_it == m_users.end()) {
        return;
    }
    std::vector<Asset_reference*>& references = user_it->second;
    references.erase(std::remove(references.begin(), references.end(), reference), references.end());
    if (references.empty()) {
        m_users.erase(user_it);
    }
}

}

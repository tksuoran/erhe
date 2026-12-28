#include "scene/scene_save_service.hpp"

#include "app_context.hpp"
#include "app_scenes.hpp"
#include "assets/prepared_keys.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "level/kit_shape_edits.hpp"
#include "level/level_kits.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "operations/operation_stack.hpp"
#include "parsers/usd.hpp"
#include "prefabs/prefab_library.hpp"
#include "renderers/pvs_baker.hpp"
#include "scene/scene_root.hpp"
#include "time.hpp"
#include "transform/transform_tool.hpp"
#include "config/generated/navigation_mode.hpp"
#include "config/generated/navigation_settings.hpp"
#include "config/generated/scene_export_settings.hpp"
#if defined(ERHE_USE_DETOUR)
#   include "navigation/make_navigation_build_settings.hpp"
#   include "scene/scene_navigation.hpp"
#endif
#if defined(ERHE_USE_RECAST)
#   include "scene/navigation_build_job.hpp"
#endif

#include "erhe_commands/commands.hpp"
#include "erhe_file/file.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>

namespace editor {

namespace {

void append_text(std::string& text, const std::string& addition)
{
    text += (text.empty() || addition.empty()) ? addition : ("; " + addition);
}

[[nodiscard]] auto make_failed_result(std::string error) -> Scene_save_result
{
    Scene_save_result result{};
    result.error = std::move(error);
    return result;
}

[[nodiscard]] auto get_elapsed_ms(const std::chrono::steady_clock::time_point start_time) -> double
{
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start_time).count();
}

#if defined(ERHE_USE_DETOUR)
// The installed navigation mesh's totals for an Export's report.
[[nodiscard]] auto make_export_navigation_report(const Scene_root& scene_root, const Export_navigation_result result) -> Export_navigation_report
{
    const Navigation_status status = scene_root.get_navigation().get_status();
    return Export_navigation_report{
        .result                  = result,
        .navigation_ms           = 0.0,
        .polygon_count           = status.totals.polygon_count,
        .reachable_polygon_count = status.totals.reachable_polygon_count,
        .total_area              = status.totals.total_area,
        .reachable_area          = status.totals.reachable_area,
        .item_key                = status.item.has_value() ? status.item->key : std::string{},
        .item_made               = (result == Export_navigation_result::made) && status.item.has_value() && status.item->made
    };
}
#endif

} // anonymous namespace

auto get_export_action(const Scene_export_mode mode) -> const char*
{
    switch (mode) {
        case Scene_export_mode::status:            return "Status";
        case Scene_export_mode::bake_world_meshes: return "Bake World-Space Meshes";
        case Scene_export_mode::build_navigation:  return "Build Navigation Mesh";
        default:                                   return "Export";
    }
}

namespace {

[[nodiscard]] auto get_request_action(const Scene_save_request& request) -> const char*
{
    return (request.job == Scene_save_job::save_scene) ? "Save" : get_export_action(request.export_mode);
}

} // anonymous namespace

Scene_service_job::~Scene_service_job() noexcept = default;

auto request_world_space_bake(
    App_context&                                                    context,
    const std::shared_ptr<Scene_root>&                              scene_root,
    std::function<void(const std::shared_ptr<const Scene_export>&)> on_started,
    std::function<void(const Scene_save_result&)>                   on_finished
) -> std::uint64_t
{
    ERHE_VERIFY(context.scene_save_service != nullptr);
    return context.scene_save_service->request(
        Scene_save_request{
            .scene_root  = scene_root,
            .path        = {},
            .job         = Scene_save_job::store,
            .target      = Prepare_target::pc,
            .export_mode = Scene_export_mode::bake_world_meshes,
            .on_started  = std::move(on_started),
            .on_finished = std::move(on_finished)
        }
    );
}

#if defined(ERHE_USE_RECAST)
auto request_navigation_build(
    App_context&                                  context,
    const std::shared_ptr<Scene_root>&            scene_root,
    std::function<void()>                         on_started,
    std::function<void(const Scene_save_result&)> on_finished
) -> std::uint64_t
{
    ERHE_VERIFY(context.scene_save_service != nullptr);
    return context.scene_save_service->request(
        Scene_save_request{
            .scene_root  = scene_root,
            .path        = {},
            .job         = Scene_save_job::store,
            .target      = Prepare_target::pc,
            .export_mode = Scene_export_mode::build_navigation,
            .on_started  = [on_started = std::move(on_started)](const std::shared_ptr<const Scene_export>&) {
                if (on_started) {
                    on_started();
                }
            },
            .on_finished = std::move(on_finished)
        }
    );
}
#endif

auto request_prepared_status(
    App_context&                                                    context,
    const std::shared_ptr<Scene_root>&                              scene_root,
    const Prepare_target                                            target,
    const std::filesystem::path&                                    prepared_asset_path,
    const Prepared_drop                                             drop,
    std::function<void(const std::shared_ptr<const Scene_export>&)> on_started,
    std::function<void(const Scene_save_result&)>                   on_finished,
    const bool                                                      automatic
) -> std::uint64_t
{
    ERHE_VERIFY(context.scene_save_service != nullptr);
    scene_root->mark_prepared_status_pending();
    return context.scene_save_service->request(
        Scene_save_request{
            .scene_root      = scene_root,
            .path            = prepared_asset_path,
            .job             = Scene_save_job::store,
            .target          = target,
            .export_mode     = Scene_export_mode::status,
            .drop            = drop,
            .automatic       = automatic,
            .on_started      = std::move(on_started),
            .on_finished     = [weak_scene_root = std::weak_ptr<Scene_root>{scene_root}, on_finished = std::move(on_finished)](const Scene_save_result& result) {
                const std::shared_ptr<Scene_root> finished_scene_root = weak_scene_root.lock();
                if (finished_scene_root) {
                    finished_scene_root->set_prepared_status(
                        result.status_report.has_value() ? std::make_shared<const Prepared_status_report>(result.status_report.value()) : nullptr,
                        result.error
                    );
                }
                if (on_finished) {
                    on_finished(result);
                }
            }
        }
    );
}

void on_prefab_instances_reloaded(App_context& context, const std::shared_ptr<Scene_root>& scene_root)
{
    static_cast<void>(context);
    log_export->info("Prefab instances of '{}' reloaded: its status is out of date", scene_root->get_name());
    scene_root->get_prepared_keys().on_change(Prepared_key_change::prefab_reload);
}

Scene_save_service::Scene_save_service(App_context& context)
    : m_context{context}
{
}

Scene_save_service::~Scene_save_service() noexcept
{
    shutdown();
}

auto Scene_save_service::request(Scene_save_request&& request) -> std::uint64_t
{
    const std::uint64_t id = m_next_request_id++;
    request.id = id;
    const std::shared_ptr<Scene_root> scene_root = request.scene_root.lock();
    log_operations->info(
        "Scene save queued: '{}' -> '{}'",
        scene_root ? scene_root->get_name() : std::string{"?"},
        (request.export_mode == Scene_export_mode::build_navigation) ? std::string{"<navigation mesh>"} :
        request.path.empty() ? std::string{"<default prepared asset>"} : erhe::file::to_string(request.path)
    );
    m_requests.push_back(std::move(request));
    return id;
}

auto Scene_save_service::cancel(const std::uint64_t request_id) -> std::string
{
    if (m_active && (m_running_request.id == request_id)) {
        return cancel_running();
    }
    const std::deque<Scene_save_request>::iterator i = std::find_if(
        m_requests.begin(), m_requests.end(),
        [request_id](const Scene_save_request& request) -> bool { return request.id == request_id; }
    );
    if (i == m_requests.end()) {
        return "the job is neither queued nor running";
    }
    const Scene_save_request request = std::move(*i);
    m_requests.erase(i);
    Scene_save_result result = make_failed_result("cancelled before it started");
    result.cancelled = true;
    log_operations->info("Scene save of '{}' cancelled before it started", erhe::file::to_string(request.path));
    if (request.on_finished) {
        request.on_finished(result);
    }
    return {};
}

auto Scene_save_service::is_running_job_cancellable() const -> bool
{
    return m_active && (m_running_request.job == Scene_save_job::store) && (m_running_request.export_mode != Scene_export_mode::status);
}

auto Scene_save_service::cancel_running() -> std::string
{
    if (!is_running_job_cancellable()) {
        return m_active ? "a scene file save and a status job run to their end" : "no job is running";
    }
    if (m_cancel_requested) {
        return {};
    }
    m_cancel_requested = true;
    log_operations->info("Cancel of {} of '{}' requested", get_export_action(m_running_request.export_mode), m_running_scene_root->get_name());
    if (m_running_service_job) {
        m_running_service_job->request_cancel();
    }
    if (m_running_export) {
        request_scene_export_cancel(*m_running_export);
    }
    if (m_pvs_bake_stage) {
        m_context.pvs_baker->cancel();
    }
    return {};
}

auto Scene_save_service::can_start() const -> bool
{
    return is_scene_quiescent();
}

auto Scene_save_service::is_scene_quiescent() const -> bool
{
    // Not in get_busy_reason(), which a second scene's play reads.
    const bool playing = (m_context.operation_stack != nullptr) && m_context.operation_stack->is_any_scene_playing();
    return !playing && (get_busy_reason() == nullptr);
}

void Scene_save_service::refuse_requests_during_play()
{
    if (m_requests.empty() || !m_context.operation_stack->is_any_scene_playing()) {
        return;
    }
    std::deque<Scene_save_request> refused;
    for (std::deque<Scene_save_request>::iterator i = m_requests.begin(); i != m_requests.end();) {
        const bool status_job = (i->job == Scene_save_job::store) && (i->export_mode == Scene_export_mode::status);
        if (status_job) {
            ++i; // writes no node: it waits for the play's end
            continue;
        }
        refused.push_back(std::move(*i));
        i = m_requests.erase(i);
    }
    for (Scene_save_request& request : refused) {
        const std::shared_ptr<Scene_root> scene_root = request.scene_root.lock();
        const std::string_view            action     = get_request_action(request);
        // The scene to save when it is the one that plays, else the one that does.
        std::string refusal = scene_root ? get_scene_play_refusal(*scene_root, action) : std::string{};
        if (refusal.empty()) {
            refusal = m_context.operation_stack->get_play_refusal(action);
        }
        refuse_request(request, refusal);
    }
}

void Scene_save_service::refuse_request(const Scene_save_request& request, const std::string& refusal)
{
    if (request.automatic || (m_context.operation_stack == nullptr)) {
        log_operations->warn("{}", refusal);
    } else {
        m_context.operation_stack->note_refusal(refusal);
    }
    if (request.on_finished) {
        request.on_finished(make_failed_result(refusal));
    }
}

auto Scene_save_service::get_busy_reason(const Open_value_edit open_value_edit) const -> const char*
{
    // The scene must be quiescent: no operation queued or in flight (async
    // workers, scene commits, asset loads), no live edit that writes the
    // scene before it records its operation.
    if (m_context.is_scene_load_in_flight()) {
        return "queued or running operations have not finished";
    }
    if ((m_context.commands != nullptr) && m_context.commands->is_drag_open()) {
        return "a mouse drag is in progress";
    }
    if ((m_context.transform_tool != nullptr) && m_context.transform_tool->is_scripted_drag_active()) {
        return "a scripted transform drag is in progress (end or cancel it first)";
    }
    // A held row or slider writes its scene live and records at its release.
    if ((open_value_edit == Open_value_edit::busy) && (m_context.imgui_renderer != nullptr) && m_context.imgui_renderer->is_value_edit_open()) {
        return "a value is being edited in a window (finish or cancel the edit first)";
    }
    // Between two steps of a scripted drag, or a release and its record, no mouse command says so.
    if ((m_context.level_kits != nullptr) && m_context.level_kits->is_parameter_previewing()) {
        return "a level kit parameter drag is in progress (finish or cancel it first)";
    }
    if (m_context.operation_stack != nullptr) {
        const char* const block_reason = m_context.operation_stack->get_undo_block_reason();
        if (block_reason != nullptr) {
            return block_reason;
        }
    }
    if ((m_context.time != nullptr) && m_context.time->has_transform_animations()) {
        return "a node transform animation is in progress";
    }
    // An Export reads the graph bakes back (doc/editor/prepared_assets.md "Graph textures").
    if ((m_context.texture_graph_baker != nullptr) && m_context.texture_graph_baker->has_pending_bakes()) {
        return "texture graph bakes are pending";
    }
    return nullptr;
}

void Scene_save_service::update()
{
    update_requests();
    serve_prepared_keys();
}

void Scene_save_service::serve_prepared_keys()
{
    if (m_context.app_scenes == nullptr) {
        return;
    }
    m_prepared_key_roots = m_context.app_scenes->get_scene_roots();
    for (const std::shared_ptr<Scene_root>& scene_root : m_prepared_key_roots) {
        if (scene_root && !scene_root->is_close_requested()) {
            scene_root->get_prepared_keys().update(m_context, scene_root);
        }
    }
    m_prepared_key_roots.clear();
}

void Scene_save_service::notify_stores_changed()
{
    if (m_context.app_scenes == nullptr) {
        return;
    }
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        if (scene_root) {
            scene_root->get_prepared_keys().on_change(Prepared_key_change::stores);
        }
    }
}

void Scene_save_service::update_requests()
{
    if (m_active) {
        if (m_pvs_bake_stage) {
            update_pvs_bake_stage();
            return;
        }
        bool done = false;
        bool ok   = false;
        {
            std::lock_guard<std::mutex> lock{m_worker_mutex};
            done = m_worker_done;
            ok   = m_worker_ok;
        }
        if (!done) {
            return;
        }
        if (m_running_export && !is_scene_export_ready(m_context, *m_running_export)) {
            return;
        }
        // A stage that was done before it saw the cancel: the next one does not start.
        const bool next_stage =
            (m_running_service_job && (m_running_request.export_mode == Scene_export_mode::export_items)) ||
            (m_running_export && (get_scene_export_continuation(*m_running_export) != Scene_export_continuation::done));
        if (ok && m_cancel_requested && next_stage) {
            ok = false;
            std::lock_guard<std::mutex> lock{m_worker_mutex};
            m_worker_ok = false;
        }
        if (ok && m_running_service_job && (m_running_request.job == Scene_save_job::store) && (m_running_request.export_mode == Scene_export_mode::export_items)) {
            m_worker.join();
            if (continue_export_after_navigation()) {
                return;
            }
        }
        if (ok && m_running_export && (get_scene_export_continuation(*m_running_export) == Scene_export_continuation::pvs_bake)) {
            m_worker.join();
            std::string error;
            try {
                m_pvs_bake_stage = start_scene_export_pvs_bake(m_context, *m_running_export, m_running_scene_root);
            } catch (const std::exception& e) {
                error = fmt::format("Export of '{}' failed: {}", m_running_scene_root->get_name(), e.what());
                m_context.pvs_baker->cancel();
            }
            if (m_pvs_bake_stage) {
                return;
            }
            static_cast<void>(fail_running(std::move(error)));
        }
        finish_running();
    }
    // A scene closed, or about to close, is not saved.
    while (!m_requests.empty()) {
        const std::shared_ptr<Scene_root> scene_root = m_requests.front().scene_root.lock();
        if (scene_root && !scene_root->is_close_requested()) {
            break;
        }
        Scene_save_request request = std::move(m_requests.front());
        m_requests.pop_front();
        refuse_request(request, fmt::format("{} failed: the scene was closed before the save ran", get_request_action(request)));
    }
    refuse_requests_during_play();
    if (m_requests.empty()) {
        return;
    }
    if (!can_start()) {
        if (!m_waiting_logged) {
            m_waiting_logged = true;
            log_operations->info("Scene save waits for queued and running operations to finish");
        }
        return;
    }
    m_waiting_logged = false;
    // The definitions a file holds are those of the entered groups with their edits, which evaluate before it is written.
    Scene_save_request& next = m_requests.front();
    const bool writes_graphs =
        (next.job == Scene_save_job::save_scene) ||
        (next.export_mode == Scene_export_mode::export_items) || (next.export_mode == Scene_export_mode::bake_world_meshes);
    if (writes_graphs) {
        Scene_root& scene_root = *next.scene_root.lock();
        // In each frame that waits for the evaluation below: a graph can be edited in it.
        std::string warning = m_context.level_kits->get_shape_edits().write_graphs_of_scene(scene_root);
        append_text(warning, save_scene_geometry_group_edits(m_context, scene_root));
        if (!warning.empty() && (warning != next.graph_warning)) {
            log_operations->warn("Save of scene '{}': {}", scene_root.get_name(), warning);
        }
        next.graph_warning = warning;
        m_warning          = warning;
        if (m_context.geometry_graph_window->is_evaluation_pending(scene_root)) {
            return;
        }
    }
    Scene_save_request request = std::move(m_requests.front());
    m_requests.pop_front();
    start(std::move(request));
}

void Scene_save_service::start(Scene_save_request&& request)
{
    const std::shared_ptr<Scene_root> scene_root = request.scene_root.lock();
    if (!scene_root) {
        refuse_request(request, fmt::format("{} failed: the scene was closed before the save ran", get_request_action(request)));
        return;
    }
    try {
        start_job(request, scene_root);
    } catch (const std::exception& e) {
        const std::string error = fmt::format("{} of '{}' failed: {}", get_request_action(request), scene_root->get_name(), e.what());
        if (!m_active) {
            if (request.automatic) {
                log_operations->error("{}", error);
            } else {
                m_context.operation_stack->note_failure(error);
            }
            if (request.on_finished) {
                request.on_finished(make_failed_result(error));
            }
            return;
        }
        // The job was made the running one, its worker was not started.
        static_cast<void>(fail_running(error));
        finish_running();
    }
}

void Scene_save_service::settle_scenes()
{
    // The frame's layout and transform pass comes later: without it a job would read what this frame changed half done.
    m_context.app_scenes->update_layout_nodes();
    m_context.app_scenes->update_node_transforms();
}

void Scene_save_service::start_job(Scene_save_request& request, const std::shared_ptr<Scene_root>& scene_root)
{
    settle_scenes();
    const std::chrono::steady_clock::time_point start_time = std::chrono::steady_clock::now();

    if ((request.job == Scene_save_job::store) && (request.export_mode == Scene_export_mode::build_navigation)) {
        if (start_service_job(request, scene_root)) {
            m_running_start_time = start_time;
            launch_worker();
        }
        return;
    }

    std::unique_ptr<Gltf_scene_save> save;
    std::unique_ptr<Usd_scene_save>  usd_save;
    std::unique_ptr<Scene_export>    scene_export;
    if (request.job == Scene_save_job::store) {
        // The scene's export settings as they are when the Export starts are its only settings input (R7.2).
        // A refused Export builds no navigation mesh.
        const std::string refusal = get_scene_export_refusal(m_context, *scene_root, c_str(request.target), request.export_mode);
        if (!refusal.empty()) {
            refuse_request(request, refusal);
            return;
        }
        Export_navigation_report navigation{};
        if (request.export_mode == Scene_export_mode::export_items) {
            m_running_start_time = start_time;
            const Export_navigation_stage stage = start_export_navigation_stage(request, scene_root, navigation);
            if (stage != Export_navigation_stage::export_next) {
                return;
            }
        }
        scene_export = begin_scene_export(m_context, *scene_root, c_str(request.target), request.path, request.export_mode, request.drop);
        if (scene_export) {
            set_scene_export_navigation(*scene_export, navigation);
        }
    } else if (scene_root->get_source_format() == Scene_source_format::usd) {
        const std::shared_ptr<erhe::scene::Node> root_node = scene_root->get_hosted_scene()->get_root_node();
        const std::string                        refusal   = m_context.prefab_library->get_usd_self_reference_refusal(*root_node, scene_root->get_source_path(), request.path);
        if (!refusal.empty()) {
            refuse_request(request, fmt::format("{} of '{}' refused: {}", get_request_action(request), scene_root->get_name(), refusal));
            return;
        }
        usd_save = begin_scene_save_usd(*scene_root, request.path);
    } else {
        const std::shared_ptr<erhe::scene::Node> root_node = scene_root->get_hosted_scene()->get_root_node();
        const std::string                        refusal   = m_context.prefab_library->get_self_reference_refusal(*root_node, request.path);
        if (!refusal.empty()) {
            refuse_request(request, fmt::format("{} of '{}' refused: {}", get_request_action(request), scene_root->get_name(), refusal));
            return;
        }
        save = begin_scene_save_gltf(m_context, *scene_root, request.path, Gltf_scene_save_kind::scene, erhe::gltf::Gltf_texture_export::source, nullptr);
    }
    if (!save && !usd_save && !scene_export) {
        refuse_request(request, fmt::format("{} of '{}' refused (details in logs/log.txt)", get_request_action(request), scene_root->get_name()));
        return;
    }

    m_running_request    = std::move(request);
    m_running_scene_root = scene_root;
    m_running_save       = std::move(save);
    m_running_usd_save   = std::move(usd_save);
    m_running_export     = std::move(scene_export);
    m_running_start_time = start_time;
    {
        std::lock_guard<std::mutex> lock{m_worker_mutex};
        m_worker_done = false;
        m_worker_ok   = false;
    }
    m_running_scene_root->set_save_in_progress(true);
    set_active(true);
    log_operations->info("Scene save started: '{}' -> '{}' (scene is read-only until it ends)", scene_root->get_name(), erhe::file::to_string(get_running_path()));
    if (m_running_request.on_started) {
        m_running_request.on_started(m_running_export);
    }
    launch_worker();
}

auto Scene_save_service::start_service_job(Scene_save_request& request, const std::shared_ptr<Scene_root>& scene_root) -> bool
{
    std::string                        refusal;
    std::shared_ptr<Scene_service_job> job;
#if defined(ERHE_USE_RECAST)
    job = make_navigation_build_job(m_context, scene_root, Navigation_build_purpose::build_command, refusal);
#else
    refusal = fmt::format("{} of '{}' refused: this editor is built without ERHE_USE_RECAST", get_export_action(request.export_mode), scene_root->get_name());
#endif
    if (!job) {
        refuse_request(request, refusal);
        return false;
    }
    run_service_job(request, scene_root, std::move(job));
    return true;
}

void Scene_save_service::run_service_job(Scene_save_request& request, const std::shared_ptr<Scene_root>& scene_root, std::shared_ptr<Scene_service_job> job)
{
    m_running_request     = std::move(request);
    m_running_scene_root  = scene_root;
    m_running_service_job = std::move(job);
    {
        std::lock_guard<std::mutex> lock{m_worker_mutex};
        m_worker_done = false;
        m_worker_ok   = false;
    }
    m_running_scene_root->set_save_in_progress(true);
    set_active(true);
    log_operations->info("{} started (scene '{}' is read-only until it ends)", m_running_service_job->get_status_title(), scene_root->get_name());
    if (m_running_request.on_started) {
        m_running_request.on_started(std::shared_ptr<const Scene_export>{});
    }
}

auto Scene_save_service::start_export_navigation_stage(
    Scene_save_request&                request,
    const std::shared_ptr<Scene_root>& scene_root,
    Export_navigation_report&          out_report
) -> Export_navigation_stage
{
    out_report = Export_navigation_report{};
    const Scene_export_settings& export_settings = scene_root->get_scene_settings().export_settings.value();
    if (export_settings.navigation.mode != Navigation_mode::build) {
        return Export_navigation_stage::export_next;
    }
    // U3: no seed, no navigation mesh.
    if (scene_root->get_navigation_seed_count() == 0) {
        log_export->warn(
            "Export of '{}': the scene has no navigation seed - mark a node (Properties > Navigation Seed); the Export goes on without a navigation mesh",
            scene_root->get_name()
        );
        out_report.result = Export_navigation_result::skipped;
        return Export_navigation_stage::export_next;
    }
#if defined(ERHE_USE_DETOUR)
    if (scene_root->get_navigation().is_current(make_navigation_build_settings(export_settings.navigation))) {
        out_report = make_export_navigation_report(*scene_root, Export_navigation_result::present);
        out_report.navigation_ms = get_elapsed_ms(m_running_start_time);
        log_export->info("Export of '{}': the navigation mesh is current and is used as it is", scene_root->get_name());
        return Export_navigation_stage::export_next;
    }
#endif
#if defined(ERHE_USE_RECAST)
    std::string refusal;
    std::shared_ptr<Scene_service_job> job = make_navigation_build_job(m_context, scene_root, Navigation_build_purpose::export_stage, refusal);
    if (!job) {
        refuse_request(request, fmt::format("Export of '{}' failed: {}", scene_root->get_name(), refusal));
        return Export_navigation_stage::failed;
    }
    run_service_job(request, scene_root, std::move(job));
    launch_worker();
    return Export_navigation_stage::job_started;
#else
    static_cast<void>(request);
    log_export->warn(
        "Export of '{}': the navigation mode is build, and this editor is built without ERHE_USE_RECAST, so it cannot build navigation meshes - "
        "the Export goes on without one",
        scene_root->get_name()
    );
    return Export_navigation_stage::export_next;
#endif
}

auto Scene_save_service::fail_running(std::string error) -> bool
{
    m_running_error = std::move(error);
    std::lock_guard<std::mutex> lock{m_worker_mutex};
    m_worker_ok = false;
    return false;
}

auto Scene_save_service::continue_export_after_navigation() -> bool
{
    try {
        return start_export_after_navigation();
    } catch (const std::exception& e) {
        return fail_running(fmt::format("Export of '{}' failed: {}", m_running_scene_root->get_name(), e.what()));
    }
}

auto Scene_save_service::start_export_after_navigation() -> bool
{
    Scene_save_result navigation_result{};
    m_running_service_job->finish(m_context, true, navigation_result);
    m_running_service_job.reset();
    if (!navigation_result.saved) {
        return fail_running(navigation_result.error);
    }
#if defined(ERHE_USE_DETOUR)
    m_running_navigation = make_export_navigation_report(*m_running_scene_root, Export_navigation_result::made);
#else
    m_running_navigation = Export_navigation_report{.result = Export_navigation_result::made};
#endif
    m_running_navigation.navigation_ms = get_elapsed_ms(m_running_start_time);
    log_export->info(
        "Export of '{}': navigation mesh made in {:.1f} ms; the Export goes on",
        m_running_scene_root->get_name(), m_running_navigation.navigation_ms
    );
    settle_scenes();
    std::unique_ptr<Scene_export> scene_export = begin_scene_export(
        m_context, *m_running_scene_root, c_str(m_running_request.target), m_running_request.path, m_running_request.export_mode, m_running_request.drop
    );
    if (!scene_export) {
        return fail_running(fmt::format("Export of '{}' refused after its navigation stage (details in logs/log.txt)", m_running_scene_root->get_name()));
    }
    set_scene_export_navigation(*scene_export, m_running_navigation);
    m_running_export = std::move(scene_export);
    log_operations->info("Scene save started: '{}' -> '{}' (scene is read-only until it ends)", m_running_scene_root->get_name(), erhe::file::to_string(get_running_path()));
    if (m_running_request.on_started) {
        m_running_request.on_started(m_running_export);
    }
    launch_worker();
    return true;
}

void Scene_save_service::update_pvs_bake_stage()
{
    Scene_export_pvs_bake_state state = Scene_export_pvs_bake_state::failed;
    try {
        state = update_scene_export_pvs_bake(m_context, *m_running_export);
    } catch (const std::exception& e) {
        m_running_error = fmt::format("Export of '{}' failed: {}", m_running_scene_root->get_name(), e.what());
        m_context.pvs_baker->cancel();
    }
    if (state == Scene_export_pvs_bake_state::running) {
        return;
    }
    m_pvs_bake_stage = false;
    if (state == Scene_export_pvs_bake_state::done) {
        launch_worker();
        return;
    }
    {
        std::lock_guard<std::mutex> lock{m_worker_mutex};
        m_worker_done = true;
        m_worker_ok   = false;
    }
    finish_running();
}

void Scene_save_service::launch_worker()
{
    {
        std::lock_guard<std::mutex> lock{m_worker_mutex};
        m_worker_done = false;
        m_worker_ok   = false;
        m_worker_error.clear();
    }
    Gltf_scene_save*   const save_pointer    = m_running_save.get();
    Usd_scene_save*    const usd_pointer     = m_running_usd_save.get();
    Scene_export*      const export_pointer  = m_running_export.get();
    Scene_service_job* const service_pointer = m_running_service_job.get();
    m_worker = std::thread{
        [this, save_pointer, usd_pointer, export_pointer, service_pointer]() {
            ERHE_PROFILE_THREAD_NAME("Scene save");
            bool        ok = false;
            std::string error;
            try {
                ok =
                    (service_pointer != nullptr) ? service_pointer->run() :
                    (export_pointer  != nullptr) ? run_scene_export(*export_pointer) :
                    (usd_pointer     != nullptr) ? write_scene_save_usd(*usd_pointer) :
                    write_scene_save_gltf(*save_pointer);
            } catch (const std::exception& e) {
                error = e.what();
            }
            std::lock_guard<std::mutex> lock{m_worker_mutex};
            m_worker_ok    = ok;
            m_worker_error = std::move(error);
            m_worker_done  = true;
        }
    };
}

void Scene_save_service::finish_job(bool& ok, Scene_save_result& result)
{
    if (m_running_service_job) {
        m_running_service_job->finish(m_context, ok, result);
        ok = result.saved;
        if (!ok && !m_running_error.empty()) {
            result.error = m_running_error;
        }
    } else if (ok && m_running_export && (get_scene_export_mode(*m_running_export) == Scene_export_mode::status)) {
        result.status_report = finish_scene_status(*m_running_export);
    } else if (ok && m_running_export) {
        Scene_export_report export_report{};
        finish_scene_export(m_context, *m_running_export, &export_report);
        result.file_bytes    = export_report.prepared_asset_bytes;
        result.export_report = std::move(export_report);
    } else if (ok && m_running_usd_save) {
        append_text(result.warning, get_scene_save_warning(*m_running_usd_save));
        result.lost_content = get_scene_save_lost_content(*m_running_usd_save);
        m_warning = result.warning;
        finish_scene_save_usd(m_context, *m_running_usd_save);
        if (m_running_request.source_binding == Scene_save_source_binding::set_source) {
            m_running_scene_root->set_source_path(m_running_request.path, Scene_source_format::usd);
        }
        std::error_code      error_code;
        const std::uintmax_t file_bytes = std::filesystem::file_size(m_running_request.path, error_code);
        result.file_bytes = error_code ? 0 : file_bytes;
    } else if (ok) {
        finish_scene_save_gltf(m_context, *m_running_save, &result.report);
        if (m_running_request.source_binding == Scene_save_source_binding::set_source) {
            m_running_scene_root->set_source_path(m_running_request.path, Scene_source_format::gltf);
        }
        result.file_bytes = result.report.file_bytes;
        result.lost_content = get_scene_save_lost_content(*m_running_save);
        for (const std::string& entry : result.lost_content) {
            append_text(result.warning, entry);
        }
        m_warning = result.warning;
    } else if (m_running_export && !get_scene_export_error(*m_running_export).empty()) {
        result.error = get_scene_export_error(*m_running_export);
    } else if (!m_running_error.empty()) {
        result.error = m_running_error;
    } else if (m_running_save && !get_scene_save_error(*m_running_save).empty()) {
        result.error = fmt::format("save of '{}' failed, nothing was written: {}", erhe::file::to_string(get_running_path()), get_scene_save_error(*m_running_save));
    } else if (m_running_usd_save && !get_scene_save_error(*m_running_usd_save).empty()) {
        result.error = fmt::format("save of '{}' failed, nothing was written: {}", erhe::file::to_string(get_running_path()), get_scene_save_error(*m_running_usd_save));
    } else {
        result.error = "save failed: " + erhe::file::to_string(get_running_path()) + " (details in logs/log.txt)";
    }
}

void Scene_save_service::finish_running()
{
    ERHE_VERIFY(m_active);
    if (m_worker.joinable()) {
        m_worker.join();
    }
    bool ok = false;
    {
        std::lock_guard<std::mutex> lock{m_worker_mutex};
        ok = m_worker_ok;
        if (m_running_error.empty() && !m_worker_error.empty()) {
            m_running_error = fmt::format("{} of '{}' failed: {}", get_request_action(m_running_request), m_running_scene_root->get_name(), m_worker_error);
        }
        m_worker_error.clear();
    }
    Scene_save_result result{};
    result.saved   = ok;
    result.warning = m_running_request.graph_warning;
    result.usd   = (m_running_usd_save != nullptr);
    try {
        finish_job(ok, result);
    } catch (const std::exception& e) {
        ok           = false;
        result.saved = false;
        result.error = fmt::format("{} of '{}' failed as it ended: {}", get_request_action(m_running_request), m_running_scene_root->get_name(), e.what());
    }
    if (!ok && m_cancel_requested) {
        result.cancelled = true;
        result.error     = fmt::format("{} of '{}' cancelled", get_export_action(m_running_request.export_mode), m_running_scene_root->get_name());
    }
    m_cancel_requested = false;
    const char* const outcome = ok ? "done" : result.cancelled ? "cancelled" : "failed";
    result.save_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - m_running_start_time).count();
    if (m_running_service_job) {
        log_operations->info("{} {} in {:.1f} s", m_running_service_job->get_status_title(), outcome, result.save_ms / 1000.0);
    } else {
        log_operations->info(
            "Scene save {}: '{}' -> '{}' in {:.1f} s",
            outcome,
            m_running_scene_root->get_name(),
            erhe::file::to_string(get_running_path()),
            result.save_ms / 1000.0
        );
    }
    if (!ok && !result.cancelled && !m_running_request.automatic) {
        m_context.operation_stack->note_failure(result.error);
    }
    const std::string terrain_notice = ok ? result.report.terrain_store.get_notice() : std::string{};
    if (ok && (m_running_request.job == Scene_save_job::save_scene)) {
        result.unsaved_edits = m_running_request.graph_warning;
        if (result.report.terrain_store.is_problem()) {
            append_text(result.unsaved_edits, terrain_notice);
        }
        m_running_scene_root->set_lost_content(result.lost_content);
        if (!result.unsaved_edits.empty()) {
            m_running_scene_root->get_saved_point().note_change_beyond_history(); // an undo cannot make the scene like its file
        }
    }
    if (!terrain_notice.empty() && !m_running_request.automatic) {
        m_context.operation_stack->set_notice(terrain_notice); // the terrain store has logged it
    }

    // A job that writes the stores changes what every scene's status reads (R8.12).
    const bool wrote_stores = m_running_export && (
        (get_scene_export_mode(*m_running_export) != Scene_export_mode::status) || (m_running_request.drop != Prepared_drop::none)
    );
    if (wrote_stores) {
        invalidate_scene_export_catalogs(*m_running_export);
    }
    const std::shared_ptr<Scene_root> finished_scene_root = m_running_scene_root;
    Scene_save_request request = std::move(m_running_request);
    m_running_request = Scene_save_request{};
    m_running_save.reset();
    m_running_usd_save.reset();
    m_running_export.reset();
    m_running_service_job.reset();
    m_running_navigation = Export_navigation_report{};
    m_running_error.clear();
    m_running_scene_root->set_save_in_progress(false);
    m_running_scene_root.reset();
    set_active(false);
    if (wrote_stores) {
        notify_stores_changed();
    }
    if ((request.drop != Prepared_drop::none) && (m_context.texture_graph_baker != nullptr)) {
        m_context.texture_graph_baker->on_stored_bakes_dropped(*finished_scene_root);
    }
    // An Export knows the Scene key of the scene as it is now: the next key check needs no status job for it.
    if (ok && result.export_report.has_value() && (request.export_mode == Scene_export_mode::export_items)) {
        finished_scene_root->get_prepared_keys().on_export_finished(
            result.export_report->target, request.path, result.export_report->scene_key
        );
    }
    if (request.on_finished) {
        request.on_finished(result);
    }
}

auto Scene_save_service::get_running_path() const -> const std::filesystem::path&
{
    return m_running_export ? get_scene_export_prepared_asset_path(*m_running_export) : m_running_request.path;
}

void Scene_save_service::set_active(const bool active)
{
    m_active = active;
    // Change-driven: the windows' contents are disabled for the save's duration.
    if (m_context.imgui_windows != nullptr) {
        m_context.imgui_windows->set_window_contents_disabled(active);
    }
}

void Scene_save_service::shutdown()
{
    if (m_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
            scene_root->get_prepared_keys().cancel_check();
        }
    }
    if (!m_active) {
        return;
    }
    log_operations->info("Waiting for the running scene save to finish");
    if (m_pvs_bake_stage) {
        // An Export whose PVS bake is still running ends failed: the bake steps need frames.
        m_pvs_bake_stage = false;
        if (m_context.pvs_baker != nullptr) {
            m_context.pvs_baker->cancel();
        }
        std::lock_guard<std::mutex> lock{m_worker_mutex};
        m_worker_done = true;
        m_worker_ok   = false;
    }
    finish_running();
}

auto Scene_save_service::is_active() const -> bool
{
    return m_active;
}

auto Scene_save_service::is_read_only(const Scene_root& scene_root) const -> bool
{
    return m_active && (m_running_scene_root.get() == &scene_root);
}

auto Scene_save_service::is_read_only(const erhe::Item_host* const item_host) const -> bool
{
    return m_active && (item_host != nullptr) && (static_cast<const erhe::Item_host*>(m_running_scene_root.get()) == item_host);
}

auto Scene_save_service::is_job_pending(const Scene_root& scene_root, const Scene_export_mode mode) const -> bool
{
    const auto is_match = [&scene_root, mode](const Scene_save_request& request) -> bool {
        const std::shared_ptr<Scene_root> request_scene_root = request.scene_root.lock();
        return (request.job == Scene_save_job::store) && (request.export_mode == mode) && (request_scene_root.get() == &scene_root);
    };
    if (m_active && (m_running_scene_root.get() == &scene_root) && is_match(m_running_request)) {
        return true;
    }
    return std::any_of(m_requests.begin(), m_requests.end(), is_match);
}

auto Scene_save_service::is_navigation_pending(const Scene_root& scene_root) const -> bool
{
    // Every service job builds a navigation mesh: Build Navigation Mesh, or an Export's navigation stage.
    const bool stage_running = m_active && m_running_service_job && (m_running_scene_root.get() == &scene_root);
    return stage_running || is_job_pending(scene_root, Scene_export_mode::build_navigation);
}

auto Scene_save_service::get_running_service_job() const -> std::shared_ptr<const Scene_service_job>
{
    return m_active ? m_running_service_job : std::shared_ptr<const Scene_service_job>{};
}

auto Scene_save_service::is_automatic_status_job_active() const -> bool
{
    return m_active && m_running_request.automatic;
}

auto Scene_save_service::is_pvs_bake_stage() const -> bool
{
    return m_active && m_pvs_bake_stage;
}

auto Scene_save_service::get_pending_count() const -> std::size_t
{
    return m_requests.size() + (m_active ? 1u : 0u);
}

auto Scene_save_service::imgui_status() -> bool
{
    if (!m_active) {
        if (!m_requests.empty()) {
            ImGui::TextUnformatted("Save waiting for operations");
            return true;
        }
        if (!m_warning.empty()) {
            erhe::imgui::recorded_text(m_warning);
            ImGui::SameLine();
            if (ImGui::SmallButton("Dismiss##scene_save_warning")) {
                m_warning.clear();
            }
            return true;
        }
        return false;
    }
    const double elapsed_s = std::chrono::duration<double>(std::chrono::steady_clock::now() - m_running_start_time).count();
    std::size_t done  = 0;
    std::size_t total = 0;
    if (m_running_service_job) {
        const Scene_export_progress_state progress = m_running_service_job->get_progress();
        ImGui::Text("%s: %s %.0f s", m_running_service_job->get_status_title().c_str(), c_str(progress.stage), elapsed_s);
        done  = progress.done;
        total = progress.total;
    } else if (m_running_export) {
        const Scene_export_progress_state progress = get_scene_export_progress(*m_running_export);
        const Scene_export_mode mode = get_scene_export_mode(*m_running_export);
        const char* const verb =
            (mode == Scene_export_mode::status)            ? "Checking" :
            (mode == Scene_export_mode::bake_world_meshes) ? "Baking"   : "Exporting";
        ImGui::Text("%s '%s': %s %.0f s", verb, m_running_scene_root->get_name().c_str(), c_str(progress.stage), elapsed_s);
        done  = progress.done;
        total = progress.total;
    } else if (m_running_usd_save) {
        ImGui::Text("Saving '%s': writing scene %.0f s", m_running_scene_root->get_name().c_str(), elapsed_s);
    } else {
        const erhe::gltf::Gltf_export_progress_state progress = get_scene_save_progress(*m_running_save);
        ImGui::Text("Saving '%s': %s %.0f s", m_running_scene_root->get_name().c_str(), erhe::gltf::c_str(progress.stage), elapsed_s);
        done  = progress.done;
        total = progress.total;
    }
    if (total > 0) {
        ImGui::SameLine();
        const float fraction = static_cast<float>(done) / static_cast<float>(total);
        char overlay[64];
        const fmt::format_to_n_result<char*> end = fmt::format_to_n(overlay, sizeof(overlay) - 1, "{} / {}", done, total);
        *end.out = '\0';
        ImGui::ProgressBar(fraction, ImVec2{160.0f, 0.0f}, overlay);
    }
    if (is_running_job_cancellable()) {
        ImGui::SameLine();
        if (m_cancel_requested) {
            ImGui::TextUnformatted("Cancelling");
        } else if (ImGui::SmallButton("Cancel##scene_save")) {
            static_cast<void>(cancel_running());
        }
    }
    return true;
}

}

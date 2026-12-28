// Mcp_server file I/O tools (save/load scene, glTF export/import, screenshot capture).
// Split out of mcp_server.cpp; shares helpers via mcp_server_shared.hpp.

#include "mcp/mcp_server.hpp"
#include "assets/asset_paths.hpp"
#include "scene/scene_save_service.hpp"
#include "scene/world_space_form.hpp"
#include "assets/asset_manager.hpp"
#include "assets/editor_asset.hpp"
#include "assets/prepared_asset.hpp"
#include "assets/prepared_status.hpp"
#include "assets/prepared_keys.hpp"
#include "assets/scene_export.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "erhe_asset_store/item_kind.hpp"

#include <simdjson.h>
#include "editor_item_bits.hpp"
#include "mcp/mcp_server_shared.hpp"
#include "json_read.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_rendering.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "graphics/thumbnails.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "level/kit_piece.hpp"
#include "level/kit_shape_edits.hpp"
#include "level/level_kits.hpp"
#include "operations/operation_stack.hpp"
#include "operations/sequence_edit_operation.hpp"
#include "operations/scene_open_operation.hpp"
#include "parsers/gltf.hpp"
#include "parsers/usd.hpp"
#include "parsers/gltf_extensions_export.hpp"
#include "parsers/physics_export.hpp"
#include "prefabs/prefab_library.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"
#include "scene/scene_id_capture.hpp"
#include "scene/scene_image_capture.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_render_state.hpp"
#include "tools/clipboard.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/selection_tool.hpp"
#if defined(ERHE_XR_LIBRARY_OPENXR)
#include "xr/headset_view.hpp"
#endif

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_gltf/gltf.hpp"
#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/gpu_timer.hpp"
#include "erhe_graphics/image_writer.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_item/hierarchy.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_property/property_string.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene_renderer/draw_list_scene.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene_renderer/shader_key.hpp"
#if defined(ERHE_USD_LIBRARY_LIGHTUSD)
#include "erhe_usd/usd.hpp"
#endif

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <limits>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <system_error>
#include <vector>

namespace editor {

using namespace mcp_server_detail;

namespace {

[[nodiscard]] auto find_scene_root_shared(App_context& context, Scene_root* scene_root) -> std::shared_ptr<Scene_root>
{
    if ((scene_root == nullptr) || (context.app_scenes == nullptr)) {
        return {};
    }
    for (const std::shared_ptr<Scene_root>& candidate : context.app_scenes->get_scene_roots()) {
        if (candidate.get() == scene_root) {
            return candidate;
        }
    }
    return {};
}

[[nodiscard]] auto make_save_report_json(const Gltf_scene_save_report& report) -> json
{
    json skip_reasons = json::object();
    for (const auto& [reason, count] : report.prepared.skip_reasons) {
        skip_reasons[reason] = count;
    }
    json result = {
        {"export_ms", report.export_ms},
        {"prepared", {
            {"prepared_count",               report.prepared.prepared_count},
            {"retained_count",               report.prepared.retained_count},
            {"skipped_count",                report.prepared.skipped_count},
            {"skip_reasons",                 skip_reasons},
            {"bvh_reused_count",             report.prepared.bvh_reused_count},
            {"bvh_rebuilt_count",            report.prepared.bvh_rebuilt_count},
            {"bvh_stored_count",             report.prepared.bvh_stored_count},
            {"bvh_none_count",               report.prepared.bvh_none_count},
            {"dropped_degenerate_triangles", report.prepared.dropped_degenerate_triangles},
            {"preparation_ms",               report.prepared.preparation_ms},
            {"gpu_vertex_stream_count",      report.prepared.gpu_vertex_stream_count},
            {"gpu_vertex_stream_skipped",    report.prepared.gpu_vertex_stream_skipped},
            {"gpu_vertex_stream_ms",         report.prepared.gpu_vertex_stream_ms},
            {"lod_stored_count",             report.prepared.lod_stored_count},
            {"lod_generated_count",          report.prepared.lod_generated_count},
            {"lod_none_count",               report.prepared.lod_none_count},
            {"lod_ms",                       report.prepared.lod_ms},
            {"world_bake_mesh_count",        report.prepared.world_bake_mesh_count},
            {"world_bake_placeholder_count", report.prepared.world_bake_placeholder_count},
            {"world_bake_primitive_count",   report.prepared.world_bake_primitive_count},
            {"world_bake_failed_count",      report.prepared.world_bake_failed_count}
        }},
        {"sources", {
            {"overwrote_sources",        report.overwrote_sources},
            {"rebound_primitive_count",  report.rebound_primitive_count},
            {"detached_primitive_count", report.detached_primitive_count},
            {"rebound_image_count",      report.rebound_image_count}
        }},
        {"terrain_store", {
            {"outcome",              c_str(report.terrain_store.outcome)},
            {"reason",               report.terrain_store.reason},
            {"container",            report.terrain_store.container_name},
            {"terrain_count",        report.terrain_store.terrain_count},
            {"written_region_count", report.terrain_store.written_region_count},
            {"written_surface_count", report.terrain_store.written_surface_count},
            {"written_walkability_count", report.terrain_store.written_walkability_count},
            {"written_color_count", report.terrain_store.written_color_count},
            {"written_texcoord_count", report.terrain_store.written_texcoord_count},
            {"removed_item_count",   report.terrain_store.removed_item_count},
            {"incomplete_terrains",  report.terrain_store.incomplete_terrains},
            {"not_read_at_open",     report.terrain_store.not_read_at_open}
        }}
    };
    return result;
}

// The counts of an Export into the store (doc/editor/prepared_assets.md "Export").
[[nodiscard]] auto make_export_report_json(const Scene_export_report& report) -> json
{
    json counts = json::object();
    for (const auto& [kind, kind_counts] : report.counts) {
        counts[erhe::asset_store::c_str(kind)] = {
            {"made",    kind_counts.made},
            {"present", kind_counts.present},
            {"written", kind_counts.written}
        };
    }
    // The navigation stage (doc/editor/navigation.md "Export"): its item is the editor asset's, so the prepared asset gets none.
    const Export_navigation_report& navigation = report.navigation;
    if (navigation.result != Export_navigation_result::none) {
        counts["navigation_mesh"] = {
            {"made",    (navigation.result == Export_navigation_result::made)    ? 1 : 0},
            {"present", (navigation.result == Export_navigation_result::present) ? 1 : 0},
            {"written", 0},
            {"skipped", (navigation.result == Export_navigation_result::skipped) ? 1 : 0}
        };
    }
    json files = json::array();
    for (const Scene_export_file_report& file : report.files) {
        json file_counts = json::object();
        for (const auto& [kind, kind_counts] : file.counts) {
            file_counts[erhe::asset_store::c_str(kind)] = {{"made", kind_counts.made}, {"present", kind_counts.present}};
        }
        files.push_back({
            {"source",       file.source_path.string()},
            {"editor_asset", file.editor_asset_path.string()},
            {"role",         c_str(file.role)},
            {"depth",        file.depth},
            {"location",     file.location},
            {"counts",       file_counts}
        });
    }
    json result = json{
        {"export", {
            {"files",                  files},
            {"target",                 report.target},
            {"editor_asset",           report.editor_asset_path.string()},
            {"prepared_asset",         report.prepared_asset_path.string()},
            {"scene_key",              report.scene_key},
            {"counts",                 counts},
            {"inline_primitive_count", report.inline_primitive_count},
            {"inline_image_count",     report.inline_image_count},
            {"world_mesh_node_count",  report.world_mesh_node_count},
            {"world_form_mesh_count",  report.world_form_mesh_count},
            {"prepared_item_count",    report.prepared_item_count},
            {"prepared_asset_bytes",   report.prepared_asset_bytes},
            {"ensure_ms",              report.ensure_ms},
            {"scene_ms",               report.scene_ms},
            {"copy_ms",                report.copy_ms},
            {"pvs_ms",                 report.pvs_ms},
            {"pvs_cell_count",         report.pvs_cell_count}
        }}
    };
    if ((navigation.result == Export_navigation_result::made) || (navigation.result == Export_navigation_result::present)) {
        json& fields = result["export"];
        fields["navigation_ms"]                      = navigation.navigation_ms;
        fields["navigation_polygon_count"]           = navigation.polygon_count;
        fields["navigation_reachable_polygon_count"] = navigation.reachable_polygon_count;
        fields["navigation_total_area"]              = navigation.total_area;
        fields["navigation_reachable_area"]          = navigation.reachable_area;
        if (!navigation.item_key.empty()) {
            fields["navigation_item"] = {{"key", navigation.item_key}, {"made", navigation.item_made}};
        }
    }
    return result;
}

// A status job's report (doc/editor/prepared_assets.md "Status").
[[nodiscard]] auto make_prepared_status_json(const Prepared_status_report& status) -> json
{
    json kinds = json::object();
    for (const auto& [kind, kind_status] : status.kinds) {
        kinds[erhe::asset_store::c_str(kind)] = {
            {"present",            kind_status.present},
            {"missing",            kind_status.missing},
            {"stored_count",       kind_status.stored_count},
            {"stored_bytes",       kind_status.stored_bytes},
            {"unreferenced_count", kind_status.unreferenced_count},
            {"unreferenced_bytes", kind_status.unreferenced_bytes}
        };
    }
    json files = json::array();
    for (const Prepared_file_status& file : status.files) {
        files.push_back({
            {"source",             file.source_path.string()},
            {"editor_asset",       file.editor_asset_path.string()},
            {"role",               file.role},
            {"depth",              file.depth},
            {"location",           file.location},
            {"editor_asset_bytes", file.editor_asset_bytes}
        });
    }
    return json{
        {"files",                  files},
        {"scene_name",             status.scene_name},
        {"target",                 status.target},
        {"editor_asset",           status.editor_asset_path.string()},
        {"editor_asset_bytes",     status.editor_asset_bytes},
        {"prepared_asset",         status.prepared_asset_path.string()},
        {"prepared_asset_exists",  status.prepared_asset_exists},
        {"prepared_asset_bytes",   status.prepared_asset_bytes},
        {"prepared_item_count",    status.prepared_item_count},
        {"scene_key",              status.scene_key},
        {"prepared_scene_key",     status.prepared_scene_key},
        {"matches",                status.matches},
        {"mismatch",               status.mismatch},
        {"kinds",                  kinds},
        {"inline_primitive_count", status.inline_primitive_count},
        {"asked_key_count",        status.asked_key_count},
        {"computed_hash_count",    status.computed_hash_count},
        {"drop",                   c_str(status.drop)},
        {"dropped_count",          status.dropped_count},
        {"bytes_before_drop",      status.bytes_before_drop},
        {"compute_ms",             status.compute_ms}
    };
}


// A prepared asset's format check before its open is queued (doc/editor/prepared_assets.md
// "Format stamps"), with its notices; the queued load takes the result and does not check again.
[[nodiscard]] auto check_prepared_load(const App_context& context, const std::filesystem::path& path, json& out_notices) -> std::shared_ptr<Prepared_open>
{
    std::shared_ptr<Prepared_open> check = std::make_shared<Prepared_open>(resolve_prepared_open(path, get_prepared_build_formats(context)));
    out_notices = json::array();
    for (const std::string& notice : check->format_check.notices) {
        out_notices.push_back(notice);
    }
    return check;
}

} // anonymous namespace

// save_scene / prepare_scene / save_scene_for_quest queue the save and return the job at
// once (state "pending"); Scene_save_service runs it, and get_save_status
// reports its progress and result (doc/agents/mcp_server_usage.md "Saving
// scenes").
auto Mcp_server::queue_prepare(const json& args, const Prepare_target target, const char* const tool) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::string path_str   = args.value("path", "");
    const std::shared_ptr<Scene_root> scene_root = find_scene_root_shared(m_context, find_scene(scene_name));
    if (!scene_root) {
        return make_error_content("Scene not found: " + scene_name);
    }
    // The scene's export settings are the only settings input (R7.2, R12.4).
    for (const char* const removed : {"export_settings", "texture_supercompression"}) {
        if (args.contains(removed)) {
            return make_error_content(fmt::format(
                "{}: '{}' is not an argument - Export reads the scene's export settings; change them with set_scene_settings before the call",
                tool, removed
            ));
        }
    }
    // The store is the only prepared format (R12.1): the gltf / store choice is gone.
    if (args.contains("container")) {
        return make_error_content(fmt::format("{}: 'container' is not an argument - an Export always writes the editor asset and the prepared asset", tool));
    }
    const std::string refusal = get_export_refusal(*scene_root, "Export");
    if (!refusal.empty()) {
        return make_error_content(fmt::format("{}: {}", tool, refusal));
    }
    // Empty: <source stem>.<target>.erhe_prepared beside the source file.
    std::filesystem::path path;
    if (!path_str.empty()) {
        path = std::filesystem::path{path_str};
        if (path.extension() != std::filesystem::path{".erhe_prepared"}) {
            path = std::filesystem::path{path.string() + ".erhe_prepared"};
        }
    }
    return make_json_content(queue_save(Scene_save_job::store, tool, scene_root, path, Scene_save_source_binding::keep, target)).dump();
}

auto Mcp_server::queue_prepared_status(const json& args, const Prepared_drop drop, const char* const tool) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::shared_ptr<Scene_root> scene_root = find_scene_root_shared(m_context, find_scene(scene_name));
    if (!scene_root) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::string target_name = args.value("target", std::string{"pc"});
    if ((target_name != "pc") && (target_name != "quest")) {
        return make_error_content(fmt::format("{}: target must be \"pc\" or \"quest\"", tool));
    }
    const Prepare_target target = (target_name == "pc") ? Prepare_target::pc : Prepare_target::quest;
    const std::string refusal = get_export_refusal(*scene_root, "Status");
    if (!refusal.empty()) {
        return make_error_content(fmt::format("{}: {}", tool, refusal));
    }
    std::filesystem::path path;
    const std::string path_str = args.value("path", "");
    if (!path_str.empty()) {
        path = std::filesystem::path{path_str};
        if (path.extension() != std::filesystem::path{".erhe_prepared"}) {
            path = std::filesystem::path{path.string() + ".erhe_prepared"};
        }
    }
    const std::filesystem::path shown_path = path.empty() ? get_default_prepared_asset_path(scene_root->get_source_path(), target_name) : path;
    json job;
    {
        std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
        const std::uint64_t job_id = m_next_save_job_id++;
        job = json{
            {"job_id",     job_id},
            {"tool",       tool},
            {"scene_name", scene_root->get_name()},
            {"path",       shown_path.string()},
            {"format",     "store"},
            {"drop",       c_str(drop)},
            {"state",      "pending"},
            {"saved",      false}
        };
        m_save_jobs.push_back(job);
        while (m_save_jobs.size() > k_max_save_jobs) {
            m_save_jobs.pop_front();
        }
    }
    const std::uint64_t job_id = job["job_id"].get<std::uint64_t>();
    scene_root->get_prepared_keys().set_target(target_name, path);
    const std::uint64_t request_id = request_prepared_status(
        m_context, scene_root, target, path, drop,
        [this, job_id](const std::shared_ptr<const Scene_export>& running_export) {
            update_save_job(job_id, json{{"state", "running"}});
            if (running_export) {
                std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
                m_running_exports[job_id] = running_export;
            }
        },
        [this, job_id](const Scene_save_result& result) {
            std::shared_ptr<const Scene_export> finished_export; // released outside the lock
            {
                std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
                const auto running_export = m_running_exports.find(job_id);
                if (running_export != m_running_exports.end()) {
                    finished_export = std::move(running_export->second);
                    m_running_exports.erase(running_export);
                }
            }
            if (!result.saved || !result.status_report.has_value()) {
                update_save_job(job_id, json{{"state", "failed"}, {"cancelled", result.cancelled}, {"save_ms", result.save_ms}, {"error", result.error}});
                log_mcp->warn("MCP server: status job {} failed: {}", job_id, result.error);
                return;
            }
            update_save_job(job_id, json{
                {"state",           "done"},
                {"saved",           true},
                {"save_ms",         result.save_ms},
                {"prepared_status", make_prepared_status_json(result.status_report.value())}
            });
            log_mcp->info("MCP server: status job {} done in {:.1f} ms", job_id, result.save_ms);
        }
    );
    set_save_request_id(job_id, request_id);
    log_mcp->info("MCP server: {} job {} queued for '{}' (drop {})", tool, job_id, scene_root->get_name(), c_str(drop));
    job["message"] = "queued - poll get_save_status {job_id} until state is done or failed";
    return make_json_content(job).dump();
}

// Bake World-Space Meshes (doc/editor/world_space_bake.md): a job reported like an Export.
auto Mcp_server::action_bake_world_space_meshes(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::shared_ptr<Scene_root> scene_root = find_scene_root_shared(m_context, find_scene(scene_name));
    if (!scene_root) {
        return make_error_content("Scene not found: " + scene_name);
    }
    if (args.contains("export_settings")) {
        return make_error_content("bake_world_space_meshes: 'export_settings' is not an argument - the bake reads the scene's export settings; change them with set_scene_settings before the call");
    }
    const std::string refusal = get_export_refusal(*scene_root, get_export_action(Scene_export_mode::bake_world_meshes));
    if (!refusal.empty()) {
        return make_error_content("bake_world_space_meshes: " + refusal);
    }
    json job;
    {
        std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
        const std::uint64_t job_id = m_next_save_job_id++;
        job = json{
            {"job_id",     job_id},
            {"tool",       "bake_world_space_meshes"},
            {"scene_name", scene_root->get_name()},
            {"path",       get_default_editor_asset_path(scene_root->get_source_path()).string()},
            {"format",     "store"},
            {"state",      "pending"},
            {"saved",      false}
        };
        m_save_jobs.push_back(job);
        while (m_save_jobs.size() > k_max_save_jobs) {
            m_save_jobs.pop_front();
        }
    }
    const std::uint64_t job_id = job["job_id"].get<std::uint64_t>();
    const std::uint64_t request_id = request_world_space_bake(
        m_context, scene_root,
        [this, job_id](const std::shared_ptr<const Scene_export>& running_export) {
            update_save_job(job_id, json{{"state", "running"}});
            if (running_export) {
                std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
                m_running_exports[job_id] = running_export;
            }
        },
        [this, job_id](const Scene_save_result& result) {
            std::shared_ptr<const Scene_export> finished_export; // released outside the lock
            {
                std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
                const auto running_export = m_running_exports.find(job_id);
                if (running_export != m_running_exports.end()) {
                    finished_export = std::move(running_export->second);
                    m_running_exports.erase(running_export);
                }
            }
            if (!result.saved || !result.export_report.has_value()) {
                update_save_job(job_id, json{{"state", "failed"}, {"cancelled", result.cancelled}, {"save_ms", result.save_ms}, {"error", result.error}});
                log_mcp->warn("MCP server: bake job {} failed: {}", job_id, result.error);
                return;
            }
            json fields = make_export_report_json(result.export_report.value());
            fields["state"]   = "done";
            fields["saved"]   = true;
            fields["save_ms"] = result.save_ms;
            update_save_job(job_id, fields);
            log_mcp->info("MCP server: bake job {} done in {:.1f} ms", job_id, result.save_ms);
        }
    );
    set_save_request_id(job_id, request_id);
    log_mcp->info("MCP server: bake_world_space_meshes job {} queued for '{}'", job_id, scene_root->get_name());
    job["message"] = "queued - poll get_save_status {job_id} until state is done or failed";
    return make_json_content(job).dump();
}

auto Mcp_server::query_world_space_meshes(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const World_space_form_status status = scene_root->get_world_space_form().get_status();
    return make_json_content(json{
        {"scene_name",       scene_root->get_name()},
        {"baked",            status.baked},
        {"admitted_count",   status.admitted_count},
        {"valid_count",      status.valid_count},
        {"missing_count",    status.missing_count},
        {"scene_changed",    status.scene_changed},
        {"settings_changed", status.settings_changed},
        {"available",        status.is_available()}
    }).dump();
}

// The status Prepared_keys keeps (doc/editor/prepared_assets.md "Status"); answered at once, update / refresh request a check.
auto Mcp_server::action_get_prepared_status(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::shared_ptr<Scene_root> scene_root = find_scene_root_shared(m_context, find_scene(scene_name));
    if (!scene_root) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::string target_name = args.value("target", std::string{"pc"});
    if ((target_name != "pc") && (target_name != "quest")) {
        return make_error_content("get_prepared_status: target must be \"pc\" or \"quest\"");
    }
    const std::string refusal = get_export_refusal(*scene_root, "Status");
    if (!refusal.empty()) {
        return make_error_content(fmt::format("get_prepared_status: {}", refusal));
    }
    std::filesystem::path path;
    const std::string path_str = args.value("path", "");
    if (!path_str.empty()) {
        path = std::filesystem::path{path_str};
        if (path.extension() != std::filesystem::path{".erhe_prepared"}) {
            path = std::filesystem::path{path.string() + ".erhe_prepared"};
        }
    }
    Prepared_keys& keys = scene_root->get_prepared_keys();
    keys.set_target(target_name, path);
    const std::string play_refusal = m_context.operation_stack->get_play_refusal("Status");
    if (args.value("refresh", false) && !play_refusal.empty()) {
        return make_error_content(fmt::format("get_prepared_status: {}", play_refusal));
    }
    if (args.value("refresh", false)) {
        refresh_prepared_status(m_context, *scene_root);
    } else if (args.value("update", false)) {
        keys.request_update();
    }
    const bool pending = scene_root->is_prepared_status_pending();
    json reply{
        {"scene_name", scene_root->get_name()},
        {"target",     target_name},
        {"pending",    pending},
        {"stale",      scene_root->is_prepared_status_stale()},
        {"error",      keys.get_error()}
    };
    const std::shared_ptr<const Prepared_status_report>& status = keys.get_status();
    if (!pending && status) {
        reply["prepared_status"] = make_prepared_status_json(*status);
    }
    return make_json_content(reply).dump();
}

auto Mcp_server::action_drop_prepared_items(const json& args) -> std::string
{
    Prepared_drop drop{Prepared_drop::none};
    if (!prepared_drop_from_string(args.value("drop", ""), drop) || (drop == Prepared_drop::none)) {
        return make_error_content("drop_prepared_items: drop must be \"unreferenced\", \"target\", \"all\" or \"prepared_asset\"");
    }
    return queue_prepared_status(args, drop, "drop_prepared_items");
}

auto Mcp_server::action_save_scene_for_quest(const json& args) -> std::string
{
    return queue_prepare(args, Prepare_target::quest, "save_scene_for_quest");
}

auto Mcp_server::action_prepare_scene(const json& args) -> std::string
{
    const std::string target = args.value("target", "");
    if ((target != "quest") && (target != "pc")) {
        return make_error_content("prepare_scene: target must be \"quest\" or \"pc\"");
    }
    return queue_prepare(args, (target == "pc") ? Prepare_target::pc : Prepare_target::quest, "prepare_scene");
}

auto Mcp_server::action_save_scene(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::string path_str   = args.value("path", "");
    const std::shared_ptr<Scene_root> scene_root = find_scene_root_shared(m_context, find_scene(scene_name));
    if (!scene_root) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::string refusal = get_prepared_run_refusal(*scene_root, "Save");
    if (!refusal.empty()) {
        return make_error_content("save_scene: " + refusal);
    }
    // Save follows the scene's own format, the way File > Save Scene does
    // (doc/erhe/usd_compatibility_design.md E1): a USD-backed scene writes a USDA
    // layer, every other scene writes a single erhe-authored glTF file
    // (doc/editor/gltf_scene_roundtrip.md phase 4). Without 'path' the scene
    // saves to its own source file when it was opened/loaded from one, else
    // to res/editor/scenes/<scene name> with the format's extension. An
    // explicit path is normalized to carry an extension of the scene's
    // format (.glb appended when missing; .gltf selects the text form,
    // .usda / .usd / .usdc / .usdz are honored for a USD scene).
    const bool usd = (scene_root->get_source_format() == Scene_source_format::usd);
    std::filesystem::path path;
    if (path_str.empty()) {
        path = resolve_scene_save_path(*scene_root);
    } else {
        path = erhe::file::get_user_path(path_str);
        if (usd) {
            if (!editor::is_usd_file_extension(path)) {
                path = std::filesystem::path{path.string() + ".usda"};
            }
        } else if (
            (path.extension() != std::filesystem::path{".glb"}) &&
            (path.extension() != std::filesystem::path{".gltf"})
        ) {
            path = std::filesystem::path{path.string() + ".glb"};
        }
    }
    // set_as_source gives the save "Save As" semantics: once the save
    // succeeds, the scene (and its R5.3 container record, which follows
    // set_source_path) lives in this file. Without it an explicit-path save
    // is an export that leaves the scene's source binding untouched; a
    // path-less first save writes back like File > Save Scene always has.
    const bool set_as_source = args.value("set_as_source", false);
    const Scene_save_source_binding source_binding = (set_as_source || (path_str.empty() && (scene_root->get_source_path() != path)))
        ? Scene_save_source_binding::set_source
        : Scene_save_source_binding::keep;
    return make_json_content(queue_save(Scene_save_job::save_scene, "save_scene", scene_root, path, source_binding)).dump();
}

auto Mcp_server::queue_save(
    const Scene_save_job                  save_job,
    const char* const                     tool,
    const std::shared_ptr<Scene_root>&    scene_root,
    const std::filesystem::path&          path,
    const Scene_save_source_binding       source_binding,
    const Prepare_target                  target
) -> json
{
    const bool        store  = (save_job == Scene_save_job::store);
    const char* const format = store ? "store" : c_str(scene_root->get_source_format());
    json job;
    {
        std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
        const std::uint64_t job_id = m_next_save_job_id++;
        job = json{
            {"job_id",     job_id},
            {"tool",       tool},
            {"scene_name", scene_root->get_name()},
            {"path",       path.string()},
            {"format",     format},
            {"state",      "pending"},
            {"saved",      false}
        };
        m_save_jobs.push_back(job);
        while (m_save_jobs.size() > k_max_save_jobs) {
            m_save_jobs.pop_front();
        }
    }
    const std::uint64_t job_id = job["job_id"].get<std::uint64_t>();
    const std::uint64_t request_id = m_context.scene_save_service->request(
        Scene_save_request{
            .scene_root     = scene_root,
            .path           = path,
            .job            = save_job,
            .source_binding = source_binding,
            .target         = target,
            // An Export's navigation stage starts with a service job; the Scene_export follows it.
            .on_started     = [this, job_id](const std::shared_ptr<const Scene_export>& running_export) {
                update_save_job(job_id, json{{"state", "running"}});
                const std::shared_ptr<const Scene_service_job> running_service_job = running_export
                    ? std::shared_ptr<const Scene_service_job>{}
                    : m_context.scene_save_service->get_running_service_job();
                std::shared_ptr<const Scene_service_job> finished_service_job; // released outside the lock
                std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
                if (running_export) {
                    m_running_exports[job_id] = running_export;
                    const auto service_job = m_running_service_jobs.find(job_id);
                    if (service_job != m_running_service_jobs.end()) {
                        finished_service_job = std::move(service_job->second);
                        m_running_service_jobs.erase(service_job);
                    }
                } else if (running_service_job) {
                    m_running_service_jobs[job_id] = running_service_job;
                }
            },
            .on_finished    = [this, job_id, path](const Scene_save_result& result) {
                std::shared_ptr<const Scene_export>      finished_export;      // released outside the lock
                std::shared_ptr<const Scene_service_job> finished_service_job;
                {
                    std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
                    const auto running_export = m_running_exports.find(job_id);
                    if (running_export != m_running_exports.end()) {
                        finished_export = std::move(running_export->second);
                        m_running_exports.erase(running_export);
                    }
                    const auto running_service_job = m_running_service_jobs.find(job_id);
                    if (running_service_job != m_running_service_jobs.end()) {
                        finished_service_job = std::move(running_service_job->second);
                        m_running_service_jobs.erase(running_service_job);
                    }
                }
                if (!result.saved) {
                    update_save_job(job_id, json{{"state", "failed"}, {"cancelled", result.cancelled}, {"save_ms", result.save_ms}, {"error", result.error}});
                    log_mcp->warn("MCP server: save job {} failed: {}", job_id, result.error);
                    return;
                }
                if (result.export_report.has_value()) {
                    json fields = make_export_report_json(result.export_report.value());
                    fields["state"]      = "done";
                    fields["saved"]      = true;
                    fields["save_ms"]    = result.save_ms;
                    fields["path"]       = result.export_report->prepared_asset_path.string();
                    fields["file_bytes"] = result.file_bytes;
                    if (!result.warning.empty()) {
                        fields["warning"] = result.warning;
                    }
                    update_save_job(job_id, fields);
                    log_mcp->info("MCP server: export job {} done: '{}' in {:.1f} ms", job_id, result.export_report->prepared_asset_path.string(), result.save_ms);
                    return;
                }
                std::error_code error_code;
                const std::uintmax_t file_size  = std::filesystem::file_size(path, error_code);
                const std::uintmax_t file_bytes = error_code ? std::uintmax_t{0} : file_size;
                json fields = {
                    {"state",      "done"},
                    {"saved",      true},
                    {"save_ms",    result.save_ms},
                    {"file_bytes", file_bytes}
                };
                if (!result.warning.empty()) {
                    fields["warning"] = result.warning;
                }
                if (!result.unsaved_edits.empty()) {
                    fields["unsaved_edits"] = result.unsaved_edits;
                }
                if (!result.lost_content.empty()) {
                    fields["lost_content"] = result.lost_content;
                }
                if (!result.usd) {
                    const json report_json = make_save_report_json(result.report);
                    for (const auto& [key, value] : report_json.items()) {
                        fields[key] = value;
                    }
                }
                update_save_job(job_id, fields);
                log_mcp->info("MCP server: save job {} done: '{}' {} bytes in {:.1f} ms", job_id, path.string(), file_bytes, result.save_ms);
            }
        }
    );
    set_save_request_id(job_id, request_id);
    log_mcp->info("MCP server: {} job {} queued for '{}' -> '{}'", tool, job_id, scene_root->get_name(), path.string());
    job["message"] = "queued - poll get_save_status {job_id} until state is done or failed";
    return job;
}

void Mcp_server::set_save_request_id(const std::uint64_t job_id, const std::uint64_t request_id)
{
    std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
    m_save_request_ids[job_id] = request_id;
    const std::uint64_t oldest_job_id = m_save_jobs.empty() ? job_id : m_save_jobs.front().value("job_id", job_id);
    m_save_request_ids.erase(m_save_request_ids.begin(), m_save_request_ids.lower_bound(oldest_job_id));
}

// doc/editor/scene_serialization.md "Cancelling"; get_save_status reports when the job has ended.
auto Mcp_server::action_cancel_save(const json& args) -> std::string
{
    if (!args.contains("job_id") || !args["job_id"].is_number_unsigned()) {
        return make_error_content("cancel_save: missing required 'job_id'");
    }
    const std::uint64_t job_id = to_integer<std::uint64_t>(args["job_id"], "job_id");
    const std::map<std::uint64_t, std::uint64_t>::const_iterator i = m_save_request_ids.find(job_id);
    if (i == m_save_request_ids.end()) {
        return make_error_content(fmt::format("cancel_save: unknown save job {}", job_id));
    }
    const std::string refusal = m_context.scene_save_service->cancel(i->second);
    if (!refusal.empty()) {
        return make_error_content(fmt::format("cancel_save: job {}: {}", job_id, refusal));
    }
    return make_json_content(json{{"job_id", job_id}, {"cancel_requested", true}}).dump();
}

void Mcp_server::update_save_job(const std::uint64_t job_id, const json& fields)
{
    std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
    for (json& job : m_save_jobs) {
        if (job.value("job_id", std::uint64_t{0}) == job_id) {
            for (const auto& [key, value] : fields.items()) {
                job[key] = value;
            }
            return;
        }
    }
}

auto Mcp_server::query_save_status(const json& args) -> std::string
{
    std::lock_guard<std::mutex> lock{m_save_jobs_mutex};
    if (args.contains("job_id")) {
        const std::uint64_t job_id = get_integer(args, "job_id", std::uint64_t{0});
        for (const json& job : m_save_jobs) {
            if (job.value("job_id", std::uint64_t{0}) == job_id) {
                const auto running_export = m_running_exports.find(job_id);
                const auto running_service_job = m_running_service_jobs.find(job_id);
                if ((running_export == m_running_exports.end()) && (running_service_job == m_running_service_jobs.end())) {
                    return make_json_content(job).dump();
                }
                const Scene_export_progress_state progress = (running_export != m_running_exports.end())
                    ? get_scene_export_progress(*running_export->second)
                    : running_service_job->second->get_progress();
                json running_job = job;
                running_job["progress"] = json{{"stage", c_str(progress.stage)}, {"done", progress.done}, {"total", progress.total}};
                return make_json_content(running_job).dump();
            }
        }
        return make_error_content(
            "Unknown save job " + std::to_string(job_id) + " (the most recent " + std::to_string(k_max_save_jobs) + " jobs are kept)"
        );
    }
    json jobs = json::array();
    for (const json& job : m_save_jobs) {
        jobs.push_back(job);
    }
    return make_json_content(json{{"jobs", jobs}}).dump();
}

auto Mcp_server::action_close_scene(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    // Same path as the Scene row's Close context menu entry: the close is
    // queued to the message bus and runs on a following frame. A scene whose
    // close is already pending is refused here, at the request.
    if (!sr->request_close(*m_context.app_message_bus)) {
        json r = make_text_content("Scene close already pending: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    return make_json_content({
        {"queued",     true},
        {"scene_name", sr->get_name()}
    }).dump();
}

// set_headset_scene - homes the global tools (Hud, Hotbar, OpenXR headset)
// in the named scene, so the headset shows it (doc/editor/tools.md "Headset
// scene"). Same path as the headset's scene combo: a Home_tools_message,
// handled from the message bus pump on a following frame.
auto Mcp_server::action_set_headset_scene(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    m_context.app_message_bus->home_tools.queue_message(
        Home_tools_message{
            .scene_root = std::dynamic_pointer_cast<Scene_root>(sr->shared_from_this())
        }
    );
    return make_json_content({
        {"queued",     true},
        {"scene_name", sr->get_name()}
    }).dump();
}

auto Mcp_server::action_set_headlamp(const json& args) -> std::string
{
    // The MCP counterpart of the Scene Control window's headset headlamp button.
#if defined(ERHE_XR_LIBRARY_OPENXR)
    if (!m_context.OpenXR || (m_context.headset_view == nullptr)) {
        return make_error_content("set_headlamp: no OpenXR headset");
    }
    Headlamp& headlamp = m_context.headset_view->get_headlamp();
    if (args.contains("enabled")) {
        const json& value = args["enabled"];
        if (!value.is_boolean()) {
            return make_error_content("set_headlamp: 'enabled' must be a boolean");
        }
        if (value.get<bool>()) {
            headlamp.enable();
        } else {
            headlamp.disable();
        }
    }
    return make_json_content(json{
        {"enabled",     headlamp.is_enabled()},
        {"cast_shadow", headlamp.get_cast_shadow()}
    }).dump();
#else
    static_cast<void>(args);
    return make_error_content("set_headlamp: no OpenXR headset");
#endif
}

auto Mcp_server::make_reset_result() -> std::string
{
    json result = m_reset_counts;
    result["reset"]       = true;
    result["scenes_open"] = 0;
    return make_json_content(result).dump();
}

auto Mcp_server::action_reset_editor_state(const json& args) -> std::string
{
    static_cast<void>(args);

    // Second and later passes: the scene closes queued below run from the
    // message bus pump, one frame per pass; keep deferring until every scene
    // is gone. The get_request_timeout() expiry check bounds the wait.
    if (m_reset_pending) {
        if ((m_context.app_scenes != nullptr) && !m_context.app_scenes->get_scene_roots().empty()) {
            m_defer_current_request = true;
            return {};
        }
        m_reset_pending = false;
        log_mcp->info("MCP server: reset_editor_state - every scene closed");
        return make_reset_result();
    }

    // Transient editor state first, so nothing below keeps content of the
    // closing scenes alive (the scene-close leak watchdog would report it).
    if (m_context.selection != nullptr) {
        m_context.selection->clear_selection();
        // The active item lives beside the selection and survives a plain
        // clear, so it is forgotten explicitly (doc/editor/active_item.md D2).
        m_context.selection->set_active_item({});
    }
    if (m_context.mesh_component_selection != nullptr) {
        m_context.mesh_component_selection->clear_all();
        m_context.mesh_component_selection->set_mode(Mesh_component_mode::object);
    }
    if (m_context.clipboard != nullptr) {
        m_context.clipboard->clear();
    }
    // Undo / redo stacks and the not-yet-executed operation queue: every
    // recorded operation holds shared_ptrs to scene content, and a queued one
    // would execute into a scene that is being closed.
    std::size_t history_dropped = 0;
    std::size_t queued_dropped  = 0;
    if (m_context.operation_stack != nullptr) {
        history_dropped =
            m_context.operation_stack->get_undo_stack().size() +
            m_context.operation_stack->get_redo_stack().size();
        queued_dropped = m_context.operation_stack->discard_queued();
        m_context.operation_stack->clear_history();
    }
    m_shader_debug_stack.clear();
    if (m_context.asset_manager != nullptr) {
        m_context.asset_manager->clear_failed_loads();
    }
    // Thumbnail slots: pending render callbacks own the item they would
    // render, and a slot keeps showing its last image for a reused id.
    if (m_context.thumbnails != nullptr) {
        m_context.thumbnails->flush();
    }

    // Windows: back to the visibility the editor started with. Docking is
    // left alone - the layout is not test state.
    int windows_shown  = 0;
    int windows_hidden = 0;
    if (m_context.imgui_windows != nullptr) {
        for (erhe::imgui::Imgui_window* window : m_context.imgui_windows->get_windows()) {
            if (window == nullptr) {
                continue;
            }
            const bool startup_visible = window->is_visible_at_start();
            if (startup_visible == window->is_window_visible()) {
                continue;
            }
            if (startup_visible) {
                window->show_window();
                ++windows_shown;
            } else {
                window->hide_window();
                ++windows_hidden;
            }
        }
    }

    // Scenes: request the close of every one (the Close context menu path,
    // see action_close_scene) and defer this request until they are gone. A
    // scene whose close is already pending (an earlier close_scene call)
    // closes from that request; it is still waited for below.
    int scenes_closing = 0;
    if ((m_context.app_scenes != nullptr) && (m_context.app_message_bus != nullptr)) {
        for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
            if (scene_root->is_close_requested() || scene_root->request_close(*m_context.app_message_bus)) {
                ++scenes_closing;
            }
        }
    }
    log_mcp->info(
        "MCP server: reset_editor_state - closing {} scene(s), {} window(s) shown, {} hidden, {} history + {} queued operation(s) dropped",
        scenes_closing, windows_shown, windows_hidden, history_dropped, queued_dropped
    );
    m_reset_counts = {
        {"scenes_closed",      scenes_closing},
        {"windows_shown",      windows_shown},
        {"windows_hidden",     windows_hidden},
        {"history_dropped",    history_dropped},
        {"queued_ops_dropped", queued_dropped}
    };
    if (scenes_closing > 0) {
        m_reset_pending         = true;
        m_defer_current_request = true;
        return {};
    }
    return make_reset_result();
}

auto Mcp_server::action_create_scene(const json& args) -> std::string
{
    static_cast<void>(args);
    // Same path as the Create > Scene menu command: queue the request so the
    // scene (and its ImGui windows) is built from the message-bus pump on a
    // following frame, outside ImGui window iteration. The new scene name
    // ("Scene N") is assigned there; callers can discover it via list_scenes.
    m_context.app_message_bus->create_scene.queue_message(Create_scene_message{});
    return make_json_content({
        {"queued", true}
    }).dump();
}

auto Mcp_server::action_load_scene(const json& args) -> std::string
{
    const std::string path_str = args.value("path", "");
    if (path_str.empty()) {
        json r = make_text_content("Missing required argument: path");
        r["isError"] = true;
        return r.dump();
    }
    const std::filesystem::path path = erhe::file::get_configuration_path(path_str);
    std::error_code error_code;
    if (!std::filesystem::is_regular_file(path, error_code)) {
        json r = make_text_content("File not found: " + path_str);
        r["isError"] = true;
        return r.dump();
    }
    // Queue the exact File > Load Scene path: the message handler opens an
    // erhe-authored glTF file as a full scene (fresh content library, browser
    // + viewport windows, ERHE_scene state applied; not undoable), a USD file
    // as a USD-backed scene, and routes a foreign glTF to
    // Scene_open_operation. Queued so the window setup runs from the message
    // pump on a following frame, outside ImGui iteration.
    json                           format_notices = json::array();
    std::shared_ptr<Prepared_open> prepared_open;
    std::string                    scene_name     = erhe::file::to_string(path.stem());
    if (is_prepared_asset_path(path)) {
        prepared_open = check_prepared_load(m_context, path, format_notices);
        if (prepared_open->kind == Prepared_open_kind::failed) {
            return make_error_content("load_scene: " + prepared_open->error);
        }
        scene_name = get_prepared_open_scene_name(path, *prepared_open);
    }
    m_context.app_message_bus->load_scene_file.queue_message(
        Load_scene_file_message{
            .path          = path,
            .prepared_open = std::move(prepared_open)
        }
    );
    json reply{
        {"queued",     true},
        {"path",       path_str},
        {"scene_name", scene_name}
    };
    if (!format_notices.empty()) {
        reply["format_notices"] = std::move(format_notices);
    }
    return make_json_content(reply).dump();
}

auto Mcp_server::action_open_scene(const json& args) -> std::string
{
    const std::string path_str = args.value("path", "");
    if (path_str.empty()) {
        json r = make_text_content("Missing required argument: path");
        r["isError"] = true;
        return r.dump();
    }
    const std::filesystem::path path = erhe::file::get_configuration_path(path_str);
    std::error_code error_code;
    if (!std::filesystem::is_regular_file(path, error_code)) {
        json r = make_text_content("File not found: " + path_str);
        r["isError"] = true;
        return r.dump();
    }
    // A USD file and a prepared asset have no undoable open path of their own:
    // they take the route File > Load Scene takes, which builds the USD-backed
    // scene (doc/erhe/usd_compatibility_design.md E1) or opens the prepared
    // asset (doc/editor/prepared_assets.md "Prepared run").
    const bool prepared = is_prepared_asset_path(path);
    if (editor::is_usd_file_extension(path) || prepared) {
        json                           format_notices = json::array();
        std::shared_ptr<Prepared_open> prepared_open;
        std::string                    scene_name     = erhe::file::to_string(path.stem());
        if (prepared) {
            prepared_open = check_prepared_load(m_context, path, format_notices);
            if (prepared_open->kind == Prepared_open_kind::failed) {
                return make_error_content("open_scene: " + prepared_open->error);
            }
            scene_name = get_prepared_open_scene_name(path, *prepared_open);
        }
        m_context.app_message_bus->load_scene_file.queue_message(
            Load_scene_file_message{
                .path          = path,
                .prepared_open = std::move(prepared_open)
            }
        );
        json reply{
            {"queued",     true},
            {"path",       path_str},
            {"scene_name", scene_name},
            {"format",     prepared ? "prepared" : "usd"}
        };
        if (!format_notices.empty()) {
            reply["format_notices"] = std::move(format_notices);
        }
        return make_json_content(reply).dump();
    }
    // Same path as the Asset Browser's "Load" context menu entry: the file is
    // scanned and parsed asynchronously, then a Scene_open_operation (new
    // scene root + content library + browser window + import, all one undo
    // entry) is queued with the prepared parse - an erhe-authored scene
    // included. The scene appears some frames later; discover it via
    // list_scenes.
    queue_open_scene_gltf(m_context, path, Erhe_scene_open::as_foreign_gltf);
    return make_json_content({
        {"queued",     true},
        {"path",       path_str},
        {"scene_name", erhe::file::to_string(path.filename())}
    }).dump();
}

auto Mcp_server::action_export_gltf(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::string path_str   = args.value("path", "");
    const bool        binary     = args.value("binary", true);
    if (path_str.empty()) {
        json r = make_text_content("Missing required argument: path");
        r["isError"] = true;
        return r.dump();
    }
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const std::string refusal = get_prepared_run_refusal(*sr, "glTF export");
    if (!refusal.empty()) {
        return make_error_content("export_gltf: " + refusal);
    }
    const std::string play_refusal = get_scene_play_refusal(*sr, "glTF export");
    if (!play_refusal.empty()) {
        log_mcp->warn("{}", play_refusal);
        return make_error_content("export_gltf: " + play_refusal);
    }
    std::shared_ptr<erhe::scene::Node> root_node = sr->get_scene().get_root_node();
    if (!root_node) {
        json r = make_text_content("Scene has no root node: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const bool editor_state = args.value("editor_state", false);
    if (const std::string warning = m_context.level_kits->get_shape_edits().write_graphs_of_scene(*sr); !warning.empty()) {
        log_mcp->warn("glTF export of scene '{}': {}", sr->get_name(), warning);
    }
    static_cast<void>(save_scene_geometry_group_edits(m_context, *sr)); // logged
    m_context.geometry_graph_window->wait_for_evaluation(*sr); // the file holds the meshes of the edits
    Physics_description_items physics_items;
    const erhe::scene::Physics_description physics_data = build_physics_description(sr->get_scene(), sr->get_content_library().get(), &physics_items);
    // Prefab instances export as glTF 2.1 externalAsset references instead
    // of flattened content; URIs are relativized against the export
    // directory.
    const std::filesystem::path export_path = erhe::file::get_user_path(path_str);
    const std::string self_reference_refusal = m_context.prefab_library->get_self_reference_refusal(*root_node, export_path);
    if (!self_reference_refusal.empty()) {
        return make_error_content(fmt::format("Export of '{}' refused: {}", path_str, self_reference_refusal));
    }
    erhe::gltf::Gltf_export_arguments export_arguments{
        .root_node             = *root_node,
        .binary                = binary,
        .physics_data          = &physics_data,
        .external_assets       = collect_prefab_external_assets(*root_node, export_path.parent_path()),
        .folders               = collect_scene_folders(*sr),
        .image_source_provider = make_gltf_image_source_provider(sr->get_content_library()),
        .animations            = collect_gltf_export_animations(sr->get_content_library()),
        .sequences             = get_sequences(*sr),
        .excluded_item_flag_bits = Editor_item_flags::rendertarget,
        .excluded_item_type_bits = Editor_item_types::joint
    };
    if (editor_state) {
        // Full scene persistence: editor-domain ERHE_* extensions + baked
        // graph-mesh exclusion (doc/editor/gltf_scene_roundtrip.md phase 3).
        // The default export stays plain interchange.
        add_gltf_editor_state(export_arguments, *sr, export_path, physics_items, Gltf_editor_state_scope::scene_file, nullptr);
    }
    const erhe::gltf::Gltf_export_document document = erhe::gltf::export_gltf_document(export_arguments, export_path);
    if (document.empty()) {
        json r = make_text_content(fmt::format("Export of '{}' failed, nothing was written: {}", path_str, document.error));
        r["isError"] = true;
        return r.dump();
    }
    if (!erhe::gltf::write_gltf_document(export_path, document)) {
        json r = make_text_content("Failed to write file: " + path_str);
        r["isError"] = true;
        return r.dump();
    }
    json result{
        {"exported", true},
        {"path",     path_str},
        {"bytes",    document.get_byte_count()}
    };
    if (!document.lost_content.empty()) {
        result["lost_content"] = document.lost_content;
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_import_gltf(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::string path_str   = args.value("path", "");
    if (path_str.empty()) {
        json r = make_text_content("Missing required argument: path");
        r["isError"] = true;
        return r.dump();
    }

    std::shared_ptr<Scene_root> scene_root;
    if (m_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& candidate : m_context.app_scenes->get_scene_roots()) {
            if (candidate->get_name() == scene_name) {
                scene_root = candidate;
                break;
            }
        }
    }
    if (!scene_root) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    const std::filesystem::path path = erhe::file::get_configuration_path(path_str);
    std::error_code error_code;
    if (!std::filesystem::is_regular_file(path, error_code)) {
        json r = make_text_content("File not found: " + path_str);
        r["isError"] = true;
        return r.dump();
    }

    const bool materials_as_references = args.value("materials_as_references", false);
    editor::import_gltf(m_context, make_import_build_info(m_context), scene_root, path, materials_as_references);
    return make_json_content({
        {"imported",                true},
        {"path",                    path_str},
        {"materials_as_references", materials_as_references}
    }).dump();
}

auto Mcp_server::query_scan_gltf(const json& args) -> std::string
{
    const std::string path_str = args.value("path", "");
    if (path_str.empty()) {
        json r = make_text_content("Missing required argument: path");
        r["isError"] = true;
        return r.dump();
    }
    const std::filesystem::path path = erhe::file::get_configuration_path(path_str);
    std::error_code error_code;
    if (!std::filesystem::is_regular_file(path, error_code)) {
        json r = make_text_content("File not found: " + path_str);
        r["isError"] = true;
        return r.dump();
    }

    const erhe::gltf::Gltf_scan scan = erhe::gltf::scan_gltf(path);
    const auto entries = [](const std::vector<std::string>& names, const std::vector<std::string>& uids) -> json {
        json category = json::array();
        for (std::size_t i = 0, end = names.size(); i < end; ++i) {
            json entry{{"name", names[i]}};
            if ((i < uids.size()) && !uids[i].empty()) {
                entry["uid"] = uids[i];
            }
            category.push_back(std::move(entry));
        }
        return category;
    };
    return make_json_content({
        {"scenes",          entries(scan.scenes,          scan.scene_uids)},
        {"nodes",           entries(scan.nodes,           scan.node_uids)},
        {"meshes",          entries(scan.meshes,          scan.mesh_uids)},
        {"cameras",         entries(scan.cameras,         scan.camera_uids)},
        {"materials",       entries(scan.materials,       scan.material_uids)},
        {"images",          entries(scan.images,          scan.image_uids)},
        {"samplers",        entries(scan.samplers,        scan.sampler_uids)},
        {"skins",           entries(scan.skins,           scan.skin_uids)},
        {"animations",      entries(scan.animations,      scan.animation_uids)},
        {"files",           entries(scan.files,           scan.file_uids)},
        {"external_assets", entries(scan.external_assets, scan.external_asset_uids)},
        {"extensions_used", scan.extensions_used},
        {"errors",          scan.errors}
    }).dump();
}

auto Mcp_server::action_import_usd(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::string path_str   = args.value("path", "");
    if (path_str.empty()) {
        return make_error_content("Missing required argument: path");
    }

    std::shared_ptr<Scene_root> scene_root;
    if (m_context.app_scenes != nullptr) {
        for (const std::shared_ptr<Scene_root>& candidate : m_context.app_scenes->get_scene_roots()) {
            if (candidate->get_name() == scene_name) {
                scene_root = candidate;
                break;
            }
        }
    }
    if (!scene_root) {
        return make_error_content("Scene not found: " + scene_name);
    }

    const std::filesystem::path path = erhe::file::get_configuration_path(path_str);
    std::error_code error_code;
    if (!std::filesystem::is_regular_file(path, error_code)) {
        return make_error_content("File not found: " + path_str);
    }
    if (!editor::is_usd_file_extension(path)) {
        return make_error_content("Not a USD file (.usd/.usda/.usdc/.usdz): " + path_str);
    }

    // Built here rather than through import_usd() so a failure - no USD
    // support, an unreadable file, a conversion error - reaches the caller as
    // an isError reply instead of a cheerful "imported": true.
    const Usd_import_result import_result = editor::make_import_usd_operation(
        m_context,
        make_import_build_info(m_context),
        scene_root,
        path
    );
    if (!import_result.operation) {
        return make_error_content("USD import failed: " + import_result.error);
    }
    m_context.operation_stack->queue(import_result.operation);
    return make_json_content({
        {"imported",       true},
        {"path",           path_str},
        {"node_count",     import_result.node_count},
        {"mesh_count",     import_result.mesh_count},
        {"material_count", import_result.material_count},
        {"texture_count",  import_result.texture_count}
    }).dump();
}

auto Mcp_server::query_describe_usd_file(const json& args) -> std::string
{
#if defined(ERHE_USD_LIBRARY_LIGHTUSD)
    const std::string path_str = args.value("path", "");
    if (path_str.empty()) {
        return make_error_content("Missing required argument: path");
    }
    const std::filesystem::path path = erhe::file::get_configuration_path(path_str);
    std::error_code error_code;
    if (!std::filesystem::is_regular_file(path, error_code)) {
        return make_error_content("File not found: " + path_str);
    }

    erhe::usd::Load_stage_result load_result = erhe::usd::load_stage(path);
    if (load_result.stage == nullptr) {
        return make_error_content("USD load failed: " + load_result.error);
    }

    const erhe::usd::Stage_description description = erhe::usd::describe_stage(*load_result.stage.get());

    json prim_types = json::array();
    for (const erhe::usd::Prim_type_count& entry : description.prim_types) {
        prim_types.push_back(json{{"type_name", entry.type_name}, {"count", entry.count}});
    }
    json layers = json::array();
    for (const erhe::usd::Layer_reference& layer : description.layers) {
        layers.push_back(json{{"kind", layer.kind}, {"asset_path", layer.asset_path}});
    }
    return make_json_content({
        {"path",            path_str},
        {"prim_count",      description.prim_count},
        {"prim_types",      prim_types},
        {"layers",          layers},
        {"up_axis",         description.up_axis},
        {"default_prim",    description.default_prim},
        {"meters_per_unit", description.meters_per_unit},
        {"warning",         load_result.warning}
    }).dump();
#else
    static_cast<void>(args);
    return make_error_content("USD support not built (ERHE_USD_LIBRARY=none)");
#endif
}


namespace {

// Result slot for an asynchronous prefab template load. The on_ready
// callback runs inline when the template is already cached, and a later
// frame otherwise - after action_instantiate_prefab has returned and its
// stack frame is gone. The callback therefore writes into this shared
// object, which both the handler and the callback own.
class Prefab_instantiate_result
{
public:
    bool                               ran_inline {false};
    bool                               load_failed{false};
    std::shared_ptr<Prefab>            prefab;
    std::shared_ptr<erhe::scene::Node> node;
};

} // anonymous namespace

auto Mcp_server::action_instantiate_prefab(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::string path_str   = args.value("path", "");
    if (path_str.empty()) {
        return make_error_content("Missing required argument: path");
    }
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    if (m_context.prefab_library == nullptr) {
        return make_error_content("Prefab library not available");
    }

    const std::filesystem::path path = erhe::file::get_configuration_path(path_str);
    const glm::vec3 position        = get_vec3(args, "position", glm::vec3{0.0f});
    const glm::mat4 world_from_node = erhe::math::create_translation<float>(position);

    // Asynchronous template load (doc/editor/async_asset_loading_design.md 2.12): the
    // callback runs INLINE when the prefab is already cached, and only then
    // can this report the created node_id. A first load of a file defers, so
    // the response says so and the caller polls get_async_status.
    const std::shared_ptr<Prefab_instantiate_result> result = std::make_shared<Prefab_instantiate_result>();
    const std::weak_ptr<Scene_root>                  weak_scene_root = sr->shared_from_this();
    App_context&                                     context         = m_context;
    m_context.prefab_library->get_or_load_async(
        path,
        [&context, weak_scene_root, world_from_node, result](const std::shared_ptr<Prefab>& prefab)
        {
            result->ran_inline = true; // only observed while still inside the call below
            if (!prefab) {
                result->load_failed = true;
                return;
            }
            const std::shared_ptr<Scene_root> target = weak_scene_root.lock();
            if (!target) {
                result->load_failed = true;
                return;
            }
            result->prefab = prefab;
            result->node   = instantiate_prefab(context, prefab, *target, world_from_node);
        }
    );
    if (!result->ran_inline) {
        // The template is loading on a worker; the instance is created when
        // it lands.
        return make_json_content({
            {"instantiated", false},
            {"queued",       true},
            {"loading",      true},
            {"path",         path.generic_string()},
            {"message",      "prefab template is loading - poll get_async_status until asset_loads and queued_operations are 0, then find the node via get_scene_nodes"}
        }).dump();
    }
    if (result->load_failed || !result->prefab) {
        return make_error_content("Failed to load prefab (missing file, no nodes, or reference cycle - see log): " + path_str);
    }
    if (!result->node) {
        return make_error_content("Failed to instantiate prefab: " + path_str);
    }
    // The insertion is queued as an undoable operation; the node enters the
    // scene when the operation executes (same frame, after this call).
    return make_json_content({
        {"instantiated", true},
        {"queued",       true},
        {"path",         result->prefab->source_path.generic_string()},
        {"node_id",      result->node->get_id()},
        {"node_name",    result->node->get_name()}
    }).dump();
}

auto Mcp_server::action_reload_prefab(const json& args) -> std::string
{
    const std::string path_str = args.value("path", "");
    if (path_str.empty()) {
        return make_error_content("Missing required argument: path");
    }
    if (m_context.prefab_library == nullptr) {
        return make_error_content("Prefab library not available");
    }
    const bool ok = m_context.prefab_library->reload(path_str);
    if (!ok) {
        return make_error_content("reload_prefab failed (not a loaded prefab, or re-parse failed - see log): " + path_str);
    }
    return make_json_content({
        {"reloaded", true},
        {"path",     path_str}
    }).dump();
}

// Edit one property of a prefab TEMPLATE (doc/erhe/usd_compatibility_design.md X2):
// the templates live in Prefab::holding_scene, which no scene lookup
// reaches, and a template edit is what every instance of it reads through
// its reference layer (D33). Deliberately not undoable - a template is a
// projection of a file, like reload_prefab.
auto Mcp_server::action_set_prefab_template_property(const json& args) -> std::string
{
    const std::string path_str  = args.value("source_path", "");
    const std::string prim_path = args.value("prim_path", "");
    const std::string item_path = args.value("item_path", "");
    const std::string property_name = args.value("property", "");
    if (path_str.empty()) {
        return make_error_content("Missing required argument: source_path");
    }
    if (property_name.empty()) {
        return make_error_content("Missing required argument: property");
    }
    if (m_context.prefab_library == nullptr) {
        return make_error_content("Prefab library not available");
    }

    const std::filesystem::path source_path = make_asset_path_key(path_str);
    std::shared_ptr<Prefab>     prefab;
    for (const auto& [key, candidate] : m_context.prefab_library->get_prefabs()) {
        if ((key.source_path == source_path) && (key.prim_path == prim_path)) {
            prefab = candidate;
            break;
        }
    }
    if (!prefab) {
        return make_error_content("No loaded prefab template for: " + path_str + (prim_path.empty() ? std::string{} : prim_path));
    }
    if (!prefab->template_root) {
        return make_error_content("Prefab template has no root: " + path_str);
    }

    erhe::Hierarchy* item = item_path.empty()
        ? prefab->template_root.get()
        : erhe::find_by_path(*prefab->template_root, item_path);
    if (item == nullptr) {
        return make_error_content("Template item not found at path: " + item_path);
    }

    const erhe::property::Dependency_property* property = erhe::property::Property_registry::get().find_for_object(*item, property_name);
    if (property == nullptr) {
        return make_error_content("Template item '" + item->get_name() + "' has no property '" + property_name + "'");
    }
    if (property->is_read_only()) {
        return make_error_content("Property '" + property_name + "' is read-only");
    }
    if (is_piece_record_property(*property) && !is_connector_switch_property(*property)) {
        return make_error_content("Property '" + property_name + "' is part of a kit piece's record, which its mesh follows: edit the piece in the template's file");
    }

    const auto value_it = args.find("value");
    if ((value_it == args.end()) || value_it->is_null()) {
        // No value clears the template's local value.
        const bool cleared = item->clear_value(*property);
        return make_json_content({
            {"template",  path_str},
            {"item",      item->get_name()},
            {"item_path", item_path},
            {"property",  property_name},
            {"cleared",   cleared},
            {"value",     erhe::property::to_string(*property, item->get_value(*property))},
            {"users",     item->get_reference_user_count()}
        }).dump();
    }

    std::string text;
    if (value_it->is_string()) {
        text = value_it->get<std::string>();
    } else if (value_it->is_boolean()) {
        text = value_it->get<bool>() ? "true" : "false";
    } else if (value_it->is_number()) {
        text = value_it->dump();
    } else if (value_it->is_array()) {
        for (const json& component : *value_it) {
            if (!component.is_number()) {
                return make_error_content("value array entries must be numbers");
            }
            if (!text.empty()) {
                text += " ";
            }
            text += component.dump();
        }
    } else {
        return make_error_content("value must be a string, number, bool, array of numbers, or null (clear the template's local value)");
    }
    if (erhe::property::is_object_reference_type(property->get_type())) {
        return make_error_content("Object reference properties are not settable on a template through this tool");
    }
    const std::optional<erhe::property::Property_value> value = erhe::property::parse_value(*property, text);
    if (!value.has_value()) {
        return make_error_content("'" + text + "' is not a valid " + erhe::property::c_str(property->get_type()) + " for property '" + property_name + "'");
    }
    std::string validation_error;
    if (!item->validate_value(*property, value.value(), validation_error)) {
        return make_error_content("'" + text + "' was rejected by property '" + property_name + "': " + validation_error);
    }
    if (m_context.level_kits != nullptr) {
        const std::string refusal = m_context.level_kits->check_connector_switch_write(*item, *property, value.value());
        if (!refusal.empty()) {
            return make_error_content("set_prefab_template_property: " + refusal + "; nothing was changed");
        }
    }
    if (!item->set_value(*property, value.value())) {
        return make_error_content("Property '" + property_name + "' refused the value '" + text + "'");
    }

    return make_json_content({
        {"template",  path_str},
        {"item",      item->get_name()},
        {"item_path", item_path},
        {"property",  property_name},
        {"value",     erhe::property::to_string(*property, item->get_value(*property))},
        {"users",     item->get_reference_user_count()}
    }).dump();
}

auto Mcp_server::query_prefabs(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.prefab_library == nullptr) {
        return make_error_content("Prefab library not available");
    }
    json prefabs = json::array();
    for (const auto& [key, prefab] : m_context.prefab_library->get_prefabs()) {
        std::size_t node_count = 0;
        for (const std::shared_ptr<erhe::scene::Node>& node : prefab->gltf_data.nodes) {
            if (node) {
                ++node_count;
            }
        }
        prefabs.push_back({
            {"path",            key.source_path.generic_string()},
            {"prim_path",       key.prim_path},
            {"name",            prefab->name},
            {"nodes",           node_count},
            {"meshes",          prefab->gltf_data.meshes.size()},
            {"materials",       prefab->materials.size()},
            {"textures",        prefab->gltf_data.images.size()},
            {"skins",           prefab->gltf_data.skins.size()},
            {"animations",      prefab->gltf_data.animations.size()},
            {"external_assets", prefab->gltf_data.external_assets.size()}
        });
    }
    return make_json_content({{"prefabs", prefabs}}).dump();
}

// Triggers the in-application RenderDoc frame capture that Headset_view wraps
// around its multiview render. This exists because an OpenXR app never calls
// vkQueuePresentKHR, so RenderDoc's usual frame delimiter is absent and a
// capture has to be bracketed by the app itself. Driving that from MCP lets the
// capture be taken at a chosen moment from the host, instead of the user having
// to find and click the Developer menu item while wearing the headset.
//
// Requires RenderDoc to be attached, which on Quest means the app was launched
// from RenderDoc Meta Fork with injection - see doc/agents/quest_renderdoc_capture.md.
auto Mcp_server::action_request_renderdoc_capture(const json& args) -> std::string
{
    static_cast<void>(args);
#if defined(ERHE_XR_LIBRARY_OPENXR)
    if (!m_context.renderdoc) {
        json r = make_text_content(
            "RenderDoc is not attached to this process, so there is nothing to capture with. "
            "Launch the app from RenderDoc Meta Fork so it injects its capture layer."
        );
        r["isError"] = true;
        return r.dump();
    }
    if ((m_context.app_rendering == nullptr) || (m_context.headset_view == nullptr) || !m_context.headset_view->is_active()) {
        json r = make_text_content(
            "No active OpenXR headset view: the in-application capture brackets the multiview "
            "render, so it only applies while the headset is rendering."
        );
        r["isError"] = true;
        return r.dump();
    }
    // Takes effect on the next headset frame; the capture is written on device
    // and collected by the RenderDoc host.
    m_context.app_rendering->request_renderdoc_capture();
    return make_json_content({{"requested", true}}).dump();
#else
    json r = make_text_content("This build has no OpenXR support, so there is no headset frame to capture.");
    r["isError"] = true;
    return r.dump();
#endif
}

auto Mcp_server::action_capture_screenshot(const json& args) -> std::string
{
    if (m_context.graphics_device == nullptr) {
        json r = make_text_content("Graphics device not available");
        r["isError"] = true;
        return r.dump();
    }

    const std::string path_str = args.value("path", std::string{"logs/mcp_screenshot.png"});

    // doc/agents/mcp_ui_driving.md: the recorded items of the desktop ImGui
    // host are drawn over the captured pixels as numbered rectangles and
    // reported as a number -> item table. Recording is asked for first,
    // because the frame that records has to be the captured frame (headless)
    // or the one right before it (windowed, where the readback costs a frame
    // of its own) - see the note in mcp_server_ui.cpp.
    json annotations = json::array();
    const bool annotate = args.value("annotate_imgui_items", false);
    const bool keep_alpha = args.value("keep_alpha", false);
    if (annotate) {
        if (m_screenshot_annotation_request != m_current_request) {
            std::string                    error;
            erhe::imgui::Imgui_host* const host = resolve_imgui_host(args, error);
            if (host == nullptr) {
                m_screenshot_annotation_request = nullptr;
                json r = make_text_content(error);
                r["isError"] = true;
                return r.dump();
            }
            if (request_recorded_imgui_frame(*host, error)) {
                return {};
            }
            if (!error.empty()) {
                m_screenshot_annotation_request = nullptr;
                json r = make_text_content(error);
                r["isError"] = true;
                return r.dump();
            }
            m_screenshot_annotations        = collect_imgui_annotations(*host, args);
            m_screenshot_annotation_request = m_current_request;
        }
        annotations = m_screenshot_annotations;
    }

    int                      width  = 0;
    int                      height = 0;
    erhe::dataformat::Format format = erhe::dataformat::Format::format_8_vec4_srgb;
    std::vector<std::byte>   pixels;
    if (!m_context.graphics_device->capture_last_frame(width, height, format, pixels)) {
        // Windowed build: the last presented WSI image is owned by the
        // presentation engine and cannot be read synchronously. Arm a
        // one-shot capture that the upcoming frame's swapchain render pass
        // records, and defer this request to the next MCP pass - the retry
        // (this same handler, next frame) then collects the pixels above.
        if (m_context.graphics_device->request_frame_capture()) {
            m_defer_current_request = true;
            return {};
        }
        m_screenshot_annotation_request = nullptr;
        json r = make_text_content(
            "Frame capture not available: the swapchain does not support reading its images back, "
            "and at least one rendered frame is required."
        );
        r["isError"] = true;
        return r.dump();
    }
    m_screenshot_annotation_request = nullptr;

    if (!keep_alpha) {
        for (std::size_t i = 3, end = pixels.size(); i < end; i += 4) {
            pixels[i] = std::byte{0xff};
        }
    }
    if (annotate) {
        draw_imgui_annotations(width, height, std::span<std::byte>{pixels});
    }

    std::unique_ptr<erhe::graphics::Image_writer> writer = erhe::graphics::Image_writer::create();
    const int row_stride = width * 4;
    if (!writer->write_png(std::filesystem::path{path_str}, width, height, row_stride, format, pixels)) {
        json r = make_text_content("Failed to write PNG '" + path_str + "' (image writer backend may be disabled)");
        r["isError"] = true;
        return r.dump();
    }

    json result = {
        {"path",   path_str},
        {"width",  width},
        {"height", height}
    };
    if (annotate) {
        result["annotations"]      = annotations;
        result["annotation_count"] = static_cast<int>(annotations.size());
    }
    return make_json_content(result).dump();
}


namespace {

[[nodiscard]] auto parse_json_vec3(const json& value) -> std::optional<glm::vec3>
{
    if (!value.is_array() || (value.size() != 3)) {
        return std::nullopt;
    }
    glm::vec3 result{0.0f};
    for (std::size_t i = 0; i < 3; ++i) {
        if (!value[i].is_number()) {
            return std::nullopt;
        }
        const float component = value[i].get<float>();
        if (!std::isfinite(component)) {
            return std::nullopt;
        }
        result[static_cast<glm::vec3::length_type>(i)] = component;
    }
    return result;
}

// IEC 61966-2-1 encode of one linear channel, clamped to [0, 1], to 8 bits:
// what the sRGB swapchain format does to a viewport's post-processed color.
[[nodiscard]] auto srgb_encode_8(const float linear) -> std::byte
{
    const float c = std::clamp(std::isfinite(linear) ? linear : 0.0f, 0.0f, 1.0f);
    const float s = (c <= 0.0031308f) ? (12.92f * c) : ((1.055f * std::pow(c, 1.0f / 2.4f)) - 0.055f);
    return static_cast<std::byte>(static_cast<unsigned int>(std::lround(s * 255.0f)));
}

// Portable float map ("PF": RGB float32, little-endian as the negative scale
// says, rows bottom to top per the format).
[[nodiscard]] auto write_pfm(const std::filesystem::path& path, const int width, const int height, const std::span<const glm::vec4> pixels) -> bool
{
    std::string text = fmt::format("PF\n{} {}\n-1.0\n", width, height);
    std::vector<float> row(static_cast<std::size_t>(width) * 3);
    text.reserve(text.size() + (static_cast<std::size_t>(height) * row.size() * sizeof(float)));
    for (int y = height - 1; y >= 0; --y) {
        for (int x = 0; x < width; ++x) {
            const glm::vec4& p = pixels[(static_cast<std::size_t>(y) * static_cast<std::size_t>(width)) + static_cast<std::size_t>(x)];
            row[(static_cast<std::size_t>(x) * 3) + 0] = p.r;
            row[(static_cast<std::size_t>(x) * 3) + 1] = p.g;
            row[(static_cast<std::size_t>(x) * 3) + 2] = p.b;
        }
        text.append(reinterpret_cast<const char*>(row.data()), row.size() * sizeof(float));
    }
    return erhe::file::write_file_via_temp(path, text);
}

} // anonymous namespace

void Mcp_server::release_abandoned_scene_image_capture()
{
    if (!m_scene_image_capture || (m_scene_image_request != nullptr)) {
        return;
    }
    // A copy recorded into a frame still in flight writes the readback
    // buffer; the chain's textures and buffer go only after it retires. Not
    // yet rendered (rendering), completed or failed: nothing references them.
    if (m_scene_image_capture->poll() == Scene_image_capture_state::in_flight) {
        return;
    }
    m_scene_image_capture.reset();
    log_mcp->info("MCP server: released the capture of an abandoned render_scene_image request");
}

namespace {

// Row-major: element [row][column], so rows[r] dotted with (x, y, z, 1) is
// output component r (glm stores columns: m[column][row]).
[[nodiscard]] auto mat4_rows_json(const glm::mat4& m) -> json
{
    json rows = json::array();
    for (int row = 0; row < 4; ++row) {
        rows.push_back(json::array({m[0][row], m[1][row], m[2][row], m[3][row]}));
    }
    return rows;
}

[[nodiscard]] auto make_scene_image_shadow_maps_json(const Scene_image_shadow_maps& maps) -> json
{
    return json{
        {"map_width",       maps.map_width},
        {"map_height",      maps.map_height},
        {"map_format",      erhe::dataformat::c_str(maps.map_format)},
        {"depth_bits",      erhe::dataformat::get_depth_size_bits(maps.map_format)},
        {"technique",       (maps.distance_format != erhe::dataformat::Format::format_undefined) ? "distance" : "depth"},
        {"cube_size",       maps.cube_size},
        {"cube_format",     erhe::dataformat::c_str(maps.cube_format)},
        {"reverse_depth",   maps.reverse_depth},
        {"depth_range",     (maps.depth_range == erhe::math::Depth_range::zero_to_one) ? "zero_to_one" : "negative_one_to_one"}
    };
}

[[nodiscard]] auto make_scene_image_shadow_lights_json(const std::span<const Scene_image_shadow_light> lights, const Scene_image_shadow_maps& maps) -> json
{
    json array = json::array();
    for (const Scene_image_shadow_light& light : lights) {
        const bool point = (light.type == erhe::scene::Light_type::point);
        const char* type_name =
            point                                              ? "point" :
            (light.type == erhe::scene::Light_type::spot)      ? "spot"  : "directional";
        json entry{
            {"name", light.name},
            {"id",   light.id},
            {"type", type_name},
            {"slot", light.slot},
            {"position", json::array({light.position.x, light.position.y, light.position.z})}
        };
        entry["caster_vertex_rounding"] = light.caster_vertex_rounding;
        if (point) {
            entry["cube_index"] = light.layer;
            entry["resolution"] = json::array({maps.cube_size, maps.cube_size});
        } else {
            entry["resolution"]         = json::array({maps.map_width, maps.map_height});
            entry["layer"]              = light.layer;
            entry["texture_from_world"] = mat4_rows_json(light.texture_from_world);
            entry["clip_from_world"]    = mat4_rows_json(light.clip_from_world);
            entry["raster_vertex_depth"] = light.raster_vertex_depth;
            entry["distance_rays_valid"] = light.distance_rays_valid;
        }
        array.push_back(entry);
    }
    return array;
}

} // anonymous namespace

// Offscreen render of a scene through an explicit camera into a temporary
// render target owned by the request (doc/editor/rendergraph.md "Scene image
// capture"): independent of viewport windows and the ImGui layout. The first
// pass builds the capture chain and defers; the rendergraph runs it on the
// next frame; later passes poll until the recorded frame has retired, write
// the file and tear the chain down.
auto Mcp_server::action_render_scene_image(const json& args) -> std::string
{
    const bool continuation =
        m_scene_image_capture &&
        (m_scene_image_request == m_current_request) &&
        (m_scene_image_enqueued_at == m_current_request->enqueued_at);
    if (continuation) {
        const Scene_image_capture_state state = m_scene_image_capture->poll();
        if ((state == Scene_image_capture_state::rendering) || (state == Scene_image_capture_state::in_flight)) {
            // A raymarch variant being built is progress: the capture renders again once it exists (D26).
            if ((m_context.sdf_raymarch_renderer != nullptr) && (m_context.sdf_raymarch_renderer->get_pending_variant_count() != 0)) {
                mark_current_request_progress();
            }
            m_defer_current_request = true;
            return {};
        }
        // lod_nodes: the LOD levels of the rendered frame, polled until the
        // frame's (GPU) levels are read back.
        json lod_selection{};
        if ((state == Scene_image_capture_state::complete) && m_scene_image_lod_scene) {
            erhe::scene_renderer::Draw_list_scene* const draw_list_scene = m_scene_image_lod_scene->get_draw_list_scene();
            erhe::scene_renderer::Lod_level_capture capture{};
            const erhe::scene_renderer::Cull_classification_check_state lod_state = (draw_list_scene != nullptr)
                ? draw_list_scene->poll_lod_level_capture(capture)
                : erhe::scene_renderer::Cull_classification_check_state::idle;
            if (lod_state == erhe::scene_renderer::Cull_classification_check_state::pending) {
                m_defer_current_request = true;
                return {};
            }
            const std::optional<uint64_t> requested_frame = m_scene_image_capture->get_lod_capture_frame();
            const uint64_t                rendered_frame  = m_scene_image_capture->get_rendered_frame();
            m_scene_image_lod_scene.reset();
            if (
                (lod_state != erhe::scene_renderer::Cull_classification_check_state::complete) ||
                !requested_frame.has_value() || (requested_frame.value() != rendered_frame) || (capture.frame_index != rendered_frame)
            ) {
                m_scene_image_request = nullptr;
                m_scene_image_capture.reset();
                return make_error_content(fmt::format(
                    "render_scene_image: the LOD levels of the rendered frame {} were not captured (requested for frame {}, captured frame {})",
                    rendered_frame,
                    requested_frame.has_value() ? fmt::format("{}", requested_frame.value()) : std::string{"none"},
                    (lod_state == erhe::scene_renderer::Cull_classification_check_state::complete) ? fmt::format("{}", capture.frame_index) : std::string{"none"}
                ));
            }
            lod_selection = make_lod_level_capture_json(capture);
            for (json& entry : lod_selection["entries"]) {
                const uint32_t object_index = entry["object_index"].get<uint32_t>();
                for (const std::pair<uint32_t, std::string>& node : m_scene_image_lod_nodes) {
                    if (node.first == object_index) {
                        entry["node_name"] = node.second;
                    }
                }
            }
        }
        m_scene_image_request = nullptr;
        if (state == Scene_image_capture_state::failed) {
            const std::string error = m_scene_image_capture->get_error();
            m_scene_image_capture.reset();
            m_scene_image_lod_scene.reset();
            return make_error_content("render_scene_image: " + error);
        }

        const int                        width  = m_scene_image_capture->get_width();
        const int                        height = m_scene_image_capture->get_height();
        const std::span<const glm::vec4> pixels = m_scene_image_capture->get_pixels();
        const std::filesystem::path      path{m_scene_image_header.value("path", std::string{})};
        json result = m_scene_image_header;
        if (result.contains("shadow_debug_light")) {
            // The light slot the render used; null when the light got none
            // (not shaded in that frame's light set).
            const std::optional<uint32_t> slot = m_scene_image_capture->get_shadow_debug_light_index();
            result["shadow_debug_light"]["light_index"] = slot.has_value() ? json(slot.value()) : json(nullptr);
        }
        if (!lod_selection.is_null()) {
            result["lod_selection"] = std::move(lod_selection);
        }
        // The raymarched functions the image lacks: their lit program or pipeline variant failed to build.
        json failed_sdf_draws = json::array();
        for (const std::uint64_t source_hash : m_scene_image_capture->get_failed_sdf_draws()) {
            failed_sdf_draws.push_back(fmt::format("{:016x}", source_hash));
        }
        result["failed_sdf_draws"] = std::move(failed_sdf_draws);
        result["shadow_maps"]   = make_scene_image_shadow_maps_json(m_scene_image_capture->get_shadow_maps());
        result["shadow_lights"] = make_scene_image_shadow_lights_json(m_scene_image_capture->get_shadow_lights(), m_scene_image_capture->get_shadow_maps());
        if (path.has_parent_path()) {
            std::error_code ec;
            std::filesystem::create_directories(path.parent_path(), ec);
        }
        bool written = false;
        if (m_scene_image_capture->get_output() != Scene_image_output::linear) {
            std::vector<std::byte> bytes(pixels.size() * 4);
            for (std::size_t i = 0; i < pixels.size(); ++i) {
                bytes[(i * 4) + 0] = srgb_encode_8(pixels[i].r);
                bytes[(i * 4) + 1] = srgb_encode_8(pixels[i].g);
                bytes[(i * 4) + 2] = srgb_encode_8(pixels[i].b);
                bytes[(i * 4) + 3] = std::byte{0xffu};
            }
            std::unique_ptr<erhe::graphics::Image_writer> writer = erhe::graphics::Image_writer::create();
            written = writer->write_png(path, width, height, width * 4, erhe::dataformat::Format::format_8_vec4_srgb, bytes);
            if (m_scene_image_capture->get_output() == Scene_image_output::overdraw) {
                const erhe::scene_renderer::Overdraw_statistics& statistics = m_scene_image_capture->get_overdraw_statistics();
                json overdraw_statistics = json{{"valid", statistics.valid}};
                const std::optional<Shader_cost_metric> metric = result.contains("metric")
                    ? parse_shader_cost_metric(result["metric"].get<std::string>())
                    : std::optional<Shader_cost_metric>{};
                if (statistics.valid && metric.has_value() && (m_context.shader_analytics != nullptr)) {
                    add_overdraw_cost_statistics(statistics, *m_context.shader_analytics, metric.value(), overdraw_statistics);
                } else if (statistics.valid) {
                    add_overdraw_count_statistics(statistics, overdraw_statistics);
                }
                result["overdraw_statistics"] = overdraw_statistics;
            }
        } else {
            written = write_pfm(path, width, height, pixels);
            // Statistics over the covered pixels: background-marked (NaN)
            // pixels are left out.
            float       min_luminance = std::numeric_limits<float>::max();
            float       max_luminance = std::numeric_limits<float>::lowest();
            double      sum_luminance = 0.0;
            std::size_t sample_count  = 0;
            for (const glm::vec4& p : pixels) {
                const float luminance = (0.2126f * p.r) + (0.7152f * p.g) + (0.0722f * p.b);
                if (std::isnan(luminance)) {
                    continue;
                }
                min_luminance = std::min(min_luminance, luminance);
                max_luminance = std::max(max_luminance, luminance);
                sum_luminance += static_cast<double>(luminance);
                ++sample_count;
            }
            result["min_luminance"]  = (sample_count > 0) ? json(min_luminance) : json(nullptr);
            result["max_luminance"]  = (sample_count > 0) ? json(max_luminance) : json(nullptr);
            result["mean_luminance"] = (sample_count > 0) ? json(sum_luminance / static_cast<double>(sample_count)) : json(nullptr);
            if (result.contains("background")) {
                result["background"]["pixel_count"] = m_scene_image_capture->get_background_pixel_count();
            }
        }
        m_scene_image_capture.reset();
        if (!written) {
            return make_error_content("render_scene_image: failed to write '" + path.string() + "'");
        }
        return make_json_content(result).dump();
    }

    // The capture of a dropped request whose copy is still in flight (see
    // release_abandoned_scene_image_capture()): one capture at a time, so wait
    // for it to retire.
    if (m_scene_image_capture) {
        release_abandoned_scene_image_capture();
        if (m_scene_image_capture) {
            m_defer_current_request = true;
            return {};
        }
    }

    if ((m_context.graphics_device == nullptr) || (m_context.rendergraph == nullptr) || (m_context.app_scenes == nullptr) || (m_context.scene_views == nullptr)) {
        return make_error_content("render_scene_image: rendering is not available");
    }

    // Scene: by name, else the single open scene.
    std::shared_ptr<Scene_root> scene_root{};
    const std::string scene_name = args.value("scene", std::string{});
    if (!scene_name.empty()) {
        for (const std::shared_ptr<Scene_root>& candidate : m_context.app_scenes->get_scene_roots()) {
            if (candidate->get_name() == scene_name) {
                scene_root = candidate;
                break;
            }
        }
        if (!scene_root) {
            return make_error_content("render_scene_image: scene not found: " + scene_name);
        }
    } else {
        scene_root = m_context.app_scenes->get_single_scene_root();
        if (!scene_root) {
            return make_error_content("render_scene_image: 'scene' is required unless exactly one scene is open");
        }
    }

    // Size, output, options.
    constexpr int c_max_size = 8192;
    if (!args.contains("width") || !args.contains("height")) {
        return make_error_content("render_scene_image: 'width' and 'height' are required");
    }
    int width  = 0;
    int height = 0;
    for (const std::string& size_error : {read_integer(args, "width", 1, c_max_size, width), read_integer(args, "height", 1, c_max_size, height)}) {
        if (!size_error.empty()) {
            return make_error_content("render_scene_image: " + size_error);
        }
    }
    const std::string output_name = args.value("output", std::string{"png"});
    Scene_image_output output = Scene_image_output::png;
    if (output_name == "linear") {
        output = Scene_image_output::linear;
    } else if (output_name == "overdraw") {
        output = Scene_image_output::overdraw;
    } else if (output_name != "png") {
        return make_error_content("render_scene_image: 'output' must be \"png\", \"linear\" or \"overdraw\"");
    }
    const std::string path = args.value(
        "path",
        std::string{(output == Scene_image_output::linear) ? "logs/render_scene_image.pfm" : "logs/render_scene_image.png"}
    );
    const int shader_debug_value = get_integer(args, "shader_debug", 0);
    if ((shader_debug_value < 0) || (shader_debug_value >= static_cast<int>(std::size(erhe::scene_renderer::c_shader_debug_strings)))) {
        return make_error_content("render_scene_image: 'shader_debug' is out of range");
    }
    std::string                range_error;
    const std::optional<float> shader_debug_range_argument = parse_shader_debug_range(args, range_error);
    if (!range_error.empty()) {
        return make_error_content("render_scene_image: " + range_error);
    }
    const float shader_debug_range = shader_debug_range_argument.value_or(erhe::scene_renderer::c_shader_debug_range_default);
    // Output overdraw (doc/plans/overdraw_visualization.md O6): the counting
    // mode and the heat map's max count, with the viewport's defaults.
    Overdraw_frame overdraw{};
    std::optional<Shader_cost_metric> shader_cost_metric{};
    if (output == Scene_image_output::overdraw) {
        if ((m_context.overdraw_counter == nullptr) || !m_context.overdraw_counter->is_supported()) {
            return make_error_content(
                "render_scene_image: output \"overdraw\" is not supported on this device: the counting needs fragment stage "
                "buffer stores and atomics (Device_info::fragment_stores_and_atomics) and the overdraw_reduce compute pipeline"
            );
        }
        if (shader_debug_value != 0) {
            return make_error_content("render_scene_image: output \"overdraw\" counts the lit content passes; 'shader_debug' must be 0");
        }
        const std::string overdraw_mode_name = args.value("overdraw_mode", std::string{"shaded"});
        if (overdraw_mode_name == "shaded") {
            overdraw.mode = Overdraw_mode::shaded;
        } else if (overdraw_mode_name == "rasterized") {
            overdraw.mode = Overdraw_mode::rasterized;
        } else if (overdraw_mode_name == "cost") {
            overdraw.mode = Overdraw_mode::cost;
        } else {
            return make_error_content("render_scene_image: 'overdraw_mode' must be \"shaded\", \"rasterized\" or \"cost\"");
        }
        if (args.contains("max_count")) {
            int max_count = 1;
            const std::string count_error = read_integer(args, "max_count", 1, std::numeric_limits<int>::max(), max_count);
            if (!count_error.empty()) {
                return make_error_content("render_scene_image: " + count_error);
            }
            overdraw.max_count = static_cast<uint32_t>(max_count);
        }
        if (overdraw.mode == Overdraw_mode::cost) {
            // doc/plans/shader_cost.md B2: weighted by a metric of the loaded analytics.
            std::string error;
            shader_cost_metric = select_shader_cost_metric(m_context.shader_analytics, args, error);
            if (!shader_cost_metric.has_value()) {
                return make_error_content("render_scene_image: " + error);
            }
            if (args.contains("max_value")) {
                if (args.contains("max_count")) {
                    return make_error_content("render_scene_image: give 'max_value' (metric units) or 'max_count' (weight units), not both");
                }
                if (!args["max_value"].is_number() || !(args["max_value"].get<double>() > 0.0)) {
                    return make_error_content("render_scene_image: 'max_value' must be a number > 0 (metric units)");
                }
                const double weight_units = args["max_value"].get<double>() / Shader_analytics::get_weight_scale(shader_cost_metric.value());
                overdraw.max_count = std::max(uint32_t{1}, static_cast<uint32_t>(std::lround(weight_units)));
            } else if (!args.contains("max_count")) {
                overdraw.max_count = get_default_shader_cost_max(*m_context.shader_analytics, shader_cost_metric.value());
            }
        } else if (args.contains("metric") || args.contains("max_value")) {
            return make_error_content("render_scene_image: 'metric' and 'max_value' apply to overdraw_mode \"cost\" only");
        }
    } else if (args.contains("overdraw_mode") || args.contains("max_count") || args.contains("metric") || args.contains("max_value")) {
        return make_error_content("render_scene_image: 'overdraw_mode', 'max_count', 'metric' and 'max_value' apply to output \"overdraw\" only");
    }
    const int preset_msaa  = (m_context.app_settings != nullptr) ? m_context.app_settings->graphics.current_graphics_preset.msaa_sample_count : 0;
    const int msaa_samples = get_integer(args, "msaa_samples", preset_msaa);
    if ((msaa_samples < 0) || (msaa_samples > 16)) {
        return make_error_content("render_scene_image: 'msaa_samples' must be in [0, 16]");
    }

    // Scene color target format. rgba32f is for output linear only: png goes
    // through the fp16 post-processing chain, so it would gain nothing.
    const std::string color_format_name = args.value("color_format", std::string{"rgba16f"});
    erhe::dataformat::Format color_format = erhe::dataformat::Format::format_16_vec4_float;
    if (color_format_name == "rgba32f") {
        color_format = erhe::dataformat::Format::format_32_vec4_float;
        if (output != Scene_image_output::linear) {
            return make_error_content("render_scene_image: 'color_format' \"rgba32f\" needs output \"linear\"");
        }
        const erhe::graphics::Format_properties format_properties = m_context.graphics_device->get_format_properties(color_format);
        if (!format_properties.color_renderable || !format_properties.framebuffer_blend) {
            return make_error_content("render_scene_image: the device does not support rgba32f as a blendable color attachment");
        }
        if (
            (msaa_samples > 1) &&
            (std::find(format_properties.texture_2d_sample_counts.begin(), format_properties.texture_2d_sample_counts.end(), msaa_samples) == format_properties.texture_2d_sample_counts.end())
        ) {
            return make_error_content(fmt::format("render_scene_image: the device does not support rgba32f with {} MSAA samples", msaa_samples));
        }
    } else if (color_format_name != "rgba16f") {
        return make_error_content("render_scene_image: 'color_format' must be \"rgba16f\" or \"rgba32f\"");
    }

    // Linear debug renders mark the pixels no surface covers (NaN RGB); a
    // debug value there would otherwise read as a valid one (world position
    // (0, 0, 0), or the sky color).
    const Scene_image_background background =
        ((output == Scene_image_output::linear) && (shader_debug_value != 0))
            ? Scene_image_background::marked
            : Scene_image_background::sky;

    // Camera: an existing scene camera, or an explicit pose + projection.
    std::shared_ptr<erhe::scene::Camera> camera{};
    json camera_json{};
    const bool has_camera_node = args.contains("camera_node");
    const bool has_camera      = args.contains("camera");
    if (has_camera_node == has_camera) {
        return make_error_content("render_scene_image: give exactly one of 'camera' {eye, target, ...} and 'camera_node' (camera name or id)");
    }
    // The world-space form (doc/editor/world_space_bake.md "Two forms"): drawn only while it is available.
    Mesh_form mesh_form{Mesh_form::source};
    const std::string mesh_form_name = args.value("mesh_form", std::string{"source"});
    if (mesh_form_name == "world_space") {
        if (!scene_root->get_world_space_form().get_status().is_available()) {
            return make_error_content("render_scene_image: the world-space form of the scene is not available (bake it; get_world_space_meshes says why)");
        }
        mesh_form = Mesh_form::world_space;
    } else if (mesh_form_name != "source") {
        return make_error_content("render_scene_image: mesh_form must be \"source\" or \"world_space\"");
    }
    // The navigation mesh visualization (doc/editor/navigation.md "Visualization"): off unless asked for.
    Navigation_mesh_visualization navigation_mesh{Navigation_mesh_visualization::off};
    if (args.contains("navigation_mesh")) {
        const std::string navigation_mesh_name = args["navigation_mesh"].is_string() ? args["navigation_mesh"].get<std::string>() : std::string{};
        if (!from_string(navigation_mesh_name, navigation_mesh)) {
            return make_error_content("render_scene_image: navigation_mesh must be \"off\", \"reachable\" or \"all\"");
        }
    }
    float navigation_depth_bias = Debug_visualizations_settings{}.navigation_mesh_depth_bias;
    if (args.contains("navigation_depth_bias")) {
        const json& value = args["navigation_depth_bias"];
        if (!value.is_number() || !std::isfinite(value.get<double>()) || (value.get<double>() < 0.0)) {
            return make_error_content("render_scene_image: navigation_depth_bias must be a non-negative number of meters");
        }
        navigation_depth_bias = value.get<float>();
    }
    bool navigation_span_tops = false;
    if (args.contains("navigation_span_tops")) {
        if (!args["navigation_span_tops"].is_boolean()) {
            return make_error_content("render_scene_image: navigation_span_tops must be true or false");
        }
        navigation_span_tops = args["navigation_span_tops"].get<bool>();
    }
    // The solid wireframe style over the polygon fill (the SOLID_WIREFRAME variant axis): off unless asked for.
    bool solid_wireframe = false;
    if (args.contains("solid_wireframe")) {
        if (!args["solid_wireframe"].is_boolean()) {
            return make_error_content("render_scene_image: solid_wireframe must be true or false");
        }
        solid_wireframe = args["solid_wireframe"].get<bool>();
    }
    if (has_camera_node) {
        const json& selector = args["camera_node"];
        for (const std::shared_ptr<erhe::scene::Camera>& candidate : scene_root->get_scene().get_cameras()) {
            const bool match = selector.is_number_integer()
                ? (candidate->get_id() == to_integer<std::size_t>(selector, "camera_node"))
                : (selector.is_string() && (candidate->get_name() == selector.get<std::string>()));
            if (match) {
                camera = candidate;
                break;
            }
        }
        if (!camera) {
            return make_error_content("render_scene_image: camera not found in scene: " + selector.dump());
        }
        camera_json = json{{"source", "camera_node"}, {"name", camera->get_name()}, {"id", camera->get_id()}};
    } else {
        const json& camera_args = args["camera"];
        if (!camera_args.is_object()) {
            return make_error_content("render_scene_image: 'camera' must be an object {eye, target, up, fov_y_degrees, near, far, exposure, shadow_range}");
        }
        const std::optional<glm::vec3> eye    = parse_json_vec3(camera_args.value("eye",    json{}));
        const std::optional<glm::vec3> target = parse_json_vec3(camera_args.value("target", json{}));
        const std::optional<glm::vec3> up     = camera_args.contains("up") ? parse_json_vec3(camera_args["up"]) : std::optional<glm::vec3>{glm::vec3{0.0f, 1.0f, 0.0f}};
        if (!eye.has_value() || !target.has_value() || !up.has_value()) {
            return make_error_content("render_scene_image: camera 'eye' and 'target' (and 'up' when given) must be finite [x, y, z]");
        }
        if (glm::length(target.value() - eye.value()) < 1.0e-6f) {
            return make_error_content("render_scene_image: camera 'eye' and 'target' coincide");
        }
        const float fov_y_degrees = camera_args.value("fov_y_degrees", 60.0f);
        const float z_near        = camera_args.value("near", 0.03f);
        const float z_far         = camera_args.value("far", 200.0f);
        const float exposure      = camera_args.value("exposure", 1.0f);
        const float shadow_range  = camera_args.value("shadow_range", 22.0f);
        if (!(fov_y_degrees > 0.0f) || !(fov_y_degrees < 180.0f) || !(z_near > 0.0f) || !(z_far > z_near) || !(shadow_range > 0.0f)) {
            return make_error_content("render_scene_image: need 0 < fov_y_degrees < 180, 0 < near < far and shadow_range > 0");
        }
        camera = std::make_shared<erhe::scene::Camera>("render_scene_image camera");
        camera->set_projection_type   (erhe::scene::Projection::Type::perspective_vertical);
        camera->set_fov_y             (glm::radians(fov_y_degrees));
        camera->set_perspective_z_near(z_near);
        camera->set_perspective_z_far (z_far);
        camera->set_exposure          (exposure);
        camera->set_shadow_range      (shadow_range);
        camera->set_parent_from_node  (erhe::math::create_look_at(eye.value(), target.value(), up.value()));
        camera_json = json{
            {"source",        "explicit"},
            {"eye",           json::array({eye->x, eye->y, eye->z})},
            {"target",        json::array({target->x, target->y, target->z})},
            {"up",            json::array({up->x, up->y, up->z})},
            {"fov_y_degrees", fov_y_degrees},
            {"near",          z_near},
            {"far",           z_far},
            {"exposure",      exposure},
            {"shadow_range",  shadow_range}
        };
    }

    // Light for Shader_debug::shadow_visibility: by light name or id. The
    // render resolves it to its light slot (the result reports that slot).
    std::shared_ptr<erhe::scene::Light> shadow_debug_light{};
    json shadow_debug_light_json{};
    if (args.contains("shadow_debug_light")) {
        const json& selector = args["shadow_debug_light"];
        for (const std::shared_ptr<erhe::scene::Light_layer>& light_layer : scene_root->get_scene().get_light_layers()) {
            for (const std::shared_ptr<erhe::scene::Light>& candidate : light_layer->lights) {
                const bool match = selector.is_number_integer()
                    ? (candidate->get_id() == to_integer<std::size_t>(selector, "shadow_debug_light"))
                    : (selector.is_string() && (candidate->get_name() == selector.get<std::string>()));
                if (match) {
                    shadow_debug_light = candidate;
                    break;
                }
            }
            if (shadow_debug_light) {
                break;
            }
        }
        if (!shadow_debug_light) {
            return make_error_content("render_scene_image: light not found in scene: " + selector.dump());
        }
        shadow_debug_light_json = json{{"name", shadow_debug_light->get_name()}, {"id", shadow_debug_light->get_id()}};
    }

    // lod_nodes: the mesh nodes whose LOD levels the reply reports for the rendered frame.
    std::vector<erhe::scene_renderer::Draw_list_object_id> lod_objects;
    std::vector<std::pair<uint32_t, std::string>>          lod_nodes;
    if (args.contains("lod_nodes")) {
        const json& selectors = args["lod_nodes"];
        erhe::scene_renderer::Draw_list_scene* const draw_list_scene = scene_root->get_draw_list_scene();
        if (!selectors.is_array() || selectors.empty()) {
            return make_error_content("render_scene_image: 'lod_nodes' must be a non-empty array of node names or ids");
        }
        if (draw_list_scene == nullptr) {
            return make_error_content("render_scene_image: 'lod_nodes' needs draw lists, and the scene has none");
        }
        for (const json& selector : selectors) {
            const json node_args = selector.is_number_integer() ? json{{"node_id", selector}} : json{{"node_name", selector}};
            const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*scene_root, node_args, "node_id", "node_name");
            const std::shared_ptr<erhe::scene::Mesh> mesh = node ? erhe::scene::get_mesh(node) : std::shared_ptr<erhe::scene::Mesh>{};
            if (!mesh) {
                return make_error_content("render_scene_image: lod_nodes " + selector.dump() + " is no mesh node of the scene");
            }
            erhe::scene_renderer::Draw_list_object_id object{};
            {
                std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{scene_root->item_host_mutex};
                object = draw_list_scene->find_object(mesh.get());
            }
            if (!object.is_valid()) {
                return make_error_content(fmt::format("render_scene_image: mesh '{}' is not registered in the draw lists", mesh->get_name()));
            }
            lod_objects.push_back(object);
            lod_nodes.emplace_back(object.index, node->get_name());
        }
    }

    if (!m_scene_image_forward_timer) {
        m_scene_image_forward_timer = std::make_unique<erhe::graphics::Gpu_timer>(*m_context.graphics_device, "render_scene_image forward pass");
    }
    m_scene_image_capture = std::make_unique<Scene_image_capture>(
        m_context,
        Scene_image_capture_create_info{
            .scene_root        = scene_root,
            .camera            = camera,
            .width             = width,
            .height            = height,
            .msaa_sample_count = msaa_samples,
            .output            = output,
            .color_format      = color_format,
            .background        = background,
            .shader_debug      = static_cast<erhe::scene_renderer::Shader_debug>(shader_debug_value),
            .shader_debug_range = shader_debug_range,
            .shadow_debug_light = shadow_debug_light,
            .overdraw           = overdraw,
            .forward_pass_timer = m_scene_image_forward_timer.get(),
            .mesh_form          = mesh_form,
            .navigation_mesh    = navigation_mesh,
            .navigation_mesh_depth_bias = navigation_depth_bias,
            .navigation_span_tops = navigation_span_tops,
            .solid_wireframe     = solid_wireframe,
            .lod_capture_objects = std::move(lod_objects)
        }
    );
    m_scene_image_lod_scene = lod_nodes.empty() ? std::shared_ptr<Scene_root>{} : scene_root;
    m_scene_image_lod_nodes = std::move(lod_nodes);
    m_scene_image_header = json{
        {"path",         path},
        {"width",        width},
        {"height",       height},
        {"output",       output_name},
        {"scene",        scene_root->get_name()},
        {"camera",       camera_json},
        {"msaa_samples", msaa_samples},
        {"color_format", color_format_name},
        {"shader_debug", shader_debug_value},
        {"navigation_mesh", std::string{to_string(navigation_mesh)}},
        {"navigation_depth_bias", navigation_depth_bias},
        {"navigation_span_tops", navigation_span_tops},
        {"solid_wireframe", solid_wireframe}
    };
    if (erhe::scene_renderer::uses_shader_debug_range(static_cast<erhe::scene_renderer::Shader_debug>(shader_debug_value))) {
        m_scene_image_header["shader_debug_range"] = shader_debug_range;
    }
    if (background == Scene_image_background::marked) {
        m_scene_image_header["background"] = json{{"marker", "nan"}};
    }
    if (output == Scene_image_output::overdraw) {
        m_scene_image_header["overdraw_mode"] = args.value("overdraw_mode", std::string{"shaded"});
        m_scene_image_header["max_count"]     = overdraw.max_count;
        if (shader_cost_metric.has_value()) {
            const Shader_cost_metric metric = shader_cost_metric.value();
            m_scene_image_header["metric"]       = c_str(metric);
            m_scene_image_header["metric_title"] = m_context.shader_analytics->get_metric_title(metric);
            m_scene_image_header["weight_scale"] = Shader_analytics::get_weight_scale(metric);
            m_scene_image_header["max_value"]    = static_cast<double>(overdraw.max_count) * Shader_analytics::get_weight_scale(metric);
        }
    }
    if (shadow_debug_light) {
        m_scene_image_header["shadow_debug_light"] = shadow_debug_light_json;
    }
    m_scene_image_request     = m_current_request;
    m_scene_image_enqueued_at = m_current_request->enqueued_at;
    m_defer_current_request   = true;
    return {};
}

void Mcp_server::release_abandoned_scene_id_capture()
{
    if (!m_scene_id_capture || (m_scene_id_request != nullptr)) {
        return;
    }
    // A copy recorded into a frame still in flight writes the readback
    // buffer; the node's targets and buffer go only after it retires.
    if (m_scene_id_capture->poll() == Scene_id_capture_state::in_flight) {
        return;
    }
    m_scene_id_capture.reset();
    log_mcp->info("MCP server: released the capture of an abandoned get_visible_entries request");
}

namespace {

[[nodiscard]] auto parse_json_quat_xyzw(const json& value) -> std::optional<glm::quat>
{
    if (!value.is_array() || (value.size() != 4)) {
        return std::nullopt;
    }
    float xyzw[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    for (std::size_t i = 0; i < 4; ++i) {
        if (!value[i].is_number()) {
            return std::nullopt;
        }
        xyzw[i] = value[i].get<float>();
        if (!std::isfinite(xyzw[i])) {
            return std::nullopt;
        }
    }
    const glm::quat q{xyzw[3], xyzw[0], xyzw[1], xyzw[2]}; // glm: w first
    const float     length = glm::length(q);
    if (!(length > 1.0e-6f)) {
        return std::nullopt;
    }
    return q / length;
}

} // anonymous namespace

// The set of mesh primitives seen from an explicit camera pose: the id pass
// of the scene rendered over a whole offscreen image and read back
// (Scene_id_capture; doc/plans/pvs.md "Verification"). Deferred across MCP
// passes like render_scene_image: the first pass builds the capture, the
// rendergraph runs it on the next frame, later passes poll until the
// recorded frame has retired, then decode the ids and release the capture.
auto Mcp_server::action_get_visible_entries(const json& args) -> std::string
{
    const bool continuation =
        m_scene_id_capture &&
        (m_scene_id_request == m_current_request) &&
        (m_scene_id_enqueued_at == m_current_request->enqueued_at);
    if (continuation) {
        const Scene_id_capture_state state = m_scene_id_capture->poll();
        if ((state == Scene_id_capture_state::rendering) || (state == Scene_id_capture_state::in_flight)) {
            m_defer_current_request = true;
            return {};
        }
        m_scene_id_request = nullptr;
        if (state == Scene_id_capture_state::failed) {
            const std::string error = m_scene_id_capture->get_error();
            m_scene_id_capture.reset();
            return make_error_content("get_visible_entries: " + error);
        }
        class Visible_entry
        {
        public:
            std::string node_uid;
            std::string node_name;
            std::string mesh_name;
            std::size_t mesh_id        {0};
            std::size_t primitive_index{0};
            std::size_t pixels         {0};
        };
        std::vector<Visible_entry> entries;
        entries.reserve(m_scene_id_capture->get_entries().size());
        for (const Scene_id_capture_entry& entry : m_scene_id_capture->get_entries()) {
            // A Mesh is its own scene node (a Gprim prim, doc/erhe/scene.md):
            // the node identity of a PVS column is the mesh's uid.
            entries.push_back(
                Visible_entry{
                    .node_uid        = entry.mesh->get_gltf_uid(),
                    .node_name       = entry.mesh->get_name(),
                    .mesh_name       = entry.mesh->get_name(),
                    .mesh_id         = entry.mesh->get_id(),
                    .primitive_index = entry.primitive_index,
                    .pixels          = entry.pixel_count
                }
            );
        }
        // By node uid, then primitive index; entries without a uid (all "")
        // keep the capture's order (mesh id), so the order is deterministic.
        std::stable_sort(
            entries.begin(),
            entries.end(),
            [](const Visible_entry& lhs, const Visible_entry& rhs) -> bool {
                if (lhs.node_uid != rhs.node_uid) {
                    return lhs.node_uid < rhs.node_uid;
                }
                if (lhs.node_uid.empty() && (lhs.mesh_id != rhs.mesh_id)) {
                    return lhs.mesh_id < rhs.mesh_id;
                }
                return lhs.primitive_index < rhs.primitive_index;
            }
        );
        json entries_json = json::array();
        for (const Visible_entry& entry : entries) {
            entries_json.push_back(
                json{
                    {"node_uid",        entry.node_uid},
                    {"node_name",       entry.node_name},
                    {"primitive_index", entry.primitive_index},
                    {"mesh_name",       entry.mesh_name},
                    {"pixels",          entry.pixels}
                }
            );
        }
        json result = m_scene_id_header;
        result["frame_index"]       = m_scene_id_capture->get_frame_index();
        result["covered_pixels"]    = m_scene_id_capture->get_covered_pixels();
        result["unresolved_pixels"] = m_scene_id_capture->get_unresolved_pixels();
        result["entry_count"]       = entries.size();
        result["entries"]           = std::move(entries_json);
        m_scene_id_capture.reset();
        return make_json_content(result).dump();
    }

    // The capture of a dropped request whose copy is still in flight: one
    // capture at a time, so wait for it to retire.
    if (m_scene_id_capture) {
        release_abandoned_scene_id_capture();
        if (m_scene_id_capture) {
            m_defer_current_request = true;
            return {};
        }
    }

    if ((m_context.graphics_device == nullptr) || (m_context.rendergraph == nullptr) || (m_context.app_scenes == nullptr) || (m_context.id_renderer == nullptr)) {
        return make_error_content("get_visible_entries: rendering is not available");
    }

    const std::string scene_name = args.value("scene_name", std::string{});
    std::shared_ptr<Scene_root> scene_root{};
    for (const std::shared_ptr<Scene_root>& candidate : m_context.app_scenes->get_scene_roots()) {
        if (candidate->get_name() == scene_name) {
            scene_root = candidate;
            break;
        }
    }
    if (!scene_root) {
        return make_error_content("get_visible_entries: scene not found: " + scene_name);
    }

    constexpr int c_max_size = 8192;
    const int width  = get_integer(args, "width",  1024);
    const int height = get_integer(args, "height", 1024);
    if ((width < 1) || (height < 1) || (width > c_max_size) || (height > c_max_size)) {
        return make_error_content(fmt::format("get_visible_entries: width and height must be in [1, {}]", c_max_size));
    }

    const std::optional<glm::vec3> position = parse_json_vec3(args.value("position", json{}));
    if (!position.has_value()) {
        return make_error_content("get_visible_entries: 'position' must be a finite [x, y, z]");
    }
    const bool has_target      = args.contains("target");
    const bool has_orientation = args.contains("orientation");
    if (has_target == has_orientation) {
        return make_error_content("get_visible_entries: give exactly one of 'target' [x, y, z] and 'orientation' [x, y, z, w]");
    }
    glm::mat4 world_from_camera{1.0f};
    json      pose_json{{"position", json::array({position->x, position->y, position->z})}};
    if (has_target) {
        const std::optional<glm::vec3> target = parse_json_vec3(args["target"]);
        const std::optional<glm::vec3> up     = args.contains("up") ? parse_json_vec3(args["up"]) : std::optional<glm::vec3>{glm::vec3{0.0f, 1.0f, 0.0f}};
        if (!target.has_value() || !up.has_value()) {
            return make_error_content("get_visible_entries: 'target' (and 'up' when given) must be finite [x, y, z]");
        }
        if (glm::length(target.value() - position.value()) < 1.0e-6f) {
            return make_error_content("get_visible_entries: 'position' and 'target' coincide");
        }
        world_from_camera = erhe::math::create_look_at(position.value(), target.value(), up.value());
        pose_json["target"] = json::array({target->x, target->y, target->z});
        pose_json["up"]     = json::array({up->x, up->y, up->z});
    } else {
        const std::optional<glm::quat> orientation = parse_json_quat_xyzw(args["orientation"]);
        if (!orientation.has_value()) {
            return make_error_content("get_visible_entries: 'orientation' must be a finite non-zero quaternion [x, y, z, w]");
        }
        // The camera looks down its -Z axis.
        world_from_camera = glm::mat4_cast(orientation.value());
        world_from_camera[3] = glm::vec4{position.value(), 1.0f};
        pose_json["orientation"] = json::array({orientation->x, orientation->y, orientation->z, orientation->w});
    }
    const float fov_y_degrees = args.value("fov_y_degrees", 60.0f);
    const float z_near        = args.value("near", 0.03f);
    const float z_far         = args.value("far", 200.0f);
    if (!(fov_y_degrees > 0.0f) || !(fov_y_degrees < 180.0f) || !(z_near > 0.0f) || !(z_far > z_near)) {
        return make_error_content("get_visible_entries: need 0 < fov_y_degrees < 180 and 0 < near < far");
    }
    const bool scene_only = args.value("scene_only", true);

    const std::shared_ptr<erhe::scene::Camera> camera = std::make_shared<erhe::scene::Camera>("get_visible_entries camera");
    camera->set_projection_type   (erhe::scene::Projection::Type::perspective_vertical);
    camera->set_fov_y             (glm::radians(fov_y_degrees));
    camera->set_perspective_z_near(z_near);
    camera->set_perspective_z_far (z_far);
    camera->set_parent_from_node  (world_from_camera);

    m_scene_id_capture = std::make_unique<Scene_id_capture>(
        m_context,
        Scene_id_capture_create_info{
            .scene_root = scene_root,
            .camera     = erhe::scene::Camera_snapshot{*camera},
            .width      = width,
            .height     = height,
            .content    = scene_only ? Scene_id_capture_content::scene_only : Scene_id_capture_content::viewport
        }
    );
    pose_json["fov_y_degrees"] = fov_y_degrees;
    pose_json["near"]          = z_near;
    pose_json["far"]           = z_far;
    m_scene_id_header = json{
        {"scene_name", scene_root->get_name()},
        {"width",      width},
        {"height",     height},
        {"scene_only", scene_only},
        {"camera",     pose_json}
    };
    m_scene_id_request     = m_current_request;
    m_scene_id_enqueued_at = m_current_request->enqueued_at;
    m_defer_current_request = true;
    return {};
}

} // namespace editor

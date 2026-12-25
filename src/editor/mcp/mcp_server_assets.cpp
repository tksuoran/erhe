// Mcp_server asset-manager tools (Phase R1): query_asset_manager plus the
// acquire_asset / release_asset / unload_asset test hooks that drive the
// manager's debug holds, so usership bookkeeping and unload refusal /
// exclusivity verification are exercisable headless. set_tool_asset (Phase
// R3) drives the tool-held Asset_references the same way. asset_fetch /
// cancel_asset_fetch / get_asset_fetch_status drive Asset_fetch.
// Split out of mcp_server.cpp; shares helpers via mcp_server_shared.hpp.

#include "mcp/mcp_server.hpp"
#include "mcp/mcp_server_shared.hpp"
#include "json_read.hpp"

#include "app_context.hpp"
#include "assets/asset_fetch.hpp"
#include "assets/asset_key.hpp"
#include "assets/asset_manager.hpp"
#include "assets/asset_reference.hpp"
#include "assets/asset_workflow.hpp"
#include "brushes/brush.hpp"
#include "brushes/brush_tool.hpp"
#include "content_library/content_library.hpp"
#include "parsers/gltf.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_save_service.hpp"
#include "tools/material_paint_tool.hpp"
#include "level/kit_item.hpp"
#include "windows/inventory_window.hpp"

#include "erhe_item/item.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/scene.hpp"

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <filesystem>
#include <limits>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

namespace editor {

using namespace mcp_server_detail;

namespace {

auto asset_key_to_json(const Asset_key& key) -> json
{
    return {
        {"scope", c_str(key.scope)},
        {"type",  c_str(key.type)},
        {"path",  key.path},
        {"uid",   key.uid},
        {"name",  key.name}
    };
}

// Builds an Asset_key from the shared tool arguments {scope, type, path,
// uid, name}. Returns false with error set when scope or type is missing /
// unknown.
auto asset_fetch_status_to_json(const Asset_fetch_status& status, const bool running) -> json
{
    return {
        {"state",         c_str(status.state)},
        {"running",       running},
        {"source",        status.source_name},
        {"archive_index", status.archive_index},
        {"archive_count", status.archive_count},
        {"file_index",    status.file_index},
        {"file_count",    status.file_count},
        {"bytes_done",    status.bytes_done},
        {"bytes_total",   status.bytes_total},
        {"message",       status.message}
    };
}

auto parse_asset_key_args(const json& args, Asset_key& out_key, std::string& out_error) -> bool
{
    const std::string scope_text = args.value("scope", "");
    const std::string type_text  = args.value("type", "");
    out_key.scope = parse_asset_scope(scope_text);
    out_key.type  = parse_asset_type(type_text);
    out_key.path  = args.value("path", "");
    out_key.uid   = args.value("uid", "");
    out_key.name  = args.value("name", "");
    if (out_key.scope == Asset_scope::none) {
        out_error = "'scope' must be one of: builtin, scene_local, file";
        return false;
    }
    if (out_key.type == Asset_type::none) {
        out_error = "'type' must be one of: brush, material, animation, mesh";
        return false;
    }
    return true;
}

}

auto Mcp_server::query_asset_manager(const json& args) -> std::string
{
    static_cast<void>(args);
    Asset_manager* asset_manager = m_context.asset_manager;
    if (asset_manager == nullptr) {
        return make_error_content("Asset manager not available");
    }

    json assets = json::array();
    for (const Asset_info& info : asset_manager->inspect_assets()) {
        json entry = asset_key_to_json(info.key);
        entry["user_count"] = info.user_labels.size();
        entry["users"]      = info.user_labels;
        assets.push_back(std::move(entry));
    }

    json containers = json::array();
    for (const Asset_container_info& info : asset_manager->inspect_containers()) {
        json entry = {
            {"id",              info.id},
            {"path",            info.path},
            {"brush_count",     info.brush_count},
            {"material_count",  info.material_count},
            {"animation_count", info.animation_count},
            {"errors",          info.errors},
            {"dirty",           info.dirty},
            {"open_as_scene",   info.open_as_scene},
            {"session",         info.session}
        };
        if (info.open_as_scene) {
            entry["scene_name"] = info.scene_name;
        }
        containers.push_back(std::move(entry));
    }

    json debug_holds = json::array();
    for (const auto& [hold_name, reference] : asset_manager->get_debug_holds()) {
        json entry = {
            {"hold_name", hold_name},
            {"key",       asset_key_to_json(reference.get_key())},
            {"state",     c_str(reference.get_state())}
        };
        const std::shared_ptr<erhe::Item_base>& item = reference.get();
        if (item) {
            entry["item_id"]   = item->get_id();
            entry["item_name"] = item->get_name();
        }
        debug_holds.push_back(std::move(entry));
    }

    const json result = {
        {"assets",      assets},
        {"containers",  containers},
        {"debug_holds", debug_holds}
    };
    return make_json_content(result).dump();
}

auto Mcp_server::action_asset_fetch(const json& args) -> std::string
{
    Asset_fetch* asset_fetch = m_context.asset_fetch;
    if (asset_fetch == nullptr) {
        return make_error_content("asset_fetch: Asset_fetch not available");
    }
    const std::string source_id = args.value("source", "");
    Asset_fetch_source source;
    if (source_id == "bistro") {
        source = get_bistro_fetch_source();
    } else if (source_id == "intel_sponza") {
        source = get_intel_sponza_fetch_source();
    } else if (source_id == "khronos_sponza") {
        source = get_khronos_sponza_fetch_source();
    } else {
        return make_error_content("asset_fetch: 'source' must be one of: bistro, intel_sponza, khronos_sponza");
    }
    if (asset_fetch->is_running()) {
        return make_error_content(fmt::format("asset_fetch: a fetch of {} is running", asset_fetch->get_status().source_name));
    }
    asset_fetch->fetch(source);
    return make_json_content(asset_fetch_status_to_json(asset_fetch->get_status(), asset_fetch->is_running())).dump();
}

auto Mcp_server::action_cancel_asset_fetch(const json&) -> std::string
{
    Asset_fetch* asset_fetch = m_context.asset_fetch;
    if (asset_fetch == nullptr) {
        return make_error_content("cancel_asset_fetch: Asset_fetch not available");
    }
    if (!asset_fetch->is_running()) {
        return make_error_content("cancel_asset_fetch: no fetch is running");
    }
    asset_fetch->request_cancel();
    return make_json_content(asset_fetch_status_to_json(asset_fetch->get_status(), asset_fetch->is_running())).dump();
}

auto Mcp_server::query_asset_fetch_status(const json&) -> std::string
{
    Asset_fetch* asset_fetch = m_context.asset_fetch;
    if (asset_fetch == nullptr) {
        return make_error_content("get_asset_fetch_status: Asset_fetch not available");
    }
    return make_json_content(asset_fetch_status_to_json(asset_fetch->get_status(), asset_fetch->is_running())).dump();
}

auto Mcp_server::action_acquire_asset(const json& args) -> std::string
{
    Asset_manager* asset_manager = m_context.asset_manager;
    if (asset_manager == nullptr) {
        return make_error_content("Asset manager not available");
    }
    const std::string hold_name = args.value("hold_name", "");
    if (hold_name.empty()) {
        return make_error_content("'hold_name' is required");
    }
    Asset_key   key;
    std::string error;
    if (!parse_asset_key_args(args, key, error)) {
        return make_error_content(error);
    }
    const std::shared_ptr<erhe::Item_base> item = asset_manager->debug_acquire(hold_name, key, error);
    if (!item) {
        return make_error_content("acquire failed: " + error);
    }
    const json result = {
        {"hold_name", hold_name},
        {"key",       asset_key_to_json(key)},
        {"item_id",   item->get_id()},
        {"item_name", item->get_name()},
        {"item_uid",  item->get_gltf_uid()},
        {"item_type", std::string{item->get_type_name()}}
    };
    return make_json_content(result).dump();
}

auto Mcp_server::action_release_asset(const json& args) -> std::string
{
    Asset_manager* asset_manager = m_context.asset_manager;
    if (asset_manager == nullptr) {
        return make_error_content("Asset manager not available");
    }
    const std::string hold_name = args.value("hold_name", "");
    if (hold_name.empty()) {
        return make_error_content("'hold_name' is required");
    }
    const bool released = asset_manager->debug_release(hold_name);
    if (!released) {
        return make_error_content("no debug hold named '" + hold_name + "'");
    }
    return make_text_content("released debug hold '" + hold_name + "'").dump();
}

auto Mcp_server::action_unload_asset(const json& args) -> std::string
{
    Asset_manager* asset_manager = m_context.asset_manager;
    if (asset_manager == nullptr) {
        return make_error_content("Asset manager not available");
    }
    Asset_key   key;
    std::string error;
    if (!parse_asset_key_args(args, key, error)) {
        return make_error_content(error);
    }
    const Unload_result unload_result = asset_manager->request_unload(key, args.value("discard", false));
    json users = json::array();
    for (const Asset_user_info& user : unload_result.users) {
        users.push_back({
            {"label",      user.label},
            {"asset_name", user.asset_name}
        });
    }
    const json result = {
        {"ok",                   unload_result.ok},
        {"message",              unload_result.message},
        {"users",                users},
        {"undeclared_survivors", unload_result.undeclared_survivors}
    };
    if (!unload_result.ok) {
        json r = make_json_content(result);
        r["isError"] = true;
        return r.dump();
    }
    return make_json_content(result).dump();
}

// Phase R3 verification hook: set / clear the Brush_tool active brush or the
// Material_paint_tool material, so the tools' Asset_reference userships are
// exercisable headless (the interactive entry points - hotbar clicks,
// material pick, the properties combo - all need mouse input).
auto Mcp_server::action_set_tool_asset(const json& args) -> std::string
{
    const std::string tool_text  = args.value("tool", "");
    const std::string scene_name = args.value("scene_name", "");
    const std::string name       = args.value("name", "");

    // The tool names are the ones get_input_state and set_active_tool use.
    const bool is_brush_tool          = (tool_text == c_str(Mcp_tool::brush));
    const bool is_material_paint_tool = (tool_text == c_str(Mcp_tool::material_paint));
    if (!is_brush_tool && !is_material_paint_tool) {
        return make_error_content(fmt::format("'tool' must be one of: {}, {}", c_str(Mcp_tool::brush), c_str(Mcp_tool::material_paint)));
    }
    if (is_brush_tool && (m_context.brush_tool == nullptr)) {
        return make_error_content("Brush tool not available");
    }
    if (is_material_paint_tool && (m_context.material_paint_tool == nullptr)) {
        return make_error_content("Material paint tool not available");
    }

    if (name.empty()) {
        if (is_brush_tool) {
            m_context.brush_tool->clear_active_brush();
            return make_text_content("cleared brush tool active brush").dump();
        }
        m_context.material_paint_tool->set_material({});
        return make_text_content("cleared material paint tool material").dump();
    }

    auto* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<Content_library>& library = sr->get_content_library();

    if (is_brush_tool) {
        std::shared_ptr<Brush> brush;
        if (library) {
            for (const std::shared_ptr<Brush>& b : library->get_all<Brush>()) {
                if (b->get_name() == name) {
                    brush = b;
                    break;
                }
            }
        }
        if (!brush) {
            return make_error_content("Brush not found: " + name);
        }
        m_context.brush_tool->set_active_brush(brush);
        const json result = {
            {"tool",     c_str(Mcp_tool::brush)},
            {"asset",    brush->get_name()},
            {"asset_id", brush->get_id()}
        };
        return make_json_content(result).dump();
    }

    std::shared_ptr<erhe::primitive::Material> material;
    if (library) {
        for (const std::shared_ptr<erhe::primitive::Material>& m : library->get_all<erhe::primitive::Material>()) {
            if (m->get_name() == name) {
                material = m;
                break;
            }
        }
    }
    if (!material) {
        return make_error_content("Material not found: " + name);
    }
    m_context.material_paint_tool->set_material(material);
    const json result = {
        {"tool",     c_str(Mcp_tool::material_paint)},
        {"asset",    material->get_name()},
        {"asset_id", material->get_id()}
    };
    return make_json_content(result).dump();
}

auto Mcp_server::action_save_container(const json& args) -> std::string
{
    Asset_manager* asset_manager = m_context.asset_manager;
    if (asset_manager == nullptr) {
        return make_error_content("Asset manager not available");
    }
    const std::string path = args.value("path", "");
    if (path.empty()) {
        return make_error_content("Missing required 'path'");
    }
    const std::shared_ptr<Scene_root> scene_root = asset_manager->find_open_scene(std::filesystem::path{path});
    if (scene_root) {
        const std::string refusal = get_prepared_run_refusal(*scene_root, "Save");
        if (!refusal.empty()) {
            return make_error_content("save_container: " + refusal);
        }
        return make_json_content(
            queue_save(Scene_save_job::save_scene, "save_container", scene_root, resolve_scene_save_path(*scene_root), Scene_save_source_binding::keep)
        ).dump();
    }
    std::string error;
    const bool ok = asset_manager->save_container(std::filesystem::path{path}, error);
    if (!ok) {
        return make_error_content(error);
    }
    return make_json_content({{"saved", true}, {"path", path}}).dump();
}

auto Mcp_server::action_set_inventory_slot(const json& args) -> std::string
{
    for (const auto& [key, value] : args.items()) {
        static constexpr std::array<std::string_view, 7> accepted{"section", "slot_index", "clear", "item_id", "kit_item", "scene_name", "tool"};
        if (std::find(accepted.begin(), accepted.end(), key) == accepted.end()) {
            return make_error_content("set_inventory_slot: unrecognized argument '" + key + "' (accepted: section, slot_index, clear, item_id, kit_item, scene_name, tool)");
        }
    }
    if (m_context.inventory_window == nullptr) {
        return make_error_content("Inventory window not available");
    }
    if (m_context.asset_manager == nullptr) {
        return make_error_content("Asset manager not available");
    }
    if (!args.contains("slot_index") || !args["slot_index"].is_number_integer()) {
        return make_error_content("Missing required 'slot_index'");
    }
    int slot_index = 0;
    const std::string slot_error = read_integer(args, "slot_index", 0, std::numeric_limits<int>::max(), slot_index);
    if (!slot_error.empty()) {
        return make_error_content("set_inventory_slot: " + slot_error);
    }
    Slot_drag_payload::Section section{Slot_drag_payload::Section::grid};
    const std::string section_error = read_inventory_section(args, section);
    if (!section_error.empty()) {
        return make_error_content("set_inventory_slot: " + section_error);
    }
    const char* const section_name = (section == Slot_drag_payload::Section::hotbar) ? "hotbar" : "grid";
    const int content_count = (args.value("clear", false) ? 1 : 0) + (args.contains("item_id") ? 1 : 0) + (args.contains("kit_item") ? 1 : 0) + (args.contains("tool") ? 1 : 0);
    if (content_count > 1) {
        return make_error_content("set_inventory_slot: give one of clear, item_id, kit_item and tool");
    }

    if (args.value("clear", false)) {
        if (!m_context.inventory_window->adopt_into_slot(section, slot_index, {})) {
            return make_error_content("slot_index out of range");
        }
        return make_json_content({{"section", section_name}, {"slot_index", slot_index}, {"cleared", true}}).dump();
    }

    if (args.contains("kit_item")) {
        Kit_item item;
        const std::string error = read_kit_item_json(args.at("kit_item"), args.value("scene_name", ""), item);
        if (!error.empty()) {
            return make_error_content("set_inventory_slot: " + error);
        }
        if (!m_context.inventory_window->set_kit_item_slot(section, slot_index, item)) {
            return make_error_content("slot_index out of range");
        }
        return make_json_content({{"section", section_name}, {"slot_index", slot_index}, {"kit_item", kit_item_json(item)}}).dump();
    }

    if (args.contains("tool")) {
        const json& tool_name = args.at("tool");
        Tool* tool = nullptr;
        if (!tool_name.is_null()) {
            const std::optional<Mcp_tool> mcp_tool = tool_name.is_string() ? find_mcp_tool(tool_name.get<std::string>()) : std::optional<Mcp_tool>{};
            tool = mcp_tool.has_value() ? get_mcp_tool(m_context, mcp_tool.value()) : nullptr;
            if (tool == nullptr) {
                return make_error_content("set_inventory_slot: tool must be a toolbox tool name of set_active_tool or null, not " + tool_name.dump());
            }
        }
        if (!m_context.inventory_window->set_tool_slot(section, slot_index, tool)) {
            return make_error_content("slot_index out of range");
        }
        return make_json_content({{"section", section_name}, {"slot_index", slot_index}, {"tool", get_mcp_tool_name(m_context, tool)}}).dump();
    }

    if (!args.contains("item_id") || !args["item_id"].is_number_integer()) {
        return make_error_content("Missing required 'item_id' (or pass 'clear': true, 'kit_item' or 'tool')");
    }
    const std::size_t item_id = static_cast<std::size_t>(args["item_id"].get<std::int64_t>());
    const std::shared_ptr<erhe::Item_base> item = m_context.asset_manager->find_loaded_by_id(item_id);
    if (!item) {
        return make_error_content(fmt::format("No manager-known asset with item id {}", item_id));
    }
    if (!m_context.inventory_window->adopt_into_slot(section, slot_index, item)) {
        return make_error_content("slot_index out of range or item is not a brush / material");
    }
    // The written v4 slot key is exactly make_key of the adopted item -
    // returned here so key-flip legs verify scope / path / uid without
    // reading the autosaved config file.
    return make_json_content({
        {"section",    section_name},
        {"slot_index", slot_index},
        {"item_name",  item->get_name()},
        {"item_id",    item->get_id()},
        {"key",        asset_key_to_json(m_context.asset_manager->make_key(*item))}
    }).dump();
}

// --- R7 asset workflow verbs ------------------------------------------------

auto Mcp_server::action_load_asset_file(const json& args) -> std::string
{
    Asset_manager* asset_manager = m_context.asset_manager;
    if (asset_manager == nullptr) {
        return make_error_content("Asset manager not available");
    }
    const std::string path_str = args.value("path", "");
    if (path_str.empty()) {
        return make_error_content("'path' is required");
    }
    std::string error;
    const std::shared_ptr<Asset_container_record> record = asset_manager->get_or_load_container(std::filesystem::path{path_str}, error);
    if (!record) {
        return make_error_content("load failed: " + error);
    }
    return make_json_content({
        {"id",              record->id},
        {"path",            record->display_path},
        {"material_count",  record->materials.items.size()},
        {"animation_count", record->animations.items.size()},
        {"open_as_scene",   record->is_open_as_scene()},
        {"errors",          record->errors}
    }).dump();
}

auto Mcp_server::action_reference_asset_into_scene(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::string path_str = args.value("path", "");
    if (path_str.empty()) {
        return make_error_content("'path' is required");
    }
    const Asset_key key{
        .scope = Asset_scope::file,
        .type  = Asset_type::material,
        .path  = path_str,
        .uid   = args.value("uid", ""),
        .name  = args.value("name", ""),
    };
    std::string error;
    const std::shared_ptr<erhe::primitive::Material> material = reference_material_into_scene(m_context, *scene_root, key, error);
    if (!material) {
        return make_error_content("reference failed: " + error);
    }
    return make_json_content({
        {"scene_name",    scene_name},
        {"material_name", material->get_name()},
        {"material_id",   material->get_id()},
        {"material_uid",  material->get_gltf_uid()},
        {"key",           asset_key_to_json(m_context.asset_manager->make_key(*material))}
    }).dump();
}

namespace {

// Shared scene-library material lookup for the make-external /
// make-internal verbs: material_id (the scene's library first, then any
// manager-known material) takes precedence over material_name (searched in
// the scene's library).
auto find_verb_material(
    App_context& context,
    Scene_root&  scene_root,
    const json&  args,
    std::string& out_error
) -> std::shared_ptr<erhe::primitive::Material>
{
    const std::shared_ptr<Content_library> library = scene_root.get_content_library();
    if (args.contains("material_id")) {
        const std::size_t material_id = args.value("material_id", std::size_t{0});
        if (library) {
            std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
            for (const std::shared_ptr<erhe::primitive::Material>& material : library->get_all<erhe::primitive::Material>()) {
                if (material && (material->get_id() == material_id)) {
                    return material;
                }
            }
        }
        if (context.asset_manager != nullptr) {
            const std::shared_ptr<erhe::primitive::Material> material =
                std::dynamic_pointer_cast<erhe::primitive::Material>(context.asset_manager->find_loaded_by_id(material_id));
            if (material) {
                return material;
            }
        }
        out_error = fmt::format("no material with item id {}", material_id);
        return {};
    }
    const std::string material_name = args.value("material_name", "");
    if (material_name.empty()) {
        out_error = "'material_id' or 'material_name' is required";
        return {};
    }
    if (library) {
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
        for (const std::shared_ptr<erhe::primitive::Material>& material : library->get_all<erhe::primitive::Material>()) {
            if (material && (material->get_name() == material_name)) {
                return material;
            }
        }
    }
    out_error = fmt::format("scene '{}' has no library material named '{}'", scene_root.get_name(), material_name);
    return {};
}

}

auto Mcp_server::action_make_asset_external(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::string path_str = args.value("path", "");
    if (path_str.empty()) {
        return make_error_content("'path' is required");
    }
    std::string error;
    const std::shared_ptr<erhe::primitive::Material> material = find_verb_material(m_context, *scene_root, args, error);
    if (!material) {
        return make_error_content(error);
    }
    if (!make_material_external(m_context, *scene_root, material, std::filesystem::path{path_str}, error)) {
        return make_error_content("make-external failed: " + error);
    }
    return make_json_content({
        {"scene_name",    scene_name},
        {"material_name", material->get_name()},
        {"material_id",   material->get_id()},
        {"key",           asset_key_to_json(m_context.asset_manager->make_key(*material))}
    }).dump();
}

auto Mcp_server::action_make_asset_internal(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    std::string error;
    const std::shared_ptr<erhe::primitive::Material> material = find_verb_material(m_context, *scene_root, args, error);
    if (!material) {
        return make_error_content(error);
    }
    const std::shared_ptr<erhe::primitive::Material> copy = make_material_internal(m_context, *scene_root, material, error);
    if (!copy) {
        return make_error_content("make-internal failed: " + error);
    }
    return make_json_content({
        {"scene_name",         scene_name},
        {"material_name",      copy->get_name()},
        {"material_id",        copy->get_id()},
        {"shared_material_id", material->get_id()}
    }).dump();
}

}

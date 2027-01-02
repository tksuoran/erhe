// Mcp_server scene action tools (select, transform, brush, shapes, nodes, lights, cameras, reparent, lock, tags).
// Split out of mcp_server.cpp; shares helpers via mcp_server_shared.hpp.

#include "app_scenes.hpp"
#include "mcp/mcp_server.hpp"
#include "animation/pose_adoption.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "editor_item_bits.hpp"
#include "mcp/mcp_server_shared.hpp"
#include "json_read.hpp"
#include "geometry_graph/nodes/mesh_count.hpp"

#include "app_context.hpp"
#include "app_settings.hpp"
#include "brushes/brush.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/lod_config_serialization.hpp"
#include "config/generated/scene_export_settings_serialization.hpp"
#include "config/generated/shadow_bias_mode.hpp"
#include "config/generated/shadow_cull_mode.hpp"
#include "config/generated/shadow_filter_mode.hpp"
#include "config/generated/light_shading_mode.hpp"
#include "config/generated/specular_anti_aliasing_mode.hpp"
#include "config/generated/shadow_technique_mode.hpp"
#include "config/generated/shader_variant_path_setting.hpp"
#include "content_library/content_library.hpp"
#include "create/create_box.hpp"
#include "create/create_capsule.hpp"
#include "create/create_cone.hpp"
#include "create/create_torus.hpp"
#include "create/create_uv_sphere.hpp"
#include "erhe_geometry/shapes/sphere.hpp"
#include "app_message_bus.hpp"
#include "app_rendering.hpp"
#include "editor_log.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "items.hpp"
#include "operations/compound_operation.hpp"
#include "operations/exclusivity_refusal.hpp"
#include "operations/geometry_operations.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/item_parent_change_operation.hpp"
#include "operations/merge_static_subtree_operation.hpp"
#include "operations/node_transform_operation.hpp"
#include "operations/operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/operations_window.hpp"
#include "operations/property_set_operation.hpp"
#include "operations/scene_settings_operation.hpp"
#include "physics/physics_tool.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"
#include "level/level_kits.hpp"
#include "prefabs/instance_structure.hpp"
#include "time.hpp"
#include "renderers/lightmap_baker.hpp"
#include "renderers/lightmap_partitioner.hpp"
#include "renderers/lightmap_tile_io.hpp"
#include "renderers/shader_variant_service.hpp"
#include "rendergraph/shadow_render_node.hpp"
#include "windows/lightmap_texture_window.hpp"
#include "windows/lightmap_window.hpp"
#include "windows/viewport_config_window.hpp"
#include "windows/viewport_window.hpp"
#include "scene/child_prim_types.hpp"
#include "scene/generated/scene_settings_serialization.hpp"
#include "texture_graph/graph_bake_store.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/scene_commands.hpp"
#include "scene/item_lookup.hpp"
#include "scene/scene_root.hpp"
#include "terrain/terrain_system.hpp"
#include "scene/scene_settings_defaults.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "tools/clipboard.hpp"
#include "terrain/terrain.hpp"
#include "tools/selection_tool.hpp"
#include "transform/ik_drag.hpp"
#include "transform/node_edit.hpp"
#include "transform/transform_tool.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_geometry/operation/make_atlas.hpp"
#include "erhe_geometry/shapes/convex_hull.hpp"
#include "erhe_geometry/shapes/disc.hpp"
#include "erhe_geometry/shapes/regular_polygon.hpp"
#include "erhe_geometry/shapes/regular_polyhedron.hpp"
#include "erhe_geometry/shapes/sweep.hpp"
#include "erhe_gltf/gltf_item_flags.hpp"
#include "erhe_item/item.hpp"
#include "erhe_item/scope.hpp"
#include "erhe_log/log.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_primitive/build_info.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_primitive/primitive.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_scene_renderer/forward_renderer.hpp"
#include "erhe_scene_renderer/cull_classification.hpp"
#include "erhe_scene_renderer/shader_key.hpp"

#include <simdjson.h>

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <filesystem>
#include <iterator>
#include <memory>
#include <mutex>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

using namespace mcp_server_detail;

auto Mcp_server::action_set_graphics_settings(const json& args) -> std::string
{
    if (m_context.app_settings == nullptr) {
        return make_error_content("Editor settings are not available");
    }
    Graphics_settings& graphics = m_context.app_settings->graphics;
    if (args.contains("headlight_when_unlit")) {
        const json& value = args["headlight_when_unlit"];
        if (!value.is_boolean()) {
            return make_error_content("headlight_when_unlit must be a boolean");
        }
        graphics.headlight_when_unlit = value.get<bool>();
    }
    // Session-only render suppressions: they gate what the viewports draw for
    // the rest of this editor run and leave editor_settings.json alone.
    if (args.contains("sky_enabled")) {
        const json& value = args["sky_enabled"];
        if (!value.is_boolean()) {
            return make_error_content("sky_enabled must be a boolean");
        }
        graphics.sky_enabled = value.get<bool>();
    }
    if (args.contains("grid_visible")) {
        const json& value = args["grid_visible"];
        if (!value.is_boolean()) {
            return make_error_content("grid_visible must be a boolean");
        }
        graphics.grid_visible = value.get<bool>();
    }
    // Session-only, as the render suppressions: editor_settings.json keeps the stored path.
    if (args.contains("shader_variant_path")) {
        if (m_context.shader_variant_service == nullptr) {
            return make_error_content("The shader variant service is not available");
        }
        const json&                 value = args["shader_variant_path"];
        Shader_variant_path_setting path{};
        if (!value.is_string() || !from_string(value.get<std::string>(), path)) {
            return make_error_content("shader_variant_path must be one of: specialized_only, generic_then_specialized, generic_only, backend_default");
        }
        m_context.shader_variant_service->set_path(resolve_shader_variant_path(path));
    }
    json result = {
        {"headlight_when_unlit", graphics.headlight_when_unlit},
        {"sky_enabled",          graphics.sky_enabled},
        {"grid_visible",         graphics.grid_visible}
    };
    if (m_context.shader_variant_service != nullptr) {
        result["shader_variant_path"] = std::string{to_string(static_cast<Shader_variant_path_setting>(m_context.shader_variant_service->get_path()))};
    }
    return make_json_content(result).dump();
}

namespace {

// Reads an optional enum-valued argument by its enum value name. Returns an
// error message (empty on success or when the argument is absent).
template <typename T>
auto read_enum_argument(const json& args, const char* key, T& out) -> std::string
{
    if (!args.contains(key)) {
        return {};
    }
    const json& value = args[key];
    const erhe::codegen::Enum_info& enum_info = get_enum_info(static_cast<const T*>(nullptr));
    std::string valid_names;
    for (const erhe::codegen::Enum_value_info& value_info : enum_info.values) {
        if (!valid_names.empty()) {
            valid_names += ", ";
        }
        valid_names += value_info.name;
    }
    if (!value.is_string()) {
        return fmt::format("{} must be a string, one of: {}", key, valid_names);
    }
    const std::string name = value.get<std::string>();
    if (!from_string(name, out)) {
        return fmt::format("{}: unknown value '{}', expected one of: {}", key, name, valid_names);
    }
    return {};
}

auto read_int_argument(const json& args, const char* key, const int min_value, int& out) -> std::string
{
    if (!args.contains(key)) {
        return {};
    }
    const std::optional<std::int64_t> value = find_json_integer(args, key, min_value, std::numeric_limits<int>::max());
    if (!value.has_value()) {
        return fmt::format("{} must be an integer >= {}", key, min_value);
    }
    out = static_cast<int>(value.value());
    return {};
}

auto read_float_argument(const json& args, const char* key, float& out) -> std::string
{
    if (!args.contains(key)) {
        return {};
    }
    const json& value = args[key];
    if (!value.is_number()) {
        return fmt::format("{} must be a number", key);
    }
    out = value.get<float>();
    return {};
}

auto read_non_negative_float_argument(const json& args, const char* key, float& out) -> std::string
{
    if (!args.contains(key)) {
        return {};
    }
    const json& value = args[key];
    if (!value.is_number() || (value.get<float>() < 0.0f)) {
        return fmt::format("{} must be a number >= 0", key);
    }
    out = value.get<float>();
    return {};
}

} // anonymous namespace

auto Mcp_server::action_set_graphics_preset(const json& args) -> std::string
{
    if ((m_context.app_settings == nullptr) || (m_context.app_message_bus == nullptr)) {
        return make_error_content("Editor settings are not available");
    }
    Graphics_settings& graphics = m_context.app_settings->graphics;

    // Session-only: edit a copy of the preset in effect and apply it through
    // Graphics_settings::apply_preset(), the shared core of the Settings
    // window's on_graphics_preset_edited() path (limits clamp, change
    // broadcast -> shadow map reconfigure). Unlike that path this neither
    // edits the stored preset list nor marks it dirty, so
    // graphics_presets.json is not written. Every argument is validated
    // before anything is applied.
    Graphics_preset_entry preset = graphics.current_graphics_preset;
    std::string error;
    const auto check = [&error](std::string message) -> bool {
        if (message.empty()) {
            return true;
        }
        error = std::move(message);
        return false;
    };
    const bool args_ok =
        check(read_enum_argument (args, "shadow_filter",              preset.shadow_filter))              &&
        check(read_enum_argument (args, "shadow_bias",                preset.shadow_bias))                &&
        check(read_enum_argument (args, "shadow_technique",           preset.shadow_technique))           &&
        check(read_enum_argument (args, "shadow_cull_mode",           preset.shadow_cull_mode))           &&
        check(read_enum_argument (args, "light_shading",              preset.light_shading))              &&
        check(read_enum_argument (args, "specular_anti_aliasing",     preset.specular_anti_aliasing))     &&
        check(read_enum_argument (args, "lod_cpu_selection",          preset.lod_cpu_selection))          &&
        check(read_int_argument  (args, "shadow_resolution",       1, preset.shadow_resolution))          &&
        check(read_int_argument  (args, "shadow_depth_bits",       1, preset.shadow_depth_bits))          &&
        check(read_int_argument  (args, "point_shadow_resolution", 1, preset.point_shadow_resolution))    &&
        check(read_int_argument  (args, "shader_fp16_paths",       0, preset.shader_fp16_paths))           &&
        check(read_float_argument(args, "shadow_depth_bias_constant", preset.shadow_depth_bias_constant)) &&
        check(read_float_argument(args, "shadow_depth_bias_slope",    preset.shadow_depth_bias_slope))    &&
        check(read_non_negative_float_argument(args, "shadow_bias_texel_scale",  preset.shadow_bias_texel_scale))  &&
        check(read_non_negative_float_argument(args, "shadow_bias_origin_scale", preset.shadow_bias_origin_scale)) &&
        check(read_non_negative_float_argument(args, "shadow_normal_offset_texels", preset.shadow_normal_offset_texels)) &&
        check(read_non_negative_float_argument(args, "shadow_constant_bias_texels", preset.shadow_constant_bias_texels)) &&
        check(read_non_negative_float_argument(args, "lod_threshold_pixels",     preset.lod_threshold_pixels))     &&
        check(read_non_negative_float_argument(args, "lod_hysteresis_band",      preset.lod_hysteresis_band))      &&
        check(read_int_argument  (args, "lod_bias",                         -7, preset.lod_bias))                         &&
        check(read_int_argument  (args, "directional_shadow_light_count",     0, preset.directional_shadow_light_count))     &&
        check(read_int_argument  (args, "directional_unshadowed_light_count", 0, preset.directional_unshadowed_light_count)) &&
        check(read_int_argument  (args, "spot_shadow_light_count",            0, preset.spot_shadow_light_count))            &&
        check(read_int_argument  (args, "spot_unshadowed_light_count",        0, preset.spot_unshadowed_light_count))        &&
        check(read_int_argument  (args, "point_shadow_light_count",           0, preset.point_shadow_light_count))           &&
        check(read_int_argument  (args, "point_unshadowed_light_count",       0, preset.point_unshadowed_light_count));
    if (args.contains("shadow_enable")) {
        if (!args["shadow_enable"].is_boolean()) {
            return make_error_content("shadow_enable must be a boolean");
        }
        preset.shadow_enable = args["shadow_enable"].get<bool>();
    }
    if (args.contains("shadow_tint")) {
        if (!args["shadow_tint"].is_boolean()) {
            return make_error_content("shadow_tint must be a boolean");
        }
        preset.shadow_tint = args["shadow_tint"].get<bool>();
    }
    if (args.contains("flat_draw_color")) {
        if (!args["flat_draw_color"].is_boolean()) {
            return make_error_content("flat_draw_color must be a boolean");
        }
        preset.flat_draw_color = args["flat_draw_color"].get<bool>();
    }
    if (args.contains("lod_enabled")) {
        if (!args["lod_enabled"].is_boolean()) {
            return make_error_content("lod_enabled must be a boolean");
        }
        preset.lod_enabled = args["lod_enabled"].get<bool>();
    }
    if (!args_ok) {
        return make_error_content(error);
    }
    if (preset.lod_hysteresis_band > erhe::scene_renderer::max_lod_hysteresis_band) {
        return make_error_content(fmt::format("lod_hysteresis_band must be <= {}", erhe::scene_renderer::max_lod_hysteresis_band));
    }
    // shadow_depth_bits is a request, as in graphics_presets.json: any
    // positive value is accepted and choose_shadow_depth_format() resolves it
    // to the shadow map format Shadow_render_node::reconfigure() creates. The
    // reply reports that format and its ERHE_SHADOW_DEPTH_BITS axis value.
    if (args.contains("shadow_depth_bits") && (m_context.graphics_device != nullptr)) {
        if (choose_shadow_depth_format(*m_context.graphics_device, preset.shadow_depth_bits) == erhe::dataformat::Format::format_undefined) {
            return make_error_content(fmt::format("shadow_depth_bits {}: the device has no depth format", preset.shadow_depth_bits));
        }
    }
    std::optional<bool> use_draw_lists;
    if (args.contains("use_draw_lists")) {
        const json& value = args["use_draw_lists"];
        if (!value.is_boolean()) {
            return make_error_content("use_draw_lists must be a boolean");
        }
        use_draw_lists = value.get<bool>();
    }

    graphics.apply_limits(preset);
    graphics.apply_preset(preset, *m_context.app_message_bus);
    if (use_draw_lists.has_value()) {
        // Session-only as well: Editor_settings_config::use_draw_lists (and so
        // editor_settings.json) is left alone.
        m_context.app_settings->use_draw_lists_session_override = use_draw_lists;
    }

    const Graphics_preset_entry& in_effect = graphics.current_graphics_preset;
    const erhe::dataformat::Format shadow_map_format = (m_context.graphics_device != nullptr)
        ? choose_shadow_depth_format(*m_context.graphics_device, in_effect.shadow_depth_bits)
        : erhe::dataformat::Format::format_undefined;
    return make_json_content({
        {"preset_name",                in_effect.name},
        {"shadow_enable",              in_effect.shadow_enable},
        {"shadow_filter",              std::string{to_string(in_effect.shadow_filter)}},
        {"shadow_bias",                std::string{to_string(in_effect.shadow_bias)}},
        {"shadow_technique",           std::string{to_string(in_effect.shadow_technique)}},
        {"shadow_cull_mode",           std::string{to_string(in_effect.shadow_cull_mode)}},
        {"shadow_depth_bits",          in_effect.shadow_depth_bits},
        {"shadow_map_format",          std::string{erhe::dataformat::c_str(shadow_map_format)}},
        {"shadow_depth_bits_axis",     erhe::scene_renderer::get_shadow_depth_bits_axis(shadow_map_format)},
        {"shadow_resolution",          in_effect.shadow_resolution},
        {"shadow_depth_bias_constant", in_effect.shadow_depth_bias_constant},
        {"shadow_depth_bias_slope",    in_effect.shadow_depth_bias_slope},
        {"shadow_bias_texel_scale",    in_effect.shadow_bias_texel_scale},
        {"shadow_bias_origin_scale",   in_effect.shadow_bias_origin_scale},
        {"shadow_normal_offset_texels", in_effect.shadow_normal_offset_texels},
        {"shadow_constant_bias_texels", in_effect.shadow_constant_bias_texels},
        {"point_shadow_resolution",    in_effect.point_shadow_resolution},
        {"directional_shadow_light_count",     in_effect.directional_shadow_light_count},
        {"directional_unshadowed_light_count", in_effect.directional_unshadowed_light_count},
        {"spot_shadow_light_count",            in_effect.spot_shadow_light_count},
        {"spot_unshadowed_light_count",        in_effect.spot_unshadowed_light_count},
        {"point_shadow_light_count",           in_effect.point_shadow_light_count},
        {"point_unshadowed_light_count",       in_effect.point_unshadowed_light_count},
        {"light_shading",              std::string{to_string(in_effect.light_shading)}},
        {"specular_anti_aliasing",     std::string{to_string(in_effect.specular_anti_aliasing)}},
        {"flat_draw_color",            in_effect.flat_draw_color},
        {"shadow_tint",                in_effect.shadow_tint},
        {"shader_fp16_paths",          in_effect.shader_fp16_paths},
        {"lod_enabled",                in_effect.lod_enabled},
        {"lod_threshold_pixels",       in_effect.lod_threshold_pixels},
        {"lod_bias",                   in_effect.lod_bias},
        {"lod_hysteresis_band",        in_effect.lod_hysteresis_band},
        {"lod_cpu_selection",          std::string{to_string(in_effect.lod_cpu_selection)}},
        {"shader_float16",             (m_context.graphics_device != nullptr) && m_context.graphics_device->get_info().shader_float16},
        {"use_draw_lists",             m_context.app_settings->get_use_draw_lists()}
    }).dump();
}

auto Mcp_server::action_set_scene_settings(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    bool changed = false;
    if (args.contains("ambient_light")) {
        const json& value = args["ambient_light"];
        if (!value.is_array() || (value.size() < 3)) {
            json r = make_text_content("ambient_light must be an array of 3 or 4 numbers");
            r["isError"] = true;
            return r.dump();
        }
        // The ambient color is a registered property of the scene item, so
        // the write is recorded like set_item_property and is undoable. A
        // fourth number is accepted for the file form and ignored.
        const erhe::property::Dependency_property& ambient_property = *erhe::scene::Scene::ambient_light_property.get_ptr();
        erhe::scene::Scene& scene = sr->get_scene();
        m_context.operation_stack->queue(
            std::make_shared<Property_set_operation>(
                sr->get_scene_item(),
                ambient_property,
                scene.read_local_state(ambient_property),
                erhe::property::Local_state{
                    erhe::property::Property_value{
                        glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()}
                    }
                }
            )
        );
        changed = true;
    }
    if (args.contains("settings")) {
        const json& value = args["settings"];
        if (!value.is_object()) {
            json r = make_text_content("settings must be an object (Scene_settings shape; {} resets every group to the editor settings)");
            r["isError"] = true;
            return r.dump();
        }
        // Loud reject of unversioned sub-configs: the codegen deserializer
        // treats a missing _version as version 1 and SILENTLY drops every
        // added_in > 1 field (e.g. a versionless sky object loses
        // "enabled"). Hand-written MCP input must say which version it is.
        // export_settings is exempt: its fields merge over a complete object below.
        for (const auto& [key, sub] : value.items()) {
            if ((key != "export_settings") && sub.is_object() && !sub.empty() && !sub.contains("_version")) {
                json r = make_text_content(
                    "settings." + key + " has no _version; a versionless object deserializes as "
                    "version 1 and silently drops newer fields - add the config's current _version"
                );
                r["isError"] = true;
                return r.dump();
            }
        }
        // Default: replace semantics - the whole Scene_settings is rebuilt
        // from the given object, and a group it omits is reset to the editor
        // settings. With merge: true the given fields are deep-merged
        // (RFC 7386) over the CURRENT settings instead: an omitted field keeps
        // its value and a null resets its group - no client-side accumulator needed.
        json settings_value = value;
        migrate_scene_settings_json(settings_value);
        // Adding export settings copies the editor's defaults (R7.1): a given
        // export_settings object merges over the scene's own, else over that copy.
        const json::iterator given_export_settings = settings_value.find("export_settings");
        if ((given_export_settings != settings_value.end()) && given_export_settings->is_object()) {
            const std::optional<Scene_export_settings>& current = sr->get_scene_settings().export_settings;
            const Scene_export_settings& base = current.has_value() ? current.value() : m_context.editor_settings->export_settings;
            json merged_export_settings = json::parse(serialize(base, 0), nullptr, false);
            merged_export_settings.merge_patch(*given_export_settings);
            *given_export_settings = std::move(merged_export_settings);
        }
        if (args.value("merge", false)) {
            json current = json::parse(serialize(sr->get_scene_settings(), 0), nullptr, false);
            if (current.is_object()) {
                settings_value.erase("_version"); // of the given fields; a lower one would reset the newer fields of current
                current.merge_patch(settings_value);
                settings_value = std::move(current);
            }
        }
        for (const char* const group : {"sky", "wind", "grid", "physics", "shadow_frustum_fit", "camera_controls", "clear_color"}) {
            const json::iterator i = settings_value.find(group);
            if ((i != settings_value.end()) && i->is_null()) {
                settings_value.erase(i);
            }
        }
        Scene_settings new_settings{};
        reset_scene_settings_groups(new_settings, *m_context.editor_settings);
        const std::string            settings_text = settings_value.dump();
        simdjson::ondemand::parser   settings_parser;
        simdjson::padded_string      settings_padded{settings_text};
        simdjson::ondemand::document settings_document;
        simdjson::ondemand::object   settings_object;
        const bool ok =
            (settings_parser.iterate(settings_padded).get(settings_document) == simdjson::SUCCESS) &&
            (settings_document.get_object().get(settings_object) == simdjson::SUCCESS) &&
            (deserialize(settings_object, new_settings) == simdjson::SUCCESS);
        if (!ok) {
            json r = make_text_content("settings did not deserialize as Scene_settings");
            r["isError"] = true;
            return r.dump();
        }
        if (!is_same_scene_settings(sr->get_scene_settings(), new_settings)) {
            const std::shared_ptr<Scene_settings_operation> operation = std::make_shared<Scene_settings_operation>(
                sr->shared_from_this(), sr->get_scene_settings(), std::move(new_settings), "Set settings"
            );
            if (m_context.operation_stack->execute_now(operation) == Operation_outcome::refused) {
                return make_error_content("set_scene_settings: " + operation->get_error());
            }
        }
        changed = true;
    }
    return make_json_content({
        {"updated",    changed},
        {"scene_name", sr->get_name()}
    }).dump();
}

auto Mcp_server::action_select_variant(const json& args) -> std::string
{
    const std::string scene_name   = args.value("scene_name", "");
    const std::string variant_name = args.value("variant_name", "");
    // An empty enclosing block is a set the prim declares itself, which is
    // every set of a file that nests none (doc/erhe/usd_compatibility_design.md
    // section 6, "Variant opinions a variant set does not carry").
    const Variant_set_key key{
        .prim_path              = args.value("prim_path", ""),
        .set_name               = args.value("set_name", ""),
        .enclosing_set_name     = args.value("enclosing_set_name", ""),
        .enclosing_variant_name = args.value("enclosing_variant_name", "")
    };
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    // An empty prim_path is the scene's root prim, which is what carries a
    // glTF asset's one variant set (doc/erhe/usd_compatibility_design.md X4).
    if (key.set_name.empty() || variant_name.empty()) {
        json r = make_text_content("set_name and variant_name are required");
        r["isError"] = true;
        return r.dump();
    }
    const std::string error = sr->select_variant(m_context, key, variant_name, Scene_root::Variant_switch_mode::undoable);
    if (!error.empty()) {
        json r = make_text_content(error);
        r["isError"] = true;
        return r.dump();
    }
    return make_json_content({
        {"queued",                 true},
        {"scene_name",             sr->get_name()},
        {"prim_path",              key.prim_path},
        {"set_name",               key.set_name},
        {"enclosing_set_name",     key.enclosing_set_name},
        {"enclosing_variant_name", key.enclosing_variant_name},
        {"variant_name",           variant_name}
    }).dump();
}

auto Mcp_server::action_select_items(const json& args) -> std::string
{
    if (!m_context.selection) {
        json r = make_text_content("Selection system not available");
        r["isError"] = true;
        return r.dump();
    }

    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    const json ids_json = args.value("ids", json::array());
    std::set<std::size_t> target_ids;
    for (const auto& id_val : ids_json) {
        if (id_val.is_number_unsigned() || id_val.is_number_integer()) {
            target_ids.insert(to_integer<std::size_t>(id_val, "ids"));
        }
    }

    // Item paths (doc/erhe/usd_compatibility_design.md M1) name the same items ids
    // do; a text without '/' is taken as a name, as it is everywhere else.
    const json paths_json = args.value("paths", json::array());
    std::vector<std::shared_ptr<erhe::Item_base>> items_by_path;
    for (const json& path_value : paths_json) {
        if (!path_value.is_string()) {
            continue;
        }
        const std::string path = path_value.get<std::string>();
        const std::shared_ptr<erhe::Item_base> item = find_item_in_scene_by_reference(*sr, path);
        if (!item) {
            json r = make_text_content("Item not found with name or path: " + path);
            r["isError"] = true;
            return r.dump();
        }
        items_by_path.push_back(item);
    }

    // Mirrors the UI's scoped selection semantics: selecting (or clearing)
    // in one scene leaves other scenes' selections untouched, and the
    // selection change makes the target scene the active scene.
    if (target_ids.empty() && items_by_path.empty()) {
        m_context.selection->clear_selection(static_cast<erhe::Item_host*>(sr));
        return make_text_content("Selection cleared in scene: " + sr->get_name()).dump();
    }

    std::vector<std::shared_ptr<erhe::Item_base>> items_to_select = find_items_by_ids(*sr, target_ids);
    for (const std::shared_ptr<erhe::Item_base>& item : items_by_path) {
        const bool already_listed = std::find(items_to_select.begin(), items_to_select.end(), item) != items_to_select.end();
        if (!already_listed) {
            items_to_select.push_back(item);
        }
    }
    // The last listed item is the active item by construction (every
    // add_to_selection activates); an explicit `active` argument names
    // another one of the listed items (doc/editor/active_item.md D8).
    std::shared_ptr<erhe::Item_base> active_item;
    if (args.contains("active")) {
        const json& active_value = args.at("active");
        if (active_value.is_number_unsigned() || active_value.is_number_integer()) {
            const std::size_t active_id = to_integer<std::size_t>(active_value, "active");
            for (const std::shared_ptr<erhe::Item_base>& item : items_to_select) {
                if (item->get_id() == active_id) {
                    active_item = item;
                    break;
                }
            }
        } else if (active_value.is_string()) {
            const std::shared_ptr<erhe::Item_base> item = find_item_in_scene_by_reference(*sr, active_value.get<std::string>());
            const bool listed = item && (std::find(items_to_select.begin(), items_to_select.end(), item) != items_to_select.end());
            if (listed) {
                active_item = item;
            }
        }
        if (!active_item) {
            json r = make_text_content("active must name one of the listed items: " + active_value.dump());
            r["isError"] = true;
            return r.dump();
        }
    }

    {
        Scoped_selection_change selection_change{*m_context.selection};
        m_context.selection->clear_selection(static_cast<erhe::Item_host*>(sr));
        for (const std::shared_ptr<erhe::Item_base>& item : items_to_select) {
            m_context.selection->add_to_selection(item);
        }
        if (active_item) {
            m_context.selection->set_active_item(active_item);
        }
    }
    // A UI click both selects and focuses the scene's window; the focus part
    // activates the scene even when the selection itself did not change
    // (re-selecting an already-selected item produces no selection diff).
    // Mirror that here so select_items always activates the target scene.
    m_context.selection->set_active_scene_root(sr->shared_from_this());

    // The items now selected, a locked kit layout's child as its layout node.
    std::vector<std::shared_ptr<erhe::Item_base>> now_selected;
    for (const std::shared_ptr<erhe::Item_base>& item : items_to_select) {
        const std::shared_ptr<erhe::Item_base> selected = get_selectable(item);
        if (std::find(now_selected.begin(), now_selected.end(), selected) == now_selected.end()) {
            now_selected.push_back(selected);
        }
    }
    json selected = json::array();
    for (const auto& item : now_selected) {
        selected.push_back({
            {"name", item->get_name()},
            {"type", std::string{item->get_type_name()}},
            {"id",   item->get_id()}
        });
    }

    json result = {
        {"selected_count", static_cast<int>(now_selected.size())},
        {"items",          selected}
    };
    const std::shared_ptr<erhe::Item_base> resulting_active = m_context.selection->get_active_item();
    if (resulting_active) {
        result["active_item"] = {
            {"name", resulting_active->get_name()},
            {"type", std::string{resulting_active->get_type_name()}},
            {"id",   resulting_active->get_id()}
        };
    }
    return make_json_content(result).dump();
}

// Make one item the active item (doc/editor/active_item.md D8): the reference
// item commands act on. The item need not be selected, and this does not
// change the selection.
auto Mcp_server::action_set_active_item(const json& args) -> std::string
{
    if (!m_context.selection) {
        json r = make_text_content("Selection system not available");
        r["isError"] = true;
        return r.dump();
    }

    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    std::shared_ptr<erhe::Item_base> item;
    if (args.contains("id") && (args.at("id").is_number_unsigned() || args.at("id").is_number_integer())) {
        std::set<std::size_t> target_ids;
        target_ids.insert(to_integer<std::size_t>(args.at("id"), "id"));
        const std::vector<std::shared_ptr<erhe::Item_base>> found = find_items_by_ids(*sr, target_ids);
        if (!found.empty()) {
            item = found.front();
        }
    } else if (args.contains("path") && args.at("path").is_string()) {
        item = find_item_in_scene_by_reference(*sr, args.at("path").get<std::string>());
    } else {
        json r = make_text_content("set_active_item needs id or path");
        r["isError"] = true;
        return r.dump();
    }

    if (!item) {
        json r = make_text_content("Item not found in scene: " + sr->get_name());
        r["isError"] = true;
        return r.dump();
    }

    m_context.selection->set_active_item(item);

    return make_json_content({
        {"active_item", {
            {"name",     item->get_name()},
            {"type",     std::string{item->get_type_name()}},
            {"id",       item->get_id()},
            {"selected", m_context.selection->is_in_selection(item)}
        }}
    }).dump();
}

// The Operations window "Attach" button (doc/editor/active_item.md D6, Blender
// Ctrl-P): parent every node of the command target selection other than the
// active node under the active node, as one undoable compound operation.
auto Mcp_server::action_attach_selection_to_active(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.selection == nullptr) {
        return make_error_content("Selection system not available");
    }
    if (m_context.operations == nullptr) {
        return make_error_content("Operations not available");
    }
    const std::shared_ptr<erhe::Item_base> active_item = m_context.selection->get_active_item();
    if (!active_item) {
        return make_error_content("No active item to attach to");
    }
    if (const erhe::Hierarchy* const active_hierarchy = dynamic_cast<const erhe::Hierarchy*>(active_item.get()); active_hierarchy != nullptr) {
        if (const std::optional<std::string> refusal = locked_layout_child_refusal(*active_hierarchy); refusal.has_value()) {
            return make_error_content("attach_selection_to_active: " + refusal.value() + "; nothing was changed");
        }
    }
    m_context.operations->attach_selection_to_active();
    return make_json_content({
        {"queued", true},
        {"active_item", {
            {"name", active_item->get_name()},
            {"type", std::string{active_item->get_type_name()}},
            {"id",   active_item->get_id()}
        }}
    }).dump();
}

// Delete nodes (whole subtrees) by id and/or name - the MCP counterpart of
// Edit > Delete, undoable through the same Selection::delete_items path, but
// WITHOUT touching the user's selection. Built for partial-rebuild iteration:
// a creation script deletes one object's root group and rebuilds only that
// object instead of the whole scene.
auto Mcp_server::action_delete_nodes(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    std::set<std::size_t> target_ids;
    for (const auto& id_val : args.value("ids", json::array())) {
        if (id_val.is_number_unsigned() || id_val.is_number_integer()) {
            target_ids.insert(to_integer<std::size_t>(id_val, "ids"));
        }
    }
    std::set<std::string> target_names;
    for (const auto& name_val : args.value("names", json::array())) {
        if (name_val.is_string()) {
            target_names.insert(name_val.get<std::string>());
        }
    }
    if (target_ids.empty() && target_names.empty()) {
        json r = make_text_content("delete_nodes needs ids and/or names");
        r["isError"] = true;
        return r.dump();
    }

    std::vector<std::shared_ptr<erhe::Item_base>> items = find_items_by_ids(*sr, target_ids);
    if (!target_names.empty()) {
        std::set<std::size_t> have_ids;
        for (const auto& item : items) {
            have_ids.insert(item->get_id());
        }
        // Any prim of the tree by name, a Scope or a resource as readily as a
        // node (doc/erhe/usd_compatibility_design.md C5).
        const std::shared_ptr<erhe::scene::Node> root_node = sr->get_scene().get_root_node();
        if (root_node) {
            root_node->for_each<erhe::Hierarchy>(
                [&items, &have_ids, &target_names, &root_node](erhe::Hierarchy& prim) -> bool {
                    if ((&prim != root_node.get()) && (target_names.count(prim.get_name()) > 0) && (have_ids.count(prim.get_id()) == 0)) {
                        items.push_back(prim.shared_hierarchy_from_this());
                        have_ids.insert(prim.get_id());
                    }
                    return true;
                }
            );
        }
    }
    if (items.empty()) {
        json r = make_text_content("delete_nodes: no matching nodes");
        r["isError"] = true;
        return r.dump();
    }

    // Structure protection (doc/erhe/usd_compatibility_design.md X2): an item
    // inside a reference instance is not deleted (deleting the carrier
    // deletes the whole instance).
    for (const std::shared_ptr<erhe::Item_base>& item : items) {
        const std::optional<std::string> structure_refusal = instance_structure_refusal(*item);
        if (structure_refusal.has_value()) {
            log_mcp->info("delete_nodes refused: {}", structure_refusal.value());
            return make_error_content(structure_refusal.value());
        }
    }

    json deleted = json::array();
    for (const auto& item : items) {
        deleted.push_back({
            {"id",   item->get_id()},
            {"name", item->get_name()}
        });
    }
    const bool queued = m_context.selection->delete_items(items);
    return make_json_content({
        {"queued",  queued},
        {"deleted", deleted}
    }).dump();
}

// The Delete key of a viewport or hierarchy window, with the scene named instead of focused.
auto Mcp_server::action_delete_selected_scene_items(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    if (scene_name.empty()) {
        return make_error_content("delete_selected_scene_items needs scene_name");
    }
    Scene_root* const sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    json selected = json::array();
    for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_hosted_selection(static_cast<erhe::Item_host*>(sr))) {
        selected.push_back({
            {"id",   item->get_id()},
            {"name", item->get_name()}
        });
    }
    const bool queued = m_context.selection->delete_scene_selection(*sr);
    return make_json_content({
        {"queued",   queued},
        {"selected", selected}
    }).dump();
}

auto Mcp_server::action_set_item_flags(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const json ids_json = args.value("ids", json::array());
    std::set<std::size_t> target_ids;
    for (const auto& id_val : ids_json) {
        if (id_val.is_number_unsigned() || id_val.is_number_integer()) {
            target_ids.insert(to_integer<std::size_t>(id_val, "ids"));
        }
    }
    uint64_t flag_bits = 0;
    for (const auto& flag_val : args.value("flags", json::array())) {
        if (!flag_val.is_string()) {
            continue;
        }
        const uint64_t bit = erhe::gltf::persistent_item_flag_from_name(flag_val.get<std::string>());
        if (bit == 0) {
            json r = make_text_content("Unknown flag name: " + flag_val.get<std::string>());
            r["isError"] = true;
            return r.dump();
        }
        if ((bit & erhe::Item_flags::derived) != 0u) {
            json r = make_text_content(
                "'" + flag_val.get<std::string>() + "' is a property (visible / shadow_cast / lightmapped, inherited down the node tree); use set_item_property with value true / false"
            );
            r["isError"] = true;
            return r.dump();
        }
        flag_bits |= bit;
    }
    if ((flag_bits == 0) || target_ids.empty()) {
        json r = make_text_content("Give ids and at least one persistent flag name (e.g. \"no_transform_update\", \"lock_edit\")");
        r["isError"] = true;
        return r.dump();
    }
    const bool enabled = args.value("enabled", true);

    const std::vector<std::shared_ptr<erhe::Item_base>> flag_items = find_items_by_ids(*sr, target_ids);
    if (const std::optional<std::string> refusal = read_only_part_refusal_of_any(std::span<const std::shared_ptr<erhe::Item_base>>{flag_items}); refusal.has_value()) {
        return make_error_content("set_item_flags: " + refusal.value() + "; nothing was changed");
    }
    json updated = json::array();
    for (const std::shared_ptr<erhe::Item_base>& item : flag_items) {
        // Mesh-scoped flags live on the Mesh prim; a Node id resolves to its
        // mesh so callers can pass the ids that get_scene_nodes returns.
        std::shared_ptr<erhe::Item_base> target = item;
        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(item);
        if (mesh) {
            target = mesh;
        }
        if (enabled) {
            target->enable_flag_bits(flag_bits);
        } else {
            target->disable_flag_bits(flag_bits);
        }
        if ((flag_bits & Editor_item_flags::navigation_seed) != 0u) {
            notify_navigation_seed_changed(target);
        }
        updated.push_back({
            {"id",    target->get_id()},
            {"name",  target->get_name()},
            {"type",  std::string{target->get_type_name()}},
            {"flags", erhe::Item_flags::to_string(target->get_flag_bits())}
        });
    }
    return make_json_content({
        {"enabled", enabled},
        {"updated", updated}
    }).dump();
}

auto Mcp_server::action_lightmap_bake_gbuffer(const json& args) -> std::string
{
    if (m_context.lightmap_baker == nullptr) {
        json r = make_text_content("Lightmap baker not available");
        r["isError"] = true;
        return r.dump();
    }
    if (!m_context.lightmap_baker->is_supported()) {
        json r = make_text_content("Lightmap G-buffer pipeline not available");
        r["isError"] = true;
        return r.dump();
    }
    // The bake reads the base variants (deferred ones get built,
    // doc/plans/gltf_fast_load.md "Item 10").
    request_deferred_base_builds_in_all_scenes(m_context);
    // The G-buffer targets are tile-sized and hold one spatial tile at a
    // time; raster every tile in turn so multi-tile layouts are fully
    // exercised, writing per-tile debug PNGs (suffix _tile<N> on multi-
    // tile layouts) after each tile's bake while its data is resident.
    const Lightmap_baker::Atlas_layout& layout = m_context.lightmap_baker->get_layout();
    const std::string debug_png_base = args.value("debug_png_base", "");
    json files       = json::array();
    int  baked_tiles = 0;
    bool pngs_ok     = !debug_png_base.empty();
    for (int tile = 0; tile < layout.get_tile_count(); ++tile) {
        if (!m_context.lightmap_baker->bake_gbuffer(tile)) {
            continue;
        }
        ++baked_tiles;
        if (!debug_png_base.empty()) {
            const std::string base = (layout.get_tile_count() > 1)
                ? fmt::format("{}_tile{}", debug_png_base, tile)
                : debug_png_base;
            if (m_context.lightmap_baker->debug_write_gbuffer_pngs(base)) {
                files.push_back(base + "_position.png");
                files.push_back(base + "_normal.png");
            } else {
                pngs_ok = false;
            }
        }
    }
    if (baked_tiles == 0) {
        json r = make_text_content("G-buffer bake failed (no layout? run lightmap_prepare_tiles first)");
        r["isError"] = true;
        return r.dump();
    }
    json result{
        {"baked",       true},
        {"baked_tiles", baked_tiles},
        {"tile_count",  layout.get_tile_count()},
        {"width",       layout.width},
        {"height",      layout.height}
    };
    if (!debug_png_base.empty()) {
        result["debug_pngs_written"] = pngs_ok;
        result["files"]              = files;
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_lightmap_bake_direct(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    if (m_context.lightmap_baker == nullptr) {
        json r = make_text_content("Lightmap baker not available");
        r["isError"] = true;
        return r.dump();
    }
    request_deferred_base_builds_in_all_scenes(m_context);
    const bool baked = m_context.lightmap_baker->bake_direct(*sr);
    if (!baked) {
        json r = make_text_content("Direct bake failed (needs ray query, a packed atlas and a baked G-buffer - run lightmap_prepare_tiles + lightmap_bake_gbuffer first)");
        r["isError"] = true;
        return r.dump();
    }
    // Bind the fresh atlas for the forward passes so lightmapped draws
    // sample it (per-primitive scale/offset gates each draw); the render
    // phase picks it up from the frame packet.
    if (m_context.app_rendering != nullptr) {
        m_context.app_rendering->set_lightmap_texture(m_context.lightmap_baker->get_lightmap_texture());
    }
    json result{
        {"baked",  true},
        {"width",  m_context.lightmap_baker->get_layout().width},
        {"height", m_context.lightmap_baker->get_layout().height}
    };
    const std::string debug_png = args.value("debug_png", "");
    if (!debug_png.empty()) {
        const bool written = m_context.lightmap_baker->debug_write_lightmap_png(debug_png);
        result["debug_png_written"] = written;
        if (written) {
            result["file"] = debug_png;
        }
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_lightmap_set_baking(const json& args) -> std::string
{
    if (m_context.lightmap_baker == nullptr) {
        json r = make_text_content("Lightmap baker not available");
        r["isError"] = true;
        return r.dump();
    }
    Lightmap_baker& baker = *m_context.lightmap_baker;
    if (args.contains("enabled")) {
        // Disabling PAUSES: accumulation and sweep counts are kept and
        // re-enabling continues where it paused; reset is the restart.
        baker.set_baking_enabled(args.value("enabled", true));
    }
    if (args.value("reset", false)) {
        baker.request_reset();
    }
    if (args.value("single_iteration", false)) {
        baker.request_single_iteration();
    }
    json result{
        {"baking",     baker.is_baking_enabled()},
        {"sweeps",     baker.get_sweep_count()},
        {"cursor_row", baker.get_cursor_row()},
        {"width",      baker.get_layout().width},
        {"height",     baker.get_layout().height}
    };
    const std::string debug_png = args.value("debug_png", "");
    if (!debug_png.empty()) {
        const bool written = baker.debug_write_lightmap_png(debug_png);
        result["debug_png_written"] = written;
        if (written) {
            result["file"] = debug_png;
        }
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_lightmap_bake_to_disk(const json& args) -> std::string
{
    static_cast<void>(args);
    if ((m_context.lightmap_window == nullptr) || (m_context.lightmap_baker == nullptr)) {
        return make_error_content("Lightmap window / baker not available");
    }
    if (!m_context.lightmap_baker->is_bake_supported()) {
        return make_error_content("Lightmap ray-query pipeline not available");
    }
    if (m_context.lightmap_baker->is_offline_bake_active()) {
        return make_error_content("Offline bake already running");
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection ? m_context.selection->get_active_scene_root() : nullptr;
    if (!scene_root) {
        return make_error_content("No active scene");
    }
    if (!m_context.lightmap_window->start_bake_to_disk()) {
        return make_error_content("Failed to start bake-to-disk (no layout / no lightmapped meshes? check Lightmap window Problems)");
    }
    // Blocking run to completion: MCP-driven verification is headless, so
    // stalling this frame is fine (each offline_tick bakes one full tile).
    int guard = 0;
    while (m_context.lightmap_baker->is_offline_bake_active() && (guard++ < 100000)) {
        m_context.lightmap_baker->offline_tick(*scene_root.get());
    }
    const Lightmap_baker::Offline_progress& progress = m_context.lightmap_baker->get_offline_progress();
    const std::filesystem::path directory = Lightmap_tile_io::directory_for_scene(scene_root->get_source_path());
    return make_json_content({
        {"tiles_baked", progress.tiles_done},
        {"tile_count",  progress.tile_count},
        {"sweeps",      progress.target_sweeps},
        {"directory",   directory.string()},
        {"completed",   progress.tiles_done == progress.tile_count}
    }).dump();
}

auto Mcp_server::action_lightmap_save_all_tiles(const json& args) -> std::string
{
    static_cast<void>(args);
    if ((m_context.lightmap_window == nullptr) || (m_context.lightmap_baker == nullptr)) {
        return make_error_content("Lightmap window / baker not available");
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection ? m_context.selection->get_active_scene_root() : nullptr;
    if (!scene_root) {
        return make_error_content("No active scene");
    }
    const std::size_t saved      = m_context.lightmap_window->save_all_tiles();
    const int         tile_count = m_context.lightmap_baker->get_layout().get_tile_count();
    const std::filesystem::path directory = Lightmap_tile_io::directory_for_scene(scene_root->get_source_path());
    return make_json_content({
        {"saved",      saved},
        {"tile_count", tile_count},
        {"directory",  directory.string()}
    }).dump();
}

auto Mcp_server::action_lightmap_clear_tiles(const json& args) -> std::string
{
    static_cast<void>(args);
    if ((m_context.lightmap_window == nullptr) || (m_context.lightmap_baker == nullptr)) {
        return make_error_content("Lightmap window / baker not available");
    }
    const std::shared_ptr<Scene_root> scene_root = m_context.selection ? m_context.selection->get_active_scene_root() : nullptr;
    if (!scene_root) {
        return make_error_content("No active scene");
    }
    const std::filesystem::path directory = Lightmap_tile_io::directory_for_scene(scene_root->get_source_path());
    if (!m_context.lightmap_window->clear_all_tiles()) {
        return make_error_content("Clear failed (offline bake running?)");
    }
    return make_json_content({
        {"cleared",   true},
        {"directory", directory.string()}
    }).dump();
}

auto Mcp_server::action_lightmap_prepare_tiles(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    if ((m_context.lightmap_partitioner == nullptr) || (m_context.lightmap_baker == nullptr) || (m_context.editor_settings == nullptr)) {
        return make_error_content("Lightmap partitioner not available");
    }
    if (m_context.lightmap_partitioner->is_prepare_in_flight()) {
        return make_error_content("Prepare already in flight - poll get_async_status (lightmap_prepare) or lightmap_prepare_cancel first");
    }
    // In-flight guard: queued mesh operations swap source primitives when
    // the main thread executes them; a swap landing mid-prepare would clip
    // stale geometry.
    const std::size_t async_ops =
        m_context.get_async_in_flight_count();
    if (async_ops > 0) {
        return make_error_content(
            "Operations still in flight (" + std::to_string(async_ops) +
            ") - poll get_async_status until pending + running + queued_operations == 0, then retry"
        );
    }
    const Lightmap_config& config = m_context.editor_settings->lightmap;
    int tile_texture_size    = config.tile_texture_size;
    int resident_tile_budget = config.resident_tile_budget;
    // The baker brings the size to the sizes it has; the budget has the range of the Lightmap window.
    std::string integer_error = read_integer(args, "tile_texture_size", 1, std::numeric_limits<int>::max(), tile_texture_size);
    if (integer_error.empty()) {
        integer_error = read_integer(args, "resident_tile_budget", 1, 64, resident_tile_budget);
    }
    if (!integer_error.empty()) {
        return make_error_content(integer_error);
    }
    const Lightmap_partitioner::Params params{
        .min_face_texels  = config.uv_min_chart_texels,
        .hard_angles_deg  = config.hard_angles_deg,
        .gutter_texels    = config.uv_gutter_texels,
        .min_chart_texels = config.uv_min_chart_texels,
        .parameterizer    = static_cast<erhe::geometry::operation::Atlas_parameterizer>(std::clamp(config.uv_parameterizer, 0, 4)),
        .packer           = static_cast<erhe::geometry::operation::Atlas_packer>(std::clamp(config.uv_packer, 0, 2))
    };

    if (!args.value("wait", false)) {
        // Asynchronous default: launch and return immediately (the blocking
        // path exceeds the MCP request timeout on large scenes). Poll
        // get_async_status until pending + running + queued_operations == 0,
        // then read lightmap_prepare.last_result.
        const bool launched = m_context.lightmap_partitioner->request_prepare(*sr, params, tile_texture_size, resident_tile_budget);
        if (!launched) {
            return make_error_content("Prepare launch failed (no lightmapped meshes? check Lightmap window Problems)");
        }
        m_context.lightmap_partitioner->set_render_with_lightmaps(config.render_with_lightmaps);
        const Lightmap_partitioner::Prepare_progress progress = m_context.lightmap_partitioner->get_prepare_progress();
        if (!progress.in_flight) {
            // Tiny scene: the synchronous fallback already committed.
            const Lightmap_partitioner::Prepare_result& result = m_context.lightmap_partitioner->get_last_prepare_result();
            if (!result.committed) {
                return make_error_content("Partition failed (" + (result.abort_reason.empty() ? std::string{"check Lightmap window Problems"} : result.abort_reason) + ")");
            }
        }
        return make_json_content({
            {"queued",        true},
            {"regions_total", progress.regions_total},
            {"message",       "poll get_async_status until pending + running + queued_operations == 0, then read lightmap_prepare.last_result"}
        }).dump();
    }

    const bool prepared = m_context.lightmap_partitioner->prepare(*sr, params, tile_texture_size, resident_tile_budget);
    if (!prepared) {
        const Lightmap_partitioner::Prepare_result& result = m_context.lightmap_partitioner->get_last_prepare_result();
        return make_error_content("Partition failed (" + (result.abort_reason.empty() ? std::string{"no lightmapped meshes? check Lightmap window Problems"} : result.abort_reason) + ")");
    }
    m_context.lightmap_partitioner->set_render_with_lightmaps(config.render_with_lightmaps);
    json meshes = json::array();
    std::size_t piece_count = 0;
    for (const Lightmap_partitioner::Original_entry& entry : m_context.lightmap_partitioner->get_entries()) {
        json pieces = json::array();
        for (const Lightmap_partitioner::Piece_info& piece : entry.pieces) {
            pieces.push_back({
                {"tile",                   piece.tile},
                {"source_primitive_index", piece.source_primitive_index},
                {"ordinal",                piece.ordinal}
            });
        }
        piece_count += entry.pieces.size();
        meshes.push_back({
            {"original_mesh", entry.original_mesh ? entry.original_mesh->get_name() : ""},
            {"piece_mesh",    entry.piece_mesh    ? entry.piece_mesh->get_name()    : ""},
            {"pieces",        pieces}
        });
    }
    return make_json_content({
        {"prepared",    true},
        {"mesh_count",  m_context.lightmap_partitioner->get_entries().size()},
        {"piece_count", piece_count},
        {"tile_count",  m_context.lightmap_partitioner->get_tile_count()},
        {"meshes",      meshes}
    }).dump();
}

auto Mcp_server::query_lightmap_tiles(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.lightmap_baker == nullptr) {
        return make_error_content("Lightmap baker not available");
    }
    const Lightmap_baker::Atlas_layout& layout = m_context.lightmap_baker->get_layout();
    json tiles = json::array();
    for (int tile = 0; tile < layout.get_tile_count(); ++tile) {
        const Lightmap_baker::Tile& layout_tile = layout.tiles[static_cast<std::size_t>(tile)];
        tiles.push_back({
            {"tile",             tile},
            {"level",            layout_tile.key.level},
            {"ix",               layout_tile.key.ix},
            {"iz",               layout_tile.key.iz},
            {"cell_size_m",      layout_tile.key.cell_size(m_context.lightmap_baker->get_cell_size())},
            {"texels_per_meter", layout_tile.texels_per_meter},
            {"density_scale",    layout_tile.density_scale},
            {"has_content",      layout_tile.has_content},
            {"resident",         layout_tile.slot >= 0},
            {"cell_min",         {layout_tile.cell_bounds.min.x, layout_tile.cell_bounds.min.z}},
            {"cell_max",         {layout_tile.cell_bounds.max.x, layout_tile.cell_bounds.max.z}}
        });
    }
    // The overrides the layout uses: the active scene's (the scene the
    // editor tick bakes, Selection::get_active_scene_root()).
    json overrides = json::array();
    const std::shared_ptr<Scene_root> scene_root = m_context.selection->get_active_scene_root();
    if (scene_root) {
        for (const Lightmap_tile_override& value : scene_root->get_scene_settings().lightmap_tile_overrides) {
            overrides.push_back({{"level", value.level}, {"ix", value.ix}, {"iz", value.iz}});
        }
    }
    return make_json_content({
        {"cell_size_m", m_context.lightmap_baker->get_cell_size()},
        {"tile_size",   layout.get_tile_size()},
        {"tile_count",  layout.get_tile_count()},
        {"tiles",       tiles},
        {"overrides",   overrides}
    }).dump();
}

auto Mcp_server::action_lightmap_subdivide_tile(const json& args) -> std::string
{
    if (m_context.lightmap_window == nullptr) {
        return make_error_content("Lightmap window not available");
    }
    const Lightmap_tile_key key{get_integer(args, "level", 0), get_integer(args, "ix", 0), get_integer(args, "iz", 0)};
    const std::string error = m_context.lightmap_window->subdivide_tile(key);
    if (!error.empty()) {
        return make_error_content("Subdivide failed: " + error);
    }
    const bool reprepare = (m_context.lightmap_partitioner != nullptr) && m_context.lightmap_partitioner->is_prepare_in_flight();
    return make_json_content({
        {"subdivided",         {{"level", key.level}, {"ix", key.ix}, {"iz", key.iz}}},
        {"reprepare_launched", reprepare},
        {"message",            reprepare ? "poll get_async_status until idle, then read the new layout via lightmap_get_tiles" : "layout updates on the next bake tick"}
    }).dump();
}

auto Mcp_server::action_lightmap_merge_tile(const json& args) -> std::string
{
    if (m_context.lightmap_window == nullptr) {
        return make_error_content("Lightmap window not available");
    }
    const Lightmap_tile_key key{get_integer(args, "level", 0), get_integer(args, "ix", 0), get_integer(args, "iz", 0)};
    const std::string error = m_context.lightmap_window->merge_tile(key);
    if (!error.empty()) {
        return make_error_content("Merge failed: " + error);
    }
    const bool reprepare = (m_context.lightmap_partitioner != nullptr) && m_context.lightmap_partitioner->is_prepare_in_flight();
    return make_json_content({
        {"merged_into_parent_of", {{"level", key.level}, {"ix", key.ix}, {"iz", key.iz}}},
        {"reprepare_launched",    reprepare},
        {"message",               reprepare ? "poll get_async_status until idle, then read the new layout via lightmap_get_tiles" : "layout updates on the next bake tick"}
    }).dump();
}

auto Mcp_server::action_lightmap_revert_tiles(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.lightmap_partitioner == nullptr) {
        return make_error_content("Lightmap partitioner not available");
    }
    if (m_context.lightmap_partitioner->is_prepare_in_flight()) {
        return make_error_content("Prepare in flight - lightmap_prepare_cancel first, then poll get_async_status until idle");
    }
    const bool was_prepared = m_context.lightmap_partitioner->is_prepared();
    m_context.lightmap_partitioner->revert();
    return make_json_content({{"reverted", was_prepared}}).dump();
}

auto Mcp_server::action_lightmap_prepare_cancel(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.lightmap_partitioner == nullptr) {
        return make_error_content("Lightmap partitioner not available");
    }
    const bool was_in_flight = m_context.lightmap_partitioner->is_prepare_in_flight();
    m_context.lightmap_partitioner->cancel_prepare();
    // Does not wait: the job discards on its next completion check; poll
    // get_async_status until pending drains.
    return make_json_content({{"cancel_requested", was_in_flight}}).dump();
}

auto Mcp_server::action_lightmap_set_render(const json& args) -> std::string
{
    if (m_context.lightmap_partitioner == nullptr) {
        return make_error_content("Lightmap partitioner not available");
    }
    if (args.contains("enabled")) {
        // Same mirror as the Lightmap window checkbox: sets every scene view's
        // Visual Style shadow mode (Baked Lightmaps also disables that view's
        // shadow-map updates) and re-applies the global proxy swap.
        Viewport_config_window::set_shadow_mode_all_views(
            m_context,
            args.value("enabled", false) ? Shadow_mode::baked_lightmaps : Shadow_mode::shadow_maps
        );
    }
    return make_json_content({
        {"render_with_lightmaps", m_context.lightmap_partitioner->get_render_with_lightmaps()},
        {"prepared",              m_context.lightmap_partitioner->is_prepared()}
    }).dump();
}

auto Mcp_server::action_push_shader_debug(const json& args) -> std::string
{
    if (m_context.scene_views == nullptr) {
        return make_error_content("No scene views available");
    }
    if (!args.contains("shader_debug")) {
        return make_error_content("Missing required argument: shader_debug (Shader_debug enum value, e.g. 7 = texcoord_0)");
    }
    const int  value       = get_integer(args, "shader_debug", 0);
    const int  value_count = static_cast<int>(std::size(erhe::scene_renderer::c_shader_debug_strings));
    if ((value < 0) || (value >= value_count)) {
        return make_error_content(
            fmt::format("shader_debug out of range: {} (valid range 0..{})", value, value_count - 1)
        );
    }
    std::string                range_error;
    const std::optional<float> range = parse_shader_debug_range(args, range_error);
    if (!range_error.empty()) {
        return make_error_content("push_shader_debug: " + range_error);
    }
    const std::string viewport_title = args.value("viewport", std::string{});

    std::vector<Saved_shader_debug> saved{};
    json                            views = json::array();
    for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
        const std::shared_ptr<Viewport_scene_view> scene_view = viewport_window->viewport_scene_view();
        if (!scene_view) {
            continue;
        }
        if (!viewport_title.empty() && (viewport_window->get_title() != viewport_title)) {
            continue;
        }
        saved.push_back(
            Saved_shader_debug{
                .scene_view         = scene_view,
                .shader_debug       = scene_view->get_shader_debug(),
                .shader_debug_range = scene_view->get_shader_debug_range()
            }
        );
        scene_view->set_shader_debug(static_cast<erhe::scene_renderer::Shader_debug>(value));
        if (range.has_value()) {
            scene_view->set_shader_debug_range(range.value());
        }
        views.push_back(json{{"viewport", viewport_window->get_title()}, {"shader_debug_range", scene_view->get_shader_debug_range()}});
    }
    if (saved.empty()) {
        return make_error_content(
            viewport_title.empty()
                ? std::string{"No viewport scene views available"}
                : fmt::format("No viewport window titled '{}' (see get_viewports)", viewport_title)
        );
    }
    const std::size_t viewport_count = saved.size();
    m_shader_debug_stack.push_back(std::move(saved));
    return make_json_content({
        {"shader_debug", value},
        {"mode",         erhe::scene_renderer::c_shader_debug_strings[value]},
        {"viewports",    viewport_count},
        {"views",        views},
        {"depth",        m_shader_debug_stack.size()}
    }).dump();
}

auto Mcp_server::action_pop_shader_debug(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_shader_debug_stack.empty()) {
        return make_error_content("Shader debug stack is empty - nothing to pop (push_shader_debug first)");
    }
    const std::vector<Saved_shader_debug> saved = std::move(m_shader_debug_stack.back());
    m_shader_debug_stack.pop_back();
    std::size_t restored = 0;
    for (const Saved_shader_debug& entry : saved) {
        const std::shared_ptr<Viewport_scene_view> scene_view = entry.scene_view.lock();
        if (scene_view) {
            scene_view->set_shader_debug(entry.shader_debug);
            scene_view->set_shader_debug_range(entry.shader_debug_range);
            ++restored;
        }
    }
    return make_json_content({
        {"restored", restored},
        {"skipped",  saved.size() - restored},
        {"depth",    m_shader_debug_stack.size()}
    }).dump();
}

auto Mcp_server::action_lightmap_frame_selection(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.lightmap_texture_window == nullptr) {
        return make_error_content("Lightmap Texture window not available");
    }
    m_context.lightmap_texture_window->show_window();
    m_context.lightmap_texture_window->request_frame_selection();
    return make_json_content({{"requested", true}}).dump();
}

auto Mcp_server::action_lightmap_reorder_charts(const json& args) -> std::string
{
    if ((m_context.lightmap_window == nullptr) || (m_context.editor_settings == nullptr)) {
        return make_error_content("Lightmap window not available");
    }
    // Order keys are indexed by facet id == chart id (per_facet mode only).
    if (m_context.editor_settings->lightmap.uv_parameterizer != 4) {
        return make_error_content("Requires uv_parameterizer = per_facet (4); set it in Lightmap settings");
    }
    const std::size_t reorder_async_ops =
        m_context.get_async_in_flight_count();
    if (reorder_async_ops > 0) {
        return make_error_content("Operations still in flight - poll get_async_status until idle, then retry");
    }
    const int tile = args.value("active", false)
        ? Lightmap_window::c_reorder_active_tiles
        : get_integer(args, "tile", Lightmap_window::c_reorder_all_tiles);
    if (!m_context.lightmap_window->reorder_charts_by_bake(tile)) {
        return make_error_content("No bake to order by (bake first), no prepared world-space partition, or a prepare is in flight");
    }
    return make_json_content({
        {"queued", true},
        {"tile",   tile},
        {"message", "async re-prepare launched with luminance-ordered charts; poll get_async_status until idle, then bake"}
    }).dump();
}

auto Mcp_server::query_active_scene(const json& args) -> std::string
{
    static_cast<void>(args);
    if (!m_context.selection) {
        json r = make_text_content("Selection system not available");
        r["isError"] = true;
        return r.dump();
    }
    const std::shared_ptr<Scene_root> active_scene_root = m_context.selection->get_active_scene_root();
    if (!active_scene_root) {
        return make_json_content({{"active_scene", nullptr}}).dump();
    }
    return make_json_content({
        {"active_scene", active_scene_root->get_name()},
        {"scene_id",     active_scene_root->get_scene().get_id()}
    }).dump();
}

auto Mcp_server::action_set_active_scene(const json& args) -> std::string
{
    if (!m_context.selection) {
        json r = make_text_content("Selection system not available");
        r["isError"] = true;
        return r.dump();
    }
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* const sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    // Same activation path as focusing the scene's window in the UI
    // (emits Active_scene_changed; the gizmo rebinds, the highlight moves).
    m_context.selection->set_active_scene_root(sr->shared_from_this());
    return make_json_content({{"active_scene", sr->get_name()}}).dump();
}

namespace {

// The optional surface_snap / surface_orient arguments (D4.6): off unless the call states them.
[[nodiscard]] auto read_surface_arguments(const json& args, Surface_options& out_options, std::string& out_error) -> bool
{
    out_options = make_surface_options(Surface_snap::off, Surface_orient::off, c_default_surface_direction, c_default_surface_max_distance);
    for (const char* key : {"surface_snap", "surface_orient", "attach"}) {
        if (args.contains(key) && !args.at(key).is_boolean()) {
            out_error = std::string{key} + " must be a boolean, not " + args.at(key).dump();
            return false;
        }
    }
    out_options.snap   = args.value("surface_snap",   false) ? Surface_snap::on   : Surface_snap::off;
    out_options.orient = args.value("surface_orient", false) ? Surface_orient::on : Surface_orient::off;
    out_options.attach = args.value("attach",         true)  ? Surface_attach::on : Surface_attach::off;
    if (args.contains("surface_max_distance")) {
        const json& value = args.at("surface_max_distance");
        if (!value.is_number() || !check_surface_max_distance(value.get<float>()).empty()) {
            out_error = "surface_max_distance must be a number >= 0, not " + value.dump();
            return false;
        }
        out_options.forward_distance  = value.get<float>();
        out_options.backward_distance = value.get<float>();
    }
    return true;
}

// U51, drag_selection: the optional surface_direction (3 finite numbers, not zero; default down) and surface_direction_mode
// ("explicit_vector", the default, or "camera_ray": from a viewport camera of the active scene through the anchor).
[[nodiscard]] auto read_surface_drag_direction(
    const json&             args,
    Surface_options&        out_options,
    Surface_drag_direction& out_mode,
    std::string&            out_error
) -> bool
{
    out_mode = Surface_drag_direction::explicit_vector;
    if (args.contains("surface_direction_mode")) {
        const json& value = args.at("surface_direction_mode");
        if (!value.is_string() || !from_string(value.get<std::string>(), out_mode)) {
            out_error = "surface_direction_mode must be \"explicit_vector\" or \"camera_ray\", not " + value.dump();
            return false;
        }
    }
    out_options.direction = c_default_surface_direction;
    if (!args.contains("surface_direction")) {
        return true;
    }
    const json& value = args.at("surface_direction");
    if (!value.is_array() || (value.size() != 3) || !value[0].is_number() || !value[1].is_number() || !value[2].is_number()) {
        out_error = "surface_direction must be an array of 3 numbers, not " + value.dump();
        return false;
    }
    const glm::vec3   direction{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
    const std::string problem = check_surface_direction(direction);
    if (!problem.empty()) {
        out_error = problem;
        return false;
    }
    out_options.direction = glm::normalize(direction);
    return true;
}

// The optional connector_snap_distance argument (D3.13): meters, 0 (the default) = off.
[[nodiscard]] auto read_connector_snap_distance(const json& args, float& out_distance, std::string& out_error) -> bool
{
    out_distance = 0.0f;
    if (!args.contains("connector_snap_distance")) {
        return true;
    }
    const json& value = args.at("connector_snap_distance");
    if (!value.is_number() || !std::isfinite(value.get<double>()) || (value.get<double>() < 0.0)) {
        out_error = "connector_snap_distance must be a number >= 0, not " + value.dump();
        return false;
    }
    out_distance = value.get<float>();
    return true;
}

// The optional connector_snap_orientation argument (U50): "off" (the default), "rotate" or "full"; "keep" and "align" are former names.
[[nodiscard]] auto read_connector_snap_orientation(const json& args, Connector_snap_orientation& out_orientation, std::string& out_error) -> bool
{
    out_orientation = Connector_snap_orientation::off;
    if (!args.contains("connector_snap_orientation")) {
        return true;
    }
    const json& value = args.at("connector_snap_orientation");
    if (!value.is_string() || !from_string(value.get<std::string>(), out_orientation)) {
        out_error = "connector_snap_orientation must be \"off\", \"rotate\" or \"full\", not " + value.dump();
        return false;
    }
    return true;
}

[[nodiscard]] auto c_str(const Kit_connector_snap_alignment alignment) -> const char*
{
    switch (alignment) {
        case Kit_connector_snap_alignment::off:     return "off";
        case Kit_connector_snap_alignment::aligned: return "aligned";
        case Kit_connector_snap_alignment::locked:  return "locked";
        case Kit_connector_snap_alignment::shear:   return "shear";
        case Kit_connector_snap_alignment::degenerate: return "degenerate";
        default:                                    return "?";
    }
}

[[nodiscard]] auto node_id_json(const std::weak_ptr<erhe::scene::Node>& weak_node) -> json
{
    const std::shared_ptr<erhe::scene::Node> node = weak_node.lock();
    return node ? json(node->get_id()) : json(nullptr);
}

[[nodiscard]] auto node_name_json(const std::weak_ptr<erhe::scene::Node>& weak_node) -> json
{
    const std::shared_ptr<erhe::scene::Node> node = weak_node.lock();
    return node ? json(node->get_name()) : json(nullptr);
}

// The last connector snap step (D3.13): whether it snapped, the pair and the offset.
[[nodiscard]] auto connector_snap_json(const Kit_connector_drag_snap& snap) -> json
{
    const Kit_connector_snap_state& state = snap.get_state();
    const char* skipped =
        (state.skip == Kit_connector_snap_skip::before_motion) ? "before_motion" :
        (state.skip == Kit_connector_snap_skip::suspended)     ? "suspended"     :
                                                                 "none";
    const char* constraint =
        (state.constraint.kind == Kit_connector_snap_constraint_kind::axis)  ? "axis"  :
        (state.constraint.kind == Kit_connector_snap_constraint_kind::plane) ? "plane" :
                                                                               "free";
    json reply{
        {"active",            snap.is_active()},
        {"moved_connectors",  snap.get_moved_count()},
        {"target_connectors", snap.get_target_count()},
        {"snapped",           state.snapped},
        {"skipped",           skipped}
    };
    if (state.snapped) {
        reply["distance"]         = state.distance;
        reply["constraint"]       = constraint;
        reply["full_offset"]      = {state.full_offset.x, state.full_offset.y, state.full_offset.z};
        reply["offset"]           = {state.offset.x, state.offset.y, state.offset.z};
        reply["piece_id"]         = node_id_json(state.piece);
        reply["piece"]            = node_name_json(state.piece);
        reply["connector"]        = state.connector;
        reply["target_id"]        = node_id_json(state.target);
        reply["target"]           = node_name_json(state.target);
        reply["target_connector"] = state.target_connector;
        // U44: the rigid motion of an aligned snap (world rotation, then translation); identity otherwise.
        reply["alignment"]        = c_str(state.alignment);
        reply["turn"]             =
            (state.turn.kind == Kit_connector_snap_turn_kind::about_axis) ? "about_axis" :
            (state.turn.kind == Kit_connector_snap_turn_kind::full)       ? "full"       :
                                                                            "none";
        reply["turn_axis"]        = {state.turn.axis.x, state.turn.axis.y, state.turn.axis.z};
        reply["rotation_xyzw"]    = {state.motion.rotation.x, state.motion.rotation.y, state.motion.rotation.z, state.motion.rotation.w};
        reply["motion_translation"] = {state.motion.position.x, state.motion.position.y, state.motion.position.z};
        reply["twist_steps"]      = state.twist_steps;
        if (state.alignment == Kit_connector_snap_alignment::aligned) {
            reply["facing_score"] = state.facing_score; // U50: 3 = the pair faces exactly
        }
    }
    return reply;
}

} // anonymous namespace

auto Mcp_server::action_transform_selection(const json& args) -> std::string
{
    Transform_tool* transform_tool = m_context.transform_tool;
    if (transform_tool == nullptr) {
        json r = make_text_content("Transform tool not available");
        r["isError"] = true;
        return r.dump();
    }

    // The pointer and the keys of its mode drive such an edit; a gizmo pose would be taken for its value and end it.
    if (const std::string* const held = transform_tool->get_held_step_label(); held != nullptr) {
        return make_error_content(fmt::format(
            "transform_selection: {} is held, and its own mode drives it; confirm it (Enter) or cancel it (cancel_component_edit) first; nothing was changed", *held
        ));
    }

    Transform_tool_shared& shared = transform_tool->shared;
    // A node selection populates shared.entries; an active mesh-component selection
    // instead sets shared.component_mode (entries stays empty). Either is a valid target,
    // matching the gizmo's own "nothing to transform" condition used elsewhere.
    if (shared.entries.empty() && !shared.component_mode) {
        json r = make_text_content("Nothing to transform - select node(s) with select_items, or a mesh-component selection with select_mesh_components");
        r["isError"] = true;
        return r.dump();
    }

    const std::string space = args.value("space", "global");
    if ((space != "local") && (space != "global")) {
        json r = make_text_content("Invalid space '" + space + "' (expected 'local' or 'global')");
        r["isError"] = true;
        return r.dump();
    }
    const bool local = (space == "local");
    if (local && (shared.entries.size() != 1)) {
        json r = make_text_content("Local space edit requires exactly one selected node");
        r["isError"] = true;
        return r.dump();
    }

    std::string parse_error;
    auto read_floats = [&args, &parse_error](const char* key, float* out_values, std::size_t count) -> bool {
        if (!args.contains(key)) {
            return false;
        }
        const json& value = args.at(key);
        const bool shape_ok = value.is_array() && (value.size() == count);
        if (shape_ok) {
            for (std::size_t i = 0; i < count; ++i) {
                if (!value[i].is_number()) {
                    parse_error = std::string{key} + " must be an array of " + std::to_string(count) + " numbers";
                    return false;
                }
                out_values[i] = value[i].get<float>();
            }
            return true;
        }
        parse_error = std::string{key} + " must be an array of " + std::to_string(count) + " numbers";
        return false;
    };

    std::optional<glm::vec3> translation;
    std::optional<glm::quat> rotation;
    std::optional<glm::vec3> scale;
    std::optional<glm::vec3> skew;
    float v[4];
    if (read_floats("translation",   v, 3)) { translation = glm::vec3{v[0], v[1], v[2]};       }
    if (read_floats("rotation_xyzw", v, 4)) { rotation    = make_unit_quaternion(v, "rotation_xyzw", parse_error); }
    if (read_floats("scale",         v, 3)) { scale       = glm::vec3{v[0], v[1], v[2]};       }
    if (read_floats("skew",          v, 3)) { skew        = glm::vec3{v[0], v[1], v[2]};       }
    if (!parse_error.empty()) {
        json r = make_text_content(parse_error);
        r["isError"] = true;
        return r.dump();
    }
    if (!translation.has_value() && !rotation.has_value() && !scale.has_value() && !skew.has_value()) {
        json r = make_text_content("Nothing to apply - provide translation, rotation_xyzw, scale and/or skew");
        r["isError"] = true;
        return r.dump();
    }
    if (transform_tool->is_frame_rotation_gizmo() && (translation.has_value() || scale.has_value() || skew.has_value())) {
        return make_error_content("transform_selection: the transform modes rotate_normals and rotate_frames take rotation_xyzw only");
    }
    Surface_options surface;
    if (!read_surface_arguments(args, surface, parse_error)) {
        return make_error_content("transform_selection: " + parse_error);
    }
    // U50: surface_orient alone with a rotation or scale only is the Orient To Surface that connector_snap_orientation rotate turns about.
    if (
        (any_surface_option(surface) && shared.component_mode) ||
        ((surface.snap == Surface_snap::on) && !translation.has_value())
    ) {
        return make_error_content("transform_selection: surface_snap and surface_orient snap moved meshes to the surface; they need a translation of a node selection");
    }
    float connector_snap_distance = 0.0f;
    if (!read_connector_snap_distance(args, connector_snap_distance, parse_error)) {
        return make_error_content("transform_selection: " + parse_error);
    }
    if ((connector_snap_distance > 0.0f) && ((!translation.has_value() && !rotation.has_value() && !scale.has_value()) || shared.component_mode)) {
        return make_error_content("transform_selection: connector_snap_distance snaps moved nodes; it needs a translation, rotation or scale of a node selection");
    }
    Connector_snap_orientation connector_snap_orientation{Connector_snap_orientation::off};
    if (!read_connector_snap_orientation(args, connector_snap_orientation, parse_error)) {
        return make_error_content("transform_selection: " + parse_error);
    }
    if ((connector_snap_orientation != Connector_snap_orientation::off) && !(connector_snap_distance > 0.0f)) {
        return make_error_content("transform_selection: connector_snap_orientation turns a connector snap; it needs connector_snap_distance > 0");
    }
    if ((surface.orient == Surface_orient::on) && !translation.has_value() && (connector_snap_orientation != Connector_snap_orientation::rotate)) {
        return make_error_content("transform_selection: surface_orient without a translation only names the axis connector_snap_orientation rotate turns about");
    }

    json applied = json::object();
    if (translation.has_value()) {
        transform_tool->apply_translation_edit(translation.value(), local);
        applied["translation"] = {translation->x, translation->y, translation->z};
    }
    if (rotation.has_value()) {
        transform_tool->apply_rotation_edit(rotation.value(), local);
        applied["rotation_xyzw"] = {rotation->x, rotation->y, rotation->z, rotation->w};
    }
    if (scale.has_value()) {
        transform_tool->apply_scale_edit(scale.value(), local);
        applied["scale"] = {scale->x, scale->y, scale->z};
    }
    if (skew.has_value()) {
        transform_tool->apply_skew_edit(skew.value(), local);
        applied["skew"] = {skew->x, skew->y, skew->z};
    }
    // After every edit of the call, so the rested transform is the one recorded.
    const std::size_t surface_found_count = translation.has_value() ? transform_tool->snap_to_surface(surface) : 0;
    // After the rest, as a drag step orders them (doc/editor/level_tools.md "Connector snap").
    if (connector_snap_distance > 0.0f) {
        static_cast<void>(transform_tool->snap_to_connectors(connector_snap_distance, connector_snap_orientation, surface.orient));
    }

    // Read before the commit ends the edit.
    const json component_edit = component_edit_state_to_json(transform_tool->get_component_edit_state());
    const bool end_edit = args.value("end_edit", true);
    if (end_edit) {
        // Mirror the gizmo drag-release: the node record path is a no-op in component
        // mode (shared.entries is empty there), so a mesh-component edit (move / extrude /
        // extrude_group_normal / extrude_vertex_normal) must be finalized via
        // commit_component_edit() to queue its undoable operation. Without this, an MCP
        // component edit would deform the live geometry but never commit (and never finalize
        // extrude normals).
        static_cast<void>(transform_tool->record_transform_operation());
        if (shared.component_mode && transform_tool->is_component_edit_active()) {
            transform_tool->commit_component_edit();
        }
    }

    auto trs_to_json = [](const erhe::scene::Trs_transform& trs) -> json {
        const glm::vec3 t = trs.get_translation();
        const glm::quat r = trs.get_rotation();
        const glm::vec3 s = trs.get_scale();
        const glm::vec3 k = trs.get_skew();
        return json{
            {"translation",   {t.x, t.y, t.z}},
            {"rotation_xyzw", {r.x, r.y, r.z, r.w}},
            {"scale",         {s.x, s.y, s.z}},
            {"skew",          {k.x, k.y, k.z}}
        };
    };

    json nodes = json::array();
    for (const Transform_entry& entry : shared.entries) {
        if (!entry.node) {
            continue;
        }
        nodes.push_back({
            {"name",            entry.node->get_name()},
            {"id",              entry.node->get_id()},
            {"local_transform", trs_to_json(entry.node->parent_from_node_transform())},
            {"world_transform", trs_to_json(entry.node->world_from_node_transform())},
            {"surface_found",   entry.surface_found}
        });
    }

    return make_json_content({
        {"space",               space},
        {"applied",             applied},
        {"end_edit",            end_edit},
        {"surface_snap",        surface.snap == Surface_snap::on},
        {"surface_orient",      surface.orient == Surface_orient::on},
        {"surface_max_distance", surface.forward_distance},
        {"attach",              surface.attach == Surface_attach::on},
        {"surface_found_count", surface_found_count},
        {"connector_snap_distance", connector_snap_distance},
        {"connector_snap_orientation", std::string{to_string(connector_snap_orientation)}},
        {"connector_snap",      connector_snap_json(transform_tool->get_connector_snap())},
        {"component_edit",      component_edit},
        {"nodes",               nodes}
    }).dump();
}

auto Mcp_server::action_drag_selection(const json& args) -> std::string
{
    Transform_tool* transform_tool = m_context.transform_tool;
    if (transform_tool == nullptr) {
        return make_error_content("Transform tool not available");
    }
    Transform_tool_shared& shared = transform_tool->shared;

    auto nodes_json = [&shared, transform_tool]() -> json {
        json nodes = json::array();
        for (const Transform_entry& entry : shared.entries) {
            if (!entry.node) {
                continue;
            }
            const glm::vec3 t = entry.node->world_from_node_transform().get_translation();
            const glm::quat r = entry.node->world_from_node_transform().get_rotation();
            nodes.push_back({
                {"name",                   entry.node->get_name()},
                {"id",                     entry.node->get_id()},
                {"world_translation",      {t.x, t.y, t.z}},
                {"world_rotation_xyzw",    {r.x, r.y, r.z, r.w}},
                {"pulled_through_physics", transform_tool->is_node_pulled_through_physics(entry.node.get())},
                {"surface_found",          entry.surface_found}
            });
        }
        return nodes;
    };

    // Applies `steps` scaled by `fraction` (0..1) against the drag-start state.
    auto apply_step = [transform_tool, &shared](const Selection_drag_steps& steps, const float fraction) {
        switch (steps.kind) {
            case Transform_drag_kind::translate: {
                transform_tool->note_translate_drag_motion(steps.translation * fraction);
                transform_tool->adjust_translation(steps.translation * fraction);
                break;
            }
            case Transform_drag_kind::rotate: {
                if ((steps.rotation_angle * fraction) != 0.0f) {
                    transform_tool->note_node_drag_motion();
                }
                const glm::quat rotation    = glm::angleAxis(steps.rotation_angle * fraction, steps.rotation_axis);
                const glm::mat4 translate   = erhe::math::create_translation<float>(-steps.center);
                const glm::mat4 untranslate = erhe::math::create_translation<float>( steps.center);
                transform_tool->adjust(untranslate * glm::mat4_cast(rotation) * translate * shared.world_from_anchor_initial_state.get_matrix());
                transform_tool->update_transforms();
                break;
            }
            case Transform_drag_kind::scale: {
                const glm::vec3 scale = glm::mix(glm::vec3{1.0f}, steps.scale, fraction);
                if (scale != glm::vec3{1.0f}) {
                    transform_tool->note_node_drag_motion();
                }
                transform_tool->adjust_scale(steps.center, scale);
                break;
            }
        }
    };

    // Re-run of this request's deferral: apply the next frame's step.
    const bool continuation =
        m_selection_drag_steps.has_value() &&
        (m_selection_drag_steps->request == m_current_request);

    if (!continuation) {
        const std::string action = args.value("action", "drag");
        if (action == "release") {
            if (!transform_tool->is_scripted_drag_active()) {
                return make_error_content("No held drag_selection drag to release");
            }
            if (m_selection_drag_steps.has_value()) {
                return make_error_content("A drag_selection drag is still stepping; release after it returns");
            }
            json nodes = nodes_json();
            const std::string refusal = transform_tool->end_scripted_drag();
            m_held_selection_drag.reset();
            if (!refusal.empty()) {
                return make_error_content(refusal);
            }
            return make_json_content({{"released", true}, {"nodes", nodes}, {"connector_snap", connector_snap_json(transform_tool->get_connector_snap())}}).dump();
        }
        if ((action != "drag") && (action != "move")) {
            return make_error_content("Invalid action '" + action + "' (expected 'drag', 'move' or 'release')");
        }
        if (action == "move") {
            if (!transform_tool->is_scripted_drag_active() || !m_held_selection_drag.has_value()) {
                return make_error_content("No held drag_selection drag to move (start one with release=false)");
            }
            if (m_selection_drag_steps.has_value()) {
                return make_error_content("A drag_selection drag is still stepping; move after it returns");
            }
        } else if (m_selection_drag_steps.has_value() || transform_tool->is_scripted_drag_active()) {
            return make_error_content("A drag_selection drag is already in progress (held drags end with action 'release')");
        }

        std::string parse_error;
        auto read_vec3 = [&args, &parse_error](const char* key, glm::vec3& out_value) -> bool {
            if (!args.contains(key)) {
                return false;
            }
            const json& value = args.at(key);
            if (!value.is_array() || (value.size() != 3) || !value[0].is_number() || !value[1].is_number() || !value[2].is_number()) {
                parse_error = std::string{key} + " must be an array of 3 numbers";
                return false;
            }
            out_value = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
            return true;
        };

        Selection_drag_steps steps{};
        const bool has_translation = read_vec3("translation", steps.translation);
        const bool has_rotation    = read_vec3("rotation_axis", steps.rotation_axis);
        const bool has_scale       = read_vec3("scale", steps.scale);
        const bool has_center      = read_vec3("center", steps.center);
        if (!parse_error.empty()) {
            return make_error_content(parse_error);
        }
        const int kind_count = (has_translation ? 1 : 0) + (has_rotation ? 1 : 0) + (has_scale ? 1 : 0);
        if (kind_count != 1) {
            return make_error_content("Provide exactly one of translation, rotation_axis (with rotation_angle_deg) or scale");
        }
        if (has_rotation) {
            if (!args.contains("rotation_angle_deg") || !args.at("rotation_angle_deg").is_number()) {
                return make_error_content("rotation_axis needs a numeric rotation_angle_deg");
            }
            if (glm::length(steps.rotation_axis) < 1.0e-6f) {
                return make_error_content("rotation_axis must be non-zero");
            }
            steps.rotation_axis  = glm::normalize(steps.rotation_axis);
            steps.rotation_angle = glm::radians(args.at("rotation_angle_deg").get<float>());
        }
        steps.kind =
            has_translation ? Transform_drag_kind::translate :
            has_rotation    ? Transform_drag_kind::rotate    :
                              Transform_drag_kind::scale;

        if (action == "move") {
            // Retarget the held drag, applied now: the values are the full
            // delta from the drag start, as for 'drag'.
            Selection_drag_steps& held = m_held_selection_drag.value();
            if (steps.kind != held.kind) {
                return make_error_content("A 'move' gives the same kind of delta (translation / rotation / scale) as the held drag");
            }
            held.translation    = steps.translation;
            held.rotation_axis  = steps.rotation_axis;
            held.rotation_angle = steps.rotation_angle;
            held.scale          = steps.scale;
            if (has_center) {
                held.center = steps.center;
            }
            apply_step(held, 1.0f);
            return make_json_content({{"moved", true}, {"nodes", nodes_json()}, {"connector_snap", connector_snap_json(transform_tool->get_connector_snap())}}).dump();
        }
        steps.frame_count = 30;
        if (const std::string error = read_integer(args, "frames", 1, c_max_request_frames, steps.frame_count); !error.empty()) {
            return make_error_content("drag_selection: " + error);
        }
        steps.release = args.value("release", true);
        if (!read_surface_arguments(args, steps.surface, parse_error) || !read_surface_drag_direction(args, steps.surface, steps.surface_direction_mode, parse_error)) {
            return make_error_content("drag_selection: " + parse_error);
        }
        // U60: what the snap rests with orient off; leading_face (the setting's default) unless the call says.
        if (args.contains("surface_rest")) {
            const json& value = args.at("surface_rest");
            if (!value.is_string() || !from_string(value.get<std::string>(), steps.surface.rest)) {
                return make_error_content("drag_selection: surface_rest must be \"leading_face\" or \"anchor\", not " + value.dump());
            }
        }
        // U50: a rotate or scale drag takes surface_orient alone, as the Orient To Surface that Rotate turns about.
        if ((steps.surface.snap == Surface_snap::on) && (steps.kind != Transform_drag_kind::translate)) {
            return make_error_content("drag_selection: surface_snap applies to translate drags only");
        }
        if (!read_connector_snap_distance(args, steps.connector_snap_distance, parse_error)) {
            return make_error_content("drag_selection: " + parse_error);
        }
        if (!read_connector_snap_orientation(args, steps.connector_snap_orientation, parse_error)) {
            return make_error_content("drag_selection: " + parse_error);
        }
        if ((steps.connector_snap_orientation != Connector_snap_orientation::off) && !(steps.connector_snap_distance > 0.0f)) {
            return make_error_content("drag_selection: connector_snap_orientation turns a connector snap; it needs connector_snap_distance > 0");
        }

        if (shared.component_mode) {
            return make_error_content("drag_selection drags node selections; a mesh component selection is active");
        }
        if (shared.entries.empty()) {
            return make_error_content("Nothing to drag - select node(s) with select_items");
        }
        if (!has_center) {
            steps.center = shared.world_from_anchor_initial_state.get_translation();
        }
        const std::string drag_refusal = transform_tool->begin_scripted_drag(steps.kind, steps.surface, steps.surface_direction_mode, steps.connector_snap_distance, steps.connector_snap_orientation);
        if (!drag_refusal.empty()) {
            return make_error_content(drag_refusal);
        }
        steps.request = m_current_request;
        m_selection_drag_steps = steps;
    }

    if (!transform_tool->is_scripted_drag_active()) {
        m_selection_drag_steps.reset();
        return make_error_content("The drag was cancelled before its last step");
    }
    Selection_drag_steps& steps = m_selection_drag_steps.value();
    ++steps.frame;
    apply_step(steps, static_cast<float>(steps.frame) / static_cast<float>(steps.frame_count));
    mark_current_request_progress();

    if (steps.frame < steps.frame_count) {
        m_defer_current_request = true;
        return {};
    }

    const Selection_drag_steps finished = steps;
    m_selection_drag_steps.reset();
    json nodes = nodes_json();
    if (finished.release) {
        const std::string refusal = transform_tool->end_scripted_drag();
        if (!refusal.empty()) {
            return make_error_content(refusal);
        }
    } else {
        m_held_selection_drag = finished;
    }
    return make_json_content({
        {"frames",         finished.frame_count},
        {"released",       finished.release},
        {"surface_snap",   finished.surface.snap == Surface_snap::on},
        {"surface_orient", finished.surface.orient == Surface_orient::on},
        {"surface_max_distance", finished.surface.forward_distance},
        {"surface_direction_mode", std::string{to_string(finished.surface_direction_mode)}},
        {"surface_rest",           std::string{to_string(finished.surface.rest)}},
        {"surface_direction",    {finished.surface.direction.x, finished.surface.direction.y, finished.surface.direction.z}},
        {"connector_snap_distance", finished.connector_snap_distance},
        {"connector_snap_orientation", std::string{to_string(finished.connector_snap_orientation)}},
        {"connector_snap", connector_snap_json(transform_tool->get_connector_snap())},
        {"nodes",          nodes}
    }).dump();
}

auto Mcp_server::query_connector_snap(const json& args) -> std::string
{
    if (args.is_object() && !args.empty()) {
        return make_error_content("get_connector_snap: accepts no arguments, got " + args.dump());
    }
    Transform_tool* const transform_tool = m_context.transform_tool;
    if (transform_tool == nullptr) {
        return make_error_content("Transform tool not available");
    }
    return make_json_content(connector_snap_json(transform_tool->get_connector_snap())).dump();
}

auto Mcp_server::action_cancel_transform_drag(const json& args) -> std::string
{
    static_cast<void>(args);
    Transform_tool* const transform_tool = m_context.transform_tool;
    if (transform_tool == nullptr) {
        return make_error_content("Transform tool not available");
    }
    if (m_selection_drag_steps.has_value()) {
        return make_error_content("A drag_selection drag is still stepping; cancel after it returns");
    }
    const bool scripted  = transform_tool->is_scripted_drag_active();
    const bool cancelled = transform_tool->cancel_node_drag();
    if (scripted) {
        m_held_selection_drag.reset();
    }
    return make_json_content(json{{"cancelled", cancelled}, {"drag", cancelled ? (scripted ? "drag_selection" : "pointer") : "none"}}).dump();
}

namespace {

// False when the argument is not given, and when it is no array of 3 numbers, which sets out_error.
[[nodiscard]] auto read_vec3_argument(const json& args, const char* const key, glm::vec3& out_value, std::string& out_error) -> bool
{
    if (!args.contains(key)) {
        return false;
    }
    const json& value = args.at(key);
    if (!value.is_array() || (value.size() != 3) || !value[0].is_number() || !value[1].is_number() || !value[2].is_number()) {
        out_error = std::string{key} + " must be an array of 3 numbers";
        return false;
    }
    out_value = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
    return true;
}

} // anonymous namespace

auto Mcp_server::action_physics_drag(const json& args) -> std::string
{
    Physics_tool* physics_tool = m_context.physics_tool;
    if (physics_tool == nullptr) {
        return make_error_content("Physics tool not available");
    }

    auto state_json = [physics_tool]() -> json {
        const Physics_drag_constraint& drag = physics_tool->get_drag_constraint();
        json result = json::object();
        result["attached"] = drag.is_attached();
        result["jointed"]  = physics_tool->is_target_jointed();
        result["target"]   = drag.get_projection_description();
        const glm::vec3 requested = drag.get_requested_drag_point();
        const glm::vec3 projected = drag.get_projected_drag_point();
        result["requested_drag_point"] = {requested.x, requested.y, requested.z};
        result["projected_drag_point"] = {projected.x, projected.y, projected.z};
        const erhe::physics::IRigid_body* const body = drag.get_body();
        if (body != nullptr) {
            const glm::vec3 position = glm::vec3{body->get_world_transform()[3]};
            const glm::vec3 v        = body->get_linear_velocity();
            const glm::vec3 w        = body->get_angular_velocity();
            result["body_position"]    = {position.x, position.y, position.z};
            result["linear_velocity"]  = {v.x, v.y, v.z};
            result["angular_velocity"] = {w.x, w.y, w.z};
        }
        return result;
    };

    // Re-run of this request's deferral: apply the next frame's step.
    const bool continuation =
        m_physics_drag_steps.has_value() &&
        (m_physics_drag_steps->request == m_current_request);

    if (!continuation) {
        const std::string action = args.value("action", "drag");
        if (action == "release") {
            if (!physics_tool->is_scripted_drag_active()) {
                return make_error_content("No held physics_drag drag to release");
            }
            if (m_physics_drag_steps.has_value()) {
                return make_error_content("A physics_drag drag is still stepping; release after it returns");
            }
            json state = state_json();
            physics_tool->release_target();
            return make_json_content({{"released", true}, {"state", state}}).dump();
        }
        if (action == "move") {
            // Retarget the held drag, applied now.
            if (!physics_tool->is_scripted_drag_active()) {
                return make_error_content("No held physics_drag drag to move (start one with release=false)");
            }
            if (m_physics_drag_steps.has_value()) {
                return make_error_content("A physics_drag drag is still stepping; move after it returns");
            }
            std::string goal_error;
            glm::vec3   goal{0.0f};
            if (!read_vec3_argument(args, "target", goal, goal_error)) {
                return make_error_content(goal_error.empty() ? "A 'move' gives the goal as target" : goal_error);
            }
            physics_tool->step_scripted_drag(goal);
            return make_json_content({{"moved", true}, {"state", state_json()}}).dump();
        }
        if (action != "drag") {
            return make_error_content("Invalid action '" + action + "' (expected 'drag', 'move' or 'release')");
        }
        if (m_physics_drag_steps.has_value() || physics_tool->is_scripted_drag_active()) {
            return make_error_content("A physics_drag drag is already in progress (held drags end with action 'release')");
        }

        const std::string scene_name = args.value("scene_name", "");
        Scene_root* scene_root = find_scene(scene_name);
        if (scene_root == nullptr) {
            return make_error_content("Scene not found: " + scene_name);
        }
        const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*scene_root, args, "node_id", "node_name");
        if (!node) {
            return make_error_content("Node not found");
        }
        if (const std::optional<std::string> refusal = read_only_part_refusal(*node); refusal.has_value()) {
            return make_error_content("physics_drag: " + refusal.value() + "; nothing was changed");
        }
        std::shared_ptr<erhe::scene::Mesh> mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(node);
        if (!mesh) {
            return make_error_content("physics_drag drags a Mesh prim with a rigid body; '" + node->get_name() + "' is not a Mesh");
        }
        erhe::physics::IRigid_body* const rigid_body = get_node_rigid_body(*node.get());
        if (rigid_body == nullptr) {
            return make_error_content("Node '" + node->get_name() + "' has no rigid body");
        }
        if (rigid_body->get_motion_mode() != erhe::physics::Motion_mode::e_dynamic) {
            return make_error_content("Node '" + node->get_name() + "' rigid body is not dynamic");
        }
        if (!scene_root->has_physics_world()) {
            return make_error_content("Scene has no physics world");
        }
        if (const std::string refusal = get_stopped_scene_refusal(*scene_root); !refusal.empty()) {
            return make_error_content("physics_drag: " + refusal);
        }

        std::string parse_error;
        const auto read_vec3 = [&args, &parse_error](const char* key, glm::vec3& out_value) -> bool {
            return read_vec3_argument(args, key, out_value, parse_error);
        };

        glm::vec3 grab_point{0.0f};
        glm::vec3 translation{0.0f};
        glm::vec3 target{0.0f};
        const bool has_grab_point  = read_vec3("grab_point", grab_point);
        const bool has_translation = read_vec3("translation", translation);
        const bool has_target      = read_vec3("target", target);
        if (!parse_error.empty()) {
            return make_error_content(parse_error);
        }
        if ((has_translation ? 1 : 0) + (has_target ? 1 : 0) != 1) {
            return make_error_content("Provide exactly one of translation or target");
        }
        if (!has_grab_point) {
            const std::shared_ptr<erhe::physics::ICollision_shape> collision_shape = rigid_body->get_collision_shape();
            const glm::vec3 center_of_mass_in_node = collision_shape ? collision_shape->get_center_of_mass() : glm::vec3{0.0f};
            grab_point = glm::vec3{node->world_from_node() * glm::vec4{center_of_mass_in_node, 1.0f}};
        }

        Physics_drag_steps steps{};
        steps.start_goal  = grab_point;
        steps.end_goal    = has_target ? target : (grab_point + translation);
        steps.frame_count = 30;
        if (const std::string error = read_integer(args, "frames", 1, c_max_request_frames, steps.frame_count); !error.empty()) {
            return make_error_content("physics_drag: " + error);
        }
        steps.release = args.value("release", true);

        if (!physics_tool->begin_scripted_drag(*scene_root, mesh, grab_point)) {
            return make_error_content("Drag refused: a Physics tool drag is active, or the body cannot be grabbed (see log)");
        }
        steps.request = m_current_request;
        m_physics_drag_steps = steps;
    }

    Physics_drag_steps& steps = m_physics_drag_steps.value();
    ++steps.frame;
    const float fraction = static_cast<float>(steps.frame) / static_cast<float>(steps.frame_count);
    physics_tool->step_scripted_drag(glm::mix(steps.start_goal, steps.end_goal, fraction));
    mark_current_request_progress();

    if ((steps.frame < steps.frame_count) && physics_tool->is_scripted_drag_active()) {
        m_defer_current_request = true;
        return {};
    }

    const Physics_drag_steps finished = steps;
    m_physics_drag_steps.reset();
    json state = state_json();
    const bool released = finished.release || !physics_tool->is_scripted_drag_active();
    if (finished.release) {
        physics_tool->release_target();
    }
    return make_json_content({
        {"frames",   finished.frame},
        {"released", released},
        {"state",    state}
    }).dump();
}

auto Mcp_server::action_set_node_transform(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!node) {
        json r = make_text_content("Node not found (a node created this frame attaches on the next frame - retry)");
        r["isError"] = true;
        return r.dump();
    }
    {
        const std::optional<std::string> refusal = read_only_part_refusal(*node);
        if (refusal.has_value()) {
            json r = make_text_content("set_node_transform: " + refusal.value() + "; nothing was changed");
            r["isError"] = true;
            return r.dump();
        }
    }

    const std::string space = args.value("space", "world");
    const bool world = (space == "world") || (space == "global");
    if (!world && (space != "local")) {
        json r = make_text_content("Invalid space '" + space + "' (expected 'world' or 'local')");
        r["isError"] = true;
        return r.dump();
    }

    std::string parse_error;
    auto read_floats = [&args, &parse_error](const char* key, float* out_values, std::size_t count) -> bool {
        if (!args.contains(key)) {
            return false;
        }
        const json& value = args.at(key);
        if (value.is_array() && (value.size() == count)) {
            for (std::size_t i = 0; i < count; ++i) {
                if (!value[i].is_number()) {
                    parse_error = std::string{key} + " must be an array of " + std::to_string(count) + " numbers";
                    return false;
                }
                out_values[i] = value[i].get<float>();
            }
            return true;
        }
        parse_error = std::string{key} + " must be an array of " + std::to_string(count) + " numbers";
        return false;
    };

    std::optional<glm::vec3> translation;
    std::optional<glm::quat> rotation;
    std::optional<glm::vec3> scale;
    float v[4];
    if (read_floats("translation",   v, 3)) { translation = glm::vec3{v[0], v[1], v[2]};       }
    if (read_floats("rotation_xyzw", v, 4)) { rotation    = make_unit_quaternion(v, "rotation_xyzw", parse_error); }
    if (read_floats("scale",         v, 3)) { scale       = glm::vec3{v[0], v[1], v[2]};       }
    if (!parse_error.empty()) {
        json r = make_text_content(parse_error);
        r["isError"] = true;
        return r.dump();
    }
    if (!translation.has_value() && !rotation.has_value() && !scale.has_value()) {
        json r = make_text_content("Nothing to set - provide translation, rotation_xyzw and/or scale");
        r["isError"] = true;
        return r.dump();
    }

    // ABSOLUTE set semantics (unlike transform_selection's drag-delta): the
    // provided components replace those of the node's current transform in
    // the requested space, in ONE call, without touching the selection (no
    // gizmo rebind, no kinematic hold on selected dynamic bodies).
    if (const std::string refusal = m_context.operation_stack->get_execute_now_refusal(); !refusal.empty()) {
        return make_error_content("set_node_transform: refused: " + refusal + "; nothing was changed");
    }
    // The call adopts the shown pose of what it sets (doc/editor/editor.md "Adopting a pose"): all three components in
    // world space. The others, and all of them while nothing may be adopted, start from their authored value.
    std::vector<const erhe::property::Dependency_property*> edited;
    if (world || translation.has_value()) { edited.push_back(erhe::scene::Node::translation_property.get_ptr()); }
    if (world || rotation.has_value())    { edited.push_back(erhe::scene::Node::rotation_property.get_ptr());    }
    if (world || scale.has_value())       { edited.push_back(erhe::scene::Node::scale_property.get_ptr());       }
    const Pose_adoption                              adoption              = find_pose_adoption(m_context, node, edited);
    const erhe::scene::Trs_transform                 authored_before       = node->authored_parent_from_node_transform();
    const std::optional<erhe::scene::Xform_op_stack> xform_op_stack_before = node->copy_xform_op_stack();
    const erhe::scene::Trs_transform                 start                 = adoption.is_empty()
        ? authored_before
        : with_transform_properties(authored_before, node->parent_from_node_transform(), edited);
    erhe::scene::Trs_transform trs = world ? node->world_from_node_transform() : start;
    if (translation.has_value()) { trs.set_translation(translation.value()); }
    if (rotation.has_value())    { trs.set_rotation   (rotation.value());    }
    if (scale.has_value())       { trs.set_scale      (scale.value());       }
    adoption.drop(m_context);
    if (world) {
        node->set_world_from_node(trs);
    } else {
        node->set_parent_from_node(trs);
    }
    // Channel locks hold for programmatic edits too; the enforced transform
    // is what the operation below records, so redo replays the masked pose.
    enforce_channel_locks(*node, start);

    // Applied immediately (so chained set_node_transform calls compose), then
    // recorded for undo: Node_transform_operation's execute is an idempotent
    // absolute re-apply. It also snaps the rigid body to the new pose
    // (teleport, no impulse) on execute and undo.
    std::vector<std::shared_ptr<Operation>> operations;
    operations.push_back(
        std::make_shared<Node_transform_operation>(
            Node_transform_operation::Parameters{
                .node                    = node,
                .parent_from_node_before = authored_before,
                .parent_from_node_after  = node->authored_parent_from_node_transform(),
                .xform_op_stack_before   = xform_op_stack_before,
                .pose_adoption           = adoption
            }
        )
    );
    // A moved locked kit layout node with a surface setting snaps its pieces to the surface again in the same entry (D3.9).
    if (m_context.level_kits != nullptr) {
        node->update_world_from_node();
        m_context.level_kits->append_layout_move_operations(*sr, std::span<const std::shared_ptr<erhe::scene::Node>>{&node, 1}, operations);
    }
    // Recorded now (K0.3): a kit flow that refuses the move gives the node its pose back and the call fails.
    const std::shared_ptr<Operation> entry = (operations.size() == 1)
        ? operations.front()
        : std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = std::move(operations)});
    m_context.operation_stack->execute_now(entry);
    if (entry->is_refused()) {
        return make_error_content("set_node_transform: refused: " + entry->get_error() + "; nothing was changed");
    }

    auto trs_to_json = [](const erhe::scene::Trs_transform& t) -> json {
        const glm::vec3 translation_out = t.get_translation();
        const glm::quat rotation_out    = t.get_rotation();
        const glm::vec3 scale_out       = t.get_scale();
        return json{
            {"translation",   {translation_out.x, translation_out.y, translation_out.z}},
            {"rotation_xyzw", {rotation_out.x, rotation_out.y, rotation_out.z, rotation_out.w}},
            {"scale",         {scale_out.x, scale_out.y, scale_out.z}}
        };
    };
    return make_json_content({
        {"node_name",       node->get_name()},
        {"node_id",         node->get_id()},
        {"space",           world ? "world" : "local"},
        {"local_transform", trs_to_json(node->parent_from_node_transform())},
        {"world_transform", trs_to_json(node->world_from_node_transform())}
    }).dump();
}

auto Mcp_server::action_ik_drag(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const std::shared_ptr<erhe::scene::Node> effector = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = effector ? read_only_part_refusal(*effector) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("ik_drag: " + layout_refusal.value() + "; nothing was changed");
    }
    if (!effector) {
        json r = make_text_content("Node not found (a node created this frame attaches on the next frame - retry)");
        r["isError"] = true;
        return r.dump();
    }
    // doc/plans/rigging/ik_drag_options.md R32: either one world target or a
    // path of world targets applied in order within the one gesture.
    auto error_result = [](const std::string& message) -> std::string {
        json r = make_text_content(message);
        r["isError"] = true;
        return r.dump();
    };
    auto parse_position = [](const json& value, glm::vec3& out) -> bool {
        if (!value.is_array() || (value.size() != 3)) {
            return false;
        }
        for (std::size_t i = 0; i < 3; ++i) {
            if (!value[i].is_number()) {
                return false;
            }
            out[static_cast<glm::length_t>(i)] = value[i].get<float>();
        }
        return true;
    };
    const bool has_target = args.contains("target");
    const bool has_path   = args.contains("path");
    if (has_target == has_path) {
        return error_result("give exactly one of target (one world position) or path (an array of world positions)");
    }
    std::vector<glm::vec3> targets;
    if (has_target) {
        glm::vec3 target{0.0f};
        if (!parse_position(args.at("target"), target)) {
            return error_result("target must be an array of 3 numbers (world coordinates)");
        }
        targets.push_back(target);
    } else {
        const json& path = args.at("path");
        if (!path.is_array() || path.empty()) {
            return error_result("path must be a non-empty array of [x, y, z] world positions");
        }
        targets.reserve(path.size());
        for (const json& entry : path) {
            glm::vec3 target{0.0f};
            if (!parse_position(entry, target)) {
                return error_result("path must be a non-empty array of [x, y, z] world positions");
            }
            targets.push_back(target);
        }
    }

    // doc/plans/rigging/ik_drag_options.md R10, R31: explicit arguments with
    // their own fixed defaults, never the Move tool's combos. Every value is
    // checked before any joint moves.
    Ik_drag_options options;
    const std::string orientation_string = args.value("effector_orientation", "keep_world");
    if (orientation_string == "follow_last_segment") {
        options.effector_orientation = Ik_effector_orientation::follow_last_segment;
    } else if (orientation_string != "keep_world") {
        return error_result("Invalid effector_orientation: " + orientation_string + " (keep_world, follow_last_segment)");
    }
    const std::string mid_chain_drag_string = args.value("mid_chain_drag", "rigid_children");
    if (mid_chain_drag_string == "pin_chain_end") {
        options.mid_chain_drag = Ik_mid_chain_drag::pin_chain_end;
    } else if (mid_chain_drag_string != "rigid_children") {
        return error_result("Invalid mid_chain_drag: " + mid_chain_drag_string + " (rigid_children, pin_chain_end)");
    }
    const std::string solve_from_string = args.value("solve_from", "drag_start");
    if (solve_from_string == "previous_step") {
        options.solve_from = Ik_solve_from::previous_step;
    } else if (solve_from_string != "drag_start") {
        return error_result("Invalid solve_from: " + solve_from_string + " (drag_start, previous_step)");
    }
    const std::string pole_alignment_string = args.value("pole_alignment", "snap");
    if (pole_alignment_string == "ease_in") {
        options.pole_alignment = Ik_pole_alignment::ease_in;
    } else if (pole_alignment_string != "snap") {
        return error_result("Invalid pole_alignment: " + pole_alignment_string + " (snap, ease_in)");
    }
    if (args.contains("pole_ease_distance")) {
        const json& value = args.at("pole_ease_distance");
        const float ease_distance = value.is_number() ? value.get<float>() : 0.0f;
        if (!value.is_number() || !(ease_distance >= 0.05f) || !(ease_distance <= 2.0f)) {
            return error_result(
                "Invalid pole_ease_distance: " + value.dump() + " (a number in [0.05, 2], a fraction of the chain's reach)"
            );
        }
        options.pole_ease_distance = ease_distance;
    }

    // One complete gesture: discovery, one solve per target against an
    // absolute world target, and one compound operation covering the joints
    // it moved (doc/plans/rigging/pole_target.md R22). Nothing here reads UI
    // state - no selection, no gizmo, no Transform tool setting.
    Ik_drag drag;
    if (!drag.begin(effector, options)) {
        json r = make_text_content(
            "No IK chain for '" + effector->get_name() +
            "': the effector must be a bone (or a node parented under one) that is not ik_lock, with at least one bone ancestor"
        );
        r["isError"] = true;
        return r.dump();
    }
    // The lower chain's first joint is the effector, the last of the upper chain.
    std::vector<Node_edit_start> edits;
    const std::vector<std::shared_ptr<erhe::scene::Node>>& upper = drag.get_upper_joints();
    const std::vector<std::shared_ptr<erhe::scene::Node>>& lower = drag.get_lower_joints();
    for (std::size_t i = 0; i < upper.size() + lower.size(); ++i) {
        if (i != upper.size()) {
            Node_edit_start& edit = edits.emplace_back();
            capture_node_edit((i < upper.size()) ? upper[i] : lower[i - upper.size()], edit);
            adopt_node_pose(m_context, edit);
        }
    }
    for (const glm::vec3& step_target : targets) {
        drag.apply(step_target);
    }
    const glm::vec3 target = targets.back();

    auto joints_to_json = [](const std::vector<std::shared_ptr<erhe::scene::Node>>& chain_joints) -> json {
        json out = json::array();
        for (const std::shared_ptr<erhe::scene::Node>& joint : chain_joints) {
            const glm::vec3 position = glm::vec3{joint->position_in_world()};
            out.push_back(
                json{
                    {"id",       joint->get_id()},
                    {"name",     joint->get_name()},
                    {"position", {position.x, position.y, position.z}}
                }
            );
        }
        return out;
    };
    // joints: the upper chain, root .. effector; lower_joints: under
    // pin_chain_end the lower chain, effector .. end joint (empty without one,
    // doc/plans/rigging/ik_drag_options.md R21).
    const json joints       = joints_to_json(drag.get_upper_joints());
    const json lower_joints = joints_to_json(drag.get_lower_joints());

    Compound_operation::Parameters compound_parameters;
    for (Node_edit_start& edit : edits) {
        const Node_edit_end end = end_node_edit(m_context, edit);
        if (end.is_changed) {
            compound_parameters.operations.push_back(end.operation);
        }
    }
    const bool is_recorded = !compound_parameters.operations.empty();
    if (is_recorded) {
        m_context.operation_stack->queue(std::make_shared<Compound_operation>(std::move(compound_parameters)));
    }

    const std::shared_ptr<erhe::scene::Node> pole = drag.get_pole_node();
    json result{
        {"effector_id",   effector->get_id()},
        {"effector_name", effector->get_name()},
        {"target",        {target.x, target.y, target.z}},
        {"joints",        joints},
        {"lower_joints",  lower_joints},
        {"pole",          nullptr},
        {"pole_angle",    drag.has_pole() ? drag.get_pole_angle() : 0.0f},
        {"effector_orientation", orientation_string},
        {"mid_chain_drag", mid_chain_drag_string},
        {"solve_from",    solve_from_string},
        {"pole_alignment",     pole_alignment_string},
        {"pole_ease_distance", options.pole_ease_distance},
        {"pole_weight",        drag.get_pole_weight()},
        {"steps",         targets.size()},
        {"recorded",      is_recorded}
    };
    if (pole) {
        result["pole"] = pole->get_reference_path();
    }
    return make_json_content(result).dump();
}

// Strict argument checking for the shape/placement tools: an unrecognized
// key silently falling back to defaults is a whole CLASS of trap (capsule
// 'radius' ignored -> default radii tripped the tapered-capsule length check
// mid-build; the old box swap_xy quirk; _version field drops), so these
// tools REJECT keys their schema does not know instead of ignoring them.
namespace {

using Key_list = std::vector<const char*>;

// Placement keys accepted by place_brush_instance (shared by create_shape,
// place_brush and place_brush_instances).
const Key_list placement_keys{
    "scene_name", "name", "position", "rotation_xyzw", "parent_node_id", "parent_node_name",
    "material_name", "material_id", "scale", "mass", "motion_mode", "pose_node"
};

auto collect_unrecognized_keys(const json& args, const std::vector<Key_list>& allowed_lists) -> std::string
{
    std::string unrecognized;
    for (const auto& [key, value] : args.items()) {
        static_cast<void>(value);
        bool known = false;
        for (const auto& allowed : allowed_lists) {
            for (const char* allowed_key : allowed) {
                if (key == allowed_key) {
                    known = true;
                    break;
                }
            }
            if (known) {
                break;
            }
        }
        if (!known) {
            if (!unrecognized.empty()) {
                unrecognized += ", ";
            }
            unrecognized += key;
        }
    }
    return unrecognized;
}

auto make_unrecognized_keys_error(const std::string& tool_and_context, const std::string& unrecognized, const std::vector<Key_list>& allowed_lists) -> std::string
{
    std::string accepted;
    for (const auto& allowed : allowed_lists) {
        for (const char* key : allowed) {
            if (!accepted.empty()) {
                accepted += ", ";
            }
            accepted += key;
        }
    }
    json r = mcp_server_detail::make_text_content(
        tool_and_context + ": unrecognized argument(s): " + unrecognized +
        " (accepted: " + accepted + ")"
    );
    r["isError"] = true;
    return r.dump();
}

} // anonymous namespace

// Instance placement shared by place_brush, place_brush_instances and
// create_shape. Every placement of one brush shares its Primitive (and thus
// GPU buffers / raytrace shape) - this is THE reuse path: create a shape
// once, place it N times.
auto Mcp_server::place_brush_instance(
    const json&                               args,
    Scene_root&                               sr,
    Brush&                                    brush,
    json&                                     result,
    const std::shared_ptr<erhe::Hierarchy>&   parent_override,
    std::shared_ptr<erhe::scene::Node>*       out_attach_node
) -> std::string
{
    auto read_vec3 = [&args](const char* key, glm::vec3& out_value) {
        const json value = args.value(key, json());
        if (value.is_array() && (value.size() == 3)) {
            out_value = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
        }
    };

    auto library = sr.get_content_library();

    std::shared_ptr<erhe::primitive::Material> material;
    const std::string material_name = args.value("material_name", "");
    const std::size_t material_id   = get_integer(args, "material_id", std::size_t{0});
    if (material_id != 0) {
        // The id path reaches materials in any scene's library AND the
        // asset manager's loaded containers (which live in no scene) -
        // the R5.4 verification surface for meshes using container
        // materials.
        material = find_material_by_id(material_id);
        if (!material) {
            json r = make_text_content("Material not found with id: " + std::to_string(material_id));
            r["isError"] = true;
            return r.dump();
        }
    }
    if (!material && !material_name.empty() && library) {
        const auto& mat_list = library->get_all<erhe::primitive::Material>();
        for (const auto& mat : mat_list) {
            if (mat->get_name() == material_name) {
                material = mat;
                break;
            }
        }
    }
    if (!material && library) {
        material = library->get_default_material();
    }
    if (!material) {
        json r = make_text_content("No materials available");
        r["isError"] = true;
        return r.dump();
    }

    glm::vec3 position{0.0f};
    read_vec3("position", position);

    std::optional<glm::quat> rotation;
    {
        const json value = args.value("rotation_xyzw", json());
        if (!value.is_null()) {
            const bool is_four_numbers =
                value.is_array() && (value.size() == 4) &&
                std::all_of(value.begin(), value.end(), [](const json& element) { return element.is_number(); });
            if (!is_four_numbers) {
                return make_error_content("rotation_xyzw must be an array of 4 numbers");
            }
            const float xyzw[4]{value[0].get<float>(), value[1].get<float>(), value[2].get<float>(), value[3].get<float>()};
            std::string rotation_error{};
            rotation = make_unit_quaternion(xyzw, "rotation_xyzw", rotation_error);
            if (!rotation.has_value()) {
                return make_error_content(rotation_error);
            }
        }
    }

    // Any prim parents the instance (doc/erhe/usd_compatibility_design.md C5); the
    // instance keeps the world transform the placement arguments give it.
    std::shared_ptr<erhe::Hierarchy> parent = parent_override;
    if (!parent && (args.contains("parent_node_id") || args.contains("parent_node_name"))) {
        std::string error{};
        parent = find_unique_prim_in_scene(sr, args, "parent_node_id", "parent_node_name", "Parent", Absent_prim::error, error);
        if (!parent) {
            return make_error_content(error);
        }
    }
    if (parent) {
        // Structure protection (doc/erhe/usd_compatibility_design.md X2).
        const std::optional<std::string> child_refusal = instance_child_refusal(*parent);
        if (child_refusal.has_value()) {
            log_mcp->info("brush placement refused: {}", child_refusal.value());
            return make_error_content(child_refusal.value());
        }
    }

    // "scale" as a number is the brush bake scale (geometry, collision
    // shape, volume and inertia all scale - the right choice for physics
    // parts); as an array of 3 it becomes node-space TRS scale composed
    // into the world transform (visual anisotropy - collision shapes do
    // NOT follow node scale, so use it with motion_mode "none").
    double scale = 1.0;
    std::optional<glm::vec3> node_scale;
    if (args.contains("scale")) {
        const json& value = args.at("scale");
        if (value.is_number()) {
            scale = value.get<double>();
        } else if (value.is_array() && (value.size() == 3)) {
            node_scale = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
        }
    }
    std::optional<float> mass_override;
    if (args.contains("mass") && args.at("mass").is_number()) {
        mass_override = args.at("mass").get<float>();
    }
    // "none" = pure visual instance: the Node_physics values the brush
    // instancing writes are cleared again before the node enters the
    // scene. Saves one strip pass per part on physics-driven assemblies
    // (e.g. swaying trees whose child parts must not collide).
    const std::string motion_mode_text = args.value("motion_mode", "dynamic");
    const bool skip_physics = (motion_mode_text == "none");
    const erhe::physics::Motion_mode motion_mode = parse_motion_mode(
        skip_physics ? "static" : motion_mode_text,
        erhe::physics::Motion_mode::e_dynamic
    );

    const std::string instance_name = args.value("name", "");

    // Asked for a stand-in: the instance is made by the code that also queues its insert.
    if (!skip_physics && parent) {
        erhe::scene::Xform instance{instance_name.empty() ? std::string_view{brush.get_name()} : std::string_view{instance_name}};
        instance.set_value(Node_physics::motion_mode_property, motion_mode);
        const std::string refusal = get_scene_exclusivity_refusal(instance, Exclusivity_change::reparent, Exclusivity_details{.parent = parent.get()});
        if (!refusal.empty()) {
            return make_error_content("brush placement: " + refusal + "; motion_mode none places it without a body");
        }
    }

    // pose_node: insert an extra rigid (position + rotation, NO scale) node
    // and hang the scaled instance under it as a leaf. Node scale scales the
    // whole subtree, so children of a scaled instance would inherit it; the
    // pose node is the safe attach point for children (and for constraint
    // carriers - it keeps the rotated frame the instance mesh would have had).
    const bool pose_node = args.value("pose_node", false);
    std::shared_ptr<erhe::scene::Node> attach_node{};
    if (pose_node) {
        // Built directly (not via Scene_commands::create_new_xform): the
        // requested parent may be a same-batch pose node whose insert is still
        // queued - it has no item host yet, which create_new_xform's
        // scene-root resolution requires. Ops execute in queue order, so the
        // chain attaches parent-first.
        attach_node = std::make_shared<erhe::scene::Xform>(instance_name.empty() ? std::string{brush.get_name()} : instance_name);
        // visible: inert while the node is empty, but child prims added later
        // inherit their visibility from the node.
        attach_node->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        glm::mat4 pose_world = erhe::math::create_translation<float>(position);
        if (rotation.has_value()) {
            pose_world = pose_world * glm::mat4_cast(rotation.value());
        }
        // Not yet attached (the insert executes on the next editor frame);
        // the world transform set now is preserved by Node::set_parent.
        attach_node->set_world_from_node(pose_world);
        m_context.operation_stack->queue(
            std::make_shared<Item_insert_remove_operation>(
                Item_insert_remove_operation::Parameters{
                    .context = m_context,
                    .item    = attach_node,
                    .parent  = parent ? parent : std::static_pointer_cast<erhe::Hierarchy>(sr.get_scene().get_root_node()),
                    .mode    = Item_insert_remove_operation::Mode::insert
                }
            )
        );
        parent = attach_node;
    }

    glm::mat4 world_from_node = erhe::math::create_translation<float>(position);
    if (rotation.has_value()) {
        world_from_node = world_from_node * glm::mat4_cast(rotation.value());
    }
    if (node_scale.has_value()) {
        world_from_node = world_from_node * erhe::math::create_scale<float>(node_scale.value());
    }
    auto instance_node = place_brush_in_scene(m_context, brush, sr, world_from_node, material, scale, motion_mode, parent, 0, mass_override);
    if (!instance_node) {
        json r = make_text_content("Failed to create shape instance");
        r["isError"] = true;
        return r.dump();
    }
    if (skip_physics) {
        clear_node_physics(*instance_node.get());
        Node_physics_system* const system = find_node_physics_system(*instance_node.get());
        if (system != nullptr) {
            system->set_collision_shape(*instance_node.get(), {});
        }
    }
    // Per-instance name renames the NODE only: the mesh keeps the brush name,
    // so instances of one brush stay content-identical for glTF export dedup.
    if (pose_node) {
        instance_node->set_name((instance_name.empty() ? std::string{brush.get_name()} : instance_name) + " Mesh");
    } else if (!instance_name.empty()) {
        instance_node->set_name(instance_name);
    }
    if (!attach_node) {
        attach_node = instance_node;
    }
    if (out_attach_node != nullptr) {
        *out_attach_node = attach_node;
    }
    result["node_name"]   = attach_node->get_name();
    result["node_id"]     = attach_node->get_id();
    if (pose_node) {
        result["mesh_node_id"] = instance_node->get_id();
    }
    result["material"]    = material->get_name();
    result["position"]    = {position.x, position.y, position.z};
    result["motion_mode"] = skip_physics ? "none" : motion_mode_to_string(motion_mode);
    result["parent"]      = parent ? parent->get_name() : "(scene root)";
    if (rotation.has_value()) {
        result["rotation_xyzw"] = {rotation->x, rotation->y, rotation->z, rotation->w};
    }
    if (node_scale.has_value()) {
        result["node_scale"] = {node_scale->x, node_scale->y, node_scale->z};
    } else {
        result["scale"] = scale;
    }
    if (mass_override.has_value()) {
        result["mass"] = mass_override.value();
    }
    return {};
}

auto Mcp_server::action_place_brush(const json& args) -> std::string
{
    const Key_list brush_keys{"brush_id", "brush_name"};
    const std::string unrecognized = collect_unrecognized_keys(args, {placement_keys, brush_keys});
    if (!unrecognized.empty()) {
        return make_unrecognized_keys_error("place_brush", unrecognized, {placement_keys, brush_keys});
    }

    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    auto library = sr->get_content_library();
    if (!library) {
        json r = make_text_content("No brushes in scene");
        r["isError"] = true;
        return r.dump();
    }

    const std::size_t brush_id   = get_integer(args, "brush_id", std::size_t{0});
    const std::string brush_name = args.value("brush_name", "");
    std::shared_ptr<Brush> brush;
    const auto& brush_list = library->get_all<Brush>();
    for (const auto& b : brush_list) {
        if ((brush_id != 0) ? (b->get_id() == brush_id) : (b->get_name() == brush_name)) {
            brush = b;
            break;
        }
    }
    if (!brush) {
        json r = make_text_content(
            (brush_id != 0)
                ? "Brush not found with id: " + std::to_string(brush_id)
                : brush_name.empty()
                    ? std::string{"Provide brush_id or brush_name"}
                    : "Brush not found with name: " + brush_name
        );
        r["isError"] = true;
        return r.dump();
    }

    json result = {
        {"brush",    brush->get_name()},
        {"brush_id", brush->get_id()}
    };
    const std::string error = place_brush_instance(args, *sr, *brush, result);
    if (!error.empty()) {
        return error;
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_place_brush_instances(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    auto library = sr->get_content_library();
    if (!library) {
        json r = make_text_content("No brushes in scene");
        r["isError"] = true;
        return r.dump();
    }
    const json placements = args.value("placements", json::array());
    if (!placements.is_array() || placements.empty()) {
        json r = make_text_content("placements must be a non-empty array");
        r["isError"] = true;
        return r.dump();
    }
    const json defaults = args.value("defaults", json::object());

    // Validate EVERY placement's keys before applying any, so a typo'd key
    // never leaves a half-applied batch behind.
    const Key_list batch_placement_keys{"brush_id", "brush_name", "parent_index"};
    {
        const Key_list top_level_keys{"scene_name", "defaults", "placements"};
        const std::string top_unrecognized = collect_unrecognized_keys(args, {top_level_keys});
        if (!top_unrecognized.empty()) {
            return make_unrecognized_keys_error("place_brush_instances", top_unrecognized, {top_level_keys});
        }
        for (std::size_t i = 0; i < placements.size(); ++i) {
            json p = defaults;
            p.update(placements[i]);
            const std::string unrecognized = collect_unrecognized_keys(p, {placement_keys, batch_placement_keys});
            if (!unrecognized.empty()) {
                return make_unrecognized_keys_error(
                    "place_brush_instances placements[" + std::to_string(i) + "]",
                    unrecognized,
                    {placement_keys, batch_placement_keys}
                );
            }
            // These throw for a value that is no id or index; the loop below reads them after it has placed others.
            for (const char* const key : {"brush_id", "material_id", "parent_node_id", "parent_index"}) {
                static_cast<void>(get_integer(p, key, std::size_t{0}));
            }
        }
    }

    const auto& brush_list = library->get_all<Brush>();
    auto find_brush = [&brush_list](const json& p) -> std::shared_ptr<Brush> {
        const std::size_t brush_id   = get_integer(p, "brush_id", std::size_t{0});
        const std::string brush_name = p.value("brush_name", "");
        for (const auto& b : brush_list) {
            if ((brush_id != 0) ? (b->get_id() == brush_id) : (!brush_name.empty() && (b->get_name() == brush_name))) {
                return b;
            }
        }
        return {};
    };

    // Attach nodes of the placements so far: parent_index lets a placement
    // parent under an EARLIER placement in this same call (same-frame nodes
    // are not findable by id, so chains - branch segments, nested parts -
    // could not be batched otherwise).
    std::vector<std::shared_ptr<erhe::scene::Node>> attach_nodes;
    attach_nodes.reserve(placements.size());
    json results = json::array();
    for (std::size_t i = 0; i < placements.size(); ++i) {
        json p = defaults;
        p.update(placements[i]);
        const std::shared_ptr<Brush> brush = find_brush(p);
        if (!brush) {
            json r = make_text_content(
                "placements[" + std::to_string(i) + "]: brush not found (give brush_id or brush_name); " +
                std::to_string(i) + " earlier placement(s) were applied"
            );
            r["isError"] = true;
            return r.dump();
        }
        std::shared_ptr<erhe::Hierarchy> parent_override{};
        if (p.contains("parent_index")) {
            const std::size_t parent_index = get_integer(p, "parent_index", std::size_t{0});
            if ((parent_index >= i) || !attach_nodes[parent_index]) {
                json r = make_text_content(
                    "placements[" + std::to_string(i) + "]: parent_index " + std::to_string(parent_index) +
                    " must reference an earlier placement in this call; " +
                    std::to_string(i) + " earlier placement(s) were applied"
                );
                r["isError"] = true;
                return r.dump();
            }
            parent_override = attach_nodes[parent_index];
        }
        json result = {
            {"brush",    brush->get_name()},
            {"brush_id", brush->get_id()}
        };
        std::shared_ptr<erhe::scene::Node> attach_node{};
        const std::string error = place_brush_instance(p, *sr, *brush, result, parent_override, &attach_node);
        if (!error.empty()) {
            // The per-placement error response already carries isError; note
            // how far the batch got (earlier placements stay applied).
            json r = make_text_content(
                "placements[" + std::to_string(i) + "] failed; " +
                std::to_string(i) + " earlier placement(s) were applied. Inner error follows: " + error
            );
            r["isError"] = true;
            return r.dump();
        }
        attach_nodes.push_back(attach_node);
        results.push_back(std::move(result));
    }
    return make_json_content({
        {"count",      results.size()},
        {"placements", std::move(results)}
    }).dump();
}

auto Mcp_server::action_create_shape(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    const std::string shape = args.value("shape", "");
    if (
        (shape != "box")       && (shape != "uv_sphere") && (shape != "cone")               && (shape != "capsule")     &&
        (shape != "torus")     && (shape != "disc")      && (shape != "triangle")           && (shape != "quad")        &&
        (shape != "rectangle") && (shape != "convex_hull") && (shape != "regular_polyhedron") && (shape != "sweep")
    ) {
        json r = make_text_content("Invalid shape '" + shape + "' (expected box, uv_sphere, cone, capsule, torus, disc, triangle, quad, rectangle, convex_hull, regular_polyhedron or sweep)");
        r["isError"] = true;
        return r.dump();
    }

    // Per-shape geometry-key allowlists: 'radius' is valid on a uv_sphere but
    // NOT on a capsule (which takes bottom_radius / top_radius), so a global
    // allowlist would not catch the cross-shape traps this check exists for.
    // Keep in sync with the parsing below and the create_shape tool schema
    // (config/editor/mcp_tools.json).
    {
        const Key_list creation_keys{"shape", "instance", "add_brush"};
        Key_list geometry_keys{};
        if      (shape == "box")                { geometry_keys = {"size", "steps", "power"}; }
        else if (shape == "uv_sphere")          { geometry_keys = {"radius", "slice_count", "stack_count", "uv_scale"}; }
        else if (shape == "cone")               { geometry_keys = {"height", "bottom_radius", "top_radius", "use_top", "use_bottom", "slice_count", "stack_count"}; }
        else if (shape == "capsule")            { geometry_keys = {"length", "bottom_radius", "top_radius", "slice_count", "stack_count"}; }
        else if (shape == "torus")              { geometry_keys = {"major_radius", "minor_radius", "major_steps", "minor_steps"}; }
        else if (shape == "disc")               { geometry_keys = {"outer_radius", "inner_radius", "slice_count", "stack_count"}; }
        else if (shape == "triangle")           { geometry_keys = {"radius"}; }
        else if (shape == "quad")               { geometry_keys = {"edge"}; }
        else if (shape == "rectangle")          { geometry_keys = {"width", "height", "front_face", "back_face"}; }
        else if (shape == "regular_polyhedron") { geometry_keys = {"kind", "radius"}; }
        else if (shape == "convex_hull")        { geometry_keys = {"points"}; }
        else if (shape == "sweep")              { geometry_keys = {"profile", "profile_end", "spine", "spine_steps", "taper", "twist_deg", "start_cap", "end_cap"}; }
        const std::string unrecognized = collect_unrecognized_keys(args, {placement_keys, creation_keys, geometry_keys});
        if (!unrecognized.empty()) {
            return make_unrecognized_keys_error("create_shape (" + shape + ")", unrecognized, {geometry_keys, placement_keys, creation_keys});
        }
    }

    const bool make_instance = args.value("instance", true);
    const bool add_brush     = args.value("add_brush", false);
    if (!make_instance && !add_brush) {
        json r = make_text_content("Nothing to do - enable instance and/or add_brush");
        r["isError"] = true;
        return r.dump();
    }

    auto read_vec3 = [&args](const char* key, glm::vec3& out_value) {
        const json value = args.value(key, json());
        if (value.is_array() && (value.size() == 3)) {
            out_value = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
        }
    };
    // The counts have the limits of the mesh nodes of a geometry graph.
    std::string count_error;
    const auto read_count = [&args, &shape, &count_error](const char* key, const int min_value, int& io_value) {
        const std::string error = read_integer(args, key, min_value, mesh_count_max, io_value);
        if (count_error.empty() && !error.empty()) {
            count_error = fmt::format("create_shape ({}): {}", shape, error);
        }
    };

    Brush_data brush_create_info{
        .context      = m_context,
        .name         = args.value("name", shape),
        .build_info   = erhe::primitive::Build_info{
            .primitive_types = {
                .fill_triangles          = true,
                .fill_triangles_expanded = true,
                .edge_lines              = true,
                .corner_points           = true,
                .centroid_points         = true
            },
            .buffer_info     = m_context.mesh_memory->make_primitive_buffer_info()
        },
        .normal_style = erhe::primitive::Normal_style::point_normals,
        .density      = 1.0f
    };

    std::shared_ptr<Brush> brush;
    json parameters_echo = json::object();
    if (shape == "box") {
        Box_parameters parameters;
        read_vec3 ("size",  parameters.size);
        if (args.contains("steps")) {
            const json& steps = args["steps"];
            if (!steps.is_array() || (steps.size() != 3)) {
                return make_error_content("create_shape (box): steps must be an array of 3 integers");
            }
            for (int axis = 0; axis < 3; ++axis) {
                const json step{{"steps", steps[static_cast<std::size_t>(axis)]}};
                if (const std::string error = read_integer(step, "steps", 0, mesh_box_max_subdivisions, parameters.subdivisions[axis]); !error.empty()) {
                    return make_error_content("create_shape (box): each of " + error);
                }
            }
        }
        parameters.power = args.value("power", parameters.power);
        brush = Create_box::create_brush(brush_create_info, parameters);
        parameters_echo = {
            {"size",  {parameters.size.x, parameters.size.y, parameters.size.z}},
            {"steps", {parameters.subdivisions.x, parameters.subdivisions.y, parameters.subdivisions.z}},
            {"power", parameters.power}
        };
    } else if (shape == "uv_sphere") {
        Uv_sphere_parameters parameters;
        parameters.radius      = args.value("radius",      parameters.radius);
        read_count("slice_count", erhe::geometry::shapes::sphere_min_slice_count, parameters.slice_count);
        read_count("stack_count", erhe::geometry::shapes::sphere_min_stack_count, parameters.stack_count);
        if (!count_error.empty()) {
            return make_error_content(count_error);
        }
        if (args.contains("uv_scale")) {
            const json& uv_scale = args["uv_scale"];
            if (!uv_scale.is_array() || (uv_scale.size() != 2) || !uv_scale[0].is_number() || !uv_scale[1].is_number()) {
                json r = make_text_content("create_shape (uv_sphere): 'uv_scale' must be [u, v]");
                r["isError"] = true;
                return r.dump();
            }
            parameters.texcoord_scale = glm::vec2{uv_scale[0].get<float>(), uv_scale[1].get<float>()};
        }
        brush = Create_uv_sphere::create_brush(brush_create_info, parameters);
        parameters_echo = {
            {"radius",      parameters.radius},
            {"slice_count", parameters.slice_count},
            {"stack_count", parameters.stack_count},
            {"uv_scale",    {parameters.texcoord_scale.x, parameters.texcoord_scale.y}}
        };
    } else if (shape == "cone") {
        Cone_parameters parameters;
        parameters.height        = args.value("height",        parameters.height);
        parameters.bottom_radius = args.value("bottom_radius", parameters.bottom_radius);
        parameters.top_radius    = args.value("top_radius",    parameters.top_radius);
        parameters.use_top       = args.value("use_top",       parameters.use_top);
        parameters.use_bottom    = args.value("use_bottom",    parameters.use_bottom);
        read_count("slice_count", 3, parameters.slice_count);
        read_count("stack_count", 1, parameters.stack_count);
        if (!count_error.empty()) {
            return make_error_content(count_error);
        }
        brush = Create_cone::create_brush(brush_create_info, parameters);
        parameters_echo = {
            {"height",        parameters.height},
            {"bottom_radius", parameters.bottom_radius},
            {"top_radius",    parameters.top_radius},
            {"use_top",       parameters.use_top},
            {"use_bottom",    parameters.use_bottom},
            {"slice_count",   parameters.slice_count},
            {"stack_count",   parameters.stack_count}
        };
    } else if (shape == "capsule") {
        Capsule_parameters parameters;
        parameters.length                 = args.value("length",        parameters.length);
        parameters.bottom_radius          = args.value("bottom_radius", parameters.bottom_radius);
        parameters.top_radius             = args.value("top_radius",    parameters.top_radius);
        read_count("slice_count", 3, parameters.slice_count);
        read_count("stack_count", 1, parameters.hemisphere_stack_count);
        if (!count_error.empty()) {
            return make_error_content(count_error);
        }
        // make_capsule() requires |bottom_radius - top_radius| < length when the
        // radii differ: the tangent cone between the cap spheres exists only
        // while neither sphere contains the other.
        if (
            (parameters.bottom_radius != parameters.top_radius) &&
            (parameters.length <= std::abs(parameters.bottom_radius - parameters.top_radius))
        ) {
            json r = make_text_content("Tapered capsule requires length > |bottom_radius - top_radius|");
            r["isError"] = true;
            return r.dump();
        }
        brush = Create_capsule::create_brush(brush_create_info, parameters);
        parameters_echo = {
            {"length",        parameters.length},
            {"bottom_radius", parameters.bottom_radius},
            {"top_radius",    parameters.top_radius},
            {"slice_count",   parameters.slice_count},
            {"stack_count",   parameters.hemisphere_stack_count},
            {"tapered",       parameters.bottom_radius != parameters.top_radius}
        };
    } else if (shape == "torus") {
        Torus_parameters parameters;
        parameters.major_radius = args.value("major_radius", parameters.major_radius);
        parameters.minor_radius = args.value("minor_radius", parameters.minor_radius);
        read_count("major_steps", 3, parameters.major_steps);
        read_count("minor_steps", 3, parameters.minor_steps);
        if (!count_error.empty()) {
            return make_error_content(count_error);
        }
        brush = Create_torus::create_brush(brush_create_info, parameters);
        parameters_echo = {
            {"major_radius", parameters.major_radius},
            {"minor_radius", parameters.minor_radius},
            {"major_steps",  parameters.major_steps},
            {"minor_steps",  parameters.minor_steps}
        };
    } else {
        // Shapes generated straight from erhe_geometry (no Create-window
        // class): build geometry, process, wrap into a Brush. Flat shapes
        // (disc / triangle / quad / rectangle) get an explicit thin-box
        // collision shape - Brush's automatic convex hull needs volume.
        auto finish_brush = [&brush_create_info](
            const std::shared_ptr<erhe::geometry::Geometry>& geometry,
            const erhe::primitive::Normal_style              normal_style
        ) -> std::shared_ptr<Brush> {
            geometry->process(
                {
                    .flags =
                        erhe::geometry::Geometry::process_flag_connect |
                        erhe::geometry::Geometry::process_flag_build_edges |
                        erhe::geometry::Geometry::process_flag_generate_facet_texture_coordinates
                }
            );
            brush_create_info.geometry     = geometry;
            brush_create_info.normal_style = normal_style;
            return std::make_shared<Brush>(brush_create_info);
        };
        if (shape == "disc") {
            const float outer_radius = args.value("outer_radius", 1.0f);
            const float inner_radius = args.value("inner_radius", 0.0f);
            int         slice_count  = 32;
            int         stack_count  = 2;
            read_count("slice_count", 3, slice_count);
            read_count("stack_count", 1, stack_count);
            if (!count_error.empty()) {
                return make_error_content(count_error);
            }
            auto geometry = std::make_shared<erhe::geometry::Geometry>("disc");
            erhe::geometry::shapes::make_disc(geometry->get_mesh(), outer_radius, inner_radius, slice_count, stack_count);
            brush_create_info.collision_shape = erhe::physics::ICollision_shape::create_box_shape_shared(
                glm::vec3{outer_radius, outer_radius, 0.01f}
            );
            brush = finish_brush(geometry, erhe::primitive::Normal_style::corner_normals);
            parameters_echo = {
                {"outer_radius", outer_radius},
                {"inner_radius", inner_radius},
                {"slice_count",  slice_count},
                {"stack_count",  stack_count}
            };
        } else if (shape == "triangle") {
            const float radius = args.value("radius", 1.0f);
            auto geometry = std::make_shared<erhe::geometry::Geometry>("triangle");
            erhe::geometry::shapes::make_triangle(geometry->get_mesh(), radius);
            brush_create_info.collision_shape = erhe::physics::ICollision_shape::create_box_shape_shared(
                glm::vec3{radius, radius, 0.01f}
            );
            brush = finish_brush(geometry, erhe::primitive::Normal_style::corner_normals);
            parameters_echo = {{"radius", radius}};
        } else if (shape == "quad") {
            const float edge = args.value("edge", 1.0f);
            auto geometry = std::make_shared<erhe::geometry::Geometry>("quad");
            erhe::geometry::shapes::make_quad(geometry->get_mesh(), edge);
            brush_create_info.collision_shape = erhe::physics::ICollision_shape::create_box_shape_shared(
                glm::vec3{0.5f * edge, 0.5f * edge, 0.01f}
            );
            brush = finish_brush(geometry, erhe::primitive::Normal_style::corner_normals);
            parameters_echo = {{"edge", edge}};
        } else if (shape == "rectangle") {
            const float width      = args.value("width",      1.0f);
            const float height     = args.value("height",     1.0f);
            const bool  front_face = args.value("front_face", true);
            const bool  back_face  = args.value("back_face",  true);
            auto geometry = std::make_shared<erhe::geometry::Geometry>("rectangle");
            erhe::geometry::shapes::make_rectangle(geometry->get_mesh(), width, height, front_face, back_face);
            brush_create_info.collision_shape = erhe::physics::ICollision_shape::create_box_shape_shared(
                glm::vec3{0.5f * width, 0.5f * height, 0.01f}
            );
            brush = finish_brush(geometry, erhe::primitive::Normal_style::corner_normals);
            parameters_echo = {
                {"width",      width},
                {"height",     height},
                {"front_face", front_face},
                {"back_face",  back_face}
            };
        } else if (shape == "regular_polyhedron") {
            const std::string kind   = args.value("kind", "icosahedron");
            const float       radius = args.value("radius", 1.0f);
            auto geometry = std::make_shared<erhe::geometry::Geometry>(kind);
            if      (kind == "tetrahedron")   { erhe::geometry::shapes::make_tetrahedron  (geometry->get_mesh(), radius); }
            else if (kind == "cube")          { erhe::geometry::shapes::make_cube         (geometry->get_mesh(), radius); }
            else if (kind == "octahedron")    { erhe::geometry::shapes::make_octahedron   (geometry->get_mesh(), radius); }
            else if (kind == "dodecahedron")  { erhe::geometry::shapes::make_dodecahedron (geometry->get_mesh(), radius); }
            else if (kind == "icosahedron")   { erhe::geometry::shapes::make_icosahedron  (geometry->get_mesh(), radius); }
            else if (kind == "cuboctahedron") { erhe::geometry::shapes::make_cuboctahedron(geometry->get_mesh(), radius); }
            else {
                json r = make_text_content("Invalid kind '" + kind + "' (tetrahedron, cube, octahedron, dodecahedron, icosahedron, cuboctahedron)");
                r["isError"] = true;
                return r.dump();
            }
            brush = finish_brush(geometry, erhe::primitive::Normal_style::corner_normals);
            parameters_echo = {{"kind", kind}, {"radius", radius}};
        } else if (shape == "sweep") {
            erhe::geometry::shapes::Sweep_parameters parameters;
            const auto parse_vec2_list = [&args](const char* key, std::vector<glm::vec2>& out) -> std::string {
                const json list = args.value(key, json::array());
                for (const auto& entry : list) {
                    if (!entry.is_array() || (entry.size() != 2)) {
                        return std::string{key} + " entries must be [x, y] arrays";
                    }
                    out.emplace_back(entry[0].get<float>(), entry[1].get<float>());
                }
                return {};
            };
            std::string parse_error = parse_vec2_list("profile", parameters.profile);
            if (parse_error.empty()) { parse_error = parse_vec2_list("profile_end", parameters.profile_end); }
            if (parse_error.empty()) { parse_error = parse_vec2_list("taper",       parameters.taper); }
            if (parse_error.empty()) {
                const json spine_json = args.value("spine", json::array());
                for (const auto& entry : spine_json) {
                    if (!entry.is_array() || (entry.size() != 3)) {
                        parse_error = "spine entries must be [x, y, z] arrays";
                        break;
                    }
                    parameters.spine.emplace_back(entry[0].get<float>(), entry[1].get<float>(), entry[2].get<float>());
                }
            }
            if (parse_error.empty() && (parameters.profile.size() < 3)) {
                parse_error = "sweep needs a profile of at least 3 [x, y] points (closed CCW cross-section)";
            }
            if (parse_error.empty() && !parameters.profile_end.empty() && (parameters.profile_end.size() != parameters.profile.size())) {
                parse_error = "profile_end must have the same point count as profile";
            }
            if (parse_error.empty() && (parameters.spine.size() < 2)) {
                parse_error = "sweep needs a spine of at least 2 [x, y, z] bezier control points";
            }
            constexpr std::size_t max_points = static_cast<std::size_t>(mesh_count_max);
            if (parse_error.empty() && ((parameters.profile.size() > max_points) || (parameters.spine.size() > max_points) || (parameters.taper.size() > max_points))) {
                parse_error = fmt::format("sweep takes at most {} points in profile, spine and taper", max_points);
            }
            parameters.spine_steps = 16;
            read_count("spine_steps", 1, parameters.spine_steps);
            if (parse_error.empty()) {
                parse_error = count_error;
            }
            if (!parse_error.empty()) {
                json r = make_text_content(parse_error);
                r["isError"] = true;
                return r.dump();
            }
            parameters.twist       = glm::radians(args.value("twist_deg", 0.0f));
            parameters.start_cap   = args.value("start_cap", true);
            parameters.end_cap     = args.value("end_cap", true);
            auto geometry = std::make_shared<erhe::geometry::Geometry>("sweep");
            erhe::geometry::shapes::make_sweep(geometry->get_mesh(), parameters);
            if (geometry->get_mesh().facets.nb() == 0) {
                json r = make_text_content("sweep produced no facets");
                r["isError"] = true;
                return r.dump();
            }
            // Smooth normals: blades / vines / trim read as one fair surface;
            // sharp profile corners still shade as creases via edge angles.
            brush = finish_brush(geometry, erhe::primitive::Normal_style::point_normals);
            parameters_echo = {
                {"profile_points", parameters.profile.size()},
                {"spine_points",   parameters.spine.size()},
                {"spine_steps",    parameters.spine_steps},
                {"twist_deg",      args.value("twist_deg", 0.0f)}
            };
        } else { // convex_hull
            const json points_json = args.value("points", json::array());
            std::vector<glm::vec3> points;
            for (const auto& point : points_json) {
                if (!point.is_array() || (point.size() != 3)) {
                    json r = make_text_content("points entries must be [x, y, z] arrays");
                    r["isError"] = true;
                    return r.dump();
                }
                points.emplace_back(point[0].get<float>(), point[1].get<float>(), point[2].get<float>());
            }
            // A hull needs four affinely independent points; make_convex_hull()
            // refuses anything else (it takes the geogram lock itself).
            auto geometry = std::make_shared<erhe::geometry::Geometry>("convex_hull");
            if (!erhe::geometry::shapes::make_convex_hull(geometry->get_mesh(), points)) {
                const erhe::math::Affine_span affine_span = erhe::math::classify_affine_span(
                    std::span<const glm::vec3>{points}
                );
                const std::string message = (affine_span == erhe::math::Affine_span::volumetric)
                    ? std::string{"convex_hull failed to build a hull from the given points"}
                    : std::string{"convex_hull needs 4 points spanning a volume: "} + erhe::math::c_str(affine_span);
                json r = make_text_content(message);
                r["isError"] = true;
                return r.dump();
            }
            // Smooth normals: authored hulls (ship hulls etc.) read as a
            // fair surface, and the near-coplanar triangle fans CSG carving
            // produces later do not show up as flat-shaded zigzag facets.
            brush = finish_brush(geometry, erhe::primitive::Normal_style::point_normals);
            parameters_echo = {{"point_count", points.size()}};
        }
    }

    if (!brush) {
        json r = make_text_content("Failed to create shape: " + shape);
        r["isError"] = true;
        return r.dump();
    }

    json result = {
        {"shape",      shape},
        {"name",       brush->get_name()},
        {"parameters", parameters_echo}
    };

    auto library = sr->get_content_library();
    if (add_brush) {
        if (!library) {
            json r = make_text_content("No brush library in scene");
            r["isError"] = true;
            return r.dump();
        }
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{library->mutex};
        library->add(brush);
        result["brush_id"] = brush->get_id();
    }

    if (make_instance) {
        const std::string error = place_brush_instance(args, *sr, *brush, result);
        if (!error.empty()) {
            return error;
        }
    }

    return make_json_content(result).dump();
}

auto Mcp_server::action_create_node(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    // Any prim may parent any other prim (doc/erhe/usd_compatibility_design.md C5),
    // so the parent is looked up as a prim: a new prim goes under a Scope as
    // readily as under an Xform.
    std::shared_ptr<erhe::Hierarchy> parent{};
    if (args.contains("parent_node_id") || args.contains("parent_node_name")) {
        parent = find_prim_in_scene(*sr, args, "parent_node_id", "parent_node_name");
        if (!parent) {
            json r = make_text_content("Parent node not found");
            r["isError"] = true;
            return r.dump();
        }
        // Structure protection (doc/erhe/usd_compatibility_design.md X2).
        const std::optional<std::string> child_refusal = instance_child_refusal(*parent);
        if (child_refusal.has_value()) {
            log_mcp->info("create_node refused: {}", child_refusal.value());
            return make_error_content(child_refusal.value());
        }
    } else {
        parent = sr->get_hosted_scene()->get_root_node();
    }

    const std::string prim_type = args.value("prim_type", "Xform");
    if ((prim_type != "Xform") && (prim_type != "Scope")) {
        json r = make_text_content("Invalid prim_type '" + prim_type + "' (expected Xform or Scope)");
        r["isError"] = true;
        return r.dump();
    }

    const std::string name = args.value("name", "");

    if (prim_type == "Scope") {
        // A Scope has no transform, so "position" has no meaning on it and is
        // refused rather than silently dropped.
        if (args.contains("position")) {
            json r = make_text_content("A Scope prim has no transform: 'position' is not accepted with prim_type 'Scope'");
            r["isError"] = true;
            return r.dump();
        }
        const std::shared_ptr<erhe::Scope> scope = m_context.scene_commands->create_new_scope(parent.get());
        if (!scope) {
            json r = make_text_content("Failed to create scope");
            r["isError"] = true;
            return r.dump();
        }
        if (!name.empty()) {
            scope->set_name(name);
        }
        return make_json_content({
            {"node_name", scope->get_name()},
            {"node_id",   scope->get_id()},
            {"prim_type", std::string{scope->get_prim_type_name()}},
            {"parent",    parent->get_name()},
            {"queued",    true} // the insert operation executes on the next editor frame
        }).dump();
    }

    const std::shared_ptr<erhe::scene::Node> node = m_context.scene_commands->create_new_xform(parent.get());
    if (!node) {
        json r = make_text_content("Failed to create node");
        r["isError"] = true;
        return r.dump();
    }

    if (!name.empty()) {
        node->set_name(name);
    }

    glm::vec3 position{0.0f};
    const json pos_json = args.value("position", json());
    if (pos_json.is_array() && (pos_json.size() == 3)) {
        position = glm::vec3{pos_json[0].get<float>(), pos_json[1].get<float>(), pos_json[2].get<float>()};
    }
    // The node is not yet attached (the insert executes on the next editor
    // frame); setting the world transform now is preserved by Node::set_parent.
    node->set_world_from_node(erhe::math::create_translation<float>(position));

    return make_json_content({
        {"node_name", node->get_name()},
        {"node_id",   node->get_id()},
        {"prim_type", std::string{node->get_prim_type_name()}},
        {"parent",    parent->get_name()},
        {"position",  {position.x, position.y, position.z}},
        {"queued",    true} // the insert operation executes on the next editor frame
    }).dump();
}

auto Mcp_server::action_create_light(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    const std::string type_str = args.value("type", "directional");
    if ((type_str != "directional") && (type_str != "point") && (type_str != "spot")) {
        json r = make_text_content("Invalid light type '" + type_str + "' (expected directional, point or spot)");
        r["isError"] = true;
        return r.dump();
    }
    const erhe::scene::Light_type type = parse_light_type(type_str, erhe::scene::Light_type::directional);

    auto read_vec3 = [&args](const char* key, glm::vec3& out_value) {
        const json value = args.value(key, json());
        if (value.is_array() && (value.size() == 3)) {
            out_value = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
        }
    };

    glm::vec3 position{0.0f};
    read_vec3("position", position);
    glm::vec3 color{1.0f, 1.0f, 1.0f};
    read_vec3("color", color);
    const float       intensity   = args.value("intensity",   1.0f);
    const bool        cast_shadow = args.value("cast_shadow", true);
    // Directional lights have no meaningful range (parallel rays); point / spot
    // default to the same 25.0 the editor's Scene_builder uses.
    const float       range       = args.value("range", (type == erhe::scene::Light_type::directional) ? 0.0f : 25.0f);
    const std::string name        = args.value("name", "MCP light");

    // A Light is a prim (doc/erhe/usd_compatibility_design.md C5): it carries its
    // own transform, so the light IS the node the caller addresses.
    std::shared_ptr<erhe::scene::Node>  node;
    std::shared_ptr<erhe::scene::Light> light;
    {
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{sr->item_host_mutex};
        light = std::make_shared<erhe::scene::Light>(name);
        node  = light;
        light->set_light_type(type);
        light->set_color(color);
        light->set_intensity(intensity);
        light->set_range(range);
        light->set_cast_shadow(cast_shadow);
        light->layer_id    = sr->layers().light()->id;
        if (args.contains("inner_spot_angle")) { light->set_inner_spot_angle(args.value("inner_spot_angle", light->get_inner_spot_angle())); }
        if (args.contains("outer_spot_angle")) { light->set_outer_spot_angle(args.value("outer_spot_angle", light->get_outer_spot_angle())); }
        light->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui | editor::Editor_item_flags::show_debug_visualizations);
        // The node is attached to the scene via the queued insert operation below;
        // set the world transform now (preserved by Node::set_parent).
        node->set_world_from_node(erhe::math::create_translation<float>(position));
    }

    // Insert the light node into the scene root via an undoable operation,
    // executed NOW rather than queued: the returned node_id is attached and
    // addressable by the caller's next tool call (a queued insert left the
    // node invisible to find_node_in_scene until the next frame).
    const std::shared_ptr<erhe::scene::Node>& root_node = sr->get_scene().get_root_node();
    m_context.operation_stack->execute_now(
        std::make_shared<Item_insert_remove_operation>(
            Item_insert_remove_operation::Parameters{
                .context = m_context,
                .item    = node,
                .parent  = root_node,
                .mode    = Item_insert_remove_operation::Mode::insert
            }
        )
    );

    return make_json_content({
        {"light_name",  light->get_name()},
        {"light_id",    light->get_id()},
        {"node_name",   node->get_name()},
        {"node_id",     node->get_id()},
        {"type",        type_str},
        {"color",       {color.x, color.y, color.z}},
        {"intensity",   intensity},
        {"range",       range},
        {"cast_shadow", cast_shadow},
        {"position",    {position.x, position.y, position.z}},
        {"queued",      false} // inserted synchronously; immediately addressable
    }).dump();
}

auto Mcp_server::action_create_child_prim(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::string type_key = args.value("type", "");
    if (type_key.empty()) {
        return make_error_content("Missing 'type' (child prim catalog key)");
    }

    // A child prim kind (Mesh, Camera, Light, Joint, Curve) goes under any prim
    // (doc/erhe/usd_compatibility_design.md C5).
    const Child_prim_type_info* const child_prim_info = find_child_prim_type(type_key);
    if (child_prim_info == nullptr) {
        return make_error_content("Unknown child prim type: " + type_key);
    }
    const std::shared_ptr<erhe::Hierarchy> parent = find_prim_in_scene(*sr, args, "node_id", "node_name");
    if (!parent) {
        return make_error_content("Prim not found (give node_id or node_name)");
    }
    // Structure protection (doc/erhe/usd_compatibility_design.md X2).
    const std::optional<std::string> child_refusal = instance_child_refusal(*parent);
    if (child_refusal.has_value()) {
        log_mcp->info("create_child_prim refused: {}", child_refusal.value());
        return make_error_content(child_refusal.value());
    }
    child_prim_info->make(*m_context.scene_commands, *parent);
    return make_json_content({
        {"added",   true},
        {"queued",  true}, // the insert operation executes on the next editor frame
        {"node",    parent->get_name()},
        {"node_id", parent->get_id()},
        {"type",    type_key}
    }).dump();
}

auto Mcp_server::action_edit_light(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    // Accept light_id / light_name, and also bare id / name for convenience.
    std::shared_ptr<erhe::scene::Light> light = find_light_in_scene(*sr, args, "light_id", "light_name");
    if (!light) {
        light = find_light_in_scene(*sr, args, "id", "name");
    }
    if (!light) {
        json r = make_text_content("Light not found (specify light_id or light_name)");
        r["isError"] = true;
        return r.dump();
    }

    auto read_vec3 = [&args](const char* key, glm::vec3& out_value) -> bool {
        const json value = args.value(key, json());
        if (value.is_array() && (value.size() == 3)) {
            out_value = glm::vec3{value[0].get<float>(), value[1].get<float>(), value[2].get<float>()};
            return true;
        }
        return false;
    };

    // Every field is one Property_set_operation (the position one
    // Node_transform_operation), executed now as one undo entry, the path
    // the Properties window takes for the same fields.
    std::vector<std::shared_ptr<Operation>> operations;
    const auto set_property = [&](const erhe::property::Dependency_property& property, const erhe::property::Property_value& value) {
        operations.push_back(
            std::make_shared<Property_set_operation>(
                light,
                property,
                light->read_local_state(property),
                std::optional<erhe::property::Local_state>{erhe::property::Local_state{value}}
            )
        );
    };
    if (args.contains("type")) {
        const std::string type_str = args.value("type", "");
        if ((type_str != "directional") && (type_str != "point") && (type_str != "spot")) {
            json r = make_text_content("Invalid light type '" + type_str + "' (expected directional, point or spot)");
            r["isError"] = true;
            return r.dump();
        }
        // Light::type re-buckets the light for rendering (forward variant +
        // shadow technique). Other type-dependent fields (e.g. range) are
        // left exactly as provided by the caller.
        set_property(erhe::scene::Light::light_type_property.get(), erhe::property::make_value(parse_light_type(type_str, light->get_light_type())));
    }
    glm::vec3 color{};
    if (read_vec3("color", color)) {
        set_property(erhe::scene::Light::color_property.get(), erhe::property::Property_value{color});
    }
    if (args.contains("intensity")) {
        set_property(erhe::scene::Light::intensity_property.get(), erhe::property::Property_value{args.value("intensity", light->get_intensity())});
    }
    if (args.contains("range")) {
        set_property(erhe::scene::Light::range_property.get(), erhe::property::Property_value{args.value("range", light->get_range())});
    }
    if (args.contains("cast_shadow")) {
        set_property(erhe::scene::Light::cast_shadow_property.get(), erhe::property::Property_value{args.value("cast_shadow", light->get_cast_shadow())});
    }
    if (args.contains("inner_spot_angle")) {
        set_property(erhe::scene::Light::inner_spot_angle_property.get(), erhe::property::Property_value{args.value("inner_spot_angle", light->get_inner_spot_angle())});
    }
    if (args.contains("outer_spot_angle")) {
        set_property(erhe::scene::Light::outer_spot_angle_property.get(), erhe::property::Property_value{args.value("outer_spot_angle", light->get_outer_spot_angle())});
    }
    glm::vec3 position{};
    const bool has_position = read_vec3("position", position);
    if (has_position) {
        // The light's world transform becomes a translation to `position`.
        const std::shared_ptr<erhe::scene::Node> parent = light->get_parent_node();
        const glm::mat4 world_from_light  = erhe::math::create_translation<float>(position);
        const glm::mat4 parent_from_light = parent ? (parent->node_from_world() * world_from_light) : world_from_light;
        operations.push_back(
            std::make_shared<Node_transform_operation>(
                Node_transform_operation::Parameters{
                    .node                    = light,
                    .parent_from_node_before = light->parent_from_node_transform(),
                    .parent_from_node_after  = erhe::scene::Trs_transform{parent_from_light},
                    .xform_op_stack_before   = light->copy_xform_op_stack()
                }
            )
        );
    }
    if (!operations.empty()) {
        m_context.operation_stack->execute_now(
            (operations.size() == 1)
                ? operations.front()
                : std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = std::move(operations)})
        );
    }

    json changed = json::object();
    if (args.contains("type")) {
        changed["type"] = args.value("type", "");
    }
    if (args.contains("color")) {
        const glm::vec3 value = light->get_color();
        changed["color"] = {value.x, value.y, value.z};
    }
    if (args.contains("intensity")) {
        changed["intensity"] = light->get_intensity();
    }
    if (args.contains("range")) {
        changed["range"] = light->get_range();
    }
    if (args.contains("cast_shadow")) {
        changed["cast_shadow"] = light->get_cast_shadow();
    }
    if (args.contains("inner_spot_angle")) {
        changed["inner_spot_angle"] = light->get_inner_spot_angle();
    }
    if (args.contains("outer_spot_angle")) {
        changed["outer_spot_angle"] = light->get_outer_spot_angle();
    }
    if (has_position) {
        changed["position"] = {position.x, position.y, position.z};
    }

    return make_json_content({
        {"light_id",   light->get_id()},
        {"light_name", light->get_name()},
        {"changed",    changed}
    }).dump();
}

auto Mcp_server::action_edit_camera(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    const std::size_t camera_id   = args.contains("camera_id") ? get_integer(args, "camera_id", std::size_t{0}) : get_integer(args, "id", std::size_t{0});
    const std::string camera_name = args.contains("camera_name") ? args.value("camera_name", "") : args.value("name", "");
    std::shared_ptr<erhe::scene::Camera> camera{};
    for (const std::shared_ptr<erhe::scene::Camera>& candidate : sr->get_scene().get_cameras()) {
        if ((camera_id != 0) ? (candidate->get_id() == camera_id) : (!camera_name.empty() && (candidate->get_name() == camera_name))) {
            camera = candidate;
            break;
        }
    }
    if (!camera) {
        json r = make_text_content("Camera not found (specify camera_id or camera_name)");
        r["isError"] = true;
        return r.dump();
    }

    // One Property_set_operation per field, executed now as one undo entry.
    // z_near / z_far edit the clip range of the camera's projection type
    // (Projection::get_z_near()): the orthographic pair for an orthographic
    // camera, the perspective pair otherwise.
    std::vector<std::shared_ptr<Operation>> operations;
    const auto set_property = [&](const erhe::property::Dependency_property& property, const float value) {
        operations.push_back(
            std::make_shared<Property_set_operation>(
                camera,
                property,
                camera->read_local_state(property),
                std::optional<erhe::property::Local_state>{erhe::property::Local_state{erhe::property::Property_value{value}}}
            )
        );
    };
    const bool orthographic = camera->projection()->is_orthographic();
    if (args.contains("exposure")) {
        set_property(erhe::scene::Camera::exposure_property.get(), args.value("exposure", camera->get_exposure()));
    }
    if (args.contains("shadow_range")) {
        set_property(erhe::scene::Camera::shadow_range_property.get(), args.value("shadow_range", camera->get_shadow_range()));
    }
    if (args.contains("fov_y")) {
        set_property(erhe::scene::Camera::fov_y_property.get(), args.value("fov_y", camera->projection()->fov_y));
    }
    if (args.contains("z_near")) {
        set_property(
            orthographic ? erhe::scene::Camera::orthographic_z_near_property.get() : erhe::scene::Camera::perspective_z_near_property.get(),
            args.value("z_near", camera->projection()->get_z_near())
        );
    }
    if (args.contains("z_far")) {
        set_property(
            orthographic ? erhe::scene::Camera::orthographic_z_far_property.get() : erhe::scene::Camera::perspective_z_far_property.get(),
            args.value("z_far", camera->projection()->get_z_far())
        );
    }
    if (!operations.empty()) {
        m_context.operation_stack->execute_now(
            (operations.size() == 1)
                ? operations.front()
                : std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = std::move(operations)})
        );
    }

    json changed = json::object();
    if (args.contains("exposure")) {
        changed["exposure"] = camera->get_exposure();
    }
    if (args.contains("shadow_range")) {
        changed["shadow_range"] = camera->get_shadow_range();
    }
    if (args.contains("fov_y")) {
        changed["fov_y"] = camera->projection()->fov_y;
    }
    if (args.contains("z_near")) {
        changed["z_near"] = camera->projection()->get_z_near();
    }
    if (args.contains("z_far")) {
        changed["z_far"] = camera->projection()->get_z_far();
    }

    return make_json_content({
        {"camera_id",   camera->get_id()},
        {"camera_name", camera->get_name()},
        {"changed",     changed}
    }).dump();
}

auto Mcp_server::action_advance_time(const json& args) -> std::string
{
    Time* time = m_context.time;
    if (time == nullptr) {
        json r = make_text_content("Time not available");
        r["isError"] = true;
        return r.dump();
    }

    const auto mode_it = args.find("mode");
    if (mode_it != args.end()) {
        if (!mode_it->is_string()) {
            json r = make_text_content("mode must be a string: wall_clock, paused or manual");
            r["isError"] = true;
            return r.dump();
        }
        const std::string mode_name = mode_it->get<std::string>();
        if (mode_name == "wall_clock") {
            time->set_time_mode(Time_mode::wall_clock);
        } else if (mode_name == "paused") {
            time->set_time_mode(Time_mode::paused);
        } else if (mode_name == "manual") {
            time->set_time_mode(Time_mode::manual);
        } else {
            json r = make_text_content("Unknown mode: " + mode_name + " (wall_clock, paused or manual)");
            r["isError"] = true;
            return r.dump();
        }
    }

    const double seconds     = args.value("seconds", 0.0);
    const double max_step_ms = args.value("max_step_ms", 0.0);
    // A frame runs all physics steps of its max_step_ms before it answers a request.
    constexpr double c_max_seconds = 3600.0;
    constexpr double c_max_step_ms = 1000.0;
    if (!(seconds >= 0.0) || !(seconds <= c_max_seconds) || !(max_step_ms >= 0.0) || !(max_step_ms <= c_max_step_ms)) {
        return make_error_content(fmt::format("seconds must be in [0, {}] and max_step_ms in [0, {}]", c_max_seconds, c_max_step_ms));
    }
    const int64_t advance_ns  = static_cast<int64_t>(std::llround(seconds * 1e9));
    const int64_t max_step_ns = static_cast<int64_t>(std::llround(max_step_ms * 1e6));
    if ((advance_ns > 0) || (max_step_ns > 0)) {
        time->request_simulation_advance(advance_ns, max_step_ns);
    }

    const char* mode_name = "wall_clock";
    switch (time->get_time_mode()) {
        case Time_mode::paused: mode_name = "paused"; break;
        case Time_mode::manual: mode_name = "manual"; break;
        default: break;
    }
    return make_json_content({
        {"mode",              mode_name},
        {"pending_seconds",   static_cast<double>(time->get_pending_simulation_advance_ns()) * 1e-9},
        {"simulation_time_s", static_cast<double>(time->get_simulation_time_ns()) * 1e-9},
        {"frame_number",      time->get_frame_number()},
        {"host_clock",        (time->get_fixed_frame_duration_ns() > 0) ? "deterministic" : "wall_clock"},
        {"host_time_s",       static_cast<double>(time->get_frame_start_time_ns()) * 1e-9}
    }).dump();
}

// Returns after the given number of frames; each pass is progress, so only a single frame over
// get_request_timeout() expires it (doc/agents/mcp_ui_driving.md "Standing rules").
auto Mcp_server::action_wait_frames(const json& args) -> std::string
{
    constexpr int64_t c_max_wait_frames = c_max_request_frames;
    if (m_current_request->wait_frames_remaining < 0) {
        const json frames_value = args.contains("frames") ? args.at("frames") : json(1);
        if (!frames_value.is_number_integer() || (frames_value.get<int64_t>() < 1) || (frames_value.get<int64_t>() > c_max_wait_frames)) {
            json r = make_text_content("frames must be an integer in [1, " + std::to_string(c_max_wait_frames) + "]");
            r["isError"] = true;
            return r.dump();
        }
        m_current_request->wait_frames_remaining = frames_value.get<int>();
    }
    if (m_current_request->wait_frames_remaining > 0) {
        --m_current_request->wait_frames_remaining;
        mark_current_request_progress();
        m_defer_current_request = true;
        return {};
    }
    return make_json_content({
        {"frames",       get_integer(args, "frames", 1)},
        {"frame_number", (m_context.time != nullptr) ? m_context.time->get_frame_number() : 0}
    }).dump();
}

// The level of one or more spdlog categories, for the run the caller is
// driving: a diagnostic a script needs from `logs/log.txt` - the geometry
// graph's per-node evaluation trace, say - is below the level
// `config/editor/logging.json` leaves the category at, and turning it up
// there would make every ordinary run carry it. The levels are the spdlog
// names ("trace", "debug", "info", "warn", "err", "critical", "off"), and a
// category the process has no logger for is reported rather than applied.
auto Mcp_server::action_set_log_levels(const json& args) -> std::string
{
    const auto loggers_it = args.find("loggers");
    if ((loggers_it == args.end()) || !loggers_it->is_object() || loggers_it->empty()) {
        return make_error_content("set_log_levels: 'loggers' must be a non-empty object of category -> level");
    }
    std::vector<std::pair<std::string, std::string>> name_level_pairs;
    json                                             applied = json::array();
    json                                             unknown = json::array();
    for (const auto& [name, level] : loggers_it->items()) {
        if (!level.is_string()) {
            return make_error_content("set_log_levels: the level of '" + name + "' must be a string");
        }
        if (spdlog::get(name) == nullptr) {
            unknown.push_back(name);
            continue;
        }
        name_level_pairs.emplace_back(name, level.get<std::string>());
        applied.push_back(json{{"name", name}, {"level", level.get<std::string>()}});
    }
    erhe::log::configure_log_levels(name_level_pairs);
    return make_json_content({
        {"applied", applied},
        {"unknown", unknown}
    }).dump();
}

// Moves any prim under any prim (doc/erhe/usd_compatibility_design.md C5): scene
// nodes, resources (materials, brushes, styles, ...) and Scopes alike. The
// move is one set_parent: erhe::Hierarchy detaches from the old parent and
// attaches to the new one inside the call, so the removal note the detach
// records is cancelled by the attach before the frame's flush - a move does
// not read as a removal (doc/editor/import_undo_reference_clearing.md).
auto Mcp_server::action_reparent_item(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* const sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }

    std::string error{};
    const std::shared_ptr<erhe::Hierarchy> item = find_unique_prim_in_scene(*sr, args, "item_id", "item_name", "Item", Absent_prim::error, error);
    if (!item) {
        return make_error_content(error);
    }
    const std::shared_ptr<erhe::Hierarchy> new_parent = find_unique_prim_in_scene(*sr, args, "parent_id", "parent_name", "Parent", Absent_prim::scene_root, error);
    if (!new_parent) {
        return make_error_content(error);
    }

    const std::optional<std::string> refusal = prim_move_refusal(*item, *new_parent);
    if (refusal.has_value()) {
        log_mcp->info("reparent_item refused: {}", refusal.value());
        return make_error_content(refusal.value());
    }
    const std::string exclusivity_refusal = get_scene_exclusivity_refusal(*item, Exclusivity_change::reparent, Exclusivity_details{.parent = new_parent.get()});
    if (!exclusivity_refusal.empty()) {
        return make_error_content("reparent_item: " + exclusivity_refusal + "; nothing was changed");
    }

    std::shared_ptr<Operation> parent_change = std::make_shared<Item_parent_change_operation>(
        new_parent,
        item,
        std::shared_ptr<erhe::Hierarchy>{},
        std::shared_ptr<erhe::Hierarchy>{}
    );
    // S6.5: a surface attachment record the new parent makes inert goes in the same entry.
    std::shared_ptr<Operation> surface_follow_up = Level_kits::make_reparent_surface_follow_up(*item, new_parent.get());
    m_context.operation_stack->queue(
        surface_follow_up
            ? std::make_shared<Compound_operation>(Compound_operation::Parameters{.operations = {std::move(parent_change), std::move(surface_follow_up)}})
            : std::move(parent_change)
    );

    return make_json_content({
        {"item",      item->get_name()},
        {"item_id",   item->get_id()},
        {"parent",    new_parent->get_name()},
        {"parent_id", new_parent->get_id()},
        {"queued",    true} // the parent change executes on the next editor frame
    }).dump();
}

// A chain of Scopes (folders) along a slash-separated path below any prim:
// every segment the tree does not hold yet becomes a Scope under the one
// before it, as one undoable operation executed immediately, so the new
// Scopes are addressable by the next call.
auto Mcp_server::action_create_scope(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::string path       = args.value("path", "");
    if (path.empty()) {
        return make_error_content("'path' is required");
    }
    Scene_root* const sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }

    std::string error{};
    std::shared_ptr<erhe::Hierarchy> parent = find_unique_prim_in_scene(*sr, args, "parent_id", "parent_name", "Parent", Absent_prim::scene_root, error);
    if (!parent) {
        return make_error_content(error);
    }

    // Walk the existing prefix of the path, then collect the names still
    // missing.
    std::vector<std::string> missing_names{};
    std::size_t start = 0;
    while (start < path.size()) {
        const std::size_t slash = path.find('/', start);
        const std::string name  = (slash == std::string::npos) ? path.substr(start) : path.substr(start, slash - start);
        start = (slash == std::string::npos) ? path.size() : (slash + 1);
        if (name.empty()) {
            continue;
        }
        if (missing_names.empty()) {
            std::shared_ptr<erhe::Hierarchy> next{};
            for (const std::shared_ptr<erhe::Hierarchy>& child : parent->get_children()) {
                if (child && (child->get_name() == name)) {
                    next = child;
                    break;
                }
            }
            if (next) {
                parent = next;
                continue;
            }
        }
        missing_names.push_back(name);
    }
    if (missing_names.empty()) {
        return make_error_content("Prim already exists at path: " + path);
    }
    const std::optional<std::string> child_refusal = instance_child_refusal(*parent);
    if (child_refusal.has_value()) {
        log_mcp->info("create_scope refused: {}", child_refusal.value());
        return make_error_content(child_refusal.value());
    }

    Compound_operation::Parameters compound{};
    std::shared_ptr<erhe::Hierarchy> chain_parent = parent;
    std::shared_ptr<erhe::Scope>     scope{};
    for (const std::string& name : missing_names) {
        scope = std::make_shared<erhe::Scope>(name);
        scope->enable_flag_bits(erhe::Item_flags::show_in_ui);
        compound.operations.push_back(
            std::make_shared<Item_insert_remove_operation>(
                Item_insert_remove_operation::Parameters{
                    .context = m_context,
                    .item    = scope,
                    .parent  = chain_parent,
                    .mode    = Item_insert_remove_operation::Mode::insert
                }
            )
        );
        chain_parent = scope;
    }
    if (compound.operations.size() == 1) {
        m_context.operation_stack->execute_now(compound.operations.front());
    } else {
        m_context.operation_stack->execute_now(std::make_shared<Compound_operation>(std::move(compound)));
    }

    return make_json_content({
        {"scope",         scope->get_name()},
        {"scope_id",      scope->get_id()},
        {"path",          scope->get_path()},
        {"created_count", missing_names.size()},
        {"scene",         sr->get_name()}
    }).dump();
}

auto Mcp_server::action_clipboard_copy_nodes(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    const json ids_json = args.value("node_ids", json::array());
    std::set<std::size_t> target_ids;
    for (const auto& v : ids_json) {
        if (v.is_number()) {
            target_ids.insert(to_integer<std::size_t>(v, "node_ids"));
        }
    }
    if (target_ids.empty()) {
        json r = make_text_content("node_ids must name at least one node");
        r["isError"] = true;
        return r.dump();
    }

    // Same semantics as the interactive Copy (Selection::copy_selection):
    // the clipboard holds ownerless CLONES; the clones transitively pin the
    // shared resources (e.g. mesh materials), which the scene-close leak
    // watchdog reports as intentional clipboard pins.
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    json copied = json::array();
    // Any prim is copied, a Scope as readily as a node
    // (doc/erhe/usd_compatibility_design.md C5).
    std::set<std::size_t> copied_ids;
    for (const std::shared_ptr<erhe::Item_base>& item : find_items_by_ids(*sr, target_ids)) {
        if (!copied_ids.insert(item->get_id()).second) {
            continue; // find_items_by_ids reports a camera or light prim once per list it is in
        }
        const std::optional<std::string> refusal = copy_refusal(*item);
        if (refusal.has_value()) {
            return make_error_content("clipboard_copy_nodes: " + refusal.value() + "; nothing was copied");
        }
        items.push_back(item);
        copied.push_back(item->get_name());
    }
    if (items.empty()) {
        json r = make_text_content("No nodes found for the given node_ids");
        r["isError"] = true;
        return r.dump();
    }
    m_context.clipboard->copy_items(items);

    return make_json_content({
        {"copied_count", static_cast<int>(items.size())},
        {"copied",       copied}
    }).dump();
}

auto Mcp_server::action_clipboard_paste(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");

    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    // Any prim is a paste target (doc/erhe/usd_compatibility_design.md C5).
    std::string error{};
    const std::shared_ptr<erhe::Hierarchy> parent_node = find_unique_prim_in_scene(*sr, args, "parent_id", "parent_name", "Parent", Absent_prim::scene_root, error);
    if (!parent_node) {
        return make_error_content(error);
    }

    // Structure protection (doc/erhe/usd_compatibility_design.md X2).
    const std::optional<std::string> child_refusal = instance_child_refusal(*parent_node);
    if (child_refusal.has_value()) {
        log_mcp->info("clipboard_paste refused: {}", child_refusal.value());
        return make_error_content(child_refusal.value());
    }

    for (const std::shared_ptr<erhe::Item_base>& item : m_context.clipboard->get_contents()) {
        const erhe::Hierarchy* const hierarchy = dynamic_cast<const erhe::Hierarchy*>(item.get());
        const std::string refusal = (hierarchy != nullptr)
            ? get_scene_exclusivity_refusal(*hierarchy, Exclusivity_change::reparent, Exclusivity_details{.parent = parent_node.get()})
            : std::string{};
        if (!refusal.empty()) {
            return make_error_content("clipboard_paste: " + refusal + "; nothing was changed");
        }
    }

    const bool pasted = m_context.clipboard->try_paste(parent_node, parent_node->get_child_count());
    if (!pasted) {
        json r = make_text_content("Paste failed (empty clipboard or no paste target)");
        r["isError"] = true;
        return r.dump();
    }

    return make_json_content({
        {"pasted_into_scene", sr->get_name()},
        {"parent",            parent_node->get_name()}
    }).dump();
}

auto Mcp_server::action_lock_items(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const json ids_json = args.value("ids", json::array());
    std::set<std::size_t> target_ids;
    for (const auto& v : ids_json) {
        if (v.is_number()) target_ids.insert(to_integer<std::size_t>(v, "ids"));
    }
    auto items = find_items_by_ids(*sr, target_ids);
    if (const std::optional<std::string> refusal = read_only_part_refusal_of_any(std::span<const std::shared_ptr<erhe::Item_base>>{items}); refusal.has_value()) {
        return make_error_content("lock_items: " + refusal.value() + "; nothing was changed");
    }
    for (auto& item : items) {
        item->set_lock_edit(true);
    }
    return make_json_content({{"locked_count", static_cast<int>(items.size())}}).dump();
}

auto Mcp_server::action_unlock_items(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const json ids_json = args.value("ids", json::array());
    std::set<std::size_t> target_ids;
    for (const auto& v : ids_json) {
        if (v.is_number()) target_ids.insert(to_integer<std::size_t>(v, "ids"));
    }
    auto items = find_items_by_ids(*sr, target_ids);
    if (const std::optional<std::string> refusal = read_only_part_refusal_of_any(std::span<const std::shared_ptr<erhe::Item_base>>{items}); refusal.has_value()) {
        return make_error_content("unlock_items: " + refusal.value() + "; nothing was changed");
    }
    for (auto& item : items) {
        item->set_lock_edit(false);
    }
    return make_json_content({{"unlocked_count", static_cast<int>(items.size())}}).dump();
}

auto Mcp_server::action_add_tags(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const json ids_json  = args.value("ids", json::array());
    const json tags_json = args.value("tags", json::array());
    std::set<std::size_t> target_ids;
    for (const auto& v : ids_json) {
        if (v.is_number()) target_ids.insert(to_integer<std::size_t>(v, "ids"));
    }
    std::vector<std::string> tags;
    for (const auto& v : tags_json) {
        if (v.is_string()) tags.push_back(v.get<std::string>());
    }
    auto items = find_items_by_ids(*sr, target_ids);
    if (const std::optional<std::string> refusal = read_only_part_refusal_of_any(std::span<const std::shared_ptr<erhe::Item_base>>{items}); refusal.has_value()) {
        return make_error_content("add_tags: " + refusal.value() + "; nothing was changed");
    }
    for (auto& item : items) {
        for (const auto& tag : tags) {
            item->add_tag(tag);
        }
    }
    return make_json_content({{"tagged_count", static_cast<int>(items.size())}}).dump();
}

auto Mcp_server::action_remove_tags(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const json ids_json  = args.value("ids", json::array());
    const json tags_json = args.value("tags", json::array());
    std::set<std::size_t> target_ids;
    for (const auto& v : ids_json) {
        if (v.is_number()) target_ids.insert(to_integer<std::size_t>(v, "ids"));
    }
    std::vector<std::string> tags;
    for (const auto& v : tags_json) {
        if (v.is_string()) tags.push_back(v.get<std::string>());
    }
    auto items = find_items_by_ids(*sr, target_ids);
    if (const std::optional<std::string> refusal = read_only_part_refusal_of_any(std::span<const std::shared_ptr<erhe::Item_base>>{items}); refusal.has_value()) {
        return make_error_content("remove_tags: " + refusal.value() + "; nothing was changed");
    }
    for (auto& item : items) {
        for (const auto& tag : tags) {
            item->remove_tag(tag);
        }
    }
    return make_json_content({{"untagged_count", static_cast<int>(items.size())}}).dump();
}

auto Mcp_server::action_merge_static_subtree(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* const sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (const std::optional<std::string> layout_refusal = node ? read_only_part_refusal(*node) : std::optional<std::string>{}; layout_refusal.has_value()) {
        return make_error_content("merge_static_subtree: " + layout_refusal.value() + "; nothing was changed");
    }
    if (node) {
        const erhe::scene::Node* locked_layout = is_locked_kit_layout(*node) ? node.get() : nullptr;
        static_cast<void>(
            node->for_each_const<erhe::scene::Node>(
                [&locked_layout](const erhe::scene::Node& visited) -> bool {
                    if ((locked_layout == nullptr) && is_locked_kit_layout(visited)) {
                        locked_layout = &visited;
                    }
                    return locked_layout == nullptr;
                }
            )
        );
        if (locked_layout != nullptr) {
            return make_error_content(
                "merge_static_subtree: the subtree holds the locked kit layout node '" + locked_layout->get_name() +
                "', whose children the merge would consume; unlock it first; nothing was changed"
            );
        }
        // A terrain is one unit with its chunks (doc/editor/terrain.md "Structure"): a merge would consume them.
        const erhe::scene::Node* terrain = nullptr;
        static_cast<void>(
            node->for_each_const<erhe::scene::Node>(
                [&terrain](const erhe::scene::Node& visited) -> bool {
                    if (dynamic_cast<const Terrain*>(&visited) != nullptr) {
                        terrain = &visited;
                    }
                    return terrain == nullptr;
                }
            )
        );
        if (terrain != nullptr) {
            return make_error_content("merge_static_subtree: the subtree holds the terrain '" + terrain->get_name() + "', whose chunks the merge would consume; nothing was changed");
        }
    }
    if (!node) {
        return make_error_content("Node not found (give node_id or node_name)");
    }
    const bool recurse = args.value("recurse", true);

    // The geometry bake happens in the constructor (main thread, MCP
    // dispatch); the structural swap executes on the operation stack.
    const std::shared_ptr<Merge_static_subtree_operation> op = std::make_shared<Merge_static_subtree_operation>(
        Merge_static_subtree_operation::Parameters{
            .context    = m_context,
            .build_info = erhe::primitive::Build_info{
                .primitive_types = {
                    .fill_triangles          = true,
                    .fill_triangles_expanded = true,
                    .edge_lines              = true,
                    .corner_points           = true,
                    .centroid_points         = true
                },
                .buffer_info = m_context.mesh_memory->make_primitive_buffer_info()
            },
            .root       = node,
            .recurse    = recurse
        }
    );
    if (op->is_refused()) {
        return make_error_content(fmt::format("Merge under '{}' refused: {}", node->get_name(), op->get_error()));
    }
    const std::size_t segments = op->get_target_count();
    const std::size_t merged   = op->get_merged_count();
    if (merged == 0) {
        return make_error_content(fmt::format("Nothing to merge under '{}' (no mesh-only static descendants)", node->get_name()));
    }
    m_context.operation_stack->queue(op);
    return make_json_content({
        {"node_id",      node->get_id()},
        {"node_name",    node->get_name()},
        {"segments",     segments},
        {"merged_nodes", merged},
        {"queued",       true},
        {"message",      "executes on the operation stack - poll get_async_status until queued_operations == 0"}
    }).dump();
}

// Make a scene visible and framed in a viewport window, for headless capture.
//
// Opening a scene creates a viewport window for it, but a scene that authors
// no camera (most USD files) leaves that window bound to nothing, so it stays
// black and capture_screenshot records an empty frame. This tool closes that
// gap: it binds the scene into a viewport, gives it a camera when the file
// carries none, and moves that camera so the union world AABB of the scene's
// meshes fills the view.
auto Mcp_server::action_frame_scene(const json& args) -> std::string
{
    const std::string scene_name    = args.value("scene_name", "");
    const std::string viewport_name = args.value("viewport", "");
    const float       margin        = args.value("margin", 1.35f);
    Scene_root* scene_root_raw = find_scene(scene_name);
    if (scene_root_raw == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    if (m_context.scene_views == nullptr) {
        return make_error_content("No scene views available");
    }
    const std::shared_ptr<Scene_root> scene_root = scene_root_raw->shared_from_this();

    // The union world AABB of every mesh the scene renders: an inactive mesh
    // (its own `active` or `defined` opinion, or an ancestor's) is out of
    // render, pick and simulation and out of this frame, the way usdview's
    // frame-all and UsdGeomBBoxCache skip a prim the default traversal
    // predicate does not reach.
    erhe::math::Aabb bounds{};
    std::size_t mesh_count = 0;
    erhe::scene::Xformable* root_node = scene_root->get_scene().get_root_node().get();
    if (root_node != nullptr) {
        root_node->for_each<erhe::scene::Mesh>(
            [&bounds, &mesh_count](erhe::scene::Mesh& mesh) -> bool {
                if (!mesh.is_active()) {
                    return true;
                }
                const erhe::math::Aabb mesh_bounds = mesh.get_aabb_world();
                if (mesh_bounds.is_valid_3d()) {
                    bounds.include(mesh_bounds.min);
                    bounds.include(mesh_bounds.max);
                    ++mesh_count;
                }
                return true;
            }
        );
    }

    // The camera the viewport shows: the scene's own first camera when the file
    // authors one, as usdview looks through an authored camera rather than
    // framing the bounds; otherwise this tool's own, created on the first call
    // for the scene and reused after. An authored camera is only looked
    // through - never moved, and its projection is never read - because it
    // carries the view its file intended. The editor's own default camera
    // (flagged exclude_from_prefab: injected on open when the file authors
    // none) is not authored content, so it is framed as this tool's own.
    std::shared_ptr<erhe::scene::Camera> camera{};
    std::shared_ptr<erhe::scene::Camera> own_camera{};
    for (const std::shared_ptr<erhe::scene::Camera>& candidate : get_selectable_cameras(scene_root->get_scene())) {
        const bool editor_default = (candidate->get_flag_bits() & erhe::Item_flags::exclude_from_prefab) != 0;
        if ((candidate->get_name() == "MCP frame camera") || editor_default) {
            if (!own_camera) {
                own_camera = candidate;
            }
        } else if (!camera) {
            camera = candidate;   // the first authored camera, in file order
        }
    }
    const bool authored_camera = static_cast<bool>(camera);
    bool camera_created = false;
    if (authored_camera) {
        // look through the file's own camera, untouched
    } else if (own_camera) {
        camera = own_camera;   // keep the camera an earlier call created
    } else if (const std::string refusal = m_context.operation_stack->get_play_refusal("frame_scene, which needs a new camera,"); !refusal.empty()) {
        return make_error_content(refusal);
    } else {
        std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> scene_lock{scene_root->item_host_mutex};
        camera = std::make_shared<erhe::scene::Camera>("MCP frame camera");
        camera->set_projection_type(erhe::scene::Projection::Type::perspective_vertical);
        camera->set_fov_y(glm::radians(45.0f));
        // `visible` is a property, not a flag bit (Item_base::visible_property),
        // and a new camera is visible already: setting it here would only log
        // one dropped-mask warning per framed scene.
        camera->enable_flag_bits(erhe::Item_flags::content | erhe::Item_flags::show_in_ui);
        camera->set_parent(scene_root->get_scene().get_root_node());
        camera_created = true;
    }

    // Place the camera on a three-quarter view of the bounds, far enough back
    // that the bounding sphere fits the vertical field of view.
    bool      framed = false;
    glm::vec3 eye    {0.0f, 0.0f, 1.0f};
    glm::vec3 center {0.0f, 0.0f, 0.0f};
    if ((mesh_count > 0) && !authored_camera) {
        center = bounds.center();
        const float     radius = glm::max(0.5f * glm::length(bounds.diagonal()), 1.0e-4f);
        const float     fov_y  = glm::radians(45.0f);   // the fov set on this tool's camera
        const float     distance = glm::max((radius / std::tan(0.5f * fov_y)) * margin, radius * 1.5f);
        // A three-quarter view of the bounds, except for a scene whose meshes
        // are coplanar - a texture or material test card, most often - which
        // gets a view straight down the axis they share, so the card is seen
        // the way the file's own reference image shows it. The flat axis is
        // the one whose extent is under a hundredth of the largest; the view goes
        // down its positive direction, and the up axis is the largest of the
        // two remaining ones' neighbours.
        const glm::vec3 extent      = bounds.diagonal();
        const float     largest     = glm::max(extent.x, glm::max(extent.y, extent.z));
        const int       flat_axis   =
            (extent.x <= (largest * 1.0e-2f)) ? 0 :
            (extent.y <= (largest * 1.0e-2f)) ? 1 :
            (extent.z <= (largest * 1.0e-2f)) ? 2 : -1;
        glm::vec3 direction = glm::normalize(glm::vec3{0.55f, 0.40f, 1.0f});
        glm::vec3 up{0.0f, 1.0f, 0.0f};
        if (flat_axis >= 0) {
            direction = glm::vec3{0.0f, 0.0f, 0.0f};
            direction[flat_axis] = 1.0f;
            up = (flat_axis == 1) ? glm::vec3{0.0f, 0.0f, 1.0f} : glm::vec3{0.0f, 1.0f, 0.0f};
        }
        eye = center + (direction * distance);
        camera->set_perspective_z_near(glm::max(distance * 0.001f, 1.0e-4f));
        camera->set_perspective_z_far (distance + (radius * 4.0f));
        camera->set_parent_from_node(
            erhe::math::create_look_at(eye, center, up)
        );
        framed = true;
    }

    // A scene that authors no light is lit by the viewport's own headlight
    // (Shadow_render_node::resolve_headlight), so framing adds no light: the
    // scene stays exactly what its file authored.

    // The viewport that shows the scene: the named one, else one already bound
    // to this scene, else an empty one repurposed, else a new window.
    std::shared_ptr<Viewport_window> target_window{};
    for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
        const std::shared_ptr<Viewport_scene_view> scene_view = viewport_window->viewport_scene_view();
        if (!scene_view) {
            continue;
        }
        const bool named   = !viewport_name.empty() && (viewport_window->get_title() == viewport_name);
        const bool showing = viewport_name.empty() && (scene_view->get_scene_root() == scene_root);
        if (named || showing) {
            target_window = viewport_window;
            break;
        }
    }
    if (!target_window && viewport_name.empty()) {
        target_window = m_context.scene_views->try_repurpose_empty_viewport_window(scene_root, camera);
    }
    if (!target_window && viewport_name.empty()) {
        m_context.scene_views->open_new_viewport_scene_view_node(scene_root);
        for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
            const std::shared_ptr<Viewport_scene_view> scene_view = viewport_window->viewport_scene_view();
            if (scene_view && (scene_view->get_scene_root() == scene_root)) {
                target_window = viewport_window;
                break;
            }
        }
    }
    if (!target_window) {
        // The window the caller named, or a newly opened one, is not there.
        for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
            if (viewport_window->viewport_scene_view()) {
                target_window = viewport_window;
                break;
            }
        }
    }
    if (!target_window) {
        return make_error_content("No viewport window available");
    }

    const std::shared_ptr<Viewport_scene_view> scene_view = target_window->viewport_scene_view();
    scene_view->set_scene_root(scene_root);
    scene_view->set_camera(camera);
    target_window->show_window();
    target_window->request_window_focus();

    return make_json_content({
        {"scene",          scene_root->get_name()},
        {"viewport",       target_window->get_title()},
        {"camera",         camera->get_name()},
        {"camera_created", camera_created},
        {"camera_source",  authored_camera ? "authored" : "computed"},
        {"meshes",         mesh_count},
        {"framed",         framed},
        {"bounds_min",     json::array({bounds.min.x, bounds.min.y, bounds.min.z})},
        {"bounds_max",     json::array({bounds.max.x, bounds.max.y, bounds.max.z})},
        {"message",        "the viewport renders on a following frame - wait a few frames before capture_screenshot"}
    }).dump();
}

auto Mcp_server::action_request_exit(const json& args) -> std::string
{
    static_cast<void>(args);
    // Runs on the main thread (dispatched from process_queued_requests), so
    // the flag is read by Editor::run() at the top of the next loop
    // iteration: this response still goes out, then the editor shuts down
    // normally. Nothing is saved.
    m_context.close_requested = true;
    log_mcp->info("MCP server: request_exit - editor will exit after the current frame");
    return make_text_content("exit requested").dump();
}

} // namespace editor

// Mcp_server scene query tools (scenes, nodes, cameras, lights, materials, textures, brushes, selection, undo/redo, async status).
// Split out of mcp_server.cpp; shares helpers via mcp_server_shared.hpp.

#include "mcp/mcp_server.hpp"
#include "editor_item_bits.hpp"
#include "erhe_graphics/generated/graphics_config.hpp"
#include "mcp/mcp_server_shared.hpp"

#include "app_context.hpp"
#include "editor_default_layout.hpp"
#include "app_rendering.hpp"
#include "app_settings.hpp"
#include "app_windows.hpp"
#include "app_scenes.hpp"
#include "renderers/composer.hpp"
#include "assets/asset_manager.hpp"
#include "brushes/brush.hpp"
#include "brushes/brush_placement.hpp"
#include "content_library/content_library.hpp"
#include "geometry_graph/geometry_graph_mesh.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "operations/operation.hpp"
#include "operations/operation_stack.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "config/generated/viewport_config.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "parsers/gltf_extensions_names.hpp"
#include "windows/transform_update_stats.hpp"
#include "frame_tick_history.hpp"
#include "executor_status.hpp"
#include "renderers/composition_pass.hpp"
#include "renderers/lightmap_partitioner.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"
#include "config/generated/culling_classification.hpp"
#include "config/generated/light_cluster_binning.hpp"
#include "config/generated/light_shading_mode.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "erhe_scene_renderer/draw_list_scene.hpp"
#include "erhe_scene_renderer/gpu_cull_classifier.hpp"
#include "erhe_scene_renderer/light_cluster_gpu_binner.hpp"
#include "rendergraph/shadow_render_node.hpp"
#include "terrain/terrain_store.hpp"
#include "terrain/terrain_system.hpp"
#include "windows/frame_pacing_window.hpp"
#if defined(ERHE_XR_LIBRARY_OPENXR)
#include "xr/headset_view.hpp"
#include "erhe_xr/headset.hpp"
#include "erhe_xr/xr_instance.hpp"
#include "erhe_xr/xr_session.hpp"
#endif
#include "erhe_frame_pacing/frame_pacing_observer.hpp"
#include "erhe_graphics/device.hpp"
#include "erhe_graphics/display_refresh_resolver.hpp"
#include "erhe_graphics/gpu_timer.hpp"
#include "erhe_graphics/present_calibration.hpp"
#include "erhe_graphics/present_calibration_cache.hpp"
#include "erhe_graphics/thermal_state.hpp"
#include "erhe_item/hierarchy.hpp"
#include "erhe_graphics/texture.hpp"
#include "grid/grid.hpp"
#include "prefabs/instance_structure.hpp"
#include "scene/joint.hpp"
#include "erhe_scene/layout.hpp"
#include "erhe_scene/pvs_database.hpp"
#include "erhe_file/file.hpp"
#include "scene/draw_mode_properties.hpp"
#include "scene/draw_mode_system.hpp"
#include "scene/node_physics.hpp"
#include "scene/node_physics_system.hpp"
#include "scene/node_raytrace_mask.hpp"
#include "scene/item_lookup.hpp"
#include "scene/scene_root.hpp"
#include "scene/world_space_form.hpp"
#include "scene/variant_table.hpp"
#include "scene/scene_commit_queue.hpp"
#include "scene/shadow_fit_debug.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "texture_graph/graph_texture.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "texture_graph/texture_graph_window.hpp"
#include "tools/bone_visualization.hpp"
#include "tools/mesh_component_selection.hpp"
#include "tools/selection_tool.hpp"
#include "transform/transform_tool.hpp"
#include "windows/viewport_window.hpp"

#include "config/generated/editor_settings_config.hpp"

#include "erhe_dataformat/dataformat.hpp"
#include "erhe_geometry/geometry.hpp"
#include "erhe_hash/hash.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_math/aabb.hpp"
#include "erhe_math/math_util.hpp"
#include "erhe_physics/collision_filter.hpp"
#include "erhe_physics/icollision_shape.hpp"
#include "erhe_physics/irigid_body.hpp"
#include "erhe_physics/physics_joint_settings.hpp"
#include "erhe_physics/physics_material.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_raytrace/iinstance.hpp"
#include "erhe_raytrace/iscene.hpp"
#include "erhe_raytrace/ray.hpp"
#include "erhe_scene/camera.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/mesh_raytrace.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_scene/skin.hpp"
#include "erhe_scene/trs_transform.hpp"

#include <geogram/mesh/mesh.h>

#include <glm/glm.hpp>
#include <glm/gtc/quaternion.hpp>
#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <functional>
#include <limits>
#include <memory>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "scene/generated/scene_settings_serialization.hpp"

namespace editor {

using namespace mcp_server_detail;

// --- Query implementations ---

// Why a composition pass drew or did not draw. A pass that returns early emits
// no debug marker, so a GPU frame capture shows nothing at all for it and a
// mis-gated pass is indistinguishable from missing geometry - this reports the
// gate that actually rejected it.
auto Mcp_server::query_composition_passes(const json& args) -> std::string
{
    static_cast<void>(args);

    if (m_context.app_rendering == nullptr) {
        json r = make_text_content("App_rendering not available");
        r["isError"] = true;
        return r.dump();
    }

    json passes = json::array();
    for (const auto& pass : m_context.app_rendering->composition_passes()) {
        if (!pass) {
            continue;
        }
        const Composition_pass_data& data = pass->data;
        // The statistics of the last rendered frame (the render phase records
        // them; the main thread reads the frame it last joined).
        const Composition_pass_stats* const frame_stats = pass->get_frame_stats(m_context.last_rendered_frame_index);
        const Composition_pass_stats        stats       = (frame_stats != nullptr) ? *frame_stats : Composition_pass_stats{};

        json mesh_layers = json::array();
        for (const erhe::scene::Layer_id id : data.mesh_layers) {
            mesh_layers.push_back(static_cast<uint64_t>(id));
        }

        passes.push_back({
            {"name",                 pass->get_name()},
            {"enabled",              data.enabled},
            {"has_is_enabled",       static_cast<bool>(data.is_enabled)},
            {"mesh_layers",          mesh_layers},
            {"primitive_mode",       static_cast<int>(data.primitive_mode)},
            {"filter_require_all_bits_set",         data.filter.require_all_bits_set},
            {"filter_require_at_least_one_bit_set", data.filter.require_at_least_one_bit_set},
            {"filter_require_all_bits_clear",       data.filter.require_all_bits_clear},
            {"has_shader_debug_override", data.shader_debug_override.has_value()},
            // Outcome of this pass's most recent render() call in the last
            // rendered frame (never_rendered when it was not rendered in that
            // frame). "submitted" means it reached draw submission - the
            // meshes may still all have been rejected by the item filter,
            // which is not visible here.
            {"last_result",          c_str(stats.result)},
            {"last_scene_view",      stats.scene_view_name},
            {"last_mesh_count",      stats.mesh_count},
            {"last_draw_list_entry_count", stats.draw_list_entry_count},
            {"last_draw_list_culled_count", stats.draw_list_culled_count},
            // 0: the counts are the frame's own (CPU-written commands); else
            // the retired frame whose GPU count readback they come from.
            {"last_draw_list_counts_frame_index", stats.draw_list_counts_frame_index},
            // The occlusion test pass (doc/plans/occlusion_culling.md): its
            // view's counts in the retired frame named by
            // last_occlusion_counts_frame_index (0: none yet).
            {"last_occlusion_tested_count",   stats.occlusion_tested_count},
            {"last_occlusion_occluded_count", stats.occlusion_occluded_count},
            {"last_occlusion_untested_count", stats.occlusion_untested_count},
            {"last_occlusion_culled_count",   stats.occlusion_culled_count},
            {"last_occlusion_counts_frame_index", stats.occlusion_counts_frame_index},
            // A draw-list pass: the PVS rule's counts of its view in that
            // frame (doc/plans/pvs.md).
            {"last_pvs_tested_count", stats.pvs_tested_count},
            {"last_pvs_culled_count", stats.pvs_culled_count},
            {"last_cpu_time_us",     stats.cpu_time_us},
            {"total_cpu_time_us",    (frame_stats != nullptr) ? pass->get_total_cpu_time_us(*frame_stats) : 0.0},
            {"render_call_count",    (frame_stats != nullptr) ? pass->get_render_call_count(*frame_stats) : std::size_t{0}}
        });
    }

    // The shadow nodes' timing as of the last rendered frame: a node that
    // did not execute in it reports rendered_last_frame false and no timing.
    json shadow_nodes = json::array();
    for (const std::shared_ptr<Shadow_render_node>& node : m_context.app_rendering->get_all_shadow_nodes()) {
        if (!node) {
            continue;
        }
        const Shadow_frame_result* const result = node->get_frame_result(m_context.last_rendered_frame_index);
        json node_json{
            {"scene_view",          node->get_scene_view().get_settings_key()},
            {"rendered_last_frame", result != nullptr}
        };
        if (result != nullptr) {
            node_json["last_cpu_time_us"]  = result->cpu_time_us;
            node_json["total_cpu_time_us"] = node->get_total_cpu_time_us(*result);
            node_json["execute_count"]     = node->get_execute_count(*result);
        }
        shadow_nodes.push_back(node_json);
    }

    json result;
    result["count"]        = passes.size();
    result["passes"]       = passes;
    result["shadow_nodes"] = shadow_nodes;
    return make_text_content(result.dump(2)).dump();
}

auto Mcp_server::action_reset_composition_pass_stats(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.app_rendering == nullptr) {
        return make_error_content("App_rendering not available");
    }
    std::size_t count = 0;
    for (const auto& pass : m_context.app_rendering->composition_passes()) {
        if (pass) {
            pass->reset_cpu_time_stats(m_context.last_rendered_frame_index);
            ++count;
        }
    }
    for (const std::shared_ptr<Shadow_render_node>& node : m_context.app_rendering->get_all_shadow_nodes()) {
        if (node) {
            node->reset_cpu_time_stats(m_context.last_rendered_frame_index);
        }
    }
    return make_json_content({{"reset_count", count}}).dump();
}

auto Mcp_server::query_draw_lists(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    erhe::scene_renderer::Draw_list_scene* draw_list_scene = sr->get_draw_list_scene();
    if (draw_list_scene == nullptr) {
        return make_json_content({
            {"scene",          sr->get_name()},
            {"has_draw_lists", false}
        }).dump();
    }
    const bool verbose = args.value("verbose", false);

    json lists = json::array();
    std::size_t non_empty_count = 0;
    std::size_t entry_count     = 0;
    for (const erhe::scene_renderer::Draw_list& draw_list : draw_list_scene->get_draw_lists()) {
        entry_count += draw_list.entries.size();
        if (draw_list.entries.empty()) {
            continue;
        }
        ++non_empty_count;
        if (verbose) {
            const erhe::scene_renderer::Draw_list_key& key = draw_list.key;
            lists.push_back({
                {"purpose",              erhe::scene_renderer::c_str(key.purpose)},
                {"mobility",             erhe::scene_renderer::c_str(key.mobility)},
                {"blending",             erhe::primitive::c_str(key.blending)},
                {"layer_id",             static_cast<uint64_t>(key.layer_id)},
                {"negative_determinant", key.negative_determinant},
                {"entry_count",          draw_list.entries.size()},
                {"serial",               draw_list.serial},
                {"key",                  key.describe()}
            });
        }
    }
    // Per-entry record inspection, for one mesh at a time
    // (doc/erhe/draw_list_material_set.md V3). Bounded on purpose: a
    // scene's every entry would be a huge payload, and the thing worth
    // reading is what ONE mesh's cached records resolved to. material_index
    // is read out of the cached record, material_id / material_name off the
    // live Mesh_primitive - a disagreement between them IS the reported bug.
    json entries        = json::array();
    const bool entries_wanted = args.contains("mesh_name") || args.contains("mesh_id");
    if (entries_wanted) {
        const std::shared_ptr<erhe::scene::Node> node = find_node_in_scene(*sr, args, "mesh_id", "mesh_name");
        if (!node) {
            return make_error_content("Mesh node not found in scene: " + scene_name);
        }
        const std::shared_ptr<erhe::scene::Mesh> mesh = erhe::scene::get_mesh(node.get());
        if (!mesh) {
            return make_error_content("Node has no mesh: " + node->get_name());
        }
        const erhe::scene_renderer::Draw_list_object_id object_id = draw_list_scene->find_object(mesh.get());
        const erhe::scene_renderer::Draw_list_object*   object    = draw_list_scene->get_object(object_id);
        if (object == nullptr) {
            return make_error_content("Mesh is not registered with the draw list scene: " + mesh->get_name());
        }
        const std::vector<erhe::scene::Mesh_primitive>& mesh_primitives = mesh->get_primitives();
        for (const erhe::scene_renderer::Draw_list_entry_location& location : object->locations) {
            const erhe::scene_renderer::Draw_list& draw_list = draw_list_scene->get_draw_lists()[location.draw_list_index];
            const erhe::scene_renderer::Draw_list_entry& entry = draw_list.entries[location.entry_index];
            json e = {
                {"draw_list_index",      location.draw_list_index},
                {"entry_index",          location.entry_index},
                {"mesh_primitive_index", entry.mesh_primitive_index},
                {"key",                  draw_list.key.describe()},
                {"draw_list_serial",     draw_list.serial},
                // The cached record's material GPU slot - what the draw uses.
                {"material_index",       draw_list_scene->get_entry_material_index(location)}
            };
            // Level of detail selection data (doc/plans/lod_gpu_selection.md
            // section 3): the entry's level table row (null without a chain),
            // its packed Lod record and the bounds' max axis scale.
            const erhe::scene_renderer::Lod_word_fields lod_fields = erhe::scene_renderer::decode_lod_word(entry.lod_word);
            if (entry.lod_table_index != erhe::scene_renderer::lod_table_index_none) {
                e["lod_table_index"] = entry.lod_table_index;
            } else {
                e["lod_table_index"] = nullptr;
            }
            e["lod_word"] = {
                {"value",        entry.lod_word},
                {"mode",         lod_fields.mode},
                {"forced_level", lod_fields.forced_level},
                {"bias",         lod_fields.bias},
                {"min_level",    lod_fields.min_level},
                {"max_level",    lod_fields.max_level},
                {"level_count",  lod_fields.level_count}
            };
            e["max_axis_scale"] = draw_list.bounds.max_axis_scale[location.entry_index];
            // The cached culling bounds (doc/erhe/draw_list_renderer.md Q6);
            // absent for a skinned entry, which carries none.
            if (entry.world_aabb.is_valid_3d()) {
                e["world_aabb"] = {
                    {"min", json::array({entry.world_aabb.min.x, entry.world_aabb.min.y, entry.world_aabb.min.z})},
                    {"max", json::array({entry.world_aabb.max.x, entry.world_aabb.max.y, entry.world_aabb.max.z})}
                };
            }
            if (entry.mesh_primitive_index < mesh_primitives.size()) {
                const erhe::primitive::Material* material = mesh_primitives[entry.mesh_primitive_index].material.get();
                if (material != nullptr) {
                    e["material_id"]   = material->get_id();
                    e["material_name"] = material->get_name();
                    // Where the material actually lives in the slot space
                    // these records name: the DRAW-LIST set of this scene
                    // (not the root's forward set - the same material
                    // normally holds a different slot in each). A record
                    // whose material_index disagrees with this is stale, and
                    // that disagreement IS the reported bug.
                    const std::optional<uint32_t> slot = draw_list_scene->get_material_set().get_slot(material);
                    if (slot.has_value()) {
                        e["material_set_slot"] = slot.value();
                    } else {
                        e["material_set_slot"] = nullptr;
                    }
                }
            }
            entries.push_back(std::move(e));
        }
    }

    json result = {
        {"scene",                  sr->get_name()},
        {"has_draw_lists",         true},
        {"object_count",           draw_list_scene->get_object_count()},
        {"draw_list_count",        draw_list_scene->get_draw_lists().size()},
        {"non_empty_draw_list_count", non_empty_count},
        {"entry_count",            entry_count},
        {"pending_count",          draw_list_scene->get_pending_count()},
        {"determinant_flip_count", draw_list_scene->get_determinant_flip_count()},
        // Resolution diagnostics (R17-R22, C5): color environment changes
        // re-resolve every color list; lazy resolutions are the one-off
        // first-use paths; material identity changes re-register users.
        {"color_environment_change_count", draw_list_scene->get_color_environment_change_count()},
        {"lazy_resolution_count",          draw_list_scene->get_lazy_resolution_count()},
        {"material_change_count",          draw_list_scene->get_material_change_count()},
        // Primitive record maintenance (doc/erhe/draw_list_performance_improvements.md):
        // objects whose records were rewritten by the transform hook, the
        // refresh hook and the joint slot sync of the per-frame publish; and
        // the draw lists the publish copied into a frame slot (unchanged on
        // an idle scene).
        {"transform_update_count",         draw_list_scene->get_transform_update_count()},
        {"refresh_count",                  draw_list_scene->get_refresh_count()},
        {"slot_sync_count",                draw_list_scene->get_slot_sync_count()},
        {"published_list_copy_count",      draw_list_scene->get_published_list_copy_count()},
        // The culling classification the last publish recorded and the GPU
        // bounds writes it made (doc/plans/culling.md phase 5; unchanged on
        // an idle scene).
        {"cull_classification",            erhe::scene_renderer::c_str(draw_list_scene->get_cull_classification())},
        {"gpu_bounds_write_count",         draw_list_scene->get_gpu_bounds_write_count()},
        // The scene's change serial (each list's serial in verbose output is
        // its value at the list's last change).
        {"draw_list_serial",               draw_list_scene->get_draw_list_serial()},
        // Level of detail selection (doc/plans/lod_gpu_selection.md): the
        // settings the last publish recorded, whether its lod_header is
        // active, the level table and its GPU writes (unchanged on an idle
        // scene).
        {"lod", {
            {"selection",             erhe::scene_renderer::c_str(draw_list_scene->get_lod_frame_settings().selection)},
            {"threshold_pixels",      draw_list_scene->get_lod_frame_settings().threshold_pixels},
            {"bias",                  draw_list_scene->get_lod_frame_settings().bias},
            {"hysteresis_band",       draw_list_scene->get_lod_frame_settings().hysteresis_band},
            {"active",                draw_list_scene->is_lod_active()},
            {"chain_entry_count",     draw_list_scene->get_lod_chain_entry_count()},
            {"table_row_count",       draw_list_scene->get_lod_table().size()},
            {"table_serial",          draw_list_scene->get_lod_table_serial()},
            {"gpu_table_write_count", draw_list_scene->get_gpu_lod_table_write_count()}
        }},
        // Material persistence (doc/erhe/draw_list_material_set.md R10, R11):
        // how many copies each of this root's two material sets has written,
        // and how many record bytes. Sampling these N frames apart on a
        // steady-state viewport is the measurement the persistence design
        // exists for - both should be unchanged.
        {"forward_material_write_count",    sr->get_material_set().get_write_count()},
        {"forward_material_written_bytes",  sr->get_material_set().get_written_byte_count()},
        {"draw_list_material_write_count",  draw_list_scene->get_material_set().get_write_count()},
        {"draw_list_material_written_bytes",draw_list_scene->get_material_set().get_written_byte_count()}
    };
    if (verbose) {
        result["draw_lists"] = lists;
    }
    if (entries_wanted) {
        result["entries"] = entries;
    }
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_draw_lists_enabled(const json& args) -> std::string
{
    if (m_context.app_settings == nullptr) {
        return make_error_content("Editor settings not available");
    }
    if (!args.contains("enabled") || !args["enabled"].is_boolean()) {
        return make_error_content("enabled (boolean) is required");
    }
    // Session-only: the stored Editor_settings_config::use_draw_lists (and
    // so editor_settings.json) is left alone.
    m_context.app_settings->use_draw_lists_session_override = args["enabled"].get<bool>();
    return make_json_content({
        {"use_draw_lists", m_context.app_settings->get_use_draw_lists()}
    }).dump();
}

auto Mcp_server::action_set_shadow_maps_frozen(const json& args) -> std::string
{
    if (m_context.app_settings == nullptr) {
        return make_error_content("Editor settings not available");
    }
    if (!args.contains("frozen") || !args["frozen"].is_boolean()) {
        return make_error_content("frozen (boolean) is required");
    }
    // Session-only; the next frame's render settings snapshot carries it to
    // the shadow render nodes.
    m_context.app_settings->shadow_maps_frozen_session = args["frozen"].get<bool>();
    return make_json_content({
        {"frozen", m_context.app_settings->shadow_maps_frozen_session}
    }).dump();
}

auto Mcp_server::action_set_shadow_map_cache_enabled(const json& args) -> std::string
{
    if (m_context.app_settings == nullptr) {
        return make_error_content("Editor settings not available");
    }
    if (!args.contains("enabled") || !args["enabled"].is_boolean()) {
        return make_error_content("enabled (boolean) is required");
    }
    // Session-only; the next frame's render settings snapshot carries it to
    // the shadow render nodes.
    m_context.app_settings->shadow_map_cache_session = args["enabled"].get<bool>();
    return make_json_content({
        {"enabled", m_context.app_settings->shadow_map_cache_session}
    }).dump();
}

auto Mcp_server::action_set_shadow_fit_cache_enabled(const json& args) -> std::string
{
    if (m_context.app_settings == nullptr) {
        return make_error_content("Editor settings not available");
    }
    if (!args.contains("enabled") || !args["enabled"].is_boolean()) {
        return make_error_content("enabled (boolean) is required");
    }
    // Session-only; the next frame's render settings snapshot carries it to
    // the shadow render nodes.
    m_context.app_settings->shadow_fit_cache_session = args["enabled"].get<bool>();
    return make_json_content({
        {"enabled", m_context.app_settings->shadow_fit_cache_session}
    }).dump();
}

auto Mcp_server::action_set_culling_classification(const json& args) -> std::string
{
    // The MCP counterpart of the Settings window's Culling Classification
    // combo (doc/plans/culling.md phase 5): edits the live editor setting,
    // which the next frame's render settings snapshot carries to the draw
    // lists' publish.
    if (m_context.editor_settings == nullptr) {
        return make_error_content("set_culling_classification: editor settings not available");
    }
    if (args.contains("mode")) {
        const json& value = args["mode"];
        Culling_classification parsed{};
        if (!value.is_string() || !from_string(value.get<std::string>(), parsed)) {
            return make_error_content("set_culling_classification: 'mode' must be \"cpu\" or \"gpu\"");
        }
        m_context.editor_settings->culling_classification = parsed;
    }
    const erhe::scene_renderer::Gpu_cull_classifier* classifier = m_context.gpu_cull_classifier;
    return make_json_content(json{
        {"mode",          std::string{to_string(m_context.editor_settings->culling_classification)}},
        {"gpu_supported", (classifier != nullptr) && classifier->is_supported()}
    }).dump();
}

auto Mcp_server::query_cull_classification_check(const json& args) -> std::string
{
    // Compares the GPU culling masks of one frame with the CPU masks of the
    // same frame (doc/plans/culling.md phase 5): the first pass requests the
    // check and defers; the re-runs poll until the checked frame retired.
    const bool continuation =
        (m_cull_check_request != nullptr) &&
        (m_cull_check_request == m_current_request) &&
        (m_cull_check_enqueued_at == m_current_request->enqueued_at);
    const std::string scene_name = continuation ? m_cull_check_scene_name : args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        m_cull_check_request = nullptr;
        return make_error_content("Scene not found: " + scene_name);
    }
    erhe::scene_renderer::Draw_list_scene* draw_list_scene = sr->get_draw_list_scene();
    if (draw_list_scene == nullptr) {
        m_cull_check_request = nullptr;
        return make_error_content("get_cull_classification_check: the scene has no draw lists");
    }

    if (!continuation) {
        // The request waits for the next frame the scene's draw lists
        // classify on the GPU (a setting edited in this same batch reaches
        // the draw lists at the next publish); it fails only when no frame
        // can: the device has no GPU path, or the setting is cpu.
        const erhe::scene_renderer::Gpu_cull_classifier* classifier = m_context.gpu_cull_classifier;
        if ((classifier == nullptr) || !classifier->is_supported()) {
            return make_error_content("get_cull_classification_check: the device has no GPU culling classification (emulated multi-draw indirect or Record_indexing::draw_position)");
        }
        if ((m_context.editor_settings == nullptr) || (m_context.editor_settings->culling_classification != Culling_classification::gpu)) {
            return make_error_content("get_cull_classification_check: the culling classification setting is cpu (set_culling_classification mode=gpu first)");
        }
        draw_list_scene->request_cull_classification_check();
        m_cull_check_request     = m_current_request;
        m_cull_check_enqueued_at = m_current_request->enqueued_at;
        m_cull_check_scene_name  = scene_name;
        m_defer_current_request  = true;
        return {};
    }

    erhe::scene_renderer::Cull_classification_check check{};
    const erhe::scene_renderer::Cull_classification_check_state state = draw_list_scene->poll_cull_classification_check(check);
    if (state == erhe::scene_renderer::Cull_classification_check_state::pending) {
        m_defer_current_request = true;
        return {};
    }
    m_cull_check_request = nullptr;
    if (state != erhe::scene_renderer::Cull_classification_check_state::complete) {
        return make_error_content("get_cull_classification_check: the check was dropped");
    }

    json lists = json::array();
    for (const erhe::scene_renderer::Cull_classification_list_check& list : check.lists) {
        json mismatches = json::array();
        for (const erhe::scene_renderer::Cull_classification_mismatch& mismatch : list.mismatches) {
            mismatches.push_back(json{
                {"entry", mismatch.entry_index},
                {"view",  mismatch.view},
                {"cpu",   mismatch.cpu_bit},
                {"gpu",   mismatch.gpu_bit}
            });
        }
        lists.push_back(json{
            {"list_index",     list.list_index},
            {"purpose",        erhe::scene_renderer::c_str(list.purpose)},
            {"entry_count",    list.entry_count},
            {"mismatch_count", list.mismatch_count},
            {"mismatches",     std::move(mismatches)}
        });
    }
    // The GPU command generation of the shadow passes (doc/plans/culling.md
    // phase 6): per job the GPU-written count and commands against the CPU
    // writer's, per shadow view the drawn entries both ways.
    json command_views = json::array();
    for (const erhe::scene_renderer::Cull_command_view_check& view : check.command_views) {
        command_views.push_back(json{
            {"view",      view.view},
            {"cpu_drawn", view.cpu_drawn},
            {"gpu_drawn", view.gpu_drawn}
        });
    }
    json command_mismatches = json::array();
    for (const erhe::scene_renderer::Cull_command_job_mismatch& mismatch : check.command_mismatches) {
        command_mismatches.push_back(json{
            {"job",                    mismatch.job},
            {"view",                   mismatch.view},
            {"list_index",             mismatch.list_index},
            {"chunk_begin",            mismatch.chunk_begin},
            {"cpu_count",              mismatch.cpu_count},
            {"gpu_count",              mismatch.gpu_count},
            {"command_mismatch_count", mismatch.command_mismatch_count}
        });
    }
    // Level of detail selection (doc/plans/lod_gpu_selection.md section 3):
    // the GPU level region against the CPU level words.
    json lod_mismatches = json::array();
    for (const erhe::scene_renderer::Cull_lod_level_mismatch& mismatch : check.lod_mismatches) {
        lod_mismatches.push_back(json{
            {"list_index", mismatch.list_index},
            {"entry",      mismatch.entry_index},
            {"column",     mismatch.column},
            {"cpu",        mismatch.cpu_level},
            {"gpu",        mismatch.gpu_level}
        });
    }
    return make_json_content(json{
        {"scene",                   sr->get_name()},
        {"frame_index",             check.frame_index},
        {"entry_count",             check.entry_count},
        {"view_count",              check.view_count},
        {"dispatch_count",          check.dispatch_count},
        {"mismatch_count",          check.mismatch_count},
        {"occlusion_culled_count",  check.occlusion_culled_count},
        {"pvs_culled_cpu_count",    check.pvs_culled_cpu_count},
        {"pvs_culled_gpu_count",    check.pvs_culled_gpu_count},
        {"pvs_mismatch_count",      check.pvs_mismatch_count},
        {"gpu_time_ns",             check.gpu_time_ns},
        {"gpu_bounds_write_count",  draw_list_scene->get_gpu_bounds_write_count()},
        {"lists",                   std::move(lists)},
        {"command_job_count",       check.job_count},
        {"command_color_job_count", check.color_job_count},
        {"command_count",           check.command_count},
        {"command_mismatch_count",  check.command_mismatch_count},
        {"command_gpu_time_ns",     check.command_gpu_time_ns},
        {"command_views",           std::move(command_views)},
        {"command_mismatches",      std::move(command_mismatches)},
        {"lod_column_count",        check.lod_column_count},
        {"lod_hysteresis_reset",    check.lod_hysteresis_reset},
        {"lod_hysteresis_reset_frame_index", check.lod_hysteresis_reset ? check.frame_index : 0},
        {"lod_level_count",         check.lod_level_count},
        {"lod_coarse_count",        check.lod_coarse_count},
        {"lod_mismatch_count",      check.lod_mismatch_count},
        {"lod_region_bytes",        check.lod_region_bytes},
        {"lod_mismatches",          std::move(lod_mismatches)}
    }).dump();
}

auto Mcp_server::action_set_occlusion_culling(const json& args) -> std::string
{
    // The MCP counterpart of the Settings window's Occlusion Culling
    // checkbox (doc/plans/occlusion_culling.md): edits the live editor
    // setting, which the next frame's render settings snapshot carries to
    // the draw lists' publish.
    if (m_context.editor_settings == nullptr) {
        return make_error_content("set_occlusion_culling: editor settings not available");
    }
    if (args.contains("enabled")) {
        const json& value = args["enabled"];
        if (!value.is_boolean()) {
            return make_error_content("set_occlusion_culling: 'enabled' must be a boolean");
        }
        m_context.editor_settings->occlusion_culling = value.get<bool>();
    }
    const erhe::scene_renderer::Gpu_cull_classifier* classifier = m_context.gpu_cull_classifier;
    return make_json_content(json{
        {"enabled",        m_context.editor_settings->occlusion_culling},
        {"classification", std::string{to_string(m_context.editor_settings->culling_classification)}},
        {"gpu_supported",  (classifier != nullptr) && classifier->is_occlusion_supported()}
    }).dump();
}

auto Mcp_server::action_set_pvs_culling(const json& args) -> std::string
{
    // The MCP counterpart of the Settings window's PVS Culling checkbox
    // (doc/plans/pvs.md): edits the live editor setting, which the next
    // frame's render settings snapshot carries to the draw lists' publish.
    if (m_context.editor_settings == nullptr) {
        return make_error_content("set_pvs_culling: editor settings not available");
    }
    if (args.contains("enabled")) {
        const json& value = args["enabled"];
        if (!value.is_boolean()) {
            return make_error_content("set_pvs_culling: 'enabled' must be a boolean");
        }
        m_context.editor_settings->pvs_culling = value.get<bool>();
    }
    return make_json_content(json{
        {"enabled",          m_context.editor_settings->pvs_culling},
        {"query_margin",     m_context.editor_settings->pvs_query_margin},
        {"classification",   std::string{to_string(m_context.editor_settings->culling_classification)}}
    }).dump();
}

auto Mcp_server::action_set_content_draws(const json& args) -> std::string
{
    // The MCP counterpart of the Settings window's Content Draws combo
    // (renderers/content_draws.hpp): session only; the next frame's render
    // settings snapshot carries it to the composition passes.
    if (m_context.app_settings == nullptr) {
        return make_error_content("set_content_draws: editor settings not available");
    }
    if (args.contains("mode")) {
        const json& value = args["mode"];
        if (!value.is_string()) {
            return make_error_content("set_content_draws: 'mode' must be a string (all or opaque_only)");
        }
        const std::string mode = value.get<std::string>();
        if (mode == "all") {
            m_context.app_settings->content_draws_session = Content_draws::all;
        } else if (mode == "opaque_only") {
            m_context.app_settings->content_draws_session = Content_draws::opaque_only;
        } else {
            return make_error_content("set_content_draws: 'mode' must be all or opaque_only");
        }
    }
    const bool all = (m_context.app_settings->content_draws_session == Content_draws::all);
    return make_json_content(json{
        {"mode", all ? "all" : "opaque_only"}
    }).dump();
}

auto Mcp_server::action_set_viewport_style(const json& args) -> std::string
{
    // The MCP counterpart of the Visual Style popup's checkboxes
    // (Viewport_config_window::render_style_ui), applied to every viewport
    // scene view, with the same change-site call into the prepared full
    // builds.
    if ((m_context.scene_views == nullptr) || m_context.scene_views->get_viewport_scene_views().empty()) {
        return make_error_content("set_viewport_style: no viewport scene views");
    }
    const std::string style_name = args.value("style", std::string{"not_selected"});
    if ((style_name != "not_selected") && (style_name != "selected")) {
        return make_error_content("set_viewport_style: 'style' must be \"not_selected\" or \"selected\"");
    }
    for (const char* const key : {"polygon_fill", "edge_lines", "corner_points", "polygon_centroids", "solid_wireframe"}) {
        if (args.contains(key) && !args[key].is_boolean()) {
            return make_error_content(fmt::format("set_viewport_style: '{}' must be a boolean", key));
        }
    }
    // The editor-global edge line appearance of the style (the Settings window's Default / Selection Style Appearance).
    // A finite float, also after the conversion from the JSON double.
    const auto is_finite_float = [](const json& value) -> bool {
        return value.is_number() && std::isfinite(value.get<double>()) && std::isfinite(static_cast<float>(value.get<double>()));
    };
    if (args.contains("line_color")) {
        const json& color = args["line_color"];
        const bool valid = color.is_array() && (color.size() == 4) &&
            std::all_of(color.begin(), color.end(), [&is_finite_float](const json& value) -> bool {
                return is_finite_float(value) && (value.get<double>() >= 0.0) && (value.get<double>() <= 1.0);
            });
        if (!valid) {
            return make_error_content("set_viewport_style: 'line_color' must be an array of four numbers in [0, 1]");
        }
    }
    if (args.contains("line_width") && (!is_finite_float(args["line_width"]) || (args["line_width"].get<float>() == 0.0f))) {
        return make_error_content("set_viewport_style: 'line_width' must be a finite non-zero number");
    }
    if (m_context.editor_settings == nullptr) {
        return make_error_content("set_viewport_style: no editor settings");
    }
    Render_style_appearance& appearance = (style_name == "selected")
        ? m_context.editor_settings->selected_render_style_appearance
        : m_context.editor_settings->render_style_appearance;
    if (args.contains("line_color")) {
        const json& color = args["line_color"];
        appearance.line_color = glm::vec4{color[0].get<float>(), color[1].get<float>(), color[2].get<float>(), color[3].get<float>()};
    }
    if (args.contains("line_width")) {
        appearance.line_width = args["line_width"].get<float>();
    }
    if (args.contains("line_color") || args.contains("line_width")) {
        // Persisted like a Settings window edit of these rows.
        m_context.app_settings->settings_store().touch();
    }
    const bool needed_before = viewports_need_full_builds(m_context);
    for (const std::shared_ptr<Viewport_scene_view>& scene_view : m_context.scene_views->get_viewport_scene_views()) {
        if (!scene_view) {
            continue;
        }
        Viewport_config&   config = scene_view->get_config();
        Render_style_data& style  = (style_name == "selected") ? config.render_style_selected : config.render_style_not_selected;
        if (args.contains("polygon_fill"))      { style.polygon_fill      = args["polygon_fill"].get<bool>(); }
        if (args.contains("edge_lines"))        { style.edge_lines        = args["edge_lines"].get<bool>(); }
        if (args.contains("corner_points"))     { style.corner_points     = args["corner_points"].get<bool>(); }
        if (args.contains("polygon_centroids")) { style.polygon_centroids = args["polygon_centroids"].get<bool>(); }
        if (args.contains("solid_wireframe"))   { style.solid_wireframe   = args["solid_wireframe"].get<bool>(); }
    }
    bool full_builds_queued = false;
    if (!needed_before && viewports_need_full_builds(m_context)) {
        request_prepared_full_builds_in_all_scenes(m_context);
        full_builds_queued = true;
    }
    const Viewport_config& first = m_context.scene_views->get_viewport_scene_views().front()->get_config();
    const Render_style_data& style = (style_name == "selected") ? first.render_style_selected : first.render_style_not_selected;
    return make_json_content(json{
        {"style",              style_name},
        {"polygon_fill",       style.polygon_fill},
        {"edge_lines",         style.edge_lines},
        {"corner_points",      style.corner_points},
        {"polygon_centroids",  style.polygon_centroids},
        {"solid_wireframe",    style.solid_wireframe},
        {"line_color",         json::array({appearance.line_color.r, appearance.line_color.g, appearance.line_color.b, appearance.line_color.a})},
        {"line_width",         appearance.line_width},
        {"full_builds_queued", full_builds_queued}
    }).dump();
}

// The viewport toolbar's Source Meshes / World-Space Meshes choice (R8.8) for
// every viewport scene view of a scene; a view that asks for an unavailable
// form draws source meshes meanwhile.
auto Mcp_server::action_set_viewport_mesh_form(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", std::string{});
    Scene_root* const scene_root = find_scene(scene_name);
    if (scene_root == nullptr) {
        return make_error_content("set_viewport_mesh_form: scene not found: " + scene_name);
    }
    const std::string form_name = args.value("mesh_form", std::string{});
    if ((form_name != "source") && (form_name != "world_space")) {
        return make_error_content("set_viewport_mesh_form: 'mesh_form' must be \"source\" or \"world_space\"");
    }
    const Mesh_form form = (form_name == "world_space") ? Mesh_form::world_space : Mesh_form::source;
    if (m_context.scene_views == nullptr) {
        return make_error_content("set_viewport_mesh_form: no viewport scene views");
    }
    json views = json::array();
    for (const std::shared_ptr<Viewport_scene_view>& scene_view : m_context.scene_views->get_viewport_scene_views()) {
        if (!scene_view || (scene_view->get_scene_root().get() != scene_root)) {
            continue;
        }
        m_context.scene_views->set_mesh_form(scene_view.get(), form);
        views.push_back(scene_view->get_settings_key());
    }
    const World_space_form_status status = scene_root->get_world_space_form().get_status();
    return make_json_content(json{
        {"scene_name", scene_root->get_name()},
        {"mesh_form",  c_str(form)},
        {"views",      views},
        {"world_space_form_available", status.is_available()}
    }).dump();
}

// The scene's potentially visible set database (doc/plans/pvs.md "Editor";
// erhe::scene::Pvs_database): its state, grid, pages and size, and where the
// camera of the first viewport showing the scene is in the grid.
auto Mcp_server::query_pvs_status(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        return make_error_content("Scene not found: " + scene_name);
    }
    const std::shared_ptr<erhe::scene::Pvs_database> database = sr->get_pvs_database();
    const erhe::scene::Pvs_state                     state    = sr->get_pvs_state();
    json result = {
        {"scene_name", sr->get_name()},
        {"state",      erhe::scene::c_str(state)},
        // R8.10: the views that draw this form get PVS culling.
        {"form",       c_str(sr->get_pvs_form())}
    };

    // The consumer (doc/plans/pvs.md "Runtime consumption"): the setting,
    // whether the draw lists' last publish applied the rule, and per
    // viewport of this scene the counts of its color view in the last
    // rendered frame (the draw-list passes' statistics; the passes of one
    // view share its counts).
    result["culling_enabled"] = (m_context.editor_settings != nullptr) && m_context.editor_settings->pvs_culling;
    {
        const erhe::scene_renderer::Draw_list_scene* draw_list_scene = sr->get_draw_list_scene();
        result["frame_culling_active"] = (draw_list_scene != nullptr) && (draw_list_scene->get_pvs_culling() == erhe::scene_renderer::Pvs_culling::on);
    }
    json views = json::array();
    if ((m_context.scene_views != nullptr) && (m_context.app_rendering != nullptr)) {
        for (const std::shared_ptr<Viewport_scene_view>& scene_view : m_context.scene_views->get_viewport_scene_views()) {
            if (!scene_view || (scene_view->get_scene_root().get() != sr)) {
                continue;
            }
            const std::string view_name = scene_view->get_settings_key();
            for (const auto& pass : m_context.app_rendering->composition_passes()) {
                if (!pass || pass->data.override_scene_root) {
                    continue;
                }
                const Composition_pass_stats* const stats = pass->get_frame_stats(m_context.last_rendered_frame_index);
                if (
                    (stats == nullptr) ||
                    (stats->result != Composition_pass_result::submitted_draw_lists) ||
                    (stats->scene_view_name != view_name)
                ) {
                    continue;
                }
                views.push_back(json{
                    {"view",   view_name},
                    {"tested", stats->pvs_tested_count},
                    {"culled", stats->pvs_culled_count}
                });
                break;
            }
        }
    }
    result["views"] = std::move(views);

    // The camera of the first viewport showing this scene.
    std::shared_ptr<erhe::scene::Camera> camera;
    std::string                          viewport_title;
    if (m_context.scene_views != nullptr) {
        for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
            const std::shared_ptr<Viewport_scene_view> scene_view = viewport_window->viewport_scene_view();
            if (!scene_view || (scene_view->get_scene_root().get() != sr) || !scene_view->get_camera()) {
                continue;
            }
            camera         = scene_view->get_camera();
            viewport_title = viewport_window->get_title();
            break;
        }
    }
    json camera_json{};
    glm::vec3 camera_position{0.0f};
    if (camera) {
        camera_position = glm::vec3{camera->world_from_node()[3]};
        camera_json = {
            {"viewport", viewport_title},
            {"camera",   camera->get_name()},
            {"position", {camera_position.x, camera_position.y, camera_position.z}}
        };
    }

    if (!database) {
        result["camera"] = camera_json;
        return make_json_content(result).dump();
    }

    const erhe::scene::Pvs_header& header     = database->get_header();
    const glm::uvec3               page_dims  = database->get_page_dims();
    const std::size_t columns_bytes = static_cast<std::size_t>(database->get_column_count()) * ((18 * sizeof(float)) + sizeof(uint64_t));
    const std::size_t pages_bytes   = database->get_pages().size() * sizeof(erhe::scene::Pvs_page_entry);
    const std::size_t bits_bytes    = static_cast<std::size_t>(database->get_stored_page_count()) * database->get_words_per_page() * sizeof(uint32_t);
    result["version"]          = header.version;
    result["scene_id"]         = header.scene_id;
    result["grid_origin"]      = {header.grid_origin.x, header.grid_origin.y, header.grid_origin.z};
    result["cell_size"]        = header.cell_size;
    result["cell_counts"]      = {header.cell_counts.x, header.cell_counts.y, header.cell_counts.z};
    result["cell_count"]       = database->get_cell_count();
    result["page_size"]        = header.page_size;
    result["page_dims"]        = {page_dims.x, page_dims.y, page_dims.z};
    result["page_count"]       = database->get_page_count();
    result["stored_pages"]     = database->get_stored_page_count();
    result["column_count"]     = database->get_column_count();
    result["words_per_cell"]   = database->get_words_per_cell();
    result["cells_with_pvs"]   = database->get_cells_with_pvs();
    result["bytes"]            = {
        {"columns", columns_bytes},
        {"pages",   pages_bytes},
        {"bits",    bits_bytes},
        {"total",   columns_bytes + pages_bytes + bits_bytes}
    };
    // 64-bit FNV-1a over the bits' bytes, so two bakes (or a bake and its
    // reload) can be compared.
    // Cached by the database (computed when the bits were in memory).
    result["bits_hash"] = fmt::format("{:016x}", database->get_bits_hash());
    result["bake"] = {
        {"method",           erhe::scene::c_str(header.bake_parameters.method)},
        {"face_resolution",  header.bake_parameters.face_resolution},
        {"tile_size",        header.bake_parameters.tile_size},
        {"layer_count",      header.bake_parameters.layer_count},
        {"face_fov",         header.bake_parameters.face_fov},
        {"samples_per_face", header.bake_parameters.samples_per_face},
        {"silhouette_tests", header.bake_parameters.silhouette_tests},
        {"duration_seconds", header.bake_duration_seconds}
    };
    if (camera) {
        const std::optional<uint32_t> cell = database->find_cell(camera_position);
        if (!cell.has_value()) {
            camera_json["cell"] = "outside";
        } else {
            const uint32_t page = database->page_of_cell(cell.value());
            camera_json["cell"]        = cell.value();
            camera_json["page"]        = page;
            camera_json["local_cell"]  = database->local_cell(cell.value());
            camera_json["page_stored"] = database->is_page_stored(page);
            camera_json["has_pvs"]     = database->has_cell_pvs(cell.value());
            std::vector<uint32_t> cell_words;
            camera_json["pvs_size"]    = (database->has_cell_pvs(cell.value()) && database->read_cell_words(cell.value(), cell_words))
                ? erhe::scene::Pvs_database::count_pvs_words(cell_words)
                : 0u;
        }
    }
    result["camera"] = camera_json;
    result["streaming"] = make_pvs_streaming_json(*sr);
    return make_json_content(result).dump();
}

// The PVS page streaming of a scene (doc/plans/pvs.md "Residency and
// streaming"; Draw_list_scene::get_pvs_streaming_status()), with the
// streaming views named by their viewport scene view.
auto Mcp_server::make_pvs_streaming_json(Scene_root& scene_root) -> json
{
    const erhe::scene_renderer::Draw_list_scene* draw_list_scene = scene_root.get_draw_list_scene();
    if (draw_list_scene == nullptr) {
        return json{{"active", false}};
    }
    erhe::scene_renderer::Pvs_streaming_status status{};
    draw_list_scene->get_pvs_streaming_status(status);
    const auto to_array = [](const glm::uvec3& v) -> json { return json::array({v.x, v.y, v.z}); };
    json views = json::array();
    for (const erhe::scene_renderer::Pvs_streaming_view_status& view : status.views) {
        std::string view_name;
        if (m_context.scene_views != nullptr) {
            for (const std::shared_ptr<Viewport_scene_view>& scene_view : m_context.scene_views->get_viewport_scene_views()) {
                if (scene_view && (get_pvs_view_key(*scene_view) == view.view_key)) {
                    view_name = scene_view->get_settings_key();
                    break;
                }
            }
        }
        views.push_back(json{
            {"view",           view_name},
            {"active",         view.active},
            {"last_frame",     view.last_frame},
            {"page_min",       to_array(view.pages.min)},
            {"page_max",       to_array(view.pages.max)},
            {"wanted_pages",   view.wanted_pages},
            {"resident_pages", view.resident_pages},
            {"box_resident",   view.box_resident}
        });
    }
    return json{
        {"active",                status.active},
        {"resident_pages_setting", status.settings.resident_pages},
        {"stream_radius_pages",   status.settings.stream_radius_pages},
        {"generation",            status.generation},
        {"page_count",            status.page_count},
        {"stored_pages",          status.stored_pages},
        {"words_per_page",        status.words_per_page},
        {"capacity",              status.capacity},
        {"resident_pages",        status.resident_pages},
        {"max_resident_pages",    status.max_resident_pages},
        {"slot_bytes",            status.slot_bytes},
        {"uploads",               status.uploads},
        {"evictions",             status.evictions},
        {"last_frame_index",      status.last_frame_index},
        {"last_frame_uploads",    status.last_frame_uploads},
        {"last_frame_evictions",  status.last_frame_evictions},
        {"max_uploads_per_frame", status.max_uploads_per_frame},
        {"pending_requests",      status.pending_requests},
        {"read_in_flight",        status.read_in_flight},
        {"queued_uploads",        status.queued_uploads},
        {"placement_pending",     status.placement_pending},
        {"failed_pages",          status.failed_pages},
        {"applied_uploads",       status.applied_uploads},
        {"nonresident_views",     status.nonresident_views},
        {"nonresident_culled",    status.nonresident_culled},
        {"views",                 std::move(views)}
    };
}

auto Mcp_server::action_set_pvs_streaming(const json& args) -> std::string
{
    // The MCP counterpart of the Settings window's PVS Resident Pages and
    // PVS Stream Radius entries (doc/plans/pvs.md "Residency and
    // streaming"): edits the live editor settings and, like the window,
    // pushes them to every scene's draw lists at once.
    if ((m_context.editor_settings == nullptr) || (m_context.app_scenes == nullptr)) {
        return make_error_content("set_pvs_streaming: editor settings not available");
    }
    if (args.contains("resident_pages")) {
        const json& value = args["resident_pages"];
        using Settings = erhe::scene_renderer::Pvs_streaming_settings;
        if (!value.is_number_integer() || (value.get<int64_t>() < Settings::min_resident_pages) || (value.get<int64_t>() > Settings::max_resident_pages)) {
            return make_error_content(fmt::format("set_pvs_streaming: 'resident_pages' must be an integer in [{}, {}]", Settings::min_resident_pages, Settings::max_resident_pages));
        }
        m_context.editor_settings->pvs_resident_pages = static_cast<int>(value.get<int64_t>());
    }
    if (args.contains("stream_radius_pages")) {
        const json& value = args["stream_radius_pages"];
        using Settings = erhe::scene_renderer::Pvs_streaming_settings;
        if (!value.is_number_integer() || (value.get<int64_t>() < 0) || (value.get<int64_t>() > Settings::max_stream_radius_pages)) {
            return make_error_content(fmt::format("set_pvs_streaming: 'stream_radius_pages' must be an integer in [0, {}]", Settings::max_stream_radius_pages));
        }
        m_context.editor_settings->pvs_stream_radius_pages = static_cast<int>(value.get<int64_t>());
    }
    const erhe::scene_renderer::Pvs_streaming_settings settings = m_context.app_scenes->get_pvs_streaming_settings();
    m_context.app_scenes->set_pvs_streaming_settings(settings);
    return make_json_content(json{
        {"resident_pages",      settings.resident_pages},
        {"stream_radius_pages", settings.stream_radius_pages}
    }).dump();
}

auto Mcp_server::query_occlusion_check(const json& args) -> std::string
{
    // The occlusion words of one frame with occlusion views
    // (doc/plans/occlusion_culling.md): the first pass requests the check
    // and defers; the re-runs poll until the checked frame retired and its
    // words were decoded.
    const bool continuation =
        (m_occlusion_check_request != nullptr) &&
        (m_occlusion_check_request == m_current_request) &&
        (m_occlusion_check_enqueued_at == m_current_request->enqueued_at);
    const std::string scene_name = continuation ? m_occlusion_check_scene_name : args.value("scene_name", "");
    Scene_root* sr = find_scene(scene_name);
    if (sr == nullptr) {
        m_occlusion_check_request = nullptr;
        return make_error_content("Scene not found: " + scene_name);
    }
    erhe::scene_renderer::Draw_list_scene* draw_list_scene = sr->get_draw_list_scene();
    if (draw_list_scene == nullptr) {
        m_occlusion_check_request = nullptr;
        return make_error_content("get_occlusion_check: the scene has no draw lists");
    }

    if (!continuation) {
        const erhe::scene_renderer::Gpu_cull_classifier* classifier = m_context.gpu_cull_classifier;
        if ((classifier == nullptr) || !classifier->is_occlusion_supported()) {
            return make_error_content("get_occlusion_check: the device has no GPU occlusion test (no GPU culling classification, or no fragment shader storage atomics)");
        }
        if (
            (m_context.editor_settings == nullptr) ||
            (m_context.editor_settings->culling_classification != Culling_classification::gpu) ||
            !m_context.editor_settings->occlusion_culling
        ) {
            return make_error_content("get_occlusion_check: needs culling_classification gpu and occlusion_culling on (set_culling_classification mode=gpu, set_occlusion_culling enabled=true first)");
        }
        draw_list_scene->request_occlusion_check();
        m_occlusion_check_request    = m_current_request;
        m_occlusion_check_enqueued_at = m_current_request->enqueued_at;
        m_occlusion_check_scene_name = scene_name;
        m_defer_current_request      = true;
        return {};
    }

    erhe::scene_renderer::Occlusion_check check{};
    const erhe::scene_renderer::Cull_classification_check_state state = draw_list_scene->poll_occlusion_check(check);
    if (state == erhe::scene_renderer::Cull_classification_check_state::pending) {
        m_defer_current_request = true;
        return {};
    }
    m_occlusion_check_request = nullptr;
    if (state != erhe::scene_renderer::Cull_classification_check_state::complete) {
        return make_error_content("get_occlusion_check: the check was dropped");
    }

    json views = json::array();
    for (const erhe::scene_renderer::Occlusion_view_check& view : check.views) {
        // The key names the pass and the scene view (get_gpu_command_key()).
        std::string scene_view_name{};
        const Scene_view* const scene_view = static_cast<const Scene_view*>(view.key.view);
        if (m_context.scene_views != nullptr) {
            for (const std::shared_ptr<Viewport_scene_view>& candidate : m_context.scene_views->get_viewport_scene_views()) {
                if (candidate.get() == scene_view) {
                    scene_view_name = candidate->get_settings_key();
                }
            }
        }
#if defined(ERHE_XR_LIBRARY_OPENXR)
        // The headset's multiview pass (doc/plans/occlusion_culling.md
        // "Headset"); the headset view lives as long as the editor.
        if ((m_context.headset_view != nullptr) && (static_cast<const Scene_view*>(m_context.headset_view) == scene_view)) {
            scene_view_name = m_context.headset_view->get_settings_key();
        }
#endif
        json first_occluded = json::array();
        for (const erhe::scene_renderer::Occlusion_check_entry& entry : view.first_occluded) {
            first_occluded.push_back(json{
                {"list_index",  entry.list_index},
                {"entry_index", entry.entry_index},
                {"name",        entry.name}
            });
        }
        views.push_back(json{
            {"view",                view.view},
            {"scene_view",          scene_view_name},
            {"bounded_in_frustum",  view.bounded_in_frustum},
            {"tested",              view.tested},
            {"visible",             view.visible},
            {"occluded",            view.occluded},
            {"untested",            view.untested},
            {"culled",              view.culled},
            {"near_plane",          view.near_plane},
            {"near_plane_occluded", view.near_plane_occluded},
            {"first_occluded",      std::move(first_occluded)}
        });
    }
    return make_json_content(json{
        {"scene",       sr->get_name()},
        {"frame_index", check.frame_index},
        {"entry_count", check.entry_count},
        {"view_count",  check.view_count},
        {"views",       std::move(views)}
    }).dump();
}

auto Mcp_server::action_set_light_cluster_binning(const json& args) -> std::string
{
    // The MCP counterpart of the Settings window's Light Cluster Binning
    // combo (doc/plans/clustered_lights.md C4): edits the live editor
    // setting, which the next frame's render settings snapshot carries to the
    // shadow render nodes' binning.
    if (m_context.editor_settings == nullptr) {
        return make_error_content("set_light_cluster_binning: editor settings not available");
    }
    if (args.contains("mode")) {
        const json& value = args["mode"];
        Light_cluster_binning parsed{};
        if (!value.is_string() || !from_string(value.get<std::string>(), parsed)) {
            return make_error_content("set_light_cluster_binning: 'mode' must be \"cpu\" or \"gpu\"");
        }
        m_context.editor_settings->light_cluster_binning = parsed;
    }
    const erhe::scene_renderer::Light_cluster_gpu_binner* binner = m_context.light_cluster_gpu_binner;
    return make_json_content(json{
        {"mode",          std::string{to_string(m_context.editor_settings->light_cluster_binning)}},
        {"gpu_supported", (binner != nullptr) && binner->is_supported()}
    }).dump();
}

auto Mcp_server::query_light_cluster_stats(const json& args) -> std::string
{
    static_cast<void>(args);
    // Per shadow render node (one per scene view), the light cluster binning
    // stats its frame result of the last rendered frame carries
    // (doc/plans/clustered_lights.md C4, V6): for gpu binning those of the
    // newest retired frame at that point.
    if (m_context.app_rendering == nullptr) {
        return make_error_content("get_light_cluster_stats: App_rendering not available");
    }
    json views = json::array();
    for (const std::shared_ptr<Shadow_render_node>& node : m_context.app_rendering->get_all_shadow_nodes()) {
        if (!node) {
            continue;
        }
        const Shadow_frame_result* const result = node->get_frame_result(m_context.last_rendered_frame_index);
        json view_json{
            {"scene_view",          node->get_scene_view().get_settings_key()},
            {"rendered_last_frame", result != nullptr}
        };
        if (result != nullptr) {
            // The light shading in effect (automatic resolved).
            view_json["light_shading"] = erhe::scene_renderer::c_str(result->light_projections.light_partition.light_shading);
        }
        if ((result != nullptr) && result->light_cluster_stats.valid) {
            const erhe::scene_renderer::Light_cluster_stats& stats = result->light_cluster_stats;
            view_json["frame_index"]            = stats.frame_index;
            view_json["binning"]                = erhe::scene_renderer::c_str(stats.binning);
            view_json["tiles_x"]                = stats.counts.x;
            view_json["tiles_y"]                = stats.counts.y;
            view_json["slices"]                 = stats.counts.z;
            view_json["cluster_count"]          = stats.cluster_count;
            view_json["binned_light_count"]     = stats.binned_light_count;
            view_json["capacity"]               = stats.capacity;
            view_json["overflow_cluster_count"] = stats.overflow_cluster_count;
            view_json["max_list_length"]        = stats.max_list_length;
            view_json["gpu_time_ns"]            = result->light_cluster_gpu_time_ns;
        }
        views.push_back(view_json);
    }
    const erhe::scene_renderer::Light_cluster_gpu_binner* binner = m_context.light_cluster_gpu_binner;
    json reply{
        {"gpu_supported", (binner != nullptr) && binner->is_supported()},
        {"views",         std::move(views)}
    };
    if (m_context.editor_settings != nullptr) {
        reply["binning_setting"] = std::string{to_string(m_context.editor_settings->light_cluster_binning)};
    }
    if (m_context.app_settings != nullptr) {
        reply["light_shading"] = std::string{to_string(m_context.app_settings->graphics.current_graphics_preset.light_shading)};
    }
    return make_json_content(reply).dump();
}

auto Mcp_server::query_light_cluster_check(const json& args) -> std::string
{
    static_cast<void>(args);
    // Compares the GPU light cluster lists of one frame with the CPU
    // binner's lists of the same inputs (doc/plans/clustered_lights.md V2):
    // the first pass requests the check and defers; the re-runs poll until
    // the checked frame retired.
    erhe::scene_renderer::Light_cluster_gpu_binner* binner = m_context.light_cluster_gpu_binner;
    const bool continuation =
        (m_light_cluster_check_request != nullptr) &&
        (m_light_cluster_check_request == m_current_request) &&
        (m_light_cluster_check_enqueued_at == m_current_request->enqueued_at);
    if (!continuation) {
        // The request waits for the next frame a view is binned on the GPU;
        // it fails only when no frame can be.
        if ((binner == nullptr) || !binner->is_supported()) {
            return make_error_content("get_light_cluster_check: the device has no GPU light binning (light_cluster_bin.comp did not build)");
        }
        if ((m_context.editor_settings == nullptr) || (m_context.editor_settings->light_cluster_binning != Light_cluster_binning::gpu)) {
            return make_error_content("get_light_cluster_check: the light cluster binning setting is cpu (set_light_cluster_binning mode=gpu first)");
        }
        // The check waits for a frame that bins a clustered view: refused
        // unless a view rendered clustered in the last frame (light_shading
        // clustered, or automatic with more than 16 active lights).
        bool clustered_view = false;
        if (m_context.app_rendering != nullptr) {
            for (const std::shared_ptr<Shadow_render_node>& node : m_context.app_rendering->get_all_shadow_nodes()) {
                const Shadow_frame_result* const result = node ? node->get_frame_result(m_context.last_rendered_frame_index) : nullptr;
                if ((result != nullptr) && (result->light_projections.light_partition.light_shading == erhe::scene_renderer::Light_shading::clustered)) {
                    clustered_view = true;
                    break;
                }
            }
        }
        if (!clustered_view) {
            return make_error_content("get_light_cluster_check: no view was shaded clustered in the last frame (set_graphics_preset light_shading=clustered, or automatic with more than 16 active lights)");
        }
        binner->request_check();
        m_light_cluster_check_request     = m_current_request;
        m_light_cluster_check_enqueued_at = m_current_request->enqueued_at;
        m_defer_current_request           = true;
        return {};
    }

    erhe::scene_renderer::Light_cluster_check check{};
    const erhe::scene_renderer::Light_cluster_check_state state = binner->poll_check(check);
    if (state == erhe::scene_renderer::Light_cluster_check_state::pending) {
        m_defer_current_request = true;
        return {};
    }
    m_light_cluster_check_request = nullptr;
    if (state != erhe::scene_renderer::Light_cluster_check_state::complete) {
        return make_error_content("get_light_cluster_check: the check was dropped");
    }

    json views = json::array();
    for (const erhe::scene_renderer::Light_cluster_view_check& view : check.views) {
        json mismatches = json::array();
        for (const erhe::scene_renderer::Light_cluster_mismatch& mismatch : view.mismatches) {
            mismatches.push_back(json{
                {"cluster",          mismatch.cluster},
                {"cpu_counts",       mismatch.cpu_counts},
                {"gpu_counts",       mismatch.gpu_counts},
                {"cpu_slots",        mismatch.cpu_slots},
                {"gpu_slots",        mismatch.gpu_slots},
                {"gpu_offset_wrong", mismatch.gpu_offset_wrong}
            });
        }
        views.push_back(json{
            {"scene_view",          view.label},
            {"tiles_x",             view.counts.x},
            {"tiles_y",             view.counts.y},
            {"slices",              view.counts.z},
            {"cluster_count",       view.cluster_count},
            {"binned_light_count",  view.binned_light_count},
            {"listed_count",        view.listed_count},
            {"mismatch_count",      view.mismatch_count},
            {"cpu_overflow_count",  view.cpu_overflow_count},
            {"gpu_overflow_count",  view.gpu_overflow_count},
            {"cpu_max_list_length", view.cpu_max_list_length},
            {"gpu_max_list_length", view.gpu_max_list_length},
            {"mismatches",          std::move(mismatches)}
        });
    }
    return make_json_content(json{
        {"frame_index",    check.frame_index},
        {"view_count",     check.views.size()},
        {"mismatch_count", check.mismatch_count},
        {"views",          std::move(views)}
    }).dump();
}

auto Mcp_server::action_start_nsight(const json& args, const Nsight_graphics::Activity activity) -> std::string
{
    // doc/editor/nsight_graphics.md: the activity starts at a render phase
    // frame start (App_rendering::process_start_capture()).
    const std::string tool = fmt::format("start_nsight_{}", to_string(activity));
    if (m_context.app_rendering == nullptr) {
        return make_error_content(fmt::format("{}: app rendering not available", tool));
    }
    for (const char* const key : {"frame_count", "skip_frames"}) {
        if (args.contains(key) && !args[key].is_number_unsigned()) {
            return make_error_content(fmt::format("{}: '{}' must be a non-negative integer", tool, key));
        }
    }
    const std::uint32_t frame_count = get_integer(args, "frame_count", std::uint32_t{1});
    const std::uint32_t skip_frames = get_integer(args, "skip_frames", std::uint32_t{0});
    const std::string   error       = m_context.app_rendering->get_nsight_graphics().request(activity, frame_count, skip_frames);
    if (!error.empty()) {
        return make_error_content(fmt::format("{}: {}", tool, error));
    }
    return make_json_content(json{
        {"activity",    to_string(activity)},
        {"frame_count", frame_count},
        {"skip_frames", skip_frames}
    }).dump();
}

auto Mcp_server::action_start_nsight_gpu_trace(const json& args) -> std::string
{
    return action_start_nsight(args, Nsight_graphics::Activity::gpu_trace);
}

auto Mcp_server::action_start_nsight_graphics_capture(const json& args) -> std::string
{
    return action_start_nsight(args, Nsight_graphics::Activity::graphics_capture);
}

auto Mcp_server::query_nsight_status(const json&) -> std::string
{
    if (m_context.app_rendering == nullptr) {
        return make_error_content("get_nsight_status: app rendering not available");
    }
    const Nsight_graphics::Status status = m_context.app_rendering->get_nsight_graphics().get_status();
    return make_json_content(json{
        {"sdk_built",          status.sdk_built},
        {"activity",           to_string(status.activity)},
        {"state",              to_string(status.state)},
        {"frame_count",        status.frame_count},
        {"frames_started",     status.frames_started},
        {"ngfx_status",        status.ngfx_status},
        {"capture_file_count", status.capture_file_count},
        {"capture_file_path",  status.capture_file_path},
        {"error",              status.error}
    }).dump();
}

auto Mcp_server::query_list_scenes(const json& args) -> std::string
{
    static_cast<void>(args);

    if (!m_context.app_scenes) {
        return make_text_content("No scenes available").dump();
    }

    json scenes = json::array();
    for (const auto& sr : m_context.app_scenes->get_scene_roots()) {
        const auto& scene = sr->get_scene();
        const auto  library = sr->get_content_library();

        int material_count = 0;
        if (library) {
            material_count = static_cast<int>(library->get_all<erhe::primitive::Material>().size());
        }

        int light_count = 0;
        for (const auto& ll : scene.get_light_layers()) {
            light_count += static_cast<int>(ll->lights.size());
        }

        // The terrain container the open did not read, or not all of (doc/editor/terrain.md "Storage").
        const std::optional<Terrain_open_problem>& open_problem = sr->get_terrain_system().get_open_problem();
        const json terrain_open_problem = open_problem.has_value()
            ? json{{"container", get_terrain_container_name(open_problem->container)}, {"reason", open_problem->reason}}
            : json();

        scenes.push_back({
            {"name",                sr->get_name()},
            {"id",                  scene.get_id()}, // Scene item id (selectable, issue #240)
            {"node_count",          static_cast<int>(scene.get_node_count())},
            {"camera_count",        static_cast<int>(scene.get_cameras().size())},
            {"light_count",         light_count},
            {"material_count",      material_count},
            {"trigger_event_count", sr->get_trigger_event_count()},
            // The file the scene is bound to and the format Save Scene
            // writes it in (doc/erhe/usd_compatibility_design.md E1).
            {"source_format",       c_str(sr->get_source_format())},
            {"source_path",         sr->get_source_path().string()},
            {"unsaved_changes",     m_context.operation_stack->has_unsaved_changes(*sr)},
            {"terrain_open_problem", terrain_open_problem}
        });
    }

    return make_json_content({{"scenes", scenes}}).dump();
}

auto Mcp_server::query_scene_nodes(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    const auto& scene = sr->get_scene();
    json nodes = json::array();
    // The scene TREE, not the registered node lists: any prim may parent any
    // other prim (doc/erhe/usd_compatibility_design.md C5) and only the transformable
    // prims are registered, so a walk of the lists would leave out a Scope and
    // present the prims below it as children of a node they are not under.
    std::function<void(const std::shared_ptr<erhe::Hierarchy>&)> visit =
        [&](const std::shared_ptr<erhe::Hierarchy>& prim) {
            const std::shared_ptr<erhe::Hierarchy> parent_prim = prim->get_parent().lock();

            json tags_arr = json::array();
            for (const auto& tag : prim->get_tags()) {
                tags_arr.push_back(tag);
            }

            json entry = {
                {"name",        prim->get_name()},
                {"id",          prim->get_id()},
                {"type",        std::string{prim->get_type_name()}},
                {"parent",      parent_prim ? parent_prim->get_name() : ""},
                {"parent_id",   parent_prim ? json(parent_prim->get_id()) : json()},
                {"locked",      prim->is_lock_edit()},
                {"active",      prim->is_active()},
                {"content",     (prim->get_flag_bits() & erhe::Item_flags::content) != 0},
                {"import_root", (prim->get_flag_bits() & erhe::Item_flags::import_root) != 0},
                {"render_proxy", (prim->get_flag_bits() & erhe::Item_flags::render_proxy) != 0},
                {"show_in_ui",  (prim->get_flag_bits() & erhe::Item_flags::show_in_ui) != 0},
                {"gltf_uid",    prim->get_gltf_uid()},
                {"tags",        tags_arr}
            };

            // The transform is the transformable prim's; a prim outside
            // Xformable - a Scope - carries none.
            const erhe::scene::Node* const node = erhe::is<erhe::scene::Node>(prim.get())
                ? static_cast<const erhe::scene::Node*>(prim.get())
                : nullptr;
            if (node != nullptr) {
                const auto& trs = node->parent_from_node_transform();
                const glm::vec3 t = trs.get_translation();
                const glm::quat r = trs.get_rotation();
                const glm::vec3 s = trs.get_scale();

                entry["position"]      = {t.x, t.y, t.z};
                entry["rotation_xyzw"]   = {r.x, r.y, r.z, r.w};
                entry["scale"]           = {s.x, s.y, s.z};
                // Bit-exact for round-trip comparisons: hexfloats, column-major.
                const glm::mat4 world_from_node = node->world_from_node();
                json world_hex = json::array();
                for (int column = 0; column < 4; ++column) {
                    for (int row = 0; row < 4; ++row) {
                        world_hex.push_back(fmt::format("{:a}", world_from_node[column][row]));
                    }
                }
                entry["world_from_node_hex"] = std::move(world_hex);
            }

            nodes.push_back(entry);

            for (const std::shared_ptr<erhe::Hierarchy>& child : prim->get_children()) {
                visit(child);
            }
        };
    // The root node itself is not listed (it is not a registered node either,
    // and every path is relative to it).
    const std::shared_ptr<erhe::scene::Node> root_node = scene.get_root_node();
    if (root_node) {
        for (const std::shared_ptr<erhe::Hierarchy>& child : root_node->get_children()) {
            visit(child);
        }
    }

    return make_json_content({{"nodes", nodes}}).dump();
}

auto Mcp_server::query_node_details(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    const std::string node_name  = args.value("node_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    const auto& scene = sr->get_scene();
    // A prim path (doc/erhe/usd_compatibility_design.md M1) names one prim from the
    // root node down; a text without '/' is a prim name. The lookup walks the
    // scene TREE, so a prim that is not a registered node - a Scope, and the
    // prims below it - is found too (C5). The caller's own arguments are what
    // the lookup reads, so `node_id` addresses the prim as readily as
    // `node_name` does.
    // A node goes before a brush of the same name.
    std::shared_ptr<erhe::Hierarchy> found_prim = find_node_in_scene(*sr, args, "node_id", "node_name");
    if (!found_prim) {
        found_prim = find_prim_in_scene(*sr, args, "node_id", "node_name");
    }
    if (!found_prim) {
        const std::size_t node_id = get_integer(args, "node_id", std::size_t{0});
        json r = make_text_content(
            node_name.empty()
                ? ("Node not found: id " + std::to_string(node_id))
                : ("Node not found: " + node_name)
        );
        r["isError"] = true;
        return r.dump();
    }

    json prim_children = json::array();
    for (const auto& child : found_prim->get_children()) {
        prim_children.push_back(child->get_name());
    }
    const std::shared_ptr<erhe::Hierarchy> prim_parent = found_prim->get_parent().lock();

    const std::shared_ptr<erhe::scene::Node> found_node = erhe::is<erhe::scene::Node>(found_prim.get())
        ? std::static_pointer_cast<erhe::scene::Node>(found_prim)
        : std::shared_ptr<erhe::scene::Node>{};
    if (!found_node) {
        // A prim outside Xformable has no transform; what it holds is its
        // type, its place in the tree and its children.
        json prim_result = {
            {"name",     found_prim->get_name()},
            {"id",       found_prim->get_id()},
            {"type",     std::string{found_prim->get_type_name()}},
            {"parent",   prim_parent ? prim_parent->get_name() : ""},
            {"children", prim_children},
            {"visible",  found_prim->is_visible()},
            {"active",   found_prim->is_active()},
            {"selected", found_prim->is_selected()},
            {"locked",   found_prim->is_lock_edit()},
            {"tags",     [&]() { json t = json::array(); for (const auto& tag : found_prim->get_tags()) t.push_back(tag); return t; }()}
        };
        return make_json_content(prim_result).dump();
    }

    const auto& trs = found_node->parent_from_node_transform();
    const glm::vec3 t = trs.get_translation();
    const glm::quat r = trs.get_rotation();
    const glm::vec3 s = trs.get_scale();
    const glm::vec3 k = trs.get_skew();
    const auto& world_trs = found_node->world_from_node_transform();
    const glm::vec3 wt = world_trs.get_translation();
    const glm::quat wr = world_trs.get_rotation();
    const glm::vec3 ws = world_trs.get_scale();
    const glm::vec3 wk = world_trs.get_skew();
    const glm::vec4 wp = found_node->position_in_world();

    // The mesh of this prim: a Mesh IS the prim (doc/erhe/usd_compatibility_design.md
    // C5), so its detail is reported on the prim's own entry.
    const auto mesh_details = [&scene](const std::shared_ptr<erhe::scene::Mesh>& mesh) -> json {
        json mesh_json = json::object();
        mesh_json["primitive_count"] = static_cast<int>(mesh->get_primitives().size());
        json mat_names = json::array();
        int total_vertices = 0;
        int total_facets = 0;
        for (const auto& prim : mesh->get_primitives()) {
            mat_names.push_back(prim.material ? prim.material->get_name() : "(none)");
            if (prim.primitive && prim.primitive->render_shape) {
                const auto& geom = prim.primitive->render_shape->get_geometry_const();
                if (geom) {
                    total_vertices += static_cast<int>(geom->get_mesh().vertices.nb());
                    total_facets   += static_cast<int>(geom->get_mesh().facets.nb());
                }
            }
        }
        mesh_json["materials"]     = mat_names;
        mesh_json["vertex_count"]  = total_vertices;
        mesh_json["facet_count"]   = total_facets;
        // World-space bounds. For a skinned mesh these are the POSED bounds
        // computed from the joint transforms - the mesh node's own transform
        // does not affect them, because skinning ignores it.
        const erhe::math::Aabb aabb_world = mesh->get_aabb_world();
        if (aabb_world.is_valid_3d()) {
            mesh_json["world_aabb"] = {
                {"min", json::array({aabb_world.min.x, aabb_world.min.y, aabb_world.min.z})},
                {"max", json::array({aabb_world.max.x, aabb_world.max.y, aabb_world.max.z})}
            };
        }
        // Reported whether or not the bounds are valid: whether a mesh is
        // skinned is a property of the mesh, not of its posed bounds.
        mesh_json["skinned"] = static_cast<bool>(mesh->skin);
        if (mesh->skin) {
            const erhe::scene::Skin_data& skin_data = mesh->skin->skin_data;
            mesh_json["skin_name"]   = mesh->skin->get_name();
            mesh_json["skin_id"]     = mesh->skin->get_id();
            mesh_json["joint_count"] = skin_data.joints.size();
            json joints_json = json::array();
            for (std::size_t joint_index = 0, joint_end = skin_data.joints.size(); joint_index < joint_end; ++joint_index) {
                const std::shared_ptr<erhe::scene::Node>& joint = skin_data.joints[joint_index];
                json joint_json = joint
                    ? json{{"node_name", joint->get_name()}, {"node_id", joint->get_id()}}
                    : json::object();
                // Column-major, the glTF inverseBindMatrices layout.
                if (joint_index < skin_data.inverse_bind_matrices.size()) {
                    const glm::mat4& m = skin_data.inverse_bind_matrices[joint_index];
                    json matrix = json::array();
                    for (int column = 0; column < 4; ++column) {
                        for (int row = 0; row < 4; ++row) {
                            matrix.push_back(m[column][row]);
                        }
                    }
                    joint_json["inverse_bind_matrix"] = matrix;
                }
                joints_json.push_back(joint_json);
            }
            mesh_json["joints"] = joints_json;
            if (skin_data.skeleton) {
                mesh_json["skeleton_node_name"] = skin_data.skeleton->get_name();
                mesh_json["skeleton_node_id"]   = skin_data.skeleton->get_id();
            }
        }
        // Layer diagnostics: layer_id is the mesh's target layer;
        // in_layer_id is the layer that actually contains it (they
        // diverge when the mesh was registered into the scene before
        // its layer_id was set - such a mesh does not render).
        mesh_json["layer_id"] = mesh->layer_id;
        json in_layer_id{};
        for (const auto& mesh_layer : scene.get_mesh_layers()) {
            const auto& layer_meshes = mesh_layer->meshes;
            if (std::find(layer_meshes.begin(), layer_meshes.end(), mesh) != layer_meshes.end()) {
                in_layer_id = mesh_layer->id;
                break;
            }
        }
        mesh_json["in_layer_id"] = in_layer_id;
        return mesh_json;
    };

    // A Camera and a Light are prims of their own (C5), so their values sit
    // on the prim's own entry.
    const auto camera_details = [](const std::shared_ptr<erhe::scene::Camera>& camera) -> json
    {
        return json{
            {"exposure",     camera->get_exposure()},
            {"shadow_range", camera->get_shadow_range()}
        };
    };

    // Layout: the effective container values of a layout node
    // (doc/erhe/property_system.md section 4.13). A value group of the node
    // itself, so it is reported on the node's own entry.
    const auto layout_details = [](const std::shared_ptr<erhe::scene::Node>& node) -> json
    {
        const std::optional<erhe::scene::Layout_data> data = erhe::scene::read_layout(*node.get());
        if (!data.has_value()) {
            return json(nullptr);
        }
        const erhe::scene::Layout_data& layout = data.value();
        json layout_json = json::object();
        layout_json["layout_type"]      = erhe::scene::c_layout_type_strings[static_cast<std::size_t>(layout.type)];
        layout_json["volume_min"]       = {layout.volume.min.x, layout.volume.min.y, layout.volume.min.z};
        layout_json["volume_max"]       = {layout.volume.max.x, layout.volume.max.y, layout.volume.max.z};
        layout_json["primary"]          = erhe::scene::c_axis_direction_strings[static_cast<std::size_t>(layout.primary)];
        layout_json["secondary"]        = erhe::scene::c_axis_direction_strings[static_cast<std::size_t>(layout.secondary)];
        layout_json["tertiary"]         = erhe::scene::c_axis_direction_strings[static_cast<std::size_t>(layout.tertiary)];
        layout_json["gap"]              = {layout.gap.x, layout.gap.y, layout.gap.z};
        layout_json["grid_track_count"] = {layout.grid_track_count.x, layout.grid_track_count.y, layout.grid_track_count.z};
        return layout_json;
    };

    // Brush placement: which brush the node was placed with and the seat it
    // was placed on (doc/erhe/property_system.md 4.11). A value group of the
    // node itself, so it is reported on the node's own entry.
    const auto brush_placement_details = [](const std::shared_ptr<erhe::scene::Node>& node) -> json
    {
        const std::optional<Brush_placement_data> data = read_brush_placement(*node.get());
        if (!data.has_value()) {
            return json(nullptr);
        }
        json placement_json = json::object();
        const std::shared_ptr<Brush>& brush = data.value().brush;
        placement_json["brush_name"] = brush ? brush->get_name() : std::string{};
        placement_json["brush_id"]   = brush ? json(brush->get_id()) : json(nullptr);
        placement_json["facet"]      = (data.value().facet  == GEO::NO_INDEX) ? -1 : static_cast<int>(data.value().facet);
        placement_json["corner"]     = (data.value().corner == GEO::NO_INDEX) ? -1 : static_cast<int>(data.value().corner);
        return placement_json;
    };

    // Geometry graph mesh: the graph asset whose bake the node shows
    // (doc/editor/geometry_graph_mesh.md). A value group of the node itself,
    // so it is reported on the node's own entry.
    const auto geometry_graph_mesh_details = [](const std::shared_ptr<erhe::scene::Node>& node) -> json
    {
        const std::optional<Geometry_graph_mesh_data> data = read_geometry_graph_mesh(*node.get());
        if (!data.has_value()) {
            return json(nullptr);
        }
        const std::shared_ptr<Graph_mesh>& graph_mesh = data.value().graph_mesh;
        json graph_mesh_json = json::object();
        graph_mesh_json["graph_mesh"]    = graph_mesh ? graph_mesh->get_name() : std::string{};
        graph_mesh_json["graph_mesh_id"] = graph_mesh ? json(graph_mesh->get_id()) : json(nullptr);
        return graph_mesh_json;
    };

    // Draw mode: the prim's own opinion, what it resolves to and the box the
    // proxy is sized from (doc/erhe/usd_compatibility.md, "Draw modes"). A
    // value group of the prim itself, so it is reported on the prim's own
    // entry the way the mesh, camera and light detail is.
    const auto draw_mode_details = [&sr](const std::shared_ptr<erhe::scene::Node>& node) -> json
    {
        const std::optional<Draw_mode_data> data = read_draw_mode(*node.get());
        if (!data.has_value()) {
            return json(nullptr);
        }
        json draw_mode_json = json::object();
        draw_mode_json["draw_mode"]          = erhe::scene::c_str(data.value().draw_mode);
        draw_mode_json["resolved_draw_mode"] = erhe::scene::c_str(data.value().resolved_draw_mode);
        draw_mode_json["apply_draw_mode"]    = node->get_value(Draw_mode::apply_draw_mode_property);
        draw_mode_json["card_geometry"]      = erhe::scene::c_str(data.value().card_geometry);
        draw_mode_json["card_visibility"]    = erhe::scene::c_str(data.value().resolved_card_visibility);
        const glm::vec3 color = data.value().draw_mode_color;
        draw_mode_json["draw_mode_color"]    = {color.x, color.y, color.z};
        glm::vec3 extent_min{0.0f};
        glm::vec3 extent_max{0.0f};
        if (sr->get_draw_mode_system().get_extent(*node.get(), extent_min, extent_max)) {
            draw_mode_json["extent_min"] = {extent_min.x, extent_min.y, extent_min.z};
            draw_mode_json["extent_max"] = {extent_max.x, extent_max.y, extent_max.z};
        }
        json card_textures = json::array();
        for (std::size_t face = 0; face < erhe::scene::c_draw_mode_card_face_count; ++face) {
            const erhe::scene::Draw_mode_card_face card_face = static_cast<erhe::scene::Draw_mode_card_face>(face);
            card_textures.push_back(node->get_value(Draw_mode::get_card_texture_property(card_face)).path);
        }
        draw_mode_json["card_textures"] = card_textures;
        return draw_mode_json;
    };

    const auto light_details = [](const std::shared_ptr<erhe::scene::Light>& light) -> json
    {
        const char* type_str = (light->get_light_type() == erhe::scene::Light_type::directional) ? "directional"
                             : (light->get_light_type() == erhe::scene::Light_type::point)       ? "point"
                             : (light->get_light_type() == erhe::scene::Light_type::spot)        ? "spot"
                             :                                                                     "unknown";
        return json{
            {"light_type", type_str},
            {"color",      {light->get_color().x, light->get_color().y, light->get_color().z}},
            {"intensity",  light->get_intensity()},
            {"range",      light->get_range()}
        };
    };

    // The rigid body is values of the node itself (P8), so it is reported
    // beside the node's other values.
    json node_physics_json = json(nullptr);
    const std::optional<Node_physics_data> physics_data = read_node_physics(*found_node.get());
    if (physics_data.has_value()) {
        json physics_json = {
            {"motion_mode",      motion_mode_to_string(physics_data.value().motion_mode)},
            {"is_trigger",       physics_data.value().is_trigger},
            {"gravity_factor",   physics_data.value().gravity_factor},
            {"physics_material", physics_data.value().physics_material ? physics_data.value().physics_material->get_name() : ""},
            {"collision_filter", physics_data.value().collision_filter ? physics_data.value().collision_filter->get_name() : ""},
            // The mesh prim a hull / triangle shape was built from; empty
            // names the body's own mesh.
            {"collision_mesh",   physics_data.value().collision_mesh ? physics_data.value().collision_mesh->get_name() : ""}
        };
        const std::shared_ptr<erhe::physics::ICollision_shape> shape = get_node_collision_shape(*found_node.get());
        physics_json["collision_shape"] = shape ? shape->describe() : "";
        const erhe::physics::IRigid_body* rigid_body = get_node_rigid_body(*found_node.get());
        if (rigid_body != nullptr) {
            physics_json["mass"]      = rigid_body->get_mass();
            physics_json["is_active"] = rigid_body->is_active();
            // The live body's own shape: the scale its wrappers carry and the shape below them.
            glm::vec3 body_shape_scale{1.0f};
            const std::shared_ptr<erhe::physics::ICollision_shape> body_shape = rigid_body->get_collision_shape();
            const erhe::physics::ICollision_shape* base_shape = body_shape.get();
            while ((base_shape != nullptr) && base_shape->get_inner_shape()) {
                body_shape_scale *= base_shape->get_scale().value_or(glm::vec3{1.0f});
                base_shape = base_shape->get_inner_shape().get();
            }
            physics_json["body_shape_scale"] = {body_shape_scale.x, body_shape_scale.y, body_shape_scale.z};
            physics_json["body_shape_base"]  = (base_shape != nullptr) ? base_shape->describe() : "";
            // The live body's damping: the physics material's values as the
            // backend applied them (0 for a static body).
            physics_json["linear_damping"]  = rigid_body->get_linear_damping();
            physics_json["angular_damping"] = rigid_body->get_angular_damping();
        }
        node_physics_json = physics_json;
    }

    // The joints of this prim: the `Joint` child prims naming it as their
    // first frame node (doc/erhe/property_system.md section 4.17).
    json joints = json::array();
    for (const std::shared_ptr<erhe::Hierarchy>& child : found_node->get_children()) {
        const std::shared_ptr<Joint> joint = std::dynamic_pointer_cast<Joint>(child);
        if (!joint) {
            continue;
        }
        const std::shared_ptr<erhe::scene::Node>                     body_1   = joint->get_body_1();
        const std::shared_ptr<erhe::physics::Physics_joint_settings> settings = joint->get_settings();
        joints.push_back(
            json{
                {"name",             joint->get_name()},
                {"id",               joint->get_id()},
                {"connected_node",   body_1 ? body_1->get_name() : "(world)"},
                {"joint_settings",   settings ? settings->get_name() : ""},
                {"enable_collision", joint->get_enable_collision()},
                {"constraint",       (joint->get_constraint() != nullptr) ? "created" : "pending"}
            }
        );
    }

    // The composition arcs the prim carries, in authored order
    // (doc/erhe/item.md "Composition arcs"): what the carrier instantiates -
    // the source file and, for a USD arc, the prim of it the arc named
    // (doc/erhe/usd_compatibility_design.md X1) and the `variants` selection the
    // arc carries into it (section 6, "Variant selection through a
    // composition arc").
    json composition_arcs = json::array();
    for (const erhe::Composition_arc& arc : found_node->get_composition_arcs()) {
        json variant_selections = json::array();
        for (const erhe::Composition_variant_selection& selection : arc.variant_selections) {
            json selection_json = json::object();
            selection_json["path"]    = selection.relative_path;
            selection_json["set"]     = selection.set_name;
            selection_json["variant"] = selection.variant_name;
            variant_selections.push_back(selection_json);
        }
        composition_arcs.push_back(
            json{
                {"source_path",        arc.source_path.generic_string()},
                {"name",               arc.name},
                {"prim_path",          arc.prim_path},
                {"kind",               (arc.kind == erhe::Composition_arc_kind::payload) ? "payload" : "reference"},
                {"variant_selections", variant_selections}
            }
        );
    }

    json children = json::array();
    for (const auto& child : found_node->get_children()) {
        children.push_back(child->get_name());
    }

    // Merged world AABB of every mesh in this node's SUBTREE (this node
    // included): one call gives camera auto-fit the whole object's bounds
    // instead of a per-mesh-node get_node_details walk.
    erhe::math::Aabb subtree_aabb{};
    {
        std::function<void(const std::shared_ptr<erhe::scene::Node>&)> merge_subtree =
            [&](const std::shared_ptr<erhe::scene::Node>& node) {
                const auto mesh = std::dynamic_pointer_cast<erhe::scene::Mesh>(node);
                if (mesh) {
                    const erhe::math::Aabb aabb_world = mesh->get_aabb_world();
                    if (aabb_world.is_valid_3d()) {
                        subtree_aabb.include(aabb_world);
                    }
                }
                for (const auto& child : node->get_children()) {
                    const auto child_node = std::dynamic_pointer_cast<erhe::scene::Node>(child);
                    if (child_node) {
                        merge_subtree(child_node);
                    }
                }
            };
        merge_subtree(found_node);
    }

    // The parent in the TREE, which is the prim the name identifies; the
    // nearest Xformable ancestor the world transform composes with may be
    // further up when transformless prims sit between them (C5).
    const std::shared_ptr<erhe::scene::Node> transform_parent = found_node->get_parent_node();

    json result = {
        {"name",             found_node->get_name()},
        {"id",               found_node->get_id()},
        {"type",             std::string{found_node->get_type_name()}},
        {"parent",           prim_parent ? prim_parent->get_name() : ""},
        {"transform_parent", transform_parent ? transform_parent->get_name() : ""},
        {"world_position", {wp.x, wp.y, wp.z}},
        {"local_transform", {
            {"translation",   {t.x, t.y, t.z}},
            {"rotation_xyzw", {r.x, r.y, r.z, r.w}},
            {"scale",         {s.x, s.y, s.z}},
            {"skew",          {k.x, k.y, k.z}}
        }},
        {"world_transform", {
            {"translation",   {wt.x, wt.y, wt.z}},
            {"rotation_xyzw", {wr.x, wr.y, wr.z, wr.w}},
            {"scale",         {ws.x, ws.y, ws.z}},
            {"skew",          {wk.x, wk.y, wk.z}}
        }},
        {"composition_arcs", composition_arcs},
        {"joints",         joints},
        {"physics",        node_physics_json},
        {"mesh",           erhe::is<erhe::scene::Mesh>(found_node.get())
            ? mesh_details(std::static_pointer_cast<erhe::scene::Mesh>(found_node))
            : json(nullptr)},
        {"camera",         erhe::is<erhe::scene::Camera>(found_node.get())
            ? camera_details(std::static_pointer_cast<erhe::scene::Camera>(found_node))
            : json(nullptr)},
        {"light",          erhe::is<erhe::scene::Light>(found_node.get())
            ? light_details(std::static_pointer_cast<erhe::scene::Light>(found_node))
            : json(nullptr)},
        {"brush_placement", brush_placement_details(found_node)},
        {"geometry_graph_mesh", geometry_graph_mesh_details(found_node)},
        {"draw_mode",      draw_mode_details(found_node)},
        {"layout",         layout_details(found_node)},
        {"children",       children},
        {"subtree_world_aabb", subtree_aabb.is_valid_3d()
            ? json{
                {"min", json::array({subtree_aabb.min.x, subtree_aabb.min.y, subtree_aabb.min.z})},
                {"max", json::array({subtree_aabb.max.x, subtree_aabb.max.y, subtree_aabb.max.z})}
            }
            : json(nullptr)},
        {"visible",        found_node->is_visible()},
        {"active",         found_node->is_active()},
        {"selected",       found_node->is_selected()},
        {"locked",         found_node->is_lock_edit()},
        {"tags",           [&]() { json t = json::array(); for (const auto& tag : found_node->get_tags()) t.push_back(tag); return t; }()}
    };

    return make_json_content(result).dump();
}

auto Mcp_server::query_scene_cameras(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    // "selectable": offered in camera-selection UI (see get_selectable_cameras);
    // false for cameras inside prefab instances.
    const std::vector<std::shared_ptr<erhe::scene::Camera>> selectable_cameras = get_selectable_cameras(sr->get_scene());
    json cameras = json::array();
    for (const auto& camera : sr->get_scene().get_cameras()) {
        const erhe::scene::Projection* projection = camera->projection();
        const bool selectable = std::find(selectable_cameras.begin(), selectable_cameras.end(), camera) != selectable_cameras.end();
        cameras.push_back({
            {"name",         camera->get_name()},
            {"id",           camera->get_id()},
            {"node",         camera->get_name()},
            {"exposure",     camera->get_exposure()},
            {"shadow_range", camera->get_shadow_range()},
            {"fov_y",        (projection != nullptr) ? projection->fov_y : 0.0f},
            {"selectable",   selectable}
        });
    }

    return make_json_content({{"cameras", cameras}}).dump();
}

namespace {

void add_camera_frame(json& entry, const std::shared_ptr<erhe::scene::Camera>& camera)
{
    const glm::mat4 world_from_camera = camera->world_from_node();
    json matrix = json::array();
    for (int column = 0; column < 4; ++column) {
        for (int row = 0; row < 4; ++row) {
            matrix.push_back(world_from_camera[column][row]);
        }
    }
    entry["camera_path"]              = camera->get_path();
    entry["camera_world_from_camera"] = matrix;   // column-major, 16 floats
    const erhe::scene::Projection* projection = camera->projection();
    if (projection != nullptr) {
        entry["camera_projection_type"] = erhe::scene::Projection::c_type_strings[static_cast<int>(projection->projection_type)];
        entry["camera_fov_y"]           = projection->fov_y;
        entry["camera_fov_x"]           = projection->fov_x;
        entry["camera_z_near"]          = projection->get_z_near();
        entry["camera_z_far"]           = projection->get_z_far();
    }
}

// A viewport window: the rectangle its image occupies in the editor window,
// in window pixels with the origin at the top left (the pixel space a
// capture_screenshot PNG is in), and the size of the image it renders (its
// content render target, the projection viewport).
auto make_window_viewport_entry(Viewport_window& viewport_window) -> json
{
    const std::shared_ptr<Viewport_scene_view> scene_view = viewport_window.viewport_scene_view();
    const std::shared_ptr<Scene_root>          scene_root = scene_view ? scene_view->get_scene_root() : std::shared_ptr<Scene_root>{};
    const std::shared_ptr<erhe::scene::Camera> camera     = scene_view ? scene_view->get_camera() : std::shared_ptr<erhe::scene::Camera>{};
    const erhe::math::Viewport window_rect = scene_view ? scene_view->get_window_viewport()     : erhe::math::Viewport{};
    const erhe::math::Viewport render_rect = scene_view ? scene_view->get_projection_viewport() : erhe::math::Viewport{};
    json entry = {
        {"kind",              "window"},
        {"title",             viewport_window.get_title()},
        {"scene",             scene_root ? scene_root->get_name() : ""},
        {"camera",            camera ? camera->get_name() : ""},
        {"x",                 window_rect.x},
        {"y",                 window_rect.y},
        {"width",             window_rect.width},
        {"height",            window_rect.height},
        {"render_width",      render_rect.width},
        {"render_height",     render_rect.height},
        {"msaa_sample_count", scene_view ? scene_view->get_msaa_sample_count() : 0},
        {"has_shadow_node",   scene_view && (scene_view->get_shadow_render_node() != nullptr)}
    };
    if (camera) {
        add_camera_frame(entry, camera);
    }
    return entry;
}

#if defined(ERHE_XR_LIBRARY_OPENXR)
// The viewport name the MCP tools take for the OpenXR headset view
// (get_viewports, get_viewport_size); viewport windows go by their title.
constexpr const char* c_headset_viewport_name = "headset";

// The OpenXR headset view: the per-view image size the session renders (the
// runtime's recommended image rect, which the swapchains are created with),
// the view count, multiview, the swapchain sample count and color format.
auto make_headset_viewport_entry(Headset_view& headset_view) -> json
{
    const std::shared_ptr<Scene_root>          scene_root = headset_view.get_scene_root();
    const std::shared_ptr<erhe::scene::Camera> camera     = headset_view.get_camera();
    json entry = {
        {"kind",   "headset"},
        {"title",  c_headset_viewport_name},
        {"active", headset_view.is_active()},
        {"scene",  scene_root ? scene_root->get_name() : ""},
        {"camera", camera ? camera->get_name() : ""}
    };
    erhe::xr::Headset*      headset  = headset_view.get_headset();
    erhe::xr::Xr_instance*  instance = (headset != nullptr) ? headset->get_xr_instance() : nullptr;
    erhe::xr::Xr_session*   session  = (headset != nullptr) ? headset->get_xr_session()  : nullptr;
    if ((instance != nullptr) && (session != nullptr)) {
        const std::vector<XrViewConfigurationView>& views = instance->get_xr_view_configuration_views();
        json view_sizes = json::array();
        for (const XrViewConfigurationView& view : views) {
            view_sizes.push_back({
                {"width",  view.recommendedImageRectWidth},
                {"height", view.recommendedImageRectHeight}
            });
        }
        entry["views"]             = view_sizes;
        entry["view_count"]        = session->get_view_count();
        entry["multiview"]         = session->is_multiview_enabled();
        entry["msaa_sample_count"] = session->get_swapchain_sample_count();
        entry["color_format"]      = erhe::dataformat::c_str(session->get_swapchain_color_format());
        if (!views.empty()) {
            entry["render_width"]  = views.front().recommendedImageRectWidth;
            entry["render_height"] = views.front().recommendedImageRectHeight;
        }
    }
    if (camera) {
        add_camera_frame(entry, camera);
    }
    return entry;
}
#endif

} // anonymous namespace

auto Mcp_server::query_viewports(const json& args) -> std::string
{
    static_cast<void>(args);

    if (m_context.scene_views == nullptr) {
        return make_text_content("No scene views available").dump();
    }

    json viewports = json::array();
    for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
        viewports.push_back(make_window_viewport_entry(*viewport_window));
    }
#if defined(ERHE_XR_LIBRARY_OPENXR)
    if (m_context.headset_view != nullptr) {
        viewports.push_back(make_headset_viewport_entry(*m_context.headset_view));
    }
#endif

    return make_json_content({{"viewports", viewports}}).dump();
}

auto Mcp_server::query_viewport_size(const json& args) -> std::string
{
    const std::string viewport_name = args.value("viewport", "");

#if defined(ERHE_XR_LIBRARY_OPENXR)
    if (viewport_name == c_headset_viewport_name) {
        if (m_context.headset_view == nullptr) {
            json r = make_text_content("No headset view (the OpenXR session did not start)");
            r["isError"] = true;
            return r.dump();
        }
        const json entry = make_headset_viewport_entry(*m_context.headset_view);
        json result = {{"viewport", c_headset_viewport_name}, {"kind", "headset"}};
        for (const char* key : {"render_width", "render_height", "msaa_sample_count", "view_count", "multiview", "views", "color_format", "active"}) {
            if (entry.contains(key)) {
                result[key] = entry[key];
            }
        }
        return make_json_content(result).dump();
    }
#else
    if (viewport_name == "headset") {
        json r = make_text_content("No headset view (this build has no OpenXR)");
        r["isError"] = true;
        return r.dump();
    }
#endif

    if (m_context.scene_views == nullptr) {
        json r = make_text_content("No scene views available");
        r["isError"] = true;
        return r.dump();
    }
    for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
        if (!viewport_name.empty() && (viewport_window->get_title() != viewport_name)) {
            continue;
        }
        const json entry = make_window_viewport_entry(*viewport_window);
        return make_json_content({
            {"viewport",          entry["title"]},
            {"kind",              "window"},
            {"render_width",      entry["render_width"]},
            {"render_height",     entry["render_height"]},
            {"msaa_sample_count", entry["msaa_sample_count"]},
            {"window_rect",       {{"x", entry["x"]}, {"y", entry["y"]}, {"width", entry["width"]}, {"height", entry["height"]}}}
        }).dump();
    }
    json r = make_text_content(
        viewport_name.empty()
            ? "No viewport window"
            : "Viewport not found: " + viewport_name + " (see get_viewports)"
    );
    r["isError"] = true;
    return r.dump();
}

// Headless pick probe: arm the pointer on a viewport, run the same hover
// update the interactive pointer path runs (raytrace + id-render merge), and
// report every hover slot plus the nearest pickable hit - resolved through
// get_pickable_slot_mask(), i.e. the same slot-ownership rule a viewport
// click uses (in bone selection mode the bone slot replaces content).
//
// The id-render readback is asynchronous: the id pass renders at the armed
// pointer position and its CPU copy settles a few frames later, so the FIRST
// call at a position reports raytrace hits only. The armed position persists,
// which keeps the id pass rendering there - call again after a few frames for
// the merged result that includes the id path (skinned meshes).
auto Mcp_server::query_pick_at(const json& args) -> std::string
{
    if (m_context.scene_views == nullptr) {
        json r = make_text_content("No scene views available");
        r["isError"] = true;
        return r.dump();
    }
    if (!args.contains("x") || !args.contains("y")) {
        json r = make_text_content("Missing required arguments: x, y (viewport pixel coordinates, origin at bottom-left)");
        r["isError"] = true;
        return r.dump();
    }
    const float       x              = args.value("x", 0.0f);
    const float       y              = args.value("y", 0.0f);
    const std::string viewport_title = args.value("viewport", "");

    std::shared_ptr<Viewport_scene_view> scene_view{};
    for (const std::shared_ptr<Viewport_window>& viewport_window : m_context.scene_views->get_viewport_windows()) {
        const std::shared_ptr<Viewport_scene_view> candidate = viewport_window->viewport_scene_view();
        if (!candidate) {
            continue;
        }
        if (viewport_title.empty() || (viewport_window->get_title() == viewport_title)) {
            scene_view = candidate;
            break;
        }
    }
    if (!scene_view) {
        json r = make_text_content(
            viewport_title.empty()
                ? "No viewport with a scene view found"
                : "Viewport not found: " + viewport_title + " (see get_viewports)"
        );
        r["isError"] = true;
        return r.dump();
    }

    // The same state the interactive path feeds from ImGui hover; update_hover
    // requires both. The per-frame ImGui draw resets the hovered flag when no
    // real pointer is over the window, but the position persists - that is
    // what keeps App_rendering::render_id() rendering at it between calls.
    scene_view->update_pointer_2d_position(glm::vec2{x, y});
    scene_view->set_is_scene_view_hovered(true);
    // Render the ID pass at the armed position for the next few frames: the
    // per-frame ImGui draw resets the hovered flag before rendering, so
    // without this the ID pass never runs headlessly and its async readback
    // would never settle for the second call.
    scene_view->arm_pick_probe(8);
    scene_view->update_hover();

    const auto entry_to_json = [this](const Hover_entry& entry) -> json {
        json j{
            {"slot",  Hover_entry::slot_names[entry.slot]},
            {"valid", entry.valid}
        };
        if (!entry.valid) {
            return j;
        }
        const std::shared_ptr<erhe::scene::Mesh> mesh = entry.scene_mesh_weak.lock();
        if (mesh) {
            j["mesh"] = mesh->get_name();
            j["node"] = mesh->get_name();
            // A bone-slot hit selects the JOINT, not the proxy; report what a
            // click would actually select.
            if ((entry.slot == Hover_entry::bone_slot) && (m_context.bone_visualization != nullptr)) {
                const std::shared_ptr<erhe::scene::Node> joint = m_context.bone_visualization->get_joint_for_proxy(mesh.get());
                j["joint"] = joint ? joint->get_name() : "";
            }
        } else {
            // An entry without a mesh that stands for a node (a raymarched SDF's id pass hit).
            const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(entry.item_weak.lock());
            if (node) {
                j["node"] = node->get_name();
            }
        }
        const std::shared_ptr<Grid> grid = entry.grid_weak.lock();
        if (grid) {
            j["grid"] = grid->get_name();
        }
        // Meshless tool hits (the transform gizmo) name their hover source.
        if (entry.analytic_provider != nullptr) {
            j["provider"] = entry.get_name();
        }
        if (entry.position.has_value()) {
            const glm::vec3& p = entry.position.value();
            j["position"] = {p.x, p.y, p.z};
        }
        if (entry.normal.has_value()) {
            const glm::vec3& n = entry.normal.value();
            j["normal"] = {n.x, n.y, n.z};
        }
        if (entry.facet != GEO::NO_INDEX) {
            j["facet"] = entry.facet;
        }
        return j;
    };

    json slots = json::array();
    for (std::size_t slot = 0; slot < Hover_entry::slot_count; ++slot) {
        slots.push_back(entry_to_json(scene_view->get_hover(slot)));
    }

    // Same mask Hover_tool::get_hover_node() uses for the pick target.
    const Hover_entry* nearest = scene_view->get_nearest_hover(
        scene_view->get_pickable_slot_mask(Hover_entry::content_bit | Hover_entry::rendertarget_bit)
    );
    json nearest_json{};
    if ((nearest != nullptr) && nearest->valid) {
        nearest_json = entry_to_json(*nearest);
    }

    return make_json_content({
        {"x",       x},
        {"y",       y},
        {"slots",   slots},
        {"nearest", nearest_json}
    }).dump();
}

auto Mcp_server::query_scene_variants(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    Variant_table& variant_table = sr->get_variant_table();
    variant_table.drop_expired_sets();
    json variant_sets = json::array();
    for (const Variant_set& set : variant_table.get_sets()) {
        json variants = json::array();
        for (const Variant& variant : set.variants) {
            json bindings = json::array();
            for (const Variant_binding& binding : variant.bindings) {
                const std::shared_ptr<erhe::primitive::Material> material = binding.material.lock();
                bindings.push_back(
                    json{
                        {"relative_path", binding.relative_path},
                        {"material",      material ? material->get_name() : std::string{}}
                    }
                );
            }
            json overrides = json::array();
            for (const erhe::scene::Instance_override& entry : variant.overrides) {
                json values = json::array();
                for (const erhe::scene::Instance_override_value& value : entry.values) {
                    values.push_back(json{{"name", value.name}, {"text", value.text}});
                }
                overrides.push_back(
                    json{
                        {"relative_path",        entry.relative_path},
                        {"values",               values},
                        {"transform_overridden", entry.transform_overridden}
                    }
                );
            }
            json prims = json::array();
            for (const Variant_prim& prim : variant.prims) {
                prims.push_back(
                    json{
                        {"relative_path", prim.relative_path},
                        {"authored_name", prim.authored_name}
                    }
                );
            }
            variants.push_back(
                json{
                    {"name",      variant.name},
                    {"bindings",  bindings},
                    {"overrides", overrides},
                    {"prims",     prims}
                }
            );
        }
        // A set a variant block declares is named by that block as well: two
        // blocks of one set may each declare a nested set of the same name
        // (doc/erhe/usd_compatibility_design.md C9). `enclosing_selected` is
        // whether the block is the selected one, which is when the set's
        // variants reach the scene at all.
        variant_sets.push_back(
            json{
                {"prim_path",                 set.get_prim_path()},
                {"set_name",                  set.set_name},
                {"enclosing_set_name",        set.enclosing_set_name},
                {"enclosing_variant_name",    set.enclosing_variant_name},
                {"enclosing_selected",        variant_table.is_live(set)},
                {"selected",                  set.selected},
                {"variants",                  variants},
                {"unsupported_opinion_count", set.unsupported_opinion_count}
            }
        );
    }
    return make_json_content({
        {"scene_name",   sr->get_name()},
        {"variant_sets", variant_sets}
    }).dump();
}

auto Mcp_server::query_scene_settings(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const erhe::scene::Scene& scene          = sr->get_scene();
    const Scene_settings&     scene_settings = sr->get_scene_settings();
    // The codegen-serialized Scene_settings object, as ERHE_scene persists it.
    const json settings_json = json::parse(serialize(scene_settings, 0), nullptr, false);
    if (settings_json.is_discarded()) {
        json r = make_text_content("Scene_settings serialization did not parse");
        r["isError"] = true;
        return r.dump();
    }
    return make_json_content({
        {"scene_name",     sr->get_name()},
        {"ambient_light",  {scene.get_ambient_light().x, scene.get_ambient_light().y, scene.get_ambient_light().z, 0.0f}},
        {"enable_physics", sr->has_physics_world()},
        {"settings",       settings_json}
    }).dump();
}

auto Mcp_server::query_scene_lights(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    // Light slot / shadow map assignment as of the last rendered frame's
    // shadow pass of a view showing this scene (the first shadow node of the
    // scene that executed in that frame), under the active graphics preset's per light type
    // limits: shaded = got a light UBO slot (within *_shadow_light_count +
    // *_unshadowed_light_count of its type), shadow_mapped = also got a shadow
    // layer (within *_shadow_light_count). Shadow casters beyond the shadow
    // limit report cast_shadow true / shadow_mapped false; lights beyond the
    // unshadowed limit report shaded false.
    const erhe::scene_renderer::Light_projections*       light_projections = nullptr;
    const erhe::scene_renderer::Shadow_draw_statistics* draw_statistics   = nullptr;
    if (m_context.app_rendering != nullptr) {
        for (const std::shared_ptr<Shadow_render_node>& shadow_node : m_context.app_rendering->get_all_shadow_nodes()) {
            if (!shadow_node) {
                continue;
            }
            const std::shared_ptr<Scene_root> node_scene_root = shadow_node->get_scene_view().get_scene_root();
            if (node_scene_root.get() != sr) {
                continue;
            }
            const Shadow_frame_result* const result = shadow_node->get_frame_result(m_context.last_rendered_frame_index);
            if (result != nullptr) {
                light_projections = &result->light_projections;
                draw_statistics   = &result->draw_statistics;
                break;
            }
        }
    }
    // The draw-list shadow path's per-pass counts (entries drawn, entries
    // culled against the light frustum) of the same shadow pass.
    const auto add_draw_statistics = [](json& light_json, const std::vector<erhe::scene_renderer::Draw_statistics>& slots, const std::size_t slot) {
        if (slot >= slots.size()) {
            return;
        }
        light_json["shadow_draw_list_entry_count"]  = slots[slot].entry_count;
        light_json["shadow_draw_list_culled_count"] = slots[slot].culled_count;
    };
    // The passes the shadow map cache kept from an earlier frame: a 2D
    // layer (shadow_cached) or the kept faces of a cube (bit f = face f).
    const auto add_cached = [](json& light_json, const std::vector<uint8_t>& flags, const std::size_t slot, const char* key) {
        light_json[key] = (slot < flags.size()) ? flags[slot] : uint8_t{0};
    };
    // How often the cache's owner has drawn the light's passes (cumulative;
    // a count that moved between two queries was redrawn in between).
    const auto get_draw_count = [](const std::vector<uint32_t>& counts, const std::size_t index) -> uint32_t {
        return (index < counts.size()) ? counts[index] : uint32_t{0};
    };
    // Per cube face (+X -X +Y -Y +Z -Z) of a point light: entries drawn and
    // culled, and whether the face had no surviving caster and drew nothing
    // (doc/plans/culling.md phase 3); shadow_cube_skipped when all six did.
    const auto add_cube_face_statistics = [](json& light_json, const erhe::scene_renderer::Shadow_draw_statistics& statistics, const std::size_t cube) {
        if (((cube * 6) + 6) > statistics.point_cube_faces.size()) {
            return;
        }
        const uint8_t skipped_faces = (cube < statistics.point_cube_skipped_faces.size()) ? statistics.point_cube_skipped_faces[cube] : uint8_t{0};
        json faces = json::array();
        for (std::size_t face = 0; face < 6; ++face) {
            const erhe::scene_renderer::Draw_statistics& face_statistics = statistics.point_cube_faces[(cube * 6) + face];
            faces.push_back(json{
                {"entry_count",  face_statistics.entry_count},
                {"culled_count", face_statistics.culled_count},
                {"skipped",      ((skipped_faces >> face) & 1u) != 0}
            });
        }
        light_json["shadow_cube_faces"]   = faces;
        light_json["shadow_cube_skipped"] = (skipped_faces == 0x3fu);
    };

    json lights = json::array();
    for (const auto& ll : sr->get_scene().get_light_layers()) {
        for (const auto& light : ll->lights) {
            const char* type_str = (light->get_light_type() == erhe::scene::Light_type::directional) ? "directional"
                                 : (light->get_light_type() == erhe::scene::Light_type::point)       ? "point"
                                 : (light->get_light_type() == erhe::scene::Light_type::spot)         ? "spot"
                                 : "unknown";
            json light_json{
                {"name",        light->get_name()},
                {"id",          light->get_id()},
                {"node",        light->get_name()},
                {"type",        type_str},
                {"color",       {light->get_color().x, light->get_color().y, light->get_color().z}},
                {"intensity",   light->get_intensity()},
                {"range",       light->get_range()},
                {"cast_shadow", light->get_cast_shadow()},
                {"muted",       (light->get_flag_bits() & Editor_item_flags::light_muted) != 0},
                {"solo",        (light->get_flag_bits() & Editor_item_flags::light_solo) != 0}
            };
            const erhe::scene::Light_projection_transforms* transforms = (light_projections != nullptr)
                ? light_projections->get_light_projection_transforms_for_light_id(light->get_id())
                : nullptr;
            if (transforms != nullptr) {
                constexpr std::size_t no_index = std::numeric_limits<std::size_t>::max();
                light_json["shaded"]        = (transforms->index != no_index);
                light_json["shadow_mapped"] = transforms->is_shadow_mapped();
                // Whether the fit reused the light's caster-derived limits
                // (Shadow_fit_cache) in the frame these projections are from.
                if (transforms->index < light_projections->light_fit_reused.size()) {
                    light_json["shadow_fit_reused"] = (light_projections->light_fit_reused[transforms->index] != 0);
                }
                if (transforms->index < light_projections->light_fit_serials.size()) {
                    light_json["shadow_fit_serial"] = light_projections->light_fit_serials[transforms->index];
                }
                if (transforms->shadow_index != no_index) {
                    light_json["shadow_index"] = transforms->shadow_index;
                    if (draw_statistics != nullptr) {
                        add_draw_statistics(light_json, draw_statistics->shadow_map_2d, transforms->shadow_index);
                        add_cached(light_json, draw_statistics->shadow_map_2d_cached, transforms->shadow_index, "shadow_cached");
                        light_json["shadow_draw_count"] = get_draw_count(draw_statistics->shadow_map_2d_draw_counts, transforms->shadow_index);
                    }
                }
                if (transforms->point_shadow_index != no_index) {
                    light_json["point_shadow_index"] = transforms->point_shadow_index;
                    if (draw_statistics != nullptr) {
                        add_draw_statistics(light_json, draw_statistics->point_cubes, transforms->point_shadow_index);
                        add_cached(light_json, draw_statistics->point_cube_cached_faces, transforms->point_shadow_index, "shadow_cube_cached_faces");
                        json face_draw_counts = json::array();
                        for (std::size_t face = 0; face < 6; ++face) {
                            face_draw_counts.push_back(get_draw_count(draw_statistics->point_cube_face_draw_counts, (transforms->point_shadow_index * 6) + face));
                        }
                        light_json["shadow_cube_face_draw_counts"] = face_draw_counts;
                        add_cube_face_statistics(light_json, *draw_statistics, transforms->point_shadow_index);
                    }
                }
            } else if (light_projections != nullptr) {
                // Not in the light set: inactive, muted / not solo, or over the preset's light limits.
                light_json["shaded"]        = false;
                light_json["shadow_mapped"] = false;
            }
            lights.push_back(light_json);
        }
    }

    json result_json{{"lights", lights}};
    // Under GPU-generated shadow commands (doc/plans/culling.md phase 6) the
    // shadow entry / culled counts are the GPU count readback of this
    // earlier, retired frame.
    if ((draw_statistics != nullptr) && draw_statistics->gpu_counts_frame_index.has_value()) {
        result_json["shadow_draw_list_counts_frame_index"] = draw_statistics->gpu_counts_frame_index.value();
    }
    return make_json_content(result_json).dump();
}

auto Mcp_server::query_raycast(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    const json origin_json    = args.value("origin",    json::array());
    const json direction_json = args.value("direction", json::array());
    if ((origin_json.size() != 3) || (direction_json.size() != 3)) {
        json r = make_text_content("raycast needs origin [x, y, z] and direction [x, y, z]");
        r["isError"] = true;
        return r.dump();
    }
    const glm::vec3 ray_origin{
        origin_json.at(0).get<float>(),
        origin_json.at(1).get<float>(),
        origin_json.at(2).get<float>()
    };
    glm::vec3 ray_direction{
        direction_json.at(0).get<float>(),
        direction_json.at(1).get<float>(),
        direction_json.at(2).get<float>()
    };
    if (glm::length(ray_direction) == 0.0f) {
        json r = make_text_content("raycast direction must be non-zero");
        r["isError"] = true;
        return r.dump();
    }
    ray_direction = glm::normalize(ray_direction);

    // Same defaults as Scene_view::update_hover_with_raytrace(): the
    // pickable_static mask sees everything the interactive hover ray sees.
    erhe::raytrace::IScene& rt_scene = sr->get_raytrace_scene();
    rt_scene.commit();
    erhe::raytrace::Ray ray{
        .origin    = ray_origin,
        .t_near    = 0.0f,
        .direction = ray_direction,
        .time      = 0.0f,
        .t_far     = args.value("max_distance", 9999.0f),
        .mask      = get_integer(args, "mask", Raytrace_node_mask::pickable_static),
        .id        = 0,
        .flags     = 0
    };
    erhe::raytrace::Hit hit;
    rt_scene.intersect(ray, hit);

    if (hit.instance == nullptr) {
        return make_json_content({{"hit", false}}).dump();
    }

    auto* raytrace_primitive = static_cast<erhe::scene::Raytrace_primitive*>(hit.instance->get_user_data());
    if ((raytrace_primitive == nullptr) || (raytrace_primitive->mesh == nullptr)) {
        json r = make_text_content("raycast hit an instance without Raytrace_primitive user data");
        r["isError"] = true;
        return r.dump();
    }
    erhe::scene::Mesh* mesh = raytrace_primitive->mesh;
    const glm::vec3 position = ray.origin + ray.t_far * ray.direction;
    return make_json_content({
        {"hit",             true},
        {"mesh_name",       mesh->get_name()},
        {"mesh_id",         mesh->get_id()},
        {"node_name",       mesh->get_name()},
        {"node_id",         mesh->get_id()},
        {"primitive_index", raytrace_primitive->primitive_index},
        {"distance",        ray.t_far},
        {"position",        {position.x, position.y, position.z}},
        {"normal",          {hit.normal.x, hit.normal.y, hit.normal.z}}
    }).dump();
}

namespace {

// Closest point on triangle abc to p (Ericson, Real-Time Collision Detection 5.1.5).
auto closest_point_on_triangle(const glm::vec3 p, const glm::vec3 a, const glm::vec3 b, const glm::vec3 c) -> glm::vec3
{
    const glm::vec3 ab = b - a;
    const glm::vec3 ac = c - a;
    const glm::vec3 ap = p - a;
    const float d1 = glm::dot(ab, ap);
    const float d2 = glm::dot(ac, ap);
    if ((d1 <= 0.0f) && (d2 <= 0.0f)) {
        return a;
    }
    const glm::vec3 bp = p - b;
    const float d3 = glm::dot(ab, bp);
    const float d4 = glm::dot(ac, bp);
    if ((d3 >= 0.0f) && (d4 <= d3)) {
        return b;
    }
    const float vc = d1 * d4 - d3 * d2;
    if ((vc <= 0.0f) && (d1 >= 0.0f) && (d3 <= 0.0f)) {
        return a + (d1 / (d1 - d3)) * ab;
    }
    const glm::vec3 cp = p - c;
    const float d5 = glm::dot(ab, cp);
    const float d6 = glm::dot(ac, cp);
    if ((d6 >= 0.0f) && (d5 <= d6)) {
        return c;
    }
    const float vb = d5 * d2 - d1 * d6;
    if ((vb <= 0.0f) && (d2 >= 0.0f) && (d6 <= 0.0f)) {
        return a + (d2 / (d2 - d6)) * ac;
    }
    const float va = d3 * d6 - d5 * d4;
    if ((va <= 0.0f) && ((d4 - d3) >= 0.0f) && ((d5 - d6) >= 0.0f)) {
        return b + ((d4 - d3) / ((d4 - d3) + (d5 - d6))) * (c - b);
    }
    const float denom = 1.0f / (va + vb + vc);
    return a + ab * (vb * denom) + ac * (vc * denom);
}

} // anonymous namespace

// Batched geometry queries: placement scripts need MANY surface probes per
// object (a stripe run samples the hull every meter), so the API takes an
// array of queries and answers them in one request instead of one call each.
auto Mcp_server::query_geometry_batch(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }
    const json queries = args.value("queries", json::array());
    if (!queries.is_array() || queries.empty()) {
        json r = make_text_content("geometry_query needs a non-empty queries array");
        r["isError"] = true;
        return r.dump();
    }

    erhe::raytrace::IScene& rt_scene = sr->get_raytrace_scene();
    bool rt_committed = false;  // committed once, lazily, for the whole batch
    const auto& scene = sr->get_scene();

    json results = json::array();
    for (const json& q : queries) {
        const std::string type = q.value("type", "");
        if (type == "raycast") {
            const json origin_json    = q.value("origin",    json::array());
            const json direction_json = q.value("direction", json::array());
            if ((origin_json.size() != 3) || (direction_json.size() != 3)) {
                results.push_back({{"error", "raycast needs origin [x, y, z] and direction [x, y, z]"}});
                continue;
            }
            const glm::vec3 ray_origin{origin_json.at(0).get<float>(), origin_json.at(1).get<float>(), origin_json.at(2).get<float>()};
            glm::vec3 ray_direction{direction_json.at(0).get<float>(), direction_json.at(1).get<float>(), direction_json.at(2).get<float>()};
            if (glm::length(ray_direction) == 0.0f) {
                results.push_back({{"error", "raycast direction must be non-zero"}});
                continue;
            }
            ray_direction = glm::normalize(ray_direction);
            if (!rt_committed) {
                rt_scene.commit();
                rt_committed = true;
            }
            erhe::raytrace::Ray ray{
                .origin    = ray_origin,
                .t_near    = 0.0f,
                .direction = ray_direction,
                .time      = 0.0f,
                .t_far     = q.value("max_distance", 9999.0f),
                .mask      = get_integer(q, "mask", Raytrace_node_mask::pickable_static),
                .id        = 0,
                .flags     = 0
            };
            erhe::raytrace::Hit hit;
            rt_scene.intersect(ray, hit);
            if (hit.instance == nullptr) {
                results.push_back({{"hit", false}});
                continue;
            }
            auto* raytrace_primitive = static_cast<erhe::scene::Raytrace_primitive*>(hit.instance->get_user_data());
            if ((raytrace_primitive == nullptr) || (raytrace_primitive->mesh == nullptr)) {
                results.push_back({{"error", "raycast hit an instance without Raytrace_primitive user data"}});
                continue;
            }
            erhe::scene::Mesh* mesh = raytrace_primitive->mesh;
            const glm::vec3 position = ray.origin + ray.t_far * ray.direction;
            // The raytracer's hit normal is the unnormalized geometric
            // normal (triangle-area scaled); a placement API wants a unit
            // vector like the closest_point branch returns.
            glm::vec3 hit_normal = hit.normal;
            const float hit_normal_len = glm::length(hit_normal);
            if (hit_normal_len > 0.0f) {
                hit_normal /= hit_normal_len;
            }
            results.push_back({
                {"hit",       true},
                {"node_name", mesh->get_name()},
                {"node_id",   mesh->get_id()},
                {"mesh_name", mesh->get_name()},
                {"distance",  ray.t_far},
                {"position",  {position.x, position.y, position.z}},
                {"normal",    {hit_normal.x, hit_normal.y, hit_normal.z}}
            });
        } else if (type == "closest_point") {
            const json point_json = q.value("point", json::array());
            if (point_json.size() != 3) {
                results.push_back({{"error", "closest_point needs point [x, y, z]"}});
                continue;
            }
            const glm::vec3 p{point_json.at(0).get<float>(), point_json.at(1).get<float>(), point_json.at(2).get<float>()};
            const uint64_t    want_id   = get_integer(q, "node_id", static_cast<uint64_t>(0));
            const std::string want_name = q.value("node_name", "");

            float            best_d2 = std::numeric_limits<float>::max();
            glm::vec3        best_position{0.0f};
            glm::vec3        best_normal{0.0f};
            const erhe::scene::Node* best_node = nullptr;
            bool             mesh_seen = false;
            scene.for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
                if ((want_id != 0) && (node->get_id() != want_id)) {
                    return true;
                }
                if (!want_name.empty() && (node->get_name() != want_name)) {
                    return true;
                }
                const auto mesh = erhe::scene::get_mesh(node.get());
                if (!mesh) {
                    return true;
                }
                mesh_seen = true;
                const glm::mat4 world_from_node = node->world_from_node();
                for (const erhe::scene::Mesh_primitive& prim : mesh->get_primitives()) {
                    if (!prim.primitive || !prim.primitive->render_shape) {
                        continue;
                    }
                    const std::shared_ptr<erhe::geometry::Geometry> geometry = prim.primitive->render_shape->get_geometry();
                    if (!geometry) {
                        continue;
                    }
                    const GEO::Mesh& geo_mesh = geometry->get_mesh();
                    for (GEO::index_t facet : geo_mesh.facets) {
                        const GEO::index_t corner_count = geo_mesh.facets.nb_corners(facet);
                        if (corner_count < 3) {
                            continue;
                        }
                        const GEO::vec3f p0 = erhe::geometry::get_pointf(geo_mesh.vertices, geo_mesh.facets.vertex(facet, 0));
                        const glm::vec3 a = glm::vec3{world_from_node * glm::vec4{p0.x, p0.y, p0.z, 1.0f}};
                        for (GEO::index_t i = 1; (i + 1) < corner_count; ++i) {
                            const GEO::vec3f p1 = erhe::geometry::get_pointf(geo_mesh.vertices, geo_mesh.facets.vertex(facet, i));
                            const GEO::vec3f p2 = erhe::geometry::get_pointf(geo_mesh.vertices, geo_mesh.facets.vertex(facet, i + 1));
                            const glm::vec3 b = glm::vec3{world_from_node * glm::vec4{p1.x, p1.y, p1.z, 1.0f}};
                            const glm::vec3 c = glm::vec3{world_from_node * glm::vec4{p2.x, p2.y, p2.z, 1.0f}};
                            const glm::vec3 candidate = closest_point_on_triangle(p, a, b, c);
                            const glm::vec3 offset = candidate - p;
                            const float d2 = glm::dot(offset, offset);
                            if (d2 < best_d2) {
                                best_d2       = d2;
                                best_position = candidate;
                                best_normal   = glm::cross(b - a, c - a);
                                best_node     = node.get();
                            }
                        }
                    }
                }
                return true;
            });
            if (best_node == nullptr) {
                results.push_back({
                    {"found", false},
                    {"error", mesh_seen ? "matched mesh has no triangles" : "no matching mesh node"}
                });
                continue;
            }
            const float normal_len = glm::length(best_normal);
            if (normal_len > 0.0f) {
                best_normal /= normal_len;
            }
            results.push_back({
                {"found",     true},
                {"node_name", best_node->get_name()},
                {"node_id",   best_node->get_id()},
                {"position",  {best_position.x, best_position.y, best_position.z}},
                {"normal",    {best_normal.x, best_normal.y, best_normal.z}},
                {"distance",  std::sqrt(best_d2)}
            });
        } else {
            results.push_back({{"error", "unknown query type: '" + type + "' (raycast | closest_point)"}});
        }
    }
    return make_json_content({{"results", results}}).dump();
}

auto Mcp_server::query_shadow_fit_debug(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.app_rendering == nullptr) {
        json r = make_text_content("App_rendering not available");
        r["isError"] = true;
        return r.dump();
    }

    const std::vector<std::shared_ptr<Shadow_render_node>>& shadow_nodes = m_context.app_rendering->get_all_shadow_nodes();
    json nodes = json::array();
    for (std::size_t i = 0; i < shadow_nodes.size(); ++i) {
        const std::shared_ptr<Shadow_render_node>& node = shadow_nodes[i];
        if (!node) {
            continue;
        }
        // The fit of the last rendered frame; a node that did not execute
        // in it reports rendered_last_frame false.
        const Shadow_frame_result* const result = node->get_frame_result(m_context.last_rendered_frame_index);
        json node_json = (result != nullptr) ? dump_shadow_fit_debug(result->light_projections) : json::object();
        node_json["shadow_node_index"]   = i;
        node_json["rendered_last_frame"] = (result != nullptr);
        nodes.push_back(node_json);
    }

    return make_json_content({{"shadow_nodes", nodes}}).dump();
}

auto Mcp_server::query_scene_materials(const json& args) -> std::string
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
        return make_json_content({{"materials", json::array()}}).dump();
    }

    json materials = json::array();
    const auto& mat_list = library->get_all<erhe::primitive::Material>();
    for (const auto& mat : mat_list) {
        materials.push_back({
            {"name",       mat->get_name()},
            {"id",         mat->get_id()},
            {"base_color", {mat->get_base_color().x, mat->get_base_color().y, mat->get_base_color().z}},
            {"metallic",   mat->get_metallic()},
            {"roughness",  mat->get_roughness().x},
            {"emissive",   {mat->get_emissive().x, mat->get_emissive().y, mat->get_emissive().z}}
        });
    }

    return make_json_content({{"materials", materials}}).dump();
}

auto Mcp_server::query_server_info(const json& args) -> std::string
{
    static_cast<void>(args);
#if defined(ERHE_PROFILE_LIBRARY_TRACY) && defined(TRACY_ENABLE)
    const bool tracy_connected = TracyIsConnected;
#else
    const bool tracy_connected = false;
#endif
    const Manual& manual = m_context.app_windows->get_manual();
    return make_json_content({
        {"name",            "erhe-editor"},
        {"version",         "0.2.0"},
        {"pid",             get_process_id()},
        {"build",           c_mcp_build_timestamp},
        {"port",            m_port},
        {"tracy_connected", tracy_connected},
        {"manual",          {
            {"is_there",   manual.is_there()},
            {"url",        manual.get_url()},
            {"open_count", manual.get_open_count()}
        }}
    }).dump();
}

auto Mcp_server::action_set_window_visibility(const json& args) -> std::string
{
    // Show / hide an editor ImGui window by its title. Windows do per-frame
    // work only while visible (e.g. the Inventory window resolves pending
    // slot asset references in imgui()), so headless verification needs a
    // way to open windows the procedural default layout leaves closed.
    if (m_context.imgui_windows == nullptr) {
        json r = make_text_content("ImGui windows not available");
        r["isError"] = true;
        return r.dump();
    }
    const std::string title   = args.value("title", "");
    const bool        visible = args.value("visible", true);
    const bool        focus   = args.value("focus", false);
    for (erhe::imgui::Imgui_window* window : m_context.imgui_windows->get_windows()) {
        if ((window != nullptr) && (window->get_title() == title)) {
            if (visible) {
                if (focus) {
                    // Also selects the window's dock tab and brings it to the
                    // front - a merely visible window can sit behind another
                    // tab of the same dock node, invisible in screenshots.
                    window->request_window_focus();
                } else {
                    window->show_window();
                }
            } else {
                window->hide_window();
            }
            return make_json_content({
                {"title",   title},
                {"visible", visible},
                {"focus",   focus}
            }).dump();
        }
    }
    json titles = json::array();
    for (erhe::imgui::Imgui_window* window : m_context.imgui_windows->get_windows()) {
        if (window != nullptr) {
            titles.push_back(window->get_title());
        }
    }
    json r = make_json_content({
        {"error",  "Window not found: " + title},
        {"titles", titles}
    });
    r["isError"] = true;
    return r.dump();
}

auto Mcp_server::action_set_window_layout(const json& args) -> std::string
{
    const std::shared_ptr<erhe::imgui::Window_imgui_host> host =
        (m_context.imgui_windows != nullptr) ? m_context.imgui_windows->get_window_imgui_host() : std::shared_ptr<erhe::imgui::Window_imgui_host>{};
    if (!host) {
        return make_error_content("set_window_layout: the editor has no window host");
    }
    if (!args.contains("placements") || !args["placements"].is_array() || args["placements"].empty()) {
        return make_error_content("set_window_layout: placements must be a non-empty array");
    }
    std::vector<Dock_placement> placements;
    for (const json& entry : args["placements"]) {
        if (!entry.is_object() || !entry.contains("window") || !entry["window"].is_string()) {
            return make_error_content("set_window_layout: every placement is an object with a window title");
        }
        Dock_placement placement{};
        placement.window = entry["window"].get<std::string>();
        if (entry.contains("target")) {
            if (!entry["target"].is_string()) {
                return make_error_content("set_window_layout: target must be a window title");
            }
            placement.target = entry["target"].get<std::string>();
        }
        if (entry.contains("direction")) {
            if (!entry["direction"].is_string() || !from_string(entry["direction"].get<std::string>(), placement.direction)) {
                return make_error_content("set_window_layout: direction must be one of none, left, right, up, down");
            }
        }
        if (entry.contains("fraction")) {
            if (!entry["fraction"].is_number() || (entry["fraction"].get<float>() <= 0.0f) || (entry["fraction"].get<float>() >= 1.0f)) {
                return make_error_content("set_window_layout: fraction must be a number between 0 and 1");
            }
            placement.fraction = entry["fraction"].get<float>();
        }
        if ((placement.direction != Dock_direction::none) && (placement.fraction <= 0.0f)) {
            return make_error_content("set_window_layout: a placement with a direction needs a fraction");
        }
        placements.push_back(std::move(placement));
    }
    const std::vector<std::string> unknown = apply_window_layout(*host, m_context, std::move(placements));
    if (!unknown.empty()) {
        json titles = json::array();
        for (erhe::imgui::Imgui_window* window : m_context.imgui_windows->get_windows()) {
            if (window != nullptr) {
                titles.push_back(window->get_title());
            }
        }
        json r = make_json_content({{"error", "set_window_layout: no window with these titles"}, {"unknown", unknown}, {"titles", titles}});
        r["isError"] = true;
        return r.dump();
    }
    return make_json_content({{"placements", args["placements"].size()}}).dump();
}

namespace {

[[nodiscard]] auto texture_channel_name(const erhe::primitive::Texture_channel channel) -> const char*
{
    switch (channel) {
        case erhe::primitive::Texture_channel::r: return "r";
        case erhe::primitive::Texture_channel::g: return "g";
        case erhe::primitive::Texture_channel::b: return "b";
        case erhe::primitive::Texture_channel::a: return "a";
        default:                                  return "none";
    }
}

} // anonymous namespace

auto Mcp_server::query_material_details(const json& args) -> std::string
{
    const std::string scene_name    = args.value("scene_name", "");
    const std::string material_name = args.value("material_name", "");
    auto* sr = find_scene(scene_name);
    if (!sr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    auto library = sr->get_content_library();
    if (!library) {
        json r = make_text_content("No materials in scene: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    const auto& mat_list = library->get_all<erhe::primitive::Material>();
    for (const auto& mat : mat_list) {
        if (mat->get_name() == material_name) {
            const erhe::primitive::Material_values d = mat->get_values();
            const erhe::primitive::Material_data&  samplers_data = mat->get_data();
            auto sampler_to_json = [](const erhe::primitive::Material_texture_sampler& s) -> json {
                json entry = {
                    {"texgen_mode", s.texgen_mode},
                    {"rotation",    s.rotation},
                    {"offset",      {s.offset.x, s.offset.y}},
                    {"scale",       {s.scale.x,  s.scale.y}}
                };
                // The slot holds a single texture_reference; report it as
                // texture_id/name when it is a plain Texture and as
                // graph_texture_id/name when it is a Graph_texture asset
                // (the material -> graph back-reference).
                const erhe::graphics::Texture* texture       = dynamic_cast<const erhe::graphics::Texture*>(s.texture_reference.get());
                const Graph_texture*           graph_texture = dynamic_cast<const Graph_texture*>          (s.texture_reference.get());
                if (texture != nullptr) {
                    entry["texture_id"]   = texture->get_id();
                    entry["texture_name"] = texture->get_name();
                } else {
                    entry["texture_id"]   = nullptr;
                    entry["texture_name"] = nullptr;
                }
                if (graph_texture != nullptr) {
                    entry["graph_texture_id"]   = graph_texture->get_id();
                    entry["graph_texture_name"] = graph_texture->get_name();
                } else {
                    entry["graph_texture_id"]   = nullptr;
                    entry["graph_texture_name"] = nullptr;
                }
                entry["mipmap_mode"] = erhe::graphics::c_str(s.sampler.mipmap_mode);
                // The texture the reference resolves to now (a Graph_texture: its current bake).
                const erhe::graphics::Texture* resolved = s.texture_reference ? s.texture_reference->get_referenced_texture() : nullptr;
                if (resolved != nullptr) {
                    entry["texture_format"] = erhe::dataformat::c_str(resolved->get_pixelformat());
                } else {
                    entry["texture_format"] = nullptr;
                }
                return entry;
            };
            json result = {
                {"name",                       mat->get_name()},
                {"id",                         mat->get_id()},
                {"base_color",                 {d.base_color.x, d.base_color.y, d.base_color.z}},
                {"opacity",                    d.opacity},
                {"roughness",                  {d.roughness.x, d.roughness.y}},
                {"metallic",                   d.metallic},
                {"reflectance",                d.reflectance},
                {"emissive",                   {d.emissive.x, d.emissive.y, d.emissive.z}},
                {"ior",                        d.ior},
                {"transmission",               d.transmission},
                {"normal_texture_scale",       d.normal_texture_scale},
                {"normalmap_encoding",         erhe::primitive::c_str(d.normalmap_encoding)},
                {"metallic_channel",           texture_channel_name(d.metallic_channel)},
                {"roughness_channel",          texture_channel_name(d.roughness_channel)},
                {"occlusion_channel",          texture_channel_name(d.occlusion_channel)},
                {"occlusion_texture_strength", d.occlusion_texture_strength},
                {"occlusion_direct_strength",  d.occlusion_direct_strength},
                {"bxdf_model",
                    (d.bxdf_model == erhe::primitive::Bxdf_model::unlit)                    ? "unlit" :
                    (d.bxdf_model == erhe::primitive::Bxdf_model::anisotropic_brdf)         ? "anisotropic_brdf" :
                    (d.bxdf_model == erhe::primitive::Bxdf_model::anisotropic_slope)        ? "anisotropic_slope" :
                    (d.bxdf_model == erhe::primitive::Bxdf_model::anisotropic_engine_ready) ? "anisotropic_engine_ready" :
                    (d.bxdf_model == erhe::primitive::Bxdf_model::leaf)                     ? "leaf" :
                                                                                              "isotropic_brdf"},
                {"double_sided",               d.double_sided},
                {"back_base_color",            {d.back_base_color.x, d.back_base_color.y, d.back_base_color.z}},
                {"back_roughness",             d.back_roughness},
                {"back_reflectance",           d.back_reflectance},
                {"diffuse_transmission",       d.diffuse_transmission},
                {"diffuse_transmission_color", {d.diffuse_transmission_color.x, d.diffuse_transmission_color.y, d.diffuse_transmission_color.z}},
                {"thickness",                  d.thickness},
                {"use_circular_brushed_metal", d.use_circular_brushed_metal},
                {"use_aniso_control",          d.use_aniso_control},
                {"blending_mode",
                    (d.blending_mode == erhe::primitive::Material_blending_mode::alpha_blend) ? "alpha_blend" :
                    (d.blending_mode == erhe::primitive::Material_blending_mode::multiply)    ? "multiply" :
                    (d.blending_mode == erhe::primitive::Material_blending_mode::add)         ? "add" :
                    (d.blending_mode == erhe::primitive::Material_blending_mode::subtract)    ? "subtract" :
                    (d.blending_mode == erhe::primitive::Material_blending_mode::screen_door) ? "screen_door" :
                    (d.blending_mode == erhe::primitive::Material_blending_mode::alpha_test)  ? "alpha_test" :
                                                                                                "opaque"},
                {"alpha_cutoff",               d.alpha_cutoff},
                {"detail_blend",                  d.detail_blend},
                {"detail_blend_weight_channel",   texture_channel_name(d.detail_blend_weight_channel)},
                {"detail_blend_height_channel",   texture_channel_name(d.detail_blend_height_channel)},
                {"detail_blend_height_influence", d.detail_blend_height_influence},
                {"detail_blend_transition_width", d.detail_blend_transition_width},
                {"detail_blend_noise_amount",     d.detail_blend_noise_amount},
                {"detail_blend_noise_scale",      d.detail_blend_noise_scale},
                {"detail_blend_noise_space",      (d.detail_blend_noise_space == erhe::primitive::Detail_blend_noise_space::world) ? "world" : "node"},
                {"texture_samplers", {
                    {"base_color",         sampler_to_json(samplers_data.texture_samplers.base_color)},
                    {"metallic_roughness", sampler_to_json(samplers_data.texture_samplers.metallic_roughness)},
                    {"normal",             sampler_to_json(samplers_data.texture_samplers.normal)},
                    {"occlusion",          sampler_to_json(samplers_data.texture_samplers.occlusion)},
                    {"emissive",           sampler_to_json(samplers_data.texture_samplers.emissive)},
                    {"detail_blend",       sampler_to_json(samplers_data.texture_samplers.detail_blend)}
                }}
            };
            return make_json_content(result).dump();
        }
    }

    json r = make_text_content("Material not found: " + material_name);
    r["isError"] = true;
    return r.dump();
}

auto Mcp_server::query_scene_textures(const json& args) -> std::string
{
    const std::string scene_name = args.value("scene_name", "");
    auto* sr = find_scene(scene_name);
    if (sr == nullptr) {
        json r = make_text_content("Scene not found: " + scene_name);
        r["isError"] = true;
        return r.dump();
    }

    auto library = sr->get_content_library();
    if (!library) {
        return make_json_content({{"textures", json::array()}}).dump();
    }

    json textures = json::array();
    const auto& tex_list = library->get_all<erhe::graphics::Texture>();
    for (const auto& tex : tex_list) {
        const std::shared_ptr<erhe::Hierarchy> parent = tex->get_parent().lock();
        textures.push_back({
            {"name",      tex->get_name()},
            {"id",        tex->get_id()},
            {"width",     tex->get_width()},
            {"height",    tex->get_height()},
            {"format",    erhe::dataformat::c_str(tex->get_pixelformat())},
            {"parent",    parent ? json(parent->get_name()) : json(nullptr)},
            {"parent_id", parent ? json(parent->get_id()) : json(nullptr)}
        });
    }

    return make_json_content({{"textures", textures}}).dump();
}

namespace {

// Where a brush's prim sits, as `get_scene_brushes` reports it: the '/'-joined
// names below the `Brushes` kind scope when the brush is under that scope
// (empty for one directly under it), and otherwise the holding prim's own item
// path - the same path `ERHE_scene` `library_folders` names a resource's
// holder by (doc/editor/content_library_folders.md D5). A resource may sit under any
// prim (doc/erhe/usd_compatibility_design.md U4), which is why the second form is
// needed at all.
[[nodiscard]] auto brush_folder_path(const Brush& brush, const erhe::Hierarchy* brushes_scope) -> std::string
{
    const std::shared_ptr<erhe::Hierarchy> parent = brush.get_parent().lock();
    if (!parent) {
        return std::string{};
    }
    if ((brushes_scope == nullptr) || !parent->is_ancestor(brushes_scope)) {
        return (parent.get() == brushes_scope) ? std::string{} : parent->get_path();
    }
    std::string                      path;
    const erhe::Hierarchy*           prim = parent.get();
    std::vector<std::string>         names;
    while ((prim != nullptr) && (prim != brushes_scope)) {
        names.push_back(prim->get_name());
        prim = prim->get_parent().lock().get();
    }
    for (std::vector<std::string>::const_reverse_iterator i = names.rbegin(), end = names.rend(); i != end; ++i) {
        if (!path.empty()) {
            path += '/';
        }
        path += *i;
    }
    return path;
}

} // anonymous namespace

auto Mcp_server::query_scene_brushes(const json& args) -> std::string
{
    // Resolve the scene by name, or by id when scene_id is given (lets callers
    // disambiguate two scenes that share a name, e.g. an original and a loaded
    // copy).
    Scene_root* sr = nullptr;
    if (args.contains("scene_id") && m_context.app_scenes) {
        const uint64_t scene_id = get_integer(args, "scene_id", uint64_t{0});
        for (const std::shared_ptr<Scene_root>& candidate : m_context.app_scenes->get_scene_roots()) {
            if (candidate->get_scene().get_id() == scene_id) {
                sr = candidate.get();
                break;
            }
        }
    } else {
        const std::string scene_name = args.value("scene_name", "");
        sr = find_scene(scene_name);
    }
    if (!sr) {
        json r = make_text_content("Scene not found");
        r["isError"] = true;
        return r.dump();
    }

    auto library = sr->get_content_library();
    if (!library) {
        return make_json_content({{"brushes", json::array()}}).dump();
    }

    // Every brush the library owns, wherever its prim sits: a resource is a
    // prim of the tree and needs not be under its kind scope
    // (doc/erhe/usd_compatibility_design.md U4), so the index - not a walk of the
    // `Brushes` scope - is what lists them.
    const std::shared_ptr<erhe::Scope> brushes_scope = library->find_scope(editor::Editor_item_types::brush);
    json brushes = json::array();
    for (const std::shared_ptr<Brush>& brush : library->get_all<Brush>()) {
        if (!brush) {
            continue;
        }
        // Tier 2 (doc/editor/brushes.md G3): the query asks for
        // the geometry and returns at once, reporting the state it found. The
        // counts come from the geometry only while the brush is `ready`, so
        // listing a palette never waits for 104 geometries to be built; a
        // caller that needs the counts polls until `geometry_state` is `ready`.
        static_cast<void>(brush->request_geometry());
        const Brush_geometry_state                      state    = brush->get_geometry_state();
        const std::shared_ptr<erhe::geometry::Geometry> geometry = brush->get_geometry_if_ready();
        const std::shared_ptr<erhe::primitive::Material>& material = brush->get_material();
        brushes.push_back({
            {"name",           brush->get_name()},
            {"id",             brush->get_id()},
            {"folder_path",    brush_folder_path(*brush.get(), brushes_scope.get())},
            {"geometry_state", std::string{to_string(state)}},
            {"vertex_count",   geometry ? json(geometry->get_mesh().vertices.nb()) : json(nullptr)},
            {"facet_count",    geometry ? json(geometry->get_mesh().facets.nb())   : json(nullptr)},
            {"material",       material ? json(material->get_name()) : json(nullptr)},
            {"density",        brush->get_density()},
            {"normal_style",   normal_style_name(brush->get_normal_style())}
        });
    }

    return make_json_content({{"brushes", brushes}}).dump();
}

namespace {

// The brushes a `request_brush_geometry` / `get_brush_geometry_states` call
// names: every brush of the scene's palette when no name list is given, and
// otherwise the named ones, in the order they were named.
void collect_named_brushes(
    const Content_library&               library,
    const json&                          args,
    std::vector<std::shared_ptr<Brush>>& brushes,
    std::vector<std::string>&            missing
)
{
    const std::vector<std::shared_ptr<Brush>>& all = library.get_all<Brush>();
    if (!args.contains("brush_names") || !args.at("brush_names").is_array() || args.at("brush_names").empty()) {
        for (const std::shared_ptr<Brush>& brush : all) {
            if (brush) {
                brushes.push_back(brush);
            }
        }
        return;
    }
    for (const json& entry : args.at("brush_names")) {
        if (!entry.is_string()) {
            continue;
        }
        const std::string name = entry.get<std::string>();
        bool              found = false;
        for (const std::shared_ptr<Brush>& brush : all) {
            if (brush && (brush->get_name() == name)) {
                brushes.push_back(brush);
                found = true;
                break;
            }
        }
        if (!found) {
            missing.push_back(name);
        }
    }
}

// The per-state counts plus the per-brush states, which is all a tier 2 caller
// (or a test driving the preparation queue) needs. Reading a state never
// prepares a geometry.
[[nodiscard]] auto make_brush_geometry_state_reply(
    const std::vector<std::shared_ptr<Brush>>& brushes,
    const std::vector<std::string>&            missing
) -> std::string
{
    json counts = json::object();
    json states = json::array();
    for (const Brush_geometry_state state : {
        Brush_geometry_state::unprepared,
        Brush_geometry_state::queued,
        Brush_geometry_state::preparing,
        Brush_geometry_state::ready,
        Brush_geometry_state::failed
    }) {
        counts[std::string{to_string(state)}] = 0;
    }
    for (const std::shared_ptr<Brush>& brush : brushes) {
        const std::string state_name{to_string(brush->get_geometry_state())};
        counts[state_name] = counts[state_name].get<int>() + 1;
        states.push_back({{"name", brush->get_name()}, {"state", state_name}});
    }
    json reply{
        {"brush_count", brushes.size()},
        {"counts",      counts},
        {"states",      states}
    };
    if (!missing.empty()) {
        reply["not_found"] = missing;
    }
    return make_json_content(reply).dump();
}

} // anonymous namespace

auto Mcp_server::query_brush_geometry_states(const json& args) -> std::string
{
    Scene_root* sr = find_scene(args.value("scene_name", ""));
    if (sr == nullptr) {
        json r = make_text_content("Scene not found");
        r["isError"] = true;
        return r.dump();
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_brush_geometry_state_reply({}, {});
    }
    std::vector<std::shared_ptr<Brush>> brushes;
    std::vector<std::string>            missing;
    collect_named_brushes(*library.get(), args, brushes, missing);
    return make_brush_geometry_state_reply(brushes, missing);
}

auto Mcp_server::action_request_brush_geometry(const json& args) -> std::string
{
    Scene_root* sr = find_scene(args.value("scene_name", ""));
    if (sr == nullptr) {
        json r = make_text_content("Scene not found");
        r["isError"] = true;
        return r.dump();
    }
    const std::shared_ptr<Content_library> library = sr->get_content_library();
    if (!library) {
        return make_brush_geometry_state_reply({}, {});
    }
    std::vector<std::shared_ptr<Brush>> brushes;
    std::vector<std::string>            missing;
    collect_named_brushes(*library.get(), args, brushes, missing);
    // Tier 2 (doc/editor/brushes.md G3): each call returns at
    // once, having put the brushes in the preparation queue.
    for (const std::shared_ptr<Brush>& brush : brushes) {
        static_cast<void>(brush->request_geometry());
    }
    return make_brush_geometry_state_reply(brushes, missing);
}

auto Mcp_server::query_selection(const json& args) -> std::string
{
    static_cast<void>(args);

    if (!m_context.selection) {
        return make_json_content({{"items", json::array()}}).dump();
    }

    json items = json::array();
    for (const auto& item : m_context.selection->get_selected_items()) {
        json entry = {
            {"name",      item->get_name()},
            {"type",      std::string{item->get_type_name()}},
            {"id",        item->get_id()}
        };
        // Report which scene each item belongs to: hosting for scene
        // content, the manager's defining-container record for asset types
        // (not hosted since R5.6). scene_name is absent only for items with
        // no scene home (shared prefab template resources, loaded
        // containers' assets, items outside any library).
        Scene_root* item_scene_root = dynamic_cast<Scene_root*>(item->get_item_host());
        if ((item_scene_root == nullptr) && (m_context.asset_manager != nullptr)) {
            item_scene_root = m_context.asset_manager->get_defining_scene_root(*item).get();
        }
        if (item_scene_root != nullptr) {
            entry["scene_name"] = item_scene_root->get_name();
        }
        items.push_back(entry);
    }

    json result = {{"items", items}};

    // The active item is the reference item of the selection and can be
    // outside it, so it is reported separately with its own selected flag
    // (doc/editor/active_item.md D8).
    const std::shared_ptr<erhe::Item_base> active_item = m_context.selection->get_active_item();
    if (active_item) {
        json entry = {
            {"name",     active_item->get_name()},
            {"type",     std::string{active_item->get_type_name()}},
            {"id",       active_item->get_id()},
            {"selected", m_context.selection->is_in_selection(active_item)}
        };
        Scene_root* active_item_scene_root = dynamic_cast<Scene_root*>(active_item->get_item_host());
        if ((active_item_scene_root == nullptr) && (m_context.asset_manager != nullptr)) {
            active_item_scene_root = m_context.asset_manager->get_defining_scene_root(*active_item).get();
        }
        if (active_item_scene_root != nullptr) {
            entry["scene_name"] = active_item_scene_root->get_name();
        }
        result["active_item"] = entry;
    }

    const std::shared_ptr<Scene_root> active_scene_root = m_context.selection->get_active_scene_root();
    if (active_scene_root) {
        result["active_scene"] = active_scene_root->get_name();
    }
    if (m_context.transform_tool != nullptr) {
        result["transform_reference_mode"] = transform_reference_mode_lc(m_context.transform_tool->shared.settings.reference_mode);
    }
    if (m_context.mesh_component_selection != nullptr) {
        result["mesh_component_mode"] = mesh_component_mode_lc(m_context.mesh_component_selection->get_mode());
    }
    if (m_context.editor_settings != nullptr) {
        result["transform_mode"] = std::string{::to_string(get_component_transform_mode(m_context))};
    }
    return make_json_content(result).dump();
}

auto Mcp_server::query_undo_redo_stack(const json& args) -> std::string
{
    static_cast<void>(args);

    if (!m_context.operation_stack) {
        return make_json_content({{"undo", json::array()}, {"redo", json::array()}, {"can_undo", false}, {"can_redo", false}}).dump();
    }

    auto make_stack = [](const std::vector<std::shared_ptr<Operation>>& ops) -> json {
        json arr = json::array();
        for (const auto& op : ops) {
            json entry = {{"description", op->describe()}};
            if (op->has_error()) {
                entry["error"] = op->get_error();
            }
            arr.push_back(entry);
        }
        return arr;
    };

    return make_json_content({
        {"undo",     make_stack(m_context.operation_stack->get_undo_stack())},
        {"redo",     make_stack(m_context.operation_stack->get_redo_stack())},
        {"can_undo", m_context.operation_stack->can_undo()},
        {"can_redo", m_context.operation_stack->can_redo()}
    }).dump();
}

// Edit > Undo / Edit > Redo. Both run on the main thread (MCP handlers are
// dispatched from process_queued_requests), which is where Operation_stack
// requires them. Operations that are still QUEUED have not been recorded
// yet and are not undone by this - settle first (get_async_status).
auto Mcp_server::action_undo(const json& args) -> std::string
{
    return undo_or_redo(args, true);
}

auto Mcp_server::action_redo(const json& args) -> std::string
{
    return undo_or_redo(args, false);
}

auto Mcp_server::undo_or_redo(const json& args, const bool undo) -> std::string
{
    if (!m_context.operation_stack) {
        json r = make_text_content("Operation stack not available");
        r["isError"] = true;
        return r.dump();
    }
    if (const char* const reason = m_context.operation_stack->get_undo_block_reason(); reason != nullptr) {
        json r = make_text_content(std::string{undo ? "Undo" : "Redo"} + " refused: " + reason);
        r["isError"] = true;
        return r.dump();
    }
    if (const std::string refusal = m_context.operation_stack->get_play_refusal(undo ? "Undo" : "Redo"); !refusal.empty()) {
        json r = make_text_content(refusal);
        r["isError"] = true;
        return r.dump();
    }
    const std::size_t count = get_integer(args, "count", std::size_t{1}, std::size_t{1});
    json performed = json::array();
    for (std::size_t i = 0; i < count; ++i) {
        const std::vector<std::shared_ptr<Operation>>& source =
            undo ? m_context.operation_stack->get_undo_stack() : m_context.operation_stack->get_redo_stack();
        if (source.empty()) {
            break;
        }
        const std::string refusal = undo ? source.back()->get_undo_refusal(m_context) : source.back()->get_redo_refusal(m_context);
        if (!refusal.empty()) {
            return make_error_content(fmt::format("{} of '{}' refused after {} steps: {}", undo ? "Undo" : "Redo", source.back()->describe(), performed.size(), refusal));
        }
        const std::shared_ptr<Operation> operation = source.back();
        if (undo) {
            m_context.operation_stack->undo();
        } else {
            m_context.operation_stack->redo();
        }
        if (operation->is_refused()) {
            return make_error_content(fmt::format("{} of '{}' refused after {} steps: {}", undo ? "Undo" : "Redo", operation->describe(), performed.size(), operation->get_error()));
        }
        performed.push_back(operation->describe());
    }
    return make_json_content({
        {"requested", count},
        {"performed", performed},
        {"can_undo",  m_context.operation_stack->can_undo()},
        {"can_redo",  m_context.operation_stack->can_redo()}
    }).dump();
}

auto Mcp_server::action_clear_undo_history(const json& args) -> std::string
{
    static_cast<void>(args);

    if (!m_context.operation_stack) {
        json r = make_text_content("Operation stack not available");
        r["isError"] = true;
        return r.dump();
    }
    const std::size_t dropped =
        m_context.operation_stack->get_undo_stack().size() +
        m_context.operation_stack->get_redo_stack().size();
    m_context.operation_stack->clear_history();
    return make_json_content({
        {"cleared",       true},
        {"dropped_count", dropped}
    }).dump();
}

namespace {

// Per owner of background work: {queued, running, ready}, keyed by the owner's name.
[[nodiscard]] auto make_background_work_json(const Executor_status& executor_status) -> json
{
    std::vector<Background_work_report> reports;
    executor_status.get_background_work(reports);
    json result = json::object();
    for (const Background_work_report& report : reports) {
        result[report.name] = {
            {"queued",  report.counts.queued},
            {"running", report.counts.running},
            {"ready",   report.counts.ready}
        };
    }
    return result;
}

} // anonymous namespace

auto Mcp_server::query_async_status(const json& args) -> std::string
{
    static_cast<void>(args);

    // queued_operations / pending_scene_commits: async workers decrement
    // pending/running the moment they have QUEUED their operation or scene
    // commit; the scene only changes when the main thread executes it
    // (Operation_stack::update / Scene_commit_queue::flush). held_operations
    // wait for the end of every play, so they do not keep idle false. asset_loads
    // counts asset load tasks in flight, which change the scene when they
    // publish. raymarch_variants counts the SDF raymarch pipeline variants a
    // draw requested (doc/editor/geometry_nodes.md "Viewport preview"); texture_programs counts the
    // texture graph programs being compiled (doc/editor/texture_graph.md "Program compilation") and
    // texture_iteration_runs the iteration zones whose run continues ("Iteration"); texture_bakes the graphs no window shows whose
    // bake runs (doc/editor/graph_texture.md "Residency"); texture_encodes the graphs whose compressed bakes are being
    // encoded ("Encode jobs"). An in-flight lightmap prepare
    // holds pending for its whole flight and is detailed in the
    // lightmap_prepare sub-object. The terms are reported individually
    // for diagnosis; "idle" is the verdict, and it comes from the single
    // predicate App_context::is_idle(), over the one that the editor itself
    // gates on, so the tool and the editor cannot drift apart.
    json result = {
        {"pending",               m_context.pending_async_ops.load()},
        {"running",               m_context.running_async_ops.load()},
        {"queued_operations",     (m_context.operation_stack    != nullptr) ? m_context.operation_stack->get_queued_count()     : 0u},
        {"held_operations",       (m_context.operation_stack    != nullptr) ? m_context.operation_stack->get_held_count()       : 0u},
        {"pending_scene_commits", (m_context.scene_commit_queue != nullptr) ? m_context.scene_commit_queue->get_pending_count() : 0u},
        {"asset_loads",           (m_context.asset_manager      != nullptr) ? m_context.asset_manager->get_load_task_count()    : 0u},
        {"raymarch_variants",     (m_context.sdf_raymarch_renderer != nullptr) ? m_context.sdf_raymarch_renderer->get_pending_variant_count() : 0u},
        {"texture_programs",      (m_context.texture_graph_baker   != nullptr) ? m_context.texture_graph_baker->get_pending_program_count()  : 0u},
        {"texture_iteration_runs", (m_context.texture_graph_baker  != nullptr) ? m_context.texture_graph_baker->get_iteration_run_count()    : 0u},
        {"texture_bakes",         (m_context.texture_graph_baker   != nullptr) ? m_context.texture_graph_baker->get_bake_run_count()         : 0u},
        {"texture_encodes",       (m_context.texture_graph_baker   != nullptr) ? m_context.texture_graph_baker->get_encode_graph_count()     : 0u},
        {"idle",                  m_context.is_idle()}
    };
    // Background work is reported per owner and has a verdict of its own; it is not part of idle.
    if (m_context.executor_status != nullptr) {
        result["background"]      = make_background_work_json(*m_context.executor_status);
        result["background_idle"] = m_context.executor_status->is_background_idle();
    }
    // Recent failed loads, kept after their tasks are reaped.
    json failed_loads = json::array();
    if (m_context.asset_manager != nullptr) {
        for (const Asset_load_failure& failure : m_context.asset_manager->get_failed_loads()) {
            failed_loads.push_back({{"path", erhe::file::to_string(failure.path)}, {"error", failure.error}});
        }
    }
    result["failed_loads"] = std::move(failed_loads);
    // A geometry tool replies before its operation runs, so this is where its refusal shows; it can be older than the last call.
    result["refusal_notice"] = (m_context.operation_stack != nullptr) ? m_context.operation_stack->get_refusal_notice() : std::string{};
    if (m_context.lightmap_partitioner != nullptr) {
        const Lightmap_partitioner::Prepare_progress progress    = m_context.lightmap_partitioner->get_prepare_progress();
        const Lightmap_partitioner::Prepare_result&  last_result = m_context.lightmap_partitioner->get_last_prepare_result();
        result["lightmap_prepare"] = {
            {"in_flight",        progress.in_flight},
            {"regions_done",     progress.regions_done},
            {"regions_total",    progress.regions_total},
            {"cancel_requested", progress.cancel_requested},
            {"stale_sources",    m_context.lightmap_partitioner->count_stale_sources()},
            {"last_result", {
                {"committed",    last_result.committed},
                {"mesh_count",   last_result.mesh_count},
                {"piece_count",  last_result.piece_count},
                {"tile_count",   last_result.tile_count},
                {"abort_reason", last_result.abort_reason}
            }}
        };
    }
    return make_json_content(result).dump();
}

auto Mcp_server::query_transform_update_stats(const json& args) -> std::string
{
    Transform_update_stats_tracker* const tracker = m_context.transform_update_stats_tracker;
    if (tracker == nullptr) {
        json r = make_text_content("Transform update stats tracker not available");
        r["isError"] = true;
        return r.dump();
    }

    const erhe::scene::Scene::Transform_update_stats& frame     = tracker->get_frame_stats();
    const erhe::scene::Scene::Transform_update_stats& aggregate = tracker->get_aggregate_stats();
    const std::size_t frames = tracker->get_aggregate_frame_count();
    const double per_frame = (frames > 0) ? (1.0 / static_cast<double>(frames)) : 0.0;

    json result = {
        {"last_frame", {
            {"pass_count",    frame.pass_count},
            {"dirty_count",   frame.dirty_count},
            {"visited_count", frame.visited_count},
            {"lock_wait_ms",  frame.lock_wait_ms},
            {"sort_ms",       frame.sort_ms},
            {"propagate_ms",  frame.propagate_ms},
            {"total_ms",      frame.total_ms()}
        }},
        {"aggregate", {
            {"frames",             frames},
            {"avg_pass_count",     static_cast<double>(aggregate.pass_count)    * per_frame},
            {"avg_dirty_count",    static_cast<double>(aggregate.dirty_count)   * per_frame},
            {"avg_visited_count",  static_cast<double>(aggregate.visited_count) * per_frame},
            {"avg_lock_wait_ms",   aggregate.lock_wait_ms * per_frame},
            {"avg_sort_ms",        aggregate.sort_ms      * per_frame},
            {"avg_propagate_ms",   aggregate.propagate_ms * per_frame},
            {"avg_total_ms",       aggregate.total_ms()   * per_frame},
            {"peak_total_ms",      tracker->get_peak_total_ms()}
        }}
    };

    if (m_context.app_scenes != nullptr) {
        json scenes = json::array();
        for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
            const erhe::scene::Scene& scene = scene_root->get_scene();
            scenes.push_back({
                {"name",                      scene_root->get_name()},
                {"transform_update_nodes",    scene.get_transform_update_nodes().size()},
                {"no_transform_update_nodes", scene.get_no_transform_update_nodes().size()}
            });
        }
        result["scenes"] = std::move(scenes);
    }

    if (args.value("reset", false)) {
        tracker->reset_aggregate();
        result["aggregate_reset"] = true;
    }

    return make_json_content(result).dump();
}

auto Mcp_server::find_items_by_ids(Scene_root& sr, const std::set<std::size_t>& target_ids) -> std::vector<std::shared_ptr<erhe::Item_base>>
{
    std::vector<std::shared_ptr<erhe::Item_base>> result;

    const auto& scene = sr.get_scene();
    // The Scene item itself is selectable (issue #240); match it too so it can
    // be selected via MCP (e.g. to show Scene properties in the Properties window).
    const std::shared_ptr<erhe::scene::Scene> scene_item = sr.get_scene_item();
    if (scene_item && target_ids.contains(scene_item->get_id())) {
        result.push_back(scene_item);
    }
    // The scene TREE, not the registered node buckets: a prim outside
    // Xformable - a Scope - is a selectable prim of the tree like any other
    // (doc/erhe/usd_compatibility_design.md C5) and is registered nowhere.
    std::function<void(const std::shared_ptr<erhe::Hierarchy>&)> visit_prim =
        [&](const std::shared_ptr<erhe::Hierarchy>& prim) {
            if (target_ids.contains(prim->get_id())) {
                result.push_back(prim);
            }
            for (const std::shared_ptr<erhe::Hierarchy>& child : prim->get_children()) {
                visit_prim(child);
            }
        };
    const std::shared_ptr<erhe::scene::Node> root_node = scene.get_root_node();
    if (root_node) {
        for (const std::shared_ptr<erhe::Hierarchy>& child : root_node->get_children()) {
            visit_prim(child);
        }
    }
    for (const auto& camera : scene.get_cameras()) {
        if (target_ids.contains(camera->get_id())) {
            result.push_back(camera);
        }
    }
    for (const auto& ll : scene.get_light_layers()) {
        for (const auto& light : ll->lights) {
            if (target_ids.contains(light->get_id())) {
                result.push_back(light);
            }
        }
    }
    auto library = sr.get_content_library();
    if (library) {
        if (library) {
            for (const auto& mat : library->get_all<erhe::primitive::Material>()) {
                if (target_ids.contains(mat->get_id())) {
                    result.push_back(mat);
                }
            }
        }
        if (library) {
            for (const auto& brush : library->get_all<Brush>()) {
                if (target_ids.contains(brush->get_id())) {
                    result.push_back(brush);
                }
            }
        }
        if (library) {
            for (const auto& graph_texture : library->get_all<Graph_texture>()) {
                if (target_ids.contains(graph_texture->get_id())) {
                    result.push_back(graph_texture);
                }
            }
        }
        if (library) {
            for (const auto& graph_mesh : library->get_all<Graph_mesh>()) {
                if (target_ids.contains(graph_mesh->get_id())) {
                    result.push_back(graph_mesh);
                }
            }
        }
    }
    return result;
}

// Every live erhe::graphics::Gpu_timer and its last completed measurement,
// the MCP twin of the Performance window's GPU plots. A result lands one or
// more frames after the frame that recorded it; 0 = no result yet.
// Runs in M2, possibly while R destroys timers: walk under the registry lock.
auto Mcp_server::query_gpu_timers(const json& args) -> std::string
{
    static_cast<void>(args);
    json timers = json::array();
    erhe::graphics::Gpu_timer::for_each_gpu_timer(
        [&timers](erhe::graphics::Gpu_timer& timer) {
            const uint64_t nanoseconds = timer.last_result();
            timers.push_back(json{
                {"label", timer.label()},
                {"ms",    static_cast<double>(nanoseconds) / 1.0e6}
            });
        }
    );
    json result;
    result["timers"] = std::move(timers);
    return make_json_content(result).dump();
}

// --- Frame pacing introspection (doc/frame_pacing/user_interface.md; the
// MCP twins of the Frame Pacing window, for headless verification) ---

auto Mcp_server::query_frame_pacing_status(const json& args) -> std::string
{
    static_cast<void>(args);
    json result;
    if (m_context.graphics_device != nullptr) {
        result["display_refresh_period_ms"] = m_context.graphics_device->get_display_refresh_duration_seconds() * 1000.0;
        result["thermal_state"] = erhe::graphics::c_str(erhe::graphics::get_thermal_state());
        // Every source of the refresh period and the resolver's decision
        // (erhe::graphics::Display_refresh_resolver): the window's display
        // mode, VK_EXT_present_timing's refreshDuration / refreshInterval,
        // the init calibration from displayed times.
        const erhe::graphics::Display_refresh_report refresh = m_context.graphics_device->get_display_refresh_report();
        result["display_refresh"] = {
            {"policy",                        erhe::graphics::c_str(refresh.policy)},
            {"override_period_ms",            refresh.override_period_seconds * 1000.0},
            {"display_count",                 refresh.display_count},
            {"sources_disagree",              refresh.sources_disagree},
            {"window_mode_period_ms",         refresh.window_period_seconds * 1000.0},
            {"vulkan_refresh_duration_ms",    refresh.vulkan_refresh_duration_seconds * 1000.0},
            {"vulkan_refresh_interval_ms",    refresh.vulkan_refresh_interval_seconds * 1000.0},
            {"vulkan_mode",                   erhe::graphics::c_str(refresh.vulkan_mode)},
            {"calibration_phase",             erhe::graphics::c_str(refresh.calibration_phase)},
            {"calibration_done",              refresh.calibration_done},
            {"calibration_verified",          refresh.calibration_verified},
            {"calibration_production_ms",     refresh.free_run_period_seconds * 1000.0},
            {"calibration_production_deltas", refresh.free_run_delta_count},
            {"calibration_locked_ms",         refresh.locked_period_seconds * 1000.0},
            {"calibration_locked_deltas",     refresh.locked_delta_count},
            {"calibration_locked_cluster",    refresh.locked_cluster_count},
            {"resolved_period_ms",            refresh.resolved_period_seconds * 1000.0},
            {"resolved_source",               erhe::graphics::c_str(refresh.resolved_source)},
            {"presentation",                  (refresh.presentation.kind == erhe::frame_pacing::Present_display_kind::variable_refresh) ? "variable_refresh" : "fixed_grid"},
            {"presentation_fullscreen",       refresh.presentation.fullscreen},
            {"min_refresh_interval_ms",       refresh.presentation.minimum_refresh_interval * 1000.0},
            {"max_refresh_interval_ms",       refresh.presentation.maximum_refresh_interval * 1000.0},
            {"update_granularity_ms",         refresh.presentation.update_granularity * 1000.0}
        };
        // The present calibration (erhe::graphics::Present_calibration) with
        // every raw sample: the compositor's request window and deadline
        // for this display mode, the simulator plant's calibration input.
        // source: measured in this process, cached (adopted from the present
        // calibration cache, doc/erhe/graphics.md "Present calibration
        // cache") or none (cleared after a display change without an entry).
        const erhe::graphics::Present_calibration_state calibration_state = m_context.graphics_device->get_present_calibration_state();
        const erhe::graphics::Present_calibration&      calibration       = calibration_state.calibration;
        if (calibration.done) {
            json samples = json::array();
            for (const erhe::graphics::Present_calibration_sample& sample : calibration.samples) {
                samples.push_back(json{
                    {"phase",          erhe::graphics::c_str(sample.phase)},
                    {"target_time",    sample.target_time},
                    {"parameter_ms",   sample.parameter * 1000.0},
                    {"completion_margin_ms", sample.completion_margin * 1000.0},
                    {"presented_time", sample.presented_time},
                    {"slot_offset",    sample.slot_offset}
                });
            }
            result["present_calibration"] = {
                {"valid",              calibration.valid},
                {"status",             calibration.status},
                {"period_ms",          calibration.period * 1000.0},
                {"request_offset_ms",  calibration.request_offset * 1000.0},
                {"request_min_ms",     calibration.request_min * 1000.0},
                {"request_max_ms",     calibration.request_max * 1000.0},
                {"deadline_offset_ms", calibration.deadline_offset * 1000.0},
                {"prewarm_ns_per_iteration", calibration.prewarm_seconds_per_iteration * 1.0e9},
                {"source",             erhe::graphics::c_str(calibration_state.source)},
                {"cache_file",         calibration_state.cache_file},
                {"cache_reads",        calibration_state.cache_reads_enabled},
                {"measured_utc",       calibration_state.measured_utc},
                {"display_label",      calibration_state.display_label},
                {"samples",            std::move(samples)}
            };
            if (calibration_state.key.has_value()) {
                const erhe::graphics::Present_calibration_key& key = calibration_state.key.value();
                result["present_calibration"]["key"] = {
                    {"display_vendor",            key.display_vendor},
                    {"display_model",             key.display_model},
                    {"display_serial",            key.display_serial},
                    {"mode_pixel_width",          key.mode_pixel_width},
                    {"mode_pixel_height",         key.mode_pixel_height},
                    {"mode_refresh_rate",         key.mode_refresh_rate},
                    {"mode_io_flags",             key.mode_io_flags},
                    {"backing_scale_factor",      key.backing_scale_factor},
                    {"minimum_refresh_interval_ms", key.minimum_refresh_interval * 1000.0},
                    {"maximum_refresh_interval_ms", key.maximum_refresh_interval * 1000.0},
                    {"update_granularity_ms",     key.update_granularity * 1000.0},
                    {"maximum_frames_per_second", key.maximum_frames_per_second},
                    {"window_mode",               erhe::graphics::c_str(key.window_mode)},
                    {"os_version",                key.os_version},
                    {"os_build",                  key.os_build},
                    {"gpu_name",                  key.gpu_name},
                    {"present_path",              erhe::graphics::c_str(key.present_path)},
                    {"calibration_version",       key.calibration_version}
                };
            }
        }
        const erhe::graphics::Frame_pacing_tier tier = m_context.graphics_device->get_frame_pacing_tier();
        result["tier"] =
            (tier == erhe::graphics::Frame_pacing_tier::full)       ? "W" :
            (tier == erhe::graphics::Frame_pacing_tier::slop_servo) ? "S" :
                                                                      "OFF";
    }
    if (m_context.graphics_config != nullptr) {
        result["frame_pacing_enforce"] = m_context.graphics_config->frame_pacing_enforce;
    }
    result["frame_activity"]          = c_str(m_context.frame_activity);
    result["frame_activity_override"] = m_context.frame_activity_override_enabled;
    if (m_context.frame_pacing_observer != nullptr) {
        result["rate_cap"] = {
            {"fps",     m_context.frame_pacing_observer->get_frame_rate_cap()},
            {"vsyncs",  m_context.frame_pacing_observer->get_frame_rate_cap_vsyncs()},
            {"paced",   m_context.frame_rate_cap_paced}
        };
    }
    if (m_context.frame_pacing_observer != nullptr) {
        const erhe::frame_pacing::Frame_pacer* const pacer = m_context.frame_pacing_observer->get_pacer();
        if (pacer != nullptr) {
            const erhe::frame_pacing::Upshift_state upshift = pacer->get_upshift_state();
            result["upshift"] = {
                {"dwell_ms",               upshift.dwell * 1000.0},
                {"dwell_required_ms",      upshift.dwell_required * 1000.0},
                {"dwell_frames",           upshift.dwell_frames},
                {"dwell_frames_loaded",    upshift.dwell_frames_loaded},
                {"last_stage_time_ms",     upshift.last_stage_time * 1000.0},
                {"next_period_ms",         upshift.next_period * 1000.0},
                {"gpu_clock_next",         upshift.gpu_clock_next},
                {"cpu_clock_next",         upshift.cpu_clock_next},
                {"gpu_clock_next_samples", upshift.gpu_clock_next_samples},
                {"prewarm_left",           upshift.prewarm_left},
                {"prewarm_fill_ms",        upshift.prewarm_fill * 1000.0}
            };
            result["pacer"] = {
                {"vsyncs_per_frame", pacer->get_vsyncs_per_frame()},
                {"min_vsyncs",       m_context.frame_pacing_observer->get_min_vsyncs()},
                {"margin_ms",        pacer->get_margin() * 1000.0},
                // Presentation deadline offset delta_pe (fixed, or estimated
                // on a path that honors target present times).
                {"deadline_offset_ms", pacer->get_deadline_offset() * 1000.0},
                // Dynamic vsync grid (deviation 10): boundaries at
                // grid_phase + n * grid_period; the tracked period deviates
                // from the queried refresh period on real displays.
                {"grid_phase",       pacer->get_grid_phase()},
                {"grid_period",      pacer->get_grid_period()}
            };
        }
        const erhe::frame_pacing::Schedule_decision& decision = m_context.frame_pacing_observer->get_last_decision();
        result["last_decision"] = {
            {"frame_id",           decision.frame_id},
            {"release_time",       decision.release_time},
            {"target_slot",        decision.target_slot},
            {"target_time",        decision.target_time},
            {"predicted_display",  decision.predicted_display},
            {"predicted_duration", decision.predicted_duration},
            {"vsyncs_per_frame",   decision.vsyncs_per_frame},
            {"wait_id",            decision.wait_id}
        };
    }
    if (m_context.frame_pacing_window != nullptr) {
        result["capture"] = {
            {"frame_count",     m_context.frame_pacing_window->get_capture_frame_count()},
            {"first_frame_id",  m_context.frame_pacing_window->get_capture_first_frame_id()},
            {"latest_frame_id", m_context.frame_pacing_window->get_capture_latest_frame_id()},
            {"max_frames",      m_context.frame_pacing_window->get_max_capture_frames()}
        };
        const std::pair<float, float> workload = m_context.frame_pacing_window->get_workload_range_ms();
        result["workload_ms"] = {{"min", workload.first}, {"max", workload.second}};
    }
    result["now"] = erhe::frame_pacing::Frame_time_recorder::now();
    return make_json_content(result).dump();
}

auto Mcp_server::action_recalibrate_present(const json& args) -> std::string
{
    static_cast<void>(args);
    if (m_context.graphics_device == nullptr) {
        json r = make_text_content("Graphics device not available");
        r["isError"] = true;
        return r.dump();
    }
    // The probes run at device init only: deleting the entry makes the next
    // start measure (doc/erhe/graphics.md "Present calibration cache").
    const std::string deleted = m_context.graphics_device->remove_present_calibration_cache_entry("recalibrate_present (MCP)");
    json result;
    result["deleted"]   = deleted;
    result["next_start"] = "measures the present calibration (no runtime re-run)";
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_frame_pacing_min_vsyncs(const json& args) -> std::string
{
    if (m_context.frame_pacing_observer == nullptr) {
        json r = make_text_content("Frame pacing observer not available");
        r["isError"] = true;
        return r.dump();
    }
    const int min_vsyncs = get_integer(args, "min_vsyncs", 1);
    m_context.frame_pacing_observer->request_min_vsyncs(min_vsyncs);
    json result;
    result["min_vsyncs"] = m_context.frame_pacing_observer->get_min_vsyncs();
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_frame_activity_override(const json& args) -> std::string
{
    const std::string activity = args.value("activity", std::string{"auto"});
    if (activity == "auto") {
        m_context.frame_activity_override_enabled = false;
    } else if ((activity == "active") || (activity == "unfocused") || (activity == "hidden")) {
        m_context.frame_activity_override_enabled = true;
        m_context.frame_activity_override =
            (activity == "active")    ? Frame_activity::active :
            (activity == "unfocused") ? Frame_activity::unfocused :
                                        Frame_activity::hidden;
    } else {
        json r = make_text_content("activity must be auto, active, unfocused or hidden");
        r["isError"] = true;
        return r.dump();
    }
    json result;
    result["activity"] = activity;
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_frame_pacing_workload(const json& args) -> std::string
{
    if (m_context.frame_pacing_window == nullptr) {
        json r = make_text_content("Frame pacing window not available");
        r["isError"] = true;
        return r.dump();
    }
    const float min_ms = args.value("min_ms", 0.0f);
    const float max_ms = args.value("max_ms", min_ms);
    m_context.frame_pacing_window->set_workload_range_ms(min_ms, max_ms);
    const std::pair<float, float> workload = m_context.frame_pacing_window->get_workload_range_ms();
    json result;
    result["workload_ms"] = {{"min", workload.first}, {"max", workload.second}};
    return make_json_content(result).dump();
}

auto Mcp_server::action_set_frame_pacing_capture(const json& args) -> std::string
{
    Frame_pacing_window* const window = m_context.frame_pacing_window;
    if (window == nullptr) {
        json r = make_text_content("Frame pacing window not available");
        r["isError"] = true;
        return r.dump();
    }
    if (args.contains("max_frames")) {
        int max_frames = 0;
        if (const std::string error = read_integer(args, "max_frames", 0, std::numeric_limits<int>::max(), max_frames); !error.empty()) {
            return make_error_content(error);
        }
        window->set_max_capture_frames(static_cast<std::size_t>(max_frames));
    }
    if (args.value("clear", false)) {
        window->clear_capture();
    }
    json result;
    result["capture"] = {
        {"frame_count",     window->get_capture_frame_count()},
        {"first_frame_id",  window->get_capture_first_frame_id()},
        {"latest_frame_id", window->get_capture_latest_frame_id()},
        {"max_frames",      window->get_max_capture_frames()}
    };
    return make_json_content(result).dump();
}

auto Mcp_server::query_frame_pacing_frames(const json& args) -> std::string
{
    Frame_pacing_window* const window = m_context.frame_pacing_window;
    if ((window == nullptr) || (window->get_capture_frame_count() == 0)) {
        json r = make_text_content("No frame pacing capture available (pacer dormant or window not yet collecting)");
        r["isError"] = true;
        return r.dump();
    }

    const std::int64_t latest = window->get_capture_latest_frame_id();
    const std::int64_t count  = std::clamp<std::int64_t>(get_integer(args, "count", 120), 1, 2000);
    // Held to the capture and the frame after it, so that the last id cannot overflow.
    const std::int64_t first = std::clamp(
        get_integer(args, "first_frame_id", latest - count + 1, std::int64_t{0}), window->get_capture_first_frame_id(), latest + 1
    );
    const std::int64_t last = std::min(latest, first + count - 1);

    json frames = json::array();
    for (std::int64_t frame_id = first; frame_id <= last; ++frame_id) {
        const Frame_pacing_window::Frame_sample* const sample = window->get_capture_sample(frame_id);
        if (sample == nullptr) {
            continue;
        }
        const erhe::frame_pacing::Frame_time_record& r = sample->record;
        json frame = {
            {"frame_id",              frame_id},
            {"planned_vsyncs",        sample->planned_vsyncs},
            {"actual_vsyncs",         window->actual_vsyncs(*sample)},
            {"wait_id",               sample->wait_id},
            {"prewarm_ms",            sample->prewarm_seconds * 1000.0},
            {"release_time",          sample->release_time},
            {"predicted_display",     sample->predicted_display},
            {"cpu_slot_begin",        r.cpu_slot_begin},
            {"cpu_slot_end",          r.cpu_slot_end},
            {"cpu_service_ms",        r.cpu_service_time() * 1000.0},
            {"pacer_wait_begin",      r.pacer_wait_begin},
            {"pacer_wait_end",        r.pacer_wait_end},
            {"present_wait_begin",    r.present_wait_begin},
            {"present_wait_end",      r.present_wait_end},
            {"join_wait_begin",       r.join_wait_begin},
            {"join_wait_end",         r.join_wait_end},
            {"event_wait_begin",      r.event_wait_begin},
            {"event_wait_end",        r.event_wait_end},
            {"fence_wait_ms",         r.fence_wait_duration * 1000.0},
            {"acquire_begin",         r.acquire_begin},
            {"acquire_end",           r.acquire_end},
            {"submit_time",           r.submit_time},
            {"present_holdback_begin", r.present_holdback_begin},
            {"present_holdback_end",  r.present_holdback_end},
            {"gpu_clock_ratio",       r.gpu_clock_ratio},
            {"cpu_clock_ratio",       r.cpu_clock_ratio},
            {"present_request_time",  r.present_request_time},
            {"present_return_time",   r.present_return_time},
            {"gpu_begin",             r.gpu_frame_begin},
            {"gpu_idle_ms",           r.gpu_idle_time * 1000.0},
            {"gpu_end",               r.gpu_frame_end},
            {"achieved_present_time", r.achieved_present_time},
            {"achieved_queue_ops_time", r.achieved_queue_ops_time},
            {"grid_phase",            sample->grid_phase},
            {"grid_period",           sample->grid_period}
        };
        if (sample->stats_valid) {
            frame["slack_ms"]  = sample->slack * 1000.0;
            frame["self_miss"] = sample->self_miss;
        }
        frames.push_back(std::move(frame));
    }

    const json result = {
        {"first_frame_id",    first},
        {"count",             frames.size()},
        {"refresh_period",    window->get_refresh_period()},
        {"frames",            std::move(frames)}
    };
    return make_json_content(result).dump();
}

// The main loop's recent tick durations (doc/agents/mcp_server_usage.md "get_frame_ticks").
auto Mcp_server::query_executor_status(const json& args) -> std::string
{
    static_cast<void>(args);
    const Executor_status* const executor_status = m_context.executor_status;
    if (executor_status == nullptr) {
        return make_error_content("get_executor_status: no executor status");
    }
    json executors = json::array();
    for (const Executor_status_entry& entry : executor_status->get_executors()) {
        executors.push_back({
            {"role",                     entry.role},
            {"name",                     entry.priority_report.name},
            {"worker_count",             entry.executor->num_workers()},
            {"configured_thread_count",  entry.configured_thread_count},
            {"requested_priority",       erhe::task::c_str(entry.priority_report.requested)},
            {"priority_applied_workers", entry.priority_applied_count},
            {"read_back_priorities",     entry.read_back_values},
            {"busy_workers",             entry.get_busy_worker_count()},
            {"topologies",               entry.executor->num_topologies()}
        });
    }
    const json result = {
        {"executors",       std::move(executors)},
        {"background",      make_background_work_json(*executor_status)},
        {"background_idle", executor_status->is_background_idle()}
    };
    return make_json_content(result).dump();
}

auto Mcp_server::query_frame_ticks(const json& args) -> std::string
{
    const Frame_tick_history* const history = m_context.frame_tick_history;
    if (history == nullptr) {
        return make_error_content("get_frame_ticks: no frame tick history");
    }
    const std::uint64_t latest     = history->get_latest_tick();
    const std::uint64_t oldest     = history->get_oldest_tick();
    const std::int64_t  max_count  = std::clamp<std::int64_t>(get_integer(args, "max_count", std::int64_t{2000}), 1, static_cast<std::int64_t>(Frame_tick_history::c_capacity));
    const std::int64_t  after_tick = std::max<std::int64_t>(get_integer(args, "after_tick", std::int64_t{0}), 0);
    const std::uint64_t first      = std::max<std::uint64_t>(static_cast<std::uint64_t>(after_tick) + 1, std::max<std::uint64_t>(oldest, 1));
    const std::uint64_t last       = std::min<std::uint64_t>(latest, first + static_cast<std::uint64_t>(max_count) - 1);

    json ticks = json::array();
    for (std::uint64_t tick = first; tick <= last; ++tick) {
        const Frame_tick* const entry = history->get(tick);
        if (entry == nullptr) {
            continue;
        }
        ticks.push_back(json::array({entry->tick, entry->end_s, entry->duration_ms, (entry->scene_state == Frame_tick_scene_state::idle) ? 1 : 0, entry->main_ms, entry->render_ms}));
    }
    const json result = {
        {"oldest_tick", oldest},
        {"latest_tick", latest},
        {"now_s",       Frame_tick_history::get_process_time_s(std::chrono::steady_clock::now())},
        {"scene_idle",  !m_context.is_scene_load_in_flight()},
        {"columns",     json::array({"tick", "end_s", "duration_ms", "scene_idle", "main_ms", "render_ms"})},
        {"ticks",       std::move(ticks)}
    };
    return make_json_content(result).dump();
}


} // namespace editor

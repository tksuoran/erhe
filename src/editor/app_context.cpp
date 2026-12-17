#include "app_context.hpp"

#include "animation/scene_animation.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "assets/asset_manager.hpp"
#include "editor_log.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"
#include "level/level_kits.hpp"
#include "tools/selection_tool.hpp"
#include "operations/operation_stack.hpp"
#include "renderers/sdf_raymarch_renderer.hpp"
#include "texture_graph/texture_graph_baker.hpp"
#include "scene/scene_commit_queue.hpp"
#include "scene/scene_root.hpp"
#include "scene/scene_setting_properties.hpp"

#include "erhe_graphics/device.hpp"
#include "erhe_item/item.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/animation.hpp"
#include "erhe_scene/light.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_property/dependency_property.hpp"
#include "erhe_property/property_metadata.hpp"
#include "erhe_scene_renderer/draw_list_scene.hpp"

namespace editor {

auto c_str(const Frame_activity activity) -> const char*
{
    switch (activity) {
        case Frame_activity::active:    return "active";
        case Frame_activity::unfocused: return "unfocused";
        case Frame_activity::hidden:    return "hidden";
        default:                        return "?";
    }
}

void App_context::on_item_property_changed(erhe::Item_base& item, const erhe::property::Dependency_property& property)
{
    using erhe::property::Property_flags;
    const uint32_t flags = property.get_metadata(item.get_property_owner_type()).flags;

    // R5.8: an edit dirties the item's defining asset container (undo is an
    // edit too - the file no longer matches the live state either way).
    if ((asset_manager != nullptr) && ((flags & Property_flags::serialize) != 0)) {
        asset_manager->mark_item_dirty(item);
    }

    using erhe::scene::Animation;
    if ((&property == &Animation::start_time_property.get()) || (&property == &Animation::end_time_property.get())) {
        Scene_animation* const playback = find_scene_animation(*this, item);
        if ((playback != nullptr) && (playback->get_animation().get() == &item)) {
            playback->on_animation_range_edited();
        }
    }

    // Draw lists (Draw_list_scene) partition by material fields that select
    // the pipeline rather than only its uniforms (Draw_list_key: blending
    // class, double-sided, unlit shadow filter). Those are captured when a
    // mesh is registered, so an in-place edit of such a field has to make
    // the lists be rebuilt. The shader variant is derived from the material
    // at draw-list build time as well, so the same rebuild covers it.
    const bool rebuild_draw_lists =
        ((flags & Property_flags::affects_draw_list_partition) != 0) ||
        ((flags & Property_flags::affects_shader_variant) != 0);
    if (rebuild_draw_lists && (app_scenes != nullptr)) {
        for (const std::shared_ptr<Scene_root>& scene_root : app_scenes->get_scene_roots()) {
            if (!scene_root) {
                continue;
            }
            erhe::scene_renderer::Draw_list_scene* draw_list_scene = scene_root->get_draw_list_scene();
            if (draw_list_scene != nullptr) {
                draw_list_scene->rebuild_all();
            }
        }
    }

    // A committed material or light edit (this runs after the property
    // operation applied it) changes what the probe rays see: the indirect
    // diffuse producers reset their temporal history (doc/editor/ddgi.md
    // "History reset"). A live edit that has not been committed yet does not
    // come through here.
    const bool lighting_item = erhe::is<erhe::primitive::Material>(&item) || erhe::is<erhe::scene::Light>(&item);
    if ((app_message_bus != nullptr) && lighting_item) {
        app_message_bus->scene_lighting_changed.queue_message(Scene_lighting_changed_message{});
    }

    // Kit layout items name their slot materials (Level_kits::read_layout_item()).
    if ((level_kits != nullptr) && lighting_item && erhe::is<erhe::primitive::Material>(&item) && (&property == &erhe::Item_base::name_property.get())) {
        level_kits->on_scene_materials_changed();
    }

    if ((app_message_bus != nullptr) && is_kit_layout_property(property)) {
        const erhe::scene::Node* const layout = dynamic_cast<const erhe::scene::Node*>(&item);
        app_message_bus->kit_layout_changed.queue_message(Kit_layout_changed_message{.node_id = (layout != nullptr) ? static_cast<uint64_t>(layout->get_id()) : 0});
    }

    // A Graph Mesh renamed to the name an sdf_render node waits for: its publications are announced again.
    if (&property == &erhe::Item_base::name_property.get()) {
        if (Graph_mesh* const graph_mesh = dynamic_cast<Graph_mesh*>(&item); graph_mesh != nullptr) {
            graph_mesh->announce_sdf_function_outputs();
        }
    }

    // A raw write of a piece record (a developer-mode row, set_item_property) or a connector switch: the connector frames are read again.
    const bool connector_switch = is_connector_switch_property(property);
    if ((level_kits != nullptr) && (connector_switch || (&property == &Kit_piece::shape_property.get()) || (&property == &Kit_piece::parameters_property.get()))) {
        const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&item);
        if (node != nullptr) {
            level_kits->on_kit_piece_record_changed(*node);
        }
    }
    // An attachment written (a join, a detach, their undo and redo) or a piece renamed (a target's name shows in the
    // Attached row) reads the piece rows again too.
    const erhe::scene::Node* const renamed_node = (&property == &erhe::Item_base::name_property.get()) ? dynamic_cast<const erhe::scene::Node*>(&item) : nullptr;
    const bool renamed_piece = (renamed_node != nullptr) && carries_kit_piece(*renamed_node);
    // K6.2: a connection record list that does not read (a raw write) is named once, at its write.
    if (&property == &Kit_piece::attachment_property.get()) {
        const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&item);
        const std::optional<std::string> text = (node != nullptr) ? node->read_local_value(Kit_piece::attachment_property) : std::optional<std::string>{};
        std::vector<Kit_attachment> attachments;
        const std::string problem = (text.has_value() && !text.value().empty()) ? parse_attachments_text(text.value(), attachments) : std::string{};
        if (!problem.empty()) {
            log_scene->error("Kit piece '{}' (id {}): its connections do not read ({}); none is followed", node->get_name(), node->get_id(), problem);
        }
    }
    const bool surface_attachment = (&property == &Kit_piece::surface_attachment_property.get());
    if (surface_attachment) {
        const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&item);
        std::string problem;
        if ((node != nullptr) && !read_kit_surface_attachment(*node, &problem).has_value() && !problem.empty()) {
            log_scene->error("Kit piece '{}' (id {}): its surface attachment does not read ({})", node->get_name(), node->get_id(), problem);
        }
    }
    if ((app_message_bus != nullptr) && (connector_switch || renamed_piece || surface_attachment || (&property == &Kit_piece::attachment_property.get()))) {
        app_message_bus->kit_piece_connectors_changed.queue_message(Kit_piece_connectors_changed_message{});
    }

    if (erhe::is<erhe::scene::Scene>(&item)) {
        Scene_root* const scene_root = dynamic_cast<Scene_root*>(item.get_item_host());
        if (scene_root != nullptr) {
            on_scene_setting_changed(*this, *scene_root, property);
        }
    }

    // A kit layout node that becomes locked (a lock, the undo of an unlock) takes over its selected children.
    if ((&property == &Kit_layout::locked_property.get()) && (selection != nullptr)) {
        const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&item);
        if ((node != nullptr) && is_locked_kit_layout(*node)) {
            const std::vector<std::shared_ptr<erhe::Item_base>> selected = selection->get_selected_items();
            selection->set_selection(selected, selection->get_active_item());
        }
    }
}

auto App_context::get_async_in_flight_count() const -> std::size_t
{
    return
        static_cast<std::size_t>(pending_async_ops.load()) +
        static_cast<std::size_t>(running_async_ops.load()) +
        ((operation_stack    != nullptr) ? operation_stack->get_queued_count()     : 0u) +
        ((scene_commit_queue != nullptr) ? scene_commit_queue->get_pending_count() : 0u) +
        ((asset_manager      != nullptr) ? asset_manager->get_load_task_count()    : 0u) +
        ((level_kits         != nullptr) ? level_kits->get_pending_refresh_count() : 0u) +
        ((sdf_raymarch_renderer != nullptr) ? sdf_raymarch_renderer->get_pending_variant_count() : 0u) +
        ((texture_graph_baker   != nullptr) ? texture_graph_baker->get_pending_program_count()  : 0u) +
        ((texture_graph_baker   != nullptr) ? texture_graph_baker->get_iteration_run_count()    : 0u) +
        ((texture_graph_baker   != nullptr) ? texture_graph_baker->get_bake_run_count()         : 0u) +
        ((texture_graph_baker   != nullptr) ? texture_graph_baker->get_format_update_count()    : 0u) +
        ((texture_graph_baker   != nullptr) ? texture_graph_baker->get_bake_store_count()       : 0u);
}

auto App_context::get_results_frame_index() const -> std::optional<uint64_t>
{
    if (erhe::utility::Thread_roles::get_frame_phase() == erhe::utility::Frame_phase::r_render) {
        return graphics_device->get_frame_index();
    }
    return last_rendered_frame_index;
}

auto App_context::is_scene_load_in_flight() const -> bool
{
    return get_async_in_flight_count() != 0;
}

auto App_context::is_idle() const -> bool
{
    return !is_scene_load_in_flight() && ((texture_graph_baker == nullptr) || (texture_graph_baker->get_encode_graph_count() == 0));
}

auto App_context::get_streaming_executor() const -> tf::Executor*
{
    erhe::utility::Thread_roles::assert_main_thread();
    return is_scene_load_in_flight() ? foreground_executor : background_executor;
}

}


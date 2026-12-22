#include "tools/material_paint_tool.hpp"

#include "app_context.hpp"
#include "operations/operation_stack.hpp"
#include "app_message_bus.hpp"
#include "assets/asset_manager.hpp"
#include "content_library/content_library.hpp"
#include "graphics/icon_set.hpp"
#include "operations/mesh_material_assign_operation.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "tools/tools.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_scene/mesh.hpp"

#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#   include "erhe_xr/xr_action.hpp"
#   include "erhe_xr/headset.hpp"
#endif

#include <imgui/imgui.h>

namespace editor {

#pragma region Command

Material_paint_command::Material_paint_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Material_paint.paint"}
    , m_context{context}
{
}

void Material_paint_command::try_ready()
{
    if (get_command_state() != erhe::commands::State::Inactive) {
        return;
    }

    if (m_context.material_paint_tool->on_paint_ready()) {
        set_ready();
    }
}

auto Material_paint_command::try_call() -> bool
{
    if (get_command_state() == erhe::commands::State::Inactive) {
        return false;
    }

    return m_context.material_paint_tool->on_paint();
}

void Material_pick_command::try_ready()
{
    if (get_command_state() != erhe::commands::State::Inactive) {
        return;
    }

    if (m_context.material_paint_tool->on_pick_ready()) {
        set_ready();
    }
}

Material_pick_command::Material_pick_command(erhe::commands::Commands& commands, App_context& context)
    : Command  {commands, "Material_paint.pick"}
    , m_context{context}
{
}

auto Material_pick_command::try_call() -> bool
{
    if (get_command_state() == erhe::commands::State::Inactive) {
        return false;
    }

    return m_context.material_paint_tool->on_pick();
}

#pragma endregion Command

Material_paint_tool::Material_paint_tool(
    erhe::commands::Commands& commands,
    App_context&              app_context,
    App_message_bus&          app_message_bus,
    Headset_view&             headset_view,
    Icon_set&                 icon_set,
    Tools&                    tools
)
    : Tool           {app_context, tools, Tool_flags::toolbox | Tool_flags::surface_brush}
    , m_paint_command{commands, app_context}
    , m_pick_command {commands, app_context}
{
    ERHE_PROFILE_FUNCTION();

    set_base_priority  (c_priority);
    set_description    ("Material Paint Tool (command host)");
    set_icon           (icon_set.custom_icons, icon_set.icons.material);

    commands.register_command(&m_paint_command);
    commands.register_command(&m_pick_command);
    commands.bind_command_to_mouse_button(&m_paint_command, erhe::window::Mouse_button_left,  erhe::commands::Button_trigger::Button_pressed);
    commands.bind_command_to_mouse_button(&m_pick_command,  erhe::window::Mouse_button_right, erhe::commands::Button_trigger::Button_pressed);
#if defined(ERHE_XR_LIBRARY_OPENXR)
    erhe::xr::Headset*    headset  = headset_view.get_headset();
    erhe::xr::Xr_actions* xr_right = (headset != nullptr) ? headset->get_actions_right() : nullptr;
    if (xr_right != nullptr) {
        commands.bind_command_to_xr_boolean_action(&m_paint_command, xr_right->trigger_click, erhe::commands::Button_trigger::Button_pressed);
        commands.bind_command_to_xr_boolean_action(&m_paint_command, xr_right->a_click,       erhe::commands::Button_trigger::Button_pressed);
    }
#else
    static_cast<void>(headset_view);
#endif

    set_active_command(c_command_both);

    m_material.set_user_label("material paint tool material");

    m_paint_command.set_host(this);
    m_pick_command .set_host(this);

    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [&](Hover_scene_view_message& message) {
            Tool::on_message(message);
        }
    );
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message& message) {
            on_close_scene(static_cast<erhe::Item_host*>(message.scene_root.get()));
        }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) {
            on_items_removed(*message.removed.get());
        }
    );
}

auto Material_paint_tool::get_hover_mesh() const -> const Hover_entry*
{
    const std::shared_ptr<Viewport_scene_view> viewport_scene_view = m_context.scene_views->hover_scene_view();
    if (!viewport_scene_view) {
        return nullptr;
    }
    return get_hover_mesh(*viewport_scene_view);
}

auto Material_paint_tool::get_hover_mesh(const Scene_view& scene_view) -> const Hover_entry*
{
    const Hover_entry* nearest_hover = scene_view.get_nearest_hover(
        Hover_entry::content_bit | Hover_entry::rendertarget_bit
    );
    if (
        (nearest_hover == nullptr) ||
        (nearest_hover->slot != Hover_entry::content_slot) ||
        !nearest_hover->valid ||
        nearest_hover->scene_mesh_weak.expired()
    )
    {
        return nullptr;
    }
    return nearest_hover;
}

auto Material_paint_tool::on_paint_ready() -> bool
{
    return (m_material.get() != nullptr) && (get_hover_mesh() != nullptr) && !m_context.operation_stack->refuse_gesture_during_play("Material paint");
}

auto Material_paint_tool::on_pick_ready() -> bool
{
    return get_hover_mesh() != nullptr;
}

void Material_paint_tool::from_drag_and_drop(const std::shared_ptr<erhe::primitive::Material>& material)
{
    if (!material) {
        return;
    }
    const Hover_entry* hover_entry = get_hover_mesh();
    if (hover_entry == nullptr) {
        return;
    }
    std::shared_ptr<erhe::scene::Mesh> mesh = hover_entry->scene_mesh_weak.lock();
    if (!mesh) {
        return;
    }
    queue_mesh_material_assign(m_context, mesh, hover_entry->scene_mesh_primitive_index, material);
}

void Material_paint_tool::set_material(const std::shared_ptr<erhe::primitive::Material>& material)
{
    m_material.adopt(*m_context.asset_manager, material);
}

auto Material_paint_tool::get_material() const -> const std::shared_ptr<erhe::Item_base>&
{
    return m_material.get();
}

void Material_paint_tool::on_items_removed(const Removed_items& removed)
{
    const std::shared_ptr<erhe::Item_base>& material = m_material.get();
    if (material && removed.lookup.contains(material.get())) {
        m_material.set_key(Asset_key{});
    }
}

void Material_paint_tool::on_close_scene(erhe::Item_host* const closing_host)
{
    // R5.6: materials are not hosted; ask the manager whether the closing
    // scene's container record defines this one (the R3 decision stands:
    // transient tool state drops the asset when its defining scene closes).
    const std::shared_ptr<erhe::Item_base>& material = m_material.get();
    if (material && (m_context.asset_manager != nullptr) && m_context.asset_manager->is_hosted_or_defined_by(*material, closing_host)) {
        m_material.set_key(Asset_key{});
    }
}

auto Material_paint_tool::on_paint() -> bool
{
    const std::shared_ptr<erhe::primitive::Material> material = m_material.get_as<erhe::primitive::Material>();
    if (!material) {
        return false;
    }

    const Hover_entry* hover_entry = get_hover_mesh();
    if (hover_entry == nullptr) {
        return false;
    }
    std::shared_ptr<erhe::scene::Mesh> mesh = hover_entry->scene_mesh_weak.lock();
    if (!mesh) {
        return false;
    }
    queue_mesh_material_assign(m_context, mesh, hover_entry->scene_mesh_primitive_index, material);

    return true;
}

auto Material_paint_tool::on_pick() -> bool
{
    const Hover_entry* hover_entry = get_hover_mesh();
    if (hover_entry == nullptr) {
        return false;
    }
    std::shared_ptr<erhe::scene::Mesh> mesh = hover_entry->scene_mesh_weak.lock();
    if (!mesh) {
        return false;
    }
    const erhe::scene::Mesh_primitive& hover_primitive = mesh->get_primitives().at(hover_entry->scene_mesh_primitive_index);
    set_material(hover_primitive.material);

    return true;
}

void Material_paint_tool::set_active_command(const int command)
{
    m_active_command = command;

    switch (command) {
        case c_command_paint: {
            m_paint_command.enable_command();
            m_pick_command.disable_command();
            break;
        }
        case c_command_pick: {
            m_paint_command.disable_command();
            m_pick_command.enable_command();
            break;
        }
        case c_command_both: {
            m_paint_command.enable_command();
            m_pick_command.enable_command();
            break;
        }
        default: {
            break;
        }
    }
}

void Material_paint_tool::handle_priority_update(const int old_priority, const int new_priority)
{
    if (new_priority < old_priority) {
        disable_command_host();
    }
    if (new_priority > old_priority) {
        enable_command_host();
    }
}

void Material_paint_tool::tool_properties(erhe::imgui::Imgui_window&)
{
    int command = m_active_command;
    ImGui::RadioButton("Paint", &command, c_command_paint); ImGui::SameLine();
    ImGui::RadioButton("Pick",  &command, c_command_pick);
    ImGui::RadioButton("Both",  &command, c_command_both);
    if (command != m_active_command) {
        set_active_command(command);
    }

    auto* hover_scene_view = Tool::get_last_hover_scene_view();
    if (hover_scene_view == nullptr) {
        return;
    }

    const auto& scene_root = hover_scene_view->get_scene_root();
    if (!scene_root) {
        return;
    }
    const Content_library& material_library = *scene_root->get_content_library().get();
    std::shared_ptr<erhe::primitive::Material> material = m_material.get_as<erhe::primitive::Material>();
    if (material_library.combo(m_context, "Material", material, false)) {
        set_material(material);
    }
}

}

#include "tools/selection_tool.hpp"
#include "tools/curve_tool.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "config/generated/selection_config.hpp"
#include "config/generated/xr_selection_mode.hpp"
#include "editor_item_bits.hpp"

#include "tools/bone_visualization.hpp"
#include "tools/mesh_component_selection.hpp"

#include "animation/animation_window.hpp"
#include "animation/timeline_window.hpp"
#include "app_context.hpp"
#include "operations/async_raytrace_kickoff_operation.hpp"
#include "editor_log.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "assets/asset_manager.hpp"
#include "input_state.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"
#include "graph_editor/graph_editor_window_base.hpp"
#include "graphics/icon_set.hpp"
#include "operations/compound_operation.hpp"
#include "operations/item_insert_remove_operation.hpp"
#include "operations/operation_stack.hpp"
#include "prefabs/instance_structure.hpp"
#include "scene/scene_root.hpp"
#include "schematic/schematic_copied_links.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "terrain/terrain.hpp"
#include "texture_graph/graph_texture.hpp"
#include "tools/clipboard.hpp"
#include "tools/lattice_tool.hpp"
#include "tools/mesh_component_selection_tool.hpp"
#include "tools/selection_snapshot.hpp"
#include "tools/tools.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_imgui/flow_toolbar.hpp"
#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_item/item_host.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/scene.hpp"
#include "erhe_utility/bit_helpers.hpp"
#include "erhe_hash/xxhash.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <functional>

#if defined(ERHE_XR_LIBRARY_OPENXR)
#   include "xr/headset_view.hpp"
#   include "erhe_xr/xr_action.hpp"
#   include "erhe_xr/headset.hpp"
#endif

namespace editor {

using glm::mat4;
using glm::vec3;
using glm::vec4;

#pragma region Range_selection
Range_selection::Range_selection(Selection& selection)
    : m_selection{selection}
{
}

void Range_selection::set_terminator(const std::shared_ptr<erhe::Item_base>& item)
{
    // A terminator hosted elsewhere than the current range starts a fresh
    // range in that host: a range cannot span hosts (each tree feeds entries
    // for its own host only, so a cross-host range could never resolve).
    if (m_primary_terminator && item && (item->get_item_host() != m_primary_terminator->get_item_host())) {
        log_selection->trace("terminator from another host - starting a fresh range");
        m_primary_terminator.reset();
        m_secondary_terminator.reset();
    }

    if (!m_primary_terminator) {
        log_selection->trace(
            "setting primary terminator to '{}'",
            item->describe()
        );

        m_primary_terminator = item;
        m_edited = true;
        return;
    }
    if (item == m_primary_terminator) {
        log_selection->trace(
            "ignoring setting terminator to '{}' because it is already the primary terminator",
            item->describe()
        );
        return;
    }
    if (item == m_secondary_terminator) {
        log_selection->trace(
            "ignoring setting terminator to '{}' because it is already the secondary terminator",
            item->describe()
        );
        return;
    }

    log_selection->trace("setting secondary terminator to '{}'", item->describe());
    m_secondary_terminator = item;
    m_edited = true;
}

void Range_selection::entry(const std::shared_ptr<erhe::Item_base>& item)
{
    m_entries.push_back(item);
}

void Range_selection::begin()
{
    m_edited = false;
    m_entries.clear();
}

void Range_selection::end()
{
    if (m_entries.empty() || !m_edited || !m_primary_terminator || !m_secondary_terminator) {
        m_entries.clear();
        return;
    }
    log_selection->trace("setting selection since range was modified");

    std::vector<std::shared_ptr<erhe::Item_base>> selection;
    bool between_terminators{false};

    auto primary_terminator   = m_primary_terminator;
    auto secondary_terminator = m_secondary_terminator;

    for (const auto& item : m_entries) {
        const bool match_primary   = item == primary_terminator;
        const bool match_secondary = item == secondary_terminator;
        if (match_primary || match_secondary) {
            log_selection->trace("   T. {}", item->describe());
            selection.push_back(item);
            between_terminators = !between_terminators;
            primary_terminator   = m_primary_terminator;
            secondary_terminator = m_secondary_terminator;
            continue;
        }
        if (between_terminators) {
            log_selection->trace("    + {}", item->describe());
            selection.push_back(item);
        } else {
            log_selection->trace("    - {}", item->describe());
        }
    }
    if (selection.empty()) {
        m_entries.clear();
        return;
    }

    // Scope the range to the hosts its entries came from (one tree feeds the
    // entries per frame): items selected in other hosts (other scenes, the
    // content library) are preserved instead of being replaced wholesale.
    std::vector<erhe::Item_host*> entry_hosts;
    for (const std::shared_ptr<erhe::Item_base>& item : m_entries) {
        erhe::Item_host* const host = item ? item->get_item_host() : nullptr;
        if (std::find(entry_hosts.begin(), entry_hosts.end(), host) == entry_hosts.end()) {
            entry_hosts.push_back(host);
        }
    }
    std::vector<std::shared_ptr<erhe::Item_base>> final_selection;
    for (const std::shared_ptr<erhe::Item_base>& item : m_selection.get_selected_items()) {
        erhe::Item_host* const host = item ? item->get_item_host() : nullptr;
        if (std::find(entry_hosts.begin(), entry_hosts.end(), host) == entry_hosts.end()) {
            final_selection.push_back(item);
        }
    }
    final_selection.insert(final_selection.end(), selection.begin(), selection.end());

    // The secondary terminator is the item the user clicked last, so it is
    // the active item of the range (doc/editor/active_item.md D3.2).
    m_selection.set_selection(final_selection, m_secondary_terminator);
    m_entries.clear();
}

void Range_selection::reset()
{
    log_selection->trace("resetting range selection");
    if (m_primary_terminator && m_secondary_terminator) {
        m_selection.clear_selection();
    }
    m_primary_terminator.reset();
    m_secondary_terminator.reset();
}

void Range_selection::reset(erhe::Item_host* host)
{
    const bool primary_hosted   = m_primary_terminator   && m_selection.is_hosted_or_defined_by(*m_primary_terminator,   host);
    const bool secondary_hosted = m_secondary_terminator && m_selection.is_hosted_or_defined_by(*m_secondary_terminator, host);
    if (!primary_hosted && !secondary_hosted) {
        return; // range (if any) belongs to another host - leave it alone
    }
    log_selection->trace("resetting range selection for host");
    if (m_primary_terminator && m_secondary_terminator) {
        m_selection.clear_selection(host);
    }
    m_primary_terminator.reset();
    m_secondary_terminator.reset();
}

void Range_selection::reset_terminators_for_host(erhe::Item_host* host)
{
    const bool primary_hosted   = m_primary_terminator   && m_selection.is_hosted_or_defined_by(*m_primary_terminator,   host);
    const bool secondary_hosted = m_secondary_terminator && m_selection.is_hosted_or_defined_by(*m_secondary_terminator, host);
    if (!primary_hosted && !secondary_hosted) {
        return;
    }
    log_selection->trace("resetting range selection terminators for host");
    m_primary_terminator.reset();
    m_secondary_terminator.reset();
    m_edited = false;
}

#pragma endregion Range_selection

#pragma region Commands
Viewport_select_command::Viewport_select_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Selection.viewport_select"}
    , m_context{app_context}
{
}

void Viewport_select_command::try_ready()
{
    if (m_context.selection->on_viewport_select_try_ready()) {
        log_selection->trace("Selection set ready");
        set_ready();
    } else {
        log_selection->trace("Not setting selection ready");
    }
}

auto Viewport_select_command::try_call() -> bool
{
    if (get_command_state() != erhe::commands::State::Ready) {
        log_selection->trace("Selection not in ready state");
        return false;
    }

    const bool consumed = m_context.selection->on_viewport_select();
    set_inactive();
    return consumed;
}

//

Viewport_select_toggle_command::Viewport_select_toggle_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Selection.viewport_select_toggle"}
    , m_context{app_context}
{
}

void Viewport_select_toggle_command::try_ready()
{
    if (m_context.selection->on_viewport_select_try_ready()) {
        set_ready();
    }
}

auto Viewport_select_toggle_command::try_call() -> bool
{
    if (get_command_state() != erhe::commands::State::Ready) {
        log_selection->trace("Selection not in ready state");
        return false;
    }

    const bool consumed = m_context.selection->on_viewport_select_toggle();
    set_inactive();
    return consumed;
}

//

Viewport_select_xr_command::Viewport_select_xr_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Selection.viewport_select_xr"}
    , m_context{app_context}
{
}

void Viewport_select_xr_command::try_ready()
{
    if (m_context.selection->on_viewport_select_try_ready()) {
        set_ready();
    }
}

auto Viewport_select_xr_command::try_call() -> bool
{
    if (get_command_state() != erhe::commands::State::Ready) {
        return false;
    }
    const bool consumed = m_context.selection->on_viewport_select_xr();
    set_inactive();
    return consumed;
}

//

namespace {

// Whether the deselect and restore keys are refused now (doc/editor/selection.md "Deselecting everything").
[[nodiscard]] auto is_selection_key_refused(App_context& context) -> bool
{
    // These windows and the graph editors have uses of their own for the key.
    const bool is_taken =
        ((context.animation_window != nullptr) && context.animation_window->owns_delete_key()) ||
        ((context.timeline_window  != nullptr) && context.timeline_window->has_focus()) ||
        (context.selection->get_edit_focus_graph_editor() != nullptr);
    // A drag works on what is selected; a press that has not moved yet may become one.
    const bool is_pressed = (context.commands->get_active_mouse_command() != nullptr) || (context.commands->last_mouse_button_bits() != 0u);
    return is_taken || is_pressed;
}

} // anonymous namespace

Selection_clear_command::Selection_clear_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Selection.clear"}
    , m_context{app_context}
{
}

auto Selection_clear_command::try_call_with_input(erhe::commands::Input_arguments&) -> bool
{
    return !is_selection_key_refused(m_context) && try_call();
}

auto Selection_clear_command::is_key_fallback() const -> bool
{
    return true;
}

auto Selection_clear_command::try_call() -> bool
{
    return m_context.selection->deselect_all();
}

//

Selection_restore_command::Selection_restore_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Selection.restore"}
    , m_context{app_context}
{
}

auto Selection_restore_command::try_call_with_input(erhe::commands::Input_arguments&) -> bool
{
    return !is_selection_key_refused(m_context) && try_call();
}

auto Selection_restore_command::is_key_fallback() const -> bool
{
    return true;
}

auto Selection_restore_command::try_call() -> bool
{
    return m_context.selection->restore_last_selection();
}

//

Selection_delete_command::Selection_delete_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Selection.delete"}
    , m_context{app_context}
{
}

auto Selection_delete_command::try_call_with_input(erhe::commands::Input_arguments&) -> bool
{
    if ((m_context.animation_window != nullptr) && m_context.animation_window->owns_delete_key()) {
        m_context.animation_window->delete_selected_keys();
        return true;
    }
    // The key belongs to the clips of a focused Timeline window, never to the scene's selection behind it.
    if ((m_context.timeline_window != nullptr) && m_context.timeline_window->has_focus()) {
        m_context.timeline_window->delete_selected_clips();
        return true;
    }
    return try_call();
}

auto Selection_delete_command::try_call() -> bool
{
    // A graph editor holding the edit focus takes Delete for its own selection, never the scene's.
    Graph_editor_window_base* const graph_editor = m_context.selection->get_edit_focus_graph_editor();
    if (graph_editor != nullptr) {
        return graph_editor->delete_selected_items();
    }
    // With a live selection in a mesh component mode the Delete key belongs to
    // Geometry.Delete.Selected (Operations), which deletes the components.
    if ((m_context.mesh_component_selection != nullptr) && m_context.mesh_component_selection->has_live_mode_selection()) {
        return false;
    }
    // With selected curve points the Delete key belongs to Curve.remove_points.
    if ((m_context.curve_tool != nullptr) && m_context.curve_tool->has_point_selection()) {
        return false;
    }
    return m_context.selection->delete_selection();
}

//

Selection_cut_command::Selection_cut_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Selection.cut"}
    , m_context{app_context}
{
}

auto Selection_cut_command::try_call() -> bool
{
    Graph_editor_window_base* const graph_editor = m_context.selection->get_edit_focus_graph_editor();
    if (graph_editor != nullptr) {
        return graph_editor->cut_selected_items();
    }
    // With a live selection in a mesh component mode Ctrl+X belongs to
    // Geometry.Dissolve.Selected (Operations), which dissolves the components.
    if ((m_context.mesh_component_selection != nullptr) && m_context.mesh_component_selection->has_live_mode_selection()) {
        return false;
    }
    return m_context.selection->cut_selection();
}

//

Selection_copy_command::Selection_copy_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Selection.copy"}
    , m_context{app_context}
{
}

auto Selection_copy_command::try_call() -> bool
{
    Graph_editor_window_base* const graph_editor = m_context.selection->get_edit_focus_graph_editor();
    if (graph_editor != nullptr) {
        return graph_editor->copy_selected_items();
    }
    return m_context.selection->copy_selection();
}

//

Selection_duplicate_command::Selection_duplicate_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Selection.duplicate"}
    , m_context{app_context}
{
}

auto Selection_duplicate_command::try_call() -> bool
{
    Graph_editor_window_base* const graph_editor = m_context.selection->get_edit_focus_graph_editor();
    if (graph_editor != nullptr) {
        return graph_editor->duplicate_selected_items();
    }
    return m_context.selection->duplicate_selection();
}

//

Selection_group_command::Selection_group_command(erhe::commands::Commands& commands, App_context& app_context)
    : Command  {commands, "Selection.group"}
    , m_context{app_context}
{
}

auto Selection_group_command::try_call() -> bool
{
    Graph_editor_window_base* const graph_editor = m_context.selection->get_edit_focus_graph_editor();
    return (graph_editor != nullptr) && graph_editor->group_selected_items();
}


#pragma endregion Commands

Selection_tool::Selection_tool(App_context& app_context, Icon_set& icon_set, Tools& tools)
    : Tool{app_context, tools, Tool_flags::toolbox | Tool_flags::secondary}
{
    ERHE_PROFILE_FUNCTION();

    set_base_priority  (c_priority);
    set_description    ("Selection Tool");
    set_icon           (icon_set.custom_icons, icon_set.icons.select);
}

Selection::Selection(erhe::commands::Commands& commands, App_context& context, App_message_bus& app_message_bus)
    : m_context                       {context}
    , m_viewport_select_command       {commands, context}
    , m_viewport_select_toggle_command{commands, context}
    , m_viewport_select_xr_command    {commands, context}
    , m_clear_command                 {commands, context}
    , m_restore_command               {commands, context}
    , m_delete_command                {commands, context}
    , m_cut_command                   {commands, context}
    , m_copy_command                  {commands, context}
    , m_duplicate_command             {commands, context}
    , m_group_command                 {commands, context}
    , m_range_selection               {*this}
    , m_last_deselected               {std::make_unique<Selection_snapshot>()}
{
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message& message) {
            on_items_removed(*message.removed.get());
        }
    );
    commands.register_command            (&m_viewport_select_command);
    commands.register_command            (&m_delete_command);
    commands.register_command            (&m_clear_command);
    commands.register_command            (&m_restore_command);
    commands.register_command            (&m_viewport_select_xr_command);
    commands.register_command            (&m_cut_command);
    commands.register_command            (&m_copy_command);
    commands.register_command            (&m_duplicate_command);
    commands.register_command            (&m_group_command);
    commands.bind_command_to_mouse_button(&m_viewport_select_command, erhe::window::Mouse_button_left, erhe::commands::Button_trigger::Button_released);
    commands.bind_command_to_key         (&m_clear_command,           erhe::window::Key_escape,        erhe::commands::Button_trigger::Button_pressed, 0u);
    commands.bind_command_to_key         (&m_restore_command,         erhe::window::Key_escape,        erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_shift);
    commands.bind_command_to_key         (&m_delete_command,          erhe::window::Key_delete);
    commands.bind_command_to_key         (&m_cut_command,             erhe::window::Key_x,             erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.bind_command_to_key         (&m_copy_command,            erhe::window::Key_insert,        erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.bind_command_to_key         (&m_copy_command,            erhe::window::Key_c,             erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.bind_command_to_key         (&m_duplicate_command,       erhe::window::Key_d,             erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);
    commands.bind_command_to_key         (&m_group_command,           erhe::window::Key_g,             erhe::commands::Button_trigger::Button_pressed, erhe::window::Key_modifier_bit_ctrl);

    commands.bind_command_to_menu(&m_clear_command,     "Edit.Clear Selection");
    commands.bind_command_to_menu(&m_restore_command,   "Edit.Restore Last Selection");
    commands.bind_command_to_menu(&m_delete_command,    "Edit.Delete");
    commands.bind_command_to_menu(&m_cut_command,       "Edit.Cut");
    commands.bind_command_to_menu(&m_copy_command,      "Edit.Copy");
    commands.bind_command_to_menu(&m_duplicate_command, "Edit.Duplicate");
    commands.bind_command_to_menu(&m_duplicate_command, "Edit.Paster");

    m_hover_scene_view_subscription = app_message_bus.hover_scene_view.subscribe(
        [&](Hover_scene_view_message& message) {
            m_hover_scene_view = message.scene_view;
            if ((message.scene_view != nullptr) && m_active_scene_root.expired()) {
                const std::shared_ptr<Scene_root> scene_root = get_active_scene_root();
                if (m_announced_active_scene_root.lock() != scene_root) {
                    m_announced_active_scene_root = scene_root;
                    m_context.app_message_bus->active_scene.send_message(
                        Active_scene_changed_message{
                            .scene_root = scene_root,
                            .cause      = Active_scene_changed_message::Cause::hover_fallback
                        }
                    );
                }
            }
        }
    );

    m_viewport_select_command.set_host(this);
    m_viewport_select_xr_command.set_host(this);
    m_clear_command.set_host(this);
    m_restore_command.set_host(this);
    m_delete_command.set_host(this);
}

Selection::~Selection() noexcept = default;

#if defined(ERHE_XR_LIBRARY_OPENXR)
void Selection::setup_xr_bindings(erhe::commands::Commands& commands, Headset_view& headset_view)
{
    erhe::xr::Headset* headset = headset_view.get_headset();
    if (headset == nullptr) {
        return;
    }
    // The left controller's X is the headset's move-down button
    // (Headset_view::update_fixed_step()), not a select.
    erhe::xr::Xr_actions* xr_right = headset->get_actions_right();
    if (xr_right != nullptr) {
        commands.bind_command_to_xr_boolean_action(&m_viewport_select_command,        xr_right->trigger_click, erhe::commands::Button_trigger::Button_pressed);
        commands.bind_command_to_xr_boolean_action(&m_viewport_select_xr_command,     xr_right->a_click,       erhe::commands::Button_trigger::Button_pressed);
    }
}
#endif

void Selection_tool::handle_priority_update(int old_priority, int new_priority)
{
    if (new_priority < old_priority) {
        m_context.selection->clear_selection();
    }
}

auto Selection::get_selected_items() const -> const std::vector<std::shared_ptr<erhe::Item_base>>&
{
    return m_selection;
}

auto Selection::get_selection_key() const -> uint64_t
{
    return m_selection_key;
}

auto Selection::get_hosted_selection(erhe::Item_host* host) -> const std::vector<std::shared_ptr<erhe::Item_base>>&
{
    std::vector<std::shared_ptr<erhe::Item_base>>& bucket = m_hosted_selection[host];
    bucket.clear();
    for (const std::shared_ptr<erhe::Item_base>& item : m_selection) {
        if (item && (item->get_item_host() == host)) {
            bucket.push_back(item);
        }
    }
    return bucket;
}

auto Selection::clear_selection(erhe::Item_host* host, const Active_item active_item) -> bool
{
    Scoped_selection_change selection_change{*this};

    // A closing scene must not leave its item active; every other caller
    // (a plain click, a scoped re-selection) keeps it (doc/editor/active_item.md D2).
    if (active_item == Active_item::forget_hosted) {
        const std::shared_ptr<erhe::Item_base> current_active = m_active_item.lock();
        if (current_active && is_hosted_or_defined_by(*current_active, host)) {
            write_active_item({});
        }
        forget_deselected([this, host](const erhe::Item_base& item) { return is_hosted_or_defined_by(item, host); });
    }

    bool removed_any{false};
    auto i = m_selection.begin();
    while (i != m_selection.end()) {
        const std::shared_ptr<erhe::Item_base>& item = *i;
        if (item && is_hosted_or_defined_by(*item, host)) {
            item->set_selected(false);
            i = m_selection.erase(i);
            removed_any = true;
        } else {
            ++i;
        }
    }

    // Reset range terminators for this host even when nothing was selected:
    // terminators are strong references set independently of the selection
    // (tree shift-click), so a stale pair must not outlive its host scene.
    m_range_selection.reset_terminators_for_host(host);
    // The host's get_hosted_selection() bucket goes with it: a closing
    // scene's bucket would otherwise keep its items alive under a dead key
    // until the same pointer is queried again.
    m_hosted_selection.erase(host);

    if (removed_any) {
        log_selection->trace("Cleared selection for host {}", (host != nullptr) ? host->get_host_name() : "(none)");
#if !defined(NDEBUG)
        sanity_check();
#endif
    }
    return removed_any;
}

auto Selection::is_hosted_or_defined_by(const erhe::Item_base& item, const erhe::Item_host* host) const -> bool
{
    if (m_context.asset_manager != nullptr) {
        return m_context.asset_manager->is_hosted_or_defined_by(item, host);
    }
    return item.get_item_host() == host;
}

auto Selection::get_active_scene_root() -> std::shared_ptr<Scene_root>
{
    std::shared_ptr<Scene_root> active_scene_root = m_active_scene_root.lock();
    if (active_scene_root) {
        return active_scene_root;
    }

    // Fallbacks: last hovered scene view's scene, then the single open scene.
    if (m_context.scene_views != nullptr) {
        const std::shared_ptr<Viewport_scene_view> last_scene_view = m_context.scene_views->last_scene_view();
        if (last_scene_view) {
            const std::shared_ptr<Scene_root> scene_root = last_scene_view->get_scene_root();
            if (scene_root) {
                return scene_root;
            }
        }
    }
    if (m_context.app_scenes != nullptr) {
        return m_context.app_scenes->get_single_scene_root();
    }
    return {};
}

void Selection::set_active_scene_root(const std::shared_ptr<Scene_root>& scene_root)
{
    if (m_active_scene_root.lock() == scene_root) {
        return;
    }
    m_active_scene_root = scene_root;
    m_announced_active_scene_root = scene_root;
    m_context.app_message_bus->active_scene.send_message(
        Active_scene_changed_message{
            .scene_root = scene_root
        }
    );
}

void Selection::on_scene_closed(const Scene_root& closed_scene_root)
{
    const std::shared_ptr<Scene_root> active_scene_root = m_active_scene_root.lock();
    if (active_scene_root && (active_scene_root.get() != &closed_scene_root)) {
        return;
    }
    // The fallback would otherwise switch scenes unannounced as the open scenes change (doc/editor/selection.md).
    m_active_scene_root.reset();
    const std::shared_ptr<Scene_root> successor = get_active_scene_root();
    ERHE_VERIFY(successor.get() != &closed_scene_root);
    m_active_scene_root = successor;
    m_announced_active_scene_root = successor;
    m_context.app_message_bus->active_scene.send_message(
        Active_scene_changed_message{
            .scene_root = successor
        }
    );
}

auto Selection::is_command_reference_host(const erhe::Item_base& item) -> bool
{
    erhe::Item_host* const host = item.get_item_host();
    if (host == nullptr) {
        return true;
    }
    return host == static_cast<erhe::Item_host*>(get_active_scene_root().get());
}

auto Selection::get_command_target_selection() -> const std::vector<std::shared_ptr<erhe::Item_base>>&
{
    Scene_root* const active_scene_root = get_active_scene_root().get();
    m_command_target_selection.clear();
    for (const std::shared_ptr<erhe::Item_base>& item : m_selection) {
        erhe::Item_host* const host = item ? item->get_item_host() : nullptr;
        if ((host == nullptr) || (host == static_cast<erhe::Item_host*>(active_scene_root))) {
            m_command_target_selection.push_back(item);
        }
    }
    return m_command_target_selection;
}

auto Selection::delete_selection() -> bool
{
    return delete_items(get_command_target_selection());
}

auto Selection::delete_scene_selection(Scene_root& scene_root) -> bool
{
    return delete_items(get_hosted_selection(static_cast<erhe::Item_host*>(&scene_root)));
}

void Selection::set_edit_focus_scene()
{
    m_edit_focus_graph_editor = nullptr;
}

void Selection::set_edit_focus_graph_editor(Graph_editor_window_base& window)
{
    m_edit_focus_graph_editor = &window;
}

void Selection::on_graph_editor_destroyed(const Graph_editor_window_base& window)
{
    if (m_edit_focus_graph_editor == &window) {
        m_edit_focus_graph_editor = nullptr;
    }
}

auto Selection::is_scene_edit_focus() const -> bool
{
    return (m_edit_focus_graph_editor == nullptr) && ((m_context.timeline_window == nullptr) || !m_context.timeline_window->has_focus());
}

auto Selection::is_scene_delete_key_target() const -> bool
{
    return is_scene_edit_focus() && ((m_context.animation_window == nullptr) || !m_context.animation_window->owns_delete_key());
}

auto Selection::get_edit_focus_graph_editor() const -> Graph_editor_window_base*
{
    return m_edit_focus_graph_editor;
}

auto Selection::delete_items(const std::vector<std::shared_ptr<erhe::Item_base>>& items) -> bool
{
    m_context.operation_stack->end_parameter_preview();
    const std::shared_ptr<Operation> op = make_delete_operation(items);
    if (!op) {
        return false;
    }
    m_context.operation_stack->queue(op);
    return true;
}

namespace {

// A terrain leaves with its parts, a Graph Texture with its bakes, in one remove
// (doc/editor/terrain.md "Structure", doc/editor/texture_graph.md).
[[nodiscard]] auto removes_with_subtree(const erhe::Hierarchy& item) -> bool
{
    return (dynamic_cast<const Terrain*>(&item) != nullptr) || (dynamic_cast<const Graph_texture*>(&item) != nullptr);
}

}

auto Selection::make_delete_operation(const std::vector<std::shared_ptr<erhe::Item_base>>& items) -> std::shared_ptr<Operation>
{
    if (items.empty()) {
        return {};
    }

    Compound_operation::Parameters compound_parameters;
    std::vector<std::shared_ptr<erhe::Item_base>> recursive_selection;

    // Collect an item and its subtree for deletion. lock_edit items and their
    // subtrees are skipped (locked items survive deletion of an ancestor),
    // with one exception: a prefab instance is always deleted as a whole. Its
    // interior is sealed with lock_edit (seal_instance_subtree) to make it
    // non-editable, not to protect it from deleting the instance, so below a
    // node carrying a composition arc everything is collected
    // unconditionally. (The previous for_each<Hierarchy> collection had abort
    // semantics: the first locked item ended the whole traversal, leaving
    // even unlocked siblings uncollected.)
    // An item given beside one of its ancestors is collected once, with whichever reaches it first.
    std::unordered_set<const erhe::Item_base*> collected;
    std::function<void(erhe::Hierarchy&, bool)> collect_item =
        [&recursive_selection, &collected, &collect_item](erhe::Hierarchy& item, bool inside_prefab_instance) {
        if (!inside_prefab_instance && item.is_lock_edit()) {
            return; // Skip locked items and their children
        }
        // Editor-generated bone proxies are not content; Bone_visualization
        // owns their lifetime through skin register/unregister. Recording one
        // in a delete would make undo resurrect it NEXT TO the fresh proxy the
        // re-registered skin creates, duplicating proxies on every
        // delete+undo cycle.
        if ((item.get_flag_bits() & editor::Editor_item_flags::bone_proxy) != 0) {
            return;
        }
        if (!collected.insert(&item).second) {
            return;
        }
        recursive_selection.push_back(item.shared_from_this());
        if (removes_with_subtree(item)) {
            return;
        }
        bool collect_subtree_unconditionally = inside_prefab_instance;
        if (is_instance_carrier(item)) {
            collect_subtree_unconditionally = true;
        }
        for (const std::shared_ptr<erhe::Hierarchy>& child : item.get_children()) {
            collect_item(*child, collect_subtree_unconditionally);
        }
    };
    for (const std::shared_ptr<erhe::Item_base>& item : items) {
        if (item->is_lock_edit()) {
            continue;
        }
        // A reference instance protects its structure in both formats
        // (doc/erhe/usd_compatibility_design.md X2): an item inside an instance is
        // skipped with the reason, while the carrier itself deletes its
        // whole subtree below.
        const std::optional<std::string> structure_refusal = instance_structure_refusal(*item);
        if (structure_refusal.has_value()) {
            log_selection->info("Delete refused: {}", structure_refusal.value());
            continue;
        }
        const std::shared_ptr<erhe::Hierarchy> hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(item);
        // A delete removes the item from the parent it hangs off, so an item
        // with no parent has nothing to be removed from. A content-library
        // resource is a prim of the scene's tree
        // (doc/erhe/usd_compatibility_design.md U4), so a selected material is
        // deleted here like any other prim - through the same operation, with
        // the same items_removed announcement.
        if (!hierarchy || !hierarchy->get_parent().lock()) {
            continue;
        }
        collect_item(*hierarchy, false);
    }

    // Sort deepest first
    std::sort(
        recursive_selection.begin(),
        recursive_selection.end(),
        [](const std::shared_ptr<erhe::Item_base>& lhs, const std::shared_ptr<erhe::Item_base>& rhs)
        {
            const std::shared_ptr<erhe::Hierarchy> lhs_hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(lhs);
            const std::shared_ptr<erhe::Hierarchy> rhs_hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(rhs);
            size_t lhs_depth = lhs_hierarchy ? lhs_hierarchy->get_depth() : 0;
            size_t rhs_depth = rhs_hierarchy ? rhs_hierarchy->get_depth() : 0;
            return lhs_depth > rhs_depth;
        }
    );

    for (auto& item : recursive_selection) {
        // TODO
        const auto hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(item);
        if (!hierarchy) {
            continue;
        }

        compound_parameters.operations.push_back(
            std::make_shared<Item_insert_remove_operation>(
                Item_insert_remove_operation::Parameters{
                    .context  = m_context,
                    .item     = hierarchy,
                    .parent   = hierarchy->get_parent().lock(),
                    .mode     = Item_insert_remove_operation::Mode::remove,
                    .children = removes_with_subtree(*hierarchy)
                        ? Item_remove_children::keep
                        : Item_remove_children::promote
                }
            )
        );
    }
    if (compound_parameters.operations.empty()) {
        return {};
    }
    return std::make_shared<Compound_operation>(std::move(compound_parameters));
}

auto Selection::cut_selection() -> bool
{
    const std::vector<std::shared_ptr<erhe::Item_base>>& target_selection = get_command_target_selection();
    if (target_selection.empty()) {
        return false;
    }

    // The clipboard holds only what can be cloned at paste.
    for (const std::shared_ptr<erhe::Item_base>& item : target_selection) {
        const std::optional<std::string> refusal = copy_refusal(*item);
        if (refusal.has_value()) {
            log_selection->info("Cut refused: {}", refusal.value());
            return false;
        }
    }
    m_context.operation_stack->end_parameter_preview();
    m_context.clipboard->copy_items(target_selection);
    return delete_selection();
}

auto Selection::copy_selection() -> bool
{
    if (m_selection.empty()) {
        return false;
    }

    m_context.operation_stack->end_parameter_preview();
    std::vector<std::shared_ptr<erhe::Item_base>> copied;
    for (const auto& item : m_selection) {
        const std::optional<std::string> refusal = copy_refusal(*item);
        if (refusal.has_value()) {
            log_selection->info("Copy refused: {}", refusal.value());
            continue;
        }
        copied.push_back(item);
    }
    if (copied.empty()) {
        return false;
    }
    m_context.clipboard->copy_items(copied);
    return true;
}

auto Selection::duplicate_selection() -> bool
{
    const std::vector<std::shared_ptr<erhe::Item_base>>& target_selection = get_command_target_selection();
    if (target_selection.empty()) {
        return false;
    }

    m_context.operation_stack->end_parameter_preview();
    Compound_operation::Parameters compound_parameters{};
    std::vector<Hierarchy_copy>    copies;

    for (const auto& item : target_selection) {
        const auto& hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(item);
        // A duplicate is inserted next to the source, so a source with no
        // parent has nowhere to put one.
        if (hierarchy && hierarchy->get_parent().lock()) {
            // Clones keep the source name; a duplicate wants a
            // distinguishing name, so rename the duplicate root here. The
            // attach then makes it sibling-unique (M2).
            // erhe::Item_kind::not_clonable: a Brush shares an immutable payload and a graph asset owns its node graph.
            const std::optional<std::string> refusal = copy_refusal(*hierarchy);
            if (refusal.has_value()) {
                log_selection->info("Duplicate refused: {}", refusal.value());
                continue;
            }
            const std::shared_ptr<erhe::Hierarchy> duplicate = std::dynamic_pointer_cast<erhe::Hierarchy>(hierarchy->clone());
            ERHE_VERIFY(duplicate);
            duplicate->set_name(hierarchy->get_name() + " Copy");
            remap_copied_surface_attachments(*hierarchy, *duplicate);
            copies.push_back(Hierarchy_copy{.source = hierarchy, .copy = duplicate});
            compound_parameters.operations.push_back(
                std::make_shared<Item_insert_remove_operation>(
                    Item_insert_remove_operation::Parameters{
                        .context         = m_context,
                        .item            = duplicate,
                        .parent          = hierarchy->get_parent().lock(),
                        .mode            = Item_insert_remove_operation::Mode::insert,
                        .index_in_parent = hierarchy->get_index_in_parent() + 1
                    }
                )
            );
        }
    }
    if (compound_parameters.operations.empty()) {
        return false;
    }
    if (std::shared_ptr<Operation> links = make_copied_links_operation(find_copied_links(copies)); links) {
        compound_parameters.operations.push_back(std::move(links));
    }
    m_context.operation_stack->queue(
        std::make_shared<Compound_operation>(std::move(compound_parameters))
    );

    return true; // TODO
}

auto Selection::range_selection() -> Range_selection&
{
    return m_range_selection;
}

auto Selection::get(erhe::Item_filter filter, const std::size_t index) -> std::shared_ptr<erhe::Item_base>
{
    std::size_t i = 0;
    for (const auto& item : m_selection) {
        if (filter(item->get_type())) {
            if (i == index) {
                return item;
            } else {
                ++i;
            }
        }
    }
    return {};
}


template <typename T>
[[nodiscard]] auto is_in(const T& item, const std::vector<T>& items) -> bool
{
    return std::find(
        items.begin(),
        items.end(),
        item
    ) != items.end();
}

auto item_set_sort_predicate(const std::shared_ptr<erhe::Item_base>& lhs, const std::shared_ptr<erhe::Item_base>& rhs) -> bool {
    const auto lhs_hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(lhs);
    const auto rhs_hierarchy = std::dynamic_pointer_cast<erhe::Hierarchy>(rhs);
    if (lhs_hierarchy && rhs_hierarchy) {
        const auto lhs_depth = lhs_hierarchy->get_depth();
        const auto rhs_depth = rhs_hierarchy->get_depth();
        if (lhs_depth != rhs_depth) {
            return lhs_depth < rhs_depth;
        }
    }

    const auto lhs_type = lhs->get_type();
    const auto rhs_type = rhs->get_type();
    if (lhs_type != rhs_type) {
        return lhs_type < rhs_type;
    }

    const auto lhs_id = lhs->get_id();
    const auto rhs_id = rhs->get_id();
    return lhs_id < rhs_id;
}

[[nodiscard]] auto get_sorted(const std::vector<std::shared_ptr<erhe::Item_base>>& in_items) -> std::vector<std::shared_ptr<erhe::Item_base>>
{
    std::vector<std::shared_ptr<erhe::Item_base>> out_items = in_items;
    std::sort(out_items.begin(), out_items.end(), item_set_sort_predicate);
    return out_items;
}

auto copy_refusal(const erhe::Item_base& item) -> std::optional<std::string>
{
    std::optional<std::string> part_refusal = terrain_part_refusal(item);
    if (part_refusal.has_value()) {
        return part_refusal;
    }
    if (!item.is_clonable()) {
        return fmt::format("{} '{}' is not clonable, so it is not copied", item.get_type_name(), item.get_name());
    }
    // A clone leaves out the children that have no clone, so a subtree holding one is not copied either.
    const erhe::Hierarchy* const hierarchy = dynamic_cast<const erhe::Hierarchy*>(&item);
    if (hierarchy != nullptr) {
        for (const std::shared_ptr<erhe::Hierarchy>& child : hierarchy->get_children()) {
            std::optional<std::string> child_refusal = copy_refusal(*child);
            if (child_refusal.has_value()) {
                return fmt::format("'{}' is not copied because of an item it holds: {}", item.get_name(), child_refusal.value());
            }
        }
    }
    return {};
}

auto get_selectable(const std::shared_ptr<erhe::Item_base>& item) -> std::shared_ptr<erhe::Item_base>
{
    if (!item) {
        return item;
    }
    // A scene node that left its scene (held by the undo history) is not selectable.
    const erhe::scene::Xformable* const xformable = dynamic_cast<const erhe::scene::Xformable*>(item.get());
    if ((xformable != nullptr) && (xformable->get_item_host() == nullptr)) {
        return {};
    }
    // A terrain's chunk or material stands for the terrain (doc/editor/terrain.md "Structure").
    Terrain* const terrain = find_part_terrain(*item);
    if (terrain != nullptr) {
        return get_selectable(terrain->shared_from_this());
    }
    const std::shared_ptr<erhe::scene::Node> layout = find_locking_kit_layout(*item);
    return layout ? std::shared_ptr<erhe::Item_base>{layout} : item;
}

void Selection::set_selection(const std::vector<std::shared_ptr<erhe::Item_base>>& selection)
{
    // The last listed item is the active item (doc/editor/active_item.md D3.2);
    // an empty selection names none, which keeps the current active item.
    set_selection(selection, selection.empty() ? std::shared_ptr<erhe::Item_base>{} : selection.back());
}

void Selection::set_selection(
    const std::vector<std::shared_ptr<erhe::Item_base>>& selection_in,
    const std::shared_ptr<erhe::Item_base>&              active_in
)
{
    Scoped_selection_change selection_change{*this};

    // Children of locked kit layout nodes stand for their layout node, each item once; nodes in no scene are dropped.
    const bool redirects = std::any_of(
        selection_in.begin(), selection_in.end(),
        [](const std::shared_ptr<erhe::Item_base>& item) -> bool { return get_selectable(item) != item; }
    );
    std::vector<std::shared_ptr<erhe::Item_base>> redirected;
    if (redirects) {
        for (const std::shared_ptr<erhe::Item_base>& item : selection_in) {
            const std::shared_ptr<erhe::Item_base> selectable = get_selectable(item);
            if (selectable && (std::find(redirected.begin(), redirected.end(), selectable) == redirected.end())) {
                redirected.push_back(selectable);
            }
        }
    }
    const std::vector<std::shared_ptr<erhe::Item_base>>& selection = redirects ? redirected : selection_in;
    const std::shared_ptr<erhe::Item_base> active = get_selectable(active_in);
    const std::shared_ptr<erhe::Item_base> current_active = m_active_item.lock();
    if (!active && current_active && !get_selectable(current_active)) {
        set_active_item({});
    }

    // Membership of the incoming selection by pointer: Item_tree::select_all()
    // hands in every item of a tree, and a linear scan of `selection` per
    // currently selected item makes deselection quadratic in the selection
    // size.
    m_set_selection_lookup.clear();
    m_set_selection_lookup.reserve(selection.size());
    for (const std::shared_ptr<erhe::Item_base>& item : selection) {
        m_set_selection_lookup.insert(item.get());
    }

    for (auto& item : m_selection) {
        if (item->is_selected() && (m_set_selection_lookup.count(item.get()) == 0)) {
            item->set_selected(false);
        }
    }
    m_set_selection_lookup.clear();
    for (auto& item : selection) {
        item->set_selected(true);
        update_last_selected(item);
    }

    m_selection = selection;

    if (active) {
        set_active_item(active);
    }
}

auto Selection::get_active_item() const -> std::shared_ptr<erhe::Item_base>
{
    return m_active_item.lock();
}

void Selection::write_active_item(const std::shared_ptr<erhe::Item_base>& item)
{
    const std::shared_ptr<erhe::Item_base> old_item = m_active_item.lock();
    if (old_item == item) {
        return;
    }
    if (old_item) {
        old_item->set_flag_bits(editor::Editor_item_flags::active_item, false);
    }
    if (item) {
        item->set_flag_bits(editor::Editor_item_flags::active_item, true);
    }
    m_active_item = item;
}

void Selection::send_active_item_message(
    const std::shared_ptr<erhe::Item_base>& old_item,
    const std::shared_ptr<erhe::Item_base>& new_item
)
{
    if (old_item == new_item) {
        return;
    }
    log_selection->trace(
        "Active item changed from '{}' to '{}'",
        old_item ? old_item->get_name() : "(none)",
        new_item ? new_item->get_name() : "(none)"
    );
    m_context.app_message_bus->active_item.send_message(
        Active_item_changed_message{
            .old_item = old_item,
            .new_item = new_item
        }
    );
}

void Selection::set_active_item(const std::shared_ptr<erhe::Item_base>& item_in)
{
    const std::shared_ptr<erhe::Item_base> item     = get_selectable(item_in);
    const std::shared_ptr<erhe::Item_base> old_item = m_active_item.lock();
    if (old_item == item) {
        return;
    }
    write_active_item(item);

    // While a selection change is open, end_selection_change sends the
    // message, so subscribers observe the selection and the active item in
    // their final state (doc/editor/active_item.md D4).
    if (m_selection_change_depth == 0) {
        send_active_item_message(old_item, item);
    }
}

Scoped_selection_change::Scoped_selection_change(Selection& selection)
    : selection{selection}
{
    selection.begin_selection_change();
}

Scoped_selection_change::~Scoped_selection_change() noexcept
{
    selection.end_selection_change();
}

void Selection::begin_selection_change()
{
    ++m_selection_change_depth;
    if (m_selection_change_depth == 1) {
        m_begin_selection_change_state = m_selection;
        m_active_item_before = m_active_item;
    }
}

void Selection::end_selection_change()
{
    --m_selection_change_depth;
    ERHE_VERIFY(m_selection_change_depth >= 0);
    if (m_selection_change_depth > 0) {
        return;
    }
    const std::shared_ptr<erhe::Item_base> old_active_item = m_active_item_before.lock();
    const std::shared_ptr<erhe::Item_base> new_active_item = m_active_item.lock();
    m_active_item_before.reset();

    const auto sorted_old = get_sorted(m_begin_selection_change_state);
    const auto sorted_new = get_sorted(m_selection);

    Selection_change selection_change;

    std::set_difference(
        sorted_old.begin(), sorted_old.end(),
        sorted_new.begin(), sorted_new.end(),
        std::back_inserter(selection_change.no_longer_selected),
        item_set_sort_predicate
    );

    std::set_difference(
        sorted_new.begin(), sorted_new.end(),
        sorted_old.begin(), sorted_old.end(),
        std::back_inserter(selection_change.newly_selected),
        item_set_sort_predicate
    );

    // Nothing actually changed: no message. Every operation that snapshots
    // and restores the selection around itself - which is every
    // Item_insert_remove_operation, and so every content-library resource
    // insert (doc/erhe/usd_compatibility_design.md U4) - would otherwise dispatch a
    // Selection_message with two empty diff lists, and an import undo would
    // dispatch one per resource.
    if (selection_change.no_longer_selected.empty() && selection_change.newly_selected.empty()) {
        m_begin_selection_change_state.clear();
        m_command_target_selection.clear();
        send_active_item_message(old_active_item, new_active_item);
        return;
    }

    // A selection change in a scene makes that scene the active scene
    // (deselect-only changes do not). Set before broadcasting so
    // Selection_message subscribers observe the up-to-date active scene.
    for (const std::shared_ptr<erhe::Item_base>& item : selection_change.newly_selected) {
        erhe::Item_host* const item_host = item ? item->get_item_host() : nullptr;
        if (item_host == nullptr) {
            continue;
        }
        Scene_root* const scene_root = dynamic_cast<Scene_root*>(item_host);
        if (scene_root != nullptr) {
            set_active_scene_root(scene_root->shared_from_this());
            break;
        }
    }

    m_selection_key = 0;
    for (const std::shared_ptr<erhe::Item_base>& item : m_selection) {
        m_selection_key += combine_property_row_scope(0, item->get_id());
    }

    // One increment per dispatch, so a test can tell a single batched prune
    // from an N-call loop that dispatches N times
    // (doc/editor/import_undo_reference_clearing.md).
    ++m_selection_change_count;
    // Selecting a mesh is the change site of the on-demand full build of its
    // prepared primitives (doc/editor/async_asset_loading.md "Prepared mesh
    // data"): the mesh component tools, paint, the geometry spreadsheet and
    // the properties all work on the selection.
    request_prepared_full_builds(m_context, selection_change.newly_selected);
    m_context.app_message_bus->selection.send_message(
        Selection_message{
            .selection_change = selection_change
        }
    );

    // Release the scratch contents (capacity kept): the pre-change snapshot
    // and the command-target scratch hold strong references that would
    // otherwise pin items - including a closed scene's content - until the
    // next selection change / command-target query, which may never come.
    m_begin_selection_change_state.clear();
    m_command_target_selection.clear();

    // After the Selection_message, so subscribers of either message observe
    // both in their final state (doc/editor/active_item.md D4).
    send_active_item_message(old_active_item, new_active_item);
}

void Selection::on_items_removed(const Removed_items& removed)
{
    // One batched change, never a remove_from_selection() loop: each of those
    // opens its own Scoped_selection_change, which sorts the whole selection
    // twice and dispatches a Selection_message.
    const bool selection_hit = std::any_of(
        m_selection.begin(),
        m_selection.end(),
        [&removed](const std::shared_ptr<erhe::Item_base>& item) {
            return item && removed.lookup.contains(item.get());
        }
    );
    // The active item lives beside the selection and can be outside it, so
    // it is tested on its own (doc/editor/active_item.md D2). It is weak, but a
    // removed item stays alive in the undo history for redo, so the reference
    // would otherwise survive the removal.
    const std::shared_ptr<erhe::Item_base> active_item = m_active_item.lock();
    const bool active_item_removed = active_item && removed.lookup.contains(active_item.get());

    if (selection_hit || active_item_removed) {
        Scoped_selection_change selection_change{*this};
        if (active_item_removed) {
            write_active_item({});
        }
        if (selection_hit) {
            std::vector<std::shared_ptr<erhe::Item_base>> kept;
            kept.reserve(m_selection.size());
            for (const std::shared_ptr<erhe::Item_base>& item : m_selection) {
                if (item && !removed.lookup.contains(item.get())) {
                    kept.push_back(item);
                }
            }
            // The surviving active item, not the last kept item: a removal is
            // not a selection the user made.
            set_selection(kept, m_active_item.lock());
        }
    }

    // The last-selected entries are weak, but a removed item stays alive in
    // the undo history for redo, so they stay lockable and would be
    // re-resolved into a strong reference by the next frame.
    for (auto i = m_last_selected_by_type.begin(); i != m_last_selected_by_type.end(); ) {
        const std::shared_ptr<erhe::Item_base> item = i->second.lock();
        if (!item || removed.lookup.contains(item.get())) {
            i = m_last_selected_by_type.erase(i);
        } else {
            ++i;
        }
    }
}

auto Selection::get_selection_change_count() const -> std::size_t
{
    return m_selection_change_count;
}

auto Selection::on_viewport_select_try_ready() -> bool
{
    // Defer to the mesh component selection tool while a component mode
    // (Vertex / Edge / Face) is active: in those modes a viewport click
    // selects mesh sub-components instead of whole objects. Object mode
    // leaves object selection untouched, and bone mode is handled below --
    // hence is_mesh_component_mode() rather than a test against object,
    // which would make the bone branch unreachable and leave the click
    // with no owner at all (Mesh_component_selection_tool declines bone).
    if (
        (m_context.mesh_component_selection != nullptr) &&
        is_mesh_component_mode(m_context.mesh_component_selection->get_mode())
    ) {
        return false;
    }

    if (!m_hover_scene_view) {
        log_selection->trace("Selection has no hover scene view");
        return false;
    }

    const auto& content      = m_hover_scene_view->get_hover(Hover_entry::content_slot);
    const auto& tool         = m_hover_scene_view->get_hover(Hover_entry::tool_slot);
    const auto& rendertarget = m_hover_scene_view->get_hover(Hover_entry::rendertarget_slot);
    {
        const std::shared_ptr<erhe::scene::Mesh> content_mesh = content.scene_mesh_weak.lock();
        m_hover_node = content_mesh
            ? std::shared_ptr<erhe::scene::Node>{content_mesh}
            : std::dynamic_pointer_cast<erhe::scene::Node>(content.item_weak.lock());
    }
    m_hover_content = content.valid;
    m_hover_tool    = tool.valid;

    // Bone mode owns the viewport click outright: a hovered bone selects its
    // joint, and empty space clears. Resolving the joint here (rather than at
    // click time) keeps the click path free of the proxy -> joint lookup.
    m_hover_bone_joint.reset();
    if (is_bone_mode()) {
        const auto& bone = m_hover_scene_view->get_hover(Hover_entry::bone_slot);
        const std::shared_ptr<erhe::scene::Mesh> bone_mesh = bone.scene_mesh_weak.lock();
        if (bone.valid && bone_mesh && (m_context.bone_visualization != nullptr)) {
            m_hover_bone_joint = m_context.bone_visualization->get_joint_for_proxy(bone_mesh.get());
        }
        return !m_hover_tool && !rendertarget.valid;
    }

    if (m_hover_content && !m_hover_tool && !rendertarget.valid) {
        log_selection->trace("Can select");
        return true;
    } else {
        if (!m_hover_content) {
            log_selection->trace("Cannot select: Not hovering over content");
        }
        if (m_hover_tool) {
            log_selection->trace("Cannot select: Hovering over tool");
        }
        if (rendertarget.valid) {
            log_selection->trace("Cannot select: Hovering over rendertarget");
        }
    }
    return false;
}

auto Selection::is_bone_mode() const -> bool
{
    return (m_context.mesh_component_selection != nullptr) &&
           (m_context.mesh_component_selection->get_mode() == Mesh_component_mode::bone);
}

auto Selection::on_viewport_select_bone(const bool toggle) -> bool
{
    Scoped_selection_change selection_change{*this};

    const std::shared_ptr<erhe::scene::Node> joint = m_hover_bone_joint.lock();
    if (!joint) {
        if (!toggle) {
            deselect_hovered_scene();
        }
        return true;
    }

    const std::shared_ptr<erhe::Item_base> item = joint;
    const bool was_selected = is_in_selection(item);
    if (toggle) {
        if (was_selected) {
            // Same Ctrl-click rule as the object path (doc/editor/active_item.md D3.4).
            if (m_active_item.lock() != item) {
                set_active_item(item);
            } else {
                remove_from_selection(item);
            }
        } else {
            add_to_selection(item);
        }
        return true;
    }

    if (was_selected) {
        deselect_host_items(joint->get_item_host());
    } else {
        clear_selection(joint->get_item_host());
        add_to_selection(item);
    }
    return true;
}

auto Selection::on_viewport_select() -> bool
{
    if (is_bone_mode()) {
        return on_viewport_select_bone(m_context.input_state->control);
    }

    auto shared_hover_node = m_hover_node.lock();
    if (!shared_hover_node) {
        return false;
    }

    const bool was_selected = is_in_selection(shared_hover_node);
    if (m_context.input_state->control) {
        if (m_hover_content) {
            toggle_node_selection(shared_hover_node, was_selected, false);
            return true;
        }
        return false;
    }

    if (!m_hover_content) {
        deselect_hovered_scene();
    } else {
        select_node_alone(shared_hover_node, was_selected);
    }
    return true;
}

auto Selection::on_viewport_select_toggle() -> bool
{
    if (is_bone_mode()) {
        return on_viewport_select_bone(true);
    }

    auto shared_hover_node = m_hover_node.lock();
    if (!shared_hover_node) {
        return false;
    }

    if (m_hover_content) {
        const bool was_selected = is_in_selection(shared_hover_node);
        toggle_node_selection(shared_hover_node, was_selected, false);
        return true;
    }
    return false;
}

auto Selection::on_viewport_select_xr() -> bool
{
    const bool single =
        (m_context.editor_settings == nullptr) ||
        (m_context.editor_settings->selection.openxr_selection_mode == Xr_selection_mode::single);
    if (!single) {
        return on_viewport_select_toggle();
    }
    if (is_bone_mode()) {
        return on_viewport_select_bone(false);
    }
    const std::shared_ptr<erhe::scene::Node> shared_hover_node = m_hover_node.lock();
    if (!shared_hover_node || !m_hover_content) {
        return false;
    }
    // Clear the scene's selection, then select the node unless it was selected.
    const bool was_selected = is_in_selection(shared_hover_node);
    select_node_alone(shared_hover_node, was_selected);
    return true;
}

auto Selection::clear_selection() -> bool
{
    Scoped_selection_change selection_change{*this};

    if (m_selection.empty()) {
        return false;
    }

    for (const auto& item : m_selection) {
        ERHE_VERIFY(item);
        if (!item) {
            continue;
        }
        item->set_selected(false);
    }

    log_selection->trace("Clearing selection ({} items were selected)", m_selection.size());
    m_selection.clear();
    m_range_selection.reset();
#if !defined(NDEBUG)
    sanity_check();
#endif

    return true;
}

void Selection::deselect_hovered_scene()
{
    // Other scenes and the items in no scene stay selected.
    Scene_root* const hover_scene_root = (m_hover_scene_view != nullptr) ? m_hover_scene_view->get_scene_root().get() : nullptr;
    if (hover_scene_root != nullptr) {
        deselect_host_items(static_cast<erhe::Item_host*>(hover_scene_root));
    } else {
        deselect_items();
    }
}

void Selection::deselect_host_items(erhe::Item_host* const host)
{
    Selection_snapshot before = make_snapshot();
    clear_selection(host);
    remember_deselected(std::move(before));
}

void Selection::select_node_alone(const std::shared_ptr<erhe::scene::Node>& picked, const bool was_selected)
{
    erhe::Item_host* const host = picked->get_item_host();
    Selection_snapshot before = make_snapshot();
    m_range_selection.reset(host);
    toggle_node_selection(picked, was_selected, true);
    // With another node selected in its place it was no deselect.
    if (get_hosted_selection(host).empty()) {
        remember_deselected(std::move(before));
    }
}

auto Selection::deselect_items() -> bool
{
    Selection_snapshot before = make_snapshot();
    const bool had_items = clear_selection();
    remember_deselected(std::move(before));
    return had_items;
}

auto Selection::deselect_all() -> bool
{
    Selection_snapshot before = make_snapshot();
    // Points first: they belong to a selected curve or lattice.
    const bool had_curve_points   = (m_context.curve_tool   != nullptr) && m_context.curve_tool->clear_point_selection();
    const bool had_lattice_points = (m_context.lattice_tool != nullptr) && m_context.lattice_tool->clear_point_selection();
    const bool had_components     = (m_context.mesh_component_selection_tool != nullptr) && m_context.mesh_component_selection_tool->deselect_all();
    const bool had_items          = clear_selection();
    remember_deselected(std::move(before));
    return had_curve_points || had_lattice_points || had_components || had_items;
}

auto Selection::make_snapshot() const -> Selection_snapshot
{
    const auto make_item = [](const std::shared_ptr<erhe::Item_base>& item) -> Selection_snapshot::Item {
        return Selection_snapshot::Item{.item = item, .is_hosted = item && (item->get_item_host() != nullptr)};
    };
    Selection_snapshot snapshot;
    snapshot.items.reserve(m_selection.size());
    for (const std::shared_ptr<erhe::Item_base>& item : m_selection) {
        snapshot.items.push_back(make_item(item));
    }
    snapshot.active_item = make_item(m_active_item.lock());
    if (m_context.mesh_component_selection != nullptr) {
        const Mesh_component_selection& components = *m_context.mesh_component_selection;
        snapshot.component_mode = components.get_mode();
        for (const Mesh_component_entry& entry : components.get_entries()) {
            if (!entry.is_empty() && components.is_live(entry)) {
                snapshot.component_entries.push_back(entry);
            }
        }
    }
    if (m_context.curve_tool != nullptr) {
        snapshot.curve_points = m_context.curve_tool->get_point_selection();
    }
    return snapshot;
}

void Selection::remember_deselected(Selection_snapshot&& before)
{
    const bool lost_items      = m_selection.size() < before.items.size();
    const bool lost_components = !before.component_entries.empty() && m_context.mesh_component_selection->is_empty();
    const bool lost_points     =
        (!before.curve_points.points.empty() || before.curve_points.segment.has_value()) &&
        !m_context.curve_tool->has_point_selection();
    if (lost_items || lost_components || lost_points) {
        *m_last_deselected = std::move(before);
    }
}

auto Selection::get_restorable(const std::weak_ptr<erhe::Item_base>& item, const bool was_hosted) const -> std::shared_ptr<erhe::Item_base>
{
    // The undo history can keep a removed item alive (it has no host then), and a scene whose opening was undone.
    const std::shared_ptr<erhe::Item_base> locked = item.lock();
    if (!locked || (was_hosted && !m_context.app_scenes->is_host_registered(locked->get_item_host()))) {
        return {};
    }
    return locked;
}

void Selection::forget_deselected(const std::function<bool(const erhe::Item_base&)>& is_gone)
{
    const auto is_forgotten = [&is_gone](const Selection_snapshot::Item& entry) -> bool {
        const std::shared_ptr<erhe::Item_base> item = entry.item.lock();
        return !item || is_gone(*item);
    };
    std::erase_if(m_last_deselected->items, is_forgotten);
    if (is_forgotten(m_last_deselected->active_item)) {
        m_last_deselected->active_item = {};
    }
}

auto Selection::restore_last_selection() -> bool
{
    const Selection_snapshot& snapshot = *m_last_deselected;
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    for (const Selection_snapshot::Item& entry : snapshot.items) {
        const std::shared_ptr<erhe::Item_base> item = get_restorable(entry.item, entry.is_hosted);
        if (item) {
            items.push_back(item);
        }
    }
    std::vector<Mesh_component_entry> component_entries;
    for (const Mesh_component_entry& entry : snapshot.component_entries) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = entry.mesh.lock();
        if (mesh && m_context.app_scenes->is_host_registered(mesh->get_item_host()) && m_context.mesh_component_selection->is_live(entry)) {
            component_entries.push_back(entry);
        }
    }
    if (items.empty() && component_entries.empty()) {
        return false; // the present selection stays
    }

    set_selection(items, get_restorable(snapshot.active_item.item, snapshot.active_item.is_hosted));
    if (m_context.mesh_component_selection_tool != nullptr) {
        static_cast<void>(m_context.mesh_component_selection_tool->deselect_all());
        if (!component_entries.empty()) {
            m_context.mesh_component_selection->set_mode(snapshot.component_mode);
            m_context.mesh_component_selection_tool->restore_selection(std::move(component_entries));
        }
    }
    // Last: the curve tool edits the curve once it is selected.
    if (m_context.curve_tool != nullptr) {
        m_context.curve_tool->restore_point_selection(snapshot.curve_points);
    }
    return true;
}

void Selection::toggle_node_selection(const std::shared_ptr<erhe::scene::Node>& picked, const bool was_selected, const bool clear_others)
{
    Scoped_selection_change selection_change{*this};

    using namespace erhe::utility;

    // A card proxy stands in for the subtree its model prim replaced, so a
    // pick of it selects that prim (doc/erhe/usd_compatibility.md, "Draw modes").
    erhe::scene::Node* node = picked.get();
    if ((picked->get_flag_bits() & erhe::Item_flags::draw_mode_proxy) != 0) {
        const std::shared_ptr<erhe::scene::Xformable> owner = picked->get_parent_node();
        if (owner) {
            node = owner.get();
        }
    }
    // A terrain chunk is derived content of its terrain item, so a pick of it selects the item (D6).
    Terrain* const terrain          = find_part_terrain(*picked);
    const bool     terrain_redirect = (terrain != nullptr);
    if (terrain_redirect) {
        node = terrain;
    }

    // Prefab instance subtrees are sealed: picking anything inside an
    // instance selects the outermost instance root instead of the picked
    // picked node. The interior's lock_viewport_selection is part of the seal
    // and must not block that redirection; the redirected target's own lock
    // flags still apply.
    erhe::scene::Node* const prefab_instance_root = get_outermost_prefab_instance_node(node);
    const bool         prefab_redirect = (prefab_instance_root != nullptr) && (prefab_instance_root != node);
    bool               redirected      = prefab_redirect || terrain_redirect;
    erhe::scene::Node* target_node     = prefab_redirect ? prefab_instance_root : node;

    // A child of a locked kit layout node selects the layout node.
    const std::shared_ptr<erhe::scene::Node> layout = find_locking_kit_layout(*target_node);
    if (layout) {
        target_node = layout.get();
        redirected  = true;
    }

    if (!redirected) {
        const bool picked_lock_viewport_select = test_bit_set(picked->get_flag_bits(), editor::Editor_item_flags::lock_viewport_selection);
        if (picked_lock_viewport_select) {
            return;
        }
    }

    const bool node_lock_viewport_select = test_bit_set(target_node->get_flag_bits(), editor::Editor_item_flags::lock_viewport_selection);
    if (node_lock_viewport_select) {
        return;
    }

    const auto item = target_node->shared_from_this();
    const bool effective_was_selected = redirected ? is_in_selection(item) : was_selected;

    bool add{false};
    bool remove{false};
    if (clear_others) {
        // Deselect within the clicked node's scene only; other scenes (and
        // non-hosted items) keep their selection.
        clear_selection(target_node->get_item_host());
        if (!effective_was_selected) {
            add = true;
        }
    } else {
        if (effective_was_selected) {
            // Ctrl-click on a selected item that is not the active one makes
            // it active and leaves the selection alone; on the active one it
            // deselects, and it stays active (doc/editor/active_item.md D3.4).
            if (m_active_item.lock() != item) {
                set_active_item(item);
                return;
            }
            remove = true;
        } else {
            add = true;
        }
    }

    ERHE_VERIFY(!add || !remove);

    if (add) {
        add_to_selection(item);
        m_range_selection.set_terminator(item);
    } else if (remove) {
        remove_from_selection(item);
    }
}

auto Selection::is_in_selection(const std::shared_ptr<erhe::Item_base>& item) const -> bool
{
    if (!item) {
        return false;
    }

    return std::find(m_selection.begin(), m_selection.end(), item) != m_selection.end();
}

auto Selection::add_to_selection(const std::shared_ptr<erhe::Item_base>& item_in) -> bool
{
    Scoped_selection_change selection_change{*this};

    const std::shared_ptr<erhe::Item_base> item = get_selectable(item_in);

    if (!item) {
        if (item_in) {
            log_selection->warn("Not adding '{}' to selection: it is in no scene", item_in->get_name());
        } else {
            log_selection->warn("Trying to add empty item to selection");
        }
        return false;
    }

    update_last_selected(item);

    // Every add makes the item active (doc/editor/active_item.md D3.1): the
    // viewport and hierarchy clicks and MCP select_items all come through here.
    set_active_item(item);

    item->set_selected(true);

    if (!is_in_selection(item)) {
        log_selection->trace("Adding {} to selection", item->get_name());
        m_selection.push_back(item);
        return true;
    }

    log_selection->warn("Adding {} to selection failed - was already in selection", item->get_name());
    return false;
}

auto Selection::remove_from_selection(const std::shared_ptr<erhe::Item_base>& item) -> bool
{
    Scoped_selection_change selection_change{*this};

    if (!item) {
        log_selection->warn("Trying to remove empty item from selection");
        return false;
    }

    item->set_selected(false);

    const auto i = std::remove(m_selection.begin(), m_selection.end(), item);
    if (i != m_selection.end()) {
        log_selection->trace("Removing item {} from selection", item->get_name());
        m_selection.erase(i, m_selection.end());
        return true;
    }

    log_selection->trace("Removing item {} from selection failed - was not in selection", item->get_name());
    return false;
}

void Selection::sanity_check()
{
#if !defined(NDEBUG)
    std::size_t error_count{0};

    const auto& scene_roots = m_context.app_scenes->get_scene_roots();
    for (const auto& scene_root : scene_roots) {
        const auto& scene = scene_root->get_scene();
        scene.for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
            const auto item = std::static_pointer_cast<erhe::Item_base>(node);
            if (
                node->is_selected() &&
                !is_in(item, m_selection)
            ) {
                log_selection->error("Node has selection flag set without being in selection");
                ++error_count;
            } else if (
                !node->is_selected() &&
                is_in(item, m_selection)
            ) {
                log_selection->error("Node does not have selection flag set while being in selection");
                ++error_count;
            }
            if (node->is_selected() && find_locking_kit_layout(*node)) {
                log_selection->error("Node '{}' is selected below a locked kit layout node", node->get_name());
                ++error_count;
            }
            return true;
        });
    }

    // Exactly the active item carries editor::Editor_item_flags::active_item
    // (doc/editor/active_item.md D2).
    const std::shared_ptr<erhe::Item_base> active_item = m_active_item.lock();
    if (active_item && !erhe::utility::test_bit_set(active_item->get_flag_bits(), editor::Editor_item_flags::active_item)) {
        log_selection->error("Active item '{}' does not carry the active_item flag", active_item->get_name());
        ++error_count;
    }
    for (const auto& scene_root : scene_roots) {
        const auto& scene = scene_root->get_scene();
        scene.for_each_node([&](const std::shared_ptr<erhe::scene::Node>& node) {
            const bool has_bit = erhe::utility::test_bit_set(node->get_flag_bits(), editor::Editor_item_flags::active_item);
            if (has_bit && (std::static_pointer_cast<erhe::Item_base>(node) != active_item)) {
                log_selection->error("Node '{}' carries the active_item flag without being the active item", node->get_name());
                ++error_count;
            }
            return true;
        });
    }

    // No duplicates in the selection (each per-host view assumes one entry per item)
    for (std::size_t i = 0, end = m_selection.size(); i < end; ++i) {
        for (std::size_t j = i + 1; j < end; ++j) {
            if (m_selection[i] == m_selection[j]) {
                log_selection->error("Item '{}' is in the selection more than once", m_selection[i] ? m_selection[i]->get_name() : "(null)");
                ++error_count;
            }
        }
    }

    if (error_count > 0) {
        log_selection->error("Selection errors: {}", error_count);
    }
#endif
}

//// void Selection::imgui()
//// {
////     for (const auto& item : m_selection) {
////         if (!item) {
////             ImGui::BulletText("(empty)");
////         } else {
////             ImGui::BulletText(
////                 "%s %s %s",
////                 item->get_type_name(),
////                 item->get_name().c_str(),
////                 item->is_selected() ? "Ok" : "?!"
////             );
////         }
////     }
//// }

void Selection_tool::viewport_toolbar()
{
    const erhe::imgui::Flow_item flow_item{"selection_tool"};
    ImGui::PushID("Selection_tool::viewport_toolbar");
    const auto& icon_set = m_context.icon_set;

    int boost = get_priority_boost();
    const auto mode = boost > 0 ? erhe::imgui::Item_mode::active : erhe::imgui::Item_mode::normal;

    erhe::imgui::begin_button_style(mode);
    const bool button_pressed = icon_set->icon_button(
        ERHE_HASH("select"),
        m_context.icon_set->icons.select
    );
    erhe::imgui::end_button_style(mode);
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip(boost > 0 ? "De-prioritize Selection Tool" : "Prioritize Selection Tool");
    }
    if (button_pressed) {
        set_priority_boost(boost == 0 ? 10 : 0);
    }
    ImGui::PopID();
}

void Selection::update_last_selected(const std::shared_ptr<erhe::Item_base>& item)
{
    // doc/editor/active_item.md D7: the per-type map is kept for exactly the
    // library palette types Material and Brush, which answer "which material /
    // brush is current" - a question the single active item stops answering
    // once the user clicks a node. The remaining readers are
    // get_default_material() (tools/tool.cpp), the Brush_tool brush fallback
    // and the Operations make-mesh material. Every hierarchy-typed reference
    // (Node, Mesh, Hierarchy) reads the active item instead.
    constexpr uint64_t recorded_types = erhe::Item_type::material | editor::Editor_item_types::brush;
    const uint64_t type = item->get_type();
    if ((type & recorded_types) == 0) {
        return;
    }
    m_last_selected_by_type[type] = item;
}

auto Selection::get_last_selected(const uint64_t type) -> std::shared_ptr<erhe::Item_base>
{
    auto i = m_last_selected_by_type.find(type);
    if (i == m_last_selected_by_type.end()) {
        return {};
    }
    std::shared_ptr<erhe::Item_base> item = (*i).second.lock();
    return item;
}

}

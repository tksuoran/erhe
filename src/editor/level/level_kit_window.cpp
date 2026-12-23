#include "level/level_kit_window.hpp"

#include "level/kit_item_payload.hpp"
#include "level/kit_parameter_rows.hpp"
#include "level/kit_piece.hpp"
#include "level/kit_shape_library.hpp"
#include "level/kit_shapes.hpp"
#include "level/kit_thumbnails.hpp"
#include "level/level_kits.hpp"
#include "level/level_queries.hpp"
#include "level/surface_settings_ui.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "brushes/brush_tool.hpp"
#include "config/generated/editor_settings_config.hpp"
#include "editor_log.hpp"
#include "level/kit_shape_edits.hpp"
#include "operations/operation_stack.hpp"
#include "operations/play_gate_scope.hpp"
#include "operations/scene_settings_operation.hpp"
#include "scene/scene_root.hpp"
#include "scene/viewport_scene_view.hpp"
#include "scene/viewport_scene_views.hpp"
#include "tools/selection_tool.hpp"
#include "tools/tools.hpp"

#include "erhe_commands/binding_desc.hpp"
#include "erhe_commands/command.hpp"
#include "erhe_commands/commands.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_item/item.hpp"
#include "erhe_primitive/material.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_scene/curve.hpp"
#include "erhe_scene/mesh.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene/xform.hpp"
#include "erhe_utility/bit_helpers.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/misc/cpp/imgui_stdlib.h>

#include <algorithm>
#include <array>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {

namespace {

void tooltip(const char* text)
{
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", text);
    }
}

constexpr std::array<int, 3> c_rotation_steps{90, 45, 15};

// The side of a shape row's thumbnail, in text lines.
constexpr float c_thumbnail_lines{3.0f};

// The effective bindings of a command as display text, else the command's name.
[[nodiscard]] auto binding_text(const erhe::commands::Commands& commands, const std::string_view command_name) -> std::string
{
    const erhe::commands::Command* const command = commands.find_command(command_name);
    if (command == nullptr) {
        return std::string{command_name};
    }
    std::vector<erhe::commands::Binding_desc> bindings;
    commands.get_effective_bindings(*command, bindings);
    std::string text;
    for (const erhe::commands::Binding_desc& binding : bindings) {
        text += text.empty() ? std::string{} : std::string{" or "};
        text += binding.to_display_string();
    }
    return text.empty() ? std::string{command_name} : text;
}

} // anonymous namespace

Level_kit_window::Level_kit_window(
    erhe::commands::Commands&    commands,
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context,
    App_message_bus&             app_message_bus
)
    : erhe::imgui::Imgui_window{imgui_renderer, imgui_windows, "Level Kit", "level_kit"}
    , m_context     {app_context}
    , m_piece_editor{std::make_shared<Kit_piece_editor>(app_context)}
    , m_layout_editor{app_context}
{
    set_min_size(360.0f, 480.0f);
    set_default_visibility(erhe::imgui::Window_visibility::hidden);
    // Runs inside Commands::tick() when the dispatch tables were rebuilt.
    commands.add_bindings_changed_callback(
        [this]() {
            m_place_hint_dirty = true;
        }
    );
    m_selection_subscription = app_message_bus.selection.subscribe(
        [this](Selection_message&) {
            m_piece_editor->mark_dirty();
            m_group_selection_changed   = true;
            m_replace_selection_changed = true;
            m_connect_selection_changed = true;
            m_shape_lists_dirty         = true; // pieces come and go with it
        }
    );
    m_active_item_subscription = app_message_bus.active_item.subscribe(
        [this](Active_item_changed_message&) {
            m_piece_editor->mark_dirty();
            m_group_selection_changed   = true;
            m_replace_selection_changed = true;
            m_connect_selection_changed = true;
            m_shape_lists_dirty         = true; // pieces come and go with it
        }
    );
    // The Brush tool took the next seed after a placed piece, or a kit slot was activated: the rows show its state.
    m_kit_values_changed_subscription = app_message_bus.kit_values_changed.subscribe(
        [this](Kit_values_changed_message& message) {
            on_kit_values_changed(message.change);
        }
    );
    m_kit_shape_changed_subscription = app_message_bus.kit_shape_changed.subscribe(
        [this](Kit_shape_changed_message& message) {
            on_kit_shape_changed(message);
        }
    );
    m_kit_shape_problems_changed_subscription = app_message_bus.kit_shape_problems_changed.subscribe(
        [this](Kit_shape_problems_changed_message&) {
            m_shape_lists_dirty = true;
        }
    );
    m_close_scene_subscription = app_message_bus.close_scene.subscribe(
        [this](Close_scene_message&) {
            m_shape_lists_scene = nullptr;
            m_new_shape_dirty   = true; // the undo history is gone, and with it what held the id of a deleted shape
        }
    );
    // A connector switch edit, its undo and redo: the Connect rows offer the enabled connectors only (U33).
    m_kit_piece_connectors_changed_subscription = app_message_bus.kit_piece_connectors_changed.subscribe(
        [this](Kit_piece_connectors_changed_message&) {
            m_piece_editor->mark_dirty(); // an attachment write too: the connection rows
            m_connect_selection_changed = true;
        }
    );
    // A parameter change, its undo and redo all send it (Kit_piece_parameters_operation).
    m_mesh_geometry_changed_subscription = app_message_bus.mesh_geometry_changed.subscribe(
        [this](Mesh_geometry_changed_message&) {
            m_piece_editor->mark_dirty();
            m_duplicate_source.reset();
            m_group_selection_changed   = true;
            m_connect_selection_changed = true;
        }
    );
}

void Level_kit_window::imgui()
{
    ERHE_PROFILE_FUNCTION();

    // The dragged kit item lives while a drag payload of its type does.
    const ImGuiPayload* const drag_payload = ImGui::GetDragDropPayload();
    if ((drag_payload == nullptr) || !drag_payload->IsDataType(c_kit_item_payload_type)) {
        m_context.level_kits->end_kit_item_drag();
    }

    const std::shared_ptr<Viewport_scene_view> scene_view =
        (m_context.scene_views != nullptr) ? m_context.scene_views->last_scene_view() : std::shared_ptr<Viewport_scene_view>{};
    const std::shared_ptr<Scene_root> scene_root = scene_view ? scene_view->get_scene_root() : std::shared_ptr<Scene_root>{};
    if (!scene_root) {
        ImGui::TextUnformatted("Scene: none");
        ImGui::TextWrapped("The window acts on the scene of the last hovered viewport: hover a viewport.");
        return;
    }
    ImGui::Text("Scene: %s", scene_root->get_name().c_str());
    tooltip("The scene of the last hovered viewport; the shape defaults follow its module and wall height.");

    m_play_hold = m_context.operation_stack->get_play_hold(); // asked once per frame
    level_settings_imgui(*scene_root);
    shapes_imgui(scene_root);
    place_parameters_imgui(*scene_root);
    placement_settings_imgui();
    selection_imgui(scene_root);
    layout_imgui(scene_root);
    group_imgui(scene_root);
    spatial_queries_imgui(scene_root);
    delete_shape_popup();
}

void Level_kit_window::edit_tooltip(const char* const text) const
{
    if (m_play_hold != Play_hold::playing) {
        tooltip(text); // during a play the button shows the refusal
    }
}

void Level_kit_window::level_settings_imgui(Scene_root& scene_root)
{
    if (!ImGui::CollapsingHeader("Level Settings", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }
    if (!m_lengths_editing) {
        const Kit_lengths lengths = m_context.level_kits->get_lengths(scene_root);
        m_module      = lengths.module;
        m_wall_height = lengths.wall_height;
    }
    const Play_gate_scope play_gate{*m_context.operation_stack, m_play_hold, "Edit level lengths", Play_gate_extent::group};
    bool commit = false;
    ImGui::DragFloat("Module", &m_module, 0.01f, 0.05f, 64.0f, "%.3f m", ImGuiSliderFlags_AlwaysClamp);
    tooltip("The level's unit of length: snap positions and modular default sizes follow it.");
    m_lengths_editing = ImGui::IsItemActive();
    commit = commit || ImGui::IsItemDeactivatedAfterEdit();
    ImGui::DragFloat("Wall Height", &m_wall_height, 0.01f, 0.05f, 64.0f, "%.3f m", ImGuiSliderFlags_AlwaysClamp);
    tooltip("The default wall height; pieces placed later take their defaults from it.");
    m_lengths_editing = m_lengths_editing || ImGui::IsItemActive();
    commit = commit || ImGui::IsItemDeactivatedAfterEdit();
    if (commit) {
        Scene_settings after = scene_root.get_scene_settings();
        after.level = Level_settings{.module = m_module, .wall_height = m_wall_height};
        m_context.operation_stack->queue(
            std::make_shared<Scene_settings_operation>(scene_root.shared_from_this(), scene_root.get_scene_settings(), std::move(after), "Level lengths")
        );
    }
}

void Level_kit_window::on_kit_values_changed(const Kit_values_change change)
{
    const Brush_tool* const brush_tool = m_context.brush_tool;
    if ((brush_tool == nullptr) || !brush_tool->is_kit_mode()) {
        return;
    }
    if (change == Kit_values_change::kit_item) {
        // The slot's shape, values and slot materials, as choosing the shape and setting them would give.
        const Kit_shape_definition* const shape = brush_tool->get_kit_shape();
        if (m_shape != shape) {
            m_shape = shape;
            get_shape_connectors(brush_tool->get_kit_values(), m_connect_place_connectors);
            m_connect_place_connector = m_connect_place_connectors.empty() ? std::string{} : m_connect_place_connectors.front().name;
        }
        m_place_slot_materials = brush_tool->get_kit_slot_materials();
    } else if (brush_tool->get_kit_shape() != m_shape) {
        return;
    }
    m_place_values  = brush_tool->get_kit_values();
    m_place_message = m_place_values.validate();
}

void Level_kit_window::on_kit_shape_changed(const Kit_shape_changed_message& message)
{
    m_piece_editor->mark_dirty();
    m_replace_selection_changed = true;
    m_connect_selection_changed = true;
    m_shape_lists_dirty         = true;
    m_new_shape_dirty           = true;
    if (message.old_shape == nullptr) {
        return;
    }
    if (m_replace_shape == message.old_shape) {
        m_replace_shape = message.new_shape;
    }
    if ((m_shape == message.old_shape) && (message.new_shape == nullptr)) {
        m_shape         = nullptr;
        m_place_values  = Kit_parameter_values{};
        m_place_message.clear();
        m_place_slot_materials.clear();
        m_connect_place_connectors.clear();
        m_connect_place_connector.clear();
    } else if (m_shape == message.old_shape) {
        m_context.level_kits->follow_shape_change(message, m_place_values, m_place_slot_materials);
        m_shape         = message.new_shape;
        m_place_message = m_place_values.validate();
        read_place_connectors();
    }
}

void Level_kit_window::read_place_connectors()
{
    get_shape_connectors(m_place_values, m_connect_place_connectors);
    const auto has_name = [this](const Kit_connector& connector) { return m_connect_place_connector == connector.name; };
    if (std::ranges::none_of(m_connect_place_connectors, has_name)) {
        m_connect_place_connector = m_connect_place_connectors.empty() ? std::string{} : m_connect_place_connectors.front().name;
    }
}

auto Level_kit_window::make_edit_texts(const std::string& shape_id) const -> Edit_shape_texts
{
    Kit_shape_edits& edits = m_context.level_kits->get_shape_edits();
    Edit_shape_texts texts;
    texts.refusal = edits.refuse_edit(shape_id);
    texts.is_copy = texts.refusal.empty() && (get_kit_shape_home(shape_id) == Kit_shape_home::shipped) && !edits.is_shipped_writable();
    if (texts.is_copy) {
        texts.copy_refusal = edits.refuse_copy(shape_id);
    }
    return texts;
}

void Level_kit_window::edit_shape_button(const std::string& shape_id, const Edit_shape_texts& texts)
{
    if (texts.is_copy) {
        ImGui::BeginDisabled(!texts.copy_refusal.empty());
        if (ImGui::Button("Edit a Copy")) {
            m_new_shape_source = shape_id;
            m_new_shape_open   = true;
            m_new_shape_dirty  = true;
        }
        ImGui::EndDisabled();
        tooltip(texts.copy_refusal.empty() ? "The file of a shipped shape cannot be written here: New Shape makes a copy that is yours." : texts.copy_refusal.c_str());
        return;
    }
    ImGui::BeginDisabled(!texts.refusal.empty());
    if (ImGui::Button("Edit Shape")) {
        // Next frame: the window leaves the group it shows, which saves it.
        m_context.imgui_windows->queue([this, shape_id]() { m_edit_shape_message = m_context.level_kits->get_shape_edits().edit(shape_id); });
    }
    ImGui::EndDisabled();
    tooltip(texts.refusal.empty() ? "Opens the shape's graph in the Geometry Graph window. An edit there changes every placed piece of the shape; its name in the list is a field of the graph's shape_output node, its id stays." : texts.refusal.c_str());
}

void Level_kit_window::update_new_shape()
{
    m_new_shape_dirty = false;
    const Kit_shape_edits& edits = m_context.level_kits->get_shape_edits();
    m_new_shape_id = make_user_kit_shape_id(m_new_shape_name);
    m_new_shape_refusal.clear();
    m_new_shape_free_id.clear();
    if (m_new_shape_id.empty()) {
        m_new_shape_refusal = "The name needs a letter from a to z.";
        return;
    }
    m_new_shape_refusal = edits.refuse_new_id(m_new_shape_id);
    if (!m_new_shape_refusal.empty()) {
        m_new_shape_free_id = edits.find_free_id(m_new_shape_id);
    } else if (m_new_shape_kit.empty() && !refuse_kit_name(make_kit_name(m_new_shape_new_kit)).empty()) {
        m_new_shape_refusal = "The new kit needs a name with a letter from a to z, other than 'user'.";
    }
}

void Level_kit_window::new_shape_imgui()
{
    if (std::exchange(m_new_shape_open, false)) {
        ImGui::SetNextItemOpen(true);
        ImGui::SetScrollHereY(0.0f);
    }
    if (!ImGui::CollapsingHeader("New Shape")) {
        return;
    }
    const Kit_shape_library& library = m_context.level_kits->get_library();
    ImGui::PushID("new_shape");
    m_new_shape_dirty = ImGui::InputText("Name", &m_new_shape_name) || m_new_shape_dirty;
    tooltip("The name in the lists. The id made from it stays for ever, since scenes name the shape by it.");

    if (!m_new_shape_source.empty() && !m_context.level_kits->get_shape_edits().refuse_copy(m_new_shape_source).empty()) {
        m_new_shape_source.clear();
    }
    const Kit_shape_definition* const source = library.find(m_new_shape_source);
    if (ImGui::BeginCombo("Start From", (source != nullptr) ? source->display_name.c_str() : "A box")) {
        if (ImGui::Selectable("A box", source == nullptr)) {
            m_new_shape_source.clear();
        }
        for (const Kit_shape_definition& shape : library.get_shapes()) {
            if (shape.file.empty()) {
                continue; // made by code: there is no graph to copy
            }
            ImGui::PushID(shape.id.c_str());
            if (ImGui::Selectable(shape.display_name.c_str(), source == &shape)) {
                m_new_shape_source = shape.id;
                m_new_shape_kit    = shape.kit;
                m_new_shape_dirty  = true;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Start From");
    }
    tooltip("A box with a width, a height and a depth, or a copy of the file of a shape made of a geometry graph.");

    const Kit_definition* const kit = library.find_kit(m_new_shape_kit);
    if (ImGui::BeginCombo("Kit", (kit != nullptr) ? kit->display_name.c_str() : "New Kit")) {
        for (const Kit_definition& other : library.get_kits()) {
            if (ImGui::Selectable(other.display_name.c_str(), kit == &other)) {
                m_new_shape_kit   = other.name;
                m_new_shape_dirty = true;
            }
        }
        if (ImGui::Selectable("New Kit", kit == nullptr)) {
            m_new_shape_kit.clear();
            m_new_shape_dirty = true;
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Kit");
    }
    tooltip("The heading the shape is listed under. A new kit is there as long as a shape names it.");
    if (kit == nullptr) {
        m_new_shape_kit.clear(); // its last shape may have gone
        m_new_shape_dirty = ImGui::InputText("Kit Name", &m_new_shape_new_kit) || m_new_shape_dirty;
    }
    if (m_new_shape_dirty) {
        update_new_shape();
    }

    const Kit_shape_homes& homes = m_context.level_kits->get_shape_edits().get_homes();
    ImGui::TextWrapped("Id: %s, saved in %s", m_new_shape_id.c_str(), homes.get_user_directory().empty() ? "(no directory)" : homes.get_user_directory().c_str());
    if (!m_new_shape_refusal.empty()) {
        ImGui::TextWrapped("%s", m_new_shape_refusal.c_str());
    }
    if (!m_new_shape_free_id.empty() && ImGui::Button("Use The Free Id")) {
        const std::string_view suffix = std::string_view{m_new_shape_free_id}.substr(m_new_shape_id.size() + 1); // after "_"
        m_new_shape_name  = fmt::format("{} {}", m_new_shape_name, suffix);
        m_new_shape_dirty = true;
    }
    ImGui::BeginDisabled(!m_new_shape_refusal.empty());
    if (ImGui::Button("Create Shape")) {
        const std::string kit_name = m_new_shape_kit.empty() ? make_kit_name(m_new_shape_new_kit) : m_new_shape_kit;
        m_context.imgui_windows->queue([this, id = m_new_shape_id, name = m_new_shape_name, kit_name, source_id = m_new_shape_source]() {
            m_new_shape_message = m_context.level_kits->get_shape_edits().create(id, name, kit_name, source_id);
            m_new_shape_dirty   = true;
        });
    }
    ImGui::EndDisabled();
    tooltip("Writes the shape's file and opens its graph in the Geometry Graph window; the shape can be placed at once.");
    if (!m_new_shape_message.empty()) {
        ImGui::TextWrapped("Not made: %s", m_new_shape_message.c_str());
    }
    if (m_context.editor_settings != nullptr) {
        std::string& directory = m_context.editor_settings->level_kit.user_shape_directory;
        ImGui::InputText("User Shape Directory", &directory);
        if (ImGui::IsItemDeactivatedAfterEdit() && (m_context.app_settings != nullptr)) {
            m_context.app_settings->settings_store().touch();
        }
        tooltip("Where your own shapes are, one file each. It is read when the editor starts: another directory is in use from the next start on.");
    }
    ImGui::PopID();
}

void Level_kit_window::delete_shape_button(const std::string& shape_id)
{
    if (get_kit_shape_home(shape_id) != Kit_shape_home::user) {
        return;
    }
    ImGui::SameLine();
    if (ImGui::Button("Delete Shape")) {
        m_delete_shape_id      = shape_id;
        m_delete_shape_message = m_context.level_kits->get_shape_edits().refuse_delete(shape_id);
        m_delete_shape_asked   = m_delete_shape_message.empty();
        const Kit_shape_homes& homes = m_context.level_kits->get_shape_edits().get_homes();
        m_delete_shape_file    = fmt::format("Its file {} moves to {}.", homes.get_file(shape_id), homes.get_deleted_directory());
    }
    tooltip("Takes the shape out of the kits and its file out of the directory of your shapes, after a question. Refused while an open scene has pieces of it.");
}

void Level_kit_window::delete_shape_popup()
{
    if (std::exchange(m_delete_shape_asked, false)) {
        ImGui::OpenPopup("Delete Shape?");
    }
    if (!ImGui::BeginPopupModal("Delete Shape?", nullptr, ImGuiWindowFlags_AlwaysAutoResize)) {
        return;
    }
    ImGui::Text("Delete the shape %s?", m_delete_shape_id.c_str());
    ImGui::TextUnformatted(m_delete_shape_file.c_str());
    ImGui::TextUnformatted("Scenes that are not open may have pieces of it: these keep their meshes, and are of a missing shape from then on.");
    ImGui::TextUnformatted("Undo brings the shape back until a scene closes or the editor ends. After that, move the file back yourself.");
    if (ImGui::Button("Delete")) {
        m_context.imgui_windows->queue([this, id = m_delete_shape_id]() { m_delete_shape_message = m_context.level_kits->get_shape_edits().delete_shape(id); });
        ImGui::CloseCurrentPopup();
    }
    ImGui::SameLine();
    if (ImGui::Button("Cancel")) {
        ImGui::CloseCurrentPopup();
    }
    ImGui::EndPopup();
}

void Level_kit_window::update_shape_lists(const Scene_root& scene_root)
{
    const Level_kits&        level_kits = *m_context.level_kits;
    const Kit_shape_library& library    = level_kits.get_library();
    const Kit_shape_edits&   edits      = m_context.level_kits->get_shape_edits();
    m_shape_lists_dirty      = false;
    m_shape_lists_scene      = &scene_root;
    m_shape_edit_texts_shape = nullptr;
    level_kits.collect_missing_shapes(scene_root, m_missing_piece_counts);
    m_failed_shapes.clear();
    m_missing_shapes.clear();
    const auto add_failed = [this](const std::string& id, const std::string& message) {
        const auto counted = m_missing_piece_counts.find(id);
        m_failed_shapes.push_back(Failed_shape_row{
            .id          = id,
            .message     = message,
            .piece_count = (counted != m_missing_piece_counts.end()) ? counted->second : 0,
            .edit_texts  = make_edit_texts(id)
        });
    };
    for (const Kit_failed_shape& failed : library.get_failed_shapes()) {
        add_failed(failed.id, failed.failure);
    }
    for (const Kit_shape_file_problem& problem : edits.get_file_problems()) {
        add_failed(problem.id, fmt::format("the pieces keep the last shape that was whole; a file saved like this fails at the next start: {}", problem.message));
    }
    for (const auto& [id, piece_count] : m_missing_piece_counts) {
        if (library.find_failed_shape(id) == nullptr) { // a failed one is listed above
            const std::string file = edits.get_homes().get_file(id);
            m_missing_shapes.push_back(Missing_shape_row{.id = id, .file = file.empty() ? std::string{"(no directory for user shapes)"} : file, .piece_count = piece_count});
        }
    }
}

void Level_kit_window::failed_shapes_imgui(const Scene_root& scene_root)
{
    if (m_shape_lists_dirty || (m_shape_lists_scene != &scene_root)) {
        update_shape_lists(scene_root);
    }
    const std::vector<Kit_failed_shape>& refused_files = m_context.level_kits->get_library().get_refused_files();
    const auto message_line = [](const std::string& id, const std::string& message) {
        ImGui::PushStyleColor(ImGuiCol_Text, ImVec4{1.0f, 0.4f, 0.4f, 1.0f});
        ImGui::TextWrapped("%s: %s", id.c_str(), message.c_str());
        ImGui::PopStyleColor();
    };
    if ((!m_failed_shapes.empty() || !refused_files.empty()) && ImGui::CollapsingHeader("Failed Shapes", ImGuiTreeNodeFlags_DefaultOpen)) {
        for (const Failed_shape_row& row : m_failed_shapes) {
            ImGui::PushID(row.id.c_str());
            message_line(row.id, row.message);
            if (row.piece_count > 0) {
                ImGui::Text("%zu pieces of the scene are of it", row.piece_count);
            }
            edit_shape_button(row.id, row.edit_texts);
            ImGui::SameLine();
            if (ImGui::Button("Read File Again")) {
                m_context.imgui_windows->queue([this, id = row.id]() { m_edit_shape_message = m_context.level_kits->get_shape_edits().register_file(id); });
            }
            ImGui::SetItemTooltip("%s", "Takes the shape of the saved file into use, once what is in its way is gone");
            delete_shape_button(row.id);
            ImGui::PopID();
        }
        for (const Kit_failed_shape& refused : refused_files) {
            message_line(refused.file, refused.failure);
        }
    }
    if (!m_missing_shapes.empty() && ImGui::CollapsingHeader("Missing Shapes", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextWrapped("%s", "The scene has pieces of shapes that are not here. They keep their meshes and work again once the shape's file is there and read.");
        for (const Missing_shape_row& row : m_missing_shapes) {
            ImGui::PushID(row.id.c_str());
            ImGui::Text("%s: %zu pieces", row.id.c_str(), row.piece_count);
            ImGui::TextWrapped("%s", row.file.c_str());
            if (ImGui::Button("Read File")) {
                m_context.imgui_windows->queue([this, id = row.id]() { m_edit_shape_message = m_context.level_kits->get_shape_edits().read_missing(id); });
            }
            ImGui::PopID();
        }
    }
    shape_file_messages_imgui();
}

void Level_kit_window::shape_file_messages_imgui()
{
    if (!m_edit_shape_message.empty()) {
        ImGui::TextWrapped("Refused: %s", m_edit_shape_message.c_str());
    }
    if (!m_delete_shape_message.empty()) {
        ImGui::TextWrapped("Not deleted: %s", m_delete_shape_message.c_str());
    }
}

void Level_kit_window::select_shape(const Kit_shape_definition& shape, const Scene_root& scene_root)
{
    m_shape         = &shape;
    m_place_values  = m_context.level_kits->make_default_values(scene_root, shape);
    m_place_message = m_place_values.validate();
    m_context.level_kits->get_default_slot_materials(shape, m_place_slot_materials);
    get_shape_connectors(m_place_values, m_connect_place_connectors);
    m_connect_place_connector = m_connect_place_connectors.empty() ? std::string{} : m_connect_place_connectors.front().name;
    queue_kit_brush(Kit_tangents::final);
}

void Level_kit_window::queue_kit_brush(const Kit_tangents tangents)
{
    if ((m_shape == nullptr) || !m_place_message.empty()) {
        return;
    }
    // Next frame's prepare phase: a new brush uploads its mesh.
    m_context.imgui_windows->queue(
        [this, values = m_place_values, slot_materials = m_place_slot_materials, tangents]() {
            Brush_tool* const brush_tool = m_context.brush_tool;
            if (brush_tool == nullptr) {
                return;
            }
            const std::shared_ptr<Brush> brush = m_context.level_kits->get_brush(values, tangents);
            if (!brush) {
                log_scene->warn("Level Kit: the shape made no geometry for {}", values.to_canonical_text());
                return;
            }
            m_context.tools->set_priority_tool(brush_tool);
            brush_tool->set_kit_brush(values, brush, slot_materials);
        }
    );
}

void Level_kit_window::update_place_hint()
{
    m_place_hint_dirty = false;
    if (m_context.commands == nullptr) {
        m_place_hint.clear();
        return;
    }
    const erhe::commands::Commands& commands = *m_context.commands;
    m_place_hint = fmt::format(
        "{} in a viewport places the piece; {} and {} turn it by the rotation step.",
        binding_text(commands, "Brush_tool.insert"),
        binding_text(commands, "Brush_tool.rotate_cw"),
        binding_text(commands, "Brush_tool.rotate_ccw")
    );
}

void Level_kit_window::shapes_imgui(const std::shared_ptr<Scene_root>& scene_root)
{
    const Kit_shape_library&          library    = m_context.level_kits->get_library();
    const Kit_shape_definition* const kit_shape  = (m_context.brush_tool != nullptr) ? m_context.brush_tool->get_kit_shape() : nullptr;
    Kit_thumbnails&                   thumbnails = m_context.level_kits->get_thumbnails();
    thumbnails.follow_scene(scene_root);
    new_shape_imgui();
    failed_shapes_imgui(*scene_root); // above the long list
    const float thumbnail_size = c_thumbnail_lines * ImGui::GetTextLineHeightWithSpacing();
    ImGui::PushStyleVar(ImGuiStyleVar_SelectableTextAlign, ImVec2{0.0f, 0.5f});
    for (const Kit_definition& kit : library.get_kits()) {
        if (!ImGui::CollapsingHeader(kit.display_name.c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
            continue;
        }
        ImGui::PushID(kit.name.c_str());
        for (const Kit_shape_definition& shape : library.get_shapes()) {
            if (shape.kit != kit.name) {
                continue;
            }
            // The thumbnail chooses the shape as its row does.
            const bool thumbnail_clicked = thumbnails.draw(shape, thumbnail_size);
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s\n%s", shape.id.c_str(), shape.description.c_str());
            }
            kit_item_drag_source(shape, *scene_root, thumbnail_size);
            ImGui::SameLine();
            // Shown chosen while the Brush tool places this shape.
            const bool row_clicked = ImGui::Selectable(shape.display_name.c_str(), kit_shape == &shape, ImGuiSelectableFlags_None, ImVec2{0.0f, thumbnail_size});
            if (ImGui::IsItemHovered()) {
                ImGui::SetTooltip("%s\n%s", shape.id.c_str(), shape.description.c_str());
            }
            kit_item_drag_source(shape, *scene_root, thumbnail_size);
            if (thumbnail_clicked || row_clicked) {
                select_shape(shape, *scene_root);
            }
        }
        ImGui::PopID();
    }
    ImGui::PopStyleVar();
    if (m_place_hint_dirty) {
        update_place_hint();
    }
    ImGui::TextWrapped("%s", m_place_hint.c_str());
}

auto Level_kit_window::make_kit_item(const Kit_shape_definition& shape, const Scene_root& scene_root) const -> Kit_item
{
    const Brush_tool* const brush_tool = m_context.brush_tool;
    if ((m_shape == &shape) && (brush_tool != nullptr) && (brush_tool->get_kit_shape() == &shape)) {
        return Kit_item{m_place_values, m_place_slot_materials};
    }
    std::vector<std::string> slot_materials;
    m_context.level_kits->get_default_slot_materials(shape, slot_materials);
    return Kit_item{m_context.level_kits->make_default_values(scene_root, shape), slot_materials};
}

void Level_kit_window::kit_item_drag_source(const Kit_shape_definition& shape, const Scene_root& scene_root, const float thumbnail_size)
{
    // The drop places a piece: no drag starts while a scene plays.
    if (m_play_hold == Play_hold::playing) {
        if (ImGui::IsItemActive() && ImGui::IsMouseDragging(ImGuiMouseButton_Left)) {
            static_cast<void>(m_context.operation_stack->refuse_gesture_during_play("Place piece"));
        }
        return;
    }
    if (!ImGui::BeginDragDropSource(ImGuiDragDropFlags_None)) {
        return;
    }
    // The first frame of the drag makes the item; a refused item sets no payload, so ImGui drops the drag.
    const ImGuiPayload* const active = ImGui::GetDragDropPayload();
    if ((active == nullptr) || !active->IsDataType(c_kit_item_payload_type)) {
        const Kit_item item = make_kit_item(shape, scene_root);
        if (item.is_valid()) {
            const Kit_item_payload payload = m_context.level_kits->begin_kit_item_drag(item);
            ImGui::SetDragDropPayload(c_kit_item_payload_type, &payload, sizeof(payload), ImGuiCond_Once);
        }
    }
    m_context.level_kits->get_thumbnails().draw_image(shape, thumbnail_size);
    ImGui::SameLine();
    ImGui::TextUnformatted(shape.display_name.c_str());
    ImGui::EndDragDropSource();
}

void Level_kit_window::place_parameters_imgui(const Scene_root& scene_root)
{
    if (m_shape == nullptr) {
        ImGui::TextUnformatted("Choose a shape to place.");
        return;
    }
    ImGui::SeparatorText(m_shape->display_name.c_str());
    ImGui::PushID("place");
    const Kit_row_edit edit = kit_parameter_rows(m_place_values, m_context.level_kits->get_lengths(scene_root));
    if ((edit == Kit_row_edit::changed) || (edit == Kit_row_edit::committed)) {
        // Every valid change reaches the Brush tool at once (D3.6); refused values leave it the brush it has. A drag's
        // step takes a preview brush, its release the final one.
        m_place_message = m_place_values.validate();
        queue_kit_brush((edit == Kit_row_edit::committed) ? Kit_tangents::final : Kit_tangents::preview);
    } else if (edit == Kit_row_edit::cancelled) {
        // A cancelled typed edit reverts its row: the tool shows the reverted values again.
        m_place_message = m_place_values.validate();
        const Brush_tool* const brush_tool = m_context.brush_tool;
        if ((brush_tool != nullptr) && brush_tool->is_kit_mode() && !(brush_tool->get_kit_values() == m_place_values)) {
            queue_kit_brush(Kit_tangents::final);
        }
    }
    std::string chosen;
    const std::optional<std::size_t> slot = slot_material_combos(
        m_context.level_kits->get_library(), *m_shape,
        [this](const std::size_t i) -> const std::string& { return m_place_slot_materials[i]; },
        chosen
    );
    if (slot.has_value()) {
        m_place_slot_materials[slot.value()] = chosen;
        queue_kit_brush(Kit_tangents::final);
    }
    if (ImGui::Button("Reset To Defaults")) {
        select_shape(*m_shape, scene_root);
    }
    tooltip("The shape's defaults at the scene's module and wall height, and its slots' default materials.");
    ImGui::SameLine();
    if (m_shape_edit_texts_shape != m_shape) { // null after a change of the shapes
        m_shape_edit_texts       = make_edit_texts(m_shape->id);
        m_shape_edit_texts_shape = m_shape;
    }
    edit_shape_button(m_shape->id, m_shape_edit_texts);
    delete_shape_button(m_shape->id);
    ImGui::PopID();
    shape_file_messages_imgui();
    if (!m_shape->file.empty()) {
        if (get_kit_shape_home(m_shape->id) == Kit_shape_home::user) {
            ImGui::TextWrapped("Your shape: %s", m_shape->file.c_str());
        } else {
            ImGui::TextWrapped("Shipped with the editor: %s. An edit changes that file; New Shape makes a copy that is yours.", m_shape->file.c_str());
        }
    }
    kit_stairs_line(m_place_values);
    kit_message_line(m_place_message);
}

void Level_kit_window::placement_settings_imgui()
{
    if (m_context.editor_settings == nullptr) {
        return;
    }
    Level_kit_config& config = m_context.editor_settings->level_kit;
    bool changed = false;
    changed = ImGui::Checkbox("Snap To Module", &config.snap_to_module) || changed;
    tooltip("Round the placement position to multiples of the scene's module.");
    surface_settings_checkboxes(*m_context.level_kits);
    changed = ImGui::Checkbox("New Seed Per Piece", &config.new_seed_per_piece) || changed;
    tooltip("After each placed piece the next piece takes the next seed: the values derived from the seed vary.");
    std::array<char, 16> label{};
    const auto write_label = [&label](const int degrees) -> const char* {
        const fmt::format_to_n_result<char*> end = fmt::format_to_n(label.data(), label.size() - 1, "{} deg", degrees);
        *end.out = '\0';
        return label.data();
    };
    const bool step_open = ImGui::BeginCombo("Rotation Step", write_label(config.rotation_step_degrees));
    if (!step_open) {
        // Dear ImGui reports no label for a combo (doc/agents/mcp_ui_driving.md "How an item gets a label").
        erhe::imgui::set_item_debug_label("Rotation Step");
    }
    if (step_open) {
        for (const int step : c_rotation_steps) {
            if (ImGui::Selectable(write_label(step), config.rotation_step_degrees == step) && (config.rotation_step_degrees != step)) {
                config.rotation_step_degrees = step;
                changed = true;
            }
        }
        ImGui::EndCombo();
    }
    tooltip("The angle the Brush tool's rotate commands turn the piece about the up axis.");
    if (changed && (m_context.app_settings != nullptr)) {
        m_context.app_settings->settings_store().touch();
    }
}

auto Level_kit_window::find_selected_piece(const Scene_root& scene_root) const -> std::shared_ptr<erhe::scene::Mesh>
{
    const auto is_piece = [&scene_root](const std::shared_ptr<erhe::Item_base>& item) -> bool {
        return item && (item->get_item_host() == &scene_root) &&
            erhe::utility::test_all_rhs_bits_set(item->get_type(), erhe::scene::Mesh::get_static_type()) &&
            carries_kit_piece(static_cast<const erhe::scene::Mesh&>(*item));
    };
    const std::shared_ptr<erhe::Item_base> active = m_context.selection->get_active_item();
    if (is_piece(active) && active->is_selected()) {
        return std::static_pointer_cast<erhe::scene::Mesh>(active);
    }
    for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
        if (is_piece(item)) {
            return std::static_pointer_cast<erhe::scene::Mesh>(item);
        }
    }
    return {};
}

auto Level_kit_window::count_selected_meshes(const Scene_root& scene_root) const -> std::size_t
{
    std::size_t count = 0;
    for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
        if (item && (item->get_item_host() == &scene_root) && erhe::utility::test_all_rhs_bits_set(item->get_type(), erhe::scene::Mesh::get_static_type())) {
            ++count;
        }
    }
    return count;
}

void Level_kit_window::selection_imgui(const std::shared_ptr<Scene_root>& scene_root)
{
    if (!ImGui::CollapsingHeader("Selection", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }
    const std::shared_ptr<erhe::scene::Mesh> piece = find_selected_piece(*scene_root);
    if (piece) {
        // Read again only when the selection or a mesh changed (messages) or another piece is chosen.
        m_piece_editor->update(piece);
        ImGui::Text("Piece: %s (%s)", piece->get_name().c_str(), m_piece_editor->get_shape_text().c_str());
        if (!m_piece_editor->get_problem().empty()) {
            kit_message_line(m_piece_editor->get_problem());
        } else {
            const Play_gate_scope play_gate{*m_context.operation_stack, m_play_hold, "Edit piece", Play_gate_extent::group};
            ImGui::PushID("piece");
            m_piece_editor->on_edit(m_piece_editor->parameter_rows());
            const Kit_shape_definition* const shape = m_piece_editor->get_shape();
            if ((shape != nullptr) && (piece->get_primitives().size() == shape->material_slots.size())) {
                static const std::string no_material{"(none)"};
                std::string chosen;
                const std::optional<std::size_t> slot = slot_material_combos(
                    m_context.level_kits->get_library(), *shape,
                    [&piece](const std::size_t i) -> const std::string& {
                        const std::shared_ptr<erhe::primitive::Material>& material = piece->get_primitives()[i].material;
                        return material ? material->get_name() : no_material;
                    },
                    chosen
                );
                if (slot.has_value()) {
                    queue_slot_material(scene_root, piece, slot.value(), chosen);
                }
            }
            ImGui::PopID();
            kit_stairs_line(m_piece_editor->get_values());
            kit_message_line(m_piece_editor->get_message());
            connection_rows_imgui();
        }
    } else {
        ImGui::TextUnformatted("No kit piece selected.");
    }

    const std::size_t mesh_count = count_selected_meshes(*scene_root);
    ImGui::BeginDisabled(mesh_count == 0);
    if (gated_button("Snap Selected To Surface", *m_context.operation_stack, m_play_hold, "Snap Selected To Surface")) {
        queue_snap_selected(scene_root, Surface_orient::off);
    }
    edit_tooltip("Moves the selected meshes of this scene down onto the surface under them, one undo step.");
    if (gated_button("Orient Selected To Surface", *m_context.operation_stack, m_play_hold, "Orient Selected To Surface")) {
        queue_snap_selected(scene_root, Surface_orient::on);
    }
    edit_tooltip("Snaps the selected meshes of this scene to the surface under them with their up axis on its normal, one undo step.");
    ImGui::EndDisabled();
    replace_imgui(scene_root);
    connect_imgui(scene_root);
    detach_imgui(scene_root);
}

void Level_kit_window::connection_rows_imgui()
{
    // C6.3: every connection of the selected piece, both ends' records, each with its status and Remove.
    Kit_connection_rows& connection_rows = m_piece_editor->get_connection_rows();
    const std::vector<Kit_connection_rows::Row>& rows = connection_rows.get_rows();
    for (std::size_t i = 0, end = rows.size(); i < end; ++i) {
        ImGui::PushID(static_cast<int>(i));
        if (ImGui::SmallButton("Remove")) {
            connection_rows.remove_connection(rows[i].connector);
        }
        tooltip("Removes this connection, whichever piece records it (one undo step); both pieces stay where they are.");
        ImGui::SameLine();
        ImGui::TextWrapped("Connection %s: %s", rows[i].connector.c_str(), rows[i].text.c_str());
        ImGui::PopID();
    }
}

void Level_kit_window::detach_imgui(const std::shared_ptr<Scene_root>& scene_root)
{
    // C9.2: the connections of every selected kit piece and floor layout of the scene (counted in update_connect_pieces()).
    ImGui::BeginDisabled(m_detach_node_count == 0);
    if (gated_button("Detach Selected", *m_context.operation_stack, m_play_hold, "Detach Selected")) {
        queue_detach(scene_root);
    }
    ImGui::EndDisabled();
    edit_tooltip("Removes every connection of the selected kit pieces and floor layouts, one undo step; they stay where they are and drag alone.");
    if (!m_detach_message.empty()) {
        ImGui::TextWrapped("%s", m_detach_message.c_str());
    }
    // C3.13: what the last change's property flow did (level_get_flow_report has it whole).
    const std::string& flow_summary = m_context.level_kits->get_flow_summary();
    if (!flow_summary.empty()) {
        ImGui::TextWrapped("%s", flow_summary.c_str());
    }
}

void Level_kit_window::queue_detach(const std::shared_ptr<Scene_root>& scene_root)
{
    m_context.imgui_windows->queue(
        [this, weak_scene_root = std::weak_ptr<Scene_root>{scene_root}]() {
            const std::shared_ptr<Scene_root> scene = weak_scene_root.lock();
            if (!scene || !m_context.app_scenes->is_host_registered(scene.get())) {
                return;
            }
            std::vector<std::shared_ptr<erhe::scene::Node>> nodes;
            for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
                std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
                if (node && (node->get_item_host() == scene.get()) && (carries_kit_piece(*node) || is_floor_layout(*node))) {
                    nodes.push_back(std::move(node));
                }
            }
            if (nodes.empty()) {
                return;
            }
            const Kit_detach_result result = m_context.level_kits->detach_pieces(*scene, nodes);
            if (!result.error.empty()) {
                m_detach_message = result.error;
                log_scene->warn("Level Kit: detach refused: {}", result.error);
                return;
            }
            m_detach_message = result.changed
                ? fmt::format("Detached {} {}.", nodes.size(), (nodes.size() == 1) ? "node" : "nodes")
                : std::string{"The selection has no connections."};
            log_scene->info("Level Kit: {}", m_detach_message);
        }
    );
}

namespace {

// A combo of connector names; returns true when the choice changed. Its ImGui id is the label.
auto connector_combo(const char* label, const std::vector<Kit_connector>& connectors, std::string& in_out_name) -> bool
{
    bool changed = false;
    const bool open = ImGui::BeginCombo(label, in_out_name.empty() ? "(none)" : in_out_name.c_str());
    if (!open) {
        // Dear ImGui reports no label for a combo (doc/agents/mcp_ui_driving.md "How an item gets a label").
        erhe::imgui::set_item_debug_label(label);
        return false;
    }
    for (const Kit_connector& connector : connectors) {
        if (ImGui::Selectable(connector.name, in_out_name == connector.name)) {
            in_out_name = connector.name;
            changed     = true;
        }
    }
    ImGui::EndCombo();
    return changed;
}

// The chosen name when the connectors still have it, else the first connector's.
void keep_connector_choice(const std::vector<Kit_connector>& connectors, std::string& in_out_name)
{
    if (find_connector(connectors, in_out_name) == nullptr) {
        in_out_name = connectors.empty() ? std::string{} : connectors.front().name;
    }
}

} // anonymous namespace

void Level_kit_window::update_connect_pieces(const Scene_root& scene_root)
{
    m_connect_selection_changed = false;
    m_connect_scene             = &scene_root;
    m_connect_target.reset();
    m_connect_moved.reset();
    m_connect_target_connectors.clear();
    m_connect_moved_connectors.clear();
    m_connect_target_label.clear();
    m_connect_moved_label.clear();
    m_detach_message.clear();
    m_detach_node_count = 0;
    for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
        const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(item.get());
        if ((node != nullptr) && (node->get_item_host() == &scene_root) && (carries_kit_piece(*node) || is_floor_layout(*node))) {
            ++m_detach_node_count;
        }
    }

    std::shared_ptr<erhe::scene::Node> target;
    std::shared_ptr<erhe::scene::Node> moved;
    std::size_t                        piece_count = 0;
    const std::shared_ptr<erhe::Item_base> active = m_context.selection->get_active_item();
    for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
        std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
        if (!node || (node->get_item_host() != &scene_root) || !carries_kit_piece(*node)) {
            continue;
        }
        ++piece_count;
        if (!target || (item == active)) {
            if (target) {
                moved = target;
            }
            target = node;
        } else {
            moved = node;
        }
    }
    if (!target) {
        return;
    }
    m_connect_target = target;
    const std::string target_error = m_context.level_kits->get_local_connectors(*target, m_connect_target_connectors, Kit_connector_set::enabled);
    m_connect_target_label = target_error.empty() ? fmt::format("Target: {}", target->get_name()) : target_error;
    keep_connector_choice(m_connect_target_connectors, m_connect_target_connector);
    if (piece_count != 2) {
        m_connect_moved_label = "Select two kit pieces to connect one to the other.";
        publish_connect_choice();
        return;
    }
    m_connect_moved = moved;
    const std::string moved_error = m_context.level_kits->get_local_connectors(*moved, m_connect_moved_connectors, Kit_connector_set::enabled);
    m_connect_moved_label = moved_error.empty() ? fmt::format("Moved: {}", moved->get_name()) : moved_error;
    keep_connector_choice(m_connect_moved_connectors, m_connect_moved_connector);
    publish_connect_choice();
}

void Level_kit_window::publish_connect_choice()
{
    m_context.level_kits->get_connector_indicators().set_connect_choice(
        m_connect_target.lock(), m_connect_target_connector, m_connect_moved.lock(), m_connect_moved_connector
    );
}

void Level_kit_window::connect_imgui(const std::shared_ptr<Scene_root>& scene_root)
{
    if (m_connect_selection_changed || (m_connect_scene != scene_root.get())) {
        update_connect_pieces(*scene_root);
    }
    ImGui::SeparatorText("Connect");
    if (m_connect_target.expired()) {
        ImGui::TextDisabled("Select a kit piece to connect to (the active piece is the target).");
        return;
    }
    ImGui::TextWrapped("%s", m_connect_target_label.c_str());
    if (connector_combo("Target Connector", m_connect_target_connectors, m_connect_target_connector)) {
        publish_connect_choice();
    }
    tooltip("The connector of the target piece (the active selected piece); the target does not move.");
    ImGui::SliderInt("Twist Steps", &m_connect_twist_steps, 0, 3);
    tooltip("Quarter turns of the joined piece about the target connector's outward axis.");
    ImGui::DragFloat("Gap", &m_connect_gap, 0.01f, -16.0f, 16.0f, "%.3f m");
    tooltip("Distance between the joined connectors along the target connector's outward axis.");

    ImGui::TextWrapped("%s", m_connect_moved_label.c_str());
    if (!m_connect_moved.expired()) {
        if (connector_combo("Moved Connector", m_connect_moved_connectors, m_connect_moved_connector)) {
            publish_connect_choice();
        }
        tooltip("The connector of the other selected piece, which moves (its children with it) onto the target connector.");
    }
    const bool can_move = !m_connect_moved.expired() && !m_connect_moved_connector.empty() && !m_connect_target_connector.empty();
    ImGui::BeginDisabled(!can_move);
    if (gated_button("Connect Selected", *m_context.operation_stack, m_play_hold, "Connect Selected") && can_move) {
        queue_connect(scene_root, Connect_action::move_piece);
    }
    ImGui::EndDisabled();
    edit_tooltip("Moves the other selected piece so its connector meets the target connector, one undo step.");

    if ((m_shape != nullptr) && !m_connect_place_connectors.empty()) {
        connector_combo("New Piece Connector", m_connect_place_connectors, m_connect_place_connector);
        tooltip("The connector of a new piece of the shape to place that meets the target connector.");
    }
    const bool can_place = (m_shape != nullptr) && m_place_message.empty() && !m_connect_place_connector.empty() && !m_connect_target_connector.empty();
    ImGui::BeginDisabled(!can_place);
    if (gated_button("Place Connected", *m_context.operation_stack, m_play_hold, "Place Connected") && can_place) {
        queue_connect(scene_root, Connect_action::place_shape);
    }
    ImGui::EndDisabled();
    edit_tooltip("Places a piece of the shape to place with its values and slot materials on the target connector, one undo step; the new piece is selected.");
    if (m_shape == nullptr) {
        ImGui::TextDisabled("Choose a shape to place a connected piece.");
    } else if (m_connect_place_connectors.empty()) {
        ImGui::TextDisabled("%s has no connectors.", m_shape->display_name.c_str());
    }
    if (m_connect_failed) {
        kit_message_line(m_connect_message);
    } else if (!m_connect_message.empty()) {
        ImGui::TextWrapped("%s", m_connect_message.c_str());
    }
}

void Level_kit_window::queue_connect(const std::shared_ptr<Scene_root>& scene_root, const Connect_action action)
{
    std::vector<Kit_slot_material> materials;
    for (const std::string& name : m_place_slot_materials) {
        materials.push_back(Kit_slot_material{.material = {}, .palette_name = name});
    }
    m_context.imgui_windows->queue(
        [
            this, action, weak_scene_root = std::weak_ptr<Scene_root>{scene_root},
            moved = m_connect_moved, shape = m_shape, values = m_place_values,
            materials = std::move(materials),
            connect = Kit_connect{
                .connector        = (action == Connect_action::move_piece) ? m_connect_moved_connector : m_connect_place_connector,
                .target           = m_connect_target.lock(),
                .target_connector = m_connect_target_connector,
                .twist_steps      = m_connect_twist_steps,
                .gap              = m_connect_gap
            }
        ]() {
            const std::shared_ptr<Scene_root> scene = weak_scene_root.lock();
            if (!scene || !m_context.app_scenes->is_host_registered(scene.get()) || !connect.target) {
                return;
            }
            if (action == Connect_action::move_piece) {
                const std::shared_ptr<erhe::scene::Node> node = moved.lock();
                if (!node) {
                    return;
                }
                const Kit_connect_result result = m_context.level_kits->connect_piece(*scene, node, connect);
                m_connect_failed  = !result.error.empty();
                m_connect_message = m_connect_failed
                    ? result.error
                    : fmt::format("Connected {} '{}' to {} '{}'.", node->get_name(), connect.connector, connect.target->get_name(), connect.target_connector);
            } else {
                if (shape == nullptr) {
                    return;
                }
                const Kit_placement placement{
                    .shape     = shape,
                    .values    = values,
                    .materials = materials,
                    .connect   = connect
                };
                const Kit_place_result result = m_context.level_kits->place(*scene, std::span<const Kit_placement>{&placement, 1}, Kit_snap::none);
                m_connect_failed  = !result.error.empty();
                m_connect_message = m_connect_failed
                    ? result.error
                    : fmt::format("Placed {} with '{}' on {} '{}'.", shape->display_name, connect.connector, connect.target->get_name(), connect.target_connector);
                if (!m_connect_failed && !result.pieces.empty()) {
                    m_context.selection->set_selection({result.pieces.front().node}, result.pieces.front().node);
                }
            }
            if (m_connect_failed) {
                log_scene->warn("Level Kit: connect refused: {}", m_connect_message);
            } else {
                log_scene->info("Level Kit: {}", m_connect_message);
            }
            m_connect_selection_changed = true;
        }
    );
}

void Level_kit_window::replace_imgui(const std::shared_ptr<Scene_root>& scene_root)
{
    if (m_replace_selection_changed || (m_replace_scene != scene_root.get())) {
        m_replace_selection_changed = false;
        m_replace_scene             = scene_root.get();
        m_replace_piece_count       = 0;
        m_replace_message.clear();
        m_replace_failed            = false;
        for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
            const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(item.get());
            if ((node != nullptr) && (node->get_item_host() == scene_root.get()) && carries_kit_piece(*node)) {
                ++m_replace_piece_count;
            }
        }
    }
    const bool replace_open = ImGui::BeginCombo("Replace With", m_replace_preview.c_str(), ImGuiComboFlags_HeightLargest);
    if (!replace_open) {
        // Dear ImGui reports no label for a combo (doc/agents/mcp_ui_driving.md "How an item gets a label").
        erhe::imgui::set_item_debug_label("Replace With");
        tooltip("The shape Replace Selected gives the selected kit pieces.");
    } else {
        std::array<char, 256> label{};
        for (const Kit_shape_definition& shape : m_context.level_kits->get_library().get_shapes()) {
            *fmt::format_to_n(label.data(), label.size() - 1, "{} ({})", shape.display_name, shape.id).out = '\0';
            ImGui::PushID(shape.id.c_str());
            if (ImGui::Selectable(label.data(), &shape == m_replace_shape)) {
                m_replace_shape   = &shape;
                m_replace_preview = label.data();
                m_replace_message.clear();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    const char* const reason =
        (m_replace_piece_count == 0) ? "No kit piece of this scene is selected." :
        (m_replace_shape == nullptr) ? "Choose the shape to replace with." :
        nullptr;
    ImGui::BeginDisabled(reason != nullptr);
    if (gated_button("Replace Selected", *m_context.operation_stack, m_play_hold, "Replace Selected") && (m_replace_shape != nullptr)) {
        queue_replace(scene_root, *m_replace_shape);
    }
    ImGui::EndDisabled();
    edit_tooltip(
        "Gives the selected kit pieces the shape, one undo step: parameters of the same name kept (clamped to the new range), "
        "materials of same-named slots kept, the rest the shape's defaults; with Snap To Surface on the pieces snap to the "
        "surface again, else they keep their transforms. Groups and kit layout nodes are skipped and listed."
    );
    if (reason != nullptr) {
        ImGui::TextDisabled("%s", reason);
    } else if (m_replace_failed) {
        kit_message_line(m_replace_message);
    } else if (!m_replace_message.empty()) {
        ImGui::TextWrapped("%s", m_replace_message.c_str());
    }
}

void Level_kit_window::queue_replace(const std::shared_ptr<Scene_root>& scene_root, const Kit_shape_definition& shape)
{
    m_context.imgui_windows->queue(
        [this, weak_scene_root = std::weak_ptr<Scene_root>{scene_root}, shape = &shape]() {
            const std::shared_ptr<Scene_root> target = weak_scene_root.lock();
            if (!target || !m_context.app_scenes->is_host_registered(target.get())) {
                return;
            }
            // Every selected node of the scene: replace_shape() skips and reports what it cannot replace (U24).
            std::vector<Kit_replacement> replacements;
            for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
                const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(item);
                if (node && (node->get_item_host() == target.get())) {
                    replacements.push_back(Kit_replacement{.node = node, .values = {}, .materials = {}});
                }
            }
            const Surface_options     surface = m_context.level_kits->get_surface_settings();
            const Kit_replace_result result  = m_context.level_kits->replace_shape(*target, *shape, replacements, surface);
            m_replace_failed = !result.error.empty();
            if (m_replace_failed) {
                m_replace_message = result.error;
            } else {
                std::vector<Kit_replace_skipped_name> skipped;
                for (const Kit_replace_skipped& entry : result.skipped) {
                    skipped.push_back(Kit_replace_skipped_name{.name = entry.node->get_name(), .skip = entry.skip});
                }
                m_replace_message = make_replace_summary(
                    Kit_replace_summary{
                        .shape_name      = shape->display_name,
                        .replaced_count  = result.replaced_count,
                        .unchanged_count = result.pieces.size() - result.replaced_count,
                        .snapped_count   = any_surface_option(surface) ? std::optional<std::size_t>{result.snapped_count} : std::optional<std::size_t>{},
                        .dropped_connection_count = result.dropped_connection_count,
                        .waiting_links   = result.waiting_links,
                        .skipped         = skipped
                    }
                );
            }
            if (m_replace_failed) {
                log_scene->warn("Level Kit: replace refused: {}", m_replace_message);
            } else {
                log_scene->info("Level Kit: {}", m_replace_message);
            }
        }
    );
}

void Level_kit_window::queue_slot_material(
    const std::shared_ptr<Scene_root>&        scene_root,
    const std::shared_ptr<erhe::scene::Mesh>& piece,
    const std::size_t                         slot,
    const std::string&                        palette_name
)
{
    m_context.imgui_windows->queue(
        [this, weak_scene_root = std::weak_ptr<Scene_root>{scene_root}, weak_piece = std::weak_ptr<erhe::scene::Mesh>{piece}, slot, palette_name]() {
            const std::shared_ptr<Scene_root>        target = weak_scene_root.lock();
            const std::shared_ptr<erhe::scene::Mesh> mesh   = weak_piece.lock();
            if (!target || !mesh || !m_context.app_scenes->is_host_registered(target.get())) {
                return;
            }
            const Kit_set_material_result result = m_context.level_kits->set_slot_material(
                *target, mesh, slot, Kit_slot_material{.material = {}, .palette_name = palette_name}
            );
            if (!result.error.empty()) {
                log_scene->warn("Level Kit: material of '{}' slot {} not set: {}", mesh->get_name(), slot, result.error);
            }
        }
    );
}

void Level_kit_window::queue_snap_selected(const std::shared_ptr<Scene_root>& scene_root, const Surface_orient orient)
{
    m_context.imgui_windows->queue(
        [this, weak_scene_root = std::weak_ptr<Scene_root>{scene_root}, orient]() {
            const std::shared_ptr<Scene_root> target = weak_scene_root.lock();
            if (!target || !m_context.app_scenes->is_host_registered(target.get())) {
                return;
            }
            std::vector<std::shared_ptr<erhe::scene::Mesh>> meshes;
            for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
                if (item && (item->get_item_host() == target.get()) && erhe::utility::test_all_rhs_bits_set(item->get_type(), erhe::scene::Mesh::get_static_type())) {
                    meshes.push_back(std::static_pointer_cast<erhe::scene::Mesh>(item));
                }
            }
            Surface_options options = m_context.level_kits->get_surface_settings();
            options.snap   = Surface_snap::on;
            options.orient = orient;
            std::vector<Kit_snap_result> results;
            std::string refusal;
            static_cast<void>(m_context.level_kits->snap_to_surface(*target, meshes, options, Kit_snap_apply::move, results, &refusal));
            if (!refusal.empty()) {
                log_scene->warn("Level Kit: snap to surface refused: {}", refusal);
            }
        }
    );
}

void Level_kit_window::layout_imgui(const std::shared_ptr<Scene_root>& scene_root)
{
    if (!ImGui::CollapsingHeader("Layout", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }
    const Play_gate_scope play_gate{*m_context.operation_stack, m_play_hold, "Edit layout", Play_gate_extent::group};
    m_layout_editor.imgui(scene_root, find_selected_piece(*scene_root));
}

auto Level_kit_window::count_selected_nodes(const Scene_root& scene_root) const -> std::size_t
{
    std::size_t count = 0;
    for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
        if (item && (item->get_item_host() == &scene_root) && (dynamic_cast<const erhe::scene::Node*>(item.get()) != nullptr)) {
            ++count;
        }
    }
    return count;
}

auto Level_kit_window::find_selected_group(const Scene_root& scene_root) const -> std::shared_ptr<erhe::scene::Node>
{
    const auto is_group = [&scene_root](const std::shared_ptr<erhe::Item_base>& item) -> bool {
        return item && (item->get_item_host() == &scene_root) && (dynamic_cast<const erhe::scene::Xform*>(item.get()) != nullptr);
    };
    const std::shared_ptr<erhe::Item_base> active = m_context.selection->get_active_item();
    if (is_group(active) && active->is_selected()) {
        return std::dynamic_pointer_cast<erhe::scene::Node>(active);
    }
    for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
        if (is_group(item)) {
            return std::dynamic_pointer_cast<erhe::scene::Node>(item);
        }
    }
    return {};
}

void Level_kit_window::group_imgui(const std::shared_ptr<Scene_root>& scene_root)
{
    if (!ImGui::CollapsingHeader("Group", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }
    ImGui::PushID("group");
    ImGui::InputText("Group Name", &m_group_name);
    tooltip("The name of the next group node Group Selected makes.");
    const std::size_t node_count = count_selected_nodes(*scene_root);
    ImGui::BeginDisabled(node_count == 0);
    if (gated_button("Group Selected", *m_context.operation_stack, m_play_hold, "Group Selected")) {
        queue_group_action(scene_root, Group_action::group, {});
    }
    ImGui::EndDisabled();
    edit_tooltip("Puts the selected nodes of this scene under a new group node at the base center of their bounds, world transforms kept, one undo step.");

    const std::shared_ptr<erhe::scene::Node> group = find_selected_group(*scene_root);
    if (!group) {
        ImGui::TextUnformatted("Select a group node to ungroup, duplicate or mirror it.");
    } else {
        // The offset takes the group's width when another group becomes the selected one or a mesh changes (messages).
        if (m_group_selection_changed) {
            m_group_selection_changed = false;
            if (m_duplicate_source.lock() != group) {
                m_duplicate_source = group;
                const erhe::math::Aabb bounds = Level_kits::get_subtree_bounds(*group);
                if (bounds.is_valid_3d() && ((bounds.max.x - bounds.min.x) > 0.0f)) {
                    m_duplicate_offset = glm::vec3{bounds.max.x - bounds.min.x, 0.0f, 0.0f};
                }
            }
        }
        ImGui::Text("Group: %s (%zu children)", group->get_name().c_str(), group->get_child_count());
        if (gated_button("Ungroup", *m_context.operation_stack, m_play_hold, "Ungroup")) {
            queue_group_action(scene_root, Group_action::ungroup, group);
        }
        edit_tooltip("Moves the group's children to its parent, world transforms kept, and removes the group node, one undo step.");
        ImGui::DragFloat3("Duplicate Offset", &m_duplicate_offset.x, 0.01f, -1000.0f, 1000.0f, "%.3f m");
        tooltip("The world offset of the copy; by default the group's width along x.");
        if (gated_button("Duplicate", *m_context.operation_stack, m_play_hold, "Duplicate group")) {
            queue_group_action(scene_root, Group_action::duplicate, group);
        }
        edit_tooltip("Copies the group with everything below it, every piece a full kit piece, one undo step; selects the copy.");
        if (gated_button("Mirror X", *m_context.operation_stack, m_play_hold, "Mirror group")) {
            queue_group_action(scene_root, Group_action::mirror_x, group);
        }
        edit_tooltip("Reflects the group's content across the plane through its origin normal to its x axis, one undo step.");
        ImGui::SameLine();
        if (gated_button("Mirror Z", *m_context.operation_stack, m_play_hold, "Mirror group")) {
            queue_group_action(scene_root, Group_action::mirror_z, group);
        }
        edit_tooltip("Reflects the group's content across the plane through its origin normal to its z axis, one undo step.");
    }
    ImGui::PopID();
    if (m_group_failed) {
        kit_message_line(m_group_message);
    } else if (!m_group_message.empty()) {
        ImGui::TextWrapped("%s", m_group_message.c_str());
    }
}

void Level_kit_window::queue_group_action(const std::shared_ptr<Scene_root>& scene_root, const Group_action action, const std::shared_ptr<erhe::scene::Node>& group)
{
    m_context.imgui_windows->queue(
        [this, weak_scene_root = std::weak_ptr<Scene_root>{scene_root}, weak_group = std::weak_ptr<erhe::scene::Node>{group}, action,
         name = m_group_name, offset = m_duplicate_offset]() {
            const std::shared_ptr<Scene_root> target = weak_scene_root.lock();
            if (!target || !m_context.app_scenes->is_host_registered(target.get())) {
                return;
            }
            Level_kits& level_kits = *m_context.level_kits;
            const std::shared_ptr<erhe::scene::Node> node = weak_group.lock();
            if ((action != Group_action::group) && !node) {
                return;
            }
            switch (action) {
                case Group_action::group: {
                    std::vector<std::shared_ptr<erhe::scene::Node>> nodes;
                    for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
                        if (item && (item->get_item_host() == target.get()) && (dynamic_cast<const erhe::scene::Node*>(item.get()) != nullptr)) {
                            nodes.push_back(std::dynamic_pointer_cast<erhe::scene::Node>(item));
                        }
                    }
                    const Kit_group_result result = level_kits.group(*target, nodes, name);
                    m_group_failed  = !result.error.empty();
                    m_group_message = m_group_failed ? result.error : fmt::format("Grouped {} nodes into '{}'.", result.node->get_child_count(), result.node->get_name());
                    if (!m_group_failed) {
                        m_context.selection->set_selection({result.node}, result.node);
                    }
                    break;
                }
                case Group_action::ungroup: {
                    const Kit_ungroup_result result = level_kits.ungroup(*target, node);
                    m_group_failed  = !result.error.empty();
                    m_group_message = m_group_failed ? result.error : fmt::format("Moved {} children to '{}'.", result.children.size(), result.parent->get_name());
                    break;
                }
                case Group_action::duplicate: {
                    const Kit_group_result result = level_kits.duplicate(*target, node, Kit_group_copy{.placement = Kit_copy_placement::offset, .value = offset, .name = {}});
                    m_group_failed  = !result.error.empty();
                    m_group_message = m_group_failed ? result.error : fmt::format("Copied '{}' as '{}'.", node->get_name(), result.node->get_name());
                    if (!m_group_failed) {
                        m_context.selection->set_selection({result.node}, result.node);
                    }
                    break;
                }
                case Group_action::mirror_x:
                case Group_action::mirror_z: {
                    const Mirror_axis axis = (action == Group_action::mirror_x) ? Mirror_axis::x : Mirror_axis::z;
                    const Kit_mirror_result result = level_kits.mirror(*target, node, axis);
                    m_group_failed = !result.error.empty();
                    if (m_group_failed) {
                        m_group_message = result.error;
                        break;
                    }
                    m_group_message = fmt::format("Mirrored {} nodes across {}.", result.nodes.size(), c_str(axis));
                    if (result.not_exact_count > 0) {
                        m_group_message += fmt::format(" Not an exact mirror image ({} without a symmetry plane):", result.not_exact_count);
                        for (const Kit_mirrored_node& mirrored : result.nodes) {
                            if (mirrored.image == Mirror_image::not_exact) {
                                m_group_message += " " + mirrored.node->get_name();
                            }
                        }
                    }
                    break;
                }
                default: break;
            }
        }
    );
}

void Level_kit_window::collect_selected_meshes(const Scene_root& scene_root, std::vector<std::shared_ptr<erhe::scene::Mesh>>& out_meshes) const
{
    out_meshes.clear();
    for (const std::shared_ptr<erhe::Item_base>& item : m_context.selection->get_selected_items()) {
        if (item && (item->get_item_host() == &scene_root) && erhe::utility::test_all_rhs_bits_set(item->get_type(), erhe::scene::Mesh::get_static_type())) {
            out_meshes.push_back(std::static_pointer_cast<erhe::scene::Mesh>(item));
        }
    }
}

void Level_kit_window::spatial_queries_imgui(const std::shared_ptr<Scene_root>& scene_root)
{
    if (!ImGui::CollapsingHeader("Spatial Queries", ImGuiTreeNodeFlags_DefaultOpen)) {
        return;
    }
    const bool has_selection = count_selected_meshes(*scene_root) > 0;
    if (ImGui::Button("Support Report")) {
        queue_spatial_query(scene_root, Spatial_query::support_report);
    }
    tooltip("Lists the selected meshes, or every kit piece without a selection, that rest on nothing (no surface within 1 cm under the base).");
    if (!m_support_summary.empty()) {
        ImGui::TextUnformatted(m_support_summary.c_str());
        if (!m_unsupported.empty()) {
            if (ImGui::Button("Select Unsupported")) {
                select_meshes(m_unsupported);
            }
            query_entries_imgui("unsupported", m_unsupported);
        }
    }

    ImGui::BeginDisabled(!has_selection);
    if (ImGui::Button("Region Contents")) {
        queue_spatial_query(scene_root, Spatial_query::region_contents);
    }
    tooltip("Lists the meshes whose bounds intersect the bounds of the selected meshes.");
    ImGui::SameLine();
    if (ImGui::Button("Height Map")) {
        queue_spatial_query(scene_root, Spatial_query::height_map);
    }
    tooltip("Top surface heights over the selected meshes' bounds and one module around them, one cell per module: digits 0 (lowest) to 9 (highest), '.' without a surface.");
    ImGui::EndDisabled();
    if (!m_region_summary.empty()) {
        ImGui::TextUnformatted(m_region_summary.c_str());
        query_entries_imgui("region", m_region_meshes);
    }
    ImGui::SetNextItemWidth(ImGui::GetContentRegionAvail().x * 0.5f);
    ImGui::InputText("Exclude Tags", &m_exclude_tags_text);
    tooltip("Comma separated tags: pieces carrying one take no part in the overlap report and in the level check's support and overlap parts.");
    if (ImGui::Button("Overlap Report")) {
        queue_spatial_query(scene_root, Spatial_query::overlap_report);
    }
    tooltip("Lists pairs of the selected meshes, or of every kit piece without a selection, that interpenetrate by more than 1 cm, with the depth.");
    ImGui::SameLine();
    if (ImGui::Button("Level Check")) {
        queue_spatial_query(scene_root, Spatial_query::level_check);
    }
    tooltip("Over every kit piece: unsupported pieces, overlaps, unreachable navigation islands over 1 m2 and walkable shapes whose parameter values the agent cannot walk.");
    if (!m_overlap_summary.empty()) {
        ImGui::TextUnformatted(m_overlap_summary.c_str());
        query_rows_imgui("overlaps", m_overlap_rows);
    }
    if (!m_check_summary.empty()) {
        ImGui::TextWrapped("%s", m_check_summary.c_str());
        query_rows_imgui("findings", m_check_rows);
    }
    if (!m_height_map_summary.empty()) {
        ImGui::TextWrapped("%s", m_height_map_summary.c_str());
        // The pictures are character grids: monospace keeps the columns aligned.
        ImFont* const mono_font = m_imgui_renderer.mono_font();
        if (!m_height_map_text.empty()) {
            if (mono_font != nullptr) {
                ImGui::PushFont(mono_font, 0.0f);
            }
            ImGui::TextUnformatted(m_height_map_text.c_str());
            if (mono_font != nullptr) {
                ImGui::PopFont();
            }
        }
        if (!m_island_text.empty()) {
            ImGui::TextUnformatted("Islands (# not walkable):");
            if (mono_font != nullptr) {
                ImGui::PushFont(mono_font, 0.0f);
            }
            ImGui::TextUnformatted(m_island_text.c_str());
            if (mono_font != nullptr) {
                ImGui::PopFont();
            }
        }
    }
}

void Level_kit_window::query_entries_imgui(const char* id, const std::vector<std::weak_ptr<erhe::scene::Mesh>>& meshes)
{
    ImGui::PushID(id);
    for (std::size_t i = 0, end = meshes.size(); i < end; ++i) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = meshes[i].lock();
        ImGui::PushID(static_cast<int>(i));
        if (!mesh) {
            ImGui::TextDisabled("(removed)");
        } else if (ImGui::Selectable(mesh->get_name().c_str(), mesh->is_selected())) {
            m_context.selection->set_selection({mesh});
        }
        ImGui::PopID();
    }
    ImGui::PopID();
}

void Level_kit_window::query_rows_imgui(const char* id, const std::vector<Spatial_query_row>& rows)
{
    ImGui::PushID(id);
    for (std::size_t i = 0, end = rows.size(); i < end; ++i) {
        const Spatial_query_row& row = rows[i];
        bool removed  = false;
        bool selected = row.mesh_count > 0;
        for (std::size_t j = 0; j < row.mesh_count; ++j) {
            const std::shared_ptr<erhe::scene::Mesh> mesh = row.meshes[j].lock();
            removed  = removed || !mesh;
            selected = selected && mesh && mesh->is_selected();
        }
        ImGui::PushID(static_cast<int>(i));
        if (removed) {
            ImGui::TextDisabled("(removed) %s", row.label.c_str());
        } else if (ImGui::Selectable(row.label.c_str(), selected) && (row.mesh_count > 0)) {
            std::vector<std::shared_ptr<erhe::Item_base>> items;
            for (std::size_t j = 0; j < row.mesh_count; ++j) {
                items.push_back(row.meshes[j].lock());
            }
            m_context.selection->set_selection(items);
        }
        ImGui::PopID();
    }
    ImGui::PopID();
}

void Level_kit_window::select_meshes(const std::vector<std::weak_ptr<erhe::scene::Mesh>>& meshes)
{
    std::vector<std::shared_ptr<erhe::Item_base>> items;
    for (const std::weak_ptr<erhe::scene::Mesh>& weak_mesh : meshes) {
        const std::shared_ptr<erhe::scene::Mesh> mesh = weak_mesh.lock();
        if (mesh) {
            items.push_back(mesh);
        }
    }
    m_context.selection->set_selection(items);
}

void Level_kit_window::queue_spatial_query(const std::shared_ptr<Scene_root>& scene_root, const Spatial_query query)
{
    m_context.imgui_windows->queue(
        [this, weak_scene_root = std::weak_ptr<Scene_root>{scene_root}, query]() {
            const std::shared_ptr<Scene_root> target = weak_scene_root.lock();
            if (!target || !m_context.app_scenes->is_host_registered(target.get())) {
                return;
            }
            switch (query) {
                case Spatial_query::support_report:  run_support_report (*target); break;
                case Spatial_query::region_contents: run_region_contents(*target); break;
                case Spatial_query::height_map:      run_height_map     (*target); break;
                case Spatial_query::overlap_report:  run_overlap_report (*target); break;
                case Spatial_query::level_check:     run_level_check    (*target); break;
                default: break;
            }
            // The results hold the meshes weakly only.
            m_query_meshes.clear();
            m_support_results.clear();
            m_overlap_report.overlaps.clear();
            m_level_check.findings.clear();
            m_level_check.pieces.clear();
        }
    );
}

void Level_kit_window::run_support_report(Scene_root& scene_root)
{
    collect_selected_meshes(scene_root, m_query_meshes);
    const bool selected = !m_query_meshes.empty();
    if (!selected) {
        get_kit_piece_meshes(scene_root, m_query_meshes);
    }
    find_support(scene_root, m_query_meshes, c_default_support_tolerance, m_support_results);
    m_unsupported.clear();
    for (const Support_result& result : m_support_results) {
        if (!result.supported) {
            m_unsupported.push_back(result.mesh);
        }
    }
    m_support_summary = fmt::format(
        "{} checked: {}, unsupported: {}", selected ? "Selected meshes" : "Kit pieces", m_support_results.size(), m_unsupported.size()
    );
}

void Level_kit_window::run_region_contents(Scene_root& scene_root)
{
    collect_selected_meshes(scene_root, m_query_meshes);
    erhe::math::Aabb bounds{};
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : m_query_meshes) {
        const erhe::math::Aabb mesh_bounds = mesh->get_aabb_world();
        if (mesh_bounds.is_valid_3d()) {
            bounds.include(mesh_bounds);
        }
    }
    m_region_meshes.clear();
    if (!bounds.is_valid_3d()) {
        m_region_summary = "The selected meshes have no bounds.";
        return;
    }
    const Level_region region{.shape = Level_region_shape::box, .min = bounds.min, .max = bounds.max};
    find_region_contents(scene_root, region, m_query_meshes);
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : m_query_meshes) {
        m_region_meshes.push_back(mesh);
    }
    m_region_summary = fmt::format(
        "Box ({:.2f}, {:.2f}, {:.2f}) - ({:.2f}, {:.2f}, {:.2f}): {} meshes",
        bounds.min.x, bounds.min.y, bounds.min.z, bounds.max.x, bounds.max.y, bounds.max.z, m_region_meshes.size()
    );
}

void Level_kit_window::run_height_map(Scene_root& scene_root)
{
    collect_selected_meshes(scene_root, m_query_meshes);
    erhe::math::Aabb bounds{};
    for (const std::shared_ptr<erhe::scene::Mesh>& mesh : m_query_meshes) {
        const erhe::math::Aabb mesh_bounds = mesh->get_aabb_world();
        if (mesh_bounds.is_valid_3d()) {
            bounds.include(mesh_bounds);
        }
    }
    m_height_map_text.clear();
    m_island_text.clear();
    if (!bounds.is_valid_3d()) {
        m_height_map_summary = "The selected meshes have no bounds.";
        return;
    }
    // The bounds grown by one module on every side: the rays start above them and end below.
    const float           module = m_context.level_kits->get_lengths(scene_root).module;
    const glm::vec3       margin{module};
    const Height_map_grid grid   = make_height_map_grid(bounds.min - margin, bounds.max + margin, module);
    if ((grid.columns * grid.rows) > c_max_height_map_cells) {
        m_height_map_summary = fmt::format(
            "{} x {} cells exceed the limit of {}: select a smaller area.", grid.columns, grid.rows, c_max_height_map_cells
        );
        return;
    }
    make_height_map(scene_root, grid, m_height_map);
    const Height_range range = get_height_range(m_height_map.cells);
    write_height_text(grid, m_height_map.cells, m_height_map_text);
    if (m_height_map.navigation_available) {
        write_island_text(grid, m_height_map.cells, m_island_text);
    }
    m_height_map_summary = range.valid
        ? fmt::format(
            "{} x {} cells of {:.2f} m, rows from z {:.2f}, columns from x {:.2f}; 0 = {:.2f} m, 9 = {:.2f} m{}",
            grid.columns, grid.rows, module, grid.min.z, grid.min.x, range.min, range.max,
            m_height_map.navigation_stale ? "; navigation mesh stale" : ""
        )
        : fmt::format("{} x {} cells of {:.2f} m: no surface", grid.columns, grid.rows, module);
}

namespace {

void read_exclude_tags(const std::string& text, std::vector<std::string>& out_tags)
{
    std::set<std::string> tags;
    erhe::Item_base::tags_from_string(text, tags);
    out_tags.assign(tags.begin(), tags.end());
}

} // anonymous namespace

void Level_kit_window::run_overlap_report(Scene_root& scene_root)
{
    collect_selected_meshes(scene_root, m_query_meshes);
    const bool selected = !m_query_meshes.empty();
    if (!selected) {
        get_kit_piece_meshes(scene_root, m_query_meshes);
    }
    read_exclude_tags(m_exclude_tags_text, m_exclude_tags);
    find_overlaps(m_query_meshes, c_default_overlap_tolerance, m_exclude_tags, m_overlap_report);
    m_overlap_rows.clear();
    for (const Overlap_result& overlap : m_overlap_report.overlaps) {
        m_overlap_rows.push_back(Spatial_query_row{
            .label      = fmt::format(
                "{} - {}: {:.3f} m{}", overlap.mesh_a->get_name(), overlap.mesh_b->get_name(), overlap.depth,
                (overlap.measure == Overlap_measure::exact) ? "" : fmt::format(" ({})", c_str(overlap.measure))
            ),
            .meshes     = {overlap.mesh_a, overlap.mesh_b},
            .mesh_count = 2
        });
    }
    m_overlap_summary = fmt::format(
        "{} tested: {} of {}, pairs by bounds: {}, overlapping: {}",
        selected ? "Selected meshes" : "Kit pieces", m_overlap_report.tested_count, m_query_meshes.size(),
        m_overlap_report.bounds_pair_count, m_overlap_rows.size()
    );
}

void Level_kit_window::run_level_check(Scene_root& scene_root)
{
    read_exclude_tags(m_exclude_tags_text, m_exclude_tags);
    const Level_check_options options{.exclude_tags = m_exclude_tags};
    editor::run_level_check(scene_root, m_context.level_kits->get_library(), options, m_level_check);
    m_check_rows.clear();
    for (const Level_finding& finding : m_level_check.findings) {
        m_check_rows.push_back(Spatial_query_row{
            .label      = fmt::format("{}: {}", c_str(finding.kind), finding.detail),
            .meshes     = {finding.meshes[0], finding.meshes[1]},
            .mesh_count = finding.mesh_count
        });
    }
    m_check_summary = fmt::format(
        "Kit pieces: {} ({} excluded), findings: {}; {}",
        m_level_check.piece_count, m_level_check.excluded_count, m_check_rows.size(),
        !m_level_check.navigation_available
            ? "no navigation mesh: islands not checked"
            : (m_level_check.navigation_stale ? "navigation mesh stale" : "navigation mesh current")
    );
}

} // namespace editor

#include "windows/inventory_window.hpp"
#include "windows/inventory_slot_payload.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "app_scenes.hpp"
#include "app_settings.hpp"
#include "assets/asset_manager.hpp"
#include "assets/asset_reference_config.hpp"
#include "brushes/brush.hpp"
#include "brushes/brush_thumbnail.hpp"
#include "content_library/content_library.hpp"
#include "editor_log.hpp"
#include "operations/library_attach_operation.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"
#include "graph_editor/graph_editor_window_base.hpp"
#include "graph_editor/graph_node_drag_payload.hpp"
#include "graphics/icon_set.hpp"
#include "graphics/thumbnails.hpp"
#include "level/kit_item.hpp"
#include "level/kit_item_payload.hpp"
#include "level/kit_item_slot.hpp"
#include "level/kit_thumbnails.hpp"
#include "level/level_kits.hpp"
#include "preview/brush_preview.hpp"
#include "preview/material_preview.hpp"
#include "erhe_primitive/material.hpp"
#include "operations/operation_drag_payload.hpp"
#include "operations/operations_window.hpp"
#include "tools/hotbar.hpp"
#include "tools/tool.hpp"
#include "tools/tools.hpp"

#include "config/generated/inventory_slot.hpp"
#include "config/generated/inventory_config.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_commands/commands.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_utility/bit_helpers.hpp"

#include <fmt/format.h>

#include <imgui/imgui.h>

#include <algorithm>
#include <cstdio>

namespace editor {

namespace {

constexpr float c_slot_size = 48.0f;

using Slot_section = Slot_drag_payload::Section;

// Asset key of a saved slot reference: the v4 brush_asset / material_asset
// key when present, else the legacy pre-v4 name migrated to a scene_local
// key (same semantics the name-based lookup had).
[[nodiscard]] auto slot_asset_key(const Asset_reference_data& asset, const std::string& legacy_name, const Asset_type type) -> Asset_key
{
    Asset_key key = to_asset_key(asset);
    if (key.is_empty() && !legacy_name.empty()) {
        key = Asset_key{.scope = Asset_scope::scene_local, .type = type, .name = legacy_name};
    }
    return key;
}

} // anonymous namespace

void Inventory_window::set_slot_labels(Slot_entry& slot, const bool hotbar, const int index)
{
    const std::string label = hotbar
        ? fmt::format("inventory hotbar slot {}", index + 1)
        : fmt::format("inventory grid slot {}", index + 1);
    slot.brush   .set_user_label(label);
    slot.material.set_user_label(label);
}

Inventory_window::Inventory_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    App_context&                 app_context,
    App_message_bus&             app_message_bus,
    const Inventory_config&      config
)
    : Imgui_window      {imgui_renderer, imgui_windows, "Inventory", "inventory"}
    , m_context          {app_context}
    , m_column_count     {config.column_count}
    , m_row_count        {config.row_count}
    , m_hotbar_slot_count{config.hotbar_slot_count}
    , m_known_tools      {config.known_tools}
{
    // The hotbar has copies of its row, which it changes too.
    m_kit_shape_changed_subscription = app_message_bus.kit_shape_changed.subscribe(
        [this](Kit_shape_changed_message& message) {
            for (std::vector<Slot_entry>* const slots : {&m_grid_slots, &m_hotbar_slots}) {
                for (Slot_entry& slot : *slots) {
                    m_context.level_kits->follow_shape_change(message, slot.kit_item);
                }
            }
        }
    );
    const int grid_count = m_column_count * m_row_count;
    m_grid_slots.resize(grid_count);
    m_hotbar_slots.resize(m_hotbar_slot_count);

    // Tool, command, graph node and kit fields resolve after the tools are registered (collect_tools). Brush / material
    // references need no deferred pass: their keys go straight into the Slot_entry Asset_references here and resolve
    // lazily (resolve_slot_references).
    m_saved_grid_slots   = config.grid_slots;
    m_saved_hotbar_slots = config.hotbar_slots;

    const auto load_slot_references = [](std::vector<Slot_entry>& slots, const std::vector<Inventory_slot>& saved_slots, const bool hotbar) {
        for (int i = 0; i < static_cast<int>(slots.size()); ++i) {
            Slot_entry& entry = slots[i];
            if (i < static_cast<int>(saved_slots.size())) {
                const Inventory_slot& saved = saved_slots[i];
                entry.brush   .set_key(slot_asset_key(saved.brush_asset,    saved.brush_name,    Asset_type::brush));
                entry.material.set_key(slot_asset_key(saved.material_asset, saved.material_name, Asset_type::material));
            }
            set_slot_labels(entry, hotbar, i);
        }
    };
    load_slot_references(m_grid_slots,   config.grid_slots,   false);
    load_slot_references(m_hotbar_slots, config.hotbar_slots, true);
}

void Inventory_window::collect_tools()
{
    m_all_tools.clear();
    const std::vector<Tool*>& tools = m_context.tools->get_tools();
    for (Tool* tool : tools) {
        const char* icon = tool->get_icon();
        if (icon == nullptr) {
            continue;
        }
        if (erhe::utility::test_bit_set(tool->get_flags(), Tool_flags::toolbox)) {
            m_all_tools.push_back(tool);
        }
    }

    resolve_saved_slots(m_grid_slots,   m_saved_grid_slots,   false);
    resolve_saved_slots(m_hotbar_slots, m_saved_hotbar_slots, true);
    m_saved_grid_slots.clear();
    m_saved_hotbar_slots.clear();

    // The default scene's content library normally exists by now, so saved
    // brush / material references resolve here; scenes still loading resolve
    // in imgui(). apply_hotbar() below picks up any resolved hotbar slots.
    resolve_slot_references();

    // A toolbox tool the saved state does not know (a first run included)
    // resets the hotbar to all tools.
    if (has_new_tool()) {
        reset_hotbar_to_tools();
        touch_settings();
    }
    m_known_tools.clear();
    for (const Tool* tool : m_all_tools) {
        m_known_tools.emplace_back(tool->get_description());
    }

    apply_hotbar();
}

void Inventory_window::resolve_saved_slots(std::vector<Slot_entry>& slots, const std::vector<Inventory_slot>& saved_slots, const bool hotbar)
{
    for (std::size_t i = 0, end = std::min(slots.size(), saved_slots.size()); i < end; ++i) {
        const Inventory_slot& saved = saved_slots[i];
        Slot_entry&           slot  = slots[i];
        slot.tool = resolve_tool(saved.tool_name);
        if (!saved.command_name.empty() && (m_context.commands != nullptr)) {
            slot.command          = m_context.commands->find_command(saved.command_name);
            slot.operation_params = saved.operation_params;
        }
        // Graph-node slots are plain strings; no resolution needed.
        slot.graph_node_kind  = saved.graph_node_kind;
        slot.graph_node_type  = saved.graph_node_type;
        slot.graph_node_label = saved.graph_node_label;
        if (saved.kit_shape.empty() || (m_context.level_kits == nullptr)) {
            continue;
        }
        const Kit_item_slot_reading reading = read_kit_item_slot(m_context.level_kits->get_library(), saved);
        slot.clear();
        if (reading.item.has_value()) {
            slot.tool     = m_context.brush_tool;
            slot.kit_item = reading.item.value();
        } else {
            log_tools->warn("Inventory {} slot {}: kit item '{}' left vacant: {}", hotbar ? "hotbar" : "grid", i + 1, saved.kit_shape, reading.problem);
        }
    }
}

auto Inventory_window::has_new_tool() const -> bool
{
    for (const Tool* tool : m_all_tools) {
        if (std::find(m_known_tools.begin(), m_known_tools.end(), tool->get_description()) == m_known_tools.end()) {
            return true;
        }
    }
    return false;
}

void Inventory_window::reset_hotbar_to_tools()
{
    m_hotbar_slot_count = std::max(m_hotbar_slot_count, static_cast<int>(m_all_tools.size()));
    m_hotbar_slots.clear();
    m_hotbar_slots.resize(m_hotbar_slot_count);
    for (int i = 0; i < m_hotbar_slot_count; ++i) {
        if (i < static_cast<int>(m_all_tools.size())) {
            m_hotbar_slots[i].tool = m_all_tools[i];
        }
        set_slot_labels(m_hotbar_slots[i], true, i);
    }
}

auto Inventory_window::resolve_slot_references() -> bool
{
    Asset_manager* const asset_manager = m_context.asset_manager;
    if (asset_manager == nullptr) {
        return false;
    }
    bool hotbar_changed = false;
    const auto resolve_slots = [asset_manager, &hotbar_changed](std::vector<Slot_entry>& slots, const bool hotbar) {
        for (Slot_entry& slot : slots) {
            for (Asset_reference* const reference : { &slot.brush, &slot.material }) {
                // needs_resolve(), not "== unresolved": a reference whose
                // container is still loading is `pending` and must keep being
                // retried on later frames.
                if (!reference->needs_resolve() || reference->get_key().is_empty()) {
                    continue;
                }
                if (reference->resolve(*asset_manager)) {
                    hotbar_changed = hotbar_changed || hotbar;
                }
            }
        }
    };
    resolve_slots(m_grid_slots,   false);
    resolve_slots(m_hotbar_slots, true);
    return hotbar_changed;
}

auto Inventory_window::resolve_tool(const std::string& tool_name) const -> Tool*
{
    if (tool_name.empty()) {
        return nullptr;
    }
    for (Tool* tool : m_all_tools) {
        if (tool->get_description() == tool_name) {
            return tool;
        }
    }
    return nullptr;
}

auto Inventory_window::render_slot(const int id, Slot_entry& slot, const bool is_source, const bool is_target, const int section, const int slot_index) -> bool
{
    // Presence means a RESOLVED reference (parity with the legacy behavior
    // for a not-yet-loaded name): an unresolved key renders as vacant but
    // still persists through write_config.
    const std::shared_ptr<Brush>                     slot_brush    = slot.get_brush();
    const std::shared_ptr<erhe::primitive::Material> slot_material = slot.get_material();

    bool changed  = false;
    bool has_item = (slot.tool != nullptr) || slot_brush || slot_material || (slot.command != nullptr) || !slot.graph_node_type.empty() || slot.is_kit_slot();

    const ImVec2 button_size{c_slot_size, c_slot_size};

    // Background color
    const ImVec4 bg_color = has_item
        ? ImVec4{0.2f, 0.2f, 0.5f, 0.8f}
        : ImVec4{0.1f, 0.1f, 0.15f, 0.6f};

    ImGui::PushID(id);

    bool thumbnail_drawn = false;

    // Kit slot: the shape's thumbnail; a click activates it (doc/editor/level_tools.md "Kit slots").
    if (slot.is_kit_slot() && (m_context.level_kits != nullptr)) {
        thumbnail_drawn = true;
        const bool pressed = kit_slot_button(slot);
        if (ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", make_kit_item_tooltip(slot.kit_item).c_str());
        }
        if (pressed && is_target) {
            m_context.level_kits->activate_kit_item(slot.kit_item);
        }
    }

    // Brush slot: render thumbnail
    if (!thumbnail_drawn && slot_brush && m_context.thumbnails && m_context.brush_preview) {
        std::shared_ptr<Brush> brush = slot_brush;
        // Tier 2 (doc/editor/brushes.md G3): the slot spins
        // while the brush geometry is being prepared and keeps its size.
        const Brush_thumbnail_placement placement{.size = c_slot_size};
        thumbnail_drawn = (draw_brush_thumbnail(m_context, brush, placement) != Brush_thumbnail_result::icon);
        if (thumbnail_drawn && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", brush->get_name().c_str());
        }
    }

    // Material slot: render thumbnail
    if (!thumbnail_drawn && slot_material && m_context.thumbnails && m_context.material_preview) {
        std::shared_ptr<erhe::primitive::Material> material = slot_material;
        thumbnail_drawn = m_context.thumbnails->draw(
            material,
            [&context = m_context, material](erhe::graphics::Command_buffer& command_buffer, const std::shared_ptr<erhe::graphics::Texture>& texture, unsigned int /*texture_layer*/, int64_t) {
                context.material_preview->render_preview(command_buffer, texture, material);
            },
            c_slot_size
        );
        if (thumbnail_drawn && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", material->get_name().c_str());
        }
    }

    if (!thumbnail_drawn) {
        // Tool slot, operation slot, or empty: render a button
        ImGui::PushStyleColor(ImGuiCol_Button,        bg_color);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,  ImVec4{0.3f, 0.3f, 0.6f, 0.9f});
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,   ImVec4{0.4f, 0.4f, 0.7f, 1.0f});

        if (slot.tool != nullptr) {
            const char*  icon      = slot.tool->get_icon();
            ImFont*      icon_font = slot.tool->get_icon_font();
            const float  font_size =
                m_context.imgui_renderer->get_imgui_settings().scale_factor *
                m_context.imgui_renderer->get_imgui_settings().icon_font_size;

            if ((icon != nullptr) && (icon_font != nullptr)) {
                ImGui::PushFont(icon_font, font_size);
                ImGui::Button(icon, button_size);
                ImGui::PopFont();
            } else {
                ImGui::Button("?", button_size);
            }
        } else if (slot.command != nullptr) {
            // Operation slot: a labeled button that invokes the stored operation
            // (with its frozen params) against the current selection on click.
            // ImGui::Button returns false when the click became a drag, so the
            // click-vs-drag distinction is handled for us.
            if (ImGui::Button(operation_short_label(slot.command), button_size) && (m_context.operations != nullptr)) {
                m_context.operations->run_operation(slot.command, slot.operation_params);
            }
        } else if (!slot.graph_node_type.empty()) {
            // Graph-node slot: a labeled button that spawns the node type in
            // its graph editor window (on the window's spawn grid) on click.
            if (ImGui::Button(slot.graph_node_label.c_str(), button_size)) {
                Graph_editor_window_base* window = Graph_editor_window_base::find_window_by_kind(m_context, slot.graph_node_kind.c_str());
                if (window != nullptr) {
                    window->spawn_node_from_slot(slot.graph_node_type);
                }
            }
        } else {
            ImGui::Button("##empty", button_size);
        }

        ImGui::PopStyleColor(3);

        // Tooltip for tools
        if ((slot.tool != nullptr) && !slot_brush && !slot_material && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", slot.tool->get_description());
        }
        // Tooltip for operation slots: the full (dotted) command name.
        if ((slot.tool == nullptr) && (slot.command != nullptr) && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s", slot.command->get_name());
        }
        // Tooltip for graph-node slots: label plus the owning editor kind.
        if (!slot.graph_node_type.empty() && ImGui::IsItemHovered()) {
            ImGui::SetTooltip("%s (%s node)", slot.graph_node_label.c_str(), slot.graph_node_kind.c_str());
        }
    }

    // MCP (get_imgui_items) addresses the slot's item as "Inventory grid slot N" / "Inventory hotbar slot N".
    if (((section == 1) || (section == 2)) && erhe::imgui::is_item_recording()) {
        erhe::imgui::set_item_debug_label(fmt::format("Inventory {} slot {}", (section == 2) ? "hotbar" : "grid", slot_index + 1));
    }

    // Drag source
    if (is_source && has_item) {
        if (ImGui::BeginDragDropSource(ImGuiDragDropFlags_SourceAllowNullID)) {
            Slot_drag_payload drag{
                .tool     = slot.tool,
                .brush    = slot_brush.get(),
                .material = slot_material.get(),
                .command  = slot.command,
                .params   = slot.operation_params,
                .section  = static_cast<Slot_section>(section),
                .index    = slot_index
            };
            snprintf(drag.graph_node_kind,  sizeof(drag.graph_node_kind),  "%s", slot.graph_node_kind.c_str());
            snprintf(drag.graph_node_type,  sizeof(drag.graph_node_type),  "%s", slot.graph_node_type.c_str());
            snprintf(drag.graph_node_label, sizeof(drag.graph_node_label), "%s", slot.graph_node_label.c_str());
            ImGui::SetDragDropPayload(c_inventory_slot_payload_type, &drag, sizeof(Slot_drag_payload));
            if (slot.is_kit_slot()) {
                ImGui::TextUnformatted(slot.kit_item.get_display_name().c_str());
            } else if (slot_brush) {
                ImGui::Text("%s", slot_brush->get_name().c_str());
            } else if (slot_material) {
                ImGui::Text("%s", slot_material->get_name().c_str());
            } else if (slot.tool != nullptr) {
                ImGui::Text("%s", slot.tool->get_description());
            } else if (slot.command != nullptr) {
                ImGui::Text("%s", slot.command->get_name());
            } else if (!slot.graph_node_type.empty()) {
                ImGui::Text("%s", slot.graph_node_label.c_str());
            }
            ImGui::EndDragDropSource();
        }
    }

    // Right-click to clear
    if (is_target && has_item && ImGui::IsItemClicked(ImGuiMouseButton_Right)) {
        slot.clear(); // releases the asset userships
        changed = true;
    }

    // Drop target
    if (is_target) {
        if (ImGui::BeginDragDropTarget()) {
            // Accept inventory slot drops (swap)
            const ImGuiPayload* slot_payload = ImGui::AcceptDragDropPayload(c_inventory_slot_payload_type);
            if (slot_payload != nullptr) {
                const Slot_drag_payload& source = *static_cast<const Slot_drag_payload*>(slot_payload->Data);

                // Find the source slot and swap (palette sources are copy-only)
                Slot_entry* source_slot = nullptr;
                if (source.section == Slot_section::grid) {
                    if ((source.index >= 0) && (source.index < static_cast<int>(m_grid_slots.size()))) {
                        source_slot = &m_grid_slots[source.index];
                    }
                } else if (source.section == Slot_section::hotbar) {
                    if ((source.index >= 0) && (source.index < static_cast<int>(m_hotbar_slots.size()))) {
                        source_slot = &m_hotbar_slots[source.index];
                    }
                }

                if (source_slot != nullptr) {
                    // Swap the real entries (not a payload reconstruction):
                    // the Asset_references travel whole, so an unresolved key
                    // moves with its slot content and a resolved reference
                    // keeps its usership (re-registered by the copies).
                    Slot_entry old_dest = slot;
                    slot         = *source_slot;
                    *source_slot = old_dest;
                    set_slot_labels(*source_slot, source.section == Slot_section::hotbar, source.index);
                    changed = true;
                } else if (source.section == Slot_section::palette) {
                    // Palette: copy only. Reconstruct from the payload;
                    // adopt() records exactly the dragged objects as this
                    // slot's asset userships. Palette entries are tool slots:
                    // a kit slot travels whole, it is never reconstructed.
                    Slot_entry source_entry;
                    source_entry.tool = source.tool;
                    if ((source.brush != nullptr) && (m_context.asset_manager != nullptr)) {
                        source_entry.brush.adopt(*m_context.asset_manager, std::dynamic_pointer_cast<erhe::Item_base>(source.brush->shared_from_this()));
                    }
                    if ((source.material != nullptr) && (m_context.asset_manager != nullptr)) {
                        source_entry.material.adopt(*m_context.asset_manager, std::dynamic_pointer_cast<erhe::Item_base>(source.material->shared_from_this()));
                    }
                    source_entry.command          = source.command;
                    source_entry.operation_params = source.params;
                    source_entry.graph_node_kind  = source.graph_node_kind;
                    source_entry.graph_node_type  = source.graph_node_type;
                    source_entry.graph_node_label = source.graph_node_label;
                    slot = source_entry;
                    changed = true;
                }
            }

            // Accept a kit item dragged out of the Level Kit window: a copy of it as it was when the drag started.
            const ImGuiPayload* kit_payload = ImGui::AcceptDragDropPayload(c_kit_item_payload_type);
            if ((kit_payload != nullptr) && (m_context.level_kits != nullptr)) {
                const Kit_item_payload& payload = *static_cast<const Kit_item_payload*>(kit_payload->Data);
                const Kit_item* const   item    = m_context.level_kits->find_dragged_kit_item(payload);
                if ((item != nullptr) && item->is_valid()) {
                    slot.clear();
                    slot.tool     = m_context.brush_tool;
                    slot.kit_item = *item;
                    changed = true;
                }
            }

            // Accept an operation dragged out of the Operations window.
            const ImGuiPayload* op_payload = ImGui::AcceptDragDropPayload(c_operation_payload_type);
            if (op_payload != nullptr) {
                const Operation_drag_payload& op = *static_cast<const Operation_drag_payload*>(op_payload->Data);
                slot.clear();
                slot.command          = op.command;
                slot.operation_params = op.params;
                changed = true;
            }

            // Accept a node type dragged out of a graph editor's node palette.
            const ImGuiPayload* graph_node_payload = ImGui::AcceptDragDropPayload(c_graph_node_payload_type);
            if (graph_node_payload != nullptr) {
                const Graph_node_drag_payload& node = *static_cast<const Graph_node_drag_payload*>(graph_node_payload->Data);
                slot.clear();
                slot.graph_node_kind  = node.kind;
                slot.graph_node_type  = node.type_name;
                slot.graph_node_label = node.label;
                changed = true;
            }

            // Accept content-library resource drops (brushes and materials);
            // a resource prim's payload is named for its own class.
            const ImGuiPayload* node_payload = ImGui::AcceptDragDropPayload(Brush::static_type_name.data());
            if (node_payload == nullptr) {
                node_payload = ImGui::AcceptDragDropPayload(erhe::primitive::Material::static_type_name.data());
            }
            if ((node_payload != nullptr) && (m_context.asset_manager != nullptr)) {
                erhe::Item_base* item_base = *static_cast<erhe::Item_base**>(node_payload->Data);
                const std::shared_ptr<erhe::Item_base> node = (item_base != nullptr) ? item_base->shared_from_this() : std::shared_ptr<erhe::Item_base>{};
                if (node) {
                    std::shared_ptr<Brush> dropped_brush = std::dynamic_pointer_cast<Brush>(node);
                    if (dropped_brush) {
                        slot.clear();
                        slot.brush.adopt(*m_context.asset_manager, dropped_brush);
                        slot.tool     = m_context.brush_tool;
                        changed       = true;
                    }
                    std::shared_ptr<erhe::primitive::Material> dropped_material =
                        std::dynamic_pointer_cast<erhe::primitive::Material>(node);
                    if (dropped_material) {
                        const std::shared_ptr<Brush> current_brush = slot.get_brush();
                        if (current_brush) {
                            // Slot has a brush: find or create a forked brush with this material
                            const std::shared_ptr<Brush> forked_brush = find_or_create_brush_with_material(current_brush, dropped_material);
                            Tool* const                  slot_tool    = slot.tool;
                            slot.clear();
                            slot.brush.adopt(*m_context.asset_manager, forked_brush);
                            slot.tool = slot_tool;
                        } else {
                            // Empty, tool or kit slot: make it a material slot
                            slot.clear();
                            slot.material.adopt(*m_context.asset_manager, dropped_material);
                            slot.tool     = m_context.material_paint_tool;
                        }
                        changed = true;
                    }
                }
            }

            ImGui::EndDragDropTarget();
        }
    }

    ImGui::PopID();

    // Re-stamp the usership labels after any slot content change: swaps and
    // palette copies bring references carrying another slot's (or an empty)
    // label.
    if (changed && ((section == 1) || (section == 2))) {
        set_slot_labels(slot, section == 2, slot_index);
    }

    return changed;
}

auto Inventory_window::find_slot(const Slot_drag_payload::Section section, const int slot_index) -> Slot_entry*
{
    std::vector<Slot_entry>* const slots =
        (section == Slot_section::grid)   ? &m_grid_slots   :
        (section == Slot_section::hotbar) ? &m_hotbar_slots : nullptr;
    if ((slots == nullptr) || (slot_index < 0) || (slot_index >= static_cast<int>(slots->size()))) {
        return nullptr;
    }
    return &slots->at(static_cast<std::size_t>(slot_index));
}

auto Inventory_window::get_slots(const Slot_drag_payload::Section section) const -> const std::vector<Slot_entry>*
{
    return
        (section == Slot_section::grid)   ? &m_grid_slots   :
        (section == Slot_section::hotbar) ? &m_hotbar_slots : nullptr;
}

void Inventory_window::on_slot_changed(const Slot_drag_payload::Section section, const int slot_index)
{
    Slot_entry* const slot = find_slot(section, slot_index);
    if (slot != nullptr) {
        set_slot_labels(*slot, section == Slot_section::hotbar, slot_index);
    }
    if (section == Slot_section::hotbar) {
        apply_hotbar();
    }
    touch_settings();
}

auto Inventory_window::adopt_into_slot(const Slot_drag_payload::Section section, const int slot_index, const std::shared_ptr<erhe::Item_base>& item) -> bool
{
    Slot_entry* const slot = find_slot(section, slot_index);
    if ((slot == nullptr) || (m_context.asset_manager == nullptr)) {
        return false;
    }
    if (!item) {
        if (slot->is_kit_slot()) {
            slot->clear();
        } else {
            slot->brush   .set_key(Asset_key{});
            slot->material.set_key(Asset_key{});
        }
        on_slot_changed(section, slot_index);
        return true;
    }
    const std::shared_ptr<Brush> brush = std::dynamic_pointer_cast<Brush>(item);
    if (brush) {
        slot->clear();
        slot->brush.adopt(*m_context.asset_manager, brush);
        slot->tool = m_context.brush_tool;
        on_slot_changed(section, slot_index);
        return true;
    }
    const std::shared_ptr<erhe::primitive::Material> material = std::dynamic_pointer_cast<erhe::primitive::Material>(item);
    if (material) {
        slot->clear();
        slot->material.adopt(*m_context.asset_manager, material);
        slot->tool = m_context.material_paint_tool;
        on_slot_changed(section, slot_index);
        return true;
    }
    return false;
}

auto Inventory_window::set_kit_item_slot(const Slot_drag_payload::Section section, const int slot_index, const Kit_item& item) -> bool
{
    Slot_entry* const slot = find_slot(section, slot_index);
    if ((slot == nullptr) || !item.is_valid()) {
        return false;
    }
    slot->clear();
    slot->tool     = m_context.brush_tool;
    slot->kit_item = item;
    on_slot_changed(section, slot_index);
    return true;
}

auto Inventory_window::set_tool_slot(const Slot_drag_payload::Section section, const int slot_index, Tool* const tool) -> bool
{
    Slot_entry* const slot = find_slot(section, slot_index);
    if (slot == nullptr) {
        return false;
    }
    slot->clear();
    slot->tool = tool;
    on_slot_changed(section, slot_index);
    return true;
}

auto Inventory_window::activate_slot(const Slot_drag_payload::Section section, const int slot_index) -> std::string
{
    Slot_entry* const slot = find_slot(section, slot_index);
    if (slot == nullptr) {
        return "slot_index out of range";
    }
    if (section == Slot_section::hotbar) {
        if (m_context.hotbar == nullptr) {
            return "the hotbar is not available";
        }
        m_context.hotbar->activate_slot(static_cast<std::size_t>(slot_index));
        return {};
    }
    // A grid slot activates on a click only as a kit slot (render_slot).
    if (!slot->is_kit_slot() || (m_context.level_kits == nullptr)) {
        return "only a kit slot of the grid activates";
    }
    m_context.level_kits->activate_kit_item(slot->kit_item);
    return {};
}

auto Inventory_window::kit_slot_button(const Slot_entry& slot) -> bool
{
    const Kit_shape_definition& shape      = *slot.kit_item.get_shape();
    Kit_thumbnails&             thumbnails = m_context.level_kits->get_thumbnails();
    if (thumbnails.prepare_slot_image(shape)) {
        static_cast<void>(thumbnails.draw(shape, c_slot_size));
    } else {
        static_cast<void>(ImGui::Button(shape.display_name.c_str(), ImVec2{c_slot_size, c_slot_size}));
    }
    // A click is a release over the slot that ended no drag: a press that starts a slot drag activates nothing.
    return ImGui::IsItemDeactivated() && ImGui::IsItemHovered() && (ImGui::GetDragDropPayload() == nullptr);
}

auto Inventory_window::find_or_create_brush_with_material(
    const std::shared_ptr<Brush>&                     original_brush,
    const std::shared_ptr<erhe::primitive::Material>& material
) -> std::shared_ptr<Brush>
{
    const std::shared_ptr<erhe::geometry::Geometry> original_geometry = original_brush->get_geometry();
    if (!original_geometry) {
        // A brush whose geometry preparation failed has nothing to fork: a
        // null geometry would match every other failed brush.
        log_brush->warn(
            "Brush '{}' has no geometry: not forked with material '{}'",
            original_brush->get_name(), material->get_name()
        );
        return {};
    }

    // Search all content libraries for the original brush and a matching fork
    for (const std::shared_ptr<Scene_root>& scene_root : m_context.app_scenes->get_scene_roots()) {
        const std::shared_ptr<Content_library>& content_library = scene_root->get_content_library();
        if (!content_library) {
            continue;
        }
        bool contains_original = false;
        std::shared_ptr<Brush> existing_fork;
        const std::vector<std::shared_ptr<Brush>>& all_brushes = content_library->get_all<Brush>();
        for (const std::shared_ptr<Brush>& b : all_brushes) {
            if (b.get() == original_brush.get()) {
                contains_original = true;
            }
            // Match by same geometry and same material pointer
            if ((b->get_geometry() == original_geometry) && (b->get_material() == material)) {
                existing_fork = b;
            }
        }

        if (existing_fork) {
            return existing_fork;
        }

        if (contains_original) {
            // The fork joins the library as an undoable insert next to the
            // original, executed now so the slot can adopt it.
            std::shared_ptr<Brush> forked = original_brush->make_with_material(material);
            const Operation_outcome outcome = m_context.operation_stack->execute_now(
                make_resource_insert_operation(m_context, content_library, forked, original_brush->get_parent().lock())
            );
            // Refused (a live edit is open, logged by the stack): the slot keeps its brush.
            return (outcome == Operation_outcome::refused) ? original_brush : forked;
        }
    }

    // Fallback: original not found in any content library, create unregistered fork
    return original_brush->make_with_material(material);
}

void Inventory_window::imgui()
{
    // Retry brush / material references whose content library was not loaded
    // yet at collect_tools() time (asynchronously loading scenes). Resolution
    // self-heals the persisted slot keys (see write_config), so it also
    // schedules the settings autosave.
    if (resolve_slot_references()) {
        apply_hotbar();
        touch_settings();
    }

    int next_id = 0;

    // --- Tools Palette (top) ---
    ImGui::TextUnformatted("Tools");
    ImGui::Separator();

    const int palette_columns = m_column_count;
    if (ImGui::BeginTable("##palette", palette_columns, ImGuiTableFlags_None)) {
        for (int i = 0; i < static_cast<int>(m_all_tools.size()); ++i) {
            ImGui::TableNextColumn();
            Slot_entry palette_entry{.tool = m_all_tools[i]};
            render_slot(++next_id, palette_entry, true, false, 0, i);
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();

    // --- Main Inventory Grid (middle) ---
    ImGui::TextUnformatted("Inventory");
    ImGui::Separator();

    bool grid_changed = false;
    if (ImGui::BeginTable("##grid", m_column_count, ImGuiTableFlags_None)) {
        const int grid_count = m_column_count * m_row_count;
        for (int i = 0; i < grid_count; ++i) {
            ImGui::TableNextColumn();
            if (render_slot(++next_id, m_grid_slots[i], true, true, 1, i)) {
                grid_changed = true;
            }
        }
        ImGui::EndTable();
    }

    ImGui::Spacing();

    // --- Hotbar (bottom) ---
    ImGui::TextUnformatted("Hotbar");
    ImGui::Separator();

    bool any_changed = false;
    if (ImGui::BeginTable("##hotbar", m_hotbar_slot_count, ImGuiTableFlags_None)) {
        for (int i = 0; i < m_hotbar_slot_count; ++i) {
            ImGui::TableNextColumn();
            if (render_slot(++next_id, m_hotbar_slots[i], true, true, 2, i)) {
                any_changed = true;
            }
        }
        ImGui::EndTable();
    }

    // Any change (including swaps involving hotbar slots from grid drops) may
    // affect the hotbar. apply_hotbar() is cheap (sets a dirty flag), so always call.
    if (any_changed || grid_changed) {
        apply_hotbar();
        // Slot contents persist into editor_settings.json (write_config via
        // the collect callback registered in editor.cpp).
        touch_settings();
    }
}

void Inventory_window::touch_settings() const
{
    if (m_context.app_settings != nullptr) {
        m_context.app_settings->settings_store().touch();
    }
}

void Inventory_window::apply_hotbar()
{
    if (m_context.hotbar == nullptr) {
        return;
    }
    // Pass all hotbar slots verbatim, including empty ones, so the hotbar renders a
    // fixed-width row (Minecraft-style) and the number-key -> slot mapping stays
    // positionally stable: key N always activates the N-th slot, whether or not the
    // slots before it are filled. Empty slots render as placeholder boxes in the
    // hotbar (see Hotbar::slot_button).
    m_context.hotbar->set_slots(m_hotbar_slots);
}

auto Inventory_window::make_config_slot(const Slot_entry& entry) -> Inventory_slot
{
    Inventory_slot slot;
    slot.tool_name        = (entry.tool != nullptr) ? entry.tool->get_description() : "";
    slot.brush_asset      = to_asset_reference_data(entry.brush.get_key());
    slot.material_asset   = to_asset_reference_data(entry.material.get_key());
    slot.command_name     = (entry.command != nullptr) ? entry.command->get_name() : "";
    slot.operation_params = entry.operation_params;
    slot.graph_node_kind  = entry.graph_node_kind;
    slot.graph_node_type  = entry.graph_node_type;
    slot.graph_node_label = entry.graph_node_label;
    write_kit_item_slot(entry.kit_item, slot);
    return slot;
}

void Inventory_window::write_config(Inventory_config& config) const
{
    config.column_count      = m_column_count;
    config.row_count         = m_row_count;
    config.hotbar_slot_count = m_hotbar_slot_count;
    config.known_tools       = m_known_tools;

    // The Asset_reference keys persist whether or not they ever resolved
    // this session (their content library may not have loaded) - saving must
    // not degrade a brush / material slot to its bare tool. Resolved
    // references write self-healed keys (uid learned on resolve). The legacy
    // brush_name / material_name fields are read-only since v4 and no longer
    // written.
    const auto write_slots = [](const std::vector<Slot_entry>& entries, std::vector<Inventory_slot>& out_slots) {
        out_slots.clear();
        for (const Slot_entry& entry : entries) {
            out_slots.push_back(make_config_slot(entry));
        }
    };
    write_slots(m_grid_slots,   config.grid_slots);
    write_slots(m_hotbar_slots, config.hotbar_slots);
}

}

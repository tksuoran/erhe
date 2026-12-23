#include "schematic/schematic_anchor_row.hpp"

#include "app_context.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "tools/selection_tool.hpp"
#include "windows/item_reference.hpp"

#include "erhe_scene/node.hpp"

#include <imgui/imgui.h>

#include <vector>

namespace editor {

auto schematic_anchor_row(App_context& context, const char* const none_text, std::shared_ptr<erhe::scene::Node>& io_node) -> bool
{
    std::shared_ptr<erhe::Item_base> value = io_node;
    Item_reference_options options;
    options.none_text          = none_text;
    options.show_select_button = false; // the canvas selection of a value node is none of the scene
    bool is_changed = item_reference_imgui(context, "##anchor", value, erhe::scene::Node::get_static_type(), options);
    if (is_changed) {
        io_node = std::dynamic_pointer_cast<erhe::scene::Node>(value);
    }
    std::shared_ptr<erhe::scene::Node> selected;
    for (const std::shared_ptr<erhe::Item_base>& item : context.selection->get_selected_items()) {
        if (selected = std::dynamic_pointer_cast<erhe::scene::Node>(item); selected) {
            break;
        }
    }
    graph_line();
    ImGui::BeginDisabled(!selected || (selected == io_node));
    if (ImGui::Button("Use Selected##anchor")) {
        io_node    = selected;
        is_changed = true;
    }
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered(ImGuiHoveredFlags_AllowWhenDisabled)) {
        ImGui::SetTooltip("%s", selected ? selected->get_name().c_str() : "Select a scene node: the handle is placed in its frame");
    }
    return is_changed;
}

} // namespace editor

#include "schematic/schematic_connector_rows.hpp"
#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/node_edge.hpp"
#include "schematic/scene_schematic.hpp"
#include "schematic/schematic_piece_node.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <iterator>

namespace editor {

namespace {

// Two texts in one line of text height, cut with an ellipsis; the item is the whole line.
void text_row(const char* const left, const char* const right, const ImVec4& left_color, const ImVec4& right_color)
{
    graph_text_line();
    const float  zoom   = graph_content_zoom();
    const float  width  = graph_content_width() * zoom;
    const float  height = ImGui::GetFontSize();
    const float  gap    = 6.0f * zoom;
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 left_size  = ImGui::CalcTextSize(left);
    const ImVec2 right_size = ImGui::CalcTextSize(right);
    // The right text keeps its width while the left one leaves room, and at least half of the line.
    const float  split      = std::clamp(left_size.x + gap, 0.0f, std::max(width - right_size.x, 0.5f * width));
    const auto   draw = [&](const char* const text, const ImVec2& size, const float from, const float to, const ImVec4& color) {
        ImGui::PushStyleColor(ImGuiCol_Text, color);
        const ImVec2 text_max{origin.x + to, origin.y + height};
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), ImVec2{origin.x + from, origin.y}, text_max, text_max.x, text, nullptr, &size);
        ImGui::PopStyleColor();
    };
    draw(left,  left_size,  0.0f, std::max(split - gap, 0.0f), left_color);
    draw(right, right_size, std::max(split, width - right_size.x - 1.0f), width, right_color); // at the right end
    ImGui::Dummy(ImVec2{width, height});
}

[[nodiscard]] auto get_other_name(const Schematic_connection_end& end) -> std::string
{
    const std::shared_ptr<erhe::scene::Node> other = end.other.lock();
    return other ? other->get_name() : std::string{"(missing)"};
}

[[nodiscard]] auto find_other_on_canvas(const Schematic_piece_node& node, const Schematic_connection_end& end) -> const Schematic_piece_node*
{
    const Scene_schematic* const schematic = dynamic_cast<const Scene_schematic*>(node.get_owner().get());
    return (schematic != nullptr) ? schematic->find_canvas_piece(end.other_id) : nullptr;
}

class Pin_forms
{
public:
    void add(const Schematic_piece_node& node, const Schematic_connection_end& end)
    {
        const Schematic_piece_node* const other = find_other_on_canvas(node, end);
        if (other == nullptr) {
            right = Graph_canvas_pin_form::stub;
        } else if (get_connection_side(node.get_canvas_x(), other->get_canvas_x()) == Schematic_side::left) {
            left = Graph_canvas_pin_form::filled;
        } else if (right == Graph_canvas_pin_form::invisible) {
            right = Graph_canvas_pin_form::filled;
        }
    }

    Graph_canvas_pin_form left {Graph_canvas_pin_form::invisible};
    Graph_canvas_pin_form right{Graph_canvas_pin_form::invisible};
};

} // anonymous namespace

auto get_connection_side(const float own_x, const float other_x) -> Schematic_side
{
    constexpr float c_same_column = 200.0f; // canvas units, about the width of a node
    return ((other_x - own_x) > -c_same_column) ? Schematic_side::right : Schematic_side::left;
}

auto Schematic_connector_rows::set_ends(const std::vector<Schematic_connection_end>& ends) -> Change
{
    if (ends == m_ends) {
        return Change::none;
    }
    m_ends = ends;
    return Change::changed;
}

auto Schematic_connector_rows::get_ends() const -> const std::vector<Schematic_connection_end>&
{
    return m_ends;
}

void Schematic_connector_rows::mark_connectors_dirty()
{
    m_is_dirty = true;
}

auto Schematic_connector_rows::get_line_count() const -> int
{
    return 1 + static_cast<int>(m_ends.size());
}

auto Schematic_connector_rows::is_unfolded() const -> bool
{
    return m_is_unfolded;
}

auto Schematic_connector_rows::get_pin_names() const -> const std::vector<std::string>&
{
    return m_pin_names;
}

void Schematic_connector_rows::add_pins(
    const Schematic_piece_node& node,
    const std::string_view      name,
    const ImU32                 color,
    const Graph_canvas_pin_form left,
    const Graph_canvas_pin_form right
)
{
    const std::size_t scene_node_id = node.get_referenced_scene_node()->get_id();
    for (const Schematic_side side : {Schematic_side::left, Schematic_side::right}) {
        graph_line_canvas_pin(
            Graph_canvas_pin{
                .id    = make_connector_pin_id(scene_node_id, name, side),
                .edge  = (side == Schematic_side::left) ? Node_edge::left : Node_edge::right,
                .color = color,
                .form  = (side == Schematic_side::left) ? left : right,
                .key   = (color == c_surface_color) ? c_surface_pin_key : c_join_pin_key
            }
        );
    }
    m_pin_names.emplace_back(name);
}

void Schematic_connector_rows::header(Schematic_piece_node& node)
{
    const auto is_connector = [](const Schematic_connection_end& end) { return end.kind == Schematic_connection_kind::connector; };
    const std::ptrdiff_t connected = std::ranges::count_if(m_ends, is_connector);
    graph_line();
    const float  zoom   = graph_content_zoom();
    const ImVec2 origin = ImGui::GetCursorScreenPos();
    const ImVec2 size{graph_content_width() * zoom, ImGui::GetFrameHeight()};
    if (ImGui::Button("##connectors", size)) {
        m_is_unfolded = !m_is_unfolded;
        node.note_layout_changed();
    }
    erhe::imgui::set_item_debug_label("connectors");
    if (ImGui::IsItemHovered()) {
        ImGui::SetTooltip("%s", m_is_unfolded ? "Fold the free connectors" : "Show the free connectors too");
    }
    ImDrawList& draw_list = *ImGui::GetWindowDrawList();
    const ImU32 color     = ImGui::GetColorU32(ImGuiCol_Text);
    const float padding_y = 0.5f * (size.y - ImGui::GetFontSize());
    ImGui::RenderArrow(&draw_list, ImVec2{origin.x + padding_y, origin.y + padding_y}, color, m_is_unfolded ? ImGuiDir_Down : ImGuiDir_Right);
    m_text.clear();
    fmt::format_to(std::back_inserter(m_text), "Connectors  {} of {}", connected, m_connectors.size());
    draw_list.AddText(ImVec2{origin.x + ImGui::GetFontSize() + (2.0f * padding_y), origin.y + padding_y}, color, m_text.c_str());
}

void Schematic_connector_rows::end_row(Schematic_piece_node& node, const Schematic_connection_end& end)
{
    const bool        is_surface = end.kind == Schematic_connection_kind::surface;
    const bool        is_dormant = end.state == Schematic_connection_state::dormant;
    const std::string other      = get_other_name(end);
    m_text = is_surface ? other : fmt::format("{} . {}", other, end.other_connector);
    const ImVec4 color = ImGui::GetStyleColorVec4(is_dormant ? ImGuiCol_TextDisabled : ImGuiCol_Text);
    text_row(is_surface ? "rests on" : end.connector.c_str(), m_text.c_str(), color, color);
    if (ImGui::IsItemHovered()) {
        const std::string kind = is_surface ? fmt::format("Rests on '{}'", other) : fmt::format("'{}' is joined to '{}' of '{}'", end.connector, end.other_connector, other);
        ImGui::SetTooltip("%s%s%s", kind.c_str(), end.reason.empty() ? "" : (is_dormant ? "\nNot followed: " : "\n"), end.reason.c_str());
    }
    Pin_forms forms;
    forms.add(node, end);
    add_pins(node, get_pin_name(end), is_surface ? c_surface_color : c_connector_color, forms.left, forms.right);
}

void Schematic_connector_rows::carried_row(Schematic_piece_node& node, const std::size_t first)
{
    const std::size_t count = m_ends.size() - first;
    Pin_forms         forms;
    for (std::size_t i = first, end = m_ends.size(); i < end; ++i) {
        forms.add(node, m_ends[i]);
    }
    m_text = (count == 1) ? get_other_name(m_ends[first]) : fmt::format("{} nodes", count);
    const ImVec4 color = ImGui::GetStyleColorVec4(ImGuiCol_Text);
    text_row("carries", m_text.c_str(), color, color);
    if (ImGui::IsItemHovered()) {
        constexpr std::size_t c_max_names = 12;
        m_text = "Rests on it:";
        for (std::size_t i = first, end = std::min(m_ends.size(), first + c_max_names); i < end; ++i) {
            fmt::format_to(std::back_inserter(m_text), "\n{}", get_other_name(m_ends[i]));
        }
        if (count > c_max_names) {
            fmt::format_to(std::back_inserter(m_text), "\nand {} more", count - c_max_names);
        }
        ImGui::SetTooltip("%s", m_text.c_str());
    }
    add_pins(node, get_surface_pin_name(Schematic_connection_role::target), c_surface_color, forms.left, forms.right);
}

void Schematic_connector_rows::free_row(Schematic_piece_node& node, const Schematic_connector& connector)
{
    const bool   is_enabled = connector.state == Kit_connector_state::enabled;
    const ImVec4 disabled   = ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled);
    m_text = is_enabled ? connector_types_text(connector.types) : std::string{"off"};
    text_row(connector.name.c_str(), m_text.c_str(), is_enabled ? ImGui::GetStyleColorVec4(ImGuiCol_Text) : disabled, disabled);
    if (is_enabled) {
        add_pins(node, connector.name, c_connector_color, Graph_canvas_pin_form::hollow, Graph_canvas_pin_form::hollow);
    }
}

void Schematic_connector_rows::imgui(Schematic_piece_node& node)
{
    m_pin_names.clear();
    const std::shared_ptr<erhe::scene::Node> scene_node = node.get_referenced_scene_node();
    if (!scene_node) {
        return;
    }
    if (m_is_dirty) {
        node.get_services().read_connectors(*scene_node, m_connectors);
        m_is_dirty = false;
    }
    if (m_connectors.empty() && m_ends.empty()) {
        return;
    }
    if (!m_connectors.empty()) {
        header(node);
    }
    for (std::size_t i = 0, end = m_ends.size(); i < end; ++i) {
        if ((m_ends[i].kind == Schematic_connection_kind::surface) && (m_ends[i].role == Schematic_connection_role::target)) {
            carried_row(node, i); // the last of the order
            break;
        }
        end_row(node, m_ends[i]);
    }
    m_is_drawn_for_drag = m_drag_types.has_value();
    if (!m_is_unfolded && !m_drag_types.has_value()) {
        return;
    }
    for (const Schematic_connector& connector : m_connectors) {
        const bool takes_drag = m_drag_types.has_value() && (connector.state == Kit_connector_state::enabled) && is_compatible(m_drag_types.value(), connector.types);
        if ((m_is_unfolded || takes_drag) && !is_connected(connector.name)) {
            free_row(node, connector);
        }
    }
}

void Schematic_connector_rows::set_drag(const std::optional<Kit_connector_types>& types)
{
    m_drag_types = types;
    if (!types.has_value()) {
        m_is_drawn_for_drag = false;
    }
}

auto Schematic_connector_rows::is_drawn_for_drag() const -> bool
{
    return m_is_drawn_for_drag;
}

auto Schematic_connector_rows::find_connector(const std::string_view name) const -> const Schematic_connector*
{
    const auto i = std::ranges::find(m_connectors, name, &Schematic_connector::name);
    return (i != m_connectors.end()) ? &*i : nullptr;
}

auto Schematic_connector_rows::is_connected(const std::string_view connector) const -> bool
{
    return std::ranges::any_of(m_ends, [connector](const Schematic_connection_end& end) {
        return (end.kind == Schematic_connection_kind::connector) && (end.connector == connector);
    });
}

} // namespace editor

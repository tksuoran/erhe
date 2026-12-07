#include "graph_editor/graph_editor_node.hpp"
#include "graph_editor/graph_editor_widgets.hpp"

#include "erhe_defer/defer.hpp"
#include "erhe_graph/pin.hpp"
#include "erhe_imgui/imgui_node_editor.h"

#include <imgui/imgui.h>
#include <nlohmann/json.hpp>

#include <algorithm>

namespace editor {

Graph_editor_node::Graph_editor_node(const char* label)
    : erhe::graph::Node{label}
{
}

auto Graph_editor_node::is_dirty() const -> bool
{
    return m_dirty;
}

void Graph_editor_node::mark_dirty()
{
    on_dirty();
    invalidate_expression_readers();
}

void Graph_editor_node::mark_dirty_by_property_write()
{
    on_dirty();
}

void Graph_editor_node::on_dirty()
{
    m_dirty = true;
}

void Graph_editor_node::invalidate_expression_readers() const
{
    // Shadow evaluation clones never have dependents: the worker-thread path is one null check.
    if (has_dependents()) {
        invalidate_dependents();
    }
}

void Graph_editor_node::clear_dirty()
{
    m_dirty = false;
}

void Graph_editor_node::imgui()
{
}

auto Graph_editor_node::has_unregistered_parameters() const -> bool
{
    return false;
}

void Graph_editor_node::unregistered_parameters_imgui(App_context&)
{
}

void Graph_editor_node::on_property_changed(const erhe::property::Property_changed_args& args)
{
    // Only the node's own parameter properties (registered for the node
    // kind's owner type) feed the JSON parameter dump; a write during a
    // canvas gesture is the gesture itself and commits through
    // commit_parameter_edit().
    if ((args.property.get_owner_type() == get_property_owner_type()) && !m_parameter_edit_in_progress) {
        m_committed_parameters = dump_parameters();
    }
}

void Graph_editor_node::properties_imgui(App_context& app_context)
{
    // Content-scale-neutral: imgui() widgets size themselves with
    // content_scale(), which on the canvas carries the view zoom. Render
    // at 1 here and restore, so a properties-panel edit does not disturb
    // canvas-derived state (e.g. the preview display size).
    const float saved_content_scale = m_content_scale;
    m_content_scale = 1.0f;
    if (m_committed_parameters.empty()) {
        m_committed_parameters = dump_parameters(); // baseline for parameter undo
    }
    const bool was_dirty_before_widgets = is_dirty();
    graph_parameter_rows_begin();
    imgui();
    graph_parameter_rows_end();
    if (!was_dirty_before_widgets && is_dirty()) {
        m_parameter_edit_in_progress = true; // a widget changed a parameter this frame
    }
    m_content_scale = saved_content_scale;
    commit_parameter_edit(app_context);
}

auto Graph_editor_node::get_preview_fit_size() const -> float
{
    // Remaining width of the (fixed-width) center column; when the node has
    // a requested height, the remaining vertical room limits the square too.
    float size = ImGui::GetContentRegionAvail().x;
    if (m_content_target_bottom_y > 0.0f) {
        const float available_height = m_content_target_bottom_y - ImGui::GetCursorScreenPos().y;
        size = std::min(size, available_height);
    }
    return std::max(size, 32.0f * m_content_scale);
}

auto Graph_editor_node::get_ui_width() const -> float
{
    return m_ui_width;
}

auto Graph_editor_node::get_ui_height() const -> float
{
    return m_ui_height;
}

void Graph_editor_node::set_ui_size(const float width, const float height)
{
    m_ui_width  = std::clamp(width,  0.0f, 4096.0f);
    m_ui_height = std::clamp(height, 0.0f, 4096.0f);
}

auto Graph_editor_node::has_canvas_position() const -> bool
{
    return m_has_canvas_position;
}

auto Graph_editor_node::get_canvas_x() const -> float
{
    return m_canvas_x;
}

auto Graph_editor_node::get_canvas_y() const -> float
{
    return m_canvas_y;
}

void Graph_editor_node::set_canvas_position(const float x, const float y)
{
    m_canvas_x = x;
    m_canvas_y = y;
    m_has_canvas_position = true;
}

auto Graph_editor_node::get_pin_label_width() const -> float
{
    return m_pin_label_width;
}

void Graph_editor_node::set_pin_label_width(const float width)
{
    m_pin_label_width = (width < min_pin_label_width) ? 0.0f : std::min(width, 400.0f);
}

auto Graph_editor_node::get_input_pin_edge() const -> int
{
    return m_input_pin_edge;
}

auto Graph_editor_node::get_output_pin_edge() const -> int
{
    return m_output_pin_edge;
}

void Graph_editor_node::set_input_pin_edge(const int edge)
{
    // Only left / right are rendered; anything else falls back to the default.
    m_input_pin_edge = (edge == Node_edge::right) ? Node_edge::right : Node_edge::left;
}

void Graph_editor_node::set_output_pin_edge(const int edge)
{
    m_output_pin_edge = (edge == Node_edge::left) ? Node_edge::left : Node_edge::right;
}

auto Graph_editor_node::get_factory_type_name() const -> const std::string&
{
    return m_type_name;
}

void Graph_editor_node::set_factory_type_name(const std::string& type_name)
{
    m_type_name = type_name;
}

void Graph_editor_node::write_parameters(nlohmann::json&) const
{
}

void Graph_editor_node::read_parameters(const nlohmann::json&)
{
}

auto Graph_editor_node::dump_parameters() const -> std::string
{
    nlohmann::json parameters = nlohmann::json::object();
    write_parameters(parameters);
    return parameters.dump();
}

auto Graph_editor_node::get_committed_parameters() const -> const std::string&
{
    return m_committed_parameters;
}

void Graph_editor_node::set_committed_parameters(const std::string& parameters)
{
    m_committed_parameters = parameters;
}

void Graph_editor_node::after_node_content(App_context&)
{
}

void Graph_editor_node::commit_parameter_edit(App_context& app_context)
{
    // Commit the parameter edit gesture once its widget deactivates (mouse
    // released on a drag / stepper, text input defocused). One undoable
    // operation per completed gesture. Runs from both the canvas and the
    // Node Properties window; the operation records the new committed state,
    // so a second call in the same frame is a no-op.
    if (m_parameter_edit_in_progress && !ImGui::IsAnyItemActive()) {
        m_parameter_edit_in_progress = false;
        std::string after_parameters = dump_parameters();
        if (after_parameters != m_committed_parameters) {
            std::string before_parameters = m_committed_parameters;
            commit_parameter_operation(app_context, std::move(before_parameters), std::move(after_parameters));
        }
    }
}

namespace {

[[nodiscard]] auto has_pin(
    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins,
    const ax::NodeEditor::PinId                                      pin_id
) -> bool
{
    for (const erhe::graph::Pin& pin : pins) {
        if (ax::NodeEditor::PinId{&pin} == pin_id) {
            return true;
        }
    }
    return false;
}

} // anonymous namespace

void Graph_editor_node::node_editor(App_context& app_context, ax::NodeEditor::EditorContext& node_editor, const ImU32 header_color)
{
    ImGui::PushID(static_cast<int>(get_id()));
    ERHE_DEFER( ImGui::PopID(); );

    ImGui::PushStyleVar(ImGuiStyleVar_CellPadding, ImVec2{0.0f, 0.0f});
    ERHE_DEFER( ImGui::PopStyleVar(1); );

    // Issue #251: node content is authored in screen space at the zoomed size,
    // so canvas-unit pixel metrics must be multiplied by the view scale.
    m_content_scale = node_editor.GetCurrentZoom();

    ax::NodeEditor::NodeId node_id{get_id()};
    m_is_hovered = (node_editor.GetHoveredNode() == node_id);
    node_editor.BeginNode(node_id);

    // Top of the node content in screen space, for the requested-height pad
    // below the content.
    const float content_top_y = ImGui::GetCursorScreenPos().y;

    // Pin label columns: the label width when labels are shown, else a gutter
    // the pin rows still occupy (hidden labels show as an overlay on hover).
    const bool   labels_shown     = (m_pin_label_width > 0.0f);
    const float  pin_column_width = (labels_shown ? m_pin_label_width : 4.0f) * m_content_scale;

    // Node size (Node Properties "Size" row): a requested width stretches the
    // center column - content keeps its normal zoomed size, it just gets more
    // (or less, down to a minimum) room. NodePadding is part of the node's
    // outer extent, so subtract it to hit the requested canvas-unit width.
    const ImVec4 node_padding = node_editor.GetStyle().NodePadding; // canvas units: left, top, right, bottom
    float        center_width = 180.0f * m_content_scale;
    if (m_ui_width > 0.0f) {
        const float padding_width = (node_padding.x + node_padding.z) * m_content_scale;
        center_width = std::max(
            (m_ui_width * m_content_scale) - (2.0f * pin_column_width) - padding_width,
            50.0f * m_content_scale
        );
    }
    const ImVec2 node_table_size{center_width + (2.0f * pin_column_width), 0.0f};

    // Bottom of the requested content extent, for the height pad below the
    // content and for get_preview_fit_size().
    if (m_ui_height > 0.0f) {
        const float padding_height = (node_padding.y + node_padding.w) * m_content_scale;
        m_content_target_bottom_y = content_top_y + (m_ui_height * m_content_scale) - padding_height;
    } else {
        m_content_target_bottom_y = 0.0f;
    }

    ImDrawList* draw_list = ImGui::GetWindowDrawList();

    // The node's frame is drawn from its canvas-space bounds mapped to screen;
    // pins snap to that frame, so compute the edges in screen space too. The
    // pin cell centers (below) are already screen space (ImGui item rects), so
    // this keeps pin X in sync with pin Y and with the node border.
    const ImVec2 node_position   = node_editor.GetNodePosition(node_id);
    const ImVec2 node_size       = node_editor.GetNodeSize(node_id);
    const ImVec2 node_top_left   = node_editor.CanvasToScreen(node_position);
    const float  left_edge       = node_top_left.x;
    const float  right_edge      = node_editor.CanvasToScreen(ImVec2{node_position.x + node_size.x, node_position.y}).x;

    // Hidden labels of a whole edge show while one of its pins is hovered
    // (the hover of the previous frame, like m_is_hovered).
    const ax::NodeEditor::PinId hovered_pin = node_editor.GetHoveredPin();
    const auto edge_label_display = [&](const int edge) -> Pin_label_display {
        if (labels_shown) {
            return Pin_label_display::column;
        }
        const bool hovered =
            ((m_input_pin_edge  == edge) && has_pin(get_input_pins(),  hovered_pin)) ||
            ((m_output_pin_edge == edge) && has_pin(get_output_pins(), hovered_pin));
        return hovered ? Pin_label_display::overlay : Pin_label_display::hidden;
    };
    const Pin_label_display left_label_display  = edge_label_display(Node_edge::left);
    const Pin_label_display right_label_display = edge_label_display(Node_edge::right);

    ImGui::BeginTable("##NodeTable", 3, ImGuiTableFlags_None, node_table_size);
    ImGui::TableSetupColumn("lhs",    ImGuiTableColumnFlags_WidthFixed, pin_column_width);
    ImGui::TableSetupColumn("center", ImGuiTableColumnFlags_WidthFixed, center_width);
    ImGui::TableSetupColumn("rhs",    ImGuiTableColumnFlags_WidthFixed, pin_column_width);

    // "Header" row
    float header_bottom_y = 0.0f;
    {
        ImGui::TableNextRow();
        ImGui::TableSetColumnIndex(1);
        ImGui::TextUnformatted(m_name.c_str());
        header_bottom_y = ImGui::GetItemRectMax().y + (0.5f * ImGui::GetStyle().ItemSpacing.y);
    }

    ImGui::TableNextRow();

    // Left-edge pins (inputs by default; either pin set can be moved to
    // either edge from the Node Properties "Inputs" / "Outputs" combos).
    ImGui::TableSetColumnIndex(0);
    if (m_input_pin_edge == Node_edge::left) {
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_SourceDirection, ImVec2{ 1.0f, 0.0});
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_TargetDirection, ImVec2{-1.0f, 0.0});
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PivotAlignment,  ImVec2{-0.75f, 0.5f});
        show_pins(node_editor, *draw_list, get_input_pins(), left_edge, Node_edge::left, left_label_display);
        node_editor.PopStyleVar(3);
    }
    if (m_output_pin_edge == Node_edge::left) {
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_SourceDirection, ImVec2{-1.0f, 0.0});
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_TargetDirection, ImVec2{ 1.0f, 0.0});
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PinArrowSize,  0.0f);
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PinArrowWidth, 0.0f);
        show_pins(node_editor, *draw_list, get_output_pins(), left_edge, Node_edge::left, left_label_display);
        node_editor.PopStyleVar(4);
    }

    // Content
    ImGui::TableSetColumnIndex(1);
    if (m_committed_parameters.empty()) {
        m_committed_parameters = dump_parameters(); // baseline for parameter undo
    }
    const bool was_dirty_before_widgets = is_dirty();
    graph_parameter_rows_begin();
    imgui();
    graph_parameter_rows_end();
    if (!was_dirty_before_widgets && is_dirty()) {
        m_parameter_edit_in_progress = true; // a widget changed a parameter this frame
    }
    after_node_content(app_context);

    // Right-edge pins (outputs by default).
    ImGui::TableSetColumnIndex(2);
    if (m_input_pin_edge == Node_edge::right) {
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_SourceDirection, ImVec2{1.0f, 0.0});
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_TargetDirection, ImVec2{1.0f, 0.0});
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PivotAlignment,  ImVec2{1.75f, 0.5f});
        show_pins(node_editor, *draw_list, get_input_pins(), right_edge, Node_edge::right, right_label_display);
        node_editor.PopStyleVar(3);
    }
    if (m_output_pin_edge == Node_edge::right) {
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_SourceDirection, ImVec2{1.0f, 0.0});
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_TargetDirection, ImVec2{1.0f, 0.0});
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PinArrowSize,  0.0f);
        node_editor.PushStyleVar(ax::NodeEditor::StyleVar_PinArrowWidth, 0.0f);
        show_pins(node_editor, *draw_list, get_output_pins(), right_edge, Node_edge::right, right_label_display);
        node_editor.PopStyleVar(4);
    }

    ImGui::EndTable();

    // Requested node height: pad with empty space below the content (the
    // width is exact through the table; the height stays content-driven
    // otherwise). Content taller than the request wins.
    if (m_content_target_bottom_y > 0.0f) {
        const float pad_height = m_content_target_bottom_y - ImGui::GetCursorScreenPos().y;
        if (pad_height > 0.0f) {
            ImGui::Dummy(ImVec2{1.0f, pad_height});
        }
    }

    node_editor.EndNode();

    // Title row fill, behind the content and inside the node frame.
    if ((header_color != 0) && (node_size.x > 0.0f)) {
        ImDrawList* background = node_editor.GetNodeBackgroundDrawList(node_id);
        if (background != nullptr) {
            const float rounding = node_editor.GetStyle().NodeRounding * m_content_scale;
            background->AddRectFilled(node_top_left, ImVec2{right_edge, header_bottom_y}, header_color, rounding, ImDrawFlags_RoundTop);
        }
    }

    commit_parameter_edit(app_context);

    // Issue #252: node selection lives purely in the ax::NodeEditor canvas.
    // The node is deliberately NOT synced into the global selection - doing so
    // put the containing graph asset and the node in the selection together, so
    // a single Delete deleted both the node (canvas handle_deletions) and the
    // whole graph asset (Selection::delete_selection). Canvas Delete is now the
    // only path that removes a node here.
}

void Graph_editor_node::show_pins(
    ax::NodeEditor::EditorContext&                                  node_editor,
    ImDrawList&                                                     draw_list,
    const etl::vector<erhe::graph::Pin, erhe::graph::max_pin_count>& pins,
    const float                                                     edge_x,
    const int                                                       edge,
    const Pin_label_display                                         label_display
)
{
    // Issue #251: pins are drawn and hit-tested in screen space at the zoomed
    // size. edge_x is the node border in screen coordinates, cell_center_y comes
    // from the (screen-space) ImGui item rect, and the half extent scales with
    // the view. The visible square is drawn directly to the screen-space draw
    // list; PinRect stores the node editor's pin bounds in CANVAS units (the
    // editor maps them back to screen and hit-tests in canvas space), so the
    // screen rect is mapped back with ScreenToCanvas.
    const float half_extent = 10.0f * m_content_scale;
    const bool  right_edge  = (edge == Node_edge::right);

    // The socket squares escape their table cell's clip rect (see the draw
    // below), so they must be clipped to the canvas explicitly - otherwise a
    // pin scrolled past the canvas edge keeps drawing over the surrounding UI,
    // while the nodes and links (drawn inside the canvas clip) stop correctly.
    ImVec2 canvas_min{};
    ImVec2 canvas_max{};
    node_editor.GetCanvasScreenRect(canvas_min, canvas_max);

    // Pin labels use a slightly smaller font than the node body so they read as
    // secondary text and leave more clearance from the socket squares. The node
    // content pushed its own font at (base * zoom), so scale that pushed base.
    ImGui::PushFont(nullptr, ImGui::GetStyle().FontSizeBase * 0.85f);
    ERHE_DEFER( ImGui::PopFont(); );

    // Straddle the node border so 1/4 of the socket sits inside the node and
    // 3/4 outside (the square is 2 * half_extent wide, so the center shifts
    // half_extent * 0.5 toward the outside). The socket then intrudes only
    // half_extent * 0.5 (= 5 * scale) past the border - clear of the pin label,
    // which starts one NodePadding (8 * scale) inside - so the two no longer
    // overlap. "Outside" is left for the input edge, right for the output edge.
    const float pin_offset = 0.5f * half_extent;
    for (const erhe::graph::Pin& pin : pins) {
        const char* const name = pin.get_name().data();
        if (label_display == Pin_label_display::column) {
            if (right_edge) {
                const float column_width = ImGui::GetColumnWidth();
                const float text_width   = ImGui::CalcTextSize(name).x;
                const float padding      = column_width - text_width;
                ImGui::SetCursorPosX(ImGui::GetCursorPosX() + padding);
            }
            ImGui::TextUnformatted(name);
        } else {
            ImGui::Dummy(ImVec2{1.0f, ImGui::GetTextLineHeight()}); // the pin row, label hidden
        }

        const ImVec2 cell_min      = ImGui::GetItemRectMin();
        const ImVec2 cell_max      = ImGui::GetItemRectMax();
        const float  cell_center_y = 0.5f * (cell_min.y + cell_max.y);
        const float  pin_center_x  = right_edge ? (edge_x + pin_offset) : (edge_x - pin_offset);
        const ImVec2 pin_center{pin_center_x, cell_center_y};
        const ImVec2 min{pin_center.x - half_extent, pin_center.y - half_extent};
        const ImVec2 max{pin_center.x + half_extent, pin_center.y + half_extent};

        node_editor.BeginPin(ax::NodeEditor::PinId{&pin}, pin.is_source() ? ax::NodeEditor::PinKind::Output : ax::NodeEditor::PinKind::Input);
        node_editor.PinRect(node_editor.ScreenToCanvas(min), node_editor.ScreenToCanvas(max));
        node_editor.EndPin();

        // The socket square deliberately straddles the node border, outside
        // the pin column's table cell - so it must not depend on the cell's
        // clip rect being active. Override the clip for the socket draw, but
        // intersect with the canvas: replacing the whole clip stack (the
        // previous "false" with the bare pin rect) also discarded the canvas
        // clip, letting off-screen pins draw outside the graph editor.
        const ImVec2 clip_min{std::max(min.x, canvas_min.x), std::max(min.y, canvas_min.y)};
        const ImVec2 clip_max{std::min(max.x, canvas_max.x), std::min(max.y, canvas_max.y)};
        if ((clip_min.x >= clip_max.x) || (clip_min.y >= clip_max.y)) {
            continue; // fully outside the canvas - nothing to draw
        }
        draw_list.PushClipRect(clip_min, clip_max, false);
        draw_list.AddRectFilled(min, max, pin_key_color(pin.get_key()), 4.0f * m_content_scale, ImDrawFlags_RoundAll);
        draw_list.AddRect      (min, max, 0xffcccccc, 4.0f * m_content_scale, 2.0f * m_content_scale, ImDrawFlags_RoundAll);
        draw_list.PopClipRect();

        // Hover labels sit outside the node, past the socket, above links and other nodes.
        if (label_display == Pin_label_display::overlay) {
            const ImVec2 text_size = ImGui::CalcTextSize(name);
            const float  gap       = 4.0f * m_content_scale;
            const float  text_x    = right_edge ? (max.x + gap) : (min.x - gap - text_size.x);
            const ImVec2 text_min{text_x, cell_center_y - (0.5f * text_size.y)};
            const ImVec2 text_max{text_min.x + text_size.x, text_min.y + text_size.y};
            const float  pad = 2.0f * m_content_scale;
            ImDrawList* foreground = ImGui::GetForegroundDrawList();
            foreground->PushClipRect(canvas_min, canvas_max, false);
            foreground->AddRectFilled(ImVec2{text_min.x - pad, text_min.y - pad}, ImVec2{text_max.x + pad, text_max.y + pad}, IM_COL32(20, 20, 20, 220), 3.0f * m_content_scale);
            foreground->AddText(text_min, ImGui::GetColorU32(ImGuiCol_Text), name);
            foreground->PopClipRect();
        }
    }
}

} // namespace editor

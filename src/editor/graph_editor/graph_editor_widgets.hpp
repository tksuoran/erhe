#pragma once

#include "graph_editor/preview_texture_size.hpp"
#include "windows/item_reference.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <fmt/format.h>
#include <glm/glm.hpp>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h> // ImRect

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <type_traits>
#include <vector>

namespace erhe::graph { class Pin; }

namespace editor {

class Graph_pin_filter;

// Dropdown / color widgets shared by every graph editor, drawn both inside
// ax::NodeEditor nodes (real ImGui popups work there, doc/editor/graph_editor.md)
// and in the properties panel. `scale` multiplies their fixed pixel sizes:
// nodes pass Graph_editor_node::content_scale() (the view zoom), the panel 1.

// Dropdown over a fixed name table. Returns true when a new index was picked.
//
// The preview is bounds-checked: graph files and MCP set_parameter can drive
// an enum out of range.
auto imgui_enum_combo(const char* id, int& index, const char* const* names, int count, float scale = 1.0f) -> bool;

// Same, for a runtime-built name list.
auto imgui_enum_combo(const char* id, int& index, const std::vector<std::string>& names, float scale = 1.0f) -> bool;

// Color swatch that opens ImGui's color picker (RGBA, alpha bar). Returns true
// on any frame the picker reports a new color, so dragging updates live.
auto imgui_color_edit(const char* id, float color[4], float scale = 1.0f) -> bool;

// Node content layout on the canvas. Every line of node content is placed by
// one of the calls below at a float cursor in canvas units, mapped to screen
// with the view zoom and snapped to a pixel only where it is drawn, so the
// content scales exactly with the zoom (ImGui places items within a line
// only). Outside graph_content_begin / end (the properties panel) the calls
// leave the ImGui flow alone.
class Graph_content_frame
{
public:
    ImVec2 origin         {0.0f, 0.0f}; // screen position of the content area's top-left
    float  zoom           {1.0f};
    float  width          {0.0f};       // canvas units, as are the members below
    float  bottom         {0.0f};       // requested bottom of the content area, 0 = none
    float  font_size      {0.0f};
    float  frame_padding_y{0.0f};
    ImVec2 item_spacing   {0.0f, 0.0f};
    ImVec2 canvas_min     {0.0f, 0.0f}; // screen rect of the node editor canvas
    ImVec2 canvas_max     {0.0f, 0.0f};
    const Graph_pin_filter* pin_filter{nullptr}; // the pins the canvas does not show; null: none
};
void graph_content_begin(const Graph_content_frame& frame);
// Returns the content height in canvas units.
[[nodiscard]] auto graph_content_end() -> float;
// A line of frame height (a button, checkbox, drag, combo), or of the given canvas-unit height.
void graph_line(float height = 0.0f);
// A line of text height.
void graph_text_line();
// States that pin sits beside the line placed last (a line a call above or graph_parameter_row() placed), on the pin's node edge.
void graph_line_pin(const erhe::graph::Pin& pin);
// Center of the line pin sits beside, in canvas units from the content top; none when no line states it.
[[nodiscard]] auto graph_find_line_pin(const erhe::graph::Pin& pin) -> std::optional<float>;
enum class Graph_canvas_pin_form : unsigned int {
    filled = 0,
    hollow,
    stub,     // filled, with the start of a link to something the canvas does not show
    invisible // links may end there
};
// A pin that is no pin of the graph: the node draws it as a diamond beside its line, and the canvas knows it by the id,
// which no graph pin has (doc/editor/graph_editor.md "Node layout").
class Graph_canvas_pin
{
public:
    std::uintptr_t        id      {0};
    int                   edge    {0};    // Node_edge
    ImU32                 color   {0};
    Graph_canvas_pin_form form    {Graph_canvas_pin_form::filled};
    std::size_t           key     {0};    // for the pin filter, as that of a graph pin
    float                 center_y{0.0f}; // set by graph_line_canvas_pin(): canvas units from the content top
};
// States that the pin sits beside the line placed last; nothing outside the canvas.
void graph_line_canvas_pin(const Graph_canvas_pin& pin);
// Those of the content laid out last.
[[nodiscard]] auto graph_canvas_pins() -> std::span<const Graph_canvas_pin>;
// Text wrapped to the content width, placed and drawn.
void graph_wrapped_text(const ImVec4& color, const char* text);
// A box of a canvas-unit size at the start of a line; returns its snapped
// screen rect, with the ImGui cursor at its top-left (screen px = canvas
// units outside the canvas).
[[nodiscard]] auto graph_box(ImVec2 size) -> ImRect;
// The draw of a preview in box, visible or not by the canvas clip rectangle; canvas_size is the box size at zoom 1.
[[nodiscard]] auto graph_make_preview_draw(const ImRect& box, float canvas_size) -> Preview_draw;
// Width of the content area in canvas units.
[[nodiscard]] auto graph_content_width() -> float;
// Edge of the largest square preview that fits the remaining content area, in canvas units.
[[nodiscard]] auto graph_fit_square() -> float;
// The view zoom while laying out on the canvas, else 1.
[[nodiscard]] auto graph_content_zoom() -> float;

// Parameter rows: a label on the left and its value editor on the right, the
// value editors of one node aligned at the node's widest label (measured the
// frame before, in font-size units so zoom does not disturb it). The node
// brackets its imgui() with begin / end; outside them a row aligns at its own
// label only. Labels wider than half the row are cut with an ellipsis.
void graph_parameter_rows_begin();
void graph_parameter_rows_end();
// Where the value an input shows comes from.
enum class Graph_value_source : unsigned int {
    constant = 0,
    link
};
// The row of an input pin, beside it, with the pin's name: the count constants it has without a link, to edit (true on
// a change), or, when shown is not null, the values that reach it instead.
[[nodiscard]] auto graph_input_row(const erhe::graph::Pin& pin, float* constants, const float* shown, int count) -> bool;
// The same for an input without a constant: what is said of it. No row for a pin the canvas hides.
void graph_input_row(const erhe::graph::Pin& pin, const char* text);
// Draws the label and leaves the cursor at the value column with the next
// item width set to fill the row.
void graph_parameter_row(const char* label);

// The width a graph_parameter_row() set for the next item, else the default.
[[nodiscard]] auto graph_next_item_width(float scale) -> float;

// How a number is dragged; without a format it shows as ImGui shows its type.
class Graph_drag
{
public:
    float            speed    {0.01f};
    float            min_value{0.0f};
    float            max_value{0.0f}; // equal to min_value: no range
    const char*      format   {nullptr};
    ImGuiSliderFlags flags    {ImGuiSliderFlags_None};
};
[[nodiscard]] auto is_linked(const erhe::graph::Pin& pin) -> bool;
// The value widget of an input is drawn while this lives: in the place and with the ImGui ID of the pin, read only while
// a link gives the value. The recorded items get the name of the pin.
class Graph_input_scope
{
public:
    explicit Graph_input_scope(const erhe::graph::Pin& pin);
    Graph_input_scope(const erhe::graph::Pin& pin, Graph_value_source source);
    ~Graph_input_scope() noexcept;
    Graph_input_scope(const Graph_input_scope&) = delete;
    void operator=   (const Graph_input_scope&) = delete;

    // The shown value, for a recorded frame.
    template <typename T>
    void record(const T& value) const
    {
        if (erhe::imgui::is_item_recording()) {
            erhe::imgui::set_recorded_item_value(m_first_item, fmt::format("{}", value));
        }
    }

private:
    const erhe::graph::Pin& m_pin;
    std::size_t             m_first_item;
};
// The value widget of an input: the constant, to edit (true on a change), or, while the pin is linked, used, read only:
// what the evaluation makes of the value the link gives.
[[nodiscard]] auto graph_input_value(const erhe::graph::Pin& pin, float&     constant, float            used, const Graph_drag& drag = {}) -> bool;
[[nodiscard]] auto graph_input_value(const erhe::graph::Pin& pin, int&       constant, int              used, const Graph_drag& drag = {}) -> bool;
[[nodiscard]] auto graph_input_value(const erhe::graph::Pin& pin, glm::vec3& constant, const glm::vec3& used, const Graph_drag& drag = {}) -> bool;
[[nodiscard]] auto graph_input_value(const erhe::graph::Pin& pin, bool&      constant, bool             used) -> bool;
// The row of an input: its label, the pin beside it and graph_input_value().
template <typename T, typename... Drag>
[[nodiscard]] auto graph_input_row(const erhe::graph::Pin& pin, const char* const label, T& constant, const std::type_identity_t<T>& used, const Drag&... drag) -> bool
{
    graph_parameter_row(label);
    graph_line_pin(pin);
    return graph_input_value(pin, constant, used, drag...);
}
// The same for a named int; a linked value without a name shows as its number.
[[nodiscard]] auto graph_input_combo_row(
    const erhe::graph::Pin& pin, const char* label, int& constant, int used, std::span<const char* const> names, float scale
) -> bool;

// Closed-combo text of an asset reference: the item name when resolved, else
// "(unresolved: <key_name>)" written to buffer, else none_text.
[[nodiscard]] auto reference_preview(std::span<char> buffer, const char* item_name, const std::string& key_name, const char* none_text) -> const char*;

// Dropdown over items (anything with get_name()). preview is the closed combo's
// text. Returns true and sets out_picked when an item other than current was
// picked. With a resolve_drop (Item_base& -> std::shared_ptr<T>) the closed
// combo is also a drop target for item drags that resolve to one of the items.
template <typename T, typename Resolve = std::nullptr_t>
auto imgui_item_combo(
    const char*                            id,
    const std::vector<std::shared_ptr<T>>& items,
    const std::shared_ptr<T>&              current,
    const char*                            preview,
    std::shared_ptr<T>&                    out_picked,
    float                                  scale       = 1.0f,
    Resolve&&                              resolve_drop = nullptr
) -> bool
{
    bool picked = false;
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(graph_next_item_width(scale));
    const bool open = ImGui::BeginCombo("##combo", preview);
    if (open) {
        for (const std::shared_ptr<T>& item : items) {
            const bool is_selected = (item == current);
            ImGui::PushID(static_cast<const void*>(item.get()));
            if (ImGui::Selectable(item->get_name().c_str(), is_selected) && !is_selected) {
                out_picked = item;
                picked     = true;
            }
            if (is_selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    if constexpr (!std::is_same_v<std::decay_t<Resolve>, std::nullptr_t>) {
        if (!open && ImGui::BeginDragDropTarget()) {
            erhe::Item_base* const dragged = get_dragged_item();
            if (dragged != nullptr) {
                const std::shared_ptr<T> resolved = resolve_drop(*dragged);
                const bool listed = resolved && (std::find(items.begin(), items.end(), resolved) != items.end());
                if (listed && (ImGui::AcceptDragDropPayload(ImGui::GetDragDropPayload()->DataType) != nullptr) && (resolved != current)) {
                    out_picked = resolved;
                    picked     = true;
                }
            }
            ImGui::EndDragDropTarget();
        }
    }
    ImGui::PopID();
    return picked;
}

// resolve_drop for imgui_item_combo: the dragged item itself, when it is a T.
template <typename T>
[[nodiscard]] auto dropped_item_as(erhe::Item_base& item) -> std::shared_ptr<T>
{
    return std::dynamic_pointer_cast<T>(item.shared_from_this());
}

} // namespace editor

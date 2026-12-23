#include "graph_editor/graph_editor_widgets.hpp"
#include "graph_editor/graph_pin_filter.hpp"
#include "graph_editor/preview_texture_size.hpp"

#include "erhe_graph/node.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_verify/verify.hpp"

#include <fmt/ranges.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cfloat>
#include <cstddef>
#include <cstdio>

namespace editor {

namespace {

// Bounds-checked entry, for the combo preview and the list rows. See the header
// note: an unchecked names[index] crashed the #251 Phase 5 pilot when the enum
// was driven out of range through a graph file / MCP set_parameter.
[[nodiscard]] auto safe_name(const char* const* names, const int count, const int index) -> const char*
{
    if ((names == nullptr) || (index < 0) || (index >= count) || (names[index] == nullptr)) {
        return "?";
    }
    return names[index];
}

// The node whose parameter rows are being drawn; ImGui runs on one thread.
class Parameter_rows
{
public:
    ImGuiStorage* storage{nullptr};
    ImGuiID       label_width_id{0};      // last frame's widest label, in font sizes
    ImGuiID       next_label_width_id{0}; // this frame's widest label so far
};
Parameter_rows s_parameter_rows{};

// A pin beside a content line.
class Line_pin
{
public:
    const erhe::graph::Pin* pin     {nullptr};
    float                   center_y{0.0f}; // canvas units from the content top
};

// The node content being laid out on the canvas; inactive in the properties panel.
class Content_layout
{
public:
    bool   active       {false};
    ImVec2 origin       {0.0f, 0.0f}; // screen position of the content area's top-left
    float  zoom         {1.0f};
    float  width        {0.0f};       // canvas units, as are the members below
    float  cursor_y     {0.0f};
    float  bottom       {0.0f};       // requested bottom of the content area, 0 = none
    float  font_size    {0.0f};
    float  frame_height {0.0f};
    float  spacing_x    {0.0f};
    float  spacing_y    {0.0f};
    ImVec2 canvas_min   {0.0f, 0.0f};
    ImVec2 canvas_max   {0.0f, 0.0f};
    const Graph_pin_filter* pin_filter{nullptr};
    bool   has_line     {false};
    float  line_center_y{0.0f};       // of the line placed last

    std::array<Line_pin, 2 * erhe::graph::max_pin_count> line_pins{};
    std::size_t                                          line_pin_count{0};
};
Content_layout s_content_layout{};
std::vector<Graph_canvas_pin> s_canvas_pins; // of the node being laid out; keeps its capacity

[[nodiscard]] auto snap(const float value) -> float
{
    return std::floor(value + 0.5f);
}

// Places a full-width line of the given canvas height at the layout cursor
// and returns its snapped screen top-left; flow position when inactive.
auto place_line(const float height) -> ImVec2
{
    Content_layout& layout = s_content_layout;
    if (!layout.active) {
        return ImGui::GetCursorScreenPos();
    }
    const ImVec2 position{snap(layout.origin.x), snap(layout.origin.y + (layout.cursor_y * layout.zoom))};
    ImGui::SetCursorScreenPos(position);
    layout.has_line      = true;
    layout.line_center_y = layout.cursor_y + (0.5f * height);
    layout.cursor_y += height + layout.spacing_y;
    return position;
}

} // anonymous namespace

void graph_content_begin(const Graph_content_frame& frame)
{
    s_canvas_pins.clear();
    s_content_layout = Content_layout{
        .active       = true,
        .origin       = frame.origin,
        .zoom         = frame.zoom,
        .width        = frame.width,
        .cursor_y     = 0.0f,
        .bottom       = frame.bottom,
        .font_size    = frame.font_size,
        .frame_height = frame.font_size + (2.0f * frame.frame_padding_y),
        .spacing_x    = frame.item_spacing.x,
        .spacing_y    = frame.item_spacing.y,
        .canvas_min   = frame.canvas_min,
        .canvas_max   = frame.canvas_max,
        .pin_filter   = frame.pin_filter
    };
}

auto graph_content_end() -> float
{
    const Content_layout& layout = s_content_layout;
    const float height = (layout.cursor_y > 0.0f) ? (layout.cursor_y - layout.spacing_y) : 0.0f;
    s_content_layout = Content_layout{};
    return height;
}

void graph_line(const float height)
{
    place_line((height > 0.0f) ? height : s_content_layout.frame_height);
}

void graph_text_line()
{
    place_line(s_content_layout.font_size);
}

void graph_line_pin(const erhe::graph::Pin& pin)
{
    Content_layout& layout = s_content_layout;
    if (!layout.active) {
        return;
    }
    ERHE_VERIFY(layout.has_line);
    ERHE_VERIFY(!graph_find_line_pin(pin).has_value());
    ERHE_VERIFY(layout.line_pin_count < layout.line_pins.size());
    layout.line_pins[layout.line_pin_count] = Line_pin{.pin = &pin, .center_y = layout.line_center_y};
    ++layout.line_pin_count;
}

auto graph_find_line_pin(const erhe::graph::Pin& pin) -> std::optional<float>
{
    const Content_layout& layout = s_content_layout;
    for (std::size_t i = 0; i < layout.line_pin_count; ++i) {
        if (layout.line_pins[i].pin == &pin) {
            return layout.line_pins[i].center_y;
        }
    }
    return {};
}

void graph_line_canvas_pin(const Graph_canvas_pin& pin)
{
    const Content_layout& layout = s_content_layout;
    if (!layout.active || ((layout.pin_filter != nullptr) && layout.pin_filter->is_hidden(pin.key))) {
        return;
    }
    ERHE_VERIFY(layout.has_line);
    s_canvas_pins.push_back(pin);
    s_canvas_pins.back().center_y = layout.line_center_y;
}

auto graph_canvas_pins() -> std::span<const Graph_canvas_pin>
{
    return s_canvas_pins;
}

void graph_wrapped_text(const ImVec4& color, const char* text)
{
    const Content_layout& layout = s_content_layout;
    if (layout.active) {
        const ImVec2 size = ImGui::GetFont()->CalcTextSizeA(layout.font_size, FLT_MAX, layout.width, text);
        place_line(size.y);
    }
    ImGui::PushTextWrapPos(ImGui::GetCursorPosX() + (layout.active ? (layout.width * layout.zoom) : ImGui::GetContentRegionAvail().x));
    ImGui::PushStyleColor(ImGuiCol_Text, color);
    ImGui::TextUnformatted(text);
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
}

auto graph_box(const ImVec2 size) -> ImRect
{
    const Content_layout& layout = s_content_layout;
    if (!layout.active) {
        const ImVec2 position = ImGui::GetCursorScreenPos();
        return ImRect{position, ImVec2{position.x + size.x, position.y + size.y}};
    }
    const float  top_y    = layout.origin.y + (layout.cursor_y * layout.zoom);
    const ImVec2 position = place_line(size.y);
    return ImRect{
        position,
        ImVec2{snap(layout.origin.x + (size.x * layout.zoom)), snap(top_y + (size.y * layout.zoom))}
    };
}

auto graph_make_preview_draw(const ImRect& box, const float canvas_size) -> Preview_draw
{
    const Content_layout& layout = s_content_layout;
    // Outside the node editor canvas (the properties panel) the preview is always visible.
    const Preview_visibility visibility = layout.active
        ? get_preview_visibility(
            Preview_screen_rect{box.Min.x, box.Min.y, box.Max.x, box.Max.y},
            Preview_screen_rect{layout.canvas_min.x, layout.canvas_min.y, layout.canvas_max.x, layout.canvas_max.y}
        )
        : Preview_visibility::visible;
    return Preview_draw{.display_size = box.GetWidth(), .canvas_size = canvas_size, .visibility = visibility};
}

auto graph_content_width() -> float
{
    return s_content_layout.active ? s_content_layout.width : ImGui::GetContentRegionAvail().x;
}

auto graph_fit_square() -> float
{
    const Content_layout& layout = s_content_layout;
    if (!layout.active) {
        return std::max(ImGui::GetContentRegionAvail().x, 32.0f);
    }
    float size = layout.width;
    if (layout.bottom > 0.0f) {
        size = std::min(size, layout.bottom - layout.cursor_y);
    }
    return std::max(size, 32.0f);
}

auto graph_content_zoom() -> float
{
    return s_content_layout.active ? s_content_layout.zoom : 1.0f;
}

void graph_parameter_rows_begin()
{
    ImGuiStorage* storage = ImGui::GetStateStorage();
    s_parameter_rows = Parameter_rows{
        .storage             = storage,
        .label_width_id      = ImGui::GetID("##parameter_label_width"),
        .next_label_width_id = ImGui::GetID("##parameter_label_width_next")
    };
    storage->SetFloat(s_parameter_rows.label_width_id, storage->GetFloat(s_parameter_rows.next_label_width_id, 0.0f));
    storage->SetFloat(s_parameter_rows.next_label_width_id, 0.0f);
}

void graph_parameter_rows_end()
{
    s_parameter_rows = Parameter_rows{};
}

void graph_parameter_row(const char* label)
{
    const ImGuiStyle& style       = ImGui::GetStyle();
    const float       font_size   = ImGui::GetFontSize();
    const char*       label_end   = ImGui::FindRenderedTextEnd(label);
    const ImVec2      label_size  = ImGui::CalcTextSize(label, label_end);
    float             label_width = label_size.x;
    if (s_parameter_rows.storage != nullptr) {
        ImGuiStorage& storage = *s_parameter_rows.storage;
        const float widest = std::max(storage.GetFloat(s_parameter_rows.next_label_width_id, 0.0f), label_size.x / font_size);
        storage.SetFloat(s_parameter_rows.next_label_width_id, widest);
        label_width = std::max(label_width, storage.GetFloat(s_parameter_rows.label_width_id, 0.0f) * font_size);
    }
    const Content_layout& layout = s_content_layout;
    if (layout.active) {
        // Canvas-unit columns: label | spacing | value, the value snapped to a pixel.
        const float  zoom   = layout.zoom;
        const float  column = std::min(label_width / zoom, 0.5f * layout.width);
        const ImVec2 pos    = place_line(layout.frame_height);
        const float  text_y = snap(pos.y + ((0.5f * (layout.frame_height - layout.font_size)) * zoom));
        const ImVec2 text_min{pos.x, text_y};
        const ImVec2 text_max{snap(layout.origin.x + (column * zoom)), text_y + ImGui::GetFontSize()};
        ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), text_min, text_max, text_max.x, label, label_end, &label_size);
        ImGui::SetCursorScreenPos(ImVec2{snap(layout.origin.x + ((column + layout.spacing_x) * zoom)), pos.y});
        ImGui::SetNextItemWidth(-FLT_MIN);
        return;
    }
    const float  column = std::min(label_width, 0.5f * ImGui::GetContentRegionAvail().x);
    const ImVec2 pos    = ImGui::GetCursorScreenPos();
    const ImVec2 text_min{pos.x, pos.y + style.FramePadding.y};
    const ImVec2 text_max{pos.x + column, pos.y + ImGui::GetFrameHeight()};
    ImGui::RenderTextEllipsis(ImGui::GetWindowDrawList(), text_min, text_max, text_max.x, label, label_end, &label_size);
    ImGui::SetCursorScreenPos(ImVec2{pos.x + column + style.ItemSpacing.x, pos.y});
    ImGui::SetNextItemWidth(-FLT_MIN);
}

auto reference_preview(const std::span<char> buffer, const char* const item_name, const std::string& key_name, const char* const none_text) -> const char*
{
    if (item_name != nullptr) {
        return item_name;
    }
    if (key_name.empty() || buffer.empty()) {
        return none_text;
    }
    snprintf(buffer.data(), buffer.size(), "(unresolved: %s)", key_name.c_str());
    return buffer.data();
}

auto is_linked(const erhe::graph::Pin& pin) -> bool
{
    return !pin.get_links().empty();
}

Graph_input_scope::Graph_input_scope(const erhe::graph::Pin& pin)
    : Graph_input_scope{pin, is_linked(pin) ? Graph_value_source::link : Graph_value_source::constant}
{
}

Graph_input_scope::Graph_input_scope(const erhe::graph::Pin& pin, const Graph_value_source source)
    : m_pin       {pin}
    , m_first_item{erhe::imgui::get_recorded_item_count()}
{
    ImGui::PushID(&pin);
    ImGui::BeginDisabled(source == Graph_value_source::link);
}

Graph_input_scope::~Graph_input_scope() noexcept
{
    ImGui::EndDisabled();
    ImGui::PopID();
    erhe::imgui::set_recorded_item_labels(m_first_item, m_pin.get_name());
}

namespace {

constexpr int c_max_component_count = 4;

// Edits values, a copy of what the row shows.
[[nodiscard]] auto drag_input_components(const Graph_input_scope& scope, const std::span<float> values, const Graph_drag& drag) -> bool
{
    const bool        has_range  = drag.min_value < drag.max_value;
    const char* const format     = (drag.format != nullptr) ? drag.format : "%.3f";
    const bool        is_changed = ImGui::DragScalarN(
        "##value", ImGuiDataType_Float, values.data(), static_cast<int>(values.size()), drag.speed,
        has_range ? &drag.min_value : nullptr, has_range ? &drag.max_value : nullptr, format, drag.flags
    );
    if (erhe::imgui::is_item_recording()) {
        scope.record(fmt::format("{}", fmt::join(values, " ")));
    }
    return is_changed;
}

} // anonymous namespace

auto graph_input_value(const erhe::graph::Pin& pin, float& constant, const float used, const Graph_drag& drag) -> bool
{
    const Graph_input_scope scope{pin};
    float      value      = is_linked(pin) ? used : constant;
    const bool is_changed = ImGui::DragFloat("##value", &value, drag.speed, drag.min_value, drag.max_value, (drag.format != nullptr) ? drag.format : "%.3f", drag.flags);
    scope.record(value);
    if (is_changed) {
        constant = value;
    }
    return is_changed;
}

auto graph_input_value(const erhe::graph::Pin& pin, int& constant, const int used, const Graph_drag& drag) -> bool
{
    const Graph_input_scope scope{pin};
    int        value      = is_linked(pin) ? used : constant;
    const bool is_changed = ImGui::DragInt(
        "##value", &value, drag.speed, static_cast<int>(drag.min_value), static_cast<int>(drag.max_value), (drag.format != nullptr) ? drag.format : "%d", drag.flags
    );
    scope.record(value);
    if (is_changed) {
        constant = value;
    }
    return is_changed;
}

auto graph_input_value(const erhe::graph::Pin& pin, glm::vec3& constant, const glm::vec3& used, const Graph_drag& drag) -> bool
{
    const Graph_input_scope scope{pin};
    glm::vec3  value      = is_linked(pin) ? used : constant;
    const bool is_changed = drag_input_components(scope, std::span<float>{&value.x, 3}, drag);
    if (is_changed) {
        constant = value;
    }
    return is_changed;
}

auto graph_input_value(const erhe::graph::Pin& pin, bool& constant, const bool used) -> bool
{
    const Graph_input_scope scope{pin};
    bool       value      = is_linked(pin) ? used : constant;
    const bool is_changed = ImGui::Checkbox("##value", &value);
    scope.record(value);
    if (is_changed) {
        constant = value;
    }
    return is_changed;
}

auto graph_input_combo_row(
    const erhe::graph::Pin& pin, const char* const label, int& constant, const int used, const std::span<const char* const> names, const float scale
) -> bool
{
    graph_parameter_row(label);
    graph_line_pin(pin);
    const Graph_input_scope scope{pin};
    int        value      = is_linked(pin) ? used : constant;
    const int  count      = static_cast<int>(names.size());
    bool       is_changed = false;
    if (is_linked(pin) && ((value < 0) || (value >= count))) {
        std::array<char, 32> number{};
        fmt::format_to_n(number.data(), number.size() - 1, "{} (no name)", value);
        erhe::imgui::recorded_text(number.data());
    } else {
        is_changed = imgui_enum_combo("value", value, names.data(), count, scale);
    }
    scope.record(value);
    if (is_changed) {
        constant = value;
    }
    return is_changed;
}

auto graph_input_row(const erhe::graph::Pin& pin, float* const constants, const float* const shown, const int count) -> bool
{
    std::array<float, c_max_component_count> values{};
    ERHE_VERIFY(count <= c_max_component_count);
    std::copy_n((shown != nullptr) ? shown : constants, count, values.begin());
    graph_parameter_row(pin.get_name().data());
    graph_line_pin(pin);
    const Graph_input_scope scope{pin, (shown != nullptr) ? Graph_value_source::link : Graph_value_source::constant};
    const bool is_changed = drag_input_components(scope, std::span<float>{values.data(), static_cast<std::size_t>(count)}, Graph_drag{});
    if (is_changed) {
        std::copy_n(values.begin(), count, constants);
    }
    return is_changed;
}

void graph_input_row(const erhe::graph::Pin& pin, const char* const text)
{
    const Graph_pin_filter* const pin_filter = s_content_layout.pin_filter;
    if ((pin_filter != nullptr) && pin_filter->is_hidden(pin.get_key())) {
        return;
    }
    graph_parameter_row(pin.get_name().data());
    graph_line_pin(pin);
    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(text);
}

auto graph_next_item_width(const float scale) -> float
{
    const ImGuiContext& g = *ImGui::GetCurrentContext();
    if ((g.NextItemData.HasFlags & ImGuiNextItemDataFlags_HasWidth) != 0) {
        return g.NextItemData.Width;
    }
    return 140.0f * scale;
}

auto imgui_enum_combo(const char* id, int& index, const char* const* names, const int count, const float scale) -> bool
{
    bool changed = false;
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(graph_next_item_width(scale));
    if (ImGui::BeginCombo("##combo", safe_name(names, count, index))) {
        for (int i = 0; i < count; ++i) {
            const bool is_selected = (i == index);
            ImGui::PushID(i);
            if (ImGui::Selectable(safe_name(names, count, i), is_selected) && (i != index)) {
                index   = i;
                changed = true;
            }
            if (is_selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changed;
}

auto imgui_enum_combo(const char* id, int& index, const std::vector<std::string>& names, const float scale) -> bool
{
    const int   count   = static_cast<int>(names.size());
    const char* preview = ((index >= 0) && (index < count)) ? names[static_cast<std::size_t>(index)].c_str() : "?";
    bool        changed = false;
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(graph_next_item_width(scale));
    if (ImGui::BeginCombo("##combo", preview)) {
        for (int i = 0; i < count; ++i) {
            const bool is_selected = (i == index);
            ImGui::PushID(i);
            if (ImGui::Selectable(names[static_cast<std::size_t>(i)].c_str(), is_selected) && (i != index)) {
                index   = i;
                changed = true;
            }
            if (is_selected) {
                ImGui::SetItemDefaultFocus();
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    }
    ImGui::PopID();
    return changed;
}

auto imgui_color_edit(const char* id, float color[4], const float scale) -> bool
{
    ImGui::PushID(id);
    ImGui::SetNextItemWidth(graph_next_item_width(scale));
    // NoInputs leaves just the swatch, which opens ImGui's picker popup on
    // click - the whole point here. AlphaPreviewHalf shows the alpha in the
    // swatch itself, since these colors are RGBA.
    const bool changed = ImGui::ColorEdit4(
        "##color",
        color,
        ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar | ImGuiColorEditFlags_AlphaPreviewHalf
    );
    ImGui::PopID();
    return changed;
}

} // namespace editor

#include "transition_editor.hpp"
#include "panel_widgets.hpp"
#include "sound_tab.hpp"

#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cmath>

namespace bfxr {

using erhe::bfxr::Parameter_definition;
using erhe::bfxr::Synth;
using erhe::bfxr::Transition;

namespace {

constexpr std::string_view c_graph_tooltip =
    "Drag A or B to set its level. Drag the middle to move both. Arrow keys adjust a focused handle; Shift makes fine adjustments.";

constexpr std::array<ImGuiKey, 4> c_keys{ImGuiKey_UpArrow, ImGuiKey_DownArrow, ImGuiKey_Home, ImGuiKey_End};

[[nodiscard]] auto get_transition(const Sound_tab& tab, const Parameter_definition& parameter) -> const Transition&
{
    const Transition* const value = tab.get_synth().get_params().find_transition(parameter.name);
    ERHE_VERIFY(value != nullptr);
    return *value;
}

}

auto Transition_graph::get_y(const double value) -> double
{
    return bottom - (value * (bottom - top));
}

auto Transition_graph::get_value(const double y) -> double
{
    return std::clamp((bottom - y) / (bottom - top), 0.0, 1.0);
}

auto Transition_graph::get_end_x(const std::string_view curve) -> double
{
    const double time = ((curve == "Triangle") || (curve == "Pulse")) ? 0.5 : 1.0;
    return left + (time * (right - left));
}

auto Transition_graph::shift(const Transition& value, const double amount) -> Transition
{
    const double delta = std::max(-std::min(value.start, value.end), std::min(1.0 - std::max(value.start, value.end), amount));
    return Transition{.start = value.start + delta, .end = value.end + delta, .curve = value.curve};
}

// A handle that is close goes first, also B in the middle of a curve that returns
auto Transition_graph::pick(const Transition& value, const double x, const double y) -> Part
{
    constexpr double reach = 14.0;
    if (std::hypot(x - left, y - get_y(value.start)) < reach) {
        return Part::start;
    }
    if (std::hypot(x - get_end_x(value.curve), y - get_y(value.end)) < reach) {
        return Part::end;
    }
    return (x < 80.0) ? Part::start : (x > 240.0) ? Part::end : Part::both;
}

auto Transition_editor::get_shape(const Synth& synth, const std::string_view curve) -> const Curve_shape&
{
    const erhe::bfxr::Synth_definition* const definition = &synth.get_definition();
    for (const Curve_shape& shape : m_shapes) {
        if ((shape.definition == definition) && (shape.curve == curve)) {
            return shape;
        }
    }
    Curve_shape& shape = m_shapes.emplace_back();
    shape.definition = definition;
    shape.curve      = curve;
    for (std::size_t i = 0; i < sample_count; ++i) {
        shape.values[i] = static_cast<float>(synth.evaluate_transition_curve(curve, static_cast<double>(i) / static_cast<double>(sample_count - 1)));
    }
    return shape;
}

void Transition_editor::draw(Sound_tab& tab, const Parameter_definition& parameter)
{
    if (ImGui::GetCurrentWindow()->SkipItems) {
        return;
    }
    const float width = std::max(ImGui::GetContentRegionAvail().x, ImGui::GetFontSize());
    ImGui::BeginGroup();
    draw_readouts(tab.get_synth(), parameter, width);
    draw_graph   (tab, parameter, width);
    draw_curves  (tab, parameter, width);
    ImGui::EndGroup();
}

// Right-aligned in places of a fixed width, so that nothing moves with the number of digits
void Transition_editor::draw_readouts(const Synth& synth, const Parameter_definition& parameter, const float width)
{
    const Transition* const value = synth.get_params().find_transition(parameter.name);
    ERHE_VERIFY(value != nullptr);
    const float em          = ImGui::GetFontSize();
    const float gap         = std::round(0.3f * em);
    const float value_width = ImGui::CalcTextSize("00.0 kHz").x;
    const float side_gap    = std::round(0.9f * em);
    const float right       = ImGui::GetCursorPosX() + width;
    const auto draw_side = [&](const std::string_view caption, const double level, const float value_right) {
        const std::string text       = synth.format_transition_value(parameter.name, level);
        const float       value_left = value_right - value_width;
        ImGui::SetCursorPosX(value_left - gap - ImGui::CalcTextSize(caption.data(), caption.data() + caption.size()).x);
        ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_PlotHistogram));
        erhe::imgui::recorded_text(caption);
        ImGui::PopStyleColor();
        ImGui::SameLine();
        ImGui::SetCursorPosX(value_right - ImGui::CalcTextSize(text.c_str()).x);
        erhe::imgui::recorded_text(text);
    };
    const float caption_width = gap + ImGui::CalcTextSize("B").x;
    ImGui::AlignTextToFramePadding();
    draw_side("A", value->start, right - value_width - caption_width - side_gap);
    ImGui::SameLine();
    draw_side("B", value->end, right);
}

void Transition_editor::draw_graph(Sound_tab& tab, const Parameter_definition& parameter, const float width)
{
    ImGuiWindow* const  window      = ImGui::GetCurrentWindow();
    ImGuiContext&       context     = *ImGui::GetCurrentContext();
    const float         em          = ImGui::GetFontSize();
    const float         height      = std::round(static_cast<float>(Transition_graph::height / 16.0) * em);
    const ImVec2        corner      = window->DC.CursorPos;
    const ImRect        frame{corner, ImVec2{corner.x + width, corner.y + height}};
    const ImGuiID       graph_id    = window->GetID("##graph");
    const ImGuiID       start_id    = window->GetID("##start");
    const ImGuiID       end_id      = window->GetID("##end");
    const float         radius      = 0.25f * em;
    const auto          to_screen   = [&frame, width, height](const double x, const double y) -> ImVec2 {
        return ImVec2{
            frame.Min.x + static_cast<float>(x / Transition_graph::width)  * width,
            frame.Min.y + static_cast<float>(y / Transition_graph::height) * height
        };
    };
    const auto get_handle_rect = [&to_screen, radius](const double x, const double level) -> ImRect {
        const ImVec2 center = to_screen(x, Transition_graph::get_y(level));
        return ImRect{ImVec2{center.x - radius, center.y - radius}, ImVec2{center.x + radius, center.y + radius}};
    };

    // Three items for the keyboard; the mouse uses the graph, which finds the nearest one
    ImGui::ItemSize(frame, 0.0f);
    const bool is_shown = ImGui::ItemAdd(frame, graph_id);
    name_item_for_script(parameter.name, "both");
    const ImGuiLastItemData graph_item = context.LastItemData;
    const Transition&       before     = get_transition(tab, parameter);
    const ImRect            start_rect = get_handle_rect(Transition_graph::left, before.start);
    const ImRect            end_rect   = get_handle_rect(Transition_graph::get_end_x(before.curve), before.end);
    ImGui::ItemAdd(start_rect, start_id);
    name_item_for_script(parameter.name, "start");
    const ImGuiLastItemData start_item = context.LastItemData;
    ImGui::ItemAdd(end_rect, end_id);
    name_item_for_script(parameter.name, "end");
    const ImGuiLastItemData end_item = context.LastItemData;
    context.LastItemData = graph_item; // for the tooltip
    if (!is_shown) {
        return;
    }

    const double x          = (static_cast<double>(context.IO.MousePos.x) - static_cast<double>(frame.Min.x)) / static_cast<double>(width)  * Transition_graph::width;
    const double y          = (static_cast<double>(context.IO.MousePos.y) - static_cast<double>(frame.Min.y)) / static_cast<double>(height) * Transition_graph::height;
    const bool   is_hovered = ImGui::ItemHoverable(frame, graph_id, graph_item.ItemFlags);
    erhe::imgui::set_item_takes_drag(); // up and down too, on a finger screen
    if (is_hovered && ImGui::IsMouseClicked(ImGuiMouseButton_Left, ImGuiInputFlags_None, graph_id)) {
        m_drag = Drag{.tab = &tab, .id = graph_id, .part = Transition_graph::pick(before, x, y), .y = y, .initial = before, .is_changed = false};
        ImGui::SetKeyOwner(ImGuiKey_MouseLeft, graph_id);
        ImGui::SetActiveID(graph_id, window);
        ImGui::SetActiveIdUsingAllKeyboardKeys(); // so that Escape does not end the drag
        context.LastItemData = (m_drag.part == Part::start) ? start_item : (m_drag.part == Part::end) ? end_item : graph_item;
        ImGui::SetFocusID(context.LastItemData.ID, window);
        ImGui::FocusWindow(window);
        context.LastItemData = graph_item;
        move(tab, parameter, y);
    } else if (m_drag.id == graph_id) {
        if ((context.IO.MouseDelta.x != 0.0f) || (context.IO.MouseDelta.y != 0.0f)) {
            move(tab, parameter, y);
        }
        if (!context.IO.MouseDown[ImGuiMouseButton_Left]) {
            ImGui::ClearActiveID();
            finish_drag();
        }
    } else {
        press_keys(tab, parameter, Part::both,  graph_id);
        press_keys(tab, parameter, Part::start, start_id);
        press_keys(tab, parameter, Part::end,   end_id);
    }

    const bool        is_dragged = m_drag.id == graph_id;
    const Transition& value      = get_transition(tab, parameter);
    const Part        part       = is_dragged ? m_drag.part : Transition_graph::pick(value, x, y); // that has or would get the mouse
    const bool        is_lit     = is_dragged || is_hovered;
    if (is_lit) {
        ImGui::SetMouseCursor(ImGuiMouseCursor_ResizeNS);
    }

    ImDrawList&        draw_list = *window->DrawList;
    const float        unit      = std::max(1.0f, std::round(em / 16.0f));
    const Curve_shape& shape     = get_shape(tab.get_synth(), value.curve);
    ImGui::RenderFrame(frame.Min, frame.Max, ImGui::GetColorU32(ImGuiCol_FrameBg), true, context.Style.FrameRounding);
    const ImU32 grid_color = ImGui::GetColorU32(ImGuiCol_Text, 0.12f);
    for (int i = 0; i <= 2; ++i) {
        const double level = 0.5 * static_cast<double>(i);
        const ImVec2 from  = to_screen(Transition_graph::left,  Transition_graph::get_y(level));
        const ImVec2 to    = to_screen(Transition_graph::right, Transition_graph::get_y(level));
        const float  line  = std::round(from.y);
        draw_list.AddRectFilled(ImVec2{from.x, line}, ImVec2{to.x, line + unit}, grid_color);
    }
    for (int i = 0; i <= 4; ++i) {
        const double time = 0.25 * static_cast<double>(i);
        const double at   = Transition_graph::left + (time * (Transition_graph::right - Transition_graph::left));
        const ImVec2 from = to_screen(at, Transition_graph::top);
        const ImVec2 to   = to_screen(at, Transition_graph::bottom);
        const float  line = std::round(from.x);
        draw_list.AddRectFilled(ImVec2{line, from.y}, ImVec2{line + unit, to.y}, grid_color);
    }

    const float floor_y    = to_screen(0.0, Transition_graph::bottom).y;
    const ImU32 fill_color = ImGui::GetColorU32(ImGuiCol_PlotLines, 0.05f);
    const auto get_point = [&](const std::size_t i) -> ImVec2 {
        const double time  = static_cast<double>(i) / static_cast<double>(sample_count - 1);
        const double level = value.start + ((value.end - value.start) * static_cast<double>(shape.values[i]));
        return to_screen(Transition_graph::left + (time * (Transition_graph::right - Transition_graph::left)), Transition_graph::get_y(level));
    };
    draw_list.PushDrawFlag(ImDrawFlags_AAFill, false); // else the edges between the strips show
    for (std::size_t i = 1; i < sample_count; ++i) {
        const ImVec2 a = get_point(i - 1);
        const ImVec2 b = get_point(i);
        draw_list.AddQuadFilled(a, b, ImVec2{b.x, floor_y}, ImVec2{a.x, floor_y}, fill_color);
    }
    draw_list.PopDrawFlag();
    for (std::size_t i = 0; i < sample_count; ++i) {
        draw_list.PathLineTo(get_point(i));
    }
    draw_list.PathStroke(ImGui::GetColorU32(is_dragged ? ImGuiCol_PlotLinesHovered : ImGuiCol_PlotLines), 0.1f * em);

    const auto draw_handle = [&](const Part side, const ImGuiID id, const ImRect& rect) {
        const bool is_handle_lit = is_lit && ((part == side) || (part == Part::both));
        draw_list.AddCircleFilled(rect.GetCenter(), radius, ImGui::GetColorU32(is_handle_lit ? ImGuiCol_PlotHistogramHovered : ImGuiCol_PlotHistogram));
        draw_list.AddCircle      (rect.GetCenter(), radius, ImGui::GetColorU32(ImGuiCol_Text), 0, (is_handle_lit ? 2.0f : 1.0f) * unit);
        ImGui::RenderNavCursor(rect, id);
    };
    draw_handle(Part::start, start_id, get_handle_rect(Transition_graph::left, value.start));
    draw_handle(Part::end,   end_id,   get_handle_rect(Transition_graph::get_end_x(value.curve), value.end));
    ImGui::RenderNavCursor(frame, graph_id);

    if (!is_dragged) {
        draw_tooltip(c_graph_tooltip);
    }
}

void Transition_editor::finish_drag()
{
    m_drag.id = 0;
    if (m_drag.is_changed) {
        m_drag.tab->commit_params();
    }
}

// ImGui takes the mouse from an item that is no longer drawn
void Transition_editor::finish_hidden_drag()
{
    if ((m_drag.id != 0) && (ImGui::GetActiveID() != m_drag.id)) {
        finish_drag();
    }
}

// The value of the page for the same place of the mouse; the sound is made at the release
void Transition_editor::move(Sound_tab& tab, const Parameter_definition& parameter, const double y)
{
    Transition next = m_drag.initial;
    switch (m_drag.part) {
        case Part::start: next.start = Transition_graph::get_value(y); break;
        case Part::end:   next.end   = Transition_graph::get_value(y); break;
        case Part::both:  next = Transition_graph::shift(m_drag.initial, (m_drag.y - y) / (Transition_graph::bottom - Transition_graph::top)); break;
    }
    const Transition& value = get_transition(tab, parameter);
    if ((next.start == value.start) && (next.end == value.end)) {
        return;
    }
    m_drag.is_changed = true;
    tab.preview_param(parameter.name, next);
}

// Each press makes a sound, also one that changes nothing, as on the page
void Transition_editor::press_keys(Sound_tab& tab, const Parameter_definition& parameter, const Part part, const ImGuiID id)
{
    const ImGuiContext& context = *ImGui::GetCurrentContext();
    if ((context.NavId != id) || (context.ActiveId != 0)) {
        return;
    }
    for (const ImGuiKey key : c_keys) {
        ImGui::SetKeyOwner(key, id); // else ImGui goes to another item, or scrolls
        if (!ImGui::IsKeyPressed(key, ImGuiInputFlags_Repeat, id)) {
            continue;
        }
        const double step   = context.IO.KeyShift ? 0.001 : 0.01;
        const double amount = (key == ImGuiKey_Home) ? -1.0 : (key == ImGuiKey_End) ? 1.0 : (key == ImGuiKey_DownArrow) ? -step : step;
        Transition   value  = get_transition(tab, parameter);
        switch (part) {
            case Part::start: value.start += amount; break; // set_param() keeps it in the range
            case Part::end:   value.end   += amount; break;
            case Part::both:  value = Transition_graph::shift(value, amount); break;
        }
        tab.change_param(parameter.name, value);
    }
}

// A click makes a sound also for the curve that is chosen, as on the page
void Transition_editor::draw_curves(Sound_tab& tab, const Parameter_definition& parameter, const float width)
{
    if (parameter.curves.empty()) {
        return;
    }
    const float        em           = ImGui::GetFontSize();
    const float        spacing      = ImGui::GetStyle().ItemSpacing.x;
    const float        count        = static_cast<float>(parameter.curves.size());
    const float        button_width = std::max(1.0f, std::floor((width - ((count - 1.0f) * spacing)) / count));
    const ImVec2       size         {button_width, std::round(1.3125f * em)};
    const std::string* clicked      = nullptr;
    ImDrawList&        draw_list    = *ImGui::GetWindowDrawList();
    for (const std::string& curve : parameter.curves) {
        if (&curve != &parameter.curves.front()) {
            ImGui::SameLine();
        }
        const bool                   is_chosen = get_transition(tab, parameter).curve == curve;
        const erhe::imgui::Item_mode mode      = is_chosen ? erhe::imgui::Item_mode::active : erhe::imgui::Item_mode::normal;
        ImGui::PushID(curve.c_str());
        erhe::imgui::begin_button_style(mode);
        if (ImGui::Button("##curve", size)) {
            clicked = &curve;
        }
        erhe::imgui::end_button_style(mode);
        ImGui::PopID();
        name_item_for_script(parameter.name, curve);
        report_chosen_item(is_chosen ? Item_choice::chosen : Item_choice::other);

        // The whole curve from 0 to 1, in a box of 26 x 12 of the page
        const ImVec2       min        = ImGui::GetItemRectMin();
        const ImVec2       max        = ImGui::GetItemRectMax();
        const float        icon_width = std::min(1.625f * em, 0.8f * button_width);
        const float        icon_top   = min.y + (0.25f * (max.y - min.y));
        const float        icon_bottom = max.y - (0.25f * (max.y - min.y));
        const float        icon_left  = (0.5f * (min.x + max.x)) - (0.5f * icon_width);
        const Curve_shape& shape      = get_shape(tab.get_synth(), curve);
        for (std::size_t i = 0; i < sample_count; ++i) {
            const float time = static_cast<float>(i) / static_cast<float>(sample_count - 1);
            draw_list.PathLineTo(ImVec2{icon_left + (time * icon_width), icon_bottom - (shape.values[i] * (icon_bottom - icon_top))});
        }
        draw_list.PathStroke(ImGui::GetColorU32(ImGuiCol_Text), 0.0875f * em);
        draw_tooltip(curve);
    }
    if (clicked != nullptr) {
        Transition value = get_transition(tab, parameter);
        value.curve = *clicked;
        tab.change_param(parameter.name, value);
    }
}

} // namespace bfxr

#include "parameter_panel.hpp"
#include "morph_editor.hpp"
#include "panel_widgets.hpp"
#include "sound_tab.hpp"

#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <cmath>

namespace bfxr {

using erhe::bfxr::Parameter_choice;
using erhe::bfxr::Parameter_definition;
using erhe::bfxr::Parameter_type;
using erhe::bfxr::Synth_definition;

auto Parameter_panel::has_header(const Synth_definition& definition) -> bool
{
    return std::ranges::any_of(
        definition.parameters,
        [&definition](const Parameter_definition& parameter) { return is_in(definition, parameter, Place::header); }
    );
}

auto Parameter_panel::is_in(const Synth_definition& definition, const Parameter_definition& parameter, const Place place) -> bool
{
    return
        (parameter.header == (place == Place::header)) &&
        (std::ranges::find(definition.hide_params, parameter.name) == definition.hide_params.end());
}

auto Parameter_panel::is_drawn(const erhe::bfxr::Synth& synth, const Parameter_definition& parameter, const Place place) -> bool
{
    if (!is_in(synth.get_definition(), parameter, place) || Morph_editor::has_curve(synth, parameter)) {
        return false;
    }
    // On the page only a slider can hide
    return (parameter.type != Parameter_type::range) || !synth.param_is_hidden(parameter.name);
}

void Parameter_panel::draw_header(Sound_tab& tab)
{
    draw_rows(tab, Place::header);
}

void Parameter_panel::draw(Sound_tab& tab)
{
    draw_rows(tab, Place::body);
}

void Parameter_panel::finish_hidden_drag()
{
    m_slider           .finish_hidden_drag();
    m_transition_editor.finish_hidden_drag();
}

void Parameter_panel::draw_rows(Sound_tab& tab, const Place place)
{
    const erhe::bfxr::Synth& synth      = tab.get_synth();
    const Synth_definition&  definition = synth.get_definition();
    begin_row_style();
    const float row_gap = ImGui::GetStyle().ItemSpacing.y;

    float label_width = 0.0f;
    for (const Parameter_definition& parameter : definition.parameters) {
        if (is_in(definition, parameter, place)) {
            label_width = std::max(label_width, ImGui::CalcTextSize(parameter.display_name.c_str()).x);
        }
    }
    const float lock_width   = ImGui::GetFrameHeight();
    const float spacing      = ImGui::GetStyle().ItemSpacing.x;
    const float label_left   = ImGui::GetCursorPosX() + lock_width + spacing;
    const float control_left = label_left + label_width + (2.0f * spacing);

    ImDrawList& draw_list = *ImGui::GetWindowDrawList();
    draw_list.ChannelsSplit(2);
    int  row            = 0;
    bool has_transition = false;
    for (const Parameter_definition& parameter : definition.parameters) {
        if (!is_drawn(synth, parameter, place)) {
            continue;
        }
        has_transition = has_transition || (parameter.type == Parameter_type::transition);
        draw_list.ChannelsSetCurrent(1);
        ImGui::PushID(parameter.name.c_str());
        ImGui::BeginGroup();
        draw_lock_button(tab, parameter, lock_width, ImGui::GetFrameHeight());
        ImGui::SameLine(label_left);
        if (!parameter.display_name.empty()) { // else the control has the place of the name too
            draw_parameter_label(parameter, parameter.tooltip);
            ImGui::SameLine(control_left);
        }
        draw_control(tab, parameter);
        ImGui::EndGroup();
        ImGui::PopID();

        // Every other row has a background, which is drawn when the height is known
        if ((row % 2) == 1) {
            const float  half_gap = 0.5f * row_gap;
            const ImVec2 min      = ImGui::GetItemRectMin();
            const ImVec2 max      = ImGui::GetItemRectMax();
            draw_list.ChannelsSetCurrent(0);
            draw_list.AddRectFilled(
                ImVec2{min.x, min.y - half_gap},
                ImVec2{min.x + ImGui::GetContentRegionAvail().x, max.y + half_gap},
                ImGui::GetColorU32(ImGuiCol_TableRowBgAlt)
            );
        }
        ++row;
    }
    draw_list.ChannelsMerge();
    if (has_transition) {
        draw_hint();
    }
    end_row_style();
}

void Parameter_panel::draw_hint()
{
    ImGui::Spacing();
    ImGui::PushTextWrapPos(0.0f);
    ImGui::PushStyleColor(ImGuiCol_Text, ImGui::GetStyleColorVec4(ImGuiCol_TextDisabled));
    erhe::imgui::recorded_text("Drag A / B to set the endpoints. Drag the middle to move both. Triangle and Pulse return to A.");
    ImGui::PopStyleColor();
    ImGui::PopTextWrapPos();
}

void Parameter_panel::draw_control(Sound_tab& tab, const Parameter_definition& parameter)
{
    switch (parameter.type) {
        case Parameter_type::range:         m_slider.draw(tab, parameter, parameter.tooltip, ImGui::GetContentRegionAvail().x); break;
        case Parameter_type::button_select: draw_choices(tab, parameter);                                                       break;
        case Parameter_type::transition:    m_transition_editor.draw(tab, parameter);                                           break;
        default:                                                                                                                break; // a text has an editor of its own
    }
}

// As many columns as the synth asks for, fewer when the texts need it
void Parameter_panel::draw_choices(Sound_tab& tab, const Parameter_definition& parameter)
{
    const float width   = ImGui::GetContentRegionAvail().x;
    const float spacing = ImGui::GetStyle().ItemSpacing.y;
    float       widest  = 0.0f;
    for (const Parameter_choice& choice : parameter.choices) {
        widest = std::max(widest, ImGui::CalcTextSize(choice.name.c_str()).x);
    }
    const float min_width    = widest + (2.0f * ImGui::GetStyle().FramePadding.x);
    const int   fitting      = static_cast<int>((width + spacing) / (min_width + spacing));
    const int   column_count = std::clamp(fitting, 1, std::max(parameter.columns, 1));
    const float button_width = std::floor((width - (static_cast<float>(column_count - 1) * spacing)) / static_cast<float>(column_count));

    const double            value   = tab.get_synth().get_number(parameter.name);
    const Parameter_choice* clicked = nullptr;
    int                     column  = 0;
    ImGui::BeginGroup();
    ImGui::PushStyleVar(ImGuiStyleVar_ItemSpacing, ImVec2{spacing, spacing});
    for (const Parameter_choice& choice : parameter.choices) {
        if (column == column_count) {
            column = 0;
        } else if (column > 0) {
            ImGui::SameLine();
        }
        ++column;
        const bool                   is_chosen = choice.value == value;
        const erhe::imgui::Item_mode mode      = is_chosen ? erhe::imgui::Item_mode::active : erhe::imgui::Item_mode::normal;
        const ImVec2                 size      {button_width, ImGui::GetFrameHeight()};
        erhe::imgui::begin_button_style(mode);
        // The one that is chosen does nothing, as on the page
        if (ImGui::Button(choice.name.c_str(), size) && !is_chosen) {
            clicked = &choice;
        }
        erhe::imgui::end_button_style(mode);
        name_item_for_script(parameter.name, choice.name);
        report_chosen_item(is_chosen ? Item_choice::chosen : Item_choice::other);
        draw_tooltip(choice.tooltip);
    }
    ImGui::PopStyleVar();
    ImGui::EndGroup();
    if (clicked != nullptr) {
        tab.change_param(parameter.name, clicked->value);
    }
}

} // namespace bfxr

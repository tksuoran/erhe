#include "morph_editor.hpp"
#include "panel_widgets.hpp"
#include "sound_tab.hpp"

#include "erhe_verify/verify.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <cfloat>
#include <string_view>

namespace bfxr {

using erhe::bfxr::Parameter_choice;
using erhe::bfxr::Parameter_definition;

namespace {

constexpr std::string_view c_target_name = "waveTo";
constexpr std::string_view c_curve_name  = "morph";
constexpr double           no_target     = -1.0;

}

auto Morph_editor::has_curve(const erhe::bfxr::Synth& synth, const Parameter_definition& parameter) -> bool
{
    return (synth.get_custom_editor() == erhe::bfxr::Custom_editor::morph) && (parameter.name == c_curve_name);
}

void Morph_editor::draw(Sound_tab& tab)
{
    const erhe::bfxr::Synth&          synth  = tab.get_synth();
    const Parameter_definition* const target = synth.get_param_info(c_target_name);
    const Parameter_definition* const curve  = synth.get_param_info(c_curve_name);
    ERHE_VERIFY((target != nullptr) && (curve != nullptr));

    begin_row_style();
    const float spacing      = ImGui::GetStyle().ItemSpacing.x;
    const float lock_width   = ImGui::GetFrameHeight();
    const float label_left   = ImGui::GetCursorPosX() + lock_width + spacing;
    const float control_left = label_left + ImGui::CalcTextSize(target->display_name.c_str()).x + (2.0f * spacing);

    ImGui::BeginGroup(); // with the places of the rows of Parameter_panel
    ImGui::Dummy(ImVec2{lock_width, 0.0f});
    ImGui::SameLine(label_left);
    draw_parameter_label(*target, target->tooltip);
    ImGui::SameLine(control_left);
    draw_target(tab, *target);

    if (synth.get_number(c_target_name) != no_target) {
        ImGui::PushID(curve->name.c_str());
        draw_lock_button(tab, *curve, lock_width, ImGui::GetFrameHeight());
        ImGui::SameLine(label_left);
        draw_parameter_label(*curve, curve->tooltip);
        ImGui::SameLine(control_left);
        m_transition_editor.draw(tab, *curve);
        ImGui::PopID();
    }
    ImGui::EndGroup();
    end_row_style();
}

void Morph_editor::finish_hidden_drag()
{
    m_transition_editor.finish_hidden_drag();
}

// The one that is chosen does nothing, as on the page
void Morph_editor::draw_target(Sound_tab& tab, const Parameter_definition& parameter)
{
    const auto chosen = std::ranges::find(parameter.choices, tab.get_synth().get_number(parameter.name), &Parameter_choice::value);
    ERHE_VERIFY(chosen != parameter.choices.end());
    const Parameter_choice* clicked = nullptr;
    ImGui::SetNextItemWidth(-FLT_MIN); // that is all of the width
    if (ImGui::BeginCombo("##target", chosen->name.c_str(), ImGuiComboFlags_HeightLarge)) {
        for (const Parameter_choice& choice : parameter.choices) {
            const bool is_chosen = &choice == &*chosen;
            if (ImGui::Selectable(choice.name.c_str(), is_chosen) && !is_chosen) {
                clicked = &choice;
            }
            name_item_for_script(parameter.name, choice.name);
            report_chosen_item(is_chosen ? Item_choice::chosen : Item_choice::other);
            draw_tooltip(choice.tooltip);
            if (is_chosen) {
                ImGui::SetItemDefaultFocus();
            }
        }
        ImGui::EndCombo();
    }
    name_item_for_script(parameter.name, "choice");
    if (clicked != nullptr) {
        tab.change_param(parameter.name, clicked->value);
    }
}

} // namespace bfxr

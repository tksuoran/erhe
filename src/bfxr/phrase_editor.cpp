#include "phrase_editor.hpp"
#include "panel_widgets.hpp"
#include "sound_tab.hpp"

#include "erhe_imgui/imgui_helpers.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <charconv>
#include <cmath>
#include <string_view>

namespace bfxr {

using erhe::bfxr::Parameter_choice;
using erhe::bfxr::Parameter_definition;
using erhe::bfxr::Random;
using erhe::bfxr::Synth;

namespace {

constexpr int c_column_count = 4;

// The melody and the instrument, five digits each
[[nodiscard]] auto make_code(const Synth& synth) -> std::array<char, 11>
{
    std::array<char, 11> code{};
    fmt::format_to_n(
        code.data(), code.size() - 1, "{:05.0f}{:05.0f}",
        std::round(synth.get_number("seed") * 99999.0),
        std::round(synth.get_number("instrumentSeed"))
    );
    return code;
}

[[nodiscard]] auto get_number(const std::string_view digits) -> int
{
    int value = 0;
    static_cast<void>(std::from_chars(digits.data(), digits.data() + digits.size(), value));
    return value;
}

// Before the field: Ctrl+Enter plays, and the field does not see it, so the text stays as typed
void take_play_key(Sound_tab& tab)
{
    if (ImGui::GetIO().KeyMods != ImGuiMod_Ctrl) {
        return;
    }
    for (const ImGuiKey key : {ImGuiKey_Enter, ImGuiKey_KeypadEnter}) {
        if (ImGui::IsKeyDown(key)) {
            if (ImGui::IsKeyPressed(key, false)) {
                tab.play();
            }
            ImGui::SetKeyOwner(key, ImGui::GetID("##play"), ImGuiInputFlags_LockThisFrame);
        }
    }
}

}

void Phrase_editor::draw(Sound_tab& tab)
{
    draw_seed_field(tab);
    draw_reseed(tab);
    ImGui::TextUnformatted("Reseed instrument");
    draw_instruments(tab);
}

// Shows the code of the synth while it is not edited
void Phrase_editor::draw_seed_field(Sound_tab& tab)
{
    const int frame = ImGui::GetFrameCount();
    if ((m_edit_frame + 1) < frame) {
        m_is_editing = false; // the field was not drawn
    }
    if (!m_is_editing) {
        // Each frame: a tab tells no panel that its parameters have changed, and this allocates nothing
        m_text = make_code(tab.get_synth());
    }

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted("Seed");
    ImGui::SameLine();
    ImGui::SetNextItemWidth(ImGui::CalcTextSize("0000000000").x + (2.0f * ImGui::GetStyle().FramePadding.x) + (0.5f * ImGui::GetFontSize()));
    if (m_is_editing) {
        take_play_key(tab);
    }
    ImGui::InputText("##seed", m_text.data(), m_text.size());
    erhe::imgui::set_item_debug_label("Seed");
    draw_tooltip("Melody / instrument");
    if (ImGui::IsItemActivated()) {
        m_start_text = m_text;
    }
    if (ImGui::IsItemDeactivatedAfterEdit()) {
        commit_code(tab);
    }
    m_is_editing = ImGui::IsItemActive();
    m_edit_frame = frame;
}

// The change event of the page's field
void Phrase_editor::commit_code(Sound_tab& tab)
{
    const std::string_view typed{m_text.data()};
    // Nothing when the sound changed while the text was typed, or the text is that of the start
    if ((make_code(tab.get_synth()) != m_start_text) || (typed == std::string_view{m_start_text.data()})) {
        return;
    }
    if ((typed.size() != 10) || !std::ranges::all_of(typed, [](const char c) { return (c >= '0') && (c <= '9'); })) {
        return;
    }
    const double melody     = static_cast<double>(get_number(typed.substr(0, 5)));
    const double instrument = static_cast<double>(get_number(typed.substr(5)));
    tab.edit_synth(
        {"phrase", "seed"},
        [melody, instrument](Synth& synth, Random&) {
            // A new melody seed composes a new phrase
            if (melody != std::round(synth.get_number("seed") * 99999.0)) {
                synth.set_param("seed", melody / 99999.0, erhe::bfxr::Locks::ignore);
            }
            synth.set_param("instrumentSeed", instrument, erhe::bfxr::Locks::ignore);
        }
    );
}

void Phrase_editor::draw_reseed(Sound_tab& tab)
{
    const char* const label = "Reseed melody";
    const float       width = ImGui::CalcTextSize(label).x + (2.0f * ImGui::GetStyle().FramePadding.x);
    ImGui::SameLine();
    if (ImGui::GetContentRegionAvail().x < width) {
        ImGui::NewLine();
    }
    if (ImGui::Button(label)) {
        tab.edit_synth(
            {"phrase", "seed"},
            [](Synth& synth, Random& random) { synth.get_phrase_synth()->generate_fresh_phrase(random); }
        );
    }
}

// The chosen one is marked and can be pressed again, for another character
void Phrase_editor::draw_instruments(Sound_tab& tab)
{
    const Parameter_definition* const parameter = tab.get_synth().get_param_info("instrument");
    if (parameter == nullptr) {
        return;
    }
    const float spacing = ImGui::GetStyle().ItemSpacing.x;
    const float width   = ImGui::GetContentRegionAvail().x;
    float       widest  = 0.0f;
    for (const Parameter_choice& choice : parameter->choices) {
        widest = std::max(widest, ImGui::CalcTextSize(choice.name.c_str()).x);
    }
    const float min_width    = widest + (2.0f * ImGui::GetStyle().FramePadding.x);
    const int   fitting      = static_cast<int>((width + spacing) / (min_width + spacing));
    const int   column_count = std::clamp(fitting, 1, c_column_count);
    const float button_width = std::floor((width - (static_cast<float>(column_count - 1) * spacing)) / static_cast<float>(column_count));

    const double            value   = tab.get_synth().get_number("instrument");
    const Parameter_choice* clicked = nullptr;
    int                     column  = 0;
    for (const Parameter_choice& choice : parameter->choices) {
        if (column == column_count) {
            column = 0;
        } else if (column > 0) {
            ImGui::SameLine();
        }
        ++column;
        const bool                   is_chosen = choice.value == value;
        const erhe::imgui::Item_mode mode      = is_chosen ? erhe::imgui::Item_mode::active : erhe::imgui::Item_mode::normal;
        erhe::imgui::begin_button_style(mode);
        if (ImGui::Button(choice.name.c_str(), ImVec2{button_width, 0.0f})) {
            clicked = &choice;
        }
        erhe::imgui::end_button_style(mode);
        report_chosen_item(is_chosen ? Item_choice::chosen : Item_choice::other);
        draw_tooltip(choice.tooltip);
    }
    if (clicked != nullptr) {
        const double type = clicked->value;
        tab.edit_synth(
            {"instrument", "instrumentSeed"},
            [type](Synth& synth, Random& random) { synth.get_phrase_synth()->generate_instrument(type, random); }
        );
    }
}

} // namespace bfxr

#include "mix_editor.hpp"
#include "panel_widgets.hpp"
#include "sound_tab.hpp"

#include "erhe_bfxr/definitions.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <optional>
#include <string>
#include <vector>

namespace bfxr {

using erhe::bfxr::Mix_source;
using erhe::bfxr::Random;
using erhe::bfxr::Synth;

namespace {

constexpr const char* c_no_synth = "Choose a synth...";

[[nodiscard]] auto get_display_name(const std::string_view synth_name) -> const std::string&
{
    return erhe::bfxr::get_definitions().get_synth(synth_name).display_name;
}

}

void Mix_editor::draw(Sound_tab& tab)
{
    Request request{};
    bool    can_regenerate = false;
    for (int slot = 0; slot < 2; ++slot) {
        ImGui::PushID(slot);
        draw_slot(tab, slot, request, can_regenerate);
        ImGui::PopID();
    }
    ImGui::BeginDisabled(!can_regenerate);
    if (ImGui::Button("Regen Both")) {
        request = Request{.action = Action::regenerate_both};
    }
    ImGui::EndDisabled();

    if (request.action == Action::none) {
        return;
    }
    tab.edit_synth(
        {},
        [&request](Synth& synth, Random& random) {
            erhe::bfxr::IMix_synth& mix = *synth.get_mix_synth();
            switch (request.action) {
                case Action::choose: {
                    if (request.synth_name.empty()) {
                        static_cast<void>(mix.set_source(request.slot, nullptr, {}));
                    } else {
                        static_cast<void>(mix.set_generator(request.slot, request.synth_name, "*", random));
                    }
                    break;
                }
                case Action::regenerate:      static_cast<void>(mix.regenerate_source(request.slot, random)); break;
                case Action::regenerate_both: mix.regenerate_both(random);                                    break;
                default:                                                                                      break;
            }
        }
    );
}

void Mix_editor::draw_slot(Sound_tab& tab, const int slot, Request& request, bool& can_regenerate)
{
    const std::vector<std::optional<Mix_source>>& sources = tab.get_mix_sources();
    const std::size_t                             index   = static_cast<std::size_t>(slot);
    const Mix_source* const                       current =
        ((index < sources.size()) && sources[index].has_value()) ? &sources[index].value() : nullptr;
    const std::vector<std::string>&               names   = tab.get_mix_synth()->get_synth_names();
    const char* const                             letter  = (slot == 0) ? "A" : "B";
    const char* const                             combo   = (slot == 0) ? "Synth A" : "Synth B";
    const char* const                             regen   = (slot == 0) ? "Regen A" : "Regen B";

    ImGui::AlignTextToFramePadding();
    ImGui::TextUnformatted(letter);
    ImGui::SameLine();
    const float regen_width = ImGui::CalcTextSize("Regen").x + (2.0f * ImGui::GetStyle().FramePadding.x);
    ImGui::SetNextItemWidth(std::max(ImGui::GetFontSize(), ImGui::GetContentRegionAvail().x - regen_width - ImGui::GetStyle().ItemSpacing.x));
    const char* const preview = (current != nullptr) ? get_display_name(current->synth).c_str() : c_no_synth;
    const bool        is_open = ImGui::BeginCombo("##synth", preview, ImGuiComboFlags_HeightLargest);
    erhe::imgui::set_item_debug_label(combo);
    if (!is_open && (current != nullptr) && ImGui::IsItemHovered(ImGuiHoveredFlags_ForTooltip)) {
        std::array<char, 128> text{};
        fmt::format_to_n(text.data(), text.size() - 1, "{} - {}", get_display_name(current->synth), current->name);
        draw_tooltip(text.data());
    }
    if (is_open) {
        // As a list of the page, only another choice does something
        const auto option = [&](const std::string_view synth_name, const char* const label) {
            const bool is_chosen = (current != nullptr) ? (current->synth == synth_name) : synth_name.empty();
            if (ImGui::Selectable(label, is_chosen) && !is_chosen) {
                request = Request{.action = Action::choose, .slot = slot, .synth_name = synth_name};
            }
            name_item_for_script(combo, synth_name.empty() ? std::string_view{"empty"} : synth_name);
            report_chosen_item(is_chosen ? Item_choice::chosen : Item_choice::other);
            if (is_chosen) {
                ImGui::SetItemDefaultFocus();
            }
        };
        option({}, c_no_synth);
        // A synth without templates can be in a slot through "Mix this sound" or a file
        if ((current != nullptr) && (std::ranges::find(names, current->synth) == names.end())) {
            option(current->synth, get_display_name(current->synth).c_str());
        }
        for (const std::string& name : names) {
            option(name, get_display_name(name).c_str());
        }
        ImGui::EndCombo();
    }

    ImGui::SameLine();
    const bool is_disabled = (current == nullptr) || !current->generator.has_value() || tab.get_synth().locked_param("sources");
    ImGui::BeginDisabled(is_disabled);
    if (ImGui::Button("Regen")) {
        request = Request{.action = Action::regenerate, .slot = slot};
    }
    erhe::imgui::set_item_debug_label(regen);
    ImGui::EndDisabled();
    can_regenerate = can_regenerate || !is_disabled;
}

} // namespace bfxr

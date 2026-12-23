#include "main_window.hpp"
#include "collection.hpp"
#include "file_commands.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace bfxr {

namespace {

// Scripts name a panel "Bfxr/<name>": ImGui adds a number to the name of a child window, and "##" at its end hides that
void begin_panel(const char* const name, const ImVec2 size, const ImGuiChildFlags flags = ImGuiChildFlags_None)
{
    const float padding = std::round(0.4f * ImGui::GetFontSize());
    ImGui::PushStyleVar(ImGuiStyleVar_WindowPadding, ImVec2{padding, padding});
    ImGui::BeginChild(name, size, flags | ImGuiChildFlags_Borders | ImGuiChildFlags_AlwaysUseWindowPadding);
    ImGui::PopStyleVar();
}

// As high as its content, which scrolls when it is higher than the limit
void begin_fitting_panel(const char* const name, const float width, const float max_height)
{
    ImGui::SetNextWindowSizeConstraints(ImVec2{0.0f, 0.0f}, ImVec2{FLT_MAX, max_height});
    begin_panel(name, ImVec2{width, 0.0f}, ImGuiChildFlags_AutoResizeY);
}

}

Main_window::Main_window(Collection_model& model, File_commands& file_commands)
    : m_model        {model}
    , m_file_commands{file_commands}
    , m_menu_bar     {model, file_commands}
    , m_tab_bar      {model}
    , m_command_panel{model, file_commands}
{
}

void Main_window::draw()
{
    m_menu_bar.draw();

    const ImGuiViewport& viewport          = *ImGui::GetMainViewport();
    const float          status_bar_height = ImGui::GetFrameHeight(); // Window_imgui_host draws it at the bottom
    ImGui::SetNextWindowPos (viewport.WorkPos);
    ImGui::SetNextWindowSize(ImVec2{viewport.WorkSize.x, viewport.WorkSize.y - status_bar_height});
    ImGui::PushStyleVar(ImGuiStyleVar_WindowRounding,   0.0f);
    ImGui::PushStyleVar(ImGuiStyleVar_WindowBorderSize, 0.0f);
    constexpr ImGuiWindowFlags flags =
        ImGuiWindowFlags_NoDecoration      |
        ImGuiWindowFlags_NoDocking         |
        ImGuiWindowFlags_NoMove            |
        ImGuiWindowFlags_NoSavedSettings   |
        ImGuiWindowFlags_NoScrollWithMouse;
    ImGui::Begin("Bfxr", nullptr, flags);
    ImGui::PopStyleVar(2);

    ImGui::BeginChild("Tabs##", ImVec2{0.0f, 0.0f}, ImGuiChildFlags_AutoResizeY);
    m_tab_bar.draw();
    ImGui::EndChild();

    Sound_tab& tab = m_model.get_active_tab();
    press_keys(tab);
    ImGui::PushID(tab.get_synth().get_name().c_str()); // each tab keeps its scroll positions

    // The widths of the page, 150, 350 and 120 pixels with a font of 16; a wide window gives most to the parameters
    const float em           = ImGui::GetFontSize();
    const float spacing      = ImGui::GetStyle().ItemSpacing.x;
    const float width        = ImGui::GetContentRegionAvail().x;
    const float left_width   = std::max(9.5f * em, 0.18f * width);
    const float right_width  = std::max(8.5f * em, 0.18f * width);
    const float middle_width = std::max(1.0f, width - left_width - right_width - (2.0f * spacing));
    draw_left_column(tab, left_width);
    ImGui::SameLine();
    draw_middle_column(tab, middle_width);
    ImGui::SameLine();
    draw_right_column(tab, right_width);

    ImGui::PopID();
    ImGui::End();
}

// ImGui gives no plain letter while a text field has the focus
void Main_window::press_keys(Sound_tab& tab)
{
    if (ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        return;
    }
    if (ImGui::Shortcut(ImGuiKey_L, ImGuiInputFlags_RouteGlobal)) {
        tab.toggle_all_locks();
    }
    if (ImGui::Shortcut(ImGuiKey_R, ImGuiInputFlags_RouteGlobal)) {
        tab.click_template("randomize_params");
    }
    if (ImGui::Shortcut(ImGuiKey_M, ImGuiInputFlags_RouteGlobal) && (tab.get_selected_sound() != nullptr)) {
        tab.click_template("mutate_params");
    }
}

void Main_window::draw_left_column(Sound_tab& tab, const float width)
{
    const float height = ImGui::GetContentRegionAvail().y;
    ImGui::BeginGroup();
    // The sound list keeps room for about four sounds and its buttons
    const float options_height   = ImGui::GetFrameHeight() + (2.0f * ImGui::GetStyle().ItemSpacing.y);
    const float templates_height = std::min(0.55f * height, height - options_height - (9.0f * ImGui::GetFontSize()));
    begin_fitting_panel("Templates##", width, std::max(ImGui::GetFrameHeightWithSpacing(), templates_height));
    m_template_panel.draw(tab);
    ImGui::EndChild();
    m_template_panel.draw_options(tab);
    begin_panel("Sounds##", ImVec2{width, 0.0f});
    m_sound_list.draw(tab);
    ImGui::EndChild();
    ImGui::EndGroup();
}

void Main_window::draw_middle_column(Sound_tab& tab, const float width)
{
    const float height               = ImGui::GetContentRegionAvail().y;
    const bool  has_header_parameter = Parameter_panel::has_header(tab.get_synth().get_definition());
    const bool  has_custom_editor    = tab.get_synth().get_custom_editor() != erhe::bfxr::Custom_editor::none;
    ImGui::BeginGroup();
    if (has_header_parameter || has_custom_editor) {
        begin_fitting_panel("Header##", width, 0.7f * height);
        if (has_header_parameter) {
            m_parameter_panel.draw_header(tab);
        }
        draw_custom_editor(tab);
        ImGui::EndChild();
    }
    begin_panel("Parameters##", ImVec2{width, 0.0f});
    m_parameter_panel.draw(tab);
    ImGui::EndChild();
    ImGui::EndGroup();
}

void Main_window::draw_custom_editor(Sound_tab& tab)
{
    switch (tab.get_synth().get_custom_editor()) {
        case erhe::bfxr::Custom_editor::morph:  m_morph_editor .draw(tab); break;
        case erhe::bfxr::Custom_editor::phrase: m_phrase_editor.draw(tab); break;
        case erhe::bfxr::Custom_editor::mix:    m_mix_editor   .draw(tab); break;
        default:                                                           break;
    }
}

void Main_window::draw_right_column(Sound_tab& tab, const float width)
{
    const float height          = ImGui::GetContentRegionAvail().y;
    const float waveform_height = std::min(12.5f * ImGui::GetFontSize(), 0.4f * height);
    ImGui::BeginGroup();
    begin_panel("Waveform##", ImVec2{width, waveform_height});
    m_waveform_panel.draw(tab);
    ImGui::EndChild();
    begin_fitting_panel("Volume##", width, 0.3f * height);
    m_volume_panel.draw(tab);
    ImGui::EndChild();
    begin_panel("Commands##", ImVec2{width, 0.0f});
    m_command_panel.draw();
    ImGui::EndChild();
    ImGui::EndGroup();
}

void Main_window::draw_status_line()
{
    if (!m_file_commands.get_status().empty()) {
        erhe::imgui::recorded_text(m_file_commands.get_status());
    }
}

} // namespace bfxr

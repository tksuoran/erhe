#include "command_panel.hpp"
#include "commands.hpp"
#include "shortcuts.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cfloat>
#include <cmath>

namespace bfxr {

namespace {

enum class Button_state { disabled, enabled };

// The texts of the page, and Stop on the tabs without a loop. The first button is "Play loop" on the others.
constexpr std::array<const char*, 8> c_labels{"Play", "Stop", "Save .bfxr", "Save .bcol", "Open Data", "Copy", "Paste", "Mix this sound"};

// Equal buttons in as many columns, up to two, as the longest text allows
class Button_grid
{
public:
    Button_grid()
    {
        const ImGuiStyle& style = ImGui::GetStyle();
        const float       width = ImGui::GetContentRegionAvail().x;
        float text_width = ImGui::CalcTextSize("Play loop").x;
        for (const char* const label : c_labels) {
            text_width = std::max(text_width, ImGui::CalcTextSize(label).x);
        }
        const float half_width = std::floor(0.5f * (width - style.ItemSpacing.x));
        m_column_count = (text_width + (2.0f * style.FramePadding.x)) <= half_width ? 2 : 1;
        m_button_width = (m_column_count == 2) ? half_width : -FLT_MIN; // that is all of the width
    }

    [[nodiscard]] auto draw_button(const char* const label, const char* const tooltip, const Button_state state) -> bool
    {
        if (m_column != 0) {
            ImGui::SameLine();
        }
        m_column = (m_column + 1) % m_column_count;
        ImGui::BeginDisabled(state == Button_state::disabled);
        const bool is_clicked = ImGui::Button(label, ImVec2{m_button_width, 0.0f});
        ImGui::EndDisabled();
        ImGui::SetItemTooltip("%s", tooltip);
        return is_clicked;
    }

private:
    int   m_column_count{1};
    int   m_column      {0};
    float m_button_width{0.0f};
};

[[nodiscard]] auto enabled_if(const bool condition) -> Button_state
{
    return condition ? Button_state::enabled : Button_state::disabled;
}

} // anonymous namespace

Command_panel::Command_panel(Commands& commands)
    : m_commands{commands}
{
}

void Command_panel::draw()
{
    const bool         is_loop   = m_commands.is_loop();
    const Button_state has_sound = enabled_if(m_commands.has_selected_sound());
    Button_grid grid;
    if (grid.draw_button(is_loop ? "Play loop" : c_labels[0], "Play the current sound", Button_state::enabled)) {
        m_commands.play();
    }
    if (grid.draw_button(c_labels[1], is_loop ? "Stop the looping preview." : "Stop the sound", enabled_if(m_commands.can_stop()))) {
        m_commands.stop();
    }
    if (grid.draw_button(c_labels[2], "Save the current sound as a .bfxr file. [" ERHE_BFXR_CTRL "S]", has_sound)) {
        m_commands.save_sound();
    }
    if (grid.draw_button(c_labels[3], "Save the collection of all sounds in all tabs as a .bcol file.", Button_state::enabled)) {
        m_commands.save_collection();
    }
    if (grid.draw_button(c_labels[4], "Load the current sound from a .bfxr/.bcol file on your computer. [" ERHE_BFXR_CTRL "O]", Button_state::enabled)) {
        m_commands.open_data();
    }
    if (grid.draw_button(c_labels[5], "Copy the current sound [" ERHE_BFXR_CTRL "C]", has_sound)) {
        m_commands.copy();
    }
    if (grid.draw_button(c_labels[6], "Paste the current sound [" ERHE_BFXR_CTRL "V]", Button_state::enabled)) {
        m_commands.paste();
    }
    if (m_commands.can_mix_sound() && grid.draw_button(c_labels[7], "Copy this sound into Mixr.", Button_state::enabled)) {
        m_commands.mix_sound();
    }
}

} // namespace bfxr

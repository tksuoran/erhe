#include "game/replay_window.hpp"

#include "game/ui_style.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <array>

namespace hextiles {

namespace {

constexpr float column_spacing = 16.0f;
constexpr float map_share      = 0.88f; // of the height, when the window is put below the map

}

Replay_window::Replay_window(
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Replay_control&              control
)
    : Imgui_window{imgui_renderer, imgui_windows, "Replay", "replay"}
    , m_control   {control}
{
    set_initial_placement("", 0.6f, 0.12f);
    set_show_in_menu(false);
    hide_window();
}

auto Replay_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_NoNavInputs;
}

auto Replay_window::is_available() const -> bool
{
    return m_control.is_open();
}

void Replay_window::start()
{
    set_show_in_menu(true);
    show_window();
}

void Replay_window::stop()
{
    set_show_in_menu(false);
    hide_window();
}

void Replay_window::on_begin()
{
    const char* const title = get_title().c_str();
    if ((ImGui::FindWindowByName(title) == nullptr) && (ImGui::FindWindowSettingsByID(ImHashStr(title)) == nullptr)) {
        m_wants_dock = true;
    }
}

void Replay_window::imgui()
{
    if (m_wants_dock) {
        m_wants_dock = false;
        ImGuiWindow* const map_window = ImGui::FindWindowByName("Map");
        if ((map_window != nullptr) && (map_window->DockNode != nullptr)) {
            ImGui::DockContextQueueDock(
                ImGui::GetCurrentContext(), map_window, map_window->DockNode, ImGui::GetCurrentWindow(), ImGuiDir_Down, map_share, false
            );
        }
    }
    const Player_view* const view = m_control.get_view();
    if (view == nullptr) {
        return;
    }
    status_imgui(*view);
    transport_imgui();
    speed_imgui();
    view_imgui(*view); // last, since it changes the view
}

void Replay_window::status_imgui(const Player_view& view)
{
    const std::size_t behind_count = m_control.get_end() - m_control.get_position();
    std::array<char, 96> text;
    if (m_control.is_finished() && (view.winner != no_player)) {
        *fmt::format_to_n(text.data(), text.size() - 1, "{} has won the game", view.players[view.winner].name).out = '\0';
        big_text(text.data(), good_color);
    } else if (!m_control.is_playing()) {
        big_text("Paused", waiting_color);
    } else if (behind_count == 0) {
        big_text("Live", good_color);
    } else {
        *fmt::format_to_n(text.data(), text.size() - 1, "Playing, {} behind", behind_count).out = '\0';
        big_text(text.data(), new_color);
    }
    const float text_y       = ImGui::GetItemRectMin().y + (0.25f * ImGui::GetFontSize()); // in the middle of the big text
    const auto  beside_title = [text_y]() -> void { ImGui::SetCursorScreenPos(ImVec2{ImGui::GetCursorScreenPos().x, text_y}); };
    ImGui::SameLine(340.0f);
    beside_title();
    ImGui::Text("Turn %d, round %d of %s", view.turn, view.round, view.players[view.current_player].name.c_str());
    ImGui::SameLine(0.0f, 2.0f * column_spacing);
    beside_title();
    ImGui::TextDisabled("Command %d of %d", static_cast<int>(m_control.get_position()), static_cast<int>(m_control.get_end()));
    if (view.turn <= view.parameters.protection_turn_count) {
        ImGui::SameLine(0.0f, 2.0f * column_spacing);
        beside_title();
        ImGui::TextDisabled("No attacks until turn %d", view.parameters.protection_turn_count + 1);
    }
    if (!m_control.get_error().empty()) {
        ImGui::TextColored(bad_color, "%s", m_control.get_error().c_str());
    }
}

void Replay_window::step_button(const char* const label, const char* const tooltip, const Replay_unit unit, const Search_direction direction)
{
    const bool is_possible = (direction == Search_direction::next)
        ? (m_control.get_position() < m_control.get_end())
        : (m_control.get_position() > 0);
    ImGui::BeginDisabled(!is_possible);
    if (ImGui::Button(label)) {
        m_control.step(unit, direction);
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", tooltip);
    ImGui::SameLine();
}

void Replay_window::transport_imgui()
{
    const ImVec2 play_size{ImGui::CalcTextSize("Pause").x + (4.0f * ImGui::GetStyle().FramePadding.x), 0.0f}; // the same for both labels

    step_button("< Turn",    "To the beginning of the turn, or of the one before it",  Replay_unit::turn,    Search_direction::previous);
    step_button("< Round",   "To the beginning of the round, or of the one before it", Replay_unit::round,   Search_direction::previous);
    step_button("< Command", "One command back",                                       Replay_unit::command, Search_direction::previous);
    ImGui::BeginDisabled(m_control.is_finished());
    if (ImGui::Button(m_control.is_playing() ? "Pause###play" : "Play###play", play_size)) {
        if (m_control.is_playing()) {
            m_control.pause();
        } else {
            m_control.play();
        }
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    step_button("Command >", "One command forward",               Replay_unit::command, Search_direction::next);
    step_button("Round >",   "To the beginning of the next round", Replay_unit::round,   Search_direction::next);
    step_button("Turn >",    "To the beginning of the next turn",  Replay_unit::turn,    Search_direction::next);
    ImGui::BeginDisabled(m_control.is_finished());
    if (ImGui::Button("Live")) {
        m_control.go_live();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("To what happens now");
}

void Replay_window::speed_imgui()
{
    ImGui::SameLine(0.0f, 2.0f * column_spacing);
    ImGui::SetNextItemWidth(140.0f);
    if (ImGui::BeginCombo("##speed", c_str(m_control.get_speed()))) {
        for (int i = 0; i < replay_speed_count; ++i) {
            const Replay_speed speed = static_cast<Replay_speed>(i);
            if (ImGui::Selectable(c_str(speed), speed == m_control.get_speed())) {
                m_control.set_speed(speed);
            }
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("Speed"); // ImGui tells the recorder no label of a combo
    }
    ImGui::SetItemTooltip("Commands shown in a second");
}

void Replay_window::view_imgui(const Player_view& view)
{
    constexpr const char* c_whole_map = "Whole map";
    std::array<char, 96>  label;
    const auto get_label = [&view, &label](const int player) -> const char* {
        if (player == no_player) {
            return c_whole_map;
        }
        *fmt::format_to_n(label.data(), label.size() - 1, "What {} sees", view.players[player].name).out = '\0';
        return label.data();
    };
    int selected_player = m_control.get_view_player();
    ImGui::SameLine(0.0f, column_spacing);
    ImGui::SetNextItemWidth(200.0f);
    if (ImGui::BeginCombo("##view", get_label(selected_player))) {
        for (int player = no_player; player < static_cast<int>(view.players.size()); ++player) {
            ImGui::PushID(player);
            if (ImGui::Selectable(get_label(player), player == selected_player)) {
                selected_player = player;
            }
            ImGui::PopID();
        }
        ImGui::EndCombo();
    } else {
        erhe::imgui::set_item_debug_label("View"); // ImGui tells the recorder no label of a combo
    }
    m_control.set_view_player(selected_player); // does nothing when it is the same
}

} // namespace hextiles

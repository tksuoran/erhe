#include "menu_window.hpp"

#include "map_window.hpp"
#include "tiles.hpp"
#include "game/game.hpp"
#include "map_editor/map_editor.hpp"
#include "ui_scale.hpp"

#include "erhe_file/damaged_file.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <imgui/imgui.h>

#include <algorithm>

namespace hextiles {

Menu_window::Menu_window(
    erhe::commands::Commands&          commands,
    erhe::imgui::Imgui_renderer&       imgui_renderer,
    erhe::imgui::Imgui_windows&        imgui_windows,
    erhe::window::Input_event_handler& input_event_handler,
    Map_window&                        map_window,
    Tiles&                             tiles,
    Tile_renderer&                     tile_renderer,
    Hextiles_settings&                 settings,
    const Sound_device                 sound_device,
    const Router_settings&             router_settings,
    const Run_kind                     run_kind
)
    : Imgui_window         {imgui_renderer, imgui_windows, "Menu", "menu"}
    , m_input_event_handler{input_event_handler}
    , m_tiles              {tiles}
    , m_tile_renderer      {tile_renderer}
    , m_map_window         {map_window}
    , m_map_editor         {commands, imgui_renderer, imgui_windows, m_map_window, *this, m_tile_renderer, m_tiles}
    , m_game               {commands, imgui_renderer, imgui_windows, m_map_editor, m_map_window, *this, m_tile_renderer, m_tiles, sound_device, router_settings, is_automated_run(run_kind) ? Settings_repair::none : Settings_repair::write_anew}
    , m_type_editor        {imgui_renderer, imgui_windows, *this, m_tile_renderer, m_tiles}
    , m_oracle_window      {imgui_renderer, imgui_windows, m_game, *this, m_tile_renderer, m_tiles}
    , m_settings_window    {imgui_renderer, imgui_windows, m_game, settings, m_tile_renderer}
    , m_manual             {run_kind}
    , m_help_window        {commands, imgui_renderer, imgui_windows, m_manual, m_tile_renderer}
{
    m_game.set_definitions_handler([this]() -> void { m_oracle_window.on_game_changed(); });
    show_window();
}

auto Menu_window::flags() -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_AlwaysAutoResize; // all buttons are seen, whatever size a layout file has
}

// In touch mode in the middle of the screen, where it has room for all its buttons; a finger does not move it
void Menu_window::on_begin()
{
    if (get_ui_mode() == Ui_mode::touch) {
        ImGui::SetNextWindowPos(ImGui::GetMainViewport()->GetCenter(), ImGuiCond_Always, ImVec2{0.5f, 0.5f});
    }
}

auto Menu_window::has_close_button() const -> bool
{
    return get_ui_mode() != Ui_mode::touch;
}

void Menu_window::show_menu()
{
    m_game         .request_leave();
    m_game         .hide_windows();
    m_map_editor   .hide_windows();
    m_map_window   .hide_window();
    m_type_editor  .hide_windows();
    m_oracle_window.hide_window();
    show_window();
}

void Menu_window::show_host_window()
{
    hide_window();
    m_game.get_host_window().open();
}

void Menu_window::show_join_window()
{
    hide_window();
    m_game.get_join_window().open();
}

void Menu_window::show_replays_window(const Recording_filter filter)
{
    hide_window();
    m_game.get_replays_window().open(filter);
}

void Menu_window::continue_recording(
    const std::filesystem::path& path,
    const std::optional<int>     port,
    const std::optional<int>     turn_limit_seconds,
    const std::optional<Host_access> access,
    const Start_policy           start_policy
)
{
    show_replays_window(Recording_filter::unfinished); // it stays when the game can not go on, with the reason
    m_game.request_continue(path, port, turn_limit_seconds, access, start_policy);
}

void Menu_window::show_battle_oracle()
{
    hide_window();
    m_oracle_window.open();
}

void Menu_window::show_battle_oracle(const Duel& duel)
{
    hide_window();
    m_oracle_window.open(duel);
}

void Menu_window::close_battle_oracle()
{
    m_oracle_window.hide_window();
    const Session* const session = m_game.get_session();
    if ((m_game.get_control().get_view() == nullptr) && ((session == nullptr) || (session->get_session_state() == Session_state::closed))) {
        show_window();
    }
}

auto Menu_window::get_game() -> Game&
{
    return m_game;
}

auto Menu_window::get_help_window() -> Help_window&
{
    return m_help_window;
}

auto Menu_window::get_manual() -> Manual&
{
    return m_manual;
}

auto Menu_window::get_settings_window() -> Settings_window&
{
    return m_settings_window;
}

auto Menu_window::get_oracle_window() -> Oracle_window&
{
    return m_oracle_window;
}

void Menu_window::file_notice_imgui()
{
    if (erhe::file::get_file_notice(m_file_notice)) {
        ImGui::PushTextWrapPos(scaled(400.0f));
        ImGui::TextUnformatted(m_file_notice.c_str());
        ImGui::PopTextWrapPos();
        if (ImGui::Button("Dismiss", ImVec2{std::max(scaled(130.0f), get_touch_item_size()), 0.0f})) {
            erhe::file::dismiss_file_notice();
        }
        ImGui::Separator();
    }
}

void Menu_window::imgui()
{
    // The labels have the wider padding of the touch style
    const float  width = (get_ui_mode() == Ui_mode::touch) ? std::max(scaled(200.0f), dp(200.0f)) : scaled(130.0f);
    const ImVec2 button_size{width, 0.0f};

    file_notice_imgui();

    if (ImGui::Button("Host Game", button_size)) {
        show_host_window();
    }
    if (ImGui::Button("Join Game", button_size)) {
        show_join_window();
    }
    if (ImGui::Button("Continue Game", button_size)) {
        show_replays_window(Recording_filter::unfinished);
    }
    ImGui::SetItemTooltip("Go on with a game that you hosted: each one is saved while it is played");
    if (ImGui::Button("Replays", button_size)) {
        show_replays_window(Recording_filter::all);
    }
    ImGui::SetItemTooltip("Watch a game that was recorded");
    if (ImGui::Button("Map Editor", button_size)) {
        hide_window();
        m_map_window.show_window();
        m_map_editor.show_windows();
    }
    if (ImGui::Button("Terrain Editor", button_size)) {
        hide_window();
        m_type_editor.terrain_editor_window                 .show_window();
        m_type_editor.terrain_group_editor_window           .show_window();
        m_type_editor.terrain_replacement_rule_editor_window.show_window();
    }
    if (ImGui::Button("Unit Editor", button_size)) {
        hide_window();
        m_type_editor.unit_editor_window.show_window();
    }
    if (ImGui::Button("Battle Oracle", button_size)) {
        show_battle_oracle();
    }
    if (ImGui::Button("Settings", button_size)) {
        m_settings_window.toggle_window_visibility();
    }
    ImGui::BeginDisabled(!m_manual.is_there());
    if (ImGui::Button("Manual", button_size)) {
        m_manual.open();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", m_manual.get_tooltip());
    if (ImGui::Button("Quit", button_size)) {
        m_input_event_handler.on_window_close_event(
            erhe::window::Input_event{
                .type         = erhe::window::Input_event_type::window_close_event,
                .timestamp_ns = 0, // TODO
                .u            = { .dummy = false }
            }
        ); // hacky(ish)?
    }
}

} // namespace hextiles

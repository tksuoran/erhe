#include "menu_window.hpp"

#include "how_to_play_window.hpp"
#include "map_window.hpp"
#include "page_parts.hpp"
#include "tiles.hpp"
#include "game/game.hpp"
#include "game/ui_style.hpp"
#include "map_editor/map_editor.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_file/damaged_file.hpp"
#include "erhe_imgui/imgui_windows.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <initializer_list>

namespace power_deluxe {

Menu_window::Menu_window(
    erhe::commands::Commands&          commands,
    erhe::imgui::Imgui_renderer&       imgui_renderer,
    erhe::imgui::Imgui_windows&        imgui_windows,
    erhe::window::Input_event_handler& input_event_handler,
    Map_window&                        map_window,
    Tiles&                             tiles,
    Tile_renderer&                     tile_renderer,
    Power_deluxe_settings&                 settings,
    const Sound_device                 sound_device,
    const Router_settings&             router_settings,
    Touch_ui&                          touch_ui,
    const Program_clock&               clock,
    const Run_kind                     run_kind
)
    : Page_window         {imgui_renderer, imgui_windows, "Menu", "menu"}
    , m_input_event_handler{input_event_handler}
    , m_touch_ui           {touch_ui}
    , m_tiles              {tiles}
    , m_tile_renderer      {tile_renderer}
    , m_map_window         {map_window}
    , m_map_editor         {commands, imgui_renderer, imgui_windows, m_map_window, *this, m_tile_renderer, m_tiles}
    , m_game               {commands, imgui_renderer, imgui_windows, m_map_editor, m_map_window, *this, m_tile_renderer, m_tiles, touch_ui, clock, sound_device, router_settings, is_automated_run(run_kind) ? Settings_repair::none : Settings_repair::write_anew}
    , m_type_editor        {imgui_renderer, imgui_windows, *this, m_tile_renderer, m_tiles}
    , m_oracle_window      {imgui_renderer, imgui_windows, m_game, *this, m_tile_renderer, m_tiles}
    , m_settings_window    {imgui_renderer, imgui_windows, m_game, settings, m_tile_renderer, map_window}
    , m_manual             {run_kind}
    , m_help_window        {commands, imgui_renderer, imgui_windows, m_manual, m_tile_renderer}
    , m_licenses_window    {imgui_renderer, imgui_windows}
{
    m_map_window.set_grid(m_game.get_view_settings().grid);
    m_game.set_definitions_handler([this]() -> void { m_oracle_window.on_game_changed(); });
    if (get_ui_mode() == Ui_mode::touch) {
        m_how_to_play_window = std::make_unique<How_to_play_window>(imgui_renderer, imgui_windows, tile_renderer, tiles);
        touch_ui.add_page(*m_how_to_play_window);
        touch_ui.add_page(m_licenses_window);
        for (Page_window* const page : std::initializer_list<Page_window*>{
            this, &m_settings_window, &m_game.get_host_window(), &m_game.get_join_window(), &m_game.get_replays_window(),
            &m_game.get_messages_window(), &m_game.get_units_window(), &m_game.get_cities_window()
        }) {
            touch_ui.add_page(*page);
        }
    }
    show_window();
}

Menu_window::~Menu_window() noexcept = default;

auto Menu_window::window_flags() const -> ImGuiWindowFlags
{
    return ImGuiWindowFlags_AlwaysAutoResize; // all buttons are seen, whatever size a layout file has
}

auto Menu_window::can_go_back() const -> bool
{
    return m_game.is_shown();
}

auto Menu_window::get_page_title() const -> const char*
{
    return m_game.is_shown() ? "Menu" : "Power Deluxe";
}

void Menu_window::go_back()
{
    const ImGuiContext& imgui_context = *ImGui::GetCurrentContext();
    if (imgui_context.OpenPopupStack.Size > 0) {
        m_game.answer_fuel_question(Fuel_answer::cancel); // which would open its popup again; nothing for the other popups
        ImGui::ClosePopupToLevel(imgui_context.OpenPopupStack.Size - 1, true);
        return;
    }
    Page_window* const page = m_touch_ui.get_page();
    if (page != nullptr) {
        page->go_back();
        return;
    }
    if (m_map_window.get_card().has_value()) {
        m_map_window.close_card();
        return;
    }
    m_game.cancel_waiting_order();
}

void Menu_window::show_menu()
{
    m_game         .request_leave();
    m_game         .hide_windows();
    m_map_editor   .hide_windows();
    m_map_window   .hide_window();
    m_type_editor  .hide_windows();
    m_oracle_window.hide_window();
    if (is_page()) { // each page that is open would be shown before this one
        m_settings_window.hide_window();
        m_how_to_play_window->hide_window();
        m_licenses_window.hide_window();
    }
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

auto Menu_window::get_licenses_window() -> Licenses_window&
{
    return m_licenses_window;
}

auto Menu_window::get_manual() -> Manual&
{
    return m_manual;
}

auto Menu_window::get_settings_window() -> Settings_window&
{
    return m_settings_window;
}

auto Menu_window::get_map_editor() -> Map_editor&
{
    return m_map_editor;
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
        if (push_button("Dismiss", ImVec2{std::max(scaled(130.0f), get_touch_item_size()), 0.0f})) {
            erhe::file::dismiss_file_notice();
        }
        ImGui::Separator();
    }
}

void Menu_window::quit_button(const ImVec2& button_size)
{
    if (push_button("Quit", button_size)) {
        m_input_event_handler.on_window_close_event(
            erhe::window::Input_event{
                .type         = erhe::window::Input_event_type::window_close_event,
                .timestamp_ns = 0, // TODO
                .u            = { .dummy = false }
            }
        ); // hacky(ish)?
    }
}

void Menu_window::manual_button(const ImVec2& button_size)
{
    ImGui::BeginDisabled(!m_manual.is_there());
    if (push_button("Manual", button_size)) {
        m_manual.open();
    }
    ImGui::EndDisabled();
    ImGui::SetItemTooltip("%s", m_manual.get_tooltip());
}

// The manual only where it can be opened: a button that can not be pressed tells a finger nothing
void Menu_window::help_buttons(const ImVec2& button_size)
{
    if (push_button("How to Play", button_size)) {
        m_how_to_play_window->show_window();
    }
    if (m_manual.is_there()) {
        manual_button(button_size);
    }
    licenses_button(button_size);
}

void Menu_window::licenses_button(const ImVec2& button_size)
{
    if (push_button("Open Source Licenses", button_size)) {
        m_licenses_window.show_window();
    }
}

void Menu_window::editor_buttons(const ImVec2& button_size)
{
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
}

namespace {

// Of the buttons of the Menu page: narrower than the body and in its middle
[[nodiscard]] auto begin_menu_column() -> ImVec2
{
    const float available = ImGui::GetContentRegionAvail().x;
    const float width     = std::min(available, dp(440.0f));
    ImGui::Indent(std::max(1.0f, 0.5f * (available - width)));
    return ImVec2{width, std::max(dp(56.0f), ImGui::GetFrameHeight())};
}

void end_menu_column(const float width)
{
    ImGui::Unindent(std::max(1.0f, 0.5f * (ImGui::GetContentRegionAvail().x - width)));
}

}

void Menu_window::menu_page_imgui()
{
    file_notice_imgui();
    const ImVec2 button_size = begin_menu_column();
    if (primary_button("Continue Game", button_size)) {
        show_replays_window(Recording_filter::unfinished);
    }
    if (push_button("Host Game", button_size)) {
        show_host_window();
    }
    if (push_button("Join Game", button_size)) {
        show_join_window();
    }
    if (push_button("Replays", button_size)) {
        show_replays_window(Recording_filter::all);
    }
    if (push_button("Settings", button_size)) {
        m_settings_window.show_window();
    }
    help_buttons(button_size);
    quit_button(button_size);
    end_menu_column(button_size.x);
}

void Menu_window::game_page_imgui()
{
    const ImVec2 button_size = begin_menu_column();
    if (push_button("Settings", button_size)) {
        m_settings_window.show_window();
    }
    help_buttons(button_size);
    m_game.leave_game_imgui(button_size);
    end_menu_column(button_size.x);
}

void Menu_window::content_imgui()
{
    if (is_page()) { // D8 of doc/plans/power_deluxe_android.md: no editors and no oracle
        if (m_game.is_shown()) {
            game_page_imgui();
        } else {
            menu_page_imgui();
        }
        return;
    }
    const ImVec2 button_size{scaled(130.0f), 0.0f};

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
    editor_buttons(button_size);
    if (ImGui::Button("Settings", button_size)) {
        m_settings_window.toggle_window_visibility();
    }
    manual_button(button_size);
    licenses_button(button_size);
    quit_button(button_size);
}

} // namespace power_deluxe

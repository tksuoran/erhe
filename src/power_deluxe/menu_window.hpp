#pragma once

#include "game/game.hpp"
#include "game/oracle_window.hpp"
#include "help_window.hpp"
#include "licenses_window.hpp"
#include "manual.hpp"
#include "map_editor/map_editor.hpp"
#include "page_window.hpp"
#include "settings_window.hpp"
#include "type_editors/type_editor.hpp"

#include <memory>
#include <string>

namespace erhe::commands { class Commands; }
namespace erhe::graphics { class Device; }
namespace erhe::imgui    { class Imgui_windows; }
namespace erhe::renderer { class Text_renderer; }
namespace erhe::window   { class Input_event_handler; }

namespace power_deluxe {

class Power_deluxe_settings;
class How_to_play_window;
class Tiles;
class Tile_renderer;
class Map_window;
class Program_clock;
class Touch_ui;

class Menu_window : public Page_window
{
public:
    Menu_window(
        erhe::commands::Commands&          commands,
        erhe::imgui::Imgui_renderer&       imgui_renderer,
        erhe::imgui::Imgui_windows&        imgui_windows,
        erhe::window::Input_event_handler& input_event_handler,
        Map_window&                        map_window,
        Tiles&                             tiles,
        Tile_renderer&                     tile_renderer,
        Power_deluxe_settings&                 settings,
        Sound_device                       sound_device,
        const Router_settings&             router_settings,
        Touch_ui&                          touch_ui,
        const Program_clock&               clock,
        Run_kind                           run_kind
    );
    ~Menu_window() noexcept override;

    // Implements Page_window
    void content_imgui() override;
    [[nodiscard]] auto window_flags() const -> ImGuiWindowFlags override;
    [[nodiscard]] auto can_go_back () const -> bool override; // to the game, when there is one
    [[nodiscard]] auto get_page_title() const -> const char* override;

    void file_notice_imgui(); // the oldest notice about a file, with a button; in the window that calls it
    void show_menu(); // leaves the game, if there is one
    void go_back(); // of Android, inside of a frame: closes the popup, the page or the card on top, and does nothing without one
    void show_host_window();
    void show_join_window();
    void continue_recording(const std::filesystem::path& path, std::optional<int> port, std::optional<int> turn_limit_seconds, std::optional<Host_access> access, Start_policy start_policy); // as the button of the replays window
    void show_replays_window(Recording_filter filter);
    void show_battle_oracle (); // the game goes on
    void show_battle_oracle (const Duel& duel);
    void close_battle_oracle(); // back to the menu when there is no game and no lobby

    [[nodiscard]] auto get_game         () -> Game&;
    [[nodiscard]] auto get_help_window  () -> Help_window&;
    [[nodiscard]] auto get_licenses_window() -> Licenses_window&;
    [[nodiscard]] auto get_manual       () -> Manual&;
    [[nodiscard]] auto get_map_editor() -> Map_editor&;
    [[nodiscard]] auto get_oracle_window() -> Oracle_window&;
    [[nodiscard]] auto get_settings_window() -> Settings_window&;

private:
    void game_page_imgui(); // the page during a game
    void menu_page_imgui(); // the page without a game
    void editor_buttons (const ImVec2& button_size); // and the oracle
    void quit_button    (const ImVec2& button_size);
    void manual_button  (const ImVec2& button_size);
    void licenses_button(const ImVec2& button_size);
    void help_buttons   (const ImVec2& button_size); // of a page

    erhe::window::Input_event_handler& m_input_event_handler;
    Touch_ui&                          m_touch_ui;
    Tiles&                             m_tiles;
    Tile_renderer&                     m_tile_renderer;
    Map_window&                        m_map_window;
    Map_editor                         m_map_editor;
    Game                               m_game;
    Type_editor                        m_type_editor;
    Oracle_window                      m_oracle_window;
    Settings_window                    m_settings_window;
    Manual                             m_manual;
    Help_window                        m_help_window;
    Licenses_window                    m_licenses_window;
    std::unique_ptr<How_to_play_window> m_how_to_play_window; // of the touch interface
    std::string                        m_file_notice;
};

} // namespace power_deluxe

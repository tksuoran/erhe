#pragma once

#include "coordinate.hpp"
#include "types.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include <cstddef>

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Dp_rectangle;
class Game;
class Game_window;
class Player_view;
class Reports_window;
class Selection_window;
class Tile_renderer;
class Touch_layout;
class Touch_ui;

enum class Touch_tab : unsigned int {
    unit = 0,
    city,
    reports,
    game
};

[[nodiscard]] auto c_str(Touch_tab tab) -> const char*;

// The side panel of a game in touch mode. Each region has a function of its own (doc/hextiles.md "Touch interface").
class Touch_panel : public erhe::imgui::Imgui_window
{
public:
    Touch_panel(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Game_window&                 game_window,
        Reports_window&              reports_window,
        Selection_window&            selection_window,
        const Touch_ui&              touch_ui
    );

    // Implements Imgui_window
    void imgui           () override;
    auto flags           () -> ImGuiWindowFlags override;
    void on_begin        () override;
    auto has_close_button() const -> bool override;
    [[nodiscard]] auto is_available() const -> bool override; // not while a page covers it

    void start          (); // shows the panel for a new game
    void show_tab       (Touch_tab tab);
    void show_selection (); // the player has pointed at a hex
    void on_change      (); // of the view or the selection: the Unit and the City tab follow it, the others stay

    [[nodiscard]] auto get_tab() const -> Touch_tab;

private:
    // What the info region of the Unit tab shows
    enum class Unit_info : unsigned int {
        condition = 0,
        load,
        more
    };

    void tabs_imgui      (const Touch_layout& layout);
    void unit_info_imgui (const Dp_rectangle& region);
    void next_unit_imgui (const Touch_layout& layout);
    void directions_imgui(const Touch_layout& layout);
    void commands_imgui  (const Touch_layout& layout);
    void city_info_imgui (const Dp_rectangle& region);
    void products_imgui  (const Dp_rectangle& region);
    void reports_imgui   (const Dp_rectangle& region);
    void game_imgui      (const Dp_rectangle& region);
    void end_turn_imgui  (const Dp_rectangle& region);

    void state_imgui     (); // why something did not happen, and how many units can still act
    void direction_button(const Dp_rectangle& region, direction_t direction);
    void skip_button     (const Dp_rectangle& region);
    void toggle_info     (Unit_info info);
    [[nodiscard]] auto can_command_unit() const -> bool;

    Game&             m_game;
    Game_window&      m_game_window;
    Reports_window&   m_reports_window;
    Selection_window& m_selection_window;
    const Touch_ui&   m_touch_ui;
    Touch_tab         m_tab       {Touch_tab::unit};
    Unit_info         m_unit_info {Unit_info::condition};
    unit_id_t         m_shown_unit{no_unit_id};
};

// The bar over the map: the way to the menu, the turn and the newest report
class Touch_bar : public erhe::imgui::Imgui_window
{
public:
    Touch_bar(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Tile_renderer&               tile_renderer,
        Touch_panel&                 panel,
        Touch_ui&                    touch_ui,
        erhe::imgui::Imgui_window&   menu
    );

    // Implements Imgui_window
    void imgui           () override;
    auto flags           () -> ImGuiWindowFlags override;
    void on_begin        () override;
    auto has_close_button() const -> bool override;
    [[nodiscard]] auto is_available() const -> bool override; // not while a page covers it

private:
    void menu_imgui(const Dp_rectangle& region);
    void turn_imgui(const Dp_rectangle& region, const Player_view& view);
    void news_imgui(const Touch_layout& layout);

    Game&                      m_game;
    Tile_renderer&             m_tile_renderer;
    Touch_panel&               m_panel;
    Touch_ui&                  m_touch_ui;
    erhe::imgui::Imgui_window& m_menu;
};

} // namespace hextiles

#pragma once

#include "coordinate.hpp"
#include "order_aim.hpp"
#include "types.hpp"
#include "unit_commands.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include <array>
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
class Unit_card;

enum class Button_look : unsigned int;

enum class Touch_tab : unsigned int {
    unit = 0,
    city,
    reports,
    game
};

[[nodiscard]] auto c_str(Touch_tab tab) -> const char*;

// What stands at one of the places around the directions
class Command_state
{
public:
    Unit_command command        {Unit_command::none};
    const char*  reason         {nullptr}; // why it is not possible now; nullptr when it is
    int          turns          {0};       // of a building; 0 is at once
};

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
    void end_turn       (); // as the Game window does: the question about idle cities belongs to this window
    void on_change      (); // of the view or the selection: the Unit and the City tab follow it, the others stay

    [[nodiscard]] auto get_tab       () const -> Touch_tab;
    [[nodiscard]] auto get_directions() const -> const std::array<Direction_state, direction_count>&; // of the last change
    [[nodiscard]] auto get_commands  () const -> const std::array<Command_state, touch_command_count>&;
    [[nodiscard]] auto get_card      () const -> const Unit_card&;
    [[nodiscard]] auto get_notice    () const -> const char*; // the first line of the notice of the Unit tab, or empty

private:
    void tabs_imgui      (const Touch_layout& layout);
    void unit_info_imgui (const Dp_rectangle& whole_region);
    void next_unit_imgui (const Touch_layout& layout);
    void directions_imgui(const Touch_layout& layout);
    void unit_image_imgui(const Dp_rectangle& region);
    void commands_imgui  (const Touch_layout& layout);
    void city_info_imgui (const Dp_rectangle& region);
    void products_imgui  (const Dp_rectangle& region);
    void reports_imgui   (const Dp_rectangle& region);
    void game_imgui      (const Dp_rectangle& region);

    // Above Prev and Next: the order that waits, or why something did not happen. Returns its height in dp, 0 without one.
    [[nodiscard]] auto notice_imgui(const Dp_rectangle& region) -> float;
    void direction_button(const Dp_rectangle& region, direction_t direction);
    void command_button  (const Dp_rectangle& region, const Command_state& state);
    void give_command    (Unit_command command);
    void load_command    ();
    [[nodiscard]] auto find_reason(Unit_command command) -> const char*;
    void update_orders   ();
    [[nodiscard]] auto get_refusal() const -> const char*; // why the selected unit gets no order now; nullptr when it can get one
    [[nodiscard]] auto can_command_unit() const -> bool;

    Game&             m_game;
    Game_window&      m_game_window;
    Reports_window&   m_reports_window;
    Selection_window& m_selection_window;
    const Touch_ui&   m_touch_ui;
    Touch_tab         m_tab       {Touch_tab::unit};
    unit_id_t         m_shown_unit{no_unit_id};
    bool              m_is_direction_hovered{false}; // in this frame
    bool              m_ends_turn{false}; // in the next frame of this window

    // Made by on_change()
    std::array<Direction_state, direction_count> m_directions;
    std::array<Command_state, touch_command_count> m_commands;
};

// The bar over the map: the way to the menu, the turn, the newest report and End Turn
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
    void turn_imgui(const Touch_layout& layout, const Player_view& view); // and the news, when there is room
    void news_imgui(const Touch_layout& layout, Dp_rectangle region);
    void end_turn_imgui(const Dp_rectangle& region);

    Game&                      m_game;
    Tile_renderer&             m_tile_renderer;
    Touch_panel&               m_panel;
    Touch_ui&                  m_touch_ui;
    erhe::imgui::Imgui_window& m_menu;
};

} // namespace hextiles

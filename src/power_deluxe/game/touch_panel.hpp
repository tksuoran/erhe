#pragma once

#include "game/direction_button.hpp"
#include "game/map_presenter.hpp"
#include "game/product_buttons.hpp"
#include "game/unit_card.hpp"
#include "coordinate.hpp"
#include "order_aim.hpp"
#include "types.hpp"
#include "unit_commands.hpp"
#include "touch_drag.hpp"
#include "erhe_window/gesture_recognizer.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include <array>
#include <cstddef>
#include <optional>

namespace erhe::imgui { class Imgui_windows; }

namespace power_deluxe {

class City_view;
class Game;
class Game_window;
class Map_window;
class Player_view;
enum class Search_direction : unsigned int;
class Product_state;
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

// What stands at one of the places around the directions
class Command_state
{
public:
    Unit_command command        {Unit_command::none};
    const char*  reason         {nullptr}; // why it is not possible now; nullptr when it is
    int          turns          {0};       // of a building; 0 is at once
    std::optional<terrain_tile_t> terrain_tile; // what the building makes of the hex
};

// What is in the hex of a direction button, as the player knows it
class Direction_hex
{
public:
    Tile_coordinate               position{0, 0};
    std::optional<terrain_tile_t> terrain_tile; // empty: not known
    std::optional<Hex_units>      units;
    bool                          has_enemy{false};
};

// Where the symbol of a button is: at the side that the button leads to
enum class Symbol_side : unsigned int {
    left = 0,
    right
};

// What stands in the notice over Prev and Next
class Notice
{
public:
    const char*   title     {""}; // empty: no notice
    const char*   detail    {""};
    const char*   hint      {""};
    const char*   extra     {""};
    const ImVec4* title_color{nullptr};
    const ImVec4* border    {nullptr};
    bool          has_cancel{false};
};

enum class Notice_press : unsigned int {
    none = 0,
    cancel
};

// The side panel of a game in touch mode. Each region has a function of its own (doc/power_deluxe.md "Touch interface").
class Touch_panel : public erhe::imgui::Imgui_window
{
public:
    Touch_panel(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Game_window&                 game_window,
        Map_window&                  map_window,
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

    [[nodiscard]] auto on_drag(erhe::window::Gesture_phase phase, glm::vec2 way_dp) -> bool;
    void start          (); // shows the panel for a new game
    void end            (); // the game is left: nothing of it stays on the buttons
    void show_tab       (Touch_tab tab);
    void show_selection (); // the player has pointed at a hex
    void begin_recap    (); // the Reports tab has it
    void end_recap      (); // back to the tab from before, unless the player has chosen another one
    void end_turn       (); // as the Game window does: the question about idle cities belongs to this window
    void end_turn_imgui (const Dp_rectangle& region); // the button, in Touch_end_turn
    void on_change      (); // of the view or the selection: the Unit and the City tab follow it, the others stay
    void cancel_waiting (); // the change of a product that waits for its second tap

    [[nodiscard]] auto get_tab       () const -> Touch_tab;
    [[nodiscard]] auto get_directions() const -> const std::array<Direction_state, direction_count>&; // of the last change
    [[nodiscard]] auto get_direction_position(direction_t direction) const -> Tile_coordinate; // next to the selected unit
    [[nodiscard]] auto get_direction_drawing(direction_t direction) const -> Direction_drawing; // what its button shows, but for a finger on it
    [[nodiscard]] auto get_commands  () const -> const std::array<Command_state, touch_command_count>&;
    [[nodiscard]] auto get_card      () const -> const Unit_card&;
    [[nodiscard]] auto get_notice    () const -> const char*; // the first line of the notice of the Unit or the City tab, or empty
    [[nodiscard]] auto get_city_view () const -> const City_view&;
    [[nodiscard]] auto get_product_question() const -> const Product_question&;

private:
    void turn_question_imgui();
    void panel_drag_imgui();
    void drag_imgui();
    void risk_question_imgui();
    [[nodiscard]] auto can_drag() const -> bool;
    [[nodiscard]] auto drag_product() const -> const Product_state*;
    void tabs_imgui      (const Touch_layout& layout);
    [[nodiscard]] auto get_info_padding() const -> float; // dp, above and below the content
    void unit_info_imgui (const Dp_rectangle& whole_region);
    void next_unit_imgui (const Touch_layout& layout);
    [[nodiscard]] auto next_imgui(const Dp_rectangle& previous, const Dp_rectangle& next) -> std::optional<Search_direction>; // the pressed one
    void select_next     (Search_direction direction); // the unit that can act or the city that makes nothing
    [[nodiscard]] auto choose_button(const char* label, const Dp_rectangle& region, Symbol_side side, bool is_possible, const char* icon) -> bool;
    void directions_imgui(const Touch_layout& layout);
    void unit_image_imgui(const Dp_rectangle& region); // a press centers the map on the unit
    void commands_imgui  (const Touch_layout& layout);
    // In touch_city.cpp
    void city_info_imgui  (const Dp_rectangle& region);
    void city_content_imgui(const City_view& city);
    void production_imgui (const City_view& city);
    void compact_production_imgui(const City_view& city);
    void products_imgui   (const Touch_layout& layout); // and Prev and Next
    void tap_product      (const Product_state& state);
    void tap_pause        (int turns);
    void open_rename      ();
    void rename_imgui     ();
    void reports_imgui   (const Dp_rectangle& region);
    void game_imgui      (const Dp_rectangle& region);

    // Above Prev and Next: what waits, or why something did not happen. Returns its height in dp, 0 without one.
    [[nodiscard]] auto notice_imgui(const Dp_rectangle& region, const Notice& notice, Notice_press& out_press) -> float;
    [[nodiscard]] auto unit_notice_imgui(const Dp_rectangle& region) -> float;
    [[nodiscard]] auto city_notice_imgui(const Dp_rectangle& region) -> float;
    void direction_button(const Dp_rectangle& region, direction_t direction);
    void command_button  (const Dp_rectangle& region, const Command_state& state);
    void give_command    (Unit_command command);
    void load_command    ();
    [[nodiscard]] auto find_reason(Unit_command command) -> const char*;
    void update_orders   ();
    void clear_orders    ();
    void update_direction_hexes();
    [[nodiscard]] auto get_refusal() const -> const char*; // why the selected unit gets no order now; nullptr when it can get one
    [[nodiscard]] auto can_command_unit() const -> bool;

    Game&             m_game;
    Game_window&      m_game_window;
    Map_window&       m_map_window;
    std::optional<Touch_drag> m_drag;
    bool m_panel_drag{false};
    bool m_open_risk{false};
    std::optional<direction_t> m_risky_direction;
    Reports_window&   m_reports_window;
    Selection_window& m_selection_window;
    const Touch_ui&   m_touch_ui;
    Touch_tab         m_tab       {Touch_tab::unit};
    std::optional<Touch_tab> m_tab_before_recap; // while it is shown
    unit_id_t         m_shown_unit{no_unit_id};
    unit_id_t         m_shown_city{no_unit_id}; // the same one when it is a city: a unit that captures keeps its id
    bool              m_is_direction_hovered{false}; // in this frame
    bool              m_ends_turn{false}; // in the next frame of this window
    Product_question  m_product_question;
    std::array<char, max_name_length + 1> m_city_name{}; // of the city that is renamed
    unit_id_t         m_renamed_city {no_unit_id};
    bool              m_opens_rename {false};

    // Made by on_change()
    std::array<Direction_state, direction_count> m_directions;
    std::array<Command_state, touch_command_count> m_commands;
    std::array<Direction_hex, direction_count> m_direction_hexes;
};

// The button over the map that opens the Menu
class Touch_menu : public erhe::imgui::Imgui_window
{
public:
    Touch_menu(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows, const Touch_ui& touch_ui, erhe::imgui::Imgui_window& menu);

    // Implements Imgui_window
    void imgui           () override;
    auto flags           () -> ImGuiWindowFlags override;
    void on_begin        () override;
    auto has_close_button() const -> bool override;
    [[nodiscard]] auto is_available() const -> bool override; // not while a page covers it

private:
    const Touch_ui&            m_touch_ui;
    erhe::imgui::Imgui_window& m_menu;
};

// End Turn over the map, beside the menu button
class Touch_end_turn : public erhe::imgui::Imgui_window
{
public:
    Touch_end_turn(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows, Touch_panel& panel, const Touch_ui& touch_ui);

    // Implements Imgui_window
    void imgui           () override;
    auto flags           () -> ImGuiWindowFlags override;
    void on_begin        () override;
    auto has_close_button() const -> bool override;
    [[nodiscard]] auto is_available() const -> bool override; // not while a page covers it

private:
    Touch_panel&    m_panel;
    const Touch_ui& m_touch_ui;
};

// Units and Cities, which open their pages: the row of the tabs goes on over the map
class Touch_lists : public erhe::imgui::Imgui_window
{
public:
    Touch_lists(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows, Game& game, const Touch_ui& touch_ui);

    // Implements Imgui_window
    void imgui           () override;
    auto flags           () -> ImGuiWindowFlags override;
    void on_begin        () override;
    auto has_close_button() const -> bool override;
    [[nodiscard]] auto is_available() const -> bool override; // not while a page covers it

private:
    Game&           m_game;
    const Touch_ui& m_touch_ui;
};

} // namespace power_deluxe

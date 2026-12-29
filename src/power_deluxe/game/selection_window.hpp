#pragma once

#include "game/city_view.hpp"
#include "game/unit_card.hpp"
#include "building.hpp"
#include "coordinate.hpp"
#include "game_rules.hpp"
#include "types.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include <array>
#include <vector>

namespace erhe::imgui { class Imgui_windows; }

namespace power_deluxe {

class Enemy_unit;
class Fuel_range;
class Map_view_source;
class Menu_window;
class Player_control;
class Player_view;
class Tile_renderer;
class Tiles;
class Unit;

// What the selected carrier can load now
class Load_choice
{
public:
    int            possible_count{0};
    unit_id_t      unit          {no_unit_id}; // one of the possible ones
    bool           has_options   {false};      // a unit that it carries is in reach
    Command_result refusal       {Command_result::ok}; // of the first one that is not possible
};

// The selected hex with its units, and the selected unit or city. Without a control it only shows.
class Selection_window : public erhe::imgui::Imgui_window
{
public:
    Selection_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Player_control&              control,
        Menu_window&                 menu_window,
        Tile_renderer&               tile_renderer,
        const Fuel_range&            fuel_range // of the map
    );

    void set_source(Map_view_source& source, Player_control* control); // the control is nullptr or the source itself

    // Implements Imgui_window
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;

    void on_change(); // of the view or the selection

    // For the touch interface, which has its own places for them (doc/power_deluxe.md "Touch interface")
    void unit_info_imgui  (); // the card of the selected unit, the units of its hex and the rest of its values
    void compact_unit_info_imgui(ImFont* icon_font); // the same without scrolling: one button goes through the units of the hex, one stops a move
    void load_choice_imgui(); // the units that the selected carrier can load
    void questions_imgui  (); // the popups
    void ask_disband      ();
    void draw_unit        (const Unit& unit, ImVec2 center, float height);
    [[nodiscard]] auto get_load_choice   () const -> Load_choice;
    [[nodiscard]] auto get_capture_result() const -> Command_result; // of the selected unit, as the other two
    [[nodiscard]] auto get_mode_result   () const -> Command_result;
    [[nodiscard]] auto get_build_result  (Building building) const -> Command_result;
    [[nodiscard]] auto get_card         () const -> const Unit_card&;
    [[nodiscard]] auto get_selected_city() const -> const Unit*; // nullptr when something else is selected
    [[nodiscard]] auto get_city_view    () const -> const City_view&; // of the City tab
    [[nodiscard]] auto get_tile_renderer() -> Tile_renderer&;

private:
    using Name_buffer = std::array<char, max_name_length + 1>;

    class Load_option
    {
    public:
        unit_id_t      unit  {no_unit_id};
        Command_result result{Command_result::ok};
    };

    void hex_imgui       (const Player_view& view, Tile_coordinate position);
    void stack_imgui     (const Player_view& view, Tile_coordinate position);
    void own_unit_row    (const Unit& unit);
    void city_imgui      (const Player_view& view, const Unit& city);
    void city_fields_imgui(const Player_view& view, const Unit& city);
    void city_condition_imgui(const Unit& city);
    void production_imgui(const Player_view& view, const Unit& city);
    void pause_imgui     (const Unit& city);
    void progress_imgui  (const Player_view& view, const Unit& city);
    void besieged_imgui  ();
    void unit_imgui      (const Player_view& view, const Unit& unit);
    void condition_imgui (const Unit& unit);
    void strength_imgui  (unit_t type);
    void fuel_imgui      (const Unit& unit);
    void cargo_imgui     (const Player_view& view, const Unit& unit);
    void cargo_space_imgui(const Player_view& view, const Unit& unit);

    // The unit or enemy of the card among those of its hex, cities of the own player left out
    class Stack_place
    {
    public:
        int       count{0};
        int       index{-1}; // -1: the card shows another one
        unit_id_t next {no_unit_id};
        bool      is_enemy{false};
    };

    // Of the unit card
    // Whether the card counts the units that can still act
    enum class Waiting_count : unsigned int { left_out = 0, shown };

    void update_card      ();
    void set_hex_card     (const Player_view& view, Tile_coordinate position, Unit_card& card) const;
    void set_own_card     (const Player_view& view, const Unit& unit, Waiting_count count, Unit_card& card) const;
    void set_enemy_card   (const Player_view& view, const Enemy_unit& enemy, Unit_card& card) const;
    void set_card_place   (const Player_view& view, Tile_coordinate position, Unit_card& card) const;
    void update_city_view ();
    void set_own_city_view(const Player_view& view, const Unit& city);
    void format_fields    (const Player_view& view, const Unit& city, Unit_card::Text& out_text) const; // rule R24
    void card_rows_imgui  (const Player_view& view, Tile_coordinate position);
    void own_card_row     (const Unit& unit);
    [[nodiscard]] auto find_stack_place() const -> Stack_place;
    void select_in_stack  (const Stack_place& stack);
    void unit_values_imgui(const Unit& unit); // those that the card does not have
    [[nodiscard]] auto find_shown_enemy(const Player_view& view, Tile_coordinate position) const -> const Enemy_unit*;

    // Only with a control
    void city_name_imgui (Player_control& control, const Unit& city);
    void orders_imgui    (Player_control& control, const Unit& unit);
    void move_to_imgui   (Player_control& control, const Unit& unit);
    void disband_imgui   (const Unit& unit);
    void odds_imgui      (const Player_control& control, const Unit& unit);
    void mode_imgui      (Player_control& control, const Unit& unit);
    void building_imgui  (Player_control& control, const Unit& unit);
    void disband_popup_imgui(Player_control& control, const Player_view& view);
    void capture_imgui   (Player_control& control, const Unit& unit);
    void load_imgui      (Player_control& control, const Player_view& view, const Unit& unit);

    [[nodiscard]] auto get_tiles() const -> const Tiles&; // of the game that is shown

    void update_city_name   (const Player_view& view, const Unit* city);
    void update_load_options(const Player_view& view, const Unit* carrier);

    Map_view_source* m_source;
    Player_control*  m_control; // nullptr: nothing can be commanded
    Menu_window&     m_menu_window;
    Tile_renderer&   m_tile_renderer;
    const Fuel_range& m_fuel_range;

    // Made by on_change()
    Unit_card                m_card;
    City_view                m_city_view;
    unit_id_t                m_shown_enemy{no_unit_id}; // of several in the selected hex
    Command_result           m_capture_result{Command_result::not_on_city_terrain};
    Command_result           m_mode_result   {Command_result::no_low_mode}; // of the change to the other mode
    bool                     m_is_besieged   {false}; // rule R23, of the selected city or of the city of the selected unit
    std::vector<Load_option> m_load_options;
    std::array<Command_result, building_count> m_build_results{}; // in the order of get_buildings()

    Name_buffer m_city_name         {};
    unit_id_t   m_named_city        {no_unit_id}; // whose name is in the buffer
    bool        m_is_name_edited    {false};
    Name_buffer m_captured_city_name{};

    unit_id_t m_disbanding_unit    {no_unit_id}; // whom the question is about
    bool      m_opens_disband_popup{false};
};

} // namespace power_deluxe

#pragma once

#include "building.hpp"
#include "coordinate.hpp"
#include "game_rules.hpp"
#include "types.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include <array>
#include <vector>

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Fuel_range;
class Map_view_source;
class Menu_window;
class Player_control;
class Player_view;
class Tile_renderer;
class Tiles;
class Unit;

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

    // For the touch interface, which has its own places for them (doc/hextiles.md "Touch interface")
    void unit_info_imgui  (); // the hex, its units and the selected one
    void load_orders_imgui(); // what the selected unit can load
    void more_orders_imgui(); // the orders without a place of their own
    void city_info_imgui  ();
    void products_imgui   ();
    void questions_imgui  (); // the popups
    [[nodiscard]] auto has_load_options () const -> bool;
    [[nodiscard]] auto get_selected_city() const -> const Unit*; // nullptr when something else is selected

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
    void progress_imgui  (const Player_view& view, const Unit& city);
    void besieged_imgui  ();
    void unit_imgui      (const Player_view& view, const Unit& unit);
    void condition_imgui (const Unit& unit);
    void strength_imgui  (const Unit& unit);
    void fuel_imgui      (const Unit& unit);
    void cargo_imgui     (const Player_view& view, const Unit& unit);
    void cargo_space_imgui(const Player_view& view, const Unit& unit);

    // Only with a control
    void city_name_imgui (Player_control& control, const Unit& city);
    void orders_imgui    (Player_control& control, const Unit& unit);
    void move_to_imgui   (Player_control& control, const Unit& unit);
    void disband_imgui   (const Unit& unit);
    void odds_imgui      (const Player_control& control, const Unit& unit);
    void mode_imgui      (Player_control& control, const Unit& unit);
    void fire_imgui      (Player_control& control, const Unit& unit); // only in touch mode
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
    Command_result           m_capture_result{Command_result::not_on_city_terrain};
    Command_result           m_fire_result   {Command_result::no_ranged_attack}; // of an armed shot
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

} // namespace hextiles

#pragma once

#include "coordinate.hpp"
#include "types.hpp"
#include "game_event.hpp"
#include "game_rules.hpp"
#include "game_setup.hpp"
#include "game_state.hpp"
#include "map.hpp"
#include "unit_tile_layer.hpp"
#include "vision.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_imgui/imgui_window.hpp"

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::imgui {
    class Imgui_windows;
}

namespace hextiles {

class Game;
class Map_window;
class Menu_window;
class Tile_renderer;
class Tiles;

// What the map window shows of the view of one player; the terrain it knows is in Game_state::known_terrain
class Map_view
{
public:
    Unit_tile_layer unit_tiles;
    unit_id_t       selected_unit{no_unit_id};
    std::vector<std::string> event_lines; // the last events the player may know, oldest first
};

class Move_unit_command final : public erhe::commands::Command
{
public:
    Move_unit_command(
        erhe::commands::Commands& commands,
        Game&                     game,
        const std::string_view    name,
        const direction_t         direction
    )
        : Command    {commands, name}
        , m_game     {game}
        , m_direction{direction}
    {
    }
    ~Move_unit_command() noexcept final {}

    auto try_call() -> bool override;

private:
    Game&       m_game;
    direction_t m_direction;
};

class Select_unit_command final : public erhe::commands::Command
{
public:
    Select_unit_command(
        erhe::commands::Commands& commands,
        Game&                     game,
        const std::string_view    name,
        const int                 direction
    )
        : Command    {commands, name}
        , m_game     {game}
        , m_direction{direction}
    {
    }
    ~Select_unit_command() noexcept final {}

    auto try_call() -> bool override;

private:
    Game& m_game;
    int   m_direction;
};

class Game : public erhe::imgui::Imgui_window
{
public:
    Game(
        erhe::commands::Commands&    commands,
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Map_window&                  map_window,
        Menu_window&                 menu_window,
        Tile_renderer&               tile_renderer,
        Tiles&                       tiles
    );

    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;

    // Public API
    [[nodiscard]] auto new_game(const Map& map, const Game_parameters& parameters, std::span<const std::string> player_names) -> Setup_result;

    // Commands
    auto move_unit           (direction_t direction) -> bool;
    auto select_unit         (int direction) -> bool;

private:
    void player_imgui();
    void city_imgui  (const Unit& city);
    void unit_imgui  (const Unit& unit);
    void cargo_imgui (const Unit& unit);
    void events_imgui();

    void end_round               ();
    void execute_command         (const Game_command& command);
    void add_event_lines         ();
    void show_current_player_view();
    void update_view             ();
    void update_selection_blink  ();
    void draw_selected_unit      ();
    void select_player_unit      (int direction);
    void set_production          (const Unit& city, unit_t type);

    [[nodiscard]] auto get_view         () -> Map_view&;
    [[nodiscard]] auto get_selected_unit() -> const Unit*;
    [[nodiscard]] auto describe         (const Game_event& event) const -> std::string;
    [[nodiscard]] auto get_unit_tile    (Tile_coordinate position, unit_id_t ignore = no_unit_id) const -> unit_tile_t;

    Map_window&    m_map_window;
    Menu_window&   m_menu_window;
    Tile_renderer& m_tile_renderer;
    Tiles&         m_tiles;

    // Commands
    Move_unit_command   m_move_unit_n_command;
    Move_unit_command   m_move_unit_ne_command;
    Move_unit_command   m_move_unit_se_command;
    Move_unit_command   m_move_unit_s_command;
    Move_unit_command   m_move_unit_sw_command;
    Move_unit_command   m_move_unit_nw_command;
    Select_unit_command m_select_previous_unit_command;
    Select_unit_command m_select_next_unit_command;

    Game_state               m_state;
    std::vector<Map_view>    m_views; // for each player
    std::vector<Game_event>  m_events;     // of the last command
    Player_vision            m_vision;     // of the current player
    Command_result           m_last_result        {Command_result::ok};
    bool                     m_show_selected_unit {true}; // blink phase of the selected unit
};

} // namespace hextiles

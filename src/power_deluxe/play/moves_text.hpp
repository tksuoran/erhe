#pragma once

#include "attack_odds.hpp"
#include "coordinate.hpp"
#include "game_event.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "route_planner.hpp"
#include "state_text.hpp"
#include "types.hpp"

#include <cstdint>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

class Agent_names;
class Player_control;
class Tiles;

constexpr int max_look_radius = 8;

// What one unit can do and where it could go, and what is around a hex: the texts of get_moves and look
// (doc/power_deluxe.md "Texts for agents")
class Moves_text
{
public:
    Moves_text(const Tiles& tiles, const Agent_names& names);

    // For an own unit or city. Outside the own turn it is what the unit could do if its next turn began now.
    [[nodiscard]] auto make(const Player_control& control, std::span<const City_site> sites, unit_id_t unit) -> std::string;

    // The center is on the map and the radius is 1 to max_look_radius
    [[nodiscard]] auto look(const Player_control& control, Tile_coordinate center, int radius) const -> std::string;

private:
    // A place to go to: hex is where goto leads, target what it is about
    class Destination
    {
    public:
        Tile_coordinate hex;
        Tile_coordinate target;
        uint64_t        weight{0}; // of Reach_map
    };

    void prepare_state(const Player_control& control); // m_state
    [[nodiscard]] auto check(const Game_command& command) -> Command_result;

    void write_city      (const Unit& city, std::string& out_text);
    void write_neighbors (const Player_control& control, const Unit& unit, std::string& out_text);
    void write_fire      (const Player_control& control, const Unit& unit, std::string& out_text);
    void write_terrain_fire(const Unit& unit, std::string& out_text) const;
    void write_cargo     (const Unit& unit, std::string& out_text);
    void write_capture   (const Unit& unit, std::string& out_text);
    void write_mode      (const Unit& unit, std::string& out_text);
    void write_buildings (const Unit& unit, std::string& out_text) const;
    void write_rest      (const Unit& unit, std::string& out_text);
    void write_sites     (std::span<const City_site> sites, const Unit& unit, std::string& out_text);
    void write_enemies   (const Unit& unit, std::string& out_text);
    void write_unexplored(const Unit& unit, std::string& out_text);

    [[nodiscard]] auto describe_hex     (Tile_coordinate position) const -> std::string; // "Plain1"
    [[nodiscard]] auto describe_threat  (const Unit& unit, Tile_coordinate position) const -> std::string;
    [[nodiscard]] auto describe_units   (Tile_coordinate position, int player) const -> std::string; // those of others than the player
    [[nodiscard]] auto describe_way     (const Unit& unit, Tile_coordinate hex) -> std::string; // "goto 14,5: 2 turns"
    [[nodiscard]] auto describe_worn_out(const Player_control& control, Tile_coordinate position) const -> std::string; // an enemy city without hit points, or empty
    [[nodiscard]] auto describe_attack  (const Attack_odds& odds) const -> std::string;
    [[nodiscard]] auto find_hex_next_to (Tile_coordinate target, Destination& out_destination) -> bool;
    [[nodiscard]] auto is_explored      (Tile_coordinate position) const -> bool;

    const Tiles&            m_tiles;
    const Agent_names&      m_names;
    Attack_odds_calculator  m_odds_calculator;
    Game_state              m_state;   // as the player knows it, on its own turn
    Game_state              m_scratch; // check() executes the command here
    std::vector<Game_event> m_events;
    int                     m_player{no_player};
    Route_planner           m_routes;  // of the unit
    Route                   m_route;   // scratch
};

} // namespace power_deluxe

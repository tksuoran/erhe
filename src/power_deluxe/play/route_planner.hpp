#pragma once

#include "coordinate.hpp"
#include "game_state.hpp"
#include "path_search.hpp"
#include "types.hpp"

#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace power_deluxe {

class Tiles;

// Where a unit with a fuel tank looks for fuel
enum class Refuel_place : unsigned int {
    own_city = 0,
    own_city_or_carrier
};

// What the rules R5 and R7 without chance make of a unit that follows a way
class Way_progress
{
public:
    int                            turns{1}; // 1 is this turn
    int                            fuel  {0}; // at the end, when the type has a tank
    std::optional<Tile_coordinate> dry_hex;   // where the tank is empty too early: an aircraft is lost there, a ship is stuck
    int                            move_points{0}; // at the end, unless dry_hex
    bool                           has_moved  {false}; // in the last turn
};

// Rule R5 for a unit that is not carried: its move points and its fuel, whatever the fuel comes to
void start_next_turn(const Tiles& tiles, const Game_state& state, Unit& unit);

[[nodiscard]] auto follow_way(const Tiles& tiles, const Game_state& state, const Unit& unit, std::span<const Tile_coordinate> path) -> Way_progress;

// The turns of follow_way()
[[nodiscard]] auto count_turns(const Tiles& tiles, const Game_state& state, const Unit& unit, std::span<const Tile_coordinate> path) -> int;

// A new unit that is nowhere in the state
[[nodiscard]] auto make_possible_unit(const Tiles& tiles, int player, unit_t type, Tile_coordinate location) -> Unit;

// Clears and fills out_places with the own cities, and the own carriers, that have room for the unit
void find_refuel_places(const Tiles& tiles, const Game_state& state, const Unit& unit, Refuel_place kind, std::vector<Tile_coordinate>& out_places);

// The way of a unit with a tank to fuel
class Way_back
{
public:
    Tile_coordinate place;               // of the own city or the carrier
    unit_id_t       carrier{no_unit_id}; // no_unit_id for a city
    int             steps  {0};          // also the fuel it takes: the step into a city is free, and beside a carrier one has to be left
};

// One way of one unit
class Route
{
public:
    Path_result                    result{Path_result::no_way};
    std::vector<Tile_coordinate>   path;       // the hexes after the location of the unit, the target last
    Way_progress                   progress;
    Way_damage                     damage;

    // Of a type with a tank
    std::optional<Way_back>        way_back;   // from the target, whatever the fuel is
    bool                           can_return{true}; // the unit arrives with the fuel for the way back
    std::optional<Tile_coordinate> return_hex; // unless can_return: the last hex of the way that is free and has a way back in reach
};

// What an own unit, or one that could be, finds on its ways by what the player knows (doc/power_deluxe.md "Ways"). It searches
// when it is asked, and keeps each search until the next start().
class Route_planner
{
public:
    explicit Route_planner(const Tiles& tiles);

    // For each unit, and again when anything has changed. The state is of a Known_state and has to stay until the next start().
    void start(const Game_state& state, const Unit& unit, Path_mode mode, Refuel_place refuel_place);

    // That of Reach_map; empty without a way
    [[nodiscard]] auto get_weight(Tile_coordinate target) -> std::optional<uint64_t>;

    // 0 where the unit is, empty without a way
    [[nodiscard]] auto get_turns(Tile_coordinate target) -> std::optional<int>;

    void get_path  (Tile_coordinate target, std::vector<Tile_coordinate>& out_path); // only with a way
    void find_route(Tile_coordinate target, Route& out_route);

    // To the nearest place with fuel and room for the unit, by steps; empty when none has a way
    [[nodiscard]] auto find_way_back(Tile_coordinate from) -> std::optional<Way_back>;

    // The steps of that way, which are the fuel that it needs
    [[nodiscard]] auto get_steps_back(Tile_coordinate from) -> std::optional<int>;

    // To the own city with the best way, or the fewest steps when the fuel is too little for that; false without a way
    [[nodiscard]] auto find_path_to_city(std::vector<Tile_coordinate>& out_path) -> bool;
    [[nodiscard]] auto find_path_home   (std::vector<Tile_coordinate>& out_path) -> bool; // to the nearest place of the Refuel_place of start()

private:
    [[nodiscard]] auto get_reach     () -> const Reach_map&;
    [[nodiscard]] auto get_return_map() -> const Return_map&;
    [[nodiscard]] auto get_city_map  () -> const Return_map&;
    [[nodiscard]] auto can_return_from(Tile_coordinate position, const Way_progress& progress) -> bool;

    const Tiles&      m_tiles;
    const Game_state* m_state{nullptr};
    Unit              m_unit;
    Path_mode         m_mode        {Path_mode::fewest_move_points};
    Refuel_place      m_refuel_place{Refuel_place::own_city};

    Reach_map  m_reach;
    Return_map m_return_map;
    Return_map m_city_map;   // when the return map is not for cities only
    bool       m_has_reach     {false};
    bool       m_has_return_map{false};
    bool       m_has_city_map  {false};

    std::vector<Tile_coordinate> m_path;   // scratch
    std::vector<Tile_coordinate> m_cities; // scratch
    std::vector<Tile_coordinate> m_places; // scratch
};

} // namespace power_deluxe

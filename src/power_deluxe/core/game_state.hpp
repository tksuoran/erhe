#pragma once

#include "city_names.hpp"
#include "coordinate.hpp"
#include "map.hpp"
#include "random.hpp"
#include "types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace power_deluxe {

class Mode_values;
class Tiles;

constexpr int initial_experience = 10; // of a new unit

// The choices made for a new game
class Game_parameters
{
public:
    uint64_t seed                 {1};
    int      coastal_city_count   {20};
    int      land_city_count      {30};
    int      minimum_city_distance{7};
    int      starting_city_count  {5}; // for each player
    int      protection_turn_count{4};
    int      starting_technology  {33};
    int      technology_factor    {10};
    int      production_factor    {10};
    int      max_turn_count       {0}; // rule R19: after this turn the cities decide; 0 is none, else more than protection_turn_count

    Enemy_health     enemy_health    {Enemy_health::hidden}; // rule R22
    Start_production start_production{Start_production::none};

    auto operator==(const Game_parameters& other) const -> bool = default;
};

// A city is also a unit
class Unit
{
public:
    unit_id_t       id                 {no_unit_id};
    int             player             {0};
    unit_t          type               {0};
    Tile_coordinate location           {0, 0};
    int             experience         {0};
    int             hit_points         {0};
    int             terrain_defense    {0};
    int             fuel               {0};
    int             move_points        {0};
    bool            moved              {false};      // or attacked, in this turn
    int             ammunition         {0};          // for ranged attacks; 0 also when the type needs none
    int             shots_fired        {0};          // ranged attacks in this turn
    unit_id_t       carrier            {no_unit_id};
    int             cargo_used         {0};          // carriers only
    int             loading_count      {0};          // carriers only, in this turn
    unit_t          production         {0};          // cities only
    int             production_progress{0};          // cities only
    int             pause_turns_left   {0};          // cities only: own turns that begin without production (rule R29)
    std::string     name               {};           // cities only
    Unit_mode       mode               {Unit_mode::normal};
    Building        building           {Building::none};
    int             build_turns_left   {0};          // own turns that have to begin until it is built

    auto operator==(const Unit& other) const -> bool = default;
};

// What decides at the turn limit (rule R19)
class Player_count
{
public:
    int cities{0};
    int units {0}; // without the cities

    auto operator==(const Player_count& other) const -> bool = default;
};

// Why the game is over
enum class Win_reason : unsigned int {
    none = 0, // it is not
    last_player,
    turn_limit
};

class Player
{
public:
    std::string name;
    int         technology{0};
    bool        eliminated{false};

    auto operator==(const Player& other) const -> bool = default;
};

// Terrain a player has seen and the names of the cities there, as they were when seen
class Known_terrain
{
public:
    void reset   (int width, int height);
    void learn   (Tile_coordinate position, terrain_tile_t terrain_tile);
    [[nodiscard]] auto is_known(Tile_coordinate position) const -> bool;

    auto operator==(const Known_terrain& other) const -> bool = default;

    Map               terrain;
    std::vector<bool> known;
    std::vector<City_name> city_names; // in the order of is_location_before()
};

// The full truth of one game. After setup only execute() changes it (game_rules.hpp).
class Game_state
{
public:
    [[nodiscard]] auto find_unit       (unit_id_t id) const -> const Unit*;
    [[nodiscard]] auto find_unit       (unit_id_t id) -> Unit*;
    [[nodiscard]] auto get_unit_count  (int player) const -> int; // cities included
    [[nodiscard]] auto get_player_count() const -> int;

    // The new unit has full hit points, fuel, terrain defense and move points. The player learns the terrain it sees.
    auto add_unit(const Tiles& tiles, int player, unit_t type, Tile_coordinate location) -> unit_id_t;

    // Removes the unit and the units it carries, also the cargo of these
    void remove_unit(unit_id_t id);

    auto operator==(const Game_state& other) const -> bool = default;

    Game_parameters     parameters;
    Map                 map;
    std::vector<Player> players;
    std::vector<Unit>   units;             // in the order of their ids
    std::vector<Known_terrain> known_terrain; // for each player, sized when its first unit appears
    unit_id_t           next_unit_id  {1};
    int                 turn          {1};
    int                 current_player{0};
    int                 winner        {no_player}; // the game is over when there is one
    Random              random;
    std::vector<City_name> city_names; // of all city places as they are now, in the order of is_location_before()
};

[[nodiscard]] auto is_city        (const Tiles& tiles, const Unit& unit) -> bool;
[[nodiscard]] auto is_idle_city   (const Tiles& tiles, const Unit& unit) -> bool; // it makes nothing and has no pause, so it waits for an order
[[nodiscard]] auto get_mode_values(const Tiles& tiles, const Unit& unit) -> Mode_values;

// For each player; clears and fills out_counts. Secret while the game runs: who has the most cities is for the players to guess.
void count_players(const Tiles& tiles, const Game_state& state, std::vector<Player_count>& out_counts);

// With the turn limit somebody else is still in the game
[[nodiscard]] auto get_win_reason(const Game_state& state) -> Win_reason;
[[nodiscard]] auto get_win_reason(int winner, int living_player_count) -> Win_reason;

// How many turns the game has until its limit, the given one included; 0 without a limit and after it
[[nodiscard]] auto get_turns_left(int max_turn_count, int turn) -> int;

// The player of the unit learns the terrain within the vision range of the unit; a carried unit sees nothing
void reveal_terrain(const Tiles& tiles, Game_state& state, const Unit& unit);

} // namespace power_deluxe

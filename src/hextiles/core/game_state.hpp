#pragma once

#include "coordinate.hpp"
#include "map.hpp"
#include "random.hpp"
#include "types.hpp"

#include <cstdint>
#include <string>
#include <vector>

namespace hextiles {

class Mode_values;
class Tiles;

constexpr int initial_experience = 10; // of a new unit

// The choices made for a new game
class Game_parameters
{
public:
    uint64_t seed                 {1};
    int      coastal_city_count   {30};
    int      land_city_count      {40};
    int      minimum_city_distance{7};
    int      starting_city_count  {5}; // for each player
    int      protection_turn_count{4};
    int      starting_technology  {33};
    int      technology_factor    {10};
    int      production_factor    {10};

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
    bool            moved              {false};      // or attacked, in this round
    int             ammunition         {0};          // for ranged attacks; 0 also when the type needs none
    int             shots_fired        {0};          // ranged attacks in this round
    unit_id_t       carrier            {no_unit_id};
    int             cargo_used         {0};          // carriers only
    int             loading_count      {0};          // carriers only, in this round
    unit_t          production         {0};          // cities only
    int             production_progress{0};          // cities only
    std::string     name               {};           // cities only
    Unit_mode       mode               {Unit_mode::normal};
    Building        building           {Building::none};
    int             build_rounds_left  {0};          // own rounds that have to begin until it is built

    auto operator==(const Unit& other) const -> bool = default;
};

class Player
{
public:
    std::string name;
    int         technology{0};
    bool        eliminated{false};

    auto operator==(const Player& other) const -> bool = default;
};

// Terrain a player has seen, as it was when seen
class Known_terrain
{
public:
    void reset   (int width, int height);
    void learn   (Tile_coordinate position, terrain_tile_t terrain_tile);
    [[nodiscard]] auto is_known(Tile_coordinate position) const -> bool;

    auto operator==(const Known_terrain& other) const -> bool = default;

    Map               terrain;
    std::vector<bool> known;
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
    int                 round         {1}; // in the turn of the current player
    int                 current_player{0};
    int                 winner        {no_player}; // the game is over when there is one
    Random              random;
};

[[nodiscard]] auto is_city        (const Tiles& tiles, const Unit& unit) -> bool;
[[nodiscard]] auto get_mode_values(const Tiles& tiles, const Unit& unit) -> Mode_values;

// The player of the unit learns the terrain within the vision range of the unit; a carried unit sees nothing
void reveal_terrain(const Tiles& tiles, Game_state& state, const Unit& unit);

} // namespace hextiles

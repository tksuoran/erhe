#pragma once

#include "battle_oracle.hpp"
#include "bot_settings.hpp"
#include "coordinate.hpp"
#include "types.hpp"

#include <map>
#include <tuple>
#include <vector>

namespace power_deluxe {

class Enemy_memory;
class Game_state;
class Region_map;
class Tiles;
class Unit;
struct Unit_type;

enum class Production_need : unsigned int {
    capturer = 0, // types that can take a city
    defender,     // types that strike from inside a city
    counter,      // any type
    land_counter, // any type of the land units
    army          // any type that builds no roads, fields or bridges, which come from the demands of the production plan
};

enum class Production_measure : unsigned int {
    per_production_time = 0,
    per_unit // at the unit limit, where places are what is missing
};

// Chooses what a city builds from single fights of new units by the battle oracle (doc/power_deluxe.md "Bot")
class Production_planner
{
public:
    Production_planner(const Tiles& tiles, const Bot_settings& settings);

    // Unit_none when no type serves the need. The state is that of a Known_state.
    [[nodiscard]] auto choose(
        const Game_state&   state,
        int                 player,
        const Unit&         city,
        const Enemy_memory& enemies,
        Region_map&         regions,
        Production_need     need,
        Production_measure  measure = Production_measure::per_production_time
    ) -> unit_t;

    // What a new unit is worth where it is, to compare units and not production times; start_unit_values() comes first
    void start_unit_values(const Game_state& state, int player, const Enemy_memory& enemies);
    [[nodiscard]] auto get_unit_value(const Game_state& state, int player, unit_t type, Tile_coordinate location, Region_map& regions) -> double;

private:
    // Expected production time lost in fights of two new units
    class Exchange
    {
    public:
        double destroyed      {0.0}; // of the enemy
        double lost           {0.0};
        double reply_destroyed{0.0}; // the part of these in the attack of the enemy
        double reply_lost     {0.0};
        double shot           {0.0}; // of the enemy, by the shots of a turn
    };

    // An enemy type to build against
    class Opponent
    {
    public:
        unit_t                       type   {0};
        terrain_t                    terrain{0}; // city terrain, or open land for every other
        double                       weight {0.0}; // production time of the enemies of the kind
        std::vector<Tile_coordinate> locations;    // empty while none was seen
    };

    void gather_opponents(const Game_state& state, int player, const Enemy_memory& enemies);
    void weigh_opponents (const Game_state& state, int player, unit_id_t chosen_city); // whose product is not counted

    [[nodiscard]] auto get_mode    (const Unit_type& type) const -> Unit_mode; // in which it fights
    [[nodiscard]] auto get_score   (const Game_state& state, int player, Tile_coordinate location, unit_t type, Region_map& regions) -> double; // as a counter
    [[nodiscard]] auto get_worth   (const Unit_type& type) const -> double;
    [[nodiscard]] auto get_bias    (const Unit_type& type) const -> double;    // of its kind, from the settings
    [[nodiscard]] auto get_loss    (const Duel_side_state& side, const Unit_type& type) const -> double;
    [[nodiscard]] auto get_exchange(unit_t type, unit_t enemy_type, terrain_t enemy_terrain, Production_need need) -> const Exchange&;
    [[nodiscard]] auto get_return  (unit_t type, const Opponent& opponent, Production_need need) -> double;
    [[nodiscard]] auto get_fire_return(const Unit_type& type, const Exchange& exchange) const -> double;
    [[nodiscard]] auto get_reach   (const Game_state& state, int player, Tile_coordinate location, const Unit_type& type, const Opponent& opponent, Region_map& regions) const -> double;

    const Tiles&  m_tiles;
    Bot_settings  m_settings;
    Battle_oracle m_oracle;

    std::map<std::tuple<unit_t, unit_t, terrain_t, Production_need>, Exchange> m_exchanges; // of the game

    // Scratch
    Duel_prediction       m_prediction;
    std::vector<Opponent> m_opponents;
    std::map<unit_t, int> m_other_products; // by the cities other than the one that chooses
};

// Land units that take cities, as opposed to ships and aircraft
[[nodiscard]] auto is_capturer(const Unit_type& unit_type) -> bool;

// A capturer that the bot plans with; with Gun_use_policy::kept_back no siege gun
[[nodiscard]] auto is_bot_capturer(const Unit_type& unit_type, Gun_use_policy gun_use) -> bool;

// Dives, as opposed to the types that hide on land
[[nodiscard]] auto is_submarine(const Unit_type& unit_type) -> bool;

// Strikes from inside a city, and is no city itself
[[nodiscard]] auto is_city_defender(const Unit_type& unit_type) -> bool;

} // namespace power_deluxe

#pragma once

// Shared by the sources of the rules (game_rules, movement, cargo, combat); not for callers of execute()

#include "coordinate.hpp"
#include "game_event.hpp"
#include "game_rules.hpp"
#include "types.hpp"

#include <vector>

namespace power_deluxe {

class Game_state;
class Map;
class Tiles;
class Unit;
struct Terrain_type;
struct Unit_type;

constexpr int own_city_stack_limit = 8; // the city and 7 units
static_assert(own_city_stack_limit <= max_stack_size);

// Whether the event of an attack tells who took part and every strike
enum class Battle_detail : unsigned int {
    none = 0, // for the battle oracle, which looks at the units only
    strikes
};

class Rule_context
{
public:
    const Tiles&             tiles;
    Game_state&              state;
    std::vector<Game_event>& events;
    Battle_detail            battle_detail{Battle_detail::strikes};
};

[[nodiscard]] auto check_own_unit (const Unit* unit, int player) -> Command_result;
[[nodiscard]] auto is_neighbor    (const Map& map, Tile_coordinate from, Tile_coordinate to) -> bool;
[[nodiscard]] auto is_aircraft    (const Unit_type& unit_type) -> bool;
[[nodiscard]] auto is_city_terrain(const Tiles& tiles, const Map& map, Tile_coordinate position) -> bool;
[[nodiscard]] auto count_hex_units(const Game_state& state, Tile_coordinate position) -> int; // without carried units
[[nodiscard]] auto find_city_unit (const Tiles& tiles, const Game_state& state, Tile_coordinate position) -> const Unit*;
[[nodiscard]] auto has_own_city   (const Tiles& tiles, const Game_state& state, int player, Tile_coordinate position) -> bool;

// Rule R23: an enemy ground or sea unit stands next to the hex, so nothing in the city of the player there is repaired
[[nodiscard]] auto is_besieged(const Tiles& tiles, const Game_state& state, int player, Tile_coordinate position) -> bool;

// Rule R16: the unit can be low on the terrain
[[nodiscard]] auto can_be_low(const Unit_type& unit_type, const Terrain_type& terrain) -> bool;

// The mode of a unit in the given mode after it came to the terrain
[[nodiscard]] auto get_mode_on(const Unit_type& unit_type, const Terrain_type& terrain, Unit_mode mode) -> Unit_mode;

// Move points above the most that the mode allows are lost; nothing gives them back in the turn
void set_mode(const Tiles& tiles, Unit& unit, Unit_mode mode);

// An event about the unit as it is now; the caller fills in the rest
auto add_unit_event(Rule_context& context, Event_type type, const Unit& unit) -> Game_event&;

// Removes the unit and its cargo, with an event for each
void destroy_unit(Rule_context& context, unit_id_t id, Event_cause cause, int opponent);

// A city without hit points stands as long as another unit of its owner is in the hex (rule R9)
[[nodiscard]] auto find_undefended_city(const Tiles& tiles, const Game_state& state, Tile_coordinate position) -> const Unit*;

// For a hex that a unit left
void destroy_undefended_city(Rule_context& context, Tile_coordinate position);

} // namespace power_deluxe

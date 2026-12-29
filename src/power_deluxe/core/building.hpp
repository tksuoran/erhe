#pragma once

#include "coordinate.hpp"
#include "game_event.hpp"
#include "game_rules.hpp"
#include "types.hpp"

#include <array>
#include <cstdint>
#include <optional>

namespace power_deluxe {

class Game_state;
class Map;
class Rule_context;
class Tiles;
class Unit;
struct Terrain_type;
struct Unit_type;

// Rule R17 for one Building
class Building_info
{
public:
    Building    building    {Building::none};
    const char* name        {""};
    uint32_t    unit_flag   {0}; // a bit of Unit_flags
    uint32_t    terrain_flag{0}; // a bit of Terrain_flags
    terrain_t   terrain     {0}; // a bridge is this one or another direction of it
    int         turns       {0}; // 0 is at once
    int         rough_turns{0}; // where no fortress can be placed
};

constexpr int building_count = 6; // without none

[[nodiscard]] auto get_buildings    () -> const std::array<Building_info, building_count>&; // in the order of Building
[[nodiscard]] auto get_building_info(Building building) -> const Building_info&;            // not for none
[[nodiscard]] auto can_build        (const Unit_type& unit_type, Building building) -> bool;
[[nodiscard]] auto get_build_turns (const Unit_type& unit_type, Building building, const Terrain_type& terrain) -> int;

// Rule R25: what a demolition leaves of the terrain; empty where there is nothing to demolish
[[nodiscard]] auto find_demolished_terrain(const Tiles& tiles, terrain_t terrain) -> std::optional<terrain_t>;

// The terrain that the building would have in the hex now; empty for a bridge without an end
[[nodiscard]] auto find_building_terrain(const Tiles& tiles, const Map& map, Tile_coordinate position, Building building) -> std::optional<terrain_t>;

// Whether the own unit can begin to build in its hex, or demolish in the target, its hex or a neighbor (rule R25)
[[nodiscard]] auto check_build(const Tiles& tiles, const Game_state& state, const Unit& unit, Building building, std::optional<Tile_coordinate> target = std::nullopt) -> Command_result;

// Rule R25: ok when the unit can demolish its hex or a neighbor hex now; otherwise the reason for its own hex
[[nodiscard]] auto check_demolition_near(const Tiles& tiles, const Game_state& state, const Unit& unit) -> Command_result;

[[nodiscard]] auto execute_command(Rule_context& context, int player, const Build_command& command) -> Command_result;

// At the start of an own turn: one turn less, and after the last one the terrain is there or the owner is told why not
void advance_building(Rule_context& context, unit_id_t id);

// Puts the terrain into the hex, with a shape that fits (place_terrain()). Units there come up where it does not hide them, and
// every player who sees a changed hex now learns it.
void change_terrain(Rule_context& context, Tile_coordinate position, terrain_t terrain);

// The unit does something else now; nothing happens to one that does not build
void end_building(Rule_context& context, Unit& unit, Event_cause cause);

} // namespace power_deluxe

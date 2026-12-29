#include "building.hpp"

#include "game_state.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"
#include "vision.hpp"

#include <algorithm>
#include <cstddef>

namespace power_deluxe {

namespace {

constexpr std::array<Building_info, building_count> c_buildings{{
    {
        .building     = Building::plain,
        .name         = "plain",
        .unit_flag    = 1u << Unit_flags::bit_can_build_plain,
        .terrain_flag = 1u << Terrain_flags::bit_can_place_plain,
        .terrain      = Terrain_default
    },
    {
        .building     = Building::road,
        .name         = "road",
        .unit_flag    = 1u << Unit_flags::bit_can_build_road,
        .terrain_flag = 1u << Terrain_flags::bit_can_place_plain, // no terrain has bit_can_place_road
        .terrain      = Terrain_road
    },
    {
        .building     = Building::field,
        .name         = "field",
        .unit_flag    = 1u << Unit_flags::bit_can_build_field,
        .terrain_flag = 1u << Terrain_flags::bit_can_place_field,
        .terrain      = Terrain_field,
        .turns        = 1,
        .rough_turns = 3
    },
    {
        .building     = Building::fortress,
        .name         = "fortress",
        .unit_flag    = 1u << Unit_flags::bit_can_build_fortress,
        .terrain_flag = 1u << Terrain_flags::bit_can_place_fortress,
        .terrain      = Terrain_fortress,
        .turns        = 2,
        .rough_turns = 2
    },
    {
        .building     = Building::bridge,
        .name         = "bridge",
        .unit_flag    = 1u << Unit_flags::bit_can_build_bridge,
        .terrain_flag = 1u << Terrain_flags::bit_can_place_bridge,
        .terrain      = Terrain_bridges[0],
        .turns        = 3,
        .rough_turns = 3
    },
    {
        .building     = Building::demolition,
        .name         = "demolition",
        .unit_flag    = 1u << Unit_flags::bit_can_build_bridge
    }
}};

constexpr int engineer_fortress_turns = 1; // rule R25

// Variants and shapes of a terrain have the same values
[[nodiscard]] auto plays_the_same(const Terrain_type& lhs, const Terrain_type& rhs) -> bool
{
    return
        (lhs.move_type_allow_mask == rhs.move_type_allow_mask) &&
        (lhs.move_type_level_mask == rhs.move_type_level_mask) &&
        (lhs.move_cost            == rhs.move_cost) &&
        (lhs.threat               == rhs.threat) &&
        (lhs.defence_bonus        == rhs.defence_bonus) &&
        (lhs.city_size            == rhs.city_size) &&
        (lhs.flags                == rhs.flags);
}

// Without what the unit is doing now
[[nodiscard]] auto check_place(const Tiles& tiles, const Game_state& state, const Building building, const Tile_coordinate site) -> Command_result
{
    const Building_info& info    = get_building_info(building);
    const Terrain_type&  terrain = get_terrain_type_at(tiles, state.map, site);
    if (building == Building::demolition) {
        if (is_city_terrain(tiles, state.map, site) || !find_demolished_terrain(tiles, tiles.get_terrain_from_tile(state.map.get_terrain_tile(site))).has_value()) {
            return Command_result::can_not_build_here;
        }
    } else {
        if (plays_the_same(terrain, tiles.get_terrain_type(info.terrain))) {
            return Command_result::already_built;
        }
        if ((terrain.flags & info.terrain_flag) == 0u) {
            return Command_result::can_not_build_here;
        }
    }
    const std::optional<terrain_t> result = find_building_terrain(tiles, state.map, site, building);
    if (!result.has_value()) {
        return Command_result::no_bridge_end;
    }
    // Enemies count too: a demolition that would leave them where they can not be is refused
    const uint32_t allow_mask   = tiles.get_terrain_type(result.value()).move_type_allow_mask;
    const bool     can_all_stay = std::all_of(
        state.units.begin(),
        state.units.end(),
        [&tiles, site, allow_mask](const Unit& other) -> bool {
            return (other.location != site) || (other.carrier != no_unit_id) || ((tiles.get_unit_type(other.type).move_type_bits & allow_mask) != 0u);
        }
    );
    return can_all_stay ? Command_result::ok : Command_result::unit_could_not_stay;
}

[[nodiscard]] auto get_end_cause(const Command_result result) -> Event_cause
{
    switch (result) {
        case Command_result::no_bridge_end:       return Event_cause::no_bridge_end;
        case Command_result::unit_could_not_stay: return Event_cause::unit_could_not_stay;
        default:                                  return Event_cause::terrain;
    }
}

// Only the owner learns who builds what
void add_building_event(Rule_context& context, const Event_type type, const Unit& unit, const Event_cause cause)
{
    Game_event& event = add_unit_event(context, type, unit);
    event.cause   = cause;
    event.amount  = static_cast<int>(unit.building);
    event.seen_by = 1u << static_cast<uint32_t>(unit.player);
}

// Every player who sees the hex now learns its terrain
void show_terrain(const Tiles& tiles, Game_state& state, const Tile_coordinate position)
{
    const uint32_t witnesses = get_hex_witness_mask(tiles, state, position);
    for (std::size_t player = 0; player < state.players.size(); ++player) {
        // The state that one player knows has nothing of what the others know (Known_state)
        const bool has_knowledge = !state.known_terrain[player].known.empty();
        if (has_knowledge && ((witnesses & (1u << player)) != 0u)) {
            state.known_terrain[player].learn(position, state.map.get_terrain_tile(position));
        }
    }
}

}

void change_terrain(Rule_context& context, const Tile_coordinate position, const terrain_t terrain)
{
    const Tiles& tiles = context.tiles;
    Game_state&  state = context.state;
    const Placed_hexes changed = place_terrain(tiles, state.map, position, terrain);
    for (Unit& unit : state.units) {
        if ((unit.location != position) || (unit.carrier != no_unit_id)) {
            continue;
        }
        const Unit_mode mode = get_mode_on(tiles.get_unit_type(unit.type), tiles.get_terrain_type(terrain), unit.mode);
        if (mode != unit.mode) {
            set_mode(tiles, unit, mode);
            reveal_terrain(tiles, state, unit);
        }
    }
    for (const Tile_coordinate hex : changed) {
        show_terrain(tiles, state, hex);
    }
}

auto get_buildings() -> const std::array<Building_info, building_count>&
{
    return c_buildings;
}

auto get_building_info(const Building building) -> const Building_info&
{
    return c_buildings.at(static_cast<std::size_t>(building) - 1);
}

auto can_build(const Unit_type& unit_type, const Building building) -> bool
{
    return (unit_type.flags & get_building_info(building).unit_flag) != 0u;
}

auto get_build_turns(const Unit_type& unit_type, const Building building, const Terrain_type& terrain) -> int
{
    const Building_info& info = get_building_info(building);
    if ((building == Building::fortress) && can_build(unit_type, Building::bridge)) {
        return engineer_fortress_turns;
    }
    return ((terrain.flags & (1u << Terrain_flags::bit_can_place_fortress)) != 0u) ? info.turns : info.rough_turns;
}

auto find_demolished_terrain(const Tiles& tiles, const terrain_t terrain) -> std::optional<terrain_t>
{
    const Terrain_type& type = tiles.get_terrain_type(terrain);
    if (plays_the_same(type, tiles.get_terrain_type(Terrain_fortress))) {
        return Terrain_default; // its damaged version is itself, so that shots do not harm it
    }
    return ((type.strength > 0) && (type.damaged_version != terrain)) ? std::optional<terrain_t>{type.damaged_version} : std::nullopt;
}

auto find_building_terrain(const Tiles& tiles, const Map& map, const Tile_coordinate position, const Building building) -> std::optional<terrain_t>
{
    if (building == Building::demolition) {
        return find_demolished_terrain(tiles, tiles.get_terrain_from_tile(map.get_terrain_tile(position)));
    }
    if (building != Building::bridge) {
        return get_building_info(building).terrain;
    }
    const auto is_end = [&tiles, &map, position](const direction_t direction) -> bool {
        return (get_terrain_type_at(tiles, map, map.neighbor(position, direction)).flags & (1u << Terrain_flags::bit_connects_to_bridge)) != 0u;
    };
    // One that connects two ends is better than the first one with an end
    constexpr direction_t half_turn = direction_count / 2;
    for (direction_t direction = direction_first; direction < half_turn; ++direction) {
        if (is_end(direction) && is_end(direction + half_turn)) {
            return Terrain_bridges[direction];
        }
    }
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        if (is_end(direction)) {
            return Terrain_bridges[direction];
        }
    }
    return std::nullopt;
}

auto check_build(const Tiles& tiles, const Game_state& state, const Unit& unit, const Building building, const std::optional<Tile_coordinate> target) -> Command_result
{
    if ((building == Building::none) || !can_build(tiles.get_unit_type(unit.type), building)) {
        return Command_result::unit_can_not_build;
    }
    if (unit.carrier != no_unit_id) {
        return Command_result::unit_is_carried;
    }
    const Tile_coordinate site = target.value_or(unit.location);
    if (site != unit.location) {
        if (building != Building::demolition) {
            return Command_result::not_own_hex;
        }
        if (!state.map.contains(site)) {
            return Command_result::target_not_on_map;
        }
        if (!is_neighbor(state.map, unit.location, site)) {
            return Command_result::target_not_neighbor;
        }
    }
    const Command_result place_check = check_place(tiles, state, building, site);
    if (place_check != Command_result::ok) {
        return place_check;
    }
    return (unit.building == building) ? Command_result::already_building : Command_result::ok;
}

auto execute_command(Rule_context& context, const int player, const Build_command& command) -> Command_result
{
    const Tiles&         tiles      = context.tiles;
    Game_state&          state      = context.state;
    Unit*                unit       = state.find_unit(command.unit);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    const Command_result build_check = check_build(tiles, state, *unit, command.building, command.target);
    if (build_check != Command_result::ok) {
        return build_check;
    }
    end_building(context, *unit, Event_cause::new_order);
    const Tile_coordinate site  = command.target.value_or(unit->location);
    const int             turns = get_build_turns(tiles.get_unit_type(unit->type), command.building, get_terrain_type_at(tiles, state.map, site));
    if (turns > 0) {
        unit->building          = command.building;
        unit->build_turns_left = turns;
    } else {
        change_terrain(context, site, find_building_terrain(tiles, state.map, site, command.building).value());
    }
    return Command_result::ok;
}

auto check_demolition_near(const Tiles& tiles, const Game_state& state, const Unit& unit) -> Command_result
{
    const Command_result own_hex = check_build(tiles, state, unit, Building::demolition);
    if ((own_hex == Command_result::ok) || (own_hex == Command_result::unit_can_not_build) || (own_hex == Command_result::unit_is_carried)) {
        return own_hex;
    }
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate neighbor = state.map.neighbor(unit.location, direction);
        if (state.map.contains(neighbor) && (check_build(tiles, state, unit, Building::demolition, neighbor) == Command_result::ok)) {
            return Command_result::ok;
        }
    }
    return own_hex;
}

void advance_building(Rule_context& context, const unit_id_t id)
{
    Unit& unit = *context.state.find_unit(id);
    if (unit.building == Building::none) {
        return;
    }
    --unit.build_turns_left;
    if (unit.build_turns_left > 0) {
        return;
    }
    const Command_result result = check_place(context.tiles, context.state, unit.building, unit.location);
    if (result != Command_result::ok) {
        end_building(context, unit, get_end_cause(result));
        return;
    }
    change_terrain(context, unit.location, find_building_terrain(context.tiles, context.state.map, unit.location, unit.building).value());
    add_building_event(context, Event_type::building_finished, unit, Event_cause::none);
    unit.building = Building::none;
}

void end_building(Rule_context& context, Unit& unit, const Event_cause cause)
{
    if (unit.building == Building::none) {
        return;
    }
    add_building_event(context, Event_type::building_ended, unit, cause);
    unit.building          = Building::none;
    unit.build_turns_left = 0;
}

} // namespace power_deluxe

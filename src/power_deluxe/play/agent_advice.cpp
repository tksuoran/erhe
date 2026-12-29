#include "agent_advice.hpp"

#include "agent_format.hpp"
#include "combat.hpp"
#include "game_state.hpp"
#include "movement.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"
#include "unit_orders.hpp"

#include <fmt/format.h>

#include <array>
#include <cstddef>
#include <optional>
#include <type_traits>
#include <variant>

namespace power_deluxe {

namespace {

template <typename T>
class Advice
{
public:
    T           value;
    const char* name;
    const char* text;
};

constexpr std::array c_command_advice{
    Advice<Command_result>{Command_result::ok,                     "ok",                     "It is done."},
    Advice<Command_result>{Command_result::not_current_player,     "not_current_player",     "Your turn is over, or its time ran out: call wait."},
    Advice<Command_result>{Command_result::no_such_unit,           "no_such_unit",           "It was lost or was never yours: get_state lists your units."},
    Advice<Command_result>{Command_result::not_own_unit,           "not_own_unit",           "Command your own units only: get_state lists them."},
    Advice<Command_result>{Command_result::city_can_not_move,      "city_can_not_move",      "Give the order to a unit in the city, not to the city."},
    Advice<Command_result>{Command_result::target_not_on_map,      "target_not_on_map",      "Take a hex with x below the width and y below the height of the map."},
    Advice<Command_result>{Command_result::target_not_neighbor,    "target_not_neighbor",    "Bring the two next to each other first: goto."},
    Advice<Command_result>{Command_result::unit_is_carried,        "unit_is_carried",        "Take it out first: unload <unit> <direction>."},
    Advice<Command_result>{Command_result::terrain_not_passable,   "terrain_not_passable",   "Go around it: goto finds the way; get_moves shows what the neighbor hexes allow."},
    Advice<Command_result>{Command_result::not_enough_move_points, "not_enough_move_points", "It has all of them again next turn; goto continues by itself then."},
    Advice<Command_result>{Command_result::out_of_fuel,            "out_of_fuel",            "It cannot move until it refuels in an own city or inside a carrier."},
    Advice<Command_result>{Command_result::target_has_enemy,       "target_has_enemy",       "Unload to another hex: a carried unit cannot attack."},
    Advice<Command_result>{Command_result::protection_in_force,    "protection_in_force",    "Until then explore, take free cities and build."},
    Advice<Command_result>{Command_result::battle_type_taken,      "battle_type_taken",      "Outside your cities a hex holds one unit of each battle type: move that one away first, or take another hex."},
    Advice<Command_result>{Command_result::stack_full,             "stack_full",             "Move a unit out of the city first."},
    Advice<Command_result>{Command_result::not_a_city,             "not_a_city",             "Use the id of a city: get_state lists your cities."},
    Advice<Command_result>{Command_result::bad_unit_type,          "bad_unit_type",          "Take a type of the table in get_rules."},
    Advice<Command_result>{Command_result::production_not_allowed, "production_not_allowed", "Take a type of the table in get_rules."},
    Advice<Command_result>{Command_result::product_can_not_leave,  "product_can_not_leave",  "Take a type that get_moves of the city lists."},
    Advice<Command_result>{Command_result::technology_too_low,     "technology_too_low",     "Build something else now; technology grows with every turn you end."},
    Advice<Command_result>{Command_result::name_not_valid,         "name_not_valid",         "Take a name of at most 32 bytes without control characters."},
    Advice<Command_result>{Command_result::unit_can_not_capture,   "unit_can_not_capture",   "Send a unit of a type that can capture: see get_rules."},
    Advice<Command_result>{Command_result::not_on_city_terrain,    "not_on_city_terrain",    "Go onto a hex of get_state 'cities to take' first."},
    Advice<Command_result>{Command_result::city_already_here,      "city_already_here",      "It is a city already; give the unit something else to do."},
    Advice<Command_result>{Command_result::not_cargo_of_carrier,   "not_cargo_of_carrier",   "The order is load <carrier> <unit>; what a type carries is in get_rules."},
    Advice<Command_result>{Command_result::no_cargo_space,         "no_cargo_space",         "Unload something first or take another carrier."},
    Advice<Command_result>{Command_result::loading_limit_reached,  "loading_limit_reached",  "The carrier can load and unload again next turn."},
    Advice<Command_result>{Command_result::carrier_not_in_city,    "carrier_not_in_city",    "Bring the carrier to a city hex; an aircraft that loads in cities only sets down elsewhere only units with a parachute."},
    Advice<Command_result>{Command_result::unit_not_carried,       "unit_not_carried",       "It is on the map already: use move or goto."},
    Advice<Command_result>{Command_result::no_ranged_attack,       "no_ranged_attack",       "Go next to the enemy and move into its hex to attack."},
    Advice<Command_result>{Command_result::target_not_in_range,    "target_not_in_range",    "Come closer, or move into the hex of an enemy next to you to attack it."},
    Advice<Command_result>{Command_result::no_shot_left,           "no_shot_left",           "It can fire again next turn."},
    Advice<Command_result>{Command_result::out_of_ammunition,      "out_of_ammunition",      "It gets new ammunition at the start of a turn in an own city or inside a carrier."},
    Advice<Command_result>{Command_result::no_fire_from_city,      "no_fire_from_city",      "Move it out of the city first."},
    Advice<Command_result>{Command_result::target_not_explored,    "target_not_explored",    "Fire at a hex that get_moves lists under FIRE; another unit can come near and look."},
    Advice<Command_result>{Command_result::own_unit_in_target,     "own_unit_in_target",     "A shot strikes everyone there: move the own unit away first."},
    Advice<Command_result>{Command_result::no_low_mode,            "no_low_mode",            "Only types with h in the table of get_rules can hide."},
    Advice<Command_result>{Command_result::no_low_mode_here,       "no_low_mode_here",       "Go to terrain with h in the table of get_rules first."},
    Advice<Command_result>{Command_result::already_in_mode,        "already_in_mode",        "Nothing has to be done: get_state marks hidden units."},
    Advice<Command_result>{Command_result::city_can_not_be_disbanded, "city_can_not_be_disbanded", "Only units can be given up."},
    Advice<Command_result>{Command_result::unit_can_not_build,     "unit_can_not_build",     "The b(...) of its type in get_rules has what it can build."},
    Advice<Command_result>{Command_result::can_not_build_here,     "can_not_build_here",     "Bridges go on coast, the others on open land or forest, not in cities: get_moves tells what is possible where the unit stands."},
    Advice<Command_result>{Command_result::already_built,          "already_built",          "Nothing has to be done here."},
    Advice<Command_result>{Command_result::already_building,       "already_building",       "It goes on by itself and needs no order."},
    Advice<Command_result>{Command_result::no_bridge_end,          "no_bridge_end",          "First let a unit build a road or a fortress in a neighbor hex, or go next to a city."},
    Advice<Command_result>{Command_result::unit_could_not_stay,    "unit_could_not_stay",    "Move your ship out of the hex first."},
    Advice<Command_result>{Command_result::not_own_hex,            "not_own_hex",            "Give a direction only to a demolition: build <unit> demolition <direction>."},
    Advice<Command_result>{Command_result::player_is_out,          "player_is_out",          "There is nothing left to command."},
    Advice<Command_result>{Command_result::game_over,              "game_over",              "Nothing can be commanded any more; note can still send a comment."},
    Advice<Command_result>{Command_result::order_limit_reached,    "order_limit_reached",    "Only move, load, unload, fire, capture and disband are left in this turn: use them or end_round."},
    Advice<Command_result>{Command_result::bad_pause_length,       "bad_pause_length",       "Give a whole number from 0 to 3."}
};

constexpr std::array c_tool_advice{
    Advice<Tool_error>{Tool_error::not_in_game,       "not_in_game",       "The game has not started: call wait."},
    Advice<Tool_error>{Tool_error::not_connected,     "not_connected",     "The connection to the host is lost: call wait, which comes back to the game when that is possible."},
    Advice<Tool_error>{Tool_error::connection_lost,   "connection_lost",   "Whether this command was carried out is not known: call wait, then get_state."},
    Advice<Tool_error>{Tool_error::the_game_is_over,  "game_over",         "Nothing can be commanded any more; note can still send a comment."},
    Advice<Tool_error>{Tool_error::you_are_out,       "you_are_out",       "You have no units and cities left and cannot command."},
    Advice<Tool_error>{Tool_error::not_your_turn,     "not_your_turn",     "Call wait, which returns when your turn begins."},
    Advice<Tool_error>{Tool_error::turn_over,         "turn_over",         "Your turn ended before this command: call wait and decide again what is still right."},
    Advice<Tool_error>{Tool_error::no_commands,       "no_commands",       "Give a list of strings, for example [\"move u7 N\", \"end_round\"]."},
    Advice<Tool_error>{Tool_error::too_many_commands, "too_many_commands", "Nothing was carried out: send fewer in one call."},
    Advice<Tool_error>{Tool_error::batch_running,     "batch_running",     "The commands of the last call are still being carried out: call again."},
    Advice<Tool_error>{Tool_error::unknown_command,   "unknown_command",   "There are move, goto, goto!, capture, produce, fire, load, unload, hide, surface, disband, build, skip, sentry, rename, cancel, tell, end_round, resign."},
    Advice<Tool_error>{Tool_error::missing_argument,  "missing_argument",  "Give the whole command."},
    Advice<Tool_error>{Tool_error::extra_argument,    "extra_argument",    "Give one command in each string."},
    Advice<Tool_error>{Tool_error::bad_unit,          "bad_unit",          "A unit is its id as in get_state, for example u7."},
    Advice<Tool_error>{Tool_error::unknown_unit,      "unknown_unit",      "It was lost or was never yours: get_state lists your units."},
    Advice<Tool_error>{Tool_error::enemy_unit,        "enemy_unit",        "Only your own units can be asked about or commanded; look shows the hexes around an enemy."},
    Advice<Tool_error>{Tool_error::bad_direction,     "bad_direction",     "Directions are N NE SE S SW NW."},
    Advice<Tool_error>{Tool_error::bad_hex,           "bad_hex",           "A hex is x,y without spaces, for example 12,5."},
    Advice<Tool_error>{Tool_error::hex_not_on_map,    "hex_not_on_map",    "Take x below the width and y below the height of the map."},
    Advice<Tool_error>{Tool_error::hex_not_explored,  "hex_not_explored",  "The unit is as near to it as explored hexes let it come: take a hex that get_moves lists under explore, or a carrier."},
    Advice<Tool_error>{Tool_error::enemy_in_hex,      "enemy_in_hex",      "goto never attacks, and no free hex is nearer: move into its hex when it is next to the unit."},
    Advice<Tool_error>{Tool_error::hex_taken,         "hex_taken",         "The unit can come no nearer to it: give it something else to do."},
    Advice<Tool_error>{Tool_error::no_way,            "no_way",            "Take another target or use a carrier."},
    Advice<Tool_error>{Tool_error::terrain_closed,    "terrain_closed",    "Take another target or use a carrier."},
    Advice<Tool_error>{Tool_error::own_unit_in_way,   "own_unit_in_way",   "Move that unit away first, also from sentry, or take another target."},
    Advice<Tool_error>{Tool_error::enemy_in_way,      "enemy_in_way",      "Attack it or take another target."},
    Advice<Tool_error>{Tool_error::way_not_explored,  "way_not_explored",  "Explore there first or take another target."},
    Advice<Tool_error>{Tool_error::unit_is_hidden,    "unit_is_hidden",    "Hidden it has too few move points for the terrain on the way: surface <unit> first."},
    Advice<Tool_error>{Tool_error::no_way_back,       "no_way_back",       "Take a nearer hex, or send it for good: goto! <unit> <x,y>."},
    Advice<Tool_error>{Tool_error::already_there,     "already_there",     "Give it something else to do, for example capture."},
    Advice<Tool_error>{Tool_error::unknown_type,      "unknown_type",      "Take a type of the table in get_rules."},
    Advice<Tool_error>{Tool_error::ambiguous_type,    "ambiguous_type",    "Several types begin so: give the whole name."},
    Advice<Tool_error>{Tool_error::unknown_building,  "unknown_building",  "There are plain, road, field, fortress and bridge."},
    Advice<Tool_error>{Tool_error::bad_name,          "bad_name",          "A name has 1 to 32 bytes of UTF-8 without line breaks and no blank at its ends."},
    Advice<Tool_error>{Tool_error::bad_radius,        "bad_radius",        "Give a whole number from 1 to 8."},
    Advice<Tool_error>{Tool_error::orders_missing,    "orders_missing",    "Command the units, or give them to skip or sentry by their ids; give each city produce <city> <type>; then end_round."},
    Advice<Tool_error>{Tool_error::not_for_city,      "not_for_city",      "Only units can be on sentry; a city makes something: produce <city> <type>."},
    Advice<Tool_error>{Tool_error::city_must_produce, "city_must_produce", "A city always makes something: produce <city> <type>; get_moves <city> lists what it can make. One that does needs no other order."},
    Advice<Tool_error>{Tool_error::bad_player,        "bad_player",        "Write to another player by its id in get_state, for example tell P2 <text>, or tell all <text>."},
    Advice<Tool_error>{Tool_error::bad_message,       "bad_message",       "A message has 1 to 200 characters in one line."},
    Advice<Tool_error>{Tool_error::turn_message_limit, "turn_message_limit", "You have sent the 10 messages of this turn: the next turn, of anyone, allows more."},
    Advice<Tool_error>{Tool_error::game_message_limit, "game_message_limit", "You have sent the 1000 messages that a game allows."},
    Advice<Tool_error>{Tool_error::not_sent,          "not_sent",          "The command did not go out and nothing happened: send it again."}
};

// One entry for each value, at its index
template <typename T, std::size_t Count>
[[nodiscard]] consteval auto is_complete(const std::array<Advice<T>, Count>& table, const T last) -> bool
{
    for (std::size_t i = 0; i < Count; ++i) {
        if (static_cast<std::size_t>(table[i].value) != i) {
            return false;
        }
    }
    return Count == (static_cast<std::size_t>(last) + 1);
}

static_assert(is_complete(c_command_advice, Command_result::bad_pause_length));
static_assert(is_complete(c_tool_advice,    Tool_error::not_sent));

class Value_writer
{
public:
    [[nodiscard]] auto describe_hex(const Tile_coordinate position) const -> std::string
    {
        return state.map.contains(position)
            ? fmt::format("{} at {}", names.get_terrain_type(tiles.get_terrain_from_tile(state.map.get_terrain_tile(position))), to_text(position))
            : to_text(position);
    }

    [[nodiscard]] auto describe_unit(const Unit& unit) const -> std::string
    {
        return fmt::format("{} {}", to_unit_text(unit.id), names.get_unit_type(unit.type));
    }

    // Who keeps the unit out of the hex
    [[nodiscard]] auto find_same_battle_type(const Unit& unit, const Tile_coordinate position) const -> const Unit*
    {
        for (const Unit& other : state.units) {
            const bool is_there = (other.location == position) && (other.carrier == no_unit_id);
            if (is_there && (tiles.get_unit_type(other.type).battle_type == tiles.get_unit_type(unit.type).battle_type)) {
                return &other;
            }
        }
        return nullptr;
    }

    [[nodiscard]] auto describe_move_points(const Unit& unit, const Tile_coordinate target) const -> std::string
    {
        const int   max_move_points = get_mode_values(tiles, unit).move_points;
        const int   cost            = get_move_cost(tiles, state, unit, target);
        const bool  is_too_much     = (unit.mode == Unit_mode::low) && (cost > max_move_points);
        return fmt::format(
            "{} has {} of {}, {} costs {}{}", to_unit_text(unit.id), unit.move_points, max_move_points, describe_hex(target), cost,
            is_too_much ? ", more than it ever has while it is hidden: surface " + to_unit_text(unit.id) + " first" : ""
        );
    }

    // For the results that depend on the unit, and on the hex it was sent to
    [[nodiscard]] auto describe(const Unit& unit, const std::optional<Tile_coordinate>& target, const Command_result result) const -> std::string
    {
        const Unit_type&  type = tiles.get_unit_type(unit.type);
        const std::string id   = to_unit_text(unit.id);
        switch (result) {
            case Command_result::target_not_on_map: return fmt::format("the map is {}x{}", state.map.width(), state.map.height());
            case Command_result::unit_is_carried:   return (unit.carrier != no_unit_id) ? fmt::format("{} is in {}", id, to_unit_text(unit.carrier)) : std::string{};
            case Command_result::out_of_fuel:       return fmt::format("{} has 0 of {}", id, type.fuel);
            case Command_result::no_shot_left:      return fmt::format("{} has fired {} of {}", id, unit.shots_fired, type.ranged_attack_count_per_turn);
            case Command_result::out_of_ammunition: return fmt::format("{} has 0 of {}", id, type.ranged_attack_ammo);
            case Command_result::stack_full:        return fmt::format("a city holds {} units", own_city_stack_limit);
            case Command_result::protection_in_force:
                return fmt::format("attacks are allowed from turn {}, this is turn {}", state.parameters.protection_turn_count + 1, state.turn);
            case Command_result::not_on_city_terrain:
            case Command_result::no_ranged_attack:
            case Command_result::unit_can_not_capture:
            case Command_result::no_low_mode:
            case Command_result::no_low_mode_here:
            case Command_result::unit_can_not_build:
            case Command_result::can_not_build_here:
            case Command_result::already_built:
            case Command_result::no_bridge_end:
            case Command_result::unit_could_not_stay:
            case Command_result::no_fire_from_city: return fmt::format("{} is on {}", describe_unit(unit), describe_hex(unit.location));
            default: break;
        }
        if (!target.has_value() || !state.map.contains(target.value())) {
            return {};
        }
        switch (result) {
            case Command_result::target_not_neighbor:  return fmt::format("{} is {} away", to_text(target.value()), state.map.distance(unit.location, target.value()));
            case Command_result::terrain_not_passable: return fmt::format("{} cannot enter {}", describe_unit(unit), describe_hex(target.value()));
            case Command_result::not_enough_move_points:
                return describe_move_points(unit, target.value());
            case Command_result::own_unit_in_target: {
                const std::vector<Unit>::const_iterator own = std::find_if(
                    state.units.begin(), state.units.end(), [this, &target](const Unit& other) -> bool { return (other.player == player) && (other.location == target.value()); }
                );
                return (own != state.units.end()) ? fmt::format("{} is at {}", describe_unit(*own), to_text(target.value())) : std::string{};
            }
            case Command_result::target_not_in_range:
                return fmt::format("{} is {} away, the range of {} is 2 to {}", to_text(target.value()), state.map.distance(unit.location, target.value()), id, get_mode_values(type, unit.mode).range);
            case Command_result::battle_type_taken: {
                const Unit* const other = find_same_battle_type(unit, target.value());
                return (other != nullptr) ? fmt::format("{} is at {}", describe_unit(*other), to_text(target.value())) : std::string{};
            }
            default: return {};
        }
    }

    const Tiles&       tiles;
    const Agent_names& names;
    const Game_state&  state;
    int                player;
};

[[nodiscard]] auto describe_load(const Value_writer& writer, const Load_command& command, const Command_result result) -> std::string
{
    const Unit* const carrier = writer.state.find_unit(command.carrier);
    const Unit* const unit    = writer.state.find_unit(command.unit);
    if ((carrier == nullptr) || (unit == nullptr)) {
        return {};
    }
    const Unit_type& type = writer.tiles.get_unit_type(carrier->type);
    switch (result) {
        case Command_result::unit_is_carried:       return writer.describe((unit->carrier != no_unit_id) ? *unit : *carrier, std::nullopt, result);
        case Command_result::target_not_neighbor:   return fmt::format("they are {} apart", writer.state.map.distance(carrier->location, unit->location));
        case Command_result::not_cargo_of_carrier:  return fmt::format("{} does not carry {}", writer.describe_unit(*carrier), writer.describe_unit(*unit));
        case Command_result::loading_limit_reached: return fmt::format("{} of {} in this turn", carrier->loading_count, type.cargo_load_count_per_turn);
        case Command_result::no_cargo_space:
            return fmt::format(
                "{} needs {}, {} has {} of {} free",
                to_unit_text(unit->id), writer.tiles.get_unit_type(unit->type).hit_points / 4, to_unit_text(carrier->id), type.cargo_space - carrier->cargo_used, type.cargo_space
            );
        case Command_result::carrier_not_in_city:   return fmt::format("{} is on {}", to_unit_text(carrier->id), writer.describe_hex(carrier->location));
        default:                                    return {};
    }
}

[[nodiscard]] auto describe_production(const Value_writer& writer, const Set_production_command& command, const Command_result result) -> std::string
{
    if (result != Command_result::technology_too_low) {
        return {};
    }
    const int technology = get_usable_technology(
        writer.state.players.at(static_cast<std::size_t>(writer.player)).technology, writer.state.parameters.technology_factor
    );
    return fmt::format("{} needs {}, you have {}", writer.names.get_unit_type(command.type), writer.tiles.get_unit_type(command.type).tech_level, technology);
}

[[nodiscard]] auto describe_one(const Value_writer& writer, const unit_id_t id, const std::optional<Tile_coordinate>& target, const Command_result result) -> std::string
{
    const Unit* const unit = writer.state.find_unit(id);
    return (unit != nullptr) ? writer.describe(*unit, target, result) : std::string{};
}

// A demolition of a neighbor hex is about that hex
[[nodiscard]] auto describe_build(const Value_writer& writer, const Build_command& command, const Command_result result) -> std::string
{
    const bool is_about_target = (result == Command_result::can_not_build_here) || (result == Command_result::unit_could_not_stay);
    if (command.target.has_value() && is_about_target && writer.state.map.contains(command.target.value())) {
        return fmt::format("the target is {}", writer.describe_hex(command.target.value()));
    }
    return describe_one(writer, command.unit, command.target, result);
}

// The loading limit and the place of the carrier are those of the carrier
[[nodiscard]] auto describe_unload(const Value_writer& writer, const Unload_command& command, const Command_result result) -> std::string
{
    const Unit* const unit    = writer.state.find_unit(command.unit);
    const Unit* const carrier = (unit != nullptr) ? writer.state.find_unit(unit->carrier) : nullptr;
    if ((carrier != nullptr) && (result == Command_result::unit_is_carried)) {
        return writer.describe(*carrier, std::nullopt, result);
    }
    const bool is_about_carrier = (result == Command_result::loading_limit_reached) || (result == Command_result::carrier_not_in_city);
    return ((carrier != nullptr) && is_about_carrier)
        ? describe_load(writer, Load_command{.carrier = carrier->id, .unit = unit->id}, result)
        : describe_one(writer, command.unit, command.target, result);
}

[[nodiscard]] auto join(const char* const name, const std::string& values, const char* const advice) -> std::string
{
    return values.empty() ? fmt::format("{}: {}", name, advice) : fmt::format("{}: {}. {}", name, values, advice);
}

}

auto get_name(const Command_result result) -> const char*
{
    return c_command_advice.at(static_cast<std::size_t>(result)).name;
}

auto get_advice(const Command_result result) -> const char*
{
    return c_command_advice.at(static_cast<std::size_t>(result)).text;
}

auto get_name(const Tool_error error) -> const char*
{
    return c_tool_advice.at(static_cast<std::size_t>(error)).name;
}

auto get_advice(const Tool_error error) -> const char*
{
    return c_tool_advice.at(static_cast<std::size_t>(error)).text;
}

auto get_error(const Path_result result) -> Tool_error
{
    switch (result) {
        case Path_result::already_there:    return Tool_error::already_there;
        case Path_result::target_not_known: return Tool_error::hex_not_explored;
        case Path_result::enemy_in_target:  return Tool_error::enemy_in_hex;
        case Path_result::target_taken:     return Tool_error::hex_taken;
        default:                            return Tool_error::no_way;
    }
}

auto get_error(const Way_obstacle obstacle) -> Tool_error
{
    switch (obstacle) {
        case Way_obstacle::target_terrain: return Tool_error::terrain_closed;
        case Way_obstacle::own_unit:       return Tool_error::own_unit_in_way;
        case Way_obstacle::enemy_unit:     return Tool_error::enemy_in_way;
        case Way_obstacle::unexplored:     return Tool_error::way_not_explored;
        case Way_obstacle::low_mode:       return Tool_error::unit_is_hidden;
        default:                           return Tool_error::no_way;
    }
}

auto describe_cause(const No_way_cause& cause, const Unit& unit, const Unit_orders& orders) -> std::string
{
    switch (cause.obstacle) {
        case Way_obstacle::target_terrain:
            return (cause.hex == unit.location)
                ? "the unit cannot enter its terrain, and can come no nearer"
                : fmt::format("the unit cannot enter its terrain, the nearest hex that it can reach is {}", to_text(cause.hex));
        case Way_obstacle::own_unit:
            return fmt::format(
                "your {} at {} is in the way, {}", to_unit_text(cause.unit), to_text(cause.hex),
                orders.is_on_sentry(cause.unit) ? "on sentry" : orders.get_move_to(cause.unit).has_value() ? "with a goto that does not get on" : "without a goto"
            );
        case Way_obstacle::enemy_unit: return fmt::format("enemy {} at {} is in the way", to_unit_text(cause.unit), to_text(cause.hex));
        case Way_obstacle::unexplored: return fmt::format("the explored hexes do not connect, the first unexplored one on the way is {}", to_text(cause.hex));
        case Way_obstacle::low_mode:   return "the unit is hidden";
        default:                       return "terrain that the unit cannot enter is between";
    }
}

auto get_error(const Message_result result) -> Tool_error
{
    switch (result) {
        case Message_result::bad_receiver: return Tool_error::bad_player;
        case Message_result::turn_limit:  return Tool_error::turn_message_limit;
        case Message_result::game_limit:   return Tool_error::game_message_limit;
        default:                           return Tool_error::bad_message;
    }
}

auto describe_error(const Tool_error error, const std::string& values) -> std::string
{
    return join(get_name(error), values, get_advice(error));
}

auto describe_values(
    const Tiles&         tiles,
    const Agent_names&   names,
    const Game_state&    state,
    const int            player,
    const Game_command&  command,
    const Command_result result
) -> std::string
{
    const Value_writer writer{.tiles = tiles, .names = names, .state = state, .player = player};
    return std::visit(
        [&writer, result](const auto& concrete_command) -> std::string {
            using Command = std::remove_cvref_t<decltype(concrete_command)>;
            if constexpr (std::is_same_v<Command, Load_command>) {
                return describe_load(writer, concrete_command, result);
            } else if constexpr (std::is_same_v<Command, Unload_command>) {
                return describe_unload(writer, concrete_command, result);
            } else if constexpr (std::is_same_v<Command, Set_production_command>) {
                return describe_production(writer, concrete_command, result);
            } else if constexpr (std::is_same_v<Command, Move_command> || std::is_same_v<Command, Ranged_attack_command>) {
                return describe_one(writer, concrete_command.unit, concrete_command.target, result);
            } else if constexpr (std::is_same_v<Command, Build_command>) {
                return describe_build(writer, concrete_command, result);
            } else if constexpr (std::is_same_v<Command, Capture_command> || std::is_same_v<Command, Set_mode_command> || std::is_same_v<Command, Disband_command>) {
                return describe_one(writer, concrete_command.unit, std::nullopt, result);
            } else {
                return std::string{};
            }
        },
        command
    );
}

auto describe_refusal(
    const Tiles&         tiles,
    const Agent_names&   names,
    const Game_state&    state,
    const int            player,
    const Game_command&  command,
    const Command_result result
) -> std::string
{
    return join(get_name(result), describe_values(tiles, names, state, player, command, result), get_advice(result));
}

} // namespace power_deluxe

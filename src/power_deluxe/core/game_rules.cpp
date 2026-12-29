#include "game_rules.hpp"

#include "building.hpp"
#include "cargo.hpp"
#include "combat.hpp"
#include "game_state.hpp"
#include "movement.hpp"
#include "name_text.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"
#include "vision.hpp"

#include <algorithm>
#include <utility>
#include <variant>
#include <vector>

namespace power_deluxe {

namespace {

constexpr int capture_hit_points = 8;

auto check_name(const std::string& name) -> Command_result
{
    return is_valid_city_name(name) ? Command_result::ok : Command_result::name_not_valid;
}

// With an empty name the city has the one of the place. Every player who sees the hex now learns a new one.
void name_city(Rule_context& context, Unit& city, const std::string& name)
{
    Game_state&              state      = context.state;
    const std::string* const place_name = find_city_name(state.city_names, city.location);
    if (place_name == nullptr) { // a game of an older program, where a place has no name
        city.name = name;
        return;
    }
    if (name.empty()) {
        city.name = *place_name;
        return;
    }
    city.name = name;
    const City_name city_name{.location = city.location, .name = name};
    set_city_name(state.city_names, city_name);
    const uint32_t witnesses = get_hex_witness_mask(context.tiles, state, city.location);
    for (std::size_t player = 0; player < state.known_terrain.size(); ++player) {
        if ((witnesses & (1u << player)) != 0u) {
            set_city_name(state.known_terrain[player].city_names, city_name);
        }
    }
}

auto execute_command(Rule_context& context, const int player, const Set_production_command& command) -> Command_result
{
    const Tiles&         tiles      = context.tiles;
    Game_state&          state      = context.state;
    Unit*                unit       = state.find_unit(command.city);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (!is_city(tiles, *unit)) {
        return Command_result::not_a_city;
    }
    if ((command.type < 0) || (command.type >= static_cast<unit_t>(tiles.get_unit_type_count()))) {
        return Command_result::bad_unit_type;
    }
    if (command.type != Unit_none) {
        const Unit_type& product = tiles.get_unit_type(command.type);
        if (!can_be_produced(product)) {
            return Command_result::production_not_allowed;
        }
        if (!can_be_produced_at(tiles, state.map, product, unit->location)) {
            return Command_result::product_can_not_leave;
        }
        if (product.tech_level > get_usable_technology(state.players[player].technology, state.parameters.technology_factor)) {
            return Command_result::technology_too_low;
        }
    }
    unit->production_progress = get_kept_progress(tiles, *unit, command.type);
    unit->production          = command.type;
    return Command_result::ok;
}

auto execute_command(Rule_context& context, const int player, const Pause_city_command& command) -> Command_result
{
    Unit*                unit       = context.state.find_unit(command.city);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (!is_city(context.tiles, *unit)) {
        return Command_result::not_a_city;
    }
    if ((command.turns < 0) || (command.turns > max_pause_turn_count)) {
        return Command_result::bad_pause_length;
    }
    unit->pause_turns_left = command.turns;
    return Command_result::ok;
}

auto execute_command(Rule_context& context, const int player, const Capture_command& command) -> Command_result
{
    const Tiles&         tiles      = context.tiles;
    Game_state&          state      = context.state;
    Unit*                unit       = state.find_unit(command.unit);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (unit->carrier != no_unit_id) {
        return Command_result::unit_is_carried;
    }
    if (tiles.get_unit_type(unit->type).city_attack_modifier <= 0) {
        return Command_result::unit_can_not_capture;
    }
    const int city_size = get_terrain_type_at(tiles, state.map, unit->location).city_size;
    if (city_size <= 0) {
        return Command_result::not_on_city_terrain;
    }
    if (find_city_unit(tiles, state, unit->location) != nullptr) {
        return Command_result::city_already_here;
    }
    const Command_result name_check = check_name(command.name);
    if (name_check != Command_result::ok) {
        return name_check;
    }
    const int cargo_count = static_cast<int>(
        std::count_if(
            state.units.begin(),
            state.units.end(),
            [unit](const Unit& other) -> bool { return other.carrier == unit->id; }
        )
    );
    if ((count_hex_units(state, unit->location) + cargo_count) > own_city_stack_limit) {
        return Command_result::stack_full;
    }

    end_building(context, *unit, Event_cause::new_order);
    const unit_t     city_type = tiles.get_city_unit_type(city_size);
    const Unit_type& city_info = tiles.get_unit_type(city_type);
    unit->type                = city_type;
    unit->mode                = Unit_mode::normal;
    unit->hit_points          = std::min(capture_hit_points, city_info.hit_points);
    unit->terrain_defense     = 0;
    unit->move_points         = 0;
    unit->fuel                = city_info.fuel;
    unit->ammunition          = city_info.ranged_attack_ammo;
    unit->shots_fired         = city_info.ranged_attack_count_per_turn;
    unit->cargo_used          = 0;
    unit->loading_count       = 0;
    unit->production          = Unit_none;
    unit->production_progress = 0;
    unit->pause_turns_left    = 0;
    name_city(context, *unit, command.name);
    reveal_terrain(tiles, state, *unit);
    for (Unit& other : state.units) {
        if (other.carrier == unit->id) {
            other.carrier = no_unit_id;
            reveal_terrain(tiles, state, other);
        }
    }
    add_unit_event(context, Event_type::city_captured, *unit);
    return Command_result::ok;
}

auto execute_command(Rule_context& context, const int player, const Rename_city_command& command) -> Command_result
{
    Unit*                unit       = context.state.find_unit(command.city);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (!is_city(context.tiles, *unit)) {
        return Command_result::not_a_city;
    }
    const Command_result name_check = check_name(command.name);
    if (name_check != Command_result::ok) {
        return name_check;
    }
    name_city(context, *unit, command.name);
    return Command_result::ok;
}

// Rule R14. The units go one by one, so that everyone who saw one has its event; execute() does the rest by R13.
auto execute_command(Rule_context& context, const int player, const Resign_command&) -> Command_result
{
    const std::vector<Unit>& units    = context.state.units;
    const auto               is_owned = [player](const Unit& unit) -> bool { return (unit.player == player) && (unit.carrier == no_unit_id); };
    for (;;) {
        const std::vector<Unit>::const_iterator i = std::find_if(units.begin(), units.end(), is_owned);
        if (i == units.end()) {
            return Command_result::ok;
        }
        destroy_unit(context, i->id, Event_cause::resigned, no_player); // with its cargo
    }
}

auto execute_command(Rule_context& context, const int player, const Set_mode_command& command) -> Command_result
{
    const Tiles&         tiles      = context.tiles;
    Game_state&          state      = context.state;
    Unit*                unit       = state.find_unit(command.unit);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    const Unit_type& unit_type = tiles.get_unit_type(unit->type);
    if (!has_low_mode(unit_type)) {
        return Command_result::no_low_mode;
    }
    if (unit->carrier != no_unit_id) {
        return Command_result::unit_is_carried;
    }
    if (unit->mode == command.mode) {
        return Command_result::already_in_mode;
    }
    if (!can_be_low(unit_type, get_terrain_type_at(tiles, state.map, unit->location))) {
        return Command_result::no_low_mode_here;
    }
    set_mode(tiles, *unit, command.mode);
    reveal_terrain(tiles, state, *unit);
    return Command_result::ok;
}

auto execute_command(Rule_context& context, const int player, const Disband_command& command) -> Command_result
{
    Game_state&          state      = context.state;
    const Unit*          unit       = state.find_unit(command.unit);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    if (is_city(context.tiles, *unit)) {
        return Command_result::city_can_not_be_disbanded;
    }
    const Tile_coordinate location = unit->location;
    if (unit->carrier != no_unit_id) {
        state.find_unit(unit->carrier)->cargo_used -= get_cargo_size(context.tiles, *unit);
    }
    destroy_unit(context, command.unit, Event_cause::disbanded, no_player);
    destroy_undefended_city(context, location);
    return Command_result::ok;
}

void add_player_event(Rule_context& context, const Event_type type, const int player)
{
    context.events.push_back(Game_event{.type = type, .player = player, .seen_by = ~uint32_t{0}});
}

// Rule R13
void eliminate_players(Rule_context& context)
{
    Game_state& state          = context.state;
    bool        any_eliminated = false;
    int         players_left   = 0;
    int         last_player    = no_player;
    for (int player = 0; player < state.get_player_count(); ++player) {
        if (state.players[player].eliminated) {
            continue;
        }
        if (state.get_unit_count(player) > 0) {
            ++players_left;
            last_player = player;
            continue;
        }
        state.players[player].eliminated = true;
        any_eliminated                   = true;
        add_player_event(context, Event_type::player_eliminated, player);
    }
    if (any_eliminated && (players_left == 1)) {
        state.winner = last_player;
        add_player_event(context, Event_type::game_won, last_player);
    }
}

// Rule R19; no_player while the best two are equal in both
auto find_turn_limit_winner(const Tiles& tiles, const Game_state& state) -> int
{
    std::vector<Player_count> counts;
    count_players(tiles, state, counts);
    int  winner  = no_player;
    bool is_tied = false;
    for (int player = 0; player < state.get_player_count(); ++player) {
        if (state.players[player].eliminated) {
            continue;
        }
        const std::pair<int, int> count{counts[player].cities, counts[player].units};
        const std::pair<int, int> best = (winner != no_player) ? std::pair<int, int>{counts[winner].cities, counts[winner].units} : std::pair<int, int>{-1, -1};
        is_tied = (count == best) || (is_tied && (count < best));
        winner  = (count > best) ? player : winner;
    }
    return is_tied ? no_player : winner;
}

// The current player is out and the game goes on without it
auto must_skip_current_player(const Game_state& state) -> bool
{
    return (state.winner == no_player) && state.players[state.current_player].eliminated;
}

// The turn of the next player; at the end of a turn the turn limit can end the game instead, in that turn
void advance_player(Rule_context& context)
{
    Game_state& state       = context.state;
    int         next_player = state.current_player;
    bool        is_turn_end = false;
    do {
        ++next_player;
        if (next_player == state.get_player_count()) {
            next_player = 0;
            is_turn_end = true;
        }
    } while (state.players[next_player].eliminated && (next_player != state.current_player));

    const int max_turn_count = state.parameters.max_turn_count;
    if (is_turn_end && (max_turn_count > 0) && (state.turn >= max_turn_count)) {
        state.winner = find_turn_limit_winner(context.tiles, state);
        if (state.winner != no_player) {
            add_player_event(context, Event_type::game_won, state.winner);
            context.events.back().cause = Event_cause::turn_limit;
            return;
        }
    }
    state.current_player = next_player;
    state.turn          += is_turn_end ? 1 : 0;
}

auto execute_command(Rule_context& context, const int player, const End_round_command&) -> Command_result
{
    Game_state& state = context.state;
    ++state.players[player].technology;
    advance_player(context);
    if (state.winner == no_player) {
        begin_turn(context.tiles, state, context.events);
    }
    return Command_result::ok;
}

}

auto c_str(const Command_result result) -> const char*
{
    switch (result) {
        case Command_result::ok:                  return "OK";
        case Command_result::not_current_player:  return "It is not the turn of the player";
        case Command_result::no_such_unit:        return "There is no such unit";
        case Command_result::not_own_unit:        return "The unit belongs to another player";
        case Command_result::city_can_not_move:   return "A city cannot move";
        case Command_result::target_not_on_map:   return "The target is not on the map";
        case Command_result::target_not_neighbor: return "The target is not next to the unit";
        case Command_result::unit_is_carried:     return "A carried unit cannot act";
        case Command_result::terrain_not_passable:   return "The unit cannot move on that terrain";
        case Command_result::not_enough_move_points: return "The unit has too few move points";
        case Command_result::out_of_fuel:            return "The unit is out of fuel";
        case Command_result::target_has_enemy:       return "An enemy is in the target";
        case Command_result::battle_type_taken:      return "A unit of the same battle type is in the target";
        case Command_result::stack_full:             return "The city is full";
        case Command_result::not_a_city:             return "The unit is not a city";
        case Command_result::bad_unit_type:          return "There is no such unit type";
        case Command_result::production_not_allowed: return "That unit type cannot be produced";
        case Command_result::product_can_not_leave:  return "A unit of that type could not move out of the city";
        case Command_result::technology_too_low:     return "The technology is too low for that unit type";
        case Command_result::name_not_valid:         return "The name is too long or is not plain text";
        case Command_result::unit_can_not_capture:   return "The unit cannot capture a city";
        case Command_result::not_on_city_terrain:    return "There is no city here";
        case Command_result::city_already_here:      return "The city has an owner already";
        case Command_result::protection_in_force:    return "No attacks are allowed during the protection";
        case Command_result::not_cargo_of_carrier:   return "The carrier does not take units of that type";
        case Command_result::no_cargo_space:         return "The carrier has too little space";
        case Command_result::loading_limit_reached:  return "The carrier cannot load or unload more in this turn";
        case Command_result::carrier_not_in_city:    return "The carrier can do that only in a city";
        case Command_result::unit_not_carried:       return "The unit is not carried";
        case Command_result::no_ranged_attack:       return "The unit cannot fire at a distance";
        case Command_result::target_not_in_range:    return "The target is not in the range of the unit";
        case Command_result::no_shot_left:           return "The unit cannot fire again in this turn";
        case Command_result::out_of_ammunition:      return "The unit is out of ammunition";
        case Command_result::no_fire_from_city:      return "The unit cannot fire from an owned city";
        case Command_result::target_not_explored:    return "The target is not explored";
        case Command_result::own_unit_in_target:     return "An own unit is in the target";
        case Command_result::no_low_mode:            return "The unit cannot hide or dive";
        case Command_result::no_low_mode_here:       return "The unit cannot hide or dive on this terrain";
        case Command_result::already_in_mode:        return "The unit is in that mode already";
        case Command_result::city_can_not_be_disbanded: return "A city cannot be disbanded";
        case Command_result::unit_can_not_build:     return "The unit cannot build that";
        case Command_result::can_not_build_here:     return "That cannot be built on this terrain";
        case Command_result::already_built:          return "That is here already";
        case Command_result::already_building:       return "The unit builds that already";
        case Command_result::no_bridge_end:          return "A bridge needs a road, a city, a fortress or a bridge in a neighbor hex";
        case Command_result::unit_could_not_stay:    return "Another unit in the hex could not stay on the new terrain";
        case Command_result::not_own_hex:            return "Only a demolition reaches a neighbor hex; the rest is built where the unit stands";
        case Command_result::player_is_out:          return "The player is out of the game";
        case Command_result::game_over:              return "The game is over";
        case Command_result::order_limit_reached:    return "The player has given as many orders as one turn allows";
        case Command_result::bad_pause_length:       return "A city pauses for 1 to 3 turns";
        default:                                  return "?";
    }
}

auto is_free_order(const Game_command& command) -> bool
{
    return
        std::holds_alternative<Rename_city_command   >(command) ||
        std::holds_alternative<Set_production_command>(command) ||
        std::holds_alternative<Pause_city_command    >(command) ||
        std::holds_alternative<Set_mode_command      >(command) ||
        std::holds_alternative<Build_command         >(command);
}

namespace {

auto check_player(const Game_state& state, const int player, const Game_command& command) -> Command_result
{
    if (state.winner != no_player) {
        return Command_result::game_over;
    }
    if (std::holds_alternative<Resign_command>(command) && (player >= 0) && (player < state.get_player_count())) {
        if (state.players[player].eliminated) {
            return Command_result::player_is_out;
        }
    } else if (state.players.empty() || (player != state.current_player)) {
        return Command_result::not_current_player;
    }
    return Command_result::ok;
}

auto apply_command(Rule_context& context, const int player, const Game_command& command) -> Command_result
{
    const Command_result player_check = check_player(context.state, player, command);
    if (player_check != Command_result::ok) {
        return player_check;
    }
    return std::visit(
        [&context, player](const auto& concrete_command) -> Command_result {
            return execute_command(context, player, concrete_command);
        },
        command
    );
}

}

auto execute(
    const Tiles&             tiles,
    Game_state&              state,
    const int                player,
    const Game_command&      command,
    std::vector<Game_event>& out_events
) -> Command_result
{
    out_events.clear();
    Rule_context         context{.tiles = tiles, .state = state, .events = out_events};
    const Command_result result = apply_command(context, player, command);
    if (result != Command_result::ok) {
        return result;
    }
    eliminate_players(context);
    if (must_skip_current_player(state)) {
        advance_player(context);
        if (state.winner == no_player) {
            begin_turn(tiles, state, out_events);
        }
    }
    return result;
}

auto try_command(
    const Tiles&             tiles,
    Game_state&              state,
    const int                player,
    const Game_command&      command,
    std::vector<Game_event>& out_events
) -> Command_result
{
    out_events.clear();
    Rule_context context{.tiles = tiles, .state = state, .events = out_events};
    if (std::holds_alternative<End_round_command>(command)) {
        return check_player(state, player, command);
    }
    return apply_command(context, player, command);
}

auto get_usable_technology(const int technology, const int technology_factor) -> int
{
    return (technology * technology_factor) / 10;
}

auto can_be_produced(const Unit_type& unit_type) -> bool
{
    return (unit_type.production_time > 0) && (unit_type.city_size == 0);
}

auto can_be_produced_at(const Tiles& tiles, const Map& map, const Unit_type& unit_type, const Tile_coordinate location) -> bool
{
    return can_be_produced(unit_type) && can_leave(tiles, map, unit_type, location);
}

namespace {

// Air, ground, sea and underwater, without the difference of light and heavy
[[nodiscard]] auto get_ways_to_move(const Unit_type& unit_type) -> uint32_t
{
    constexpr uint32_t air    = (1u << Movement_type::bit_air)          | (1u << Movement_type::bit_advanced_air);
    constexpr uint32_t ground = (1u << Movement_type::bit_light_ground) | (1u << Movement_type::bit_heavy_ground);
    constexpr uint32_t sea    = (1u << Movement_type::bit_light_sea)    | (1u << Movement_type::bit_heavy_sea);
    uint32_t ways = unit_type.move_type_bits;
    for (const uint32_t way : {air, ground, sea}) {
        ways |= ((ways & way) != 0u) ? way : 0u;
    }
    return ways;
}

}

auto get_kept_progress(const Tiles& tiles, const Unit& city, const unit_t product) -> int
{
    if (product == city.production) {
        return city.production_progress;
    }
    const bool is_same_way = (get_ways_to_move(tiles.get_unit_type(city.production)) & get_ways_to_move(tiles.get_unit_type(product))) != 0u;
    return is_same_way ? (city.production_progress / 2) : 0;
}

auto can_leave(const Tiles& tiles, const Map& map, const Unit_type& unit_type, const Tile_coordinate location) -> bool
{
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        if ((get_terrain_type_at(tiles, map, map.neighbor(location, direction)).move_type_allow_mask & unit_type.move_type_bits) != 0u) {
            return true;
        }
    }
    return false;
}

auto count_city_fields(const Tiles& tiles, const Map& map, const Tile_coordinate city) -> int
{
    int count = 0;
    map.hex_circle(
        city, 1, city_field_distance,
        [&tiles, &map, &count](const Tile_coordinate position) -> void {
            count += (tiles.get_terrain_from_tile(map.get_terrain_tile(position)) == Terrain_field) ? 1 : 0;
        }
    );
    return std::min(count, max_city_field_count);
}

auto get_production_time(const Tiles& tiles, const unit_t city_type, const unit_t product, const int production_factor, const int field_count) -> int
{
    const int size_divisor = 8 + (2 * tiles.get_unit_type(city_type).city_size) + field_count;
    return (((tiles.get_unit_type(product).production_time * 10) / size_divisor) * production_factor) / 10;
}

auto get_production_time(const Tiles& tiles, const Map& map, const Unit& city, const unit_t product, const int production_factor) -> int
{
    return get_production_time(tiles, city.type, product, production_factor, count_city_fields(tiles, map, city.location));
}

namespace {

// Rule R5: a city that produces completes its product when the progress reaches its time
void produce(Rule_context& context, const unit_id_t city_id)
{
    const Tiles& tiles = context.tiles;
    Game_state&  state = context.state;
    Unit*        city  = state.find_unit(city_id);
    ++city->production_progress;

    const int time = get_production_time(tiles, state.map, *city, city->production, state.parameters.production_factor);
    if (city->production_progress < time) {
        return;
    }
    const bool has_room =
        (count_hex_units(state, city->location) < own_city_stack_limit) &&
        (state.get_unit_count(city->player) < max_unit_count);
    if (!has_room) {
        return;
    }
    const unit_t          product  = city->production;
    const int             player   = city->player;
    const Tile_coordinate location = city->location;
    city->production_progress -= time;
    const unit_id_t       id       = state.add_unit(tiles, player, product, location);
    add_unit_event(context, Event_type::production_finished, *state.find_unit(id));
}

void update_units_of_current_player(Rule_context& context)
{
    const Tiles& tiles = context.tiles;
    Game_state&  state = context.state;

    // Units made in this loop get no turn of their own, so the ids are taken first
    std::vector<unit_id_t> unit_ids;
    for (const Unit& unit : state.units) {
        if (unit.player == state.current_player) {
            unit_ids.push_back(unit.id);
        }
    }

    for (const unit_id_t id : unit_ids) {
        Unit* unit = state.find_unit(id);
        if (unit == nullptr) { // destroyed with its carrier
            continue;
        }
        const Unit_type& unit_type = tiles.get_unit_type(unit->type);
        const bool       city      = unit_type.city_size > 0;
        const bool       produces  = city && (unit->production != Unit_none) && (unit->pause_turns_left == 0);
        const bool       resting   =
            (unit->carrier != no_unit_id) ||
            (city ? !produces : has_own_city(tiles, state, unit->player, unit->location));
        if (resting) {
            unit->terrain_defense = std::min(unit_type.terrain_defense, unit->terrain_defense + 2);
            unit->fuel            = std::min(unit_type.fuel,            unit->fuel + unit_type.refuel_per_turn);
            // Rule R23; a carrier outside a city repairs its cargo next to any enemy
            if (!has_own_city(tiles, state, unit->player, unit->location) || !is_besieged(tiles, state, unit->player, unit->location)) {
                unit->hit_points = std::min(unit_type.hit_points, unit->hit_points + unit_type.repair_per_turn);
            }
            unit->ammunition      = unit_type.ranged_attack_ammo;
        } else if (is_aircraft(unit_type) && !unit->moved) {
            --unit->fuel;
            if (unit->fuel <= 0) {
                destroy_unit(context, id, Event_cause::out_of_fuel, no_player);
                continue;
            }
        }

        unit->move_points   = get_mode_values(unit_type, unit->mode).move_points;
        unit->loading_count = 0;
        unit->shots_fired   = 0;
        unit->moved         = false;
        if ((unit->hit_points < ((unit_type.hit_points * 3) / 4)) && (state.random.uniform(2) == 0)) {
            ++unit->hit_points;
        }

        if (unit->pause_turns_left > 0) {
            --unit->pause_turns_left;
        }
        if (produces) {
            produce(context, id);
        }
        advance_building(context, id);
    }
}

}

void begin_turn(const Tiles& tiles, Game_state& state, std::vector<Game_event>& events)
{
    Rule_context context{.tiles = tiles, .state = state, .events = events};
    for (;;) {
        update_units_of_current_player(context);
        eliminate_players(context);
        if (!must_skip_current_player(state)) {
            return;
        }
        advance_player(context);
        if (state.winner != no_player) {
            return;
        }
    }
}

} // namespace power_deluxe

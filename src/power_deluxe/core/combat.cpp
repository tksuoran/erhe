#include "combat.hpp"

#include "building.hpp"
#include "game_state.hpp"
#include "movement.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"
#include "vision.hpp"

#include <algorithm>
#include <array>
#include <limits>
#include <utility>
#include <vector>

namespace power_deluxe {

namespace {

class Fighter
{
public:
    unit_id_t id               {no_unit_id};
    int       hit_points_before{0};
    int       participant      {0}; // its index in the Battle_log
};

// What the event of the attack tells of it; stays empty with Battle_detail::none
class Battle_log
{
public:
    std::vector<Battle_participant> participants;
    std::vector<Strike>             strikes;
};

static_assert(max_strike_count == (battle_round_count * 2 * max_stack_size * max_stack_size));

auto get_attack_index(const Unit_type& unit_type) -> std::size_t
{
    return (unit_type.battle_type == Battle_type::bit_city) ? std::size_t{Battle_type::bit_ground} : std::size_t{unit_type.battle_type};
}

[[nodiscard]] auto add_fighter(const Rule_context& context, const Unit& unit, const Battle_side_index side, Battle_log& log) -> Fighter
{
    const int participant = static_cast<int>(log.participants.size());
    if (context.battle_detail == Battle_detail::strikes) {
        log.participants.push_back(
            Battle_participant{.unit = unit.id, .unit_type = unit.type, .side = side, .seen_by = get_witness_mask(context.tiles, context.state, unit)}
        );
    }
    return Fighter{.id = unit.id, .hit_points_before = unit.hit_points, .participant = participant};
}

[[nodiscard]] auto collect_fighters(
    const Rule_context&     context,
    const Tile_coordinate   position,
    const Battle_side_index side,
    Battle_log&             log
) -> std::vector<Fighter>
{
    std::vector<Fighter> fighters;
    for (const Unit& unit : context.state.units) {
        if ((unit.location == position) && (unit.carrier == no_unit_id)) {
            fighters.push_back(add_fighter(context, unit, side, log));
        }
    }
    return fighters;
}

// roll() is the integer part of x / divisor for x uniform in [numerator, 4 * numerator): equal steps over [v / 4, v)
auto get_roll_divisor(const int denominator) -> int
{
    return 4 * denominator;
}

[[nodiscard]] auto get_cause(const Attack_kind kind) -> Event_cause
{
    return (kind == Attack_kind::ranged) ? Event_cause::ranged_attack : Event_cause::combat;
}

void destroy_in_combat(Rule_context& context, const Attack_kind kind, const unit_id_t striker_id, const unit_id_t target_id)
{
    const Unit* target            = context.state.find_unit(target_id);
    const int   target_hit_points = context.tiles.get_unit_type(target->type).hit_points;
    Unit*       striker           = context.state.find_unit(striker_id);
    if ((target_hit_points >= context.tiles.get_unit_type(striker->type).hit_points) && (striker->experience < max_experience)) {
        ++striker->experience;
    }
    destroy_unit(context, target_id, get_cause(kind), striker->player);
}

void strike(Rule_context& context, const Attack_kind kind, const Fighter& striker_fighter, const Fighter& target_fighter, Battle_log& log)
{
    const unit_id_t     striker_id = striker_fighter.id;
    const unit_id_t     target_id  = target_fighter.id;
    Game_state&         state    = context.state;
    const Unit&         striker  = *state.find_unit(striker_id);
    Unit&               target   = *state.find_unit(target_id);
    const Strike_values values   = get_strike_values(context.tiles, state.map, striker, target, kind);
    const int           attack   = roll(state.random, values.attack_numerator,  values.attack_denominator);
    const int           defense  = roll(state.random, values.defense_numerator, values.defense_denominator);
    const int           damage   = std::max(0, attack - defense);
    if (context.battle_detail == Battle_detail::strikes) {
        log.strikes.push_back(Strike{.striker = striker_fighter.participant, .target = target_fighter.participant, .damage = damage});
    }
    if (damage == 0) {
        return;
    }
    const Tile_coordinate location = target.location;
    target.hit_points -= damage;
    if ((target.hit_points <= 0) && !is_city(context.tiles, target)) {
        destroy_in_combat(context, kind, striker_id, target_id);
    }
    // The target itself, or a city that lost its last defender
    const Unit* city = find_undefended_city(context.tiles, state, location);
    if (city != nullptr) {
        destroy_in_combat(context, kind, striker_id, city->id);
    }
}

void add_damage_events(Rule_context& context, const Attack_kind kind, const std::vector<Fighter>& fighters, const int opponent)
{
    for (const Fighter& fighter : fighters) {
        const Unit& unit = *context.state.find_unit(fighter.id);
        if (unit.hit_points < fighter.hit_points_before) {
            Game_event& event = add_unit_event(context, Event_type::unit_damaged, unit);
            event.cause        = get_cause(kind);
            event.other_player = opponent;
            event.amount       = fighter.hit_points_before - unit.hit_points;
        }
    }
}

}

auto to_battle_unit(const Unit& unit) -> Battle_unit
{
    return Battle_unit{.type = unit.type, .experience = unit.experience, .hit_points = unit.hit_points, .mode = unit.mode};
}

auto get_strike_factors(
    const Tiles&        tiles,
    const Battle_unit&  striker,
    const Battle_unit&  target,
    const Terrain_type& target_terrain,
    const Attack_kind   kind
) -> Strike_factors
{
    const Unit_type& striker_type      = tiles.get_unit_type(striker.type);
    const Unit_type& target_type       = tiles.get_unit_type(target.type);
    const bool       is_light_ground   = (target_type.move_type_bits & (1u << Movement_type::bit_light_ground)) != 0u;
    const bool       has_terrain_bonus = !is_aircraft(target_type) && (target_type.city_size == 0);
    constexpr int    neutral           = Strike_factors::neutral_modifier;
    return Strike_factors{
        .attack                = striker_type.attack[get_attack_index(target_type)],
        .attack_experience     = striker.experience,
        .light_ground_modifier = is_light_ground                ? striker_type.city_light_ground_modifier : neutral,
        .city_modifier         = (target_terrain.city_size > 0) ? striker_type.city_attack_modifier       : neutral,
        .ranged_modifier       = (kind == Attack_kind::ranged)  ? striker_type.ranged_attack_modifier     : neutral,
        .attack_mode_modifier  = (striker.mode == Unit_mode::low) ? striker_type.stealth_attack           : neutral,
        .defense               = target_type.defense[get_attack_index(striker_type)],
        .defense_experience    = target.experience,
        .terrain_modifier      = has_terrain_bonus              ? target_terrain.defence_bonus            : neutral,
        .defense_mode_modifier = (target.mode == Unit_mode::low)  ? target_type.stealth_defense           : neutral
    };
}

auto get_strike_values(const Strike_factors& factors) -> Strike_values
{
    Strike_values values{
        .attack_numerator  = factors.attack * factors.attack_experience * factors.light_ground_modifier * factors.city_modifier,
        .defense_numerator = factors.defense * factors.defense_experience * factors.terrain_modifier
    };
    // The draws of roll() depend on the numerator, so a neutral factor must not be in it
    const auto multiply = [](const int modifier, int& numerator, int& denominator) -> void {
        if (modifier != Strike_factors::neutral_modifier) {
            numerator   *= modifier;
            denominator *= Strike_factors::neutral_modifier;
        }
    };
    multiply(factors.ranged_modifier,       values.attack_numerator,  values.attack_denominator);
    multiply(factors.attack_mode_modifier,  values.attack_numerator,  values.attack_denominator);
    multiply(factors.defense_mode_modifier, values.defense_numerator, values.defense_denominator);
    return values;
}

auto get_strike_values(const Tiles& tiles, const Map& map, const Unit& striker, const Unit& target, const Attack_kind kind) -> Strike_values
{
    return get_strike_values(
        get_strike_factors(tiles, to_battle_unit(striker), to_battle_unit(target), get_terrain_type_at(tiles, map, target.location), kind)
    );
}

auto get_city_state(const Tiles& tiles, const Game_state& state, const Tile_coordinate position) -> City_state
{
    return (find_city_unit(tiles, state, position) != nullptr) ? City_state::owned : City_state::free;
}

auto can_strike(const Unit_type& striker_type, const Terrain_type& striker_terrain, const City_state striker_city) -> bool
{
    return
        ((striker_type.flags & (1u << Unit_flags::bit_city_defense)) != 0u) ||
        (striker_terrain.city_size <= 0) ||
        (striker_city == City_state::free);
}

auto can_strike_from(const Tiles& tiles, const Game_state& state, const Unit_type& striker_type, const Tile_coordinate position) -> bool
{
    return can_strike(striker_type, get_terrain_type_at(tiles, state.map, position), get_city_state(tiles, state, position));
}

auto has_ranged_attack(const Unit_type& unit_type, const Unit_mode mode) -> bool
{
    return (get_mode_values(unit_type, mode).range > 1) && (unit_type.ranged_attack_count_per_turn > 0);
}

auto is_in_firing_range(const Unit_type& unit_type, const Unit_mode mode, const int distance) -> bool
{
    return has_ranged_attack(unit_type, mode) && (distance > 1) && (distance <= get_mode_values(unit_type, mode).range);
}

auto get_shots_left(const Unit_type& unit_type, const Unit& unit) -> int
{
    const int ammunition = (unit_type.ranged_attack_ammo > 0) ? unit.ammunition : std::numeric_limits<int>::max();
    return has_ranged_attack(unit_type, unit.mode) ? std::max(0, std::min(unit_type.ranged_attack_count_per_turn - unit.shots_fired, ammunition)) : 0;
}

auto get_shots_in_turn(const Unit_type& unit_type, const Unit_mode mode) -> int
{
    return get_shots_left(unit_type, Unit{.ammunition = unit_type.ranged_attack_ammo, .mode = mode});
}

auto roll(Random& random, const int numerator, const int denominator) -> int
{
    if (numerator <= 0) {
        return 0;
    }
    return (numerator + random.uniform(3 * numerator)) / get_roll_divisor(denominator);
}

void count_rolls(const int numerator, const int denominator, std::vector<int64_t>& out_counts)
{
    if (numerator <= 0) {
        out_counts.assign(1, 1);
        return;
    }
    const int divisor   = get_roll_divisor(denominator);
    const int draws_end = 4 * numerator;
    out_counts.assign(static_cast<std::size_t>((draws_end - 1) / divisor) + 1, 0);
    for (std::size_t result = 0; result < out_counts.size(); ++result) {
        const int first = std::max(numerator, static_cast<int>(result) * divisor);
        const int end   = std::min(draws_end, (static_cast<int>(result) + 1) * divisor);
        out_counts[result] = std::max(0, end - first);
    }
}

void attack(Rule_context& context, const unit_id_t unit_id, const Tile_coordinate target)
{
    Game_state&                         state = context.state;
    Unit&                               unit  = *state.find_unit(unit_id);
    Battle_log                          log;
    std::array<std::vector<Fighter>, 2> sides{
        collect_fighters(context, unit.location, Battle_side_index::attacker, log),
        collect_fighters(context, target,        Battle_side_index::defender, log)
    };
    const std::array<int, 2> players{unit.player, state.find_unit(sides[1].front().id)->player};

    unit.move_points -= get_move_cost(context.tiles, state, unit, target);
    unit.moved        = true;
    Game_event& event = add_unit_event(context, Event_type::attack, unit);
    event.other_player   = players[1];
    event.other_location = target;
    const std::size_t event_index = context.events.size() - 1;

    for (int battle_round = 0; battle_round < battle_round_count; ++battle_round) {
        for (std::size_t side = 0; side < 2; ++side) {
            std::vector<Fighter>& targets = sides[1 - side];
            for (const Fighter& striker : sides[side]) {
                const Unit& unit_to_strike = *state.find_unit(striker.id);
                if (!can_strike_from(context.tiles, state, context.tiles.get_unit_type(unit_to_strike.type), unit_to_strike.location)) {
                    continue;
                }
                for (const Fighter& struck : targets) {
                    if (state.find_unit(struck.id) != nullptr) { // a city can fall with its last defender
                        strike(context, Attack_kind::close, striker, struck, log);
                    }
                }
                std::erase_if(targets, [&state](const Fighter& fighter) -> bool { return state.find_unit(fighter.id) == nullptr; });
            }
        }
        if (sides[0].empty() || sides[1].empty()) {
            break;
        }
    }
    add_damage_events(context, Attack_kind::close, sides[0], players[1]);
    add_damage_events(context, Attack_kind::close, sides[1], players[0]);
    context.events[event_index].participants = std::move(log.participants);
    context.events[event_index].strikes      = std::move(log.strikes);
}

namespace {

[[nodiscard]] auto has_own_unit_at(const Game_state& state, const int player, const Tile_coordinate position) -> bool
{
    return std::any_of(
        state.units.begin(),
        state.units.end(),
        [player, position](const Unit& unit) -> bool { return (unit.player == player) && (unit.location == position); }
    );
}

[[nodiscard]] auto check_has_ranged_attack(const Unit& unit, const Unit_type& unit_type) -> Command_result
{
    if (unit.carrier != no_unit_id) {
        return Command_result::unit_is_carried;
    }
    return has_ranged_attack(unit_type, unit.mode) ? Command_result::ok : Command_result::no_ranged_attack;
}

// For a unit with a ranged attack
[[nodiscard]] auto check_ready_to_fire(const Tiles& tiles, const Game_state& state, const Unit& unit, const Unit_type& unit_type) -> Command_result
{
    if (state.turn <= state.parameters.protection_turn_count) {
        return Command_result::protection_in_force;
    }
    if (!can_strike_from(tiles, state, unit_type, unit.location)) {
        return Command_result::no_fire_from_city;
    }
    if (unit.shots_fired >= unit_type.ranged_attack_count_per_turn) {
        return Command_result::no_shot_left;
    }
    if ((unit_type.ranged_attack_ammo > 0) && (unit.ammunition <= 0)) {
        return Command_result::out_of_ammunition;
    }
    return Command_result::ok;
}

// The answer is the same whether an enemy that the player does not see is in the target or not
[[nodiscard]] auto check_ranged_attack(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate target) -> Command_result
{
    const Unit_type&     unit_type  = tiles.get_unit_type(unit.type);
    const Command_result type_check = check_has_ranged_attack(unit, unit_type);
    if (type_check != Command_result::ok) {
        return type_check;
    }
    if (!state.map.contains(target)) {
        return Command_result::target_not_on_map;
    }
    if (!is_in_firing_range(unit_type, unit.mode, state.map.distance(unit.location, target))) {
        return Command_result::target_not_in_range;
    }
    const Command_result ready_check = check_ready_to_fire(tiles, state, unit, unit_type);
    if (ready_check != Command_result::ok) {
        return ready_check;
    }
    if (!state.known_terrain[static_cast<std::size_t>(unit.player)].is_known(target)) {
        return Command_result::target_not_explored;
    }
    return has_own_unit_at(state, unit.player, target) ? Command_result::own_unit_in_target : Command_result::ok;
}

void damage_terrain(Rule_context& context, const unit_id_t unit_id, const Tile_coordinate target)
{
    const Tiles&        tiles    = context.tiles;
    Game_state&         state    = context.state;
    const Unit&         unit     = *state.find_unit(unit_id);
    const terrain_t     terrain  = tiles.get_terrain_from_tile(state.map.get_terrain_tile(target));
    const int           attack   = get_terrain_attack(tiles.get_unit_type(unit.type), unit.experience);
    const int           strength = get_terrain_strength(tiles, terrain);
    if ((strength == 0) || (attack <= 0) || (state.random.uniform(attack) < strength)) {
        return;
    }
    const terrain_t damaged = tiles.get_terrain_type(terrain).damaged_version;
    change_terrain(context, target, damaged);
    context.events.push_back(
        Game_event{
            .type          = Event_type::terrain_damaged,
            .player        = unit.player,
            .location      = target,
            .amount        = damaged,
            .seen_by       = get_hex_witness_mask(tiles, state, target),
            .other_seen_by = get_witness_mask(tiles, state, unit)
        }
    );
}

}

auto get_terrain_attack(const Unit_type& unit_type, const int experience) -> int
{
    return unit_type.attack[Battle_type::bit_ground] * (experience + 10);
}

auto get_terrain_strength(const Tiles& tiles, const terrain_t terrain) -> int
{
    const Terrain_type& type = tiles.get_terrain_type(terrain);
    return (type.damaged_version != terrain) ? (type.strength * 10) : 0; // a fortress has a strength and becomes itself
}

auto get_terrain_damage_chance(const Tiles& tiles, const Unit_type& unit_type, const int experience, const terrain_t terrain) -> double
{
    const int attack   = get_terrain_attack(unit_type, experience);
    const int strength = get_terrain_strength(tiles, terrain);
    return ((strength > 0) && (attack > strength)) ? (static_cast<double>(attack - strength) / static_cast<double>(attack)) : 0.0;
}

auto check_fire(const Tiles& tiles, const Game_state& state, const Unit& unit) -> Command_result
{
    const Unit_type&     unit_type  = tiles.get_unit_type(unit.type);
    const Command_result type_check = check_has_ranged_attack(unit, unit_type);
    return (type_check == Command_result::ok) ? check_ready_to_fire(tiles, state, unit, unit_type) : type_check;
}

auto execute_command(Rule_context& context, const int player, const Ranged_attack_command& command) -> Command_result
{
    Game_state&          state      = context.state;
    Unit* const          unit       = state.find_unit(command.unit);
    const Command_result unit_check = check_own_unit(unit, player);
    if (unit_check != Command_result::ok) {
        return unit_check;
    }
    const Command_result check = check_ranged_attack(context.tiles, state, *unit, command.target);
    if (check != Command_result::ok) {
        return check;
    }

    end_building(context, *unit, Event_cause::new_order);
    Battle_log           log;
    const Fighter        striker  = add_fighter(context, *unit, Battle_side_index::attacker, log);
    std::vector<Fighter> targets  = collect_fighters(context, command.target, Battle_side_index::defender, log);
    const bool           is_empty = targets.empty();
    const int            opponent = is_empty ? no_player : state.find_unit(targets.front().id)->player;
    const uint32_t       seen_by  = get_witness_mask(context.tiles, state, *unit); // before the shot, which can destroy who sees the unit
    const std::size_t    first    = context.events.size();

    ++unit->shots_fired;
    if (context.tiles.get_unit_type(unit->type).ranged_attack_ammo > 0) {
        --unit->ammunition;
    }
    Game_event& event = add_unit_event(context, Event_type::ranged_attack, *unit);
    event.other_player   = opponent;
    event.other_location = command.target;
    for (const Fighter& target : targets) {
        if (state.find_unit(target.id) != nullptr) { // a city can fall with its last defender
            strike(context, Attack_kind::ranged, striker, target, log);
        }
    }
    std::erase_if(targets, [&state](const Fighter& fighter) -> bool { return state.find_unit(fighter.id) == nullptr; });
    add_damage_events(context, Attack_kind::ranged, targets, player);

    context.events[first].participants = std::move(log.participants);
    context.events[first].strikes      = std::move(log.strikes);
    for (std::size_t i = first; i < context.events.size(); ++i) {
        if (context.events[i].cause == Event_cause::ranged_attack) {
            context.events[i].other_seen_by = seen_by;
        }
    }
    if (is_empty) {
        damage_terrain(context, command.unit, command.target);
    }
    return Command_result::ok;
}

} // namespace power_deluxe

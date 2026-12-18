#include "combat.hpp"

#include "game_state.hpp"
#include "movement.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <array>
#include <vector>

namespace hextiles {

namespace {

class Fighter
{
public:
    unit_id_t id               {no_unit_id};
    int       hit_points_before{0};
};

auto get_attack_index(const Unit_type& unit_type) -> std::size_t
{
    return (unit_type.battle_type == Battle_type::bit_city) ? std::size_t{Battle_type::bit_ground} : std::size_t{unit_type.battle_type};
}

void collect_fighters(const Game_state& state, const Tile_coordinate position, std::vector<Fighter>& out_fighters)
{
    out_fighters.clear();
    for (const Unit& unit : state.units) {
        if ((unit.location == position) && (unit.carrier == no_unit_id)) {
            out_fighters.push_back(Fighter{.id = unit.id, .hit_points_before = unit.hit_points});
        }
    }
}

auto to_battle_unit(const Unit& unit) -> Battle_unit
{
    return Battle_unit{.type = unit.type, .experience = unit.experience, .hit_points = unit.hit_points};
}

// roll() is the integer part of x / divisor for x uniform in [numerator, 4 * numerator): equal steps over [v / 4, v)
auto get_roll_divisor(const int denominator) -> int
{
    return 4 * denominator;
}

void destroy_in_combat(Rule_context& context, const unit_id_t striker_id, const unit_id_t target_id)
{
    const Unit* target            = context.state.find_unit(target_id);
    const int   target_hit_points = context.tiles.get_unit_type(target->type).hit_points;
    Unit*       striker           = context.state.find_unit(striker_id);
    if ((target_hit_points >= context.tiles.get_unit_type(striker->type).hit_points) && (striker->experience < max_experience)) {
        ++striker->experience;
    }
    destroy_unit(context, target_id, Event_cause::combat, striker->player);
}

void strike(Rule_context& context, const unit_id_t striker_id, const unit_id_t target_id)
{
    Game_state&         state    = context.state;
    const Unit&         striker  = *state.find_unit(striker_id);
    Unit&               target   = *state.find_unit(target_id);
    const Strike_values values   = get_strike_values(context.tiles, state.map, striker, target);
    const int           attack   = roll(state.random, values.attack_numerator,  Strike_values::attack_denominator);
    const int           defense  = roll(state.random, values.defense_numerator, Strike_values::defense_denominator);
    if (attack <= defense) {
        return;
    }
    const Tile_coordinate location = target.location;
    target.hit_points -= attack - defense;
    if ((target.hit_points <= 0) && !is_city(context.tiles, target)) {
        destroy_in_combat(context, striker_id, target_id);
    }
    // The target itself, or a city that lost its last defender
    const Unit* city = find_undefended_city(context.tiles, state, location);
    if (city != nullptr) {
        destroy_in_combat(context, striker_id, city->id);
    }
}

void add_damage_events(Rule_context& context, const std::vector<Fighter>& fighters, const int opponent)
{
    for (const Fighter& fighter : fighters) {
        const Unit& unit = *context.state.find_unit(fighter.id);
        if (unit.hit_points < fighter.hit_points_before) {
            Game_event& event = add_unit_event(context, Event_type::unit_damaged, unit);
            event.cause        = Event_cause::combat;
            event.other_player = opponent;
            event.amount       = fighter.hit_points_before - unit.hit_points;
        }
    }
}

}

auto get_strike_factors(
    const Tiles&        tiles,
    const Battle_unit&  striker,
    const Battle_unit&  target,
    const Terrain_type& target_terrain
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
        .defense               = target_type.defense[get_attack_index(striker_type)],
        .defense_experience    = target.experience,
        .terrain_modifier      = has_terrain_bonus              ? target_terrain.defence_bonus            : neutral
    };
}

auto get_strike_values(const Strike_factors& factors) -> Strike_values
{
    return Strike_values{
        .attack_numerator  = factors.attack * factors.attack_experience * factors.light_ground_modifier * factors.city_modifier,
        .defense_numerator = factors.defense * factors.defense_experience * factors.terrain_modifier
    };
}

auto get_strike_values(const Tiles& tiles, const Map& map, const Unit& striker, const Unit& target) -> Strike_values
{
    return get_strike_values(
        get_strike_factors(tiles, to_battle_unit(striker), to_battle_unit(target), get_terrain_type_at(tiles, map, target.location))
    );
}

auto can_strike(const Unit_type& striker_type, const Terrain_type& striker_terrain) -> bool
{
    return ((striker_type.flags & (1u << Unit_flags::bit_city_defense)) != 0u) || (striker_terrain.city_size <= 0);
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
    std::array<std::vector<Fighter>, 2> sides;
    collect_fighters(state, unit.location, sides[0]);
    collect_fighters(state, target,        sides[1]);
    const std::array<int, 2> players{unit.player, state.find_unit(sides[1].front().id)->player};

    unit.move_points -= get_move_cost(context.tiles, state, unit, target);
    unit.moved        = true;
    Game_event& event = add_unit_event(context, Event_type::attack, unit);
    event.other_player   = players[1];
    event.other_location = target;

    for (int battle_round = 0; battle_round < battle_round_count; ++battle_round) {
        for (std::size_t side = 0; side < 2; ++side) {
            std::vector<Fighter>& targets = sides[1 - side];
            for (const Fighter& striker : sides[side]) {
                const Unit& unit_to_strike = *state.find_unit(striker.id);
                if (!can_strike(context.tiles.get_unit_type(unit_to_strike.type), get_terrain_type_at(context.tiles, state.map, unit_to_strike.location))) {
                    continue;
                }
                for (const Fighter& struck : targets) {
                    if (state.find_unit(struck.id) != nullptr) { // a city can fall with its last defender
                        strike(context, striker.id, struck.id);
                    }
                }
                std::erase_if(targets, [&state](const Fighter& fighter) -> bool { return state.find_unit(fighter.id) == nullptr; });
            }
        }
        if (sides[0].empty() || sides[1].empty()) {
            break;
        }
    }
    add_damage_events(context, sides[0], players[1]);
    add_damage_events(context, sides[1], players[0]);
}

} // namespace hextiles

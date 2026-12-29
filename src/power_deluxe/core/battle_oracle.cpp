#include "battle_oracle.hpp"

#include "rule_helpers.hpp"
#include "tiles.hpp"

#include "erhe_verify/verify.hpp"

#include <algorithm>
#include <utility>

namespace power_deluxe {

namespace {

const Tile_coordinate attacker_hex{0, 0};
const Tile_coordinate defender_hex{0, 1};

// A city with no hit points left that has lost its defenders falls as one with a single hit point: by any damage
auto get_start_hit_points(const Battle_unit& unit) -> std::size_t
{
    return static_cast<std::size_t>(std::max(1, unit.hit_points));
}

void start_alive(const Battle_unit& unit, std::vector<double>& alive, std::vector<double>& stopped)
{
    const std::size_t hit_points = get_start_hit_points(unit);
    alive  .assign(hit_points + 1, 0.0);
    stopped.assign(hit_points + 1, 0.0);
    alive[hit_points] = 1.0;
}

auto get_sum(const std::vector<double>& values) -> double
{
    double sum = 0.0;
    for (const double value : values) {
        sum += value;
    }
    return sum;
}

// Returns the probability that the strike destroys the target
auto apply_strike(const Strike_prediction& strike, std::vector<double>& alive) -> double
{
    if (!strike.can_strike) {
        return 0.0;
    }
    double destroyed = 0.0;
    // Damage only lowers hit points, so going up from the lowest reads each entry before it is added to
    for (std::size_t hit_points = 1; hit_points < alive.size(); ++hit_points) {
        const double probability = alive[hit_points];
        alive[hit_points] = 0.0;
        if (probability == 0.0) {
            continue;
        }
        for (std::size_t damage = 0; damage < strike.damage.size(); ++damage) {
            const double part = probability * strike.damage[damage];
            if (damage >= hit_points) {
                destroyed += part;
            } else {
                alive[hit_points - damage] += part;
            }
        }
    }
    return destroyed;
}

void add_scaled(const std::vector<double>& values, const double scale, std::vector<double>& sum)
{
    for (std::size_t i = 0; i < values.size(); ++i) {
        sum[i] += scale * values[i];
    }
}

// Of a battle that has ended, or goes on with the opponent alive
void set_side_state(
    const std::vector<double>& stopped,
    const std::vector<double>& alive,
    const double               opponent_alive,
    const double               destroyed,
    Duel_side_state&           out
)
{
    out.hit_points.assign(stopped.begin(), stopped.end());
    add_scaled(alive, opponent_alive, out.hit_points);
    out.hit_points[0]       = destroyed;
    out.destroyed           = destroyed;
    out.expected_hit_points = 0.0;
    for (std::size_t hit_points = 1; hit_points < out.hit_points.size(); ++hit_points) {
        out.expected_hit_points += static_cast<double>(hit_points) * out.hit_points[hit_points];
    }
}

// lost_hit_points: the expected ones of a survivor, 0 where the unit is destroyed
auto get_loss(const Unit_type& unit_type, const double destroyed, const double lost_hit_points) -> Production_loss
{
    ERHE_VERIFY(unit_type.hit_points > 0); // a type that is no unit of a game
    const double production_time = static_cast<double>(unit_type.production_time);
    return Production_loss{
        .destroyed = production_time * destroyed,
        .damaged   = production_time * lost_hit_points / static_cast<double>(unit_type.hit_points)
    };
}

// A sum and not a difference of expected values, so that a unit that can not be hurt loses exactly nothing
auto get_loss(const Unit_type& unit_type, const Duel_side_state& state) -> Production_loss
{
    const std::size_t start_hit_points = state.hit_points.size() - 1;
    double            lost_hit_points  = 0.0;
    for (std::size_t hit_points = 1; hit_points < start_hit_points; ++hit_points) {
        lost_hit_points += static_cast<double>(start_hit_points - hit_points) * state.hit_points[hit_points];
    }
    return get_loss(unit_type, state.destroyed, lost_hit_points);
}

void start_estimate(const Battle_side& side, Battle_side_estimate& out)
{
    out.destroyed = 0.0;
    out.loss      = Production_loss{};
    out.units.assign(side.units.size(), Battle_unit_estimate{});
}

void add_units(const Battle_side& side, const int player, const Tile_coordinate location, std::vector<Unit>& units)
{
    for (const Battle_unit& unit : side.units) {
        units.push_back(
            Unit{
                .id         = static_cast<unit_id_t>(units.size() + 1),
                .player     = player,
                .type       = unit.type,
                .location   = location,
                .experience = unit.experience,
                .hit_points = unit.hit_points,
                .mode       = unit.mode
            }
        );
    }
}

// The damage is first summed as hit points
void add_sample(const Game_state& state, const Battle_side& side, const unit_id_t first_id, Battle_side_estimate& out)
{
    bool is_destroyed = true;
    for (std::size_t i = 0; i < out.units.size(); ++i) {
        const Unit* unit = state.find_unit(first_id + static_cast<unit_id_t>(i));
        if (unit == nullptr) {
            out.units[i].destroyed += 1.0;
            continue;
        }
        is_destroyed = false;
        out.units[i].expected_hit_points += static_cast<double>(std::max(0, unit->hit_points));
        out.units[i].loss.damaged        += static_cast<double>(side.units[i].hit_points - unit->hit_points);
    }
    if (is_destroyed) {
        out.destroyed += 1.0;
    }
}

void finish_estimate(const Tiles& tiles, const Battle_side& side, const int sample_count, Battle_side_estimate& out)
{
    const double scale = 1.0 / static_cast<double>(sample_count);
    out.destroyed *= scale;
    for (std::size_t i = 0; i < out.units.size(); ++i) {
        Battle_unit_estimate& unit = out.units[i];
        unit.destroyed           *= scale;
        unit.expected_hit_points *= scale;
        unit.loss = get_loss(tiles.get_unit_type(side.units[i].type), unit.destroyed, scale * unit.loss.damaged);
        out.loss.destroyed += unit.loss.destroyed;
        out.loss.damaged   += unit.loss.damaged;
    }
}

}

auto make_new_battle_unit(const Tiles& tiles, const unit_t type) -> Battle_unit
{
    return Battle_unit{.type = type, .experience = initial_experience, .hit_points = tiles.get_unit_type(type).hit_points};
}

auto Production_loss::get_total() const -> double
{
    return destroyed + damaged;
}

auto Duel_prediction::get_rounds() const -> std::span<const Duel_round_state>
{
    return std::span<const Duel_round_state>{round_storage.data(), round_count};
}

auto Duel_prediction::get_result() const -> const Duel_round_state&
{
    return get_rounds().back();
}

Battle_oracle::Battle_oracle(const Tiles& tiles)
    : m_tiles{tiles}
{
    m_state.map.reset(2, 2);
    m_state.players.resize(2);
}

void Battle_oracle::predict_strike(
    const Battle_unit& striker,
    const Battle_unit& target,
    const terrain_t    striker_terrain,
    const City_state   striker_city,
    const terrain_t    target_terrain,
    const Attack_kind  kind,
    Strike_prediction& out
)
{
    const Unit_type& striker_type = m_tiles.get_unit_type(striker.type);
    out.can_strike = can_strike(striker_type, m_tiles.get_terrain_type(striker_terrain), striker_city) && ((kind == Attack_kind::close) || has_ranged_attack(striker_type, striker.mode));
    out.factors    = get_strike_factors(m_tiles, striker, target, m_tiles.get_terrain_type(target_terrain), kind);
    out.values     = get_strike_values(out.factors);
    count_rolls(out.values.attack_numerator,  out.values.attack_denominator,  m_attack_counts);
    count_rolls(out.values.defense_numerator, out.values.defense_denominator, m_defense_counts);

    int64_t attack_draws  = 0;
    int64_t defense_draws = 0;
    for (const int64_t count : m_attack_counts) {
        attack_draws += count;
    }
    for (const int64_t count : m_defense_counts) {
        defense_draws += count;
    }
    const double scale = 1.0 / (static_cast<double>(attack_draws) * static_cast<double>(defense_draws));
    out.damage.assign(m_attack_counts.size(), 0.0);
    for (std::size_t attack = 0; attack < m_attack_counts.size(); ++attack) {
        for (std::size_t defense = 0; defense < m_defense_counts.size(); ++defense) {
            const std::size_t damage = (attack > defense) ? (attack - defense) : 0;
            out.damage[damage] += scale * static_cast<double>(m_attack_counts[attack]) * static_cast<double>(m_defense_counts[defense]);
        }
    }
}

// As long as both live, the damage to one says nothing about the damage to the other, so the probability of a pair
// of hit points is the product of two distributions (doc/power_deluxe.md "Battle oracle").
void Battle_oracle::predict(const Duel& duel, Duel_prediction& out_prediction)
{
    const bool is_ranged = duel.kind == Attack_kind::ranged;
    predict_strike(duel.attacker, duel.defender, duel.attacker_terrain, duel.attacker_city, duel.defender_terrain, duel.kind,          out_prediction.attacker_strike);
    predict_strike(duel.defender, duel.attacker, duel.defender_terrain, duel.defender_city, duel.attacker_terrain, Attack_kind::close, out_prediction.defender_strike);
    if (is_ranged) {
        out_prediction.defender_strike.can_strike = false;
    }
    out_prediction.round_count = static_cast<std::size_t>(is_ranged ? std::max(1, duel.shots) : battle_round_count);
    if (out_prediction.round_storage.size() < out_prediction.round_count) {
        out_prediction.round_storage.resize(out_prediction.round_count);
    }
    start_alive(duel.attacker, m_attacker_alive, m_attacker_stopped);
    start_alive(duel.defender, m_defender_alive, m_defender_stopped);

    double attacker_destroyed = 0.0;
    double defender_destroyed = 0.0;
    double attacker_alive     = 1.0;
    double defender_alive     = 1.0;
    for (Duel_round_state& round_state : std::span<Duel_round_state>{out_prediction.round_storage.data(), out_prediction.round_count}) {
        const double defender_falls = apply_strike(out_prediction.attacker_strike, m_defender_alive);
        add_scaled(m_attacker_alive, defender_falls, m_attacker_stopped);
        defender_destroyed += attacker_alive * defender_falls;
        defender_alive      = get_sum(m_defender_alive);

        const double attacker_falls = apply_strike(out_prediction.defender_strike, m_attacker_alive);
        add_scaled(m_defender_alive, attacker_falls, m_defender_stopped);
        attacker_destroyed += defender_alive * attacker_falls;
        attacker_alive      = get_sum(m_attacker_alive);

        set_side_state(m_attacker_stopped, m_attacker_alive, defender_alive, attacker_destroyed, round_state.attacker);
        set_side_state(m_defender_stopped, m_defender_alive, attacker_alive, defender_destroyed, round_state.defender);
    }

    const Duel_round_state& result = out_prediction.get_result();
    out_prediction.attacker_loss = get_loss(m_tiles.get_unit_type(duel.attacker.type), result.attacker);
    out_prediction.defender_loss = get_loss(m_tiles.get_unit_type(duel.defender.type), result.defender);
}

void Battle_oracle::add_shot_state(const Shot_state& state, std::vector<Shot_state>& states)
{
    const std::vector<Shot_state>::iterator i = std::find_if(
        states.begin(),
        states.end(),
        [&state](const Shot_state& other) -> bool {
            return (other.experience == state.experience) && (other.is_hex_empty == state.is_hex_empty) && (other.is_city_down == state.is_city_down);
        }
    );
    if (i != states.end()) {
        i->probability += state.probability;
    } else if (state.probability > 0.0) {
        states.push_back(state);
    }
}

void Battle_oracle::predict_shot(
    const Battle_unit&    attacker,
    const terrain_t       attacker_terrain,
    const City_state      attacker_city,
    const Battle_side&    target,
    Battle_side_estimate& out_estimate
)
{
    ERHE_VERIFY(!target.units.empty());
    start_estimate(target, out_estimate);
    const int            attacker_hit_points = m_tiles.get_unit_type(attacker.type).hit_points;
    Battle_unit_estimate* city               = nullptr;
    // A defended city without hit points falls with its last defender, also when the shot does nothing to the city
    const bool is_city_down = (target.units.size() > 1) && std::any_of(
        target.units.begin(),
        target.units.end(),
        [this](const Battle_unit& unit) -> bool { return (unit.hit_points <= 0) && (m_tiles.get_unit_type(unit.type).city_size > 0); }
    );
    m_shot_states.assign(1, Shot_state{.experience = attacker.experience, .is_city_down = is_city_down, .probability = 1.0});
    for (std::size_t i = 0; i < target.units.size(); ++i) {
        const Battle_unit&    unit       = target.units[i];
        const Unit_type&      unit_type  = m_tiles.get_unit_type(unit.type);
        const bool            is_city    = unit_type.city_size > 0;
        const std::size_t     hit_points = get_start_hit_points(unit);
        Battle_unit_estimate& estimate   = out_estimate.units[i];
        if (is_city) {
            city = &estimate;
            if (is_city_down) {
                continue; // no hit points to lose
            }
        }
        double lost_hit_points = 0.0;
        m_next_shot_states.clear();
        for (const Shot_state& state : m_shot_states) {
            Battle_unit striker = attacker;
            striker.experience = state.experience;
            predict_strike(striker, unit, attacker_terrain, attacker_city, target.terrain, Attack_kind::ranged, m_strike);
            double destroyed = 0.0;
            if (m_strike.can_strike) {
                for (std::size_t damage = 1; damage < m_strike.damage.size(); ++damage) {
                    const double probability = m_strike.damage[damage];
                    destroyed       += (damage >= hit_points) ? probability : 0.0;
                    lost_hit_points += (damage >= hit_points) ? 0.0 : (state.probability * probability * static_cast<double>(damage));
                }
            }
            estimate.destroyed           += state.probability * destroyed;
            estimate.expected_hit_points += state.probability * (1.0 - destroyed) * static_cast<double>(std::max(0, unit.hit_points));
            Shot_state hit  = state;
            Shot_state miss = state;
            hit .probability *= destroyed;
            miss.probability *= 1.0 - destroyed;
            if (is_city) {
                hit.is_city_down = true;
            } else {
                miss.is_hex_empty = false;
                if ((unit_type.hit_points >= attacker_hit_points) && (hit.experience < max_experience)) {
                    ++hit.experience;
                }
            }
            add_shot_state(hit,  m_next_shot_states);
            add_shot_state(miss, m_next_shot_states);
        }
        estimate.expected_hit_points -= lost_hit_points;
        estimate.loss                 = get_loss(unit_type, estimate.destroyed, lost_hit_points);
        std::swap(m_shot_states, m_next_shot_states);
    }
    // A city falls only when nobody else is left (rule R9)
    for (const Shot_state& state : m_shot_states) {
        const bool is_empty = state.is_hex_empty && ((city == nullptr) || state.is_city_down);
        out_estimate.destroyed += is_empty ? state.probability : 0.0;
    }
    if (city != nullptr) {
        city->destroyed = out_estimate.destroyed;
    }
    for (const Battle_unit_estimate& unit : out_estimate.units) {
        out_estimate.loss.destroyed += unit.loss.destroyed;
        out_estimate.loss.damaged   += unit.loss.damaged;
    }
}

void Battle_oracle::estimate(
    const Battle_side& attacker,
    const Battle_side& defender,
    const int          sample_count,
    const Random       random,
    Battle_estimate&   out_estimate
)
{
    ERHE_VERIFY(sample_count > 0);
    ERHE_VERIFY(!attacker.units.empty() && !defender.units.empty());

    start_estimate(attacker, out_estimate.attacker);
    start_estimate(defender, out_estimate.defender);
    m_units.clear();
    add_units(attacker, 0, attacker_hex, m_units);
    add_units(defender, 1, defender_hex, m_units);
    m_state.map.set_terrain_tile(attacker_hex, m_tiles.get_terrain_tile_from_terrain(attacker.terrain));
    m_state.map.set_terrain_tile(defender_hex, m_tiles.get_terrain_tile_from_terrain(defender.terrain));
    m_state.random = random;

    const unit_id_t attacker_id = m_units.front().id;
    const unit_id_t defender_id = attacker_id + static_cast<unit_id_t>(attacker.units.size());
    Rule_context    context{.tiles = m_tiles, .state = m_state, .events = m_events, .battle_detail = Battle_detail::none};
    for (int sample = 0; sample < sample_count; ++sample) {
        m_events.clear();
        m_state.units.assign(m_units.begin(), m_units.end());
        attack(context, attacker_id, defender_hex);
        add_sample(m_state, attacker, attacker_id, out_estimate.attacker);
        add_sample(m_state, defender, defender_id, out_estimate.defender);
    }
    finish_estimate(m_tiles, attacker, sample_count, out_estimate.attacker);
    finish_estimate(m_tiles, defender, sample_count, out_estimate.defender);
}

} // namespace power_deluxe

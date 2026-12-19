#include "bot.hpp"

#include "combat.hpp"
#include "movement.hpp"
#include "path_search.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"
#include "unit_orders.hpp"

#include <algorithm>
#include <limits>

namespace hextiles {

namespace {

constexpr int largest_group          = 6; // the neighbors of a hex
constexpr int largest_approach       = 12;
constexpr int longest_attack_series  = 4;
constexpr int low_hit_points_divisor = 2;

[[nodiscard]] auto has_ammunition(const Unit_type& type, const Unit& unit) -> bool
{
    return (type.ranged_attack_ammo == 0) || (unit.ammunition > 0);
}

}

auto Bot::get_worth(const Unit& unit) const -> double
{
    const Unit_type& type  = m_tiles.get_unit_type(unit.type);
    const double     worth = (type.city_size > 0) ? m_settings.city_worth : static_cast<double>(type.production_time);
    return worth + ((m_known.get_state().get_unit_count(unit.player) == 1) ? m_settings.last_unit_worth : 0.0);
}

void Bot::add_own(const Tile_coordinate location, Force& out_force) const
{
    const Game_state& state = m_known.get_state();
    out_force.units.clear();
    for (const Unit& unit : state.units) {
        if ((unit.player == m_player) && (unit.location == location) && (unit.carrier == no_unit_id)) {
            out_force.units.push_back(
                Valued_unit{
                    .unit  = to_battle_unit(unit),
                    .worth = get_worth(unit)
                }
            );
        }
    }
    out_force.terrain = m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(location));
    out_force.repair  = has_own_city(m_tiles, state, m_player, location) ? Repair::in_own_city : Repair::none;
}

// The unit without the others in its hex
void Bot::add_one(const Unit& unit, const terrain_t terrain, Force& out_force) const
{
    out_force.units.assign(
        1,
        Valued_unit{
            .unit  = to_battle_unit(unit),
            .worth = get_worth(unit)
        }
    );
    out_force.terrain = terrain;
    out_force.repair  = Repair::none;
}

void Bot::add_remembered(const Tile_coordinate location, Force& out_force) const
{
    const Game_state& state = m_known.get_state();
    out_force.units.clear();
    out_force.repair = Repair::none;
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const Enemy_note& note = entry.second;
        if (note.location != location) {
            continue;
        }
        const Unit_type& type  = m_tiles.get_unit_type(note.type);
        const double     worth = (type.city_size > 0) ? m_settings.city_worth : static_cast<double>(type.production_time);
        // The last one of its player as far as the player knows
        const std::ptrdiff_t count = std::count_if(
            m_enemies.get_notes().begin(),
            m_enemies.get_notes().end(),
            [&note](const std::pair<const unit_id_t, Enemy_note>& other) -> bool { return other.second.player == note.player; }
        );
        const bool is_last = (count == 1) && m_frontier.empty();
        out_force.units.push_back(
            Valued_unit{
                .unit  = Battle_unit{.type = note.type, .experience = initial_experience, .hit_points = m_enemies.get_hit_points(m_tiles, entry.first, note.type), .mode = note.mode},
                .worth = worth + (is_last ? m_settings.last_unit_worth : 0.0)
            }
        );
        if (type.city_size > 0) {
            out_force.repair = Repair::in_own_city;
        }
    }
    out_force.terrain = m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(location));
}

auto Bot::has_enemy_within(const Tile_coordinate position, const int distance) const -> bool
{
    const std::map<unit_id_t, Enemy_note>& notes = m_enemies.get_notes();
    return std::any_of(
        notes.begin(),
        notes.end(),
        [this, position, distance](const std::pair<const unit_id_t, Enemy_note>& entry) -> bool {
            return (m_tiles.get_unit_type(entry.second.type).city_size == 0) &&
                (m_known.get_state().map.distance(position, entry.second.location) <= distance);
        }
    );
}

auto Bot::can_attack_now(const Unit& unit, const Tile_coordinate target) const -> bool
{
    const Game_state& state = m_known.get_state();
    const Unit_type&  type  = m_tiles.get_unit_type(unit.type);
    return (unit.player == m_player) && (unit.carrier == no_unit_id) && !is_city(m_tiles, unit) && !m_done_units.contains(unit.id) &&
        (state.map.distance(unit.location, target) == 1) &&
        (unit.move_points >= get_move_cost(m_tiles, state, unit, target)) &&
        ((type.fuel == 0) || (unit.fuel > 0));
}

void Bot::add_attackers_near(const Tile_coordinate target)
{
    const Game_state& state = m_known.get_state();
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate position    = state.map.neighbor(target, direction);
        const std::size_t     force_count = m_attackers.empty() ? 0 : (m_attackers.back().force + 1);
        std::size_t           index       = 0; // in the force, in the order of add_own()
        bool                  is_used     = false;
        for (const Unit& unit : state.units) {
            if ((unit.player != m_player) || (unit.location != position) || (unit.carrier != no_unit_id)) {
                continue;
            }
            if (can_attack_now(unit, target)) {
                const int cost = get_move_cost(m_tiles, state, unit, target);
                m_attackers.push_back(
                    Attacker{.force = force_count, .unit = index, .attack_count = std::clamp(unit.move_points / std::max(1, cost), 1, longest_attack_series)}
                );
                m_attacker_ids.push_back(unit.id);
                is_used = true;
            }
            ++index;
        }
        if (is_used) {
            m_forces.resize(std::max(m_forces.size(), force_count + 1));
            add_own(position, m_forces[force_count]);
        }
    }
}

// Each has a force of its own, since nobody strikes back at the others in its hex
void Bot::add_shooters(const Tile_coordinate target)
{
    const Game_state& state = m_known.get_state();
    for (const Unit& unit : state.units) {
        const Unit_type& type = m_tiles.get_unit_type(unit.type);
        if (
            (unit.player != m_player) || m_done_units.contains(unit.id) || !fires(type) ||
            !is_in_firing_range(type, unit.mode, state.map.distance(unit.location, target)) || (check_fire(m_tiles, state, unit) != Command_result::ok)
        ) {
            continue;
        }
        const std::size_t force = m_attackers.empty() ? 0 : (m_attackers.back().force + 1);
        m_forces.resize(std::max(m_forces.size(), force + 1));
        add_one(unit, m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(unit.location)), m_forces[force]);
        m_attackers.push_back(Attacker{.force = force, .attack_count = get_shots_left(type, unit), .kind = Attack_kind::ranged});
        m_attacker_ids.push_back(unit.id);
    }
}

// The best attack or shot of all that are possible from where the units stand
auto Bot::next_attack() -> std::optional<Game_command>
{
    const Game_state& state = m_known.get_state();
    if (state.turn <= state.parameters.protection_turn_count) {
        return std::nullopt;
    }
    scan_map();
    m_targets.clear();
    for (const Unit& enemy : state.units) {
        if ((enemy.player != m_player) && (std::find(m_targets.begin(), m_targets.end(), enemy.location) == m_targets.end())) {
            m_targets.push_back(enemy.location);
        }
    }
    double                      best_value = 0.0;
    std::optional<Game_command> best;
    for (const Tile_coordinate target : m_targets) {
        m_attackers.clear();
        m_attacker_ids.clear();
        add_attackers_near(target);
        add_shooters(target);
        if (m_attackers.empty()) {
            continue;
        }
        add_remembered(target, m_target);
        const std::size_t force_count = m_attackers.back().force + 1;
        const Group_value group       = m_valuation.evaluate(std::span<const Force>{m_forces.data(), force_count}, m_attackers, m_target);
        const bool        is_shot     = m_attackers[group.first].kind == Attack_kind::ranged;
        const double      least_value = is_shot ? m_settings.least_shot_value : m_settings.least_value;
        if ((group.attack_count > 0) && (group.value > least_value) && (group.value > best_value)) {
            best_value     = group.value;
            m_pending_unit = m_attacker_ids[group.first];
            if (is_shot) {
                best = Ranged_attack_command{.unit = m_pending_unit, .target = target};
            } else {
                best = Move_command{.unit = m_pending_unit, .target = target};
            }
        }
    }
    return best;
}

auto Bot::is_threatened(const Unit& unit) -> bool
{
    const Game_state& state = m_known.get_state();
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const Enemy_note& note = entry.second;
        const Unit_type&  type = m_tiles.get_unit_type(note.type);
        if ((type.city_size > 0) || (state.map.distance(unit.location, note.location) > m_settings.threat_distance)) {
            continue;
        }
        m_forces.resize(std::max<std::size_t>(m_forces.size(), 1));
        m_forces[0].units.assign(
            1,
            Valued_unit{
                .unit  = Battle_unit{.type = note.type, .experience = initial_experience, .hit_points = m_enemies.get_hit_points(m_tiles, entry.first, note.type), .mode = note.mode},
                .worth = static_cast<double>(type.production_time)
            }
        );
        m_forces[0].terrain = Terrain_default;
        m_forces[0].repair  = Repair::none;
        add_one(unit, Terrain_default, m_target);
        m_attackers.assign(1, Attacker{});
        if (m_valuation.evaluate(std::span<const Force>{m_forces.data(), 1}, m_attackers, m_target).attack_count > 0) {
            return true;
        }
    }
    return false;
}

// The only unit that strikes for a city with an enemy near
auto Bot::is_needed_in_city(const Unit& unit) const -> bool
{
    const Game_state& state = m_known.get_state();
    if (!is_city_defender(m_tiles.get_unit_type(unit.type)) || !has_own_city(m_tiles, state, m_player, unit.location)) {
        return false;
    }
    const bool has_other = std::any_of(
        state.units.begin(),
        state.units.end(),
        [this, &unit](const Unit& other) -> bool {
            return (other.id != unit.id) && (other.location == unit.location) && (other.carrier == no_unit_id) &&
                is_city_defender(m_tiles.get_unit_type(other.type));
        }
    );
    return !has_other && has_enemy_within(unit.location, m_settings.threat_distance);
}

auto Bot::can_come_next_to(const Unit& unit, const Tile_coordinate target) -> bool
{
    return m_regions.can_come_next_to(m_known.get_state(), m_player, m_tiles.get_unit_type(unit.type).move_type_bits, unit.location, target);
}

auto Bot::fires(const Unit_type& type) const -> bool
{
    return (m_settings.fire == Fire_policy::when_it_pays) && has_ranged_attack(type, Unit_mode::normal); // the bot never hides
}

auto Bot::can_fire_from(const Unit& unit, const Tile_coordinate position) -> bool
{
    const Game_state& state       = m_known.get_state();
    const Unit_type&  type        = m_tiles.get_unit_type(unit.type);
    const bool        is_own_city = has_own_city(m_tiles, state, m_player, position);
    if (!can_enter_terrain(type, position) || !can_strike(type, get_terrain_type_at(m_tiles, state.map, position))) {
        return false;
    }
    const bool is_taken = !is_own_city && std::any_of(
        state.units.begin(), state.units.end(), [&unit, position](const Unit& other) -> bool { return (other.id != unit.id) && (other.location == position); }
    );
    if (is_taken || !m_regions.can_connect(state, m_player, type.move_type_bits, unit.location, position)) {
        return false;
    }
    const std::map<unit_id_t, Enemy_note>& notes = m_enemies.get_notes();
    return std::none_of(
        notes.begin(),
        notes.end(),
        [this, &state, position](const std::pair<const unit_id_t, Enemy_note>& entry) -> bool {
            return (m_tiles.get_unit_type(entry.second.type).city_size == 0) && (state.map.distance(position, entry.second.location) <= 1);
        }
    );
}

// The nearest one, and of these the one farthest from the target. Where nobody sees the target the unit has to see it itself.
auto Bot::find_firing_hex(const Unit& unit, const Tile_coordinate target) -> std::optional<Tile_coordinate>
{
    const Game_state& state = m_known.get_state();
    const Mode_values values = get_mode_values(m_tiles, unit);
    const int         range  = has_enemy_at(target) ? values.range : std::min(values.range, values.vision_range);
    if (range <= 1) {
        return std::nullopt;
    }
    std::optional<Tile_coordinate> best;
    uint64_t                       best_way = std::numeric_limits<uint64_t>::max();
    const int                      distance = state.map.distance(unit.location, target);
    if ((distance > 1) && (distance <= range) && can_fire_from(unit, unit.location)) {
        return unit.location;
    }
    for (int radius = range; radius > 1; --radius) {
        state.map.hex_circle(
            target, radius, radius,
            [&](const Tile_coordinate position) -> void {
                const uint64_t way = (m_settings.target == Target_policy::by_way)
                    ? m_routes.get_weight(position).value_or(std::numeric_limits<uint64_t>::max())
                    : static_cast<uint64_t>(state.map.distance(unit.location, position));
                if ((way < best_way) && can_fire_from(unit, position)) {
                    best     = position;
                    best_way = way;
                }
            }
        );
    }
    return best;
}

auto Bot::get_way_rounds(const Unit& unit, const Tile_coordinate target) -> std::optional<int>
{
    const Map& map = m_known.get_state().map;
    if (map.distance(unit.location, target) <= 1) {
        return 0;
    }
    std::optional<Tile_coordinate> best;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate         position = map.neighbor(target, direction);
        const std::optional<uint64_t> weight   = m_routes.get_weight(position);
        if (weight.has_value() && !has_enemy_at(position) && (!best.has_value() || (weight.value() < m_routes.get_weight(best.value()).value()))) {
            best = position;
        }
    }
    return best.has_value() ? m_routes.get_rounds(best.value()) : std::nullopt;
}

// The unit together with the own units near the target, each from open land
auto Bot::value_approach(const Unit& unit, const Tile_coordinate target, const Attack_kind kind) -> double
{
    const Game_state& state = m_known.get_state();
    m_attackers.clear();
    const auto add = [this, &state, target](const Unit& attacker, const Attack_kind attack_kind) -> void {
        const std::size_t force = m_attackers.size();
        m_forces.resize(std::max(m_forces.size(), force + 1));
        add_one(attacker, Terrain_default, m_forces[force]);
        const Unit_type& type  = m_tiles.get_unit_type(attacker.type);
        const int        cost  = std::max(1, get_move_cost(m_tiles, state, attacker, target));
        const int        count = (attack_kind == Attack_kind::ranged) ? get_shots_in_round(type, attacker.mode) : std::clamp(get_mode_values(type, attacker.mode).move_points / cost, 1, longest_attack_series);
        m_attackers.push_back(Attacker{.force = force, .attack_count = count, .kind = attack_kind});
    };
    add_remembered(target, m_target);
    add(unit, kind);
    if ((kind == Attack_kind::ranged) && !m_valuation.can_hurt(m_forces.front(), m_attackers.front(), m_target)) {
        return 0.0;
    }
    for (const Unit& other : state.units) {
        if (m_attackers.size() >= largest_group) {
            break;
        }
        if ((other.player != m_player) || (other.id == unit.id) || (other.carrier != no_unit_id) || is_city(m_tiles, other)) {
            continue;
        }
        const Unit_type& type     = m_tiles.get_unit_type(other.type);
        const int        distance = state.map.distance(other.location, target);
        const bool       can_fire = fires(type) && is_in_firing_range(type, other.mode, distance) && has_ammunition(type, other);
        if (can_fire || (distance <= m_settings.gather_distance)) {
            add(other, can_fire ? Attack_kind::ranged : Attack_kind::close);
        }
    }
    const Group_value group = m_valuation.evaluate(std::span<const Force>{m_forces.data(), m_attackers.size()}, m_attackers, m_target);
    return (group.value > m_settings.least_value) ? group.value : 0.0;
}

auto Bot::plan_approach(const Unit& unit) -> std::optional<Approach>
{
    scan_map();
    const Game_state& state = m_known.get_state();
    const Unit_type&  type  = m_tiles.get_unit_type(unit.type);
    m_targets.clear();
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const Tile_coordinate location = entry.second.location;
        if ((std::find(m_targets.begin(), m_targets.end(), location) == m_targets.end()) && (fires(type) || can_come_next_to(unit, location))) {
            m_targets.push_back(location);
        }
    }
    std::stable_sort(
        m_targets.begin(),
        m_targets.end(),
        [&state, &unit](const Tile_coordinate lhs, const Tile_coordinate rhs) -> bool {
            return state.map.distance(unit.location, lhs) < state.map.distance(unit.location, rhs);
        }
    );
    m_targets.resize(std::min<std::size_t>(m_targets.size(), largest_approach));

    double                  best_score = 0.0;
    std::optional<Approach> best;
    const bool              by_way     = m_settings.target == Target_policy::by_way;
    const int               first_part = by_way ? m_settings.gather_rounds : m_settings.gather_distance; // of each way, so that the nearest one does not weigh too much
    const auto              add = [&best_score, &best, first_part](const double value, const int way, const Approach& approach) -> void {
        const double score = value / static_cast<double>(way + first_part);
        if (score > best_score) {
            best_score = score;
            best       = approach;
        }
    };
    for (const Tile_coordinate target : m_targets) {
        const std::optional<int> way = by_way ? get_way_rounds(unit, target) : std::optional<int>{state.map.distance(unit.location, target)};
        const double close_value = (way.has_value() && can_come_next_to(unit, target)) ? value_approach(unit, target, Attack_kind::close) : 0.0;
        const double shot_value  = (fires(type) && has_ammunition(type, unit)) ? value_approach(unit, target, Attack_kind::ranged) : 0.0;
        if ((shot_value > 0.0) && (shot_value >= close_value)) {
            const std::optional<Tile_coordinate> hex = find_firing_hex(unit, target);
            if (hex.has_value()) {
                const int hex_way = by_way ? m_routes.get_rounds(hex.value()).value() : (state.map.distance(unit.location, hex.value()) + 1);
                add(shot_value, hex_way, Approach{.target = target, .kind = Attack_kind::ranged, .hex = hex.value()});
                continue;
            }
        }
        add(close_value, way.value_or(0), Approach{.target = target}); // the value is 0 without a way
    }
    return best;
}

auto Bot::decide_by_value(const Unit& unit, const Unit_type& type) -> std::optional<Game_command>
{
    const Game_state& state       = m_known.get_state();
    const bool        is_in_city  = has_own_city(m_tiles, state, m_player, unit.location);
    const bool        is_damaged  = unit.hit_points < (type.hit_points / low_hit_points_divisor);
    if (is_in_city && (unit.hit_points < type.hit_points) && is_threatened(unit)) {
        return std::nullopt; // until it is repaired
    }
    if (!is_in_city && is_damaged && is_threatened(unit)) {
        return step_home(unit);
    }
    if (is_needed_in_city(unit)) {
        return std::nullopt;
    }
    if (fires(type) && !has_ammunition(type, unit)) {
        if (is_in_city) {
            return std::nullopt; // it has ammunition in the next round
        }
        const std::optional<Move_command> step = step_home(unit);
        if (step.has_value()) {
            return step;
        }
    }
    if (is_capturer(type)) {
        const std::optional<Move_command> capture_step = plan_goal_step(unit, Goal_kind::capture, Goal_kind::capture);
        if (capture_step.has_value()) {
            return capture_step;
        }
    }
    const std::optional<Approach> approach = plan_approach(unit);
    if (approach.has_value()) {
        const bool is_ranged   = approach->kind == Attack_kind::ranged;
        const bool is_in_place = is_ranged ? (unit.location == approach->hex) : (state.map.distance(unit.location, approach->target) <= 1);
        if (is_in_place) {
            return std::nullopt;
        }
        const std::optional<Move_command> step = is_ranged ? step_along(unit, approach->hex) : step_next_to(unit, approach->target);
        if (step.has_value()) {
            return step;
        }
    }
    const std::optional<Move_command> explore_step = plan_goal_step(unit, Goal_kind::explore, Goal_kind::explore);
    if (explore_step.has_value()) {
        return explore_step;
    }
    // Nothing pays yet: gather out of reach of the nearest enemy
    int             nearest_distance = std::numeric_limits<int>::max();
    Tile_coordinate nearest;
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const int distance = state.map.distance(unit.location, entry.second.location);
        if ((distance < nearest_distance) && can_come_next_to(unit, entry.second.location)) {
            nearest_distance = distance;
            nearest          = entry.second.location;
        }
    }
    if (nearest_distance <= m_settings.wait_distance) {
        return std::nullopt;
    }
    if (nearest_distance < std::numeric_limits<int>::max()) {
        const std::optional<Move_command> step = step_next_to(unit, nearest);
        if (step.has_value()) {
            return step;
        }
    }
    const std::optional<Move_command> patrol_step = plan_goal_step(unit, Goal_kind::patrol, Goal_kind::patrol);
    if (patrol_step.has_value()) {
        return patrol_step;
    }
    if ((type.fuel > 0) && !is_in_city) {
        return step_home(unit);
    }
    return std::nullopt;
}

} // namespace hextiles

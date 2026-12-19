#include "bot.hpp"

#include "combat.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace hextiles {

namespace {

constexpr int land_move_cost       = 15; // typical ones, for how far an enemy comes in a round
constexpr int sea_move_cost        = 20;
constexpr int fresh_turns          = 1;  // an enemy that was seen this many turns ago is still about where it was
constexpr int longest_way_to_refill = 2; // rounds
constexpr int ammunition_reserve   = 2;  // the share that is kept is one of so many

[[nodiscard]] auto get_steps_in_round(const Unit_type& type, const Unit_mode mode) -> int
{
    const int  move_points = get_mode_values(type, mode).move_points;
    const bool is_ship     = (type.battle_type == Battle_type::bit_sea) || (type.battle_type == Battle_type::bit_underwater);
    return is_aircraft(type) ? move_points : (move_points / (is_ship ? sea_move_cost : land_move_cost));
}

}

auto Bot::can_change_mode(const Unit& unit) const -> bool
{
    const Game_state& state = m_known.get_state();
    if (
        (m_settings.stealth == Stealth_policy::never) || (unit.player != m_player) || (unit.carrier != no_unit_id) || (unit.building != Building::none) ||
        m_refused_units.contains(unit.id) || !can_be_low(m_tiles.get_unit_type(unit.type), get_terrain_type_at(m_tiles, state.map, unit.location))
    ) {
        return false;
    }
    const std::map<unit_id_t, Mode_change>::const_iterator i = m_mode_changes.find(unit.id);
    if ((i == m_mode_changes.end()) || (i->second.mode != unit.mode)) {
        return true; // the terrain has changed it since
    }
    // It can hide again in the round in which it came up to look, and when it has gone elsewhere
    const Mode_change& last     = i->second;
    const bool         can_hide = (unit.mode == Unit_mode::normal) && ((last.serial == m_serial) || (last.location != unit.location));
    return can_hide || ((m_serial - last.serial) >= last.wait);
}

auto Bot::change_mode(const Unit& unit) -> Game_command
{
    const Unit_mode mode = (unit.mode == Unit_mode::low) ? Unit_mode::normal : Unit_mode::low;
    const std::map<unit_id_t, Mode_change>::const_iterator last = m_mode_changes.find(unit.id);
    const bool is_again = (last != m_mode_changes.end()) && (last->second.location == unit.location);
    const int  wait     = is_again ? (last->second.wait * ((mode == Unit_mode::low) ? 2 : 1)) : m_settings.mode_rounds;
    m_mode_changes.insert_or_assign(unit.id, Mode_change{.mode = mode, .serial = m_serial, .location = unit.location, .wait = wait});
    m_pending_unit = unit.id;
    return Set_mode_command{.unit = unit.id, .mode = mode};
}

auto Bot::is_in_danger(const Unit& unit, const Tile_coordinate position, const int remembered_turns) -> bool
{
    const terrain_t terrain = m_tiles.get_terrain_from_tile(m_known.get_state().map.get_terrain_tile(position));
    return get_threat(unit, position, terrain, remembered_turns) > m_settings.least_value;
}

auto Bot::get_threat(const Unit& unit, const Tile_coordinate position, const terrain_t terrain, const int remembered_turns) -> double
{
    const Game_state& state = m_known.get_state();
    if (state.turn < state.parameters.protection_turn_count) {
        return 0.0;
    }
    double threat = 0.0;
    m_forces.resize(std::max<std::size_t>(m_forces.size(), 1));
    add_one(unit, terrain, m_target);
    m_target.units.front().unit.mode = Unit_mode::normal;
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const Enemy_note& note = entry.second;
        const Unit_type&  type = m_tiles.get_unit_type(note.type);
        if ((type.city_size > 0) || ((m_turn - note.turn) > remembered_turns)) {
            continue;
        }
        const int  distance  = state.map.distance(position, note.location);
        const int  steps     = get_steps_in_round(type, note.mode);
        const int  range     = has_ranged_attack(type, note.mode) ? get_mode_values(type, note.mode).range : 0;
        const bool can_come  = (distance <= (steps + 1)) && m_regions.can_come_next_to(state, m_player, type.move_type_bits, note.location, position);
        const bool can_fire  = (range > 0) && (distance <= (steps + range));
        if (!can_come && !can_fire) {
            continue;
        }
        m_forces[0].units.assign(
            1,
            Valued_unit{
                .unit  = Battle_unit{.type = note.type, .experience = initial_experience, .hit_points = m_enemies.get_hit_points(m_tiles, entry.first, note.type), .mode = note.mode},
                .worth = static_cast<double>(type.production_time)
            }
        );
        m_forces[0].terrain = Terrain_default;
        m_forces[0].repair  = Repair::none;
        const auto add = [this, &threat](const Attack_kind kind, const int attack_count) -> void {
            m_attackers.assign(1, Attacker{.attack_count = attack_count, .kind = kind});
            threat = std::max(threat, m_valuation.evaluate(std::span<const Force>{m_forces.data(), 1}, m_attackers, m_target).value);
        };
        if (can_come) {
            add(Attack_kind::close, 1);
        }
        if (can_fire) {
            add(Attack_kind::ranged, get_shots_in_round(type, note.mode));
        }
    }
    return threat;
}

auto Bot::is_safer_hidden(const Unit& unit) -> bool
{
    return (unit.mode == Unit_mode::low) && !is_submarine(m_tiles.get_unit_type(unit.type)) && is_in_danger(unit, unit.location, fresh_turns);
}

auto Bot::is_watching(const Unit& unit) const -> bool
{
    const Game_state& state = m_known.get_state();
    const auto        sees  = [this, &state](const Unit& own, const Unit& enemy) -> bool {
        const int range = std::min(get_mode_values(m_tiles, own).vision_range, get_mode_values(m_tiles, enemy).visible_from_range);
        return (own.player == m_player) && (own.carrier == no_unit_id) && (state.map.distance(own.location, enemy.location) <= range);
    };
    for (const Unit& enemy : state.units) {
        if ((enemy.player == m_player) || (state.map.distance(unit.location, enemy.location) <= 1) || !sees(unit, enemy)) {
            continue;
        }
        const bool has_other = std::any_of(
            state.units.begin(), state.units.end(), [&unit, &enemy, &sees](const Unit& own) -> bool { return (own.id != unit.id) && sees(own, enemy); }
        );
        const bool has_shooter = std::any_of(
            state.units.begin(), state.units.end(),
            [this, &state, &unit, &enemy](const Unit& own) -> bool {
                const Unit_type& type = m_tiles.get_unit_type(own.type);
                return (own.player == m_player) && (own.id != unit.id) && fires(type) && is_in_firing_range(type, own.mode, state.map.distance(own.location, enemy.location));
            }
        );
        if (!has_other && has_shooter) {
            return true;
        }
    }
    return false;
}

auto Bot::next_rise() -> std::optional<Game_command>
{
    if (m_is_rising_over) {
        return std::nullopt;
    }
    for (const Unit& unit : m_known.get_state().units) {
        if ((unit.mode == Unit_mode::normal) || !can_change_mode(unit)) {
            continue;
        }
        const std::map<unit_id_t, Mode_change>::const_iterator last = m_mode_changes.find(unit.id);
        const int remembered_turns = (last != m_mode_changes.end()) ? last->second.wait : m_settings.mode_rounds;
        if (!is_in_danger(unit, unit.location, remembered_turns)) {
            return change_mode(unit);
        }
    }
    m_is_rising_over = true;
    return std::nullopt;
}

auto Bot::next_hiding() -> std::optional<Game_command>
{
    if (m_settings.stealth == Stealth_policy::never) {
        return std::nullopt;
    }
    for (const Unit& unit : m_known.get_state().units) {
        if ((unit.player != m_player) || (unit.mode == Unit_mode::low) || !m_exposed_units.insert(unit.id).second || !can_change_mode(unit)) {
            continue;
        }
        if (is_in_danger(unit, unit.location, fresh_turns) && !is_watching(unit)) {
            return change_mode(unit);
        }
    }
    return std::nullopt;
}

auto Bot::must_dive_before(const Unit& unit, const Game_command& command) -> bool
{
    const Move_command* const move = std::get_if<Move_command>(&command);
    return (move != nullptr) && is_submarine(m_tiles.get_unit_type(unit.type)) && (unit.mode == Unit_mode::normal) && can_change_mode(unit) &&
        (is_in_danger(unit, unit.location, fresh_turns) || is_in_danger(unit, move->target, fresh_turns));
}

auto Bot::count_free_places() const -> int
{
    return max_unit_count - m_known.get_state().get_unit_count(m_player);
}

auto Bot::is_dispensable(const Unit& unit, const int capturer_count) const -> bool
{
    const Game_state& state = m_known.get_state();
    const Unit_type&  type  = m_tiles.get_unit_type(unit.type);
    if (
        (unit.player != m_player) || (type.city_size > 0) || (unit.carrier != no_unit_id) || (unit.cargo_used > 0) || (unit.building != Building::none) ||
        m_refused_units.contains(unit.id) || (is_capturer(type) && (capturer_count <= 1))
    ) {
        return false;
    }
    const bool is_next_to_enemy = std::any_of(
        m_enemies.get_notes().begin(), m_enemies.get_notes().end(),
        [&state, &unit](const std::pair<const unit_id_t, Enemy_note>& entry) -> bool { return state.map.distance(unit.location, entry.second.location) <= 1; }
    );
    if (is_next_to_enemy) {
        return false;
    }
    const bool is_only_guard = is_city_defender(type) && has_own_city(m_tiles, state, m_player, unit.location) && std::none_of(
        state.units.begin(), state.units.end(),
        [this, &unit](const Unit& other) -> bool {
            return (other.id != unit.id) && (other.location == unit.location) && (other.carrier == no_unit_id) && is_city_defender(m_tiles.get_unit_type(other.type));
        }
    );
    // A city without hit points falls with the last other unit in it (rule R9)
    const bool is_in_worn_city = std::any_of(
        state.units.begin(), state.units.end(),
        [this, &unit](const Unit& other) -> bool {
            return (other.player == m_player) && (other.location == unit.location) && (other.hit_points <= 0) && is_city(m_tiles, other);
        }
    );
    return !is_only_guard && !(is_in_worn_city && (count_hex_units(state, unit.location) <= 2)); // the city is one of them
}

// A city whose product is ready waits for a place among the units of the player
auto Bot::next_disbanding() -> std::optional<Game_command>
{
    if (m_is_disbanding_over || (m_settings.disband == Disband_policy::never)) {
        return std::nullopt;
    }
    m_is_disbanding_over = true;
    const Game_state& state = m_known.get_state();
    m_waiting_cities.clear();
    for (const Unit& city : state.units) {
        const bool is_ready = (city.player == m_player) && is_city(m_tiles, city) && (city.production != Unit_none) &&
            (city.production_progress >= get_production_time(m_tiles, city.type, city.production, state.parameters.production_factor));
        if (is_ready && (count_hex_units(state, city.location) < own_city_stack_limit)) {
            m_waiting_cities.push_back(&city);
        }
    }
    const std::size_t place_count = static_cast<std::size_t>(std::max(0, count_free_places()));
    if (m_waiting_cities.size() <= place_count) {
        return std::nullopt;
    }

    m_production.start_unit_values(state, m_player, m_enemies);
    m_product_values.clear();
    for (const Unit* const city : m_waiting_cities) {
        m_product_values.push_back(m_production.get_unit_value(state, m_player, city->production, city->location, m_regions));
    }
    std::sort(m_product_values.begin(), m_product_values.end(), [](const double lhs, const double rhs) -> bool { return lhs > rhs; });

    const int capturer_count = static_cast<int>(
        std::count_if(
            state.units.begin(), state.units.end(), [this](const Unit& unit) -> bool { return (unit.player == m_player) && is_capturer(m_tiles.get_unit_type(unit.type)); }
        )
    );
    const Unit* weakest       = nullptr;
    double      weakest_value = 0.0;
    for (const Unit& unit : state.units) {
        if (!is_dispensable(unit, capturer_count)) {
            continue;
        }
        const double value = m_production.get_unit_value(state, m_player, unit.type, unit.location, m_regions);
        if ((weakest == nullptr) || (value < weakest_value) || ((value == weakest_value) && (unit.hit_points < weakest->hit_points))) {
            weakest       = &unit;
            weakest_value = value;
        }
    }
    if ((weakest == nullptr) || (m_product_values[place_count] <= (m_settings.disband_ratio * weakest_value))) {
        return std::nullopt;
    }
    m_is_disbanding_over = false;
    m_pending_unit       = weakest->id;
    return Disband_command{.unit = weakest->id};
}

auto Bot::is_refilled_soon(const Unit& unit, const Unit_type& type) -> bool
{
    const Game_state& state = m_known.get_state();
    if ((type.ranged_attack_ammo == 0) || has_own_city(m_tiles, state, m_player, unit.location)) {
        return true;
    }
    if (unit.ammunition <= (type.ranged_attack_ammo / ammunition_reserve)) {
        return false;
    }
    m_routes.start(state, unit, m_settings.path_mode, Refuel_place::own_city);
    return m_routes.find_path_to_city(m_path) && (m_routes.get_rounds(m_path.back()).value_or(longest_way_to_refill + 1) <= longest_way_to_refill);
}

void Bot::start_delays()
{
    const Game_state& state = m_known.get_state();
    const auto        clear = [](Travelers& travelers) -> void {
        travelers.units.clear();
        travelers.goals.clear();
    };
    clear(m_enemy_travelers);
    clear(m_own_travelers);
    const auto add = [this](const unit_t type_id, const Tile_coordinate location, Travelers& side) -> void {
        const Unit_type& type = m_tiles.get_unit_type(type_id);
        if (type.battle_type == Battle_type::bit_ground) {
            side.units.push_back(
                Traveler{
                    .location       = location,
                    .move_type_bits = type.move_type_bits,
                    .move_points    = std::max(1, type.move_points[0]),
                    .worth          = static_cast<double>(type.production_time) * m_settings.delay_worth
                }
            );
        }
    };
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        if ((m_turn - entry.second.turn) <= m_settings.remembered_turns) {
            add(entry.second.type, entry.second.location, m_enemy_travelers);
        }
        m_own_travelers.goals.push_back(entry.second.location);
    }
    for (const Unit& unit : state.units) {
        if ((unit.player == m_player) && (unit.carrier == no_unit_id)) {
            add(unit.type, unit.location, m_own_travelers);
        }
        if ((unit.player == m_player) && is_city(m_tiles, unit)) {
            m_enemy_travelers.goals.push_back(unit.location);
        }
    }
    m_delays.start(state, m_player, m_enemy_travelers, m_own_travelers);
}

auto Bot::is_bridge(const Tile_coordinate position) const -> bool
{
    const terrain_t terrain = m_tiles.get_terrain_from_tile(m_known.get_state().map.get_terrain_tile(position));
    return std::find(std::begin(Terrain_bridges), std::end(Terrain_bridges), terrain) != std::end(Terrain_bridges);
}

// Only where the player sees what becomes of the terrain
auto Bot::next_shelling(const Player_view& view) -> std::optional<Game_command>
{
    if (m_is_shelling_over || (m_settings.shelling == Shelling_policy::never) || (view.turn <= view.parameters.protection_turn_count)) {
        return std::nullopt;
    }
    m_is_shelling_over = true;
    const Game_state& state = m_known.get_state();
    scan_map();
    m_candidates.clear();
    for (const Tile_coordinate position : m_bridges) {
        const std::map<Tile_coordinate, int>::const_iterator shells = m_shells.find(position);
        const bool is_used_up = (shells != m_shells.end()) && (shells->second >= m_settings.shell_limit);
        if (view.is_visible(position) && is_bridge(position) && !is_used_up && (count_hex_units(state, position) == 0)) {
            m_candidates.push_back(position);
        }
    }
    if (m_candidates.empty()) {
        return std::nullopt;
    }

    bool            has_delays = false;
    double          best_value = m_settings.least_shot_value;
    const Unit*     best_unit  = nullptr;
    Tile_coordinate best_target;
    m_bridge_delays.assign(m_candidates.size(), std::nullopt);
    for (const Unit& unit : state.units) {
        const Unit_type& type = m_tiles.get_unit_type(unit.type);
        if ((unit.player != m_player) || !fires(type) || m_refused_units.contains(unit.id) || (check_fire(m_tiles, state, unit) != Command_result::ok)) {
            continue;
        }
        std::optional<bool> is_refilled;
        for (std::size_t i = 0; i < m_candidates.size(); ++i) {
            const Tile_coordinate target = m_candidates[i];
            const double          chance = get_terrain_damage_chance(m_tiles, type, unit.experience, m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(target)));
            if ((chance <= 0.0) || !is_in_firing_range(type, unit.mode, state.map.distance(unit.location, target))) {
                continue;
            }
            if (!is_refilled.has_value()) {
                is_refilled = is_refilled_soon(unit, type);
            }
            if (!is_refilled.value()) {
                break;
            }
            if (!has_delays) {
                start_delays();
                has_delays = true;
            }
            if (!m_bridge_delays[i].has_value()) {
                m_bridge_delays[i] = m_delays.get_value(target);
            }
            const double delay = m_bridge_delays[i].value();
            if ((chance * delay) > best_value) {
                best_value  = chance * delay;
                best_unit   = &unit;
                best_target = target;
            }
        }
    }
    if (best_unit == nullptr) {
        return std::nullopt;
    }
    m_is_shelling_over = false;
    ++m_shells[best_target];
    m_pending_unit = best_unit->id;
    return Ranged_attack_command{.unit = best_unit->id, .target = best_target};
}

} // namespace hextiles

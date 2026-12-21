#include "bot.hpp"

#include "cargo.hpp"
#include "movement.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <limits>

namespace hextiles {

namespace {

constexpr int fuel_reserve          = 2; // more than the way there and back
constexpr int nearest_station       = 3; // hexes from the nearest enemy, so that the carrier is not next to it
constexpr int danger_distance       = 2; // of an enemy from a station
constexpr int least_aircraft        = 4; // own aircraft that a carrier can take, before the first carrier
constexpr int aircraft_per_carrier  = 12;
constexpr int most_carriers         = 3;

[[nodiscard]] auto get_target_index(const Unit_type& type) -> std::size_t
{
    return (type.battle_type == Battle_type::bit_city) ? std::size_t{Battle_type::bit_ground} : std::size_t{type.battle_type};
}

// Hexes an aircraft with this fuel can fly to and come back from
[[nodiscard]] auto get_strike_reach(const int fuel) -> int
{
    return std::max(0, (fuel - fuel_reserve) / 2);
}

}

auto Bot::is_air_base(const Unit_type& type) const -> bool
{
    return (m_settings.carriers == Carrier_policy::air_base) && !is_aircraft(type) && (type.cargo_space > 0) &&
        ((type.flags & (1u << Unit_flags::bit_city_load)) == 0u) && ((type.cargo_types & m_aircraft_bits) != 0u);
}

auto Bot::can_take_off_from(const Unit& carrier, const Unit_type& type) const -> bool
{
    return is_air_base(m_tiles.get_unit_type(carrier.type)) && ((m_tiles.get_unit_type(carrier.type).cargo_types & type.move_type_bits) != 0u);
}

// The nearest remembered enemy that the aircraft can hurt and reach from the hex and come back
auto Bot::find_strike_target(const Unit& aircraft, const Tile_coordinate from) const -> std::optional<Tile_coordinate>
{
    const Game_state&              state = m_known.get_state();
    const Unit_type&               type  = m_tiles.get_unit_type(aircraft.type);
    const int                      reach = get_strike_reach(aircraft.fuel);
    std::optional<Tile_coordinate> best;
    int                            best_distance = std::numeric_limits<int>::max();
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const Unit_type& enemy_type = m_tiles.get_unit_type(entry.second.type);
        const int        distance   = state.map.distance(from, entry.second.location);
        if ((enemy_type.city_size == 0) && (type.attack[get_target_index(enemy_type)] > 0) && (distance <= reach) && (distance < best_distance)) {
            best          = entry.second.location;
            best_distance = distance;
        }
    }
    return best;
}

// An aircraft aboard a carrier that is repaired and has fuel for a strike takes off towards the nearest enemy it can reach
auto Bot::next_launch() -> std::optional<Game_command>
{
    if (m_settings.carriers != Carrier_policy::air_base) {
        return std::nullopt;
    }
    const Game_state& state = m_known.get_state();
    for (const Unit& unit : state.units) {
        if ((unit.player != m_player) || (unit.carrier == no_unit_id) || !m_asked_aboard.insert(unit.id).second) {
            continue;
        }
        const Unit*      carrier = state.find_unit(unit.carrier);
        const Unit_type& type    = m_tiles.get_unit_type(unit.type);
        if ((carrier == nullptr) || !is_aircraft(type) || !can_take_off_from(*carrier, type) || (unit.move_points <= 0)) {
            continue;
        }
        if (((4 * unit.hit_points) < (3 * type.hit_points)) || (unit.ammunition < type.ranged_attack_ammo)) {
            continue;
        }
        const std::optional<Tile_coordinate> target = find_strike_target(unit, carrier->location);
        if (!target.has_value()) {
            continue;
        }
        std::optional<Tile_coordinate> best;
        int                            best_distance = std::numeric_limits<int>::max();
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            const Tile_coordinate position = state.map.neighbor(carrier->location, direction);
            const int             distance = state.map.distance(position, target.value());
            if ((distance < best_distance) && (check_enter_hex(m_tiles, state, unit, position) == Command_result::ok)) {
                best          = position;
                best_distance = distance;
            }
        }
        if (!best.has_value()) {
            continue;
        }
        const Unload_command command{.unit = unit.id, .target = best.value()};
        if (m_known.check(m_tiles, command) != Command_result::ok) {
            continue;
        }
        m_launched_carriers.insert(carrier->id);
        m_pending_unit = unit.id;
        return command;
    }
    return std::nullopt;
}

// After the moves an aircraft in or next to an own carrier with room goes aboard, where it is repaired and refueled (rule R5)
auto Bot::next_boarding() -> std::optional<Game_command>
{
    if (m_settings.carriers != Carrier_policy::air_base) {
        return std::nullopt;
    }
    const Game_state& state = m_known.get_state();
    for (const Unit& unit : state.units) {
        const Unit_type& type = m_tiles.get_unit_type(unit.type);
        if ((unit.player != m_player) || (unit.carrier != no_unit_id) || !is_aircraft(type) || (type.cargo_space > 0) ||
            has_own_city(m_tiles, state, m_player, unit.location) || !m_asked_boarding.insert(unit.id).second) {
            continue;
        }
        for (const Unit& carrier : state.units) {
            if ((carrier.player != m_player) || (carrier.carrier != no_unit_id) || !can_take_off_from(carrier, type)) {
                continue;
            }
            if ((carrier.location != unit.location) && !is_neighbor(state.map, carrier.location, unit.location)) {
                continue;
            }
            const Load_command command{.carrier = carrier.id, .unit = unit.id};
            if (m_known.check(m_tiles, command) == Command_result::ok) {
                m_pending_unit = unit.id;
                return command;
            }
        }
    }
    return std::nullopt;
}

// Aircraft in the air that are nearer to the carrier than to any own city, and so likely to come back to it
auto Bot::has_aircraft_out(const Unit& carrier) const -> bool
{
    const Game_state& state = m_known.get_state();
    return std::any_of(
        state.units.begin(),
        state.units.end(),
        [this, &state, &carrier](const Unit& unit) -> bool {
            const Unit_type& type = m_tiles.get_unit_type(unit.type);
            if ((unit.player != m_player) || (unit.carrier != no_unit_id) || !is_aircraft(type) || !can_take_off_from(carrier, type) ||
                has_own_city(m_tiles, state, m_player, unit.location)) {
                return false;
            }
            const int to_carrier = state.map.distance(unit.location, carrier.location);
            const std::optional<Tile_coordinate> city = find_home(unit);
            return (to_carrier <= unit.fuel) && (!city.has_value() || (to_carrier < state.map.distance(unit.location, city.value())));
        }
    );
}

// An aircraft in an own city with no enemy in reach flies to a carrier with room from where it reaches one
auto Bot::find_carrier_to_join(const Unit& aircraft) const -> std::optional<Tile_coordinate>
{
    const Game_state& state = m_known.get_state();
    const Unit_type&  type  = m_tiles.get_unit_type(aircraft.type);
    if ((m_settings.carriers != Carrier_policy::air_base) || !is_aircraft(type) || (type.cargo_space > 0) ||
        !has_own_city(m_tiles, state, m_player, aircraft.location) || find_strike_target(aircraft, aircraft.location).has_value()) {
        return std::nullopt;
    }
    Unit full = aircraft;
    full.fuel = type.fuel;
    std::optional<Tile_coordinate> best;
    int                            best_distance = std::numeric_limits<int>::max();
    for (const Unit& carrier : state.units) {
        if ((carrier.player != m_player) || (carrier.carrier != no_unit_id) || !can_take_off_from(carrier, type)) {
            continue;
        }
        const Unit_type& carrier_type = m_tiles.get_unit_type(carrier.type);
        const int        distance     = state.map.distance(aircraft.location, carrier.location);
        const bool       has_room     = (carrier.cargo_used + get_cargo_size(m_tiles, aircraft)) <= carrier_type.cargo_space;
        if (has_room && ((distance + fuel_reserve) <= aircraft.fuel) && (distance < best_distance) && find_strike_target(full, carrier.location).has_value()) {
            best          = carrier.location;
            best_distance = distance;
        }
    }
    return best;
}

// A water hex near the nearest enemy, from where the aircraft aboard reach it and beyond, and no enemy is next to it
auto Bot::find_station(const Unit& carrier) -> std::optional<Tile_coordinate>
{
    const Game_state& state = m_known.get_state();
    int               reach = 0;
    for (const Unit& unit : state.units) {
        const Unit_type& type = m_tiles.get_unit_type(unit.type);
        if ((unit.player == m_player) && is_aircraft(type) && can_take_off_from(carrier, type)) {
            reach = (reach == 0) ? get_strike_reach(type.fuel) : std::min(reach, get_strike_reach(type.fuel));
        }
    }
    if ((reach / 2) < nearest_station) {
        return std::nullopt;
    }
    std::optional<Tile_coordinate> enemy;
    int                            enemy_distance = std::numeric_limits<int>::max();
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const int distance = state.map.distance(carrier.location, entry.second.location);
        if (distance < enemy_distance) {
            enemy          = entry.second.location;
            enemy_distance = distance;
        }
    }
    if (!enemy.has_value()) {
        return std::nullopt;
    }
    if ((enemy_distance >= nearest_station) && (enemy_distance <= (reach / 2)) && !has_enemy_within(carrier.location, danger_distance)) {
        return carrier.location;
    }
    std::optional<Tile_coordinate> best;
    uint64_t                       best_weight = std::numeric_limits<uint64_t>::max();
    state.map.hex_circle(
        enemy.value(), nearest_station, reach / 2,
        [this, &best, &best_weight](const Tile_coordinate position) -> void {
            const std::optional<uint64_t> weight = m_routes.get_weight(position);
            if (weight.has_value() && (weight.value() < best_weight) && !has_enemy_within(position, danger_distance)) {
                best        = position;
                best_weight = weight.value();
            }
        }
    );
    return best;
}

// A carrier stays while its aircraft are out, and goes to its station otherwise
auto Bot::decide_air_base(const Unit& carrier, bool& out_is_decided) -> std::optional<Game_command>
{
    out_is_decided = false;
    if (m_launched_carriers.contains(carrier.id) || has_aircraft_out(carrier)) {
        out_is_decided = true;
        return std::nullopt;
    }
    const std::optional<Tile_coordinate> station = find_station(carrier);
    if (!station.has_value()) {
        return std::nullopt;
    }
    out_is_decided = true;
    if (station.value() == carrier.location) {
        return std::nullopt;
    }
    return step_along(carrier, station.value());
}

// A coastal city makes a carrier while enough own aircraft that a carrier can take are there, and an enemy is out of their reach
// from every own city
auto Bot::choose_air_base(const Unit& city) -> unit_t
{
    if (m_settings.carriers != Carrier_policy::air_base) {
        return Unit_none;
    }
    const Game_state& state      = m_known.get_state();
    const int         technology = get_usable_technology(state.players[m_player].technology, state.parameters.technology_factor);
    unit_t            base_type  = Unit_none;
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type_id) {
        const Unit_type& type = m_tiles.get_unit_type(type_id);
        if (is_air_base(type) && can_be_produced(type) && (type.tech_level <= technology) &&
            can_be_produced_at(m_tiles, state.map, state.parameters.production_rule, type, city.location) &&
            ((base_type == Unit_none) || (type.production_time < m_tiles.get_unit_type(base_type).production_time))) {
            base_type = type_id;
        }
    }
    if (base_type == Unit_none) {
        return Unit_none;
    }
    const Unit_type& base       = m_tiles.get_unit_type(base_type);
    int              aircraft   = 0;
    int              bases      = 0;
    int              most_reach = 0;
    for (const Unit& unit : state.units) {
        if ((unit.player != m_player) || (unit.id == city.id)) {
            continue;
        }
        const unit_t     type_id = is_city(m_tiles, unit) ? unit.production : unit.type;
        const Unit_type& type    = m_tiles.get_unit_type(type_id);
        if ((type_id == Unit_none) || (type.hit_points <= 0)) {
            continue;
        }
        bases += is_air_base(type) ? 1 : 0;
        if (is_aircraft(type) && ((base.cargo_types & type.move_type_bits) != 0u)) {
            ++aircraft;
            most_reach = std::max(most_reach, get_strike_reach(type.fuel));
        }
    }
    const int wanted = (aircraft >= least_aircraft) ? std::min(most_carriers, 1 + (aircraft / aircraft_per_carrier)) : 0;
    if (bases >= wanted) {
        return Unit_none;
    }
    const bool is_out_of_reach = std::any_of(
        m_enemies.get_notes().begin(),
        m_enemies.get_notes().end(),
        [this, &state, most_reach](const std::pair<const unit_id_t, Enemy_note>& entry) -> bool {
            return std::none_of(
                state.units.begin(),
                state.units.end(),
                [this, &state, &entry, most_reach](const Unit& own) -> bool {
                    return (own.player == m_player) && is_city(m_tiles, own) && (state.map.distance(own.location, entry.second.location) <= most_reach);
                }
            );
        }
    );
    return is_out_of_reach ? base_type : Unit_none;
}

} // namespace hextiles

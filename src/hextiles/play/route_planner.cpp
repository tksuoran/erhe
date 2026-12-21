#include "route_planner.hpp"

#include "cargo.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <cstddef>

namespace hextiles {

namespace {

[[nodiscard]] auto has_room_for(const Tiles& tiles, const Unit& carrier, const Unit& unit) -> bool
{
    const Unit_type& type      = tiles.get_unit_type(carrier.type);
    const int        size      = get_cargo_size(tiles, unit);
    const int        left_free = (unit.carrier == carrier.id) ? size : 0; // when the unit leaves it
    return
        (carrier.player == unit.player) && (carrier.id != unit.id) && (carrier.carrier == no_unit_id) &&
        ((type.cargo_types & tiles.get_unit_type(unit.type).move_type_bits) != 0u) &&
        ((type.flags & (1u << Unit_flags::bit_city_load)) == 0u) && // it would have to be in a city, which is a place by itself
        (((carrier.cargo_used - left_free) + size) <= type.cargo_space);
}

}

void start_next_round(const Tiles& tiles, const Game_state& state, Unit& unit)
{
    const Unit_type& type = tiles.get_unit_type(unit.type);
    if (has_own_city(tiles, state, unit.player, unit.location)) {
        unit.fuel = std::min(type.fuel, unit.fuel + type.refuel_per_turn);
    } else if (is_aircraft(type) && !unit.moved) {
        --unit.fuel;
    }
    unit.move_points = get_mode_values(type, unit.mode).move_points;
    unit.moved       = false;
}

auto follow_way(const Tiles& tiles, const Game_state& state, const Unit& unit, const std::span<const Tile_coordinate> path) -> Way_progress
{
    const Unit_type& unit_type = tiles.get_unit_type(unit.type);
    const bool       aircraft  = is_aircraft(unit_type);
    const bool       has_tank  = unit_type.fuel > 0;
    Way_progress     progress;
    Unit             traveler  = unit;
    for (const Tile_coordinate position : path) {
        const Terrain_type& terrain = get_terrain_type_at(tiles, state.map, position);
        const int           cost    = aircraft ? 1 : terrain.move_cost;
        if (traveler.move_points < cost) {
            ++progress.rounds;
            start_next_round(tiles, state, traveler);
        }
        if (has_tank && (traveler.fuel <= 0)) {
            progress.dry_hex = traveler.location;
            break;
        }
        traveler.move_points -= cost;
        traveler.mode         = get_mode_on(unit_type, terrain, traveler.mode);
        traveler.moved        = true;
        traveler.location     = position;
        if (has_tank && !has_own_city(tiles, state, unit.player, position)) {
            --traveler.fuel;
            if (aircraft && (traveler.fuel <= 0)) {
                progress.dry_hex = position;
                break;
            }
        }
    }
    progress.fuel        = traveler.fuel;
    progress.move_points = traveler.move_points;
    progress.has_moved   = traveler.moved;
    return progress;
}

auto count_rounds(const Tiles& tiles, const Game_state& state, const Unit& unit, const std::span<const Tile_coordinate> path) -> int
{
    Unit full_unit = unit;
    full_unit.fuel = tiles.get_unit_type(unit.type).fuel + static_cast<int>(path.size()) + 1; // the rounds are asked for whatever the fuel is
    return follow_way(tiles, state, full_unit, path).rounds;
}

auto make_possible_unit(const Tiles& tiles, const int player, const unit_t type, const Tile_coordinate location) -> Unit
{
    const Unit_type& unit_type = tiles.get_unit_type(type);
    return Unit{
        .player          = player,
        .type            = type,
        .location        = location,
        .experience      = initial_experience,
        .hit_points      = unit_type.hit_points,
        .terrain_defense = unit_type.terrain_defense,
        .fuel            = unit_type.fuel,
        .move_points     = get_mode_values(unit_type, Unit_mode::normal).move_points,
        .ammunition      = unit_type.ranged_attack_ammo
    };
}

void find_refuel_places(const Tiles& tiles, const Game_state& state, const Unit& unit, const Refuel_place kind, std::vector<Tile_coordinate>& out_places)
{
    out_places.clear();
    for (const Unit& place : state.units) {
        const bool is_open_city =
            (place.player == unit.player) && is_city(tiles, place) &&
            ((place.location == unit.location) || (count_hex_units(state, place.location) < own_city_stack_limit));
        if (is_open_city || ((kind == Refuel_place::own_city_or_carrier) && has_room_for(tiles, place, unit))) {
            out_places.push_back(place.location);
        }
    }
}

Route_planner::Route_planner(const Tiles& tiles)
    : m_tiles{tiles}
{
}

void Route_planner::start(const Game_state& state, const Unit& unit, const Path_mode mode, const Refuel_place refuel_place)
{
    m_state          = &state;
    m_unit           = unit;
    m_mode           = mode;
    m_refuel_place   = refuel_place;
    m_has_reach      = false;
    m_has_return_map = false;
    m_has_city_map   = false;
}

auto Route_planner::get_reach() -> const Reach_map&
{
    if (!m_has_reach) {
        m_reach.update(m_tiles, *m_state, m_unit, m_mode);
        m_has_reach = true;
    }
    return m_reach;
}

auto Route_planner::get_return_map() -> const Return_map&
{
    if (!m_has_return_map) {
        find_refuel_places(m_tiles, *m_state, m_unit, m_refuel_place, m_places);
        m_return_map.update(m_tiles, *m_state, m_unit, m_places);
        m_has_return_map = true;
    }
    return m_return_map;
}

// m_return_map can lead to carriers
auto Route_planner::get_city_map() -> const Return_map&
{
    if (m_refuel_place == Refuel_place::own_city) {
        return get_return_map();
    }
    if (!m_has_city_map) {
        find_refuel_places(m_tiles, *m_state, m_unit, Refuel_place::own_city, m_cities);
        m_city_map.update(m_tiles, *m_state, m_unit, m_cities);
        m_has_city_map = true;
    }
    return m_city_map;
}

auto Route_planner::get_weight(const Tile_coordinate target) -> std::optional<uint64_t>
{
    return get_reach().get_weight(target);
}

auto Route_planner::get_rounds(const Tile_coordinate target) -> std::optional<int>
{
    if (target == m_unit.location) {
        return 0;
    }
    if (!get_weight(target).has_value()) {
        return std::nullopt;
    }
    get_path(target, m_path);
    return count_rounds(m_tiles, *m_state, m_unit, m_path);
}

void Route_planner::get_path(const Tile_coordinate target, std::vector<Tile_coordinate>& out_path)
{
    get_reach().get_path(target, out_path);
}

auto Route_planner::can_return_from(const Tile_coordinate position, const Way_progress& progress) -> bool
{
    const std::optional<int> steps = get_return_map().get_step_count(position);
    return !progress.dry_hex.has_value() && steps.has_value() && (steps.value() <= progress.fuel);
}

void Route_planner::find_route(const Tile_coordinate target, Route& out_route)
{
    out_route.path.clear();
    out_route.progress   = Way_progress{.fuel = m_unit.fuel};
    out_route.damage     = Way_damage{};
    out_route.way_back   = std::nullopt;
    out_route.can_return = true;
    out_route.return_hex = std::nullopt;
    out_route.result     =
        !m_state->known_terrain[static_cast<std::size_t>(m_unit.player)].is_known(target) ? Path_result::target_not_known :
        (target == m_unit.location)                                                       ? Path_result::already_there    :
        get_weight(target).has_value()                                                    ? Path_result::ok               :
                                                                                            Path_result::no_way;
    if ((out_route.result != Path_result::ok) && (out_route.result != Path_result::already_there)) {
        return;
    }
    get_path(target, out_route.path);
    out_route.damage   = get_way_damage(m_tiles, *m_state, m_unit, out_route.path);
    out_route.progress = follow_way(m_tiles, *m_state, m_unit, out_route.path);
    if (m_tiles.get_unit_type(m_unit.type).fuel == 0) {
        return;
    }
    out_route.way_back   = find_way_back(target);
    out_route.can_return = can_return_from(target, out_route.progress);
    const std::span<const Tile_coordinate> path{out_route.path};
    for (std::size_t count = path.empty() ? 0 : (path.size() - 1); !out_route.can_return && (count > 0); --count) {
        const Tile_coordinate position = path[count - 1];
        if (!is_taken(m_tiles, *m_state, m_unit, position) && can_return_from(position, follow_way(m_tiles, *m_state, m_unit, path.first(count)))) {
            out_route.return_hex = position;
            return;
        }
    }
}

auto Route_planner::find_way_back(const Tile_coordinate from) -> std::optional<Way_back>
{
    const std::optional<int> steps = get_return_map().get_step_count(from);
    if (!steps.has_value()) {
        return std::nullopt;
    }
    Way_back way{.place = from, .steps = steps.value()};
    if (steps.value() > 0) {
        m_return_map.get_path(from, m_path);
        way.place = m_path.back();
    }
    if (!has_own_city(m_tiles, *m_state, m_unit.player, way.place)) {
        const std::vector<Unit>::const_iterator carrier = std::find_if(
            m_state->units.begin(), m_state->units.end(),
            [this, &way](const Unit& other) -> bool { return (other.location == way.place) && has_room_for(m_tiles, other, m_unit); }
        );
        way.carrier = carrier->id;
    }
    return way;
}

auto Route_planner::get_steps_back(const Tile_coordinate from) -> std::optional<int>
{
    return get_return_map().get_step_count(from);
}

auto Route_planner::find_path_home(std::vector<Tile_coordinate>& out_path) -> bool
{
    if (m_refuel_place == Refuel_place::own_city) {
        return find_path_to_city(out_path);
    }
    find_refuel_places(m_tiles, *m_state, m_unit, m_refuel_place, m_cities);
    std::optional<Tile_coordinate> best;
    for (const Tile_coordinate place : m_cities) {
        const std::optional<uint64_t> weight = get_weight(place);
        if (weight.has_value() && (place != m_unit.location) && (!best.has_value() || (weight.value() < get_weight(best.value()).value()))) {
            best = place;
        }
    }
    if (!best.has_value()) {
        return false;
    }
    get_path(best.value(), out_path);
    if (static_cast<int>(out_path.size()) > m_unit.fuel) {
        const Return_map& return_map = get_return_map();
        if (return_map.get_step_count(m_unit.location).has_value()) {
            return_map.get_path(m_unit.location, out_path);
        }
    }
    return !out_path.empty();
}

auto Route_planner::find_path_to_city(std::vector<Tile_coordinate>& out_path) -> bool
{
    find_refuel_places(m_tiles, *m_state, m_unit, Refuel_place::own_city, m_cities);
    std::optional<Tile_coordinate> best;
    for (const Tile_coordinate city : m_cities) {
        const std::optional<uint64_t> weight = get_weight(city);
        if (weight.has_value() && (!best.has_value() || (weight.value() < get_weight(best.value()).value()))) {
            best = city;
        }
    }
    if (!best.has_value()) {
        return false;
    }
    get_path(best.value(), out_path);
    const bool has_tank = m_tiles.get_unit_type(m_unit.type).fuel > 0;
    if (has_tank && (static_cast<int>(out_path.size()) > m_unit.fuel)) {
        const Return_map& city_map = get_city_map();
        if (city_map.get_step_count(m_unit.location).has_value()) {
            city_map.get_path(m_unit.location, out_path);
        }
    }
    return !out_path.empty();
}

} // namespace hextiles

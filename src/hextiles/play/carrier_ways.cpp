#include "carrier_ways.hpp"

#include "cargo.hpp"
#include "game_rules.hpp"
#include "route_planner.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <limits>
#include <optional>

namespace hextiles {

namespace {

[[nodiscard]] auto can_drop(const Unit_type& type) -> bool
{
    return (type.flags & (1u << Unit_flags::bit_has_parachute)) != 0u;
}

[[nodiscard]] auto is_ship(const Unit_type& type) -> bool
{
    return (type.battle_type == Battle_type::bit_sea) || (type.battle_type == Battle_type::bit_underwater);
}

}

Carrier_ways::Carrier_ways(const Tiles& tiles)
    : m_tiles  {tiles}
    , m_regions{tiles}
{
}

void Carrier_ways::start(const Game_state& state, const int player)
{
    m_state      = &state;
    m_player     = player;
    m_technology = get_usable_technology(state.players.at(static_cast<std::size_t>(player)).technology, state.parameters.technology_factor);
    m_regions.clear();
}

auto Carrier_ways::can_make(const Unit_type& type) const -> bool
{
    return can_be_produced(type) && (type.tech_level <= m_technology);
}

auto Carrier_ways::find_region(const Unit_type& type, const Tile_coordinate position) -> std::optional<int>
{
    return m_regions.find_region(*m_state, m_player, type.move_type_bits, position);
}

auto Carrier_ways::has_room(const Unit& carrier, const Unit& unit) const -> bool
{
    return (carrier.cargo_used + get_cargo_size(m_tiles, unit)) <= m_tiles.get_unit_type(carrier.type).cargo_space;
}

auto Carrier_ways::find_free_one(const Carrier& carrier, const Unit& unit) const -> unit_id_t
{
    const std::vector<Unit>::const_iterator i = std::find_if(
        m_state->units.begin(), m_state->units.end(),
        [this, &carrier, &unit](const Unit& other) -> bool { return (other.player == m_player) && (other.type == carrier.type) && has_room(other, unit); }
    );
    return (i != m_state->units.end()) ? i->id : no_unit_id;
}

// One for each water
void Carrier_ways::collect_shores(const Unit& unit, const Unit_type& ship, const Tile_coordinate place, std::vector<Shore>& out_shores)
{
    out_shores.clear();
    const Unit_type&         type   = m_tiles.get_unit_type(unit.type);
    const std::optional<int> region = find_region(type, place);
    if (!region.has_value()) {
        return;
    }
    const Map& map = m_state->map;
    map.for_each_tile(
        [this, &unit, &ship, &type, &map, &region, &out_shores, place](const Tile_coordinate position) -> void {
            if (find_region(type, position) != region) {
                return;
            }
            const int  distance = map.distance(position, place);
            const auto add      = [this, &unit, &ship, &out_shores, position, distance](const Tile_coordinate ship_hex) -> void {
                const std::optional<int> water = find_region(ship, ship_hex);
                if (!water.has_value()) {
                    return;
                }
                const std::vector<Shore>::iterator shore = std::find_if(
                    out_shores.begin(), out_shores.end(), [&water](const Shore& entry) -> bool { return entry.water == water.value(); }
                );
                const bool is_better = (shore == out_shores.end()) || (distance < shore->distance);
                if (!is_better || ((position != unit.location) && (is_taken(m_tiles, *m_state, unit, position) || is_deadly_step(m_tiles, *m_state, unit, position)))) {
                    return;
                }
                ((shore != out_shores.end()) ? *shore : out_shores.emplace_back()) = Shore{.water = water.value(), .hex = position, .distance = distance};
            };
            add(position); // a port
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                add(map.neighbor(position, direction));
            }
        }
    );
}

auto Carrier_ways::plan_ship(const Unit& unit, const Carrier& carrier, const Tile_coordinate target, Carrier_option& option) -> Carrier_obstacle
{
    if (carrier.loaded_one != nullptr) {
        const std::optional<int> water = find_region(carrier.info, unit.location);
        m_shores_here.clear();
        if (water.has_value()) {
            m_shores_here.push_back(Shore{.water = water.value(), .hex = unit.location, .distance = 0});
        }
    } else {
        collect_shores(unit, carrier.info, unit.location, m_shores_here);
    }
    if (m_shores_here.empty()) {
        return Carrier_obstacle::no_shore_here;
    }
    collect_shores(unit, carrier.info, target, m_shores_there);
    Carrier_obstacle obstacle      = Carrier_obstacle::no_common_water;
    int              best_distance = std::numeric_limits<int>::max();
    for (const Shore& here : m_shores_here) {
        for (const Shore& there : m_shores_there) {
            if ((here.water != there.water) || ((here.distance + there.distance) >= best_distance)) {
                continue;
            }
            unit_id_t ship     = (carrier.loaded_one != nullptr) ? carrier.loaded_one->id : no_unit_id;
            bool      has_port = false;
            for (const Unit& own : m_state->units) {
                if ((own.player != m_player) || (ship != no_unit_id) || (find_region(carrier.info, own.location) != here.water)) {
                    continue;
                }
                if ((own.type == carrier.type) && has_room(own, unit)) {
                    ship = own.id;
                }
                has_port = has_port || (is_city(m_tiles, own) && carrier.can_be_made);
            }
            if ((ship == no_unit_id) && !has_port) {
                obstacle = (obstacle == Carrier_obstacle::none) ? obstacle : Carrier_obstacle::no_port;
                continue;
            }
            obstacle          = Carrier_obstacle::none;
            best_distance     = here.distance + there.distance;
            option.carrier    = ship;
            option.load_hex   = here.hex;
            option.unload_hex = there.hex;
        }
    }
    return obstacle;
}

void Carrier_ways::collect_region_cities(const Unit& unit, const Tile_coordinate place, std::vector<Tile_coordinate>& out_cities)
{
    const Unit_type&         type   = m_tiles.get_unit_type(unit.type);
    const std::optional<int> region = find_region(type, place);
    find_refuel_places(m_tiles, *m_state, unit, Refuel_place::own_city, out_cities);
    std::erase_if(out_cities, [this, &type, &region](const Tile_coordinate city) -> bool { return !region.has_value() || (find_region(type, city) != region); });
}

void Carrier_ways::collect_departures(const Unit& unit, const Carrier& carrier, std::vector<Tile_coordinate>& out_places)
{
    if (carrier.loaded_one != nullptr) {
        out_places.assign(1, unit.location);
    } else {
        collect_region_cities(unit, unit.location, out_places);
    }
}

auto Carrier_ways::plan_air(const Unit& unit, const Carrier& carrier, const Tile_coordinate target, Carrier_option& option) -> Carrier_obstacle
{
    collect_departures(unit, carrier, m_departures);
    if (m_departures.empty()) {
        return Carrier_obstacle::no_city_here;
    }
    collect_region_cities(unit, target, m_arrivals);
    if (m_arrivals.empty()) {
        return Carrier_obstacle::no_city_there;
    }
    const int fuel       = (carrier.loaded_one != nullptr) ? carrier.loaded_one->fuel : carrier.info.fuel;
    int       best_steps = std::numeric_limits<int>::max();
    m_flight.update(m_tiles, *m_state, make_possible_unit(m_tiles, m_player, carrier.type, m_departures.front()), m_arrivals);
    for (const Tile_coordinate departure : m_departures) {
        const std::optional<int> steps = m_flight.get_step_count(departure);
        if (!steps.has_value() || (steps.value() > fuel) || (steps.value() >= best_steps)) {
            continue;
        }
        m_flight.get_path(departure, m_path);
        best_steps        = steps.value();
        option.load_hex   = departure;
        option.unload_hex = m_path.empty() ? departure : m_path.back();
    }
    option.carrier = (carrier.loaded_one != nullptr) ? carrier.loaded_one->id : find_free_one(carrier, unit);
    return (best_steps < std::numeric_limits<int>::max()) ? Carrier_obstacle::none : Carrier_obstacle::out_of_range;
}

auto Carrier_ways::plan_parachute(const Unit& unit, const Carrier& carrier, const Tile_coordinate target, Carrier_option& option) -> Carrier_obstacle
{
    collect_departures(unit, carrier, m_departures);
    if (m_departures.empty()) {
        return Carrier_obstacle::no_city_here;
    }
    const Unit_type&         type     = m_tiles.get_unit_type(unit.type);
    const std::optional<int> region   = find_region(type, target);
    const Unit               aircraft = make_possible_unit(m_tiles, m_player, carrier.type, m_departures.front());
    const int                fuel     = (carrier.loaded_one != nullptr) ? carrier.loaded_one->fuel : aircraft.fuel;
    const Map&               map      = m_state->map;
    int                      best_distance = std::numeric_limits<int>::max();
    find_refuel_places(m_tiles, *m_state, aircraft, Refuel_place::own_city, m_arrivals);
    m_flight     .update(m_tiles, *m_state, aircraft, m_departures);
    m_flight_back.update(m_tiles, *m_state, aircraft, m_arrivals);
    map.for_each_tile(
        [&](const Tile_coordinate position) -> void {
            const std::optional<int> steps      = m_flight     .get_step_count(position);
            const std::optional<int> steps_back = m_flight_back.get_step_count(position);
            if (!steps.has_value() || !steps_back.has_value() || ((steps.value() + std::max(1, steps_back.value())) > fuel)) {
                return;
            }
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                const Tile_coordinate hex      = map.neighbor(position, direction);
                const int             distance = map.distance(hex, target);
                if (
                    (distance >= best_distance) || (find_region(type, hex) != region) ||
                    is_taken(m_tiles, *m_state, unit, hex) || is_deadly_step(m_tiles, *m_state, unit, hex)
                ) {
                    continue;
                }
                best_distance     = distance;
                option.unload_hex = hex;
                if (steps.value() == 0) {
                    option.load_hex = position;
                } else {
                    m_flight.get_path(position, m_path);
                    option.load_hex = m_path.back();
                }
            }
        }
    );
    option.carrier = (carrier.loaded_one != nullptr) ? carrier.loaded_one->id : find_free_one(carrier, unit);
    return (best_distance < std::numeric_limits<int>::max()) ? Carrier_obstacle::none : Carrier_obstacle::out_of_range;
}

auto Carrier_ways::find_option(const Unit& unit, const Carrier_way way, const Tile_coordinate target) -> Carrier_option
{
    Carrier_option   option{.way = way};
    const Unit_type& unit_type = m_tiles.get_unit_type(unit.type);
    if (!m_state->known_terrain[static_cast<std::size_t>(m_player)].is_known(target)) {
        option.obstacle = Carrier_obstacle::target_unknown;
        return option;
    }
    if (!can_enter_terrain(m_tiles, *m_state, unit, target)) {
        option.obstacle = Carrier_obstacle::target_terrain;
        return option;
    }
    if ((way == Carrier_way::by_parachute) && !can_drop(unit_type)) {
        option.obstacle = Carrier_obstacle::no_parachute;
        return option;
    }
    const Unit* const loaded_one = (unit.carrier != no_unit_id) ? m_state->find_unit(unit.carrier) : nullptr;
    option.obstacle = Carrier_obstacle::not_cargo;
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type_id) {
        const Unit_type& type       = m_tiles.get_unit_type(type_id);
        const bool       is_of_kind = (way == Carrier_way::by_ship) ? is_ship(type) : is_aircraft(type);
        if (!is_of_kind || !can_be_produced(type) || ((type.cargo_types & unit_type.move_type_bits) == 0u) || (type.cargo_space < get_cargo_size(m_tiles, unit))) {
            continue;
        }
        const Carrier carrier{
            .type = type_id, .info = type, .can_be_made = can_make(type),
            .loaded_one = ((loaded_one != nullptr) && (loaded_one->type == type_id)) ? loaded_one : nullptr
        };
        Carrier_option candidate{.way = way, .obstacle = Carrier_obstacle::no_technology, .type = type_id};
        if (carrier.can_be_made || (carrier.loaded_one != nullptr) || (find_free_one(carrier, unit) != no_unit_id)) {
            candidate.obstacle =
                (way == Carrier_way::by_ship) ? plan_ship(unit, carrier, target, candidate) :
                (way == Carrier_way::by_air)  ? plan_air (unit, carrier, target, candidate) :
                                                plan_parachute(unit, carrier, target, candidate);
        }
        if (candidate.obstacle == Carrier_obstacle::none) {
            return candidate;
        }
        if (candidate.obstacle > option.obstacle) {
            option = candidate;
        }
    }
    return option;
}

auto Carrier_ways::find_options(const Unit& unit, const Tile_coordinate target) -> Carrier_options
{
    return Carrier_options{
        find_option(unit, Carrier_way::by_ship,      target),
        find_option(unit, Carrier_way::by_air,       target),
        find_option(unit, Carrier_way::by_parachute, target)
    };
}

} // namespace hextiles

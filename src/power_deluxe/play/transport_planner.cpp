#include "transport_planner.hpp"

#include "cargo.hpp"
#include "enemy_memory.hpp"
#include "game_rules.hpp"
#include "route_planner.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <cmath>
#include <limits>

namespace power_deluxe {

namespace {

constexpr std::size_t max_kept_fields = 256; // searches of a turn
constexpr std::size_t max_departures  = 4;   // own cities that a flight is compared from, those that can be used first

// The first number of the key of a search
enum class Search_kind : int {
    ways_from = 0,
    ways_to,
    ways_of_made,
    ways_to_unload,
    ways_to_load,
    gathering,
    landing,
    last_way
};

[[nodiscard]] auto can_drop(const Unit_type& type) -> bool
{
    return (type.flags & (1u << Unit_flags::bit_has_parachute)) != 0u;
}

[[nodiscard]] auto loads_only_in_city(const Unit_type& type) -> bool
{
    return (type.flags & (1u << Unit_flags::bit_city_load)) != 0u;
}

[[nodiscard]] auto add(const int lhs, const int rhs) -> int
{
    return ((lhs == Travel_field::no_way) || (rhs == Travel_field::no_way)) ? Travel_field::no_way : (lhs + rhs);
}

void add_to_key(std::vector<int>& key, const Tile_coordinate position)
{
    key.push_back(position.x);
    key.push_back(position.y);
}

// What the cost of entering a hex depends on
void add_to_key(std::vector<int>& key, const Unit& unit)
{
    key.push_back(unit.type);
    key.push_back(unit.hit_points);
    key.push_back(unit.terrain_defense);
}

void start_key(std::vector<int>& key, const Search_kind kind)
{
    key.clear();
    key.push_back(static_cast<int>(kind));
}

// The entry with the key; when there is none a new one, which is_new tells
template <typename T>
[[nodiscard]] auto find_entry(std::deque<T>& entries, std::size_t& count, const std::vector<int>& key, bool& is_new) -> T&
{
    for (std::size_t i = 0; i < count; ++i) {
        if (entries[i].key == key) {
            is_new = false;
            return entries[i];
        }
    }
    if (count == entries.size()) {
        entries.emplace_back();
    }
    T& entry = entries[count++];
    entry.key = key;
    is_new    = true;
    return entry;
}

}

auto c_str(const Transport_way way) -> const char*
{
    switch (way) {
        case Transport_way::by_ship:      return "By ship";
        case Transport_way::by_air:       return "By air";
        case Transport_way::by_parachute: return "By parachute";
        default:                          return "?";
    }
}

auto c_str(const Transport_obstacle obstacle) -> const char*
{
    switch (obstacle) {
        case Transport_obstacle::none:               return "OK";
        case Transport_obstacle::no_units:           return "There are no units to carry";
        case Transport_obstacle::target_unknown:     return "The target is not explored";
        case Transport_obstacle::target_terrain:     return "A unit cannot enter the target";
        case Transport_obstacle::no_parachute:       return "A unit has no parachute";
        case Transport_obstacle::aboard_another:     return "A unit is aboard another carrier";
        case Transport_obstacle::not_cargo:          return "No type of carrier takes these units";
        case Transport_obstacle::no_carrier:         return "There is no carrier";
        case Transport_obstacle::no_shore_here:      return "The units cannot come to a ship";
        case Transport_obstacle::no_city_here:       return "The units cannot come to an own city";
        case Transport_obstacle::no_shore_there:     return "There is no place to land that leads to the target";
        case Transport_obstacle::no_city_there:      return "There is no city that leads to the target";
        case Transport_obstacle::no_connection:    return "No explored way connects the units with the target";
        case Transport_obstacle::no_way_for_carrier: return "The carrier cannot come to the units";
        case Transport_obstacle::not_enough_fuel:    return "The carrier has too little fuel to come back";
        case Transport_obstacle::too_dangerous:      return "The way is too dangerous";
        default:                                     return "?";
    }
}

auto find_best(const Transport_plans& plans) -> const Transport_plan*
{
    const Transport_plan* best = nullptr;
    for (const Transport_plan& plan : plans) {
        if (plan.obstacle != Transport_obstacle::none) {
            continue;
        }
        if ((best == nullptr) || (plan.turns < best->turns) || ((plan.turns == best->turns) && (plan.risk < best->risk))) {
            best = &plan;
        }
    }
    return best;
}

Transport_planner::Transport_planner(const Tiles& tiles)
    : m_tiles  {tiles}
    , m_dangers{tiles}
{
}

auto Transport_planner::get_index(const Tile_coordinate position) const -> std::size_t
{
    return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(m_state->map.width()));
}

auto Transport_planner::get_hex(const std::size_t index) const -> Tile_coordinate
{
    const std::size_t width = static_cast<std::size_t>(m_state->map.width());
    return Tile_coordinate{static_cast<coordinate_t>(index % width), static_cast<coordinate_t>(index / width)};
}

auto Transport_planner::is_ship(const Unit_type& type) const -> bool
{
    return (type.battle_type == Battle_type::bit_sea) || (type.battle_type == Battle_type::bit_underwater);
}

auto Transport_planner::can_take(const Unit_type& carrier, const Unit& unit) const -> bool
{
    return ((carrier.cargo_types & m_tiles.get_unit_type(unit.type).move_type_bits) != 0u) && (get_cargo_size(m_tiles, unit) <= carrier.cargo_space);
}

auto Transport_planner::is_own_city(const Tile_coordinate position) const -> bool
{
    return m_city_hexes[get_index(position)] != 0;
}

auto Transport_planner::has_enemy(const Tile_coordinate position) const -> bool
{
    return m_enemy_hexes[get_index(position)] != 0;
}

auto Transport_planner::can_load_in(const Unit_type& carrier, const Tile_coordinate position) const -> bool
{
    return !loads_only_in_city(carrier) || is_own_city(position);
}

auto Transport_planner::is_open(const Unit& unit, const Tile_coordinate position) const -> bool
{
    const std::size_t index = get_index(position);
    if (m_enemy_hexes[index] != 0) {
        return false;
    }
    if ((position == unit.location) && (unit.carrier == no_unit_id)) {
        return true;
    }
    return (m_city_hexes[index] != 0)
        ? (m_own_counts[index] < own_city_stack_limit)
        : ((m_own_masks[index] & (1u << m_tiles.get_unit_type(unit.type).battle_type)) == 0u);
}

void Transport_planner::update(const Game_state& state, const int player, const Enemy_memory& enemies)
{
    const bool is_same_source = (m_state == &state) && (m_player == player) && (m_enemies == &enemies);
    m_state   = &state;
    m_player  = player;
    m_enemies = &enemies;

    const std::size_t hex_count = static_cast<std::size_t>(state.map.width()) * static_cast<std::size_t>(state.map.height());
    m_enemy_hexes.assign(hex_count, 0);
    m_own_masks  .assign(hex_count, 0);
    m_own_counts .assign(hex_count, 0);
    m_city_hexes .assign(hex_count, 0);
    m_own_cities .clear();
    m_neighbors.update(state.map);
    m_new_signature.clear();
    m_new_signature.push_back(state.turn);
    for (const Unit& unit : state.units) {
        const std::size_t index = get_index(unit.location);
        const bool        city  = is_city(m_tiles, unit);
        if (unit.player != player) {
            m_enemy_hexes[index] = 1;
            m_new_signature.push_back(static_cast<int>(unit.id));
            m_new_signature.push_back(unit.type);
            m_new_signature.push_back(static_cast<int>(unit.mode));
            add_to_key(m_new_signature, unit.location);
            continue;
        }
        if (unit.carrier != no_unit_id) {
            continue;
        }
        m_own_masks [index] |= static_cast<uint8_t>(1u << m_tiles.get_unit_type(unit.type).battle_type);
        m_own_counts[index] += 1;
        if (city) {
            m_city_hexes[index] = 1;
            m_own_cities.push_back(unit.location);
            add_to_key(m_new_signature, unit.location);
        }
    }
    for (const std::pair<const unit_id_t, Enemy_note>& entry : enemies.get_notes()) {
        m_new_signature.push_back(static_cast<int>(entry.first));
        m_new_signature.push_back(entry.second.turn);
        add_to_key(m_new_signature, entry.second.location);
    }

    const Known_terrain& terrain      = state.known_terrain[static_cast<std::size_t>(player)];
    const bool           is_new_turn = m_signature.empty() || (m_signature[0] != state.turn);
    const bool           is_new_map   = !(m_terrain == terrain);
    if (is_new_turn) {
        m_refused_hexes.clear();
    }
    if (is_same_source && !is_new_map && (m_signature == m_new_signature) && (m_field_count < max_kept_fields)) {
        return;
    }
    if (is_new_map) {
        m_terrain = terrain;
    }
    m_signature      = m_new_signature;
    m_field_count    = 0;
    m_cost_count     = 0;
    m_path_count     = 0;
    m_entering_count = 0;
    m_closed_count   = 0;
    m_home_count     = 0;
    ++m_revision;
    m_dangers.start(state, player, enemies);
}

void Transport_planner::close_hex(const Tile_coordinate position)
{
    m_refused_hexes.push_back(position);
    m_field_count    = 0;
    m_cost_count     = 0;
    m_path_count     = 0;
    m_entering_count = 0;
    m_closed_count   = 0;
    ++m_revision;
}

auto Transport_planner::get_revision() const -> int
{
    return m_revision;
}

auto Transport_planner::get_state() const -> const Game_state&
{
    return *m_state;
}

void Transport_planner::find_carriers(const std::span<const Unit> units, std::vector<Transport_carrier>& out_carriers) const
{
    out_carriers.clear();
    const auto is_one_of_units = [units](const unit_id_t id) -> bool {
        return std::any_of(units.begin(), units.end(), [id](const Unit& unit) -> bool { return unit.id == id; });
    };
    const auto takes_all = [this, units](const Unit_type& type) -> bool {
        return (type.cargo_space > 0) && std::all_of(units.begin(), units.end(), [this, &type](const Unit& unit) -> bool { return can_take(type, unit); });
    };
    const std::span<const Unit>::iterator loaded = std::find_if(units.begin(), units.end(), [](const Unit& unit) -> bool { return unit.carrier != no_unit_id; });
    for (const Unit& own : m_state->units) {
        if ((own.player != m_player) || (own.carrier != no_unit_id) || is_one_of_units(own.id) || !takes_all(m_tiles.get_unit_type(own.type))) {
            continue;
        }
        const bool has_other_cargo = (own.cargo_used > 0) && std::any_of(
            m_state->units.begin(), m_state->units.end(),
            [&own, &is_one_of_units](const Unit& other) -> bool { return (other.carrier == own.id) && !is_one_of_units(other.id); }
        );
        if (!has_other_cargo && ((loaded == units.end()) || (loaded->carrier == own.id))) {
            out_carriers.push_back(Transport_carrier{.unit = own.id, .type = own.type});
        }
    }
    if (loaded != units.end()) {
        return;
    }
    const int technology = get_usable_technology(m_state->players[static_cast<std::size_t>(m_player)].technology, m_state->parameters.technology_factor);
    for (unit_t id = 1; id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++id) {
        const Unit_type& type = m_tiles.get_unit_type(id);
        if (!can_be_produced(type) || (type.tech_level > technology) || !takes_all(type)) {
            continue;
        }
        for (const Unit& city : m_state->units) {
            if (
                (city.player == m_player) && is_city(m_tiles, city) &&
                can_be_produced_at(m_tiles, m_state->map, type, city.location)
            ) {
                const int time = get_production_time(m_tiles, m_state->map, city, id, m_state->parameters.production_factor);
                out_carriers.push_back(Transport_carrier{.type = id, .city = city.location, .turns = std::max(1, time - get_kept_progress(m_tiles, city, id))});
            }
        }
    }
}

auto Transport_planner::get_level(const double max_risk) -> int
{
    return static_cast<int>(std::ceil(std::clamp(max_risk, 0.0, 1.0) * 1000.0));
}

auto Transport_planner::get_way_level(const double max_risk, const Unit& carrier) -> int
{
    return std::max(get_level(max_risk), get_level(m_dangers.get_danger(carrier.type, carrier.location)));
}

auto Transport_planner::get_closed(const unit_t type, const int level) -> const Closed_hexes&
{
    m_key.assign({(level < any_risk) ? type : 0, level});
    bool           is_new = false;
    Cached_closed& entry  = find_entry(m_closed, m_closed_count, m_key, is_new);
    if (is_new) {
        entry.hexes = m_enemy_hexes;
        for (const Tile_coordinate position : m_refused_hexes) {
            entry.hexes[get_index(position)] = 1;
        }
        if (level < any_risk) {
            const std::vector<double>& dangers = m_dangers.get_dangers(type);
            const double               limit   = static_cast<double>(level) / 1000.0;
            for (std::size_t i = 0; i < dangers.size(); ++i) {
                entry.hexes[i] |= (dangers[i] > limit) ? 1 : 0;
            }
        }
    }
    return entry.hexes;
}

auto Transport_planner::get_ways_from(const Unit& unit, const int level) -> const Travel_field&
{
    const Closed_hexes& closed = get_closed(unit.type, level);
    start_key(m_key, Search_kind::ways_from);
    add_to_key(m_key, unit);
    add_to_key(m_key, unit.location);
    m_key.push_back(unit.move_points);
    m_key.push_back(level);
    bool          is_new = false;
    Cached_field& entry  = find_entry(m_fields, m_field_count, m_key, is_new);
    if (is_new) {
        const Travel_seed seed = make_travel_start(m_tiles, unit);
        entry.field.run(m_state->map, m_neighbors, get_entering(unit), Travel_direction::from_seeds, std::span<const Travel_seed>{&seed, 1}, closed);
    }
    return entry.field;
}

auto Transport_planner::get_ways_to(const Unit& unit, const Tile_coordinate target) -> const Travel_field&
{
    const Closed_hexes& closed = get_closed(unit.type, any_risk);
    start_key(m_key, Search_kind::ways_to);
    add_to_key(m_key, unit);
    add_to_key(m_key, target);
    bool          is_new = false;
    Cached_field& entry  = find_entry(m_fields, m_field_count, m_key, is_new);
    if (is_new) {
        const Travel_seed seed{.hex = target};
        entry.field.run(m_state->map, m_neighbors, get_entering(unit), Travel_direction::to_seeds, std::span<const Travel_seed>{&seed, 1}, closed);
    }
    return entry.field;
}

auto Transport_planner::get_carrier_ways(const Carrier_case& carrier, const int level) -> const Travel_field&
{
    if (!carrier.is_made) {
        return get_ways_from(carrier.unit, level);
    }
    const Closed_hexes& closed = get_closed(carrier.unit.type, level);
    start_key(m_key, Search_kind::ways_of_made);
    m_key.push_back(carrier.unit.type);
    m_key.push_back(level);
    for (const Travel_seed& seed : carrier.starts) {
        add_to_key(m_key, seed.hex);
        m_key.push_back(seed.cost);
    }
    bool          is_new = false;
    Cached_field& entry  = find_entry(m_fields, m_field_count, m_key, is_new);
    if (is_new) {
        entry.field.run(m_state->map, m_neighbors, get_entering(carrier.unit), Travel_direction::from_seeds, carrier.starts, closed);
    }
    return entry.field;
}

auto Transport_planner::get_entering(const Unit& unit) -> const Travel_costs&
{
    m_key.clear();
    add_to_key(m_key, unit);
    bool             is_new = false;
    Cached_entering& entry  = find_entry(m_entering, m_entering_count, m_key, is_new);
    if (is_new) {
        find_travel_costs(m_tiles, *m_state, unit, entry.costs);
    }
    return entry.costs;
}

auto Transport_planner::can_enter(const Unit& unit, const Tile_coordinate position) -> bool
{
    return get_entering(unit)[get_index(position)].can_enter;
}

auto Transport_planner::get_cost(const Travel_cost& cost) -> int
{
    return cost.can_enter ? (cost.time + cost.damage + 1) : Travel_field::no_way;
}

auto Transport_planner::get_home(const Unit& carrier) -> const Cached_home&
{
    m_key.assign(1, carrier.type);
    bool         is_new = false;
    Cached_home& entry  = find_entry(m_homes, m_home_count, m_key, is_new);
    if (is_new) {
        const Refuel_place kind = is_aircraft(m_tiles.get_unit_type(carrier.type)) ? Refuel_place::own_city_or_carrier : Refuel_place::own_city;
        find_refuel_places(m_tiles, *m_state, carrier, kind, m_path);
        entry.has_place = !m_path.empty();
        entry.map.update(m_tiles, *m_state, carrier, m_path);
    }
    return entry;
}

auto Transport_planner::get_steps_home(const Unit& carrier, const Tile_coordinate from) -> std::optional<int>
{
    const Cached_home& home = get_home(carrier);
    return home.has_place ? home.map.get_step_count(from) : std::nullopt;
}

auto Transport_planner::find_way_home(const Unit& carrier, std::vector<Tile_coordinate>& out_path) -> bool
{
    out_path.clear();
    const std::optional<int> steps = get_steps_home(carrier, carrier.location);
    if (!steps.has_value()) {
        return false;
    }
    if (steps.value() > 0) {
        get_home(carrier).map.get_path(carrier.location, out_path);
    }
    return true;
}

auto Transport_planner::get_flight_fuel(const Unit& aircraft, const Tile_coordinate landing, const Tile_coordinate target) -> std::optional<int>
{
    const Travel_field& ways = get_ways_to(aircraft, target);
    if (ways.get_cost(landing) == Travel_field::no_way) {
        return std::nullopt;
    }
    const int steps      = 1 + ways.get_step_count(landing);
    const int steps_home = get_steps_home(aircraft, target).value_or(steps);
    return steps + std::min(steps, std::max(1, steps_home)) + 1;
}

auto Transport_planner::get_gathering(const std::span<const Unit> units) -> const Costs&
{
    for (const Unit& unit : units) {
        static_cast<void>(get_ways_from(unit, any_risk)); // before the key of the result is made
    }
    start_key(m_key, Search_kind::gathering);
    for (const Unit& unit : units) {
        add_to_key(m_key, unit);
        add_to_key(m_key, unit.location);
        m_key.push_back(unit.move_points);
        m_key.push_back(unit.fuel);
    }
    bool          is_new = false;
    Cached_costs& entry  = find_entry(m_costs, m_cost_count, m_key, is_new);
    if (!is_new) {
        return entry.costs;
    }
    const std::size_t hex_count = m_enemy_hexes.size();
    entry.costs.assign(hex_count, 0);
    for (std::size_t i = 0; i < units.size(); ++i) {
        const Unit& unit    = units[i];
        const auto  is_same = [&unit](const Unit& other) -> bool {
            return (other.location == unit.location) && (other.type == unit.type) && (other.hit_points == unit.hit_points) &&
                (other.terrain_defense == unit.terrain_defense) && (other.move_points == unit.move_points) && (other.fuel == unit.fuel);
        };
        if (std::any_of(units.begin(), units.begin() + static_cast<std::ptrdiff_t>(i), is_same)) {
            continue;
        }
        const Travel_field& ways     = get_ways_from(unit, any_risk);
        const bool          aircraft = is_aircraft(m_tiles.get_unit_type(unit.type));
        m_unit_costs.assign(hex_count, Travel_field::no_way);
        for (std::size_t index = 0; index < hex_count; ++index) {
            const Tile_coordinate position = get_hex(index);
            const int             cost     = (position == unit.location) ? 0 : ways.get_cost(position);
            if ((cost == Travel_field::no_way) || (aircraft && (ways.get_step_count(position) >= unit.fuel))) {
                continue;
            }
            const bool is_left_by_unit = std::any_of(units.begin(), units.end(), [position](const Unit& other) -> bool { return other.location == position; });
            if (!is_left_by_unit && !is_open(unit, position)) {
                continue;
            }
            m_unit_costs[index] = std::min(m_unit_costs[index], cost);
            for (const std::size_t neighbor : m_neighbors.get(index)) {
                m_unit_costs[neighbor] = std::min(m_unit_costs[neighbor], cost);
            }
        }
        for (std::size_t index = 0; index < hex_count; ++index) {
            entry.costs[index] = std::max(entry.costs[index], m_unit_costs[index]);
        }
    }
    return entry.costs;
}

void Transport_planner::add_landing(
    const Unit&                      unit,
    const Tile_coordinate            target,
    const Unload_places              places,
    const bool                       is_from_aircraft,
    const int                        level,
    const std::span<const unit_id_t> mates,
    Costs&                           out_costs
)
{
    const Unit_type&    type         = m_tiles.get_unit_type(unit.type);
    const bool          only_cities  = is_from_aircraft && ((places == Unload_places::cities) || ((places == Unload_places::by_unit) && !can_drop(type)));
    const bool          aircraft     = is_aircraft(type);
    const Closed_hexes& closed       = get_closed(unit.type, level);
    const Travel_field& ways         = get_ways_to(unit, target);
    const Travel_costs& entering     = get_entering(unit);
    const std::size_t   hex_count    = m_enemy_hexes.size();
    out_costs.assign(hex_count, Travel_field::no_way);
    for (std::size_t index = 0; index < hex_count; ++index) {
        const Tile_coordinate position = get_hex(index);
        const int             way      = ways.get_cost(position);
        if ((way == Travel_field::no_way) || (closed[index] != 0)) {
            continue;
        }
        int cost = add(way, get_cost(entering[index]));
        if (cost == Travel_field::no_way) {
            continue;
        }
        if (!is_open(unit, position)) {
            const Unit* const other = find_unit_in_the_way(m_tiles, *m_state, unit, position);
            if ((other == nullptr) || (std::find(mates.begin(), mates.end(), other->id) == mates.end())) {
                continue;
            }
            cost += Travel_field::turn_cost;
        }
        if (aircraft && (get_flight_fuel(unit, position, target).value_or(std::numeric_limits<int>::max()) > type.fuel)) {
            continue;
        }
        for (const std::size_t neighbor : m_neighbors.get(index)) {
            if ((cost < out_costs[neighbor]) && (m_enemy_hexes[neighbor] == 0) && (!only_cities || is_city_terrain(m_tiles, m_state->map, get_hex(neighbor)))) {
                out_costs[neighbor] = cost;
            }
        }
    }
}

auto Transport_planner::get_landing(const Unit& carrier, const std::span<const Unit> units, const Tile_coordinate target, const Unload_places places, const int level) -> const Costs&
{
    const bool is_from_aircraft = is_aircraft(m_tiles.get_unit_type(carrier.type));
    m_types.clear();
    start_key(m_key, Search_kind::landing);
    m_key.push_back(static_cast<int>(places));
    m_key.push_back(is_from_aircraft ? 1 : 0);
    m_key.push_back(level);
    add_to_key(m_key, target);
    for (const Unit& unit : units) {
        if (std::find(m_types.begin(), m_types.end(), unit.type) == m_types.end()) {
            m_types.push_back(unit.type);
            add_to_key(m_key, unit);
        }
    }
    bool          is_new = false;
    Cached_costs& entry  = find_entry(m_costs, m_cost_count, m_key, is_new);
    if (is_new) {
        entry.costs.assign(m_enemy_hexes.size(), 0);
        m_types.clear();
        for (const Unit& unit : units) {
            if (std::find(m_types.begin(), m_types.end(), unit.type) != m_types.end()) {
                continue;
            }
            m_types.push_back(unit.type);
            add_landing(unit, target, places, is_from_aircraft, level, {}, m_unit_costs);
            for (std::size_t index = 0; index < entry.costs.size(); ++index) {
                entry.costs[index] = std::max(entry.costs[index], m_unit_costs[index]);
            }
        }
    }
    return entry.costs;
}

auto Transport_planner::check_request(const Transport_request& request, const Transport_way way) -> Transport_obstacle
{
    if (request.units.empty()) {
        return Transport_obstacle::no_units;
    }
    if (!m_state->known_terrain[static_cast<std::size_t>(m_player)].is_known(request.target)) {
        return Transport_obstacle::target_unknown;
    }
    for (const Unit& unit : request.units) {
        if (!can_enter(unit, request.target)) {
            return Transport_obstacle::target_terrain;
        }
    }
    const auto has_parachute = [this](const Unit& unit) -> bool { return can_drop(m_tiles.get_unit_type(unit.type)); };
    const auto lands = [this, &request](const Transport_carrier& carrier) -> bool {
        const Unit_type& type = m_tiles.get_unit_type(carrier.type);
        return is_aircraft(type) && unloads_anywhere(type) && std::all_of(request.units.begin(), request.units.end(), [this, &type](const Unit& unit) -> bool { return can_take(type, unit); });
    };
    const bool can_all_drop = std::all_of(request.units.begin(), request.units.end(), has_parachute);
    if ((way == Transport_way::by_parachute) && !can_all_drop && std::none_of(request.carriers.begin(), request.carriers.end(), lands)) {
        return Transport_obstacle::no_parachute;
    }
    for (const Unit& unit : request.units) {
        const auto is_carrier = [&unit](const Transport_carrier& carrier) -> bool { return carrier.unit == unit.carrier; };
        if ((unit.carrier != no_unit_id) && std::none_of(request.carriers.begin(), request.carriers.end(), is_carrier)) {
            return Transport_obstacle::aboard_another;
        }
    }
    const auto is_right_type = [this, &request, way](const unit_t id) -> bool {
        const Unit_type& type = m_tiles.get_unit_type(id);
        return
            can_be_produced(type) && (type.cargo_space > 0) && ((way == Transport_way::by_ship) ? is_ship(type) : is_aircraft(type)) &&
            std::all_of(request.units.begin(), request.units.end(), [this, &type](const Unit& unit) -> bool { return can_take(type, unit); });
    };
    bool has_type = false;
    for (unit_t id = 1; id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++id) {
        has_type = has_type || is_right_type(id);
    }
    if (!has_type) {
        return Transport_obstacle::not_cargo;
    }
    const auto is_usable = [&is_right_type](const Transport_carrier& carrier) -> bool { return is_right_type(carrier.type); };
    return std::any_of(request.carriers.begin(), request.carriers.end(), is_usable) ? Transport_obstacle::none : Transport_obstacle::no_carrier;
}

auto Transport_planner::plan(const Transport_request& request, const Transport_way way) -> Transport_plan
{
    Transport_plan best{.way = way, .obstacle = check_request(request, way)};
    if (best.obstacle != Transport_obstacle::none) {
        return best;
    }
    best.obstacle = Transport_obstacle::no_carrier;
    m_waiting.clear();
    for (const Unit& unit : request.units) {
        if (unit.carrier == no_unit_id) {
            m_waiting.push_back(unit);
        }
    }
    const auto is_better = [](const Transport_plan& lhs, const Transport_plan& rhs) -> bool {
        if (lhs.obstacle != rhs.obstacle) {
            return (lhs.obstacle == Transport_obstacle::none) || ((rhs.obstacle != Transport_obstacle::none) && (lhs.obstacle > rhs.obstacle));
        }
        return (lhs.turns < rhs.turns) || ((lhs.turns == rhs.turns) && (lhs.risk < rhs.risk));
    };
    const std::span<const Transport_carrier> carriers = request.carriers;
    for (std::size_t i = 0; i < carriers.size(); ++i) {
        const Transport_carrier& carrier = carriers[i];
        const Unit_type&         type    = m_tiles.get_unit_type(carrier.type);
        const bool               is_made = carrier.unit == no_unit_id;
        const auto               takes   = [this, &type](const Unit& unit) -> bool { return can_take(type, unit); };
        const auto               drops   = [this](const Unit& unit) -> bool { return can_drop(m_tiles.get_unit_type(unit.type)); };
        if ((way == Transport_way::by_parachute) && !unloads_anywhere(type) && !std::all_of(request.units.begin(), request.units.end(), drops)) {
            continue;
        }
        if (
            ((way == Transport_way::by_ship) != is_ship(type)) || (type.cargo_space <= 0) || !std::all_of(request.units.begin(), request.units.end(), takes) ||
            std::any_of(request.units.begin(), request.units.end(), [&carrier](const Unit& unit) -> bool { return (unit.carrier != no_unit_id) && (unit.carrier != carrier.unit); })
        ) {
            continue;
        }
        m_case.is_made = is_made;
        m_case.starts.clear();
        if (is_made) {
            // All cities that can make the type are compared at once
            const auto is_same_type = [&carrier](const Transport_carrier& other) -> bool { return (other.unit == no_unit_id) && (other.type == carrier.type); };
            if (std::any_of(carriers.begin(), carriers.begin() + static_cast<std::ptrdiff_t>(i), is_same_type)) {
                continue;
            }
            for (const Transport_carrier& other : carriers.subspan(i)) {
                if (is_same_type(other) && is_own_city(other.city)) {
                    m_case.starts.push_back(Travel_seed{.hex = other.city, .cost = other.turns * Travel_field::turn_cost});
                }
            }
            if (m_case.starts.empty()) {
                continue;
            }
            m_case.unit = make_possible_unit(m_tiles, m_player, carrier.type, m_case.starts.front().hex);
        } else {
            const Unit* const own = m_state->find_unit(carrier.unit);
            if ((own == nullptr) || (own->player != m_player) || (own->carrier != no_unit_id)) {
                continue;
            }
            m_case.unit = *own;
        }
        const int      level     = get_level(request.max_risk);
        Transport_plan candidate = plan_case(request, way, m_case, level);
        const bool is_safe =
            !m_dangers.has_danger(carrier.type) &&
            std::none_of(request.units.begin(), request.units.end(), [this](const Unit& unit) -> bool { return m_dangers.has_danger(unit.type); });
        if ((candidate.obstacle != Transport_obstacle::none) && (candidate.obstacle != Transport_obstacle::too_dangerous) && !is_safe) {
            const Transport_plan risky = plan_case(request, way, m_case, any_risk);
            if (risky.obstacle == Transport_obstacle::none) {
                candidate          = risky;
                candidate.obstacle = Transport_obstacle::too_dangerous;
            }
        }
        if (is_better(candidate, best)) {
            best = candidate;
        }
    }
    return best;
}

auto Transport_planner::plan_all(const Transport_request& request) -> Transport_plans
{
    return Transport_plans{
        plan(request, Transport_way::by_ship),
        plan(request, Transport_way::by_air),
        plan(request, Transport_way::by_parachute)
    };
}

auto Transport_planner::plan_case(const Transport_request& request, const Transport_way way, Carrier_case& carrier, const int level) -> Transport_plan
{
    Transport_plan plan{.way = way, .carrier = Transport_carrier{.unit = carrier.unit.id, .type = carrier.unit.type}};
    const Choice   choice = (way == Transport_way::by_ship) ? choose_by_ship(request, carrier, level) : choose_by_air(request, way, carrier, level);
    plan.obstacle   = choice.obstacle;
    plan.load_hex   = choice.load_hex;
    plan.unload_hex = choice.unload_hex;
    if (plan.obstacle != Transport_obstacle::none) {
        return plan;
    }
    if (!measure(request, carrier, level, plan)) {
        plan.obstacle = Transport_obstacle::not_enough_fuel;
    } else if ((level < any_risk) && (plan.risk * 1000.0 > static_cast<double>(level))) {
        plan.obstacle = Transport_obstacle::too_dangerous;
    }
    return plan;
}

auto Transport_planner::choose_by_ship(const Transport_request& request, const Carrier_case& carrier, const int level) -> Choice
{
    const Unit&         ship      = carrier.unit;
    const Unit_type&    type      = m_tiles.get_unit_type(ship.type);
    const std::size_t   hex_count = m_enemy_hexes.size();
    const Costs&        landing   = get_landing(ship, request.units, request.target, Unload_places::by_unit, level);
    const Closed_hexes& closed    = get_closed(ship.type, level);
    const auto          is_at     = [&carrier, &ship](const Tile_coordinate position) -> bool { return !carrier.is_made && (position == ship.location); };
    const Travel_costs& entering  = get_entering(ship);
    const auto          is_water  = [&entering](const std::size_t index) -> bool { return entering[index].can_enter; };
    const auto          is_usual  = [this, &ship, &closed, &is_water](const Tile_coordinate position) -> bool {
        const std::size_t                  index     = get_index(position);
        const std::span<const std::size_t> neighbors = m_neighbors.get(index);
        return (closed[index] == 0) && is_water(index) && is_open(ship, position) && std::any_of(neighbors.begin(), neighbors.end(), is_water); // not a city inland
    };
    const auto          can_be_in = [&is_at, &is_usual](const Tile_coordinate position) -> bool { return is_at(position) || is_usual(position); };

    // From each hex of the water to the target
    start_key(m_key, Search_kind::ways_to_unload);
    add_to_key(m_key, ship);
    add_to_key(m_key, request.target);
    m_key.push_back(level);
    m_types.clear();
    for (const Unit& unit : request.units) {
        if (std::find(m_types.begin(), m_types.end(), unit.type) == m_types.end()) {
            m_types.push_back(unit.type);
            add_to_key(m_key, unit);
        }
    }
    if (!carrier.is_made && !is_usual(ship.location)) {
        add_to_key(m_key, ship.location);
    }
    bool          is_new = false;
    Cached_field& unload = find_entry(m_fields, m_field_count, m_key, is_new);
    if (is_new) {
        m_seeds.clear();
        for (std::size_t index = 0; index < hex_count; ++index) {
            if ((landing[index] != Travel_field::no_way) && can_be_in(get_hex(index))) {
                m_seeds.push_back(Travel_seed{.hex = get_hex(index), .cost = landing[index]});
            }
        }
        unload.field.run(m_state->map, m_neighbors, get_entering(ship), Travel_direction::to_seeds, m_seeds, closed);
    }
    bool can_land = false;
    for (std::size_t index = 0; (index < hex_count) && !can_land; ++index) {
        can_land = (landing[index] != Travel_field::no_way) && (unload.field.get_cost(get_hex(index)) != Travel_field::no_way);
    }

    Choice choice{.obstacle = Transport_obstacle::no_shore_here};
    const auto close = [&choice](const Transport_obstacle obstacle) -> void { choice.obstacle = std::max(choice.obstacle, obstacle); };
    if (m_waiting.empty()) {
        choice.load_hex = ship.location;
        choice.obstacle =
            !can_land                                                              ? Transport_obstacle::no_shore_there  :
            (unload.field.get_cost(ship.location) == Travel_field::no_way) ? Transport_obstacle::no_connection :
                                                                                     Transport_obstacle::none;
        if (choice.obstacle == Transport_obstacle::none) {
            choice.unload_hex = unload.field.get_seed(ship.location);
        }
        return choice;
    }
    const Travel_field& ways       = get_carrier_ways(carrier, level);
    const Costs&        gathering  = get_gathering(m_waiting);
    const bool          is_base    = is_aircraft(m_tiles.get_unit_type(m_waiting.front().type)); // aircraft start when the ship is there
    int                 best_cost  = Travel_field::no_way;
    for (std::size_t index = 0; index < hex_count; ++index) {
        if (gathering[index] == Travel_field::no_way) {
            continue;
        }
        const Tile_coordinate position = get_hex(index);
        if ((position != request.load_hex.value_or(position)) || !can_load_in(type, position) || !can_be_in(position)) {
            continue;
        }
        const int way_to_unload = unload.field.get_cost(position);
        const int way_to_load   = ways.get_cost(position);
        if ((way_to_unload == Travel_field::no_way) || (way_to_load == Travel_field::no_way)) {
            close(!can_land ? Transport_obstacle::no_shore_there : (way_to_unload == Travel_field::no_way) ? Transport_obstacle::no_connection : Transport_obstacle::no_way_for_carrier);
            continue;
        }
        const int cost = (is_base ? (way_to_load + gathering[index]) : std::max(way_to_load, gathering[index])) + way_to_unload;
        if (cost < best_cost) {
            best_cost         = cost;
            choice.load_hex   = position;
        }
    }
    if (best_cost != Travel_field::no_way) {
        choice.obstacle   = Transport_obstacle::none;
        choice.unload_hex = unload.field.get_seed(choice.load_hex);
    }
    return choice;
}

auto Transport_planner::choose_by_air(const Transport_request& request, const Transport_way way, const Carrier_case& carrier, const int level) -> Choice
{
    const Unit&      aircraft = carrier.unit;
    const Unit_type& type     = m_tiles.get_unit_type(aircraft.type);
    const Unload_places places = (way == Transport_way::by_air) ? Unload_places::cities : (unloads_anywhere(type) ? Unload_places::anywhere : Unload_places::by_unit);
    const Costs&     landing  = get_landing(aircraft, request.units, request.target, places, level);
    Choice           choice{.obstacle = Transport_obstacle::no_city_here};
    const auto       close    = [&choice](const Transport_obstacle obstacle) -> void { choice.obstacle = std::max(choice.obstacle, obstacle); };

    // Where it can start, and when
    m_departures.clear();
    if (m_waiting.empty()) {
        m_departures.emplace_back(0, aircraft.location);
    } else {
        const Travel_field& ways      = get_carrier_ways(carrier, level);
        const Costs&        gathering = get_gathering(m_waiting);
        for (const Tile_coordinate city : m_own_cities) {
            const int wait = gathering[get_index(city)];
            const int way_to_load = ways.get_cost(city);
            if ((wait == Travel_field::no_way) || (city != request.load_hex.value_or(city))) {
                continue;
            }
            const bool is_here = !carrier.is_made && (city == aircraft.location);
            if ((way_to_load == Travel_field::no_way) || (!is_here && !is_open(aircraft, city))) {
                close(Transport_obstacle::no_way_for_carrier);
            } else if (!carrier.is_made && (ways.get_step_count(city) > aircraft.fuel)) {
                close(Transport_obstacle::not_enough_fuel);
            } else {
                m_departures.emplace_back(std::max(wait, way_to_load), city);
            }
        }
        std::sort(m_departures.begin(), m_departures.end(), [](const std::pair<int, Tile_coordinate>& lhs, const std::pair<int, Tile_coordinate>& rhs) -> bool { return lhs.first < rhs.first; });
        m_departures.resize(std::min(m_departures.size(), max_departures));
    }

    const bool can_land   = std::any_of(landing.begin(), landing.end(), [](const int cost) -> bool { return cost != Travel_field::no_way; });
    const int  spare_fuel = (static_cast<int>(request.units.size()) - 1) / std::max(1, type.cargo_load_count_per_turn); // a turn in the air without a move
    int        best_cost  = Travel_field::no_way;
    for (const std::pair<int, Tile_coordinate>& departure : m_departures) {
        if (!can_land) {
            close((way == Transport_way::by_air) ? Transport_obstacle::no_city_there : Transport_obstacle::no_shore_there);
            break;
        }
        Unit start = aircraft;
        start.location    = departure.second;
        start.move_points = get_mode_values(type, Unit_mode::normal).move_points;
        const Travel_field& flight       = get_ways_from(start, level);
        const bool          is_in_city   = is_own_city(departure.second);
        const int           fuel         = (carrier.is_made || (departure.second != aircraft.location)) ? type.fuel : aircraft.fuel;
        for (std::size_t index = 0; index < landing.size(); ++index) {
            const Tile_coordinate position = get_hex(index);
            const int             cost     = flight.get_cost(position);
            if ((landing[index] == Travel_field::no_way) || (cost == Travel_field::no_way)) {
                continue;
            }
            if ((position != aircraft.location) && !is_open(aircraft, position)) {
                continue;
            }
            const std::optional<int> steps_home = get_steps_home(aircraft, position);
            const int                need       = flight.get_step_count(position) + std::max(is_own_city(position) ? 0 : 1, steps_home.value_or(0)) + spare_fuel;
            if (!steps_home.has_value() || (need > (is_in_city ? type.fuel : fuel))) {
                close(Transport_obstacle::not_enough_fuel);
                continue;
            }
            const int refuel_turns = (need <= fuel) ? 0 : (((need - fuel) + std::max(1, type.refuel_per_turn) - 1) / std::max(1, type.refuel_per_turn));
            const int total         = departure.first + cost + landing[index] + (refuel_turns * Travel_field::turn_cost);
            if (total < best_cost) {
                best_cost         = total;
                choice.load_hex   = departure.second;
                choice.unload_hex = position;
            }
        }
        close(Transport_obstacle::no_connection); // closed by enemies or by terrain that nobody knows
    }
    if (best_cost != Travel_field::no_way) {
        choice.obstacle = Transport_obstacle::none;
    }
    return choice;
}

void Transport_planner::rest(Unit& carrier, int& turn, int& loading_count)
{
    start_next_turn(m_tiles, *m_state, carrier);
    loading_count = 0;
    ++turn;
}

auto Transport_planner::travel(Unit& carrier, int& turn, int& loading_count, const Tile_coordinate goal, const int spare_fuel, const int level) -> bool
{
    if (goal == carrier.location) {
        return true;
    }
    const Unit_type& type  = m_tiles.get_unit_type(carrier.type);
    const auto       go    = [this, &carrier, &turn, &loading_count]() -> bool { // m_path
        const Way_progress progress = follow_way(m_tiles, *m_state, carrier, m_path);
        if (progress.dry_hex.has_value()) {
            return false;
        }
        m_carrier_path.insert(m_carrier_path.end(), m_path.begin(), m_path.end());
        loading_count        = (progress.turns > 1) ? 0 : loading_count;
        turn                += progress.turns - 1;
        carrier.location     = m_path.back();
        carrier.fuel         = progress.fuel;
        carrier.move_points  = progress.move_points;
        carrier.moved        = progress.has_moved;
        return true;
    };
    for (;;) {
        Unit start = carrier;
        start.move_points = get_mode_values(type, Unit_mode::normal).move_points;
        const Travel_field& ways = get_ways_from(start, level);
        if (ways.get_cost(goal) == Travel_field::no_way) {
            return false;
        }
        const std::optional<int> steps_home = get_steps_home(carrier, goal);
        const int                need       = ways.get_step_count(goal) + std::max(is_own_city(goal) ? 0 : 1, steps_home.value_or(0)) + spare_fuel;
        const bool               is_at_home = is_own_city(carrier.location);
        while (is_at_home && (carrier.fuel < need) && (carrier.fuel < type.fuel)) {
            rest(carrier, turn, loading_count);
        }
        if (carrier.fuel >= need) {
            ways.get_path(goal, m_path);
            return go();
        }
        if (is_at_home || is_aircraft(type) || !find_way_home(carrier, m_path) || m_path.empty() || (static_cast<int>(m_path.size()) > carrier.fuel) || !go()) {
            return false;
        }
        while (carrier.fuel < type.fuel) {
            rest(carrier, turn, loading_count);
        }
    }
}

auto Transport_planner::find_landing_hex(
    const Unit&                      unit,
    const Tile_coordinate            unload_hex,
    const Tile_coordinate            target,
    const int                        level,
    const std::span<const unit_id_t> own_places
) -> std::optional<Tile_coordinate>
{
    const Closed_hexes&            closed    = get_closed(unit.type, level);
    const Travel_field&            ways      = get_ways_to(unit, target);
    const Travel_costs&            entering  = get_entering(unit);
    int                            best_cost = Travel_field::no_way;
    std::optional<Tile_coordinate> best;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate position = m_state->map.neighbor(unload_hex, direction);
        if (closed[get_index(position)] != 0) {
            continue;
        }
        if (!is_open(unit, position)) {
            const Unit* const other = find_unit_in_the_way(m_tiles, *m_state, unit, position);
            if ((other == nullptr) || (std::find(own_places.begin(), own_places.end(), other->id) == own_places.end())) {
                continue;
            }
        }
        const int cost = add(ways.get_cost(position), get_cost(entering[get_index(position)]));
        if (cost < best_cost) {
            best_cost = cost;
            best      = position;
        }
    }
    return best;
}

auto Transport_planner::get_terrain_risk(const Unit& unit, const std::span<const Tile_coordinate> path) -> double
{
    if (is_aircraft(m_tiles.get_unit_type(unit.type))) {
        return 0.0;
    }
    // The probability of each number of hit points and of terrain defense
    const std::size_t defenses = static_cast<std::size_t>(unit.terrain_defense) + 1;
    double            lost     = 0.0;
    m_chances.assign(static_cast<std::size_t>(unit.hit_points + 1) * defenses, 0.0);
    m_chances.back() = 1.0;
    for (const Tile_coordinate position : path) {
        const int threat = get_terrain_type_at(m_tiles, m_state->map, position).threat;
        if (threat < 1) {
            continue;
        }
        for (int hit_points = 1; hit_points <= unit.hit_points; ++hit_points) { // damage only lowers both
            for (int defense = 0; defense <= unit.terrain_defense; ++defense) {
                double&   chance = m_chances[(static_cast<std::size_t>(hit_points) * defenses) + static_cast<std::size_t>(defense)];
                const int excess = threat - defense;
                if ((chance == 0.0) || (excess <= 1)) {
                    continue;
                }
                const double part = chance / static_cast<double>(excess);
                chance = part;
                for (int damage = 1; damage < excess; ++damage) {
                    if (damage >= hit_points) {
                        lost += part;
                    } else {
                        m_chances[(static_cast<std::size_t>(hit_points - damage) * defenses) + static_cast<std::size_t>(std::max(0, defense - 1))] += part;
                    }
                }
            }
        }
    }
    return lost;
}

// On land, to the target or next to it
void Transport_planner::find_last_way(const Unit& unit, const Tile_coordinate target, std::vector<Tile_coordinate>& out_path)
{
    out_path.clear();
    if (unit.location == target) {
        return;
    }
    const Closed_hexes& closed = get_closed(unit.type, any_risk);
    start_key(m_key, Search_kind::last_way);
    add_to_key(m_key, unit);
    add_to_key(m_key, unit.location);
    m_key.push_back(unit.move_points);
    add_to_key(m_key, target);
    bool         is_new = false;
    Cached_path& entry  = find_entry(m_paths, m_path_count, m_key, is_new);
    if (is_new) {
        entry.path.clear();
        const Travel_seed                    seed = make_travel_start(m_tiles, unit);
        const Travel_goal                    goal{.target = target, .distance = is_open(unit, target) ? 0 : 1};
        const std::optional<Tile_coordinate> last = m_field.run(m_state->map, m_neighbors, get_entering(unit), Travel_direction::from_seeds, std::span<const Travel_seed>{&seed, 1}, closed, goal);
        if (last.has_value()) {
            m_field.get_path(last.value(), entry.path);
        }
    }
    out_path = entry.path;
}

// Plays the transport through without chance, and without other units in the way
auto Transport_planner::measure(const Transport_request& request, Carrier_case& carrier_case, const int level, Transport_plan& plan) -> bool
{
    Unit             carrier       = carrier_case.unit;
    const Unit_type& type          = m_tiles.get_unit_type(carrier.type);
    int              turn          = 1;
    int              loading_count = carrier.loading_count;
    if (carrier_case.is_made) {
        const Tile_coordinate city = get_carrier_ways(carrier_case, level).get_seed(plan.load_hex);
        const std::span<const Transport_carrier>::iterator made = std::find_if(
            request.carriers.begin(), request.carriers.end(),
            [&carrier, city](const Transport_carrier& other) -> bool { return (other.unit == no_unit_id) && (other.type == carrier.type) && (other.city == city); }
        );
        plan.carrier     = *made;
        carrier.location = city;
        turn             = made->turns + 1;
    }
    const Unit start_carrier = carrier;

    m_passengers.clear();
    for (const Unit& unit : request.units) {
        if (unit.carrier != no_unit_id) {
            m_passengers.push_back(Passenger{.unit = unit});
        }
    }
    for (const Unit& unit : m_waiting) {
        m_passengers.push_back(Passenger{.unit = unit});
    }
    m_ids.clear();
    for (const Unit& unit : request.units) {
        m_ids.push_back(unit.id);
    }

    const auto has_unit_here = [&request](const Tile_coordinate position) -> bool {
        return std::any_of(request.units.begin(), request.units.end(), [position](const Unit& unit) -> bool { return unit.location == position; });
    };
    // Sets the turn in which the unit is next to the carrier
    const auto gather = [this, &plan, &has_unit_here](Passenger& passenger, const int start_turn) -> void {
        Unit& unit = passenger.unit;
        if (start_turn > 1) {
            unit.move_points = get_mode_values(m_tiles.get_unit_type(unit.type), Unit_mode::normal).move_points;
        }
        passenger.turn = start_turn;
        Tile_coordinate     best      = unit.location;
        int                 best_cost = Travel_field::no_way;
        const Travel_field& ways      = get_ways_from(unit, any_risk);
        m_state->map.hex_circle(
            plan.load_hex, 0, 1,
            [&](const Tile_coordinate position) -> void {
                const int cost = (position == unit.location) ? 0 : ways.get_cost(position);
                if ((cost < best_cost) && (is_open(unit, position) || has_unit_here(position))) {
                    best      = position;
                    best_cost = cost;
                }
            }
        );
        if (best == unit.location) {
            return;
        }
        ways.get_path(best, m_path);
        const Way_progress progress = follow_way(m_tiles, *m_state, unit, m_path);
        passenger.turn += progress.turns - 1;
        unit.location    = best;
        unit.move_points = progress.move_points;
    };

    std::size_t done_count = 0;
    while (done_count < m_passengers.size()) {
        const bool is_first_trip = plan.trip_count == 0;
        const int  trip_start    = turn;
        int        space         = type.cargo_space;
        m_trip.clear();
        m_carrier_path.clear();
        if (!is_first_trip || !m_waiting.empty()) {
            if (!travel(carrier, turn, loading_count, plan.load_hex, 0, level)) {
                return false;
            }
        }
        const bool starts_late = is_aircraft(m_tiles.get_unit_type(m_passengers.back().unit.type)); // with the ship there
        for (std::size_t i = done_count; i < m_passengers.size(); ++i) { // whoever fits
            const int size = get_cargo_size(m_tiles, m_passengers[i].unit);
            if (size > space) {
                continue;
            }
            space -= size;
            Passenger passenger = m_passengers[i];
            if (passenger.unit.carrier == no_unit_id) {
                gather(passenger, starts_late ? turn : (is_first_trip ? 1 : trip_start));
            }
            m_passengers.erase(m_passengers.begin() + static_cast<std::ptrdiff_t>(i));
            m_passengers.insert(m_passengers.begin() + static_cast<std::ptrdiff_t>(done_count), passenger);
            ++done_count;
            m_trip.push_back(passenger);
        }
        if (m_trip.empty()) {
            return false;
        }
        std::stable_sort(m_trip.begin(), m_trip.end(), [](const Passenger& lhs, const Passenger& rhs) -> bool { return lhs.turn < rhs.turn; });
        for (Passenger& passenger : m_trip) {
            if (passenger.unit.carrier != no_unit_id) {
                continue;
            }
            while ((turn < passenger.turn) || (loading_count >= type.cargo_load_count_per_turn)) {
                rest(carrier, turn, loading_count);
            }
            if (turn > passenger.turn) {
                passenger.unit.move_points = get_mode_values(m_tiles.get_unit_type(passenger.unit.type), Unit_mode::normal).move_points;
                passenger.turn             = turn;
            }
            ++loading_count;
        }

        const int spare_fuel = is_aircraft(type) ? ((static_cast<int>(m_trip.size()) - 1) / std::max(1, type.cargo_load_count_per_turn)) : 0;
        if (!travel(carrier, turn, loading_count, plan.unload_hex, spare_fuel, level)) {
            return false;
        }
        const std::optional<int> steps_home = get_steps_home(carrier, plan.unload_hex);
        int  taken_places = 0;
        int  places       = 0;
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            const Tile_coordinate position = m_state->map.neighbor(plan.unload_hex, direction);
            const Unit&           unit     = m_trip.front().unit;
            const bool            can_land =
                (get_closed(unit.type, level)[get_index(position)] == 0) && is_open(unit, position) &&
                (get_ways_to(unit, request.target).get_cost(position) != Travel_field::no_way) && can_enter(unit, position);
            places += can_land ? (is_own_city(position) ? own_city_stack_limit : 1) : 0;
        }
        for (Passenger& passenger : m_trip) {
            Unit&                                unit    = passenger.unit;
            const Unit_type&                     info    = m_tiles.get_unit_type(unit.type);
            const std::optional<Tile_coordinate> landing = find_landing_hex(unit, plan.unload_hex, request.target, level, {});
            if (!landing.has_value()) {
                return false;
            }
            const Unit before = unit;
            unit.location = plan.unload_hex;
            for (;;) {
                if (turn > passenger.turn) {
                    unit.move_points = get_mode_values(info, Unit_mode::normal).move_points;
                }
                const int cost = is_aircraft(info) ? 1 : get_terrain_type_at(m_tiles, m_state->map, landing.value()).move_cost;
                if ((loading_count < type.cargo_load_count_per_turn) && (taken_places < std::max(1, places)) && (unit.move_points >= cost)) {
                    unit.move_points -= cost;
                    break;
                }
                rest(carrier, turn, loading_count);
                taken_places = 0;
                if (is_aircraft(type) && (carrier.fuel <= 0)) {
                    return false;
                }
            }
            ++loading_count;
            unit.location       = landing.value();
            unit.moved          = true;
            unit.carrier        = no_unit_id;
            if (is_aircraft(info)) {
                unit.fuel = info.fuel;
            }
            plan.landing_turns = std::max(plan.landing_turns, turn);
            find_last_way(unit, request.target, m_path);
            const Way_progress progress = follow_way(m_tiles, *m_state, unit, m_path);
            const int arrival = turn + progress.turns - 1;
            plan.first_turns = (plan.turns == 0) ? arrival : std::min(plan.first_turns, arrival);
            plan.turns        = std::max(plan.turns, arrival);
            const bool leaves_at_once = !m_path.empty() && (follow_way(m_tiles, *m_state, unit, std::span<const Tile_coordinate>{m_path.data(), 1}).turns == 1);
            taken_places += leaves_at_once ? 0 : 1;
            if ((plan.trip_count == 0) && (&passenger == &m_trip.front())) {
                plan.landing_hex = landing.value();
                m_path.insert(m_path.begin(), landing.value());
                const double danger = m_dangers.get_danger(unit.type, landing.value());
                plan.unit_damage = get_way_damage(m_tiles, *m_state, before, m_path).max_damage;
                plan.risk        = std::max(plan.risk, danger);
            }
        }
        if (is_first_trip) {
            plan.units_per_trip = static_cast<int>(m_trip.size());
        }
        ++plan.trip_count;

        double danger = 0.0;
        for (const Tile_coordinate position : m_carrier_path) {
            danger = std::max(danger, m_dangers.get_danger(carrier.type, position));
        }
        if (m_carrier_path.empty()) {
            danger = m_dangers.get_danger(carrier.type, carrier.location);
        }
        plan.risk           = std::max(plan.risk, 1.0 - ((1.0 - get_terrain_risk(start_carrier, m_carrier_path)) * (1.0 - danger)));
        plan.carrier_damage = std::max(plan.carrier_damage, get_way_damage(m_tiles, *m_state, start_carrier, m_carrier_path).max_damage);
        plan.can_return     = plan.can_return && steps_home.has_value();
    }
    return true;
}

void Transport_planner::fill_own_blocks(const Unit& unit, Closed_hexes& closed_hexes) const
{
    for (const Unit& other : m_state->units) {
        if ((other.player == m_player) && (other.carrier == no_unit_id) && (other.id != unit.id) && !is_open(unit, other.location)) {
            closed_hexes[get_index(other.location)] = 1;
        }
    }
}

auto Transport_planner::find_place(const Unit& unit, const Travel_field& ways, std::vector<Tile_coordinate>& out_path) -> Place
{
    out_path.clear();
    const int cost_here = ways.get_cost(unit.location);
    if (cost_here == 0) {
        return Place{.has_way = true, .is_there = true};
    }
    m_closed_hexes = get_closed(unit.type, any_risk);
    fill_own_blocks(unit, m_closed_hexes);
    const Travel_seed seed = make_travel_start(m_tiles, unit);
    m_field.run(m_state->map, m_neighbors, get_entering(unit), Travel_direction::from_seeds, std::span<const Travel_seed>{&seed, 1}, m_closed_hexes);
    Tile_coordinate best      = unit.location;
    int             best_cost = cost_here;
    int             best_way  = 0;
    for (std::size_t index = 0; index < m_closed_hexes.size(); ++index) {
        const Tile_coordinate position = get_hex(index);
        const int             cost     = ways.get_cost(position);
        const int             way      = m_field.get_cost(position);
        if ((way != Travel_field::no_way) && ((cost < best_cost) || ((cost == best_cost) && (best != unit.location) && (way < best_way)))) {
            best      = position;
            best_cost = cost;
            best_way  = way;
        }
    }
    if (best != unit.location) {
        m_field.get_path(best, out_path);
    }
    return Place{.has_way = best_cost != Travel_field::no_way, .is_there = false};
}

auto Transport_planner::find_way_to_target(const Unit& unit, const Tile_coordinate target, std::vector<Tile_coordinate>& out_path) -> Place
{
    return find_place(unit, get_ways_to(unit, target), out_path);
}

auto Transport_planner::find_way_to_load(const Unit& unit, const Tile_coordinate load_hex, std::vector<Tile_coordinate>& out_path) -> Place
{
    const Closed_hexes& closed = get_closed(unit.type, any_risk);
    start_key(m_key, Search_kind::ways_to_load);
    add_to_key(m_key, unit);
    add_to_key(m_key, load_hex);
    bool          is_new = false;
    Cached_field& entry  = find_entry(m_fields, m_field_count, m_key, is_new);
    if (is_new) {
        collect_load_places(unit, load_hex);
        entry.field.run(m_state->map, m_neighbors, get_entering(unit), Travel_direction::to_seeds, m_seeds, closed);
    }
    if (m_state->map.distance(unit.location, load_hex) <= 1) {
        out_path.clear();
        return Place{.has_way = true, .is_there = true};
    }
    return find_place(unit, entry.field, out_path);
}

void Transport_planner::collect_load_places(const Unit& unit, const Tile_coordinate load_hex)
{
    m_seeds.clear();
    m_state->map.hex_circle(
        load_hex, 0, 1,
        [this, &unit](const Tile_coordinate position) -> void {
            if (!has_enemy(position) && can_enter(unit, position)) {
                m_seeds.push_back(Travel_seed{.hex = position});
            }
        }
    );
}

auto Transport_planner::find_way_to_unload(
    const Unit&                      carrier,
    const std::span<const Unit>      units,
    const Tile_coordinate            target,
    const double                     max_risk,
    const std::span<const unit_id_t> mates,
    const Tile_coordinate            planned_hex,
    std::vector<Tile_coordinate>&    out_path
) -> Transport_obstacle
{
    const Unit_type&   type     = m_tiles.get_unit_type(carrier.type);
    const bool         aircraft = is_aircraft(type);
    Transport_obstacle first    = Transport_obstacle::none;
    for (const int level : {get_level(max_risk), any_risk}) {
        out_path.clear();
        m_landing.assign(m_enemy_hexes.size(), 0);
        m_types.clear();
        for (const Unit& unit : units) {
            if (std::find(m_types.begin(), m_types.end(), unit.type) == m_types.end()) {
                m_types.push_back(unit.type);
                add_landing(unit, target, unloads_anywhere(type) ? Unload_places::anywhere : Unload_places::by_unit, aircraft, level, mates, m_unit_costs);
                for (std::size_t index = 0; index < m_landing.size(); ++index) {
                    m_landing[index] = std::max(m_landing[index], m_unit_costs[index]);
                }
            }
        }
        m_closed_hexes = get_closed(carrier.type, (level == any_risk) ? any_risk : get_way_level(max_risk, carrier));
        fill_own_blocks(carrier, m_closed_hexes);
        const Travel_seed seed = make_travel_start(m_tiles, carrier);
        m_field.run(m_state->map, m_neighbors, get_entering(carrier), Travel_direction::from_seeds, std::span<const Travel_seed>{&seed, 1}, m_closed_hexes);

        const bool         has_home   = get_steps_home(carrier, carrier.location).has_value();
        const int          spare_fuel = aircraft ? ((static_cast<int>(units.size()) - 1) / std::max(1, type.cargo_load_count_per_turn)) : 0;
        Transport_obstacle obstacle   = aircraft ? Transport_obstacle::no_city_there : Transport_obstacle::no_shore_there;
        int                best_cost  = Travel_field::no_way;
        int                best_need  = 0;
        Tile_coordinate    best;
        const int          fuel       = is_own_city(carrier.location) ? type.fuel : carrier.fuel; // it can wait for more
        for (std::size_t index = 0; index < m_landing.size(); ++index) {
            if (m_landing[index] == Travel_field::no_way) {
                continue;
            }
            const Tile_coordinate position = get_hex(index);
            const int             way      = m_field.get_cost(position);
            if (way == Travel_field::no_way) {
                obstacle = std::max(obstacle, Transport_obstacle::no_connection);
                continue;
            }
            const int cost = way + m_landing[index] - ((position == planned_hex) ? (Travel_field::turn_cost / 2) : 0); // others have to be clearly better
            if (cost >= best_cost) {
                continue;
            }
            const std::optional<int> steps_home = get_steps_home(carrier, position);
            const int                need       =
                m_field.get_step_count(position) + std::max((is_own_city(position) || !aircraft) ? 0 : 1, steps_home.value_or(0)) + spare_fuel;
            if ((has_home && !steps_home.has_value()) || (need > fuel)) {
                obstacle = std::max(obstacle, Transport_obstacle::not_enough_fuel);
                continue;
            }
            best_cost = cost;
            best_need = need;
            best      = position;
        }
        if (best_cost != Travel_field::no_way) {
            if (best_need > carrier.fuel) {
                return Transport_obstacle::not_enough_fuel;
            }
            m_field.get_path(best, out_path);
            return (level == any_risk) ? Transport_obstacle::too_dangerous : Transport_obstacle::none;
        }
        first = (level == any_risk) ? first : obstacle;
    }
    return first;
}

auto Transport_planner::find_landing(const Unit& carrier, const Unit& unit, const Tile_coordinate target, const double max_risk) -> std::optional<Tile_coordinate>
{
    return find_landing_hex(unit, carrier.location, target, get_level(max_risk), {});
}

auto Transport_planner::find_way_of_carrier(const Unit& carrier, const Tile_coordinate hex, const double max_risk, std::vector<Tile_coordinate>& out_path) -> Transport_obstacle
{
    out_path.clear();
    if (hex == carrier.location) {
        return Transport_obstacle::none;
    }
    for (const int level : {get_way_level(max_risk, carrier), any_risk}) {
        m_closed_hexes = get_closed(carrier.type, level);
        fill_own_blocks(carrier, m_closed_hexes);
        const Travel_seed seed = make_travel_start(m_tiles, carrier);
        m_field.run(m_state->map, m_neighbors, get_entering(carrier), Travel_direction::from_seeds, std::span<const Travel_seed>{&seed, 1}, m_closed_hexes);
        if (m_field.get_cost(hex) == Travel_field::no_way) {
            continue;
        }
        if (level == any_risk) {
            return Transport_obstacle::too_dangerous;
        }
        const std::optional<int> steps_home = get_steps_home(carrier, hex);
        const int                need       = m_field.get_step_count(hex) + (is_own_city(hex) ? 0 : steps_home.value_or(0));
        if (need > carrier.fuel) {
            return Transport_obstacle::not_enough_fuel;
        }
        m_field.get_path(hex, out_path);
        return Transport_obstacle::none;
    }
    return Transport_obstacle::no_way_for_carrier;
}

} // namespace power_deluxe

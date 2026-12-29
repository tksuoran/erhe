#include "bot.hpp"

#include "building.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"
#include "unit_orders.hpp"

#include <algorithm>
#include <cstddef>

namespace power_deluxe {

namespace {

constexpr int    road_move_points     = 30;  // of the units that a city is expected to build
constexpr double heavy_share          = 0.25; // of these, the ones that need a bridge
constexpr int    fresh_turns          = 1;   // an enemy that was seen this many turns ago is still about where it was
constexpr int    razing_distance      = 2;   // an enemy this near could take a fortress that a unit leaves
constexpr int    digging_wait         = 10;  // turns until a unit digs in again in the same hex
constexpr int    largest_site_count   = 4;   // hexes that a builder looks at
constexpr int    field_site_distance  = 3;   // from a builder to a hex for a field

[[nodiscard]] auto is_road_builder(const Unit_type& type) -> bool
{
    return can_build(type, Building::road);
}

[[nodiscard]] auto is_bridge_builder(const Unit_type& type) -> bool
{
    return can_build(type, Building::bridge);
}

}

auto Bot::get_saved_move_points(const Tile_coordinate position, const Building building) const -> int
{
    const Terrain_type& terrain = get_terrain_type_at(m_tiles, m_known.get_state().map, position);
    const bool          can_be  = (terrain.flags & get_building_info(building).terrain_flag) != 0u;
    const int           saved   = terrain.move_cost - m_tiles.get_terrain_type(get_building_info(building).terrain).move_cost;
    // A plain would take the cover of woods away, and a road runs through them
    const bool          is_loss = (building == Building::plain) && (terrain.defence_bonus > m_tiles.get_terrain_type(Terrain_default).defence_bonus);
    return (can_be && !is_loss) ? std::max(0, saved) : 0;
}

void Bot::start_traffic()
{
    if (m_has_traffic) {
        return;
    }
    m_has_traffic = true;
    const Game_state& state = m_known.get_state();
    m_own_travelers.units.clear();
    m_own_travelers.goals.clear();
    m_homes.clear();
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        m_own_travelers.goals.push_back(entry.second.location);
    }
    for (const Unit& unit : state.units) {
        const Unit_type& type = m_tiles.get_unit_type(unit.type);
        if ((unit.player != m_player) || (unit.carrier != no_unit_id)) {
            continue;
        }
        if (type.city_size > 0) {
            m_homes.push_back(unit.location);
            // The production time that it spends in these turns (rule R5)
            const double worth = m_settings.delay_worth * static_cast<double>(m_settings.road_turns * (8 + (2 * type.city_size))) / static_cast<double>(state.parameters.production_factor);
            const auto add = [this, &unit](const uint32_t movement_type, const double part) -> void {
                m_own_travelers.units.push_back(Traveler{.location = unit.location, .move_type_bits = 1u << movement_type, .move_points = road_move_points, .worth = part});
            };
            add(Movement_type::bit_light_ground, worth * (1.0 - heavy_share));
            add(Movement_type::bit_heavy_ground, worth * heavy_share);
        } else if ((type.battle_type == Battle_type::bit_ground) && !is_road_builder(type)) {
            m_own_travelers.units.push_back(
                Traveler{
                    .location       = unit.location,
                    .move_type_bits = type.move_type_bits,
                    .move_points    = std::max(1, type.move_points[0]),
                    .worth          = static_cast<double>(type.production_time) * m_settings.delay_worth
                }
            );
        }
    }
    m_traffic.start(state, m_player, m_own_travelers, m_homes);

    m_road_sites.clear();
    m_road_value = 0.0;
    if (m_settings.roads == Road_policy::on_ways_of_many) {
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void {
                const double value = m_traffic.get_value(position, get_saved_move_points(position, Building::road));
                if (value > m_settings.least_road_value) {
                    m_road_sites.push_back(Road_site{.value = value, .location = position});
                    m_road_value += value;
                }
            }
        );
    }
    if (m_settings.bridges == Bridge_policy::for_heavy_units) {
        // The project stays while engineers are at the place, and some turns for those on their way
        const bool is_begun = m_bridge.has_value() && std::any_of(
            state.units.begin(), state.units.end(),
            [this, &state](const Unit& unit) -> bool {
                return (unit.player == m_player) && is_bridge_builder(m_tiles.get_unit_type(unit.type)) && (state.map.distance(unit.location, m_bridge->hexes.front()) <= 1);
            }
        );
        const bool is_kept = m_bridge.has_value() && m_bridge_planner.can_build_on(state, m_player, m_bridge->hexes.front()) &&
            (is_begun || ((m_serial - m_bridge_serial) < m_settings.bridge_turns));
        if (!is_kept) {
            m_bridge        = m_bridge_planner.find(state, m_player, m_own_travelers);
            m_bridge_serial = m_serial;
        }
    }
}

// At once and for no move points, so a unit does it wherever it stands
auto Bot::next_paving() -> std::optional<Game_command>
{
    if (m_settings.roads == Road_policy::never) {
        return std::nullopt;
    }
    for (const Unit& unit : m_known.get_state().units) {
        const Unit_type& type     = m_tiles.get_unit_type(unit.type);
        const Building   building = is_road_builder(type) ? Building::road : Building::plain;
        if (
            (unit.player != m_player) || (unit.carrier != no_unit_id) || (unit.building != Building::none) || !can_build(type, building) || m_refused_units.contains(unit.id)
        ) {
            continue;
        }
        const int saved_move_points = get_saved_move_points(unit.location, building);
        if ((saved_move_points <= 0) || is_city_field(unit.location)) {
            continue;
        }
        start_traffic();
        // A road builder on its way to a free city connects it to the others
        const std::map<unit_id_t, Goal>::const_iterator goal = m_goals.find(unit.id);
        const bool is_link = (building == Building::road) && (goal != m_goals.end()) && (goal->second.kind == Goal_kind::capture) && m_traffic.is_nearer_to_home(unit.location);
        if (!is_link && (m_traffic.get_value(unit.location, saved_move_points) <= m_settings.least_road_value)) {
            continue;
        }
        if (check_build(m_tiles, m_known.get_state(), unit, building) == Command_result::ok) {
            m_pending_unit = unit.id;
            return Build_command{.unit = unit.id, .building = building};
        }
    }
    return std::nullopt;
}

auto Bot::is_first_of(const Unit& unit, const Building building, const int count) const -> bool
{
    const std::vector<Unit>& units  = m_known.get_state().units;
    const std::ptrdiff_t     before = std::count_if(
        units.begin(), units.end(),
        [this, &unit, building](const Unit& other) -> bool {
            return (other.player == m_player) && (other.id < unit.id) && (other.carrier == no_unit_id) && can_build(m_tiles.get_unit_type(other.type), building);
        }
    );
    return before < count;
}

auto Bot::count_road_builders_wanted() const -> int
{
    const std::vector<Unit>& units      = m_known.get_state().units;
    const std::ptrdiff_t     city_count = std::count_if(
        units.begin(), units.end(), [this](const Unit& unit) -> bool { return (unit.player == m_player) && is_city(m_tiles, unit); }
    );
    return static_cast<int>(city_count) / m_settings.cities_per_builder;
}

// The work of a bridge builder, that it does not leave for an attack
auto Bot::is_busy_building(const Unit& unit) const -> bool
{
    const bool is_bank = m_bridge.has_value() && (m_bridge->bank == unit.location) && is_bridge_builder(m_tiles.get_unit_type(unit.type));
    return (unit.building == Building::bridge) || (unit.building == Building::field) || ((unit.building == Building::fortress) && is_bank);
}

// Rule R24: a field that makes an own city produce faster
auto Bot::is_city_field(const Tile_coordinate position) const -> bool
{
    const Game_state& state = m_known.get_state();
    if (m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(position)) != Terrain_field) {
        return false;
    }
    bool is_near_city = false;
    state.map.hex_circle(
        position, 1, city_field_distance,
        [this, &state, &is_near_city](const Tile_coordinate hex) -> void {
            is_near_city = is_near_city || has_own_city(m_tiles, state, m_player, hex);
        }
    );
    return is_near_city;
}

// Rule R24: to a hex beside a near own city that has room for fields, and a field there
auto Bot::next_field_step(const Unit& unit) -> std::optional<Game_command>
{
    const Game_state&              state = m_known.get_state();
    std::optional<Tile_coordinate> place;
    const int                      reach = std::max(field_site_distance, m_settings.field_distance);
    int                            least = ((reach > field_site_distance) ? (reach + city_field_distance) : reach) + 1;
    for (const Unit& city : state.units) {
        const int city_distance = state.map.distance(unit.location, city.location);
        if (
            (city.player != m_player) || !is_city(m_tiles, city) || (city_distance > reach) ||
            (count_city_fields(m_tiles, state.map, city.location) >= max_city_field_count)
        ) {
            continue;
        }
        // A longer way only to a city that no enemy is near
        if ((city_distance > field_site_distance) && has_enemy_within(city.location, m_settings.threat_distance)) {
            continue;
        }
        state.map.hex_circle(
            city.location, 1, city_field_distance,
            [this, &state, &unit, &least, &place](const Tile_coordinate hex) -> void {
                const Terrain_type& terrain  = get_terrain_type_at(m_tiles, state.map, hex);
                const bool          can_be   = (terrain.flags & get_building_info(Building::field).terrain_flag) != 0u;
                const bool          is_field = m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(hex)) == Terrain_field;
                const bool          is_free  = (hex == unit.location) || (count_hex_units(state, hex) == 0);
                const int           distance = state.map.distance(unit.location, hex);
                if (can_be && !is_field && is_free && (distance < least)) {
                    least = distance;
                    place = hex;
                }
            }
        );
    }
    if (!place.has_value() || is_in_danger(unit, place.value(), fresh_turns)) {
        return std::nullopt;
    }
    if (unit.location != place.value()) {
        return step_along(unit, place.value());
    }
    return (check_build(m_tiles, state, unit, Building::field) == Command_result::ok)
        ? std::optional<Game_command>{Build_command{.unit = unit.id, .building = Building::field}}
        : std::nullopt;
}

// Or has done so: it stays for some turns while a stronger enemy can come, unless an attack pays
auto Bot::is_digging_in(const Unit& unit) -> bool
{
    const std::map<unit_id_t, Digging>::const_iterator digging = m_diggings.find(unit.id);
    if ((digging == m_diggings.end()) || (digging->second.location != unit.location) || ((m_serial - digging->second.serial) >= digging_wait)) {
        return false;
    }
    const bool is_done = m_tiles.get_terrain_from_tile(m_known.get_state().map.get_terrain_tile(unit.location)) == Terrain_fortress;
    return (is_done || (unit.building == Building::fortress)) && (get_threat(unit, unit.location, Terrain_default, fresh_turns) > m_settings.least_value);
}

auto Bot::next_road_step(const Unit& unit) -> std::optional<Game_command>
{
    start_traffic();
    if (m_road_sites.empty() || !is_first_of(unit, Building::road, std::max(1, count_road_builders_wanted()))) {
        return std::nullopt;
    }
    if (is_in_danger(unit, unit.location, fresh_turns)) {
        return step_home(unit);
    }
    const Game_state& state = m_known.get_state();
    const double      turn = static_cast<double>(m_tiles.get_unit_type(unit.type).move_points[0]);
    m_sites.clear();
    for (const Road_site& site : m_road_sites) {
        const std::optional<uint64_t> weight = m_routes.get_weight(site.location);
        const bool is_done  = get_saved_move_points(site.location, Building::road) <= 0; // in this turn
        const bool is_there = site.location == unit.location;
        if (weight.has_value() && !is_done && !is_there && (count_hex_units(state, site.location) == 0)) {
            m_sites.push_back(Road_site{.value = site.value / (static_cast<double>(weight.value()) + turn), .location = site.location});
        }
    }
    const std::size_t count = std::min<std::size_t>(m_sites.size(), largest_site_count);
    std::partial_sort(
        m_sites.begin(), m_sites.begin() + static_cast<std::ptrdiff_t>(count), m_sites.end(),
        [](const Road_site& lhs, const Road_site& rhs) -> bool { return lhs.value > rhs.value; }
    );
    for (std::size_t i = 0; i < count; ++i) {
        if (!is_in_danger(unit, m_sites[i].location, fresh_turns)) {
            return step_along(unit, m_sites[i].location);
        }
    }
    return std::nullopt;
}

// An end for the bridge on the bank, then the bridge from the hex itself
auto Bot::next_bridge_step(const Unit& unit) -> std::optional<Game_command>
{
    start_traffic();
    if (!m_bridge.has_value() || (m_bridge->value <= m_settings.least_bridge_value) || !is_first_of(unit, Building::bridge, 1)) {
        return std::nullopt;
    }
    const Game_state&     state = m_known.get_state();
    const Tile_coordinate hex   = m_bridge->hexes.front();
    const bool            has_end = find_building_terrain(m_tiles, state.map, hex, Building::bridge).has_value();
    const Tile_coordinate place   = has_end ? hex : m_bridge->bank;
    if (is_in_danger(unit, place, fresh_turns)) {
        return std::nullopt;
    }
    if (unit.location != place) {
        return step_along(unit, place);
    }
    const Building building = has_end ? Building::bridge : Building::fortress;
    return (check_build(m_tiles, state, unit, building) == Command_result::ok) ? std::optional<Game_command>{Build_command{.unit = unit.id, .building = building}} : std::nullopt;
}

auto Bot::next_work(const Unit& unit, const Unit_type& type) -> std::optional<Game_command>
{
    // One type can build all of them
    if ((m_settings.fields == Field_policy::near_cities) && can_build(type, Building::field)) {
        const std::optional<Game_command> step = next_field_step(unit);
        if (step.has_value()) {
            return step;
        }
    }
    if ((m_settings.roads == Road_policy::on_ways_of_many) && is_road_builder(type)) {
        const std::optional<Game_command> step = next_road_step(unit);
        if (step.has_value()) {
            return step;
        }
    }
    if ((m_settings.bridges == Bridge_policy::for_heavy_units) && is_bridge_builder(type)) {
        return next_bridge_step(unit);
    }
    return std::nullopt;
}

// A city that nobody threatens builds one when there is work for it and no other city does
auto Bot::choose_builder(const Unit& city) -> unit_t
{
    if (
        ((m_settings.roads == Road_policy::never) && (m_settings.bridges == Bridge_policy::never)) || m_enemies.get_notes().empty() ||
        has_enemy_within(city.location, m_settings.threat_distance)
    ) {
        return Unit_none;
    }
    start_traffic();
    const Game_state& state      = m_known.get_state();
    const int         technology = get_usable_technology(state.players[m_player].technology, state.parameters.technology_factor);
    const auto        count      = [this, &state, &city](const Building building) -> int {
        return static_cast<int>(
            std::count_if(
                state.units.begin(), state.units.end(),
                [this, &city, building](const Unit& unit) -> bool {
                    const unit_t type = is_city(m_tiles, unit) ? unit.production : unit.type;
                    return (unit.player == m_player) && (unit.id != city.id) && can_build(m_tiles.get_unit_type(type), building);
                }
            )
        );
    };
    const auto choose = [this, &state, &city, technology](const Building building, const double value) -> unit_t {
        for (unit_t type_id = 1; type_id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type_id) {
            const Unit_type& type = m_tiles.get_unit_type(type_id);
            if (!can_be_produced_at(m_tiles, state.map, type, city.location) || (type.tech_level > technology) || !can_build(type, building)) {
                continue;
            }
            const bool is_begun = city.production == type_id;
            const bool is_time  = (m_serial - m_builder_serial) >= m_settings.builder_turns;
            if ((value > (m_settings.builder_ratio * static_cast<double>(type.production_time))) && (is_begun || is_time)) {
                m_builder_serial = m_serial;
                return type_id;
            }
        }
        return Unit_none;
    };
    unit_t builder = Unit_none;
    if ((m_settings.roads == Road_policy::on_ways_of_many) && (count(Building::road) < count_road_builders_wanted())) {
        builder = choose(Building::road, m_road_value);
    }
    if ((builder == Unit_none) && m_bridge.has_value() && (count(Building::bridge) == 0)) {
        const uint32_t walking = 1u << Movement_type::bit_light_ground;
        if (m_regions.can_connect(state, m_player, walking, city.location, m_bridge->bank)) {
            builder = choose(Building::bridge, m_bridge->value);
        }
    }
    return builder;
}

// Units that wait and can not hide. It costs nothing but that the unit has to stay.
auto Bot::next_digging() -> std::optional<Game_command>
{
    if (m_settings.digging == Digging_policy::never) {
        return std::nullopt;
    }
    const Game_state& state = m_known.get_state();
    for (const Unit& unit : state.units) {
        if (!m_waiting_units.contains(unit.id) || (unit.moved && !can_act(m_tiles, state, unit))) { // not one that is on its way
            continue;
        }
        m_waiting_units.erase(unit.id);
        const Terrain_type& terrain = get_terrain_type_at(m_tiles, state.map, unit.location);
        const bool is_way    = (terrain.flags & (1u << Terrain_flags::bit_connects_to_bridge)) != 0u; // a road, a bridge, or a fortress already
        const bool can_hide  = (m_settings.stealth == Stealth_policy::when_it_pays) && can_be_low(m_tiles.get_unit_type(unit.type), terrain);
        const std::map<unit_id_t, Digging>::const_iterator last = m_diggings.find(unit.id);
        const bool has_shots = fires(m_tiles.get_unit_type(unit.type)) && (unit.ammunition > 0); // firing ends the work
        const bool is_again  = (last != m_diggings.end()) && (last->second.location == unit.location) && ((m_serial - last->second.serial) < digging_wait);
        if (
            is_way || can_hide || has_shots || is_again || is_assigned(unit.id) || (unit.building != Building::none) || m_refused_units.contains(unit.id) ||
            (check_build(m_tiles, state, unit, Building::fortress) != Command_result::ok)
        ) {
            continue;
        }
        const double threat = get_threat(unit, unit.location, m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(unit.location)), fresh_turns);
        if ((threat <= m_settings.least_value) || ((threat - get_threat(unit, unit.location, Terrain_fortress, fresh_turns)) <= m_settings.least_value)) {
            continue;
        }
        m_diggings.insert_or_assign(unit.id, Digging{.location = unit.location, .serial = m_serial});
        m_pending_unit = unit.id;
        return Build_command{.unit = unit.id, .building = Building::fortress};
    }
    return std::nullopt;
}

// So that no enemy gets into the fortress that the unit leaves
auto Bot::must_raze_before(const Unit& unit, const Game_command& command) const -> bool
{
    const Game_state&         state = m_known.get_state();
    const Move_command* const move  = std::get_if<Move_command>(&command);
    if (
        (m_settings.digging == Digging_policy::never) || (move == nullptr) || has_enemy_at(move->target) || (count_hex_units(state, unit.location) > 1) ||
        (m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(unit.location)) != Terrain_fortress) ||
        (m_bridge.has_value() && (m_bridge->bank == unit.location)) // it holds the bridge
    ) {
        return false;
    }
    return has_enemy_within(unit.location, razing_distance) && (check_build(m_tiles, state, unit, Building::plain) == Command_result::ok);
}

} // namespace power_deluxe

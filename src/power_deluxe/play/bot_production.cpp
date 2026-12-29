#include "bot.hpp"

#include "building.hpp"
#include "combat.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <limits>

namespace power_deluxe {

namespace {

constexpr double defense_priority = 100.0; // of the demands of the production plan; those of transports are in bot_transport.cpp
constexpr double capture_priority = 70.0;
constexpr double garrison_priority = 60.0; // a defender for a city that nobody threatens, by Garrison_policy
constexpr double explore_priority = 65.0;
constexpr uint32_t light_ground_bits = 1u << Movement_type::bit_light_ground;
constexpr double builder_priority = 30.0;

enum class Unit_role : unsigned int {
    unit = 0,
    product // of a city
};

}

Bot::Production_chooser::Production_chooser(Bot& bot)
    : m_bot{bot}
{
}

auto Bot::Production_chooser::choose(const Unit& city, const Production_demand& demand) -> unit_t
{
    for (const Production_choice& choice : m_bot.m_choices) {
        if ((choice.city == city.id) && (choice.need == demand.need) && (choice.source == demand.source) && (choice.building == demand.building)) {
            return choice.type;
        }
    }
    const unit_t type = m_bot.choose_for_demand(city, demand);
    if (demand.need != Demand_need::type) {
        m_bot.m_choices.push_back(Production_choice{.city = city.id, .need = demand.need, .source = demand.source, .building = demand.building, .type = type});
    }
    return type;
}

auto Bot::Production_chooser::accepts(const Unit& city, const Production_demand& demand) -> bool
{
    return m_bot.accepts_demand(city, demand);
}

auto Bot::get_production_demands() const -> const Production_demands&
{
    return m_demands;
}

auto Bot::has_city_defender(const Unit& city) const -> bool
{
    const std::vector<Unit>& units = m_known.get_state().units;
    return std::any_of(
        units.begin(), units.end(),
        [this, &city](const Unit& unit) -> bool {
            return (unit.player == m_player) && (unit.location == city.location) && (unit.carrier == no_unit_id) && is_city_defender(m_tiles.get_unit_type(unit.type));
        }
    );
}

auto Bot::is_guard(const Unit_type& type) const -> bool
{
    return is_city_defender(type) && !can_build(type, Building::road) && !can_build(type, Building::field) && !can_build(type, Building::bridge);
}

auto Bot::has_garrison(const Unit& city) const -> bool
{
    const std::vector<Unit>& units = m_known.get_state().units;
    return std::any_of(
        units.begin(), units.end(),
        [this, &city](const Unit& unit) -> bool {
            return (unit.player == m_player) && (unit.location == city.location) && (unit.carrier == no_unit_id) && is_guard(m_tiles.get_unit_type(unit.type));
        }
    );
}

auto Bot::keeps_garrisons() const -> bool
{
    return (m_settings.garrison == Garrison_policy::always) || ((m_settings.garrison == Garrison_policy::after_contact) && m_has_met_enemy);
}

// A city without a defender, with an enemy near or a landing expected, or any city that keeps a garrison
void Bot::state_defense_demands()
{
    for (const Unit& city : m_known.get_state().units) {
        if ((city.player != m_player) || !is_city(m_tiles, city)) {
            continue;
        }
        const bool is_threatened = !has_city_defender(city) && (has_enemy_within(city.location, m_settings.threat_distance) || is_landing_expected(city));
        if (is_threatened || (keeps_garrisons() && !has_garrison(city))) {
            m_demands.add(
                Production_demand{
                    .need = Demand_need::defender, .priority = is_threatened ? defense_priority : garrison_priority, .city = city.id,
                    .change = is_threatened ? Demand_change::at_once : Demand_change::without_loss, .source = Demand_source::defense
                }
            );
        }
    }
}

auto Bot::has_land_to_explore() -> bool
{
    scan_map();
    const Game_state& state = m_known.get_state();
    m_home_regions.clear();
    for (const Unit& city : state.units) {
        if ((city.player != m_player) || !is_city(m_tiles, city)) {
            continue;
        }
        const std::optional<int> region = m_regions.find_region(state, m_player, light_ground_bits, city.location);
        if (region.has_value() && (std::find(m_home_regions.begin(), m_home_regions.end(), region.value()) == m_home_regions.end())) {
            m_home_regions.push_back(region.value());
        }
    }
    return std::any_of(
        m_frontier.begin(), m_frontier.end(),
        [this, &state](const Tile_coordinate position) -> bool {
            const std::optional<int> region = m_regions.find_region(state, m_player, light_ground_bits, position);
            return region.has_value() && (std::find(m_home_regions.begin(), m_home_regions.end(), region.value()) != m_home_regions.end());
        }
    );
}

// The known cities without an owner that no own capturer can take first, the explorers of the own land and those of a land overseas
void Bot::state_capture_demands()
{
    scan_map();
    const Game_state& state = m_known.get_state();
    m_capture_places.clear();
    for (const Tile_coordinate position : m_city_hexes) {
        if (is_capture_target(position)) {
            m_capture_places.push_back(position);
        }
    }
    // Each capturer takes the nearest of them that it can come to
    m_free_capturers.clear();
    for (const Unit& unit : state.units) {
        const Unit_type& type = m_tiles.get_unit_type(unit.type);
        if ((unit.player != m_player) || (unit.carrier != no_unit_id) || !is_bot_capturer(type, m_settings.gun_use) || m_scouts.contains(unit.id)) {
            continue;
        }
        std::vector<Tile_coordinate>::iterator nearest = m_capture_places.end();
        for (std::vector<Tile_coordinate>::iterator i = m_capture_places.begin(); i != m_capture_places.end(); ++i) {
            const bool is_nearer = (nearest == m_capture_places.end()) || (state.map.distance(unit.location, *i) < state.map.distance(unit.location, *nearest));
            if (is_nearer && m_regions.can_connect(state, m_player, type.move_type_bits, unit.location, *i)) {
                nearest = i;
            }
        }
        if (nearest != m_capture_places.end()) {
            m_capture_places.erase(nearest);
        } else {
            m_free_capturers.push_back(unit.location);
        }
    }
    for (const Tile_coordinate place : m_capture_places) {
        m_demands.add(Production_demand{.need = Demand_need::capturer, .place = place, .priority = capture_priority, .source = Demand_source::capture});
    }
    const int explorers = m_settings.explorers - static_cast<int>(m_free_capturers.size());
    if ((explorers > 0) && has_land_to_explore()) {
        m_demands.add(Production_demand{.need = Demand_need::capturer, .count = explorers, .priority = explore_priority, .source = Demand_source::explore});
    }
    if (m_settings.crossing == Crossing_policy::never) {
        return;
    }
    if (m_crossings.serial != m_serial) {
        start_crossings();
    }
    const std::vector<Land_region>& regions = m_crossings.land.get_regions();
    for (std::size_t region = 0; region < regions.size(); ++region) {
        const Land_region& land = regions[region];
        if (land.own_cities.empty() || !is_colony(region)) {
            continue;
        }
        const std::ptrdiff_t present = std::count_if(
            m_free_capturers.begin(), m_free_capturers.end(), [this, region](const Tile_coordinate position) -> bool { return m_crossings.land.find(position) == region; }
        );
        const int wanted = count_capturers_wanted(land) - static_cast<int>(land.free_cities.size());
        m_demands.add(
            Production_demand{
                .need = Demand_need::capturer, .count = wanted - static_cast<int>(present), .place = land.own_cities.front(), .priority = capture_priority,
                .land = region, .source = Demand_source::capture
            }
        );
    }
}

// Engineers for the roads, the fields and a bridge, one for some cities, and one more begun only after a while
void Bot::state_builder_demands()
{
    const Game_state& state   = m_known.get_state();
    const bool        is_time = (m_serial - m_builder_serial) >= m_settings.builder_turns;
    const auto        count   = [this, &state](const Building building, const Unit_role role) -> int {
        return static_cast<int>(
            std::count_if(
                state.units.begin(), state.units.end(),
                [this, building, role](const Unit& unit) -> bool {
                    const bool   is_city_unit = is_city(m_tiles, unit);
                    const unit_t type         = is_city_unit ? unit.production : unit.type;
                    return (unit.player == m_player) && (is_city_unit == (role == Unit_role::product)) && (type != Unit_none) && can_build(m_tiles.get_unit_type(type), building);
                }
            )
        );
    };
    const auto add = [&](const Building building, const int wanted, const std::optional<Tile_coordinate> place) -> void {
        int missing = wanted - count(building, Unit_role::unit);
        if (!is_time) {
            missing = std::min(missing, count(building, Unit_role::product)); // only those already begun
        }
        m_demands.add(
            Production_demand{.need = Demand_need::builder, .building = building, .count = missing, .place = place, .priority = builder_priority, .source = Demand_source::building}
        );
    };
    const auto is_worth = [this](const unit_t type, const double value) -> bool {
        return (type != Unit_none) && (value > (m_settings.builder_ratio * static_cast<double>(m_tiles.get_unit_type(type).production_time)));
    };
    const bool   knows_enemies = !m_enemies.get_notes().empty();
    const unit_t road_type     = find_builder_type(nullptr, Building::road);
    int          road_count    = 0;
    if ((m_settings.roads == Road_policy::on_ways_of_many) && knows_enemies) {
        start_traffic();
        road_count = is_worth(road_type, m_road_value) ? count_road_builders_wanted() : 0;
    }
    int field_count = 0;
    if (m_settings.fields == Field_policy::near_cities) {
        int field_cities = 0;
        for (const Unit& city : state.units) {
            const bool has_room = (city.player == m_player) && is_city(m_tiles, city) && (count_city_fields(m_tiles, state.map, city.location) < max_city_field_count);
            field_cities += (has_room && !has_enemy_within(city.location, m_settings.threat_distance)) ? 1 : 0;
        }
        field_count = field_cities / m_settings.cities_per_builder;
    }
    if ((road_type != Unit_none) && can_build(m_tiles.get_unit_type(road_type), Building::field)) {
        add(Building::road, std::max(road_count, field_count), std::nullopt);
    } else {
        add(Building::road, road_count, std::nullopt);
        add(Building::field, field_count, std::nullopt);
    }
    if ((m_settings.bridges == Bridge_policy::for_heavy_units) && knows_enemies) {
        start_traffic();
        if (m_bridge.has_value() && is_worth(find_builder_type(nullptr, Building::bridge), m_bridge->value)) {
            add(Building::bridge, 1, m_bridge->bank);
        }
    }
}

// Each turn the plans state their demands, then the cities that fill them soonest take them (doc/power_deluxe.md "Bot")
void Bot::plan_production()
{
    m_demand_serial = m_serial;
    m_demands.clear();
    m_choices.clear();
    state_defense_demands();
    state_transport_demands();
    state_capture_demands();
    state_builder_demands();
    state_siege_demands();
    state_scout_demands();
    Production_chooser chooser{*this};
    m_demands.fill(m_tiles, m_known.get_state(), m_player, m_regions, chooser, m_settings.gun_use);
    for (const Demand_assignment& assignment : m_demands.get_assignments()) {
        if (assignment.is_new && (m_demands.get_demands()[assignment.demand].source == Demand_source::building)) {
            m_builder_serial = m_serial;
        }
    }
}

auto Bot::find_builder_type(const Unit* const city, const Building building) const -> unit_t
{
    const Game_state& state      = m_known.get_state();
    const int         technology = get_usable_technology(state.players[m_player].technology, state.parameters.technology_factor);
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type_id) {
        const Unit_type& type = m_tiles.get_unit_type(type_id);
        if (!can_be_produced(type) || (type.tech_level > technology) || !can_build(type, building)) {
            continue;
        }
        if ((city == nullptr) || can_be_produced_at(m_tiles, state.map, type, city->location)) {
            return type_id;
        }
    }
    return Unit_none;
}

// The ship that sees the most for its production time
auto Bot::find_scout_ship(const Unit& city) const -> unit_t
{
    const Game_state& state      = m_known.get_state();
    const int         technology = get_usable_technology(state.players[static_cast<std::size_t>(m_player)].technology, state.parameters.technology_factor);
    unit_t            best       = Unit_none;
    double            best_score = 0.0;
    for (unit_t id = 1; id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++id) {
        const Unit_type& type    = m_tiles.get_unit_type(id);
        const bool       is_ship = (type.battle_type == Battle_type::bit_sea) && !is_transport(type);
        const double     score   = static_cast<double>(((2 * type.vision_range[0]) + 1) * type.move_points[0]) / static_cast<double>(std::max(1, type.production_time));
        if (is_ship && can_be_produced_at(m_tiles, state.map, type, city.location) && (type.tech_level <= technology) && (score > best_score)) {
            best       = id;
            best_score = score;
        }
    }
    return best;
}

auto Bot::choose_for_demand(const Unit& city, const Production_demand& demand) -> unit_t
{
    const Game_state& state = m_known.get_state();
    if (demand.type != Unit_none) {
        return demand.type;
    }
    switch (demand.need) {
        case Demand_need::defender: {
            return m_production.choose(state, m_player, city, m_enemies, m_regions, Production_need::defender);
        }
        case Demand_need::capturer: {
            const bool is_used_up = (demand.source == Demand_source::capture) || (demand.source == Demand_source::explore);
            if ((demand.source == Demand_source::transport) || (is_used_up && (m_settings.capturers == Capturer_policy::cheapest))) {
                return find_cheap_capturer(city.location);
            }
            const unit_t best = m_production.choose(state, m_player, city, m_enemies, m_regions, Production_need::capturer);
            return (best != Unit_none) ? best : find_cheap_capturer(city.location);
        }
        case Demand_need::siege_gun: {
            return choose_siege_gun(m_tiles, state, m_player, city);
        }
        case Demand_need::builder: {
            return find_builder_type(&city, demand.building);
        }
        case Demand_need::ship: {
            return find_scout_ship(city);
        }
        case Demand_need::ground:
        case Demand_need::counter: {
            return m_production.choose(
                state, m_player, city, m_enemies, m_regions, (demand.need == Demand_need::ground) ? Production_need::land_counter : Production_need::counter
            );
        }
        default: {
            return Unit_none;
        }
    }
}

auto Bot::accepts_demand(const Unit& city, const Production_demand& demand) const -> bool
{
    if (demand.land.has_value() && (m_crossings.land.find(city.location) != demand.land)) {
        return false;
    }
    if ((demand.source == Demand_source::transport) && (demand.need == Demand_need::ship) && !is_port(city.location)) {
        return false;
    }
    // Builders come from cities that nobody threatens
    return (demand.source != Demand_source::building) || !has_enemy_within(city.location, m_settings.threat_distance);
}

// The demand that the city fills, or what the counters score highest for a city that no demand took
auto Bot::choose_by_plan(const Unit& city) -> unit_t
{
    if (m_demand_serial != m_serial) {
        plan_production();
    }
    const Demand_assignment* const assignment = m_demands.find_assignment(city.id);
    if (assignment != nullptr) {
        return assignment->type;
    }
    unit_t wanted = choose_air_base(city);
    if (wanted != Unit_none) {
        return wanted;
    }
    const Game_state& state       = m_known.get_state();
    const bool        is_at_limit = (m_settings.disband == Disband_policy::at_unit_limit) && (count_free_places() <= 0);
    return m_production.choose(
        state, m_player, city, m_enemies, m_regions, Production_need::army, is_at_limit ? Production_measure::per_unit : Production_measure::per_production_time
    );
}

} // namespace power_deluxe

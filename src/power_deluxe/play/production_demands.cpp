#include "production_demands.hpp"

#include "combat.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "production_planner.hpp"
#include "region_map.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace power_deluxe {

namespace {

constexpr int typical_move_cost  = 15; // of a hex, to count the turns of a way
constexpr int least_scout_attack = 2;  // against land units; a transport is no scout

}

auto is_siege_gun(const Unit_type& unit_type) -> bool
{
    return (unit_type.battle_type == Battle_type::bit_ground) && (unit_type.city_size == 0) && (unit_type.city_attack_modifier > 10) &&
        has_ranged_attack(unit_type, Unit_mode::normal);
}

auto get_scout_score(const Unit_type& unit_type) -> double
{
    const bool is_land_or_air = (unit_type.battle_type == Battle_type::bit_ground) || is_aircraft(unit_type);
    const bool is_builder     = can_build(unit_type, Building::road) || can_build(unit_type, Building::field) || can_build(unit_type, Building::bridge);
    if (
        (unit_type.city_size > 0) || (unit_type.hit_points <= 0) || !can_be_produced(unit_type) || !is_land_or_air || is_builder || is_siege_gun(unit_type) ||
        (unit_type.attack[Battle_type::bit_ground] < least_scout_attack)
    ) {
        return 0.0;
    }
    const Mode_values values = get_mode_values(unit_type, Unit_mode::normal);
    const double      steps  = is_aircraft(unit_type) ? static_cast<double>(values.move_points) : (static_cast<double>(values.move_points) / static_cast<double>(typical_move_cost));
    const double      seen   = static_cast<double>((2 * values.vision_range) + 1);
    return (steps * steps * seen) / static_cast<double>(std::max(1, unit_type.production_time));
}

auto choose_scout_type(const Tiles& tiles, const Game_state& state, const int player) -> unit_t
{
    const int technology = get_usable_technology(state.players[static_cast<std::size_t>(player)].technology, state.parameters.technology_factor);
    unit_t    best       = Unit_none;
    double    best_score = 0.0;
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(tiles.get_unit_type_count()); ++type_id) {
        const Unit_type& type  = tiles.get_unit_type(type_id);
        const double     score = get_scout_score(type);
        if ((type.tech_level <= technology) && (score > best_score)) {
            best       = type_id;
            best_score = score;
        }
    }
    return best;
}

auto choose_siege_gun(const Tiles& tiles, const Game_state& state, const int player, const Unit& city) -> unit_t
{
    const int technology = get_usable_technology(state.players[static_cast<std::size_t>(player)].technology, state.parameters.technology_factor);
    unit_t    best       = Unit_none;
    double    best_score = 0.0;
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(tiles.get_unit_type_count()); ++type_id) {
        const Unit_type& type = tiles.get_unit_type(type_id);
        if (!is_siege_gun(type) || !can_be_produced(type) || (type.tech_level > technology) || !can_be_produced_at(tiles, state.map, type, city.location)) {
            continue;
        }
        const double shots = static_cast<double>(get_shots_in_turn(type, Unit_mode::normal));
        const double score = (shots * static_cast<double>(type.attack[Battle_type::bit_ground] * type.city_attack_modifier)) / static_cast<double>(std::max(1, type.production_time));
        if (score > best_score) {
            best       = type_id;
            best_score = score;
        }
    }
    return best;
}

auto serves_demand(const Tiles& tiles, const unit_t type_id, const Production_demand& demand, const Gun_use_policy gun_use) -> bool
{
    if ((type_id == Unit_none) || (type_id >= static_cast<unit_t>(tiles.get_unit_type_count()))) {
        return false;
    }
    const Unit_type& type = tiles.get_unit_type(type_id);
    if ((type.city_size > 0) || (type.hit_points <= 0)) {
        return false;
    }
    switch (demand.need) {
        case Demand_need::type:      return type_id == demand.type;
        case Demand_need::defender:  return is_city_defender(type);
        case Demand_need::capturer:  return is_bot_capturer(type, gun_use);
        case Demand_need::siege_gun: return is_siege_gun(type);
        case Demand_need::builder:   return can_build(type, demand.building);
        case Demand_need::ground:    return type.battle_type == Battle_type::bit_ground;
        case Demand_need::ship:      return (type.battle_type == Battle_type::bit_sea) && (type.cargo_space == 0);
        case Demand_need::counter:   return (type.cargo_space == 0) && (type.attack[Battle_type::bit_ground] > 0);
        default:                     return false;
    }
}

void Production_demands::clear()
{
    m_demands.clear();
    m_assignments.clear();
}

void Production_demands::add(const Production_demand& demand)
{
    if (demand.count > 0) {
        m_demands.push_back(demand);
    }
}

auto Production_demands::get_demands() const -> const std::vector<Production_demand>&
{
    return m_demands;
}

auto Production_demands::get_assignments() const -> const std::vector<Demand_assignment>&
{
    return m_assignments;
}

auto Production_demands::find_assignment(const unit_id_t city) const -> const Demand_assignment*
{
    const std::vector<Demand_assignment>::const_iterator i = std::find_if(
        m_assignments.begin(), m_assignments.end(), [city](const Demand_assignment& assignment) -> bool { return assignment.city == city; }
    );
    return (i != m_assignments.end()) ? &(*i) : nullptr;
}

auto Production_demands::count_filling(const std::size_t demand) const -> int
{
    return static_cast<int>(
        std::count_if(m_assignments.begin(), m_assignments.end(), [demand](const Demand_assignment& assignment) -> bool { return assignment.demand == demand; })
    );
}

// Production at the city, rule R24 included, less the progress kept by rule R6, and the way to the place
auto Production_demands::get_turns(
    const Tiles&             tiles,
    const Game_state&        state,
    const int                player,
    Region_map&              regions,
    const Unit&              city,
    const Production_demand& demand,
    const unit_t             type_id
) const -> std::optional<int>
{
    const Unit_type& type = tiles.get_unit_type(type_id);
    if (!can_be_produced_at(tiles, state.map, type, city.location)) {
        return std::nullopt;
    }
    const int time       = get_production_time(tiles, state.map, city, type_id, state.parameters.production_factor);
    const int production = std::max(1, time - get_kept_progress(tiles, city, type_id));
    if (!demand.place.has_value() || (demand.place.value() == city.location)) {
        return production;
    }
    const int move_points = get_mode_values(type, Unit_mode::normal).move_points;
    if ((move_points <= 0) || (!is_aircraft(type) && !regions.can_come_next_to(state, player, type.move_type_bits, city.location, demand.place.value()))) {
        return std::nullopt;
    }
    const int cost = state.map.distance(city.location, demand.place.value()) * typical_move_cost;
    return production + ((cost + move_points - 1) / move_points);
}

void Production_demands::fill(const Tiles& tiles, const Game_state& state, const int player, Region_map& regions, IProduction_chooser& chooser, const Gun_use_policy gun_use)
{
    m_assignments.clear();
    m_cities.clear();
    for (const Unit& unit : state.units) {
        if ((unit.player == player) && (tiles.get_unit_type(unit.type).city_size > 0)) {
            m_cities.push_back(&unit);
        }
    }
    m_order.clear();
    for (std::size_t i = 0; i < m_demands.size(); ++i) {
        m_order.push_back(i);
    }
    // A product keeps the demand that the fewest types fill, so that a Settler that builds is no capturer
    std::stable_sort(
        m_order.begin(), m_order.end(),
        [this](const std::size_t lhs, const std::size_t rhs) -> bool {
            const Demand_need lhs_need = m_demands[lhs].need;
            const Demand_need rhs_need = m_demands[rhs].need;
            return (lhs_need != rhs_need) ? (lhs_need < rhs_need) : (m_demands[lhs].priority > m_demands[rhs].priority);
        }
    );

    const auto is_taken = [this](const Unit& city) -> bool { return find_assignment(city.id) != nullptr; };
    const auto may_fill = [&](const Unit& city, const Production_demand& demand) -> bool {
        return !is_taken(city) && ((demand.city == no_unit_id) || (demand.city == city.id)) && chooser.accepts(city, demand);
    };
    const auto take_soonest = [this](const std::size_t demand, const int count) -> void {
        const std::size_t taken = std::min(m_candidates.size(), static_cast<std::size_t>(std::max(0, count)));
        std::partial_sort(
            m_candidates.begin(), m_candidates.begin() + static_cast<std::ptrdiff_t>(taken), m_candidates.end(),
            [](const Demand_assignment& lhs, const Demand_assignment& rhs) -> bool { return lhs.turns < rhs.turns; }
        );
        for (std::size_t i = 0; i < taken; ++i) {
            m_assignments.push_back(m_candidates[i]);
            m_assignments.back().demand = demand;
        }
    };

    // Cities that make what a demand needs keep making it, so that no progress is lost
    for (const std::size_t index : m_order) {
        const Production_demand& demand = m_demands[index];
        m_candidates.clear();
        for (const Unit* const city : m_cities) {
            if (!may_fill(*city, demand) || !serves_demand(tiles, city->production, demand, gun_use)) {
                continue;
            }
            const std::optional<int> turns = get_turns(tiles, state, player, regions, *city, demand, city->production);
            if (turns.has_value()) {
                m_candidates.push_back(Demand_assignment{.city = city->id, .demand = index, .type = city->production, .turns = turns.value()});
            }
        }
        take_soonest(index, demand.count);
    }

    // Then the rest of each demand from the free cities, the highest priority first, the soonest first
    std::stable_sort(m_order.begin(), m_order.end(), [this](const std::size_t lhs, const std::size_t rhs) -> bool { return m_demands[lhs].priority > m_demands[rhs].priority; });
    for (const std::size_t index : m_order) {
        const Production_demand& demand = m_demands[index];
        m_candidates.clear();
        for (const Unit* const city : m_cities) {
            if (!may_fill(*city, demand)) {
                continue;
            }
            const unit_t type = chooser.choose(*city, demand);
            if (!serves_demand(tiles, type, demand, gun_use)) {
                continue;
            }
            const int  lost_progress = city->production_progress - get_kept_progress(tiles, *city, type);
            const bool may_change    = (type == city->production) || (lost_progress <= 0) || (demand.change == Demand_change::at_once);
            const std::optional<int> turns = may_change ? get_turns(tiles, state, player, regions, *city, demand, type) : std::nullopt;
            if (turns.has_value()) {
                m_candidates.push_back(Demand_assignment{.city = city->id, .demand = index, .type = type, .turns = turns.value(), .is_new = (type != city->production)});
            }
        }
        take_soonest(index, demand.count - count_filling(index));
    }
}

} // namespace power_deluxe

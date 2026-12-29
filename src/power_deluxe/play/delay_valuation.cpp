#include "delay_valuation.hpp"

#include "game_state.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace power_deluxe {

namespace {

constexpr double longest_delay   = 4.0; // turns, also for a way that is closed: a unit finds something else to do
constexpr double longest_way     = 8.0; // turns; who is farther away does not count

}

Delay_valuation::Delay_valuation(const Tiles& tiles)
    : m_tiles{tiles}
{
}

void Delay_valuation::start(const Game_state& state, const int player, const Travelers& enemies, const Travelers& own)
{
    m_state             = &state;
    m_player            = player;
    m_enemies.travelers = enemies;
    m_own    .travelers = own;
    m_enemies.costs.clear();
    m_own    .costs.clear();
}

void Delay_valuation::find_costs(const std::vector<Tile_coordinate>& goals, const uint32_t move_type_bits, const std::optional<Tile_coordinate> damaged, Goal_costs& out_costs)
{
    const Map& map = m_state->map;
    out_costs.update(
        map, m_state->known_terrain[static_cast<std::size_t>(m_player)], goals,
        [this, &map, move_type_bits, damaged](const Tile_coordinate position) -> int {
            const Terrain_type& terrain = get_terrain_type_at(m_tiles, map, position);
            const Terrain_type& entered = (damaged == position) ? m_tiles.get_terrain_type(terrain.damaged_version) : terrain;
            return ((entered.move_type_allow_mask & move_type_bits) != 0u) ? entered.move_cost : Goal_costs::no_way;
        }
    );
}

auto Delay_valuation::get_delay(Side& side, const Tile_coordinate position) -> double
{
    double delay = 0.0;
    for (const Traveler& first : side.travelers.units) {
        // All units of the move type at once, at the first one of them
        const auto is_same = [&first](const Traveler& other) -> bool { return other.move_type_bits == first.move_type_bits; };
        if (&first != &*std::find_if(side.travelers.units.begin(), side.travelers.units.end(), is_same)) {
            continue;
        }
        Goal_costs& costs = side.costs[first.move_type_bits];
        if (costs.is_empty()) {
            find_costs(side.travelers.goals, first.move_type_bits, std::nullopt, costs);
        }
        const int cost_there = costs.get(position);
        const auto can_need  = [this, &costs, cost_there](const Traveler& unit) -> bool {
            const int cost = costs.get(unit.location);
            return (cost != Goal_costs::no_way) && (cost > cost_there) && (cost <= static_cast<int>(longest_way * unit.move_points));
        };
        const bool is_needed = (cost_there != Goal_costs::no_way) && std::any_of(
            side.travelers.units.begin(), side.travelers.units.end(), [&is_same, &can_need](const Traveler& unit) -> bool { return is_same(unit) && can_need(unit); }
        );
        if (!is_needed) {
            continue;
        }
        find_costs(side.travelers.goals, first.move_type_bits, position, m_damaged_costs);
        for (const Traveler& unit : side.travelers.units) {
            if (is_same(unit) && can_need(unit)) {
                const int    damaged_cost = m_damaged_costs.get(unit.location);
                const double turns        = static_cast<double>(damaged_cost - costs.get(unit.location)) / static_cast<double>(unit.move_points);
                delay += unit.worth * ((damaged_cost == Goal_costs::no_way) ? longest_delay : std::min(longest_delay, turns));
            }
        }
    }
    return delay;
}

auto Delay_valuation::get_value(const Tile_coordinate position) -> double
{
    const double enemy_delay = get_delay(m_enemies, position);
    return (enemy_delay > 0.0) ? (enemy_delay - get_delay(m_own, position)) : 0.0;
}

} // namespace power_deluxe

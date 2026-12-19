#include "delay_valuation.hpp"

#include "game_state.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace hextiles {

namespace {

constexpr double longest_delay   = 4.0; // rounds, also for a way that is closed: a unit finds something else to do
constexpr double longest_way     = 8.0; // rounds; who is farther away does not count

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

auto Delay_valuation::get_index(const Tile_coordinate position) const -> std::size_t
{
    return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(m_state->map.width()));
}

// From the goals backwards: going from a neighbor over a hex costs what entering the hex costs
void Delay_valuation::find_costs(const std::vector<Tile_coordinate>& goals, const uint32_t move_type_bits, const std::optional<Tile_coordinate> damaged, std::vector<int>& out_costs)
{
    const Map&           map   = m_state->map;
    const Known_terrain& known = m_state->known_terrain[static_cast<std::size_t>(m_player)];
    out_costs.assign(static_cast<std::size_t>(map.width()) * static_cast<std::size_t>(map.height()), no_way);
    m_open.clear();
    for (const Tile_coordinate goal : goals) {
        out_costs[get_index(goal)] = 0;
        m_open.emplace_back(0, goal);
    }
    const auto is_later = [](const std::pair<int, Tile_coordinate>& lhs, const std::pair<int, Tile_coordinate>& rhs) -> bool { return lhs.first > rhs.first; };
    while (!m_open.empty()) {
        std::pop_heap(m_open.begin(), m_open.end(), is_later);
        const std::pair<int, Tile_coordinate> node = m_open.back();
        m_open.pop_back();
        if (node.first > out_costs[get_index(node.second)]) {
            continue;
        }
        const Terrain_type& terrain  = get_terrain_type_at(m_tiles, map, node.second);
        const Terrain_type& entered  = (damaged == node.second) ? m_tiles.get_terrain_type(terrain.damaged_version) : terrain;
        if ((entered.move_type_allow_mask & move_type_bits) == 0u) {
            continue;
        }
        const int cost = node.first + entered.move_cost;
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            const Tile_coordinate neighbor      = map.neighbor(node.second, direction);
            int&                  neighbor_cost = out_costs[get_index(neighbor)];
            if (known.is_known(neighbor) && ((neighbor_cost == no_way) || (cost < neighbor_cost))) {
                neighbor_cost = cost;
                m_open.emplace_back(cost, neighbor);
                std::push_heap(m_open.begin(), m_open.end(), is_later);
            }
        }
    }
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
        std::vector<int>& costs = side.costs[first.move_type_bits];
        if (costs.empty()) {
            find_costs(side.travelers.goals, first.move_type_bits, std::nullopt, costs);
        }
        const int cost_there = costs[get_index(position)];
        const auto can_need  = [this, &costs, cost_there](const Traveler& unit) -> bool {
            const int cost = costs[get_index(unit.location)];
            return (cost != no_way) && (cost > cost_there) && (cost <= static_cast<int>(longest_way * unit.move_points));
        };
        const bool is_needed = (cost_there != no_way) && std::any_of(
            side.travelers.units.begin(), side.travelers.units.end(), [&is_same, &can_need](const Traveler& unit) -> bool { return is_same(unit) && can_need(unit); }
        );
        if (!is_needed) {
            continue;
        }
        find_costs(side.travelers.goals, first.move_type_bits, position, m_damaged_costs);
        for (const Traveler& unit : side.travelers.units) {
            if (is_same(unit) && can_need(unit)) {
                const std::size_t index  = get_index(unit.location);
                const double      rounds = static_cast<double>(m_damaged_costs[index] - costs[index]) / static_cast<double>(unit.move_points);
                delay += unit.worth * ((m_damaged_costs[index] == no_way) ? longest_delay : std::min(longest_delay, rounds));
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

} // namespace hextiles

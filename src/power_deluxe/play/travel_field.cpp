#include "travel_field.hpp"

#include "game_state.hpp"
#include "movement.hpp"
#include "path_search.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <functional>

namespace power_deluxe {

namespace {

// As for the ways of Path_mode::avoid_terrain_damage
constexpr int full_damage_turns = 6;

}

namespace {

[[nodiscard]] auto get_travel_cost(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> Travel_cost
{
    if (!can_enter_terrain(tiles, state, unit, position) || is_deadly_step(tiles, state, unit, position)) {
        return Travel_cost{};
    }
    const int move_points = get_mode_values(tiles.get_unit_type(unit.type), Unit_mode::normal).move_points;
    const int damage      = get_max_terrain_damage(tiles, state, unit, position);
    return Travel_cost{
        .can_enter = true,
        .time      = (get_move_cost(tiles, state, unit, position) * Travel_field::turn_cost) / move_points,
        .damage    = (damage * full_damage_turns * Travel_field::turn_cost) / std::max(1, unit.hit_points)
    };
}

}

void find_travel_costs(const Tiles& tiles, const Game_state& state, const Unit& unit, Travel_costs& out_costs)
{
    static thread_local std::vector<Travel_cost> terrain_costs; // the cost depends on the terrain
    static thread_local std::vector<bool>        has_costs;
    terrain_costs.resize(tiles.get_terrain_type_count());
    has_costs    .assign(tiles.get_terrain_type_count(), false);
    out_costs    .clear();
    const Known_terrain& known = state.known_terrain[static_cast<std::size_t>(unit.player)];
    state.map.for_each_tile(
        [&tiles, &state, &unit, &out_costs, &known](const Tile_coordinate position) -> void {
            if (!known.is_known(position)) {
                out_costs.emplace_back();
                return;
            }
            const std::size_t terrain = static_cast<std::size_t>(tiles.get_terrain_from_tile(state.map.get_terrain_tile(position)));
            if (!has_costs[terrain]) {
                terrain_costs[terrain] = get_travel_cost(tiles, state, unit, position);
                has_costs    [terrain] = true;
            }
            out_costs.push_back(terrain_costs[terrain]);
        }
    );
}

auto make_travel_start(const Tiles& tiles, const Unit& unit) -> Travel_seed
{
    const int most = std::max(1, get_mode_values(tiles.get_unit_type(unit.type), Unit_mode::normal).move_points);
    return Travel_seed{.hex = unit.location, .cost = (std::max(0, most - unit.move_points) * Travel_field::turn_cost) / most};
}

void Hex_neighbors::update(const Map& map)
{
    if ((m_width == map.width()) && (m_height == map.height())) {
        return;
    }
    m_width  = map.width();
    m_height = map.height();
    m_indices.clear();
    map.for_each_tile(
        [this, &map](const Tile_coordinate position) -> void {
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                const Tile_coordinate neighbor = map.neighbor(position, direction);
                m_indices.push_back(static_cast<std::size_t>(neighbor.x) + (static_cast<std::size_t>(neighbor.y) * static_cast<std::size_t>(m_width)));
            }
        }
    );
}

auto Travel_field::get_index(const Tile_coordinate position) const -> std::size_t
{
    return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * m_width);
}

auto Travel_field::get_position(const std::size_t index) const -> Tile_coordinate
{
    return Tile_coordinate{static_cast<coordinate_t>(index % m_width), static_cast<coordinate_t>(index / m_width)};
}

auto Travel_field::run(
    const Map&                         map,
    const Hex_neighbors&               neighbors,
    const Travel_costs&                entering,
    const Travel_direction             direction,
    const std::span<const Travel_seed> seeds,
    const Closed_hexes&                closed_hexes,
    const std::optional<Travel_goal>   goal
) -> std::optional<Tile_coordinate>
{
    m_direction = direction;
    m_width     = static_cast<std::size_t>(map.width());
    const std::size_t hex_count = entering.size();
    m_costs      .assign(hex_count, no_way);
    m_previous   .resize(hex_count);
    m_step_counts.resize(hex_count);
    m_times      .resize(hex_count);
    m_queue      .clear();

    const auto push = [this](const int cost, const std::size_t index) -> void {
        m_queue.emplace_back(cost, index);
        std::push_heap(m_queue.begin(), m_queue.end(), std::greater<std::pair<int, std::size_t>>{});
    };
    for (const Travel_seed& seed : seeds) {
        const std::size_t index = get_index(seed.hex);
        if (seed.cost < m_costs[index]) {
            m_costs   [index] = seed.cost;
            m_times   [index] = seed.cost;
            m_previous[index] = index;
            m_step_counts[index] = 0;
            push(seed.cost, index);
        }
    }
    while (!m_queue.empty()) {
        const std::pair<int, std::size_t> entry = m_queue.front();
        std::pop_heap(m_queue.begin(), m_queue.end(), std::greater<std::pair<int, std::size_t>>{});
        m_queue.pop_back();
        if (entry.first > m_costs[entry.second]) {
            continue;
        }
        if (goal.has_value() && (map.distance(get_position(entry.second), goal.value().target) <= goal.value().distance)) {
            return get_position(entry.second);
        }
        const Travel_cost& cost_here = entering[entry.second];
        const int          time_here = m_times[entry.second];
        if ((direction == Travel_direction::to_seeds) && !cost_here.can_enter) {
            continue;
        }
        for (const std::size_t index : neighbors.get(entry.second)) {
            if ((m_costs[index] <= entry.first) || (closed_hexes[index] != 0)) {
                continue;
            }
            const Travel_cost& cost_next = entering[index];
            if (!cost_next.can_enter) {
                continue;
            }
            const Travel_cost& step = (direction == Travel_direction::to_seeds) ? cost_here : cost_next;
            const int          left = turn_cost - (time_here % turn_cost);
            const int          lost = ((direction == Travel_direction::from_seeds) && (step.time > left)) ? left : 0;
            const int          time = lost + step.time;
            const int          cost = entry.first + time + step.damage + 1; // fewer steps among equal ways
            if (cost < m_costs[index]) {
                m_costs   [index] = cost;
                m_times   [index] = time_here + time;
                m_previous[index] = entry.second;
                m_step_counts[index] = m_step_counts[entry.second] + 1;
                push(cost, index);
            }
        }
    }
    return std::nullopt;
}

auto Travel_field::get_cost(const Tile_coordinate position) const -> int
{
    return m_costs[get_index(position)];
}

auto Travel_field::get_step_count(const Tile_coordinate position) const -> int
{
    return m_step_counts[get_index(position)];
}

auto Travel_field::get_seed(const Tile_coordinate position) const -> Tile_coordinate
{
    std::size_t index = get_index(position);
    while (m_previous[index] != index) {
        index = m_previous[index];
    }
    return get_position(index);
}

void Travel_field::get_path(const Tile_coordinate position, std::vector<Tile_coordinate>& out_path) const
{
    out_path.clear();
    std::size_t index = get_index(position);
    if (m_direction == Travel_direction::to_seeds) {
        while (m_previous[index] != index) {
            index = m_previous[index];
            out_path.push_back(get_position(index));
        }
        return;
    }
    for (; m_previous[index] != index; index = m_previous[index]) {
        out_path.push_back(get_position(index));
    }
    std::reverse(out_path.begin(), out_path.end());
}

} // namespace power_deluxe

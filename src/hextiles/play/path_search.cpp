#include "path_search.hpp"

#include "game_state.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <limits>
#include <optional>
#include <queue>
#include <utility>

namespace hextiles {

namespace {

constexpr uint64_t unreached = std::numeric_limits<uint64_t>::max();
constexpr uint64_t step_base = 1u << 15; // a cost is move points, and then steps to choose among equal ways

static_assert(Map::max_tile_count < static_cast<int>(step_base));

[[nodiscard]] auto get_position(const std::size_t index, const std::size_t width) -> Tile_coordinate
{
    return Tile_coordinate{static_cast<coordinate_t>(index % width), static_cast<coordinate_t>(index / width)};
}

[[nodiscard]] auto get_hex_index(const Tile_coordinate position, const std::size_t width) -> std::size_t
{
    return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * width);
}

// The hexes after the start, the target last
void collect_path(const std::vector<std::size_t>& previous, const std::size_t width, const std::size_t start, const std::size_t target, std::vector<Tile_coordinate>& out_path)
{
    out_path.clear();
    for (std::size_t index = target; index != start; index = previous[index]) {
        out_path.push_back(get_position(index, width));
    }
    std::reverse(out_path.begin(), out_path.end());
}

// 0 when the unit can not enter the terrain
[[nodiscard]] auto get_step_cost(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> uint64_t
{
    if (!state.known_terrain[unit.player].is_known(position)) {
        return 0;
    }
    const Unit_type&    unit_type = tiles.get_unit_type(unit.type);
    const Terrain_type& terrain   = get_terrain_type_at(tiles, state.map, position);
    if ((terrain.move_type_allow_mask & unit_type.move_type_bits) == 0u) {
        return 0;
    }
    const int move_cost = is_aircraft(unit_type) ? 1 : terrain.move_cost;
    return (move_cost <= unit_type.move_points[0]) ? ((static_cast<uint64_t>(move_cost) * step_base) + 1) : 0;
}

class Path_search
{
public:
    Path_search(const Tiles& tiles, const Game_state& state, const Unit& unit)
        : m_tiles    {tiles}
        , m_state    {state}
        , m_unit     {unit}
        , m_unit_type{tiles.get_unit_type(unit.type)}
        , m_blocked  (static_cast<std::size_t>(state.map.width()) * static_cast<std::size_t>(state.map.height()), false)
    {
        for (const Unit& other : state.units) {
            if ((other.carrier != no_unit_id) || (other.id == unit.id)) {
                continue;
            }
            const bool is_in_the_way =
                (other.player != unit.player) ||
                (has_own_city(tiles, state, unit.player, other.location)
                    ? (count_hex_units(state, other.location) >= own_city_stack_limit)
                    : (tiles.get_unit_type(other.type).battle_type == m_unit_type.battle_type));
            if (is_in_the_way) {
                m_blocked[get_index(other.location)] = true;
            }
        }
    }

    [[nodiscard]] auto get_index(const Tile_coordinate position) const -> std::size_t
    {
        return get_hex_index(position, static_cast<std::size_t>(m_state.map.width()));
    }

    [[nodiscard]] auto is_blocked(const std::size_t index) const -> bool { return m_blocked[index]; }

    // Until the target is reached, or everything when there is none. A blocked hex can be entered and not left, since
    // another unit of the player can leave the target before the unit arrives.
    void run(const std::optional<Tile_coordinate> target, std::vector<uint64_t>& out_costs, std::vector<std::size_t>& out_previous) const
    {
        using Entry = std::pair<uint64_t, std::size_t>; // cost, index

        const std::size_t                                                   width        = static_cast<std::size_t>(m_state.map.width());
        const std::size_t                                                   start_index  = get_index(m_unit.location);
        const std::size_t                                                   target_index = target.has_value() ? get_index(target.value()) : m_blocked.size();
        std::priority_queue<Entry, std::vector<Entry>, std::greater<Entry>> queue;
        out_costs   .assign(m_blocked.size(), unreached);
        out_previous.assign(m_blocked.size(), start_index);
        out_costs[start_index] = 0;
        queue.push(Entry{0, start_index});
        while (!queue.empty()) {
            const Entry entry = queue.top();
            queue.pop();
            if (entry.second == target_index) {
                break;
            }
            if ((entry.first > out_costs[entry.second]) || (m_blocked[entry.second] && (entry.second != start_index))) {
                continue;
            }
            const Tile_coordinate position = get_position(entry.second, width);
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                const Tile_coordinate neighbor = m_state.map.neighbor(position, direction);
                const std::size_t     index    = get_index(neighbor);
                const uint64_t        cost     = get_step_cost(m_tiles, m_state, m_unit, neighbor);
                if ((cost == 0) || ((entry.first + cost) >= out_costs[index])) {
                    continue;
                }
                out_costs   [index] = entry.first + cost;
                out_previous[index] = entry.second;
                queue.push(Entry{out_costs[index], index});
            }
        }
    }

private:
    const Tiles&      m_tiles;
    const Game_state& m_state;
    const Unit&       m_unit;
    const Unit_type&  m_unit_type;
    std::vector<bool> m_blocked; // hexes with a unit that is in the way
};

}

auto c_str(const Path_result result) -> const char*
{
    switch (result) {
        case Path_result::ok:               return "OK";
        case Path_result::already_there:    return "The unit is there already";
        case Path_result::target_not_known: return "The target is not explored";
        case Path_result::enemy_in_target:  return "An enemy is in the target";
        case Path_result::no_way:           return "There is no way to the target";
        default:                            return "?";
    }
}

auto find_path(
    const Tiles&                  tiles,
    const Game_state&             state,
    const Unit&                   unit,
    const Tile_coordinate         target,
    std::vector<Tile_coordinate>& out_path
) -> Path_result
{
    out_path.clear();
    if (unit.location == target) {
        return Path_result::already_there;
    }
    if (!state.known_terrain[unit.player].is_known(target)) {
        return Path_result::target_not_known;
    }
    const bool has_enemy = std::any_of(
        state.units.begin(),
        state.units.end(),
        [&unit, target](const Unit& other) -> bool { return (other.player != unit.player) && (other.location == target); }
    );
    if (has_enemy) {
        return Path_result::enemy_in_target;
    }
    const Path_search        search{tiles, state, unit};
    std::vector<uint64_t>    costs;
    std::vector<std::size_t> previous;
    search.run(target, costs, previous);
    if (costs[search.get_index(target)] == unreached) {
        return Path_result::no_way;
    }
    collect_path(previous, static_cast<std::size_t>(state.map.width()), search.get_index(unit.location), search.get_index(target), out_path);
    return Path_result::ok;
}

auto can_enter_terrain(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> bool
{
    return get_step_cost(tiles, state, unit, position) != 0;
}

auto find_nearest_reachable(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate target) -> Tile_coordinate
{
    const Path_search        search{tiles, state, unit};
    const std::size_t        width = static_cast<std::size_t>(state.map.width());
    std::vector<uint64_t>    costs;
    std::vector<std::size_t> previous;
    search.run(std::nullopt, costs, previous);

    Tile_coordinate nearest       = unit.location;
    int             best_distance = state.map.distance(unit.location, target);
    uint64_t        best_cost     = 0;
    for (std::size_t index = 0; index < costs.size(); ++index) {
        if ((costs[index] == unreached) || search.is_blocked(index)) {
            continue;
        }
        const Tile_coordinate position = get_position(index, width);
        const int             distance = state.map.distance(position, target);
        if ((distance < best_distance) || ((distance == best_distance) && (costs[index] < best_cost))) {
            nearest       = position;
            best_distance = distance;
            best_cost     = costs[index];
        }
    }
    return nearest;
}

void Reach_map::update(const Tiles& tiles, const Game_state& state, const Unit& unit)
{
    const Path_search search{tiles, state, unit};
    m_width = static_cast<std::size_t>(state.map.width());
    m_start = search.get_index(unit.location);
    search.run(std::nullopt, m_costs, m_previous);
}

auto Reach_map::get_move_cost(const Tile_coordinate position) const -> std::optional<int>
{
    const uint64_t cost = m_costs.at(get_hex_index(position, m_width));
    return (cost == unreached) ? std::nullopt : std::optional<int>{static_cast<int>(cost / step_base)};
}

void Reach_map::get_path(const Tile_coordinate target, std::vector<Tile_coordinate>& out_path) const
{
    collect_path(m_previous, m_width, m_start, get_hex_index(target, m_width), out_path);
}

} // namespace hextiles

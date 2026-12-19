#include "path_search.hpp"

#include "game_state.hpp"
#include "movement.hpp"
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
constexpr uint64_t step_base = 1u << 15; // a cost is a weight, and then steps to choose among equal ways

// The weight of a hex is its move points and the damage it can do: all hit points count as the move points of this many rounds
constexpr int      full_damage_rounds = 6;
constexpr uint64_t deadly_weight      = uint64_t{1} << 30u; // more than any way without a deadly step

static_assert(Map::max_tile_count < static_cast<int>(step_base));

[[nodiscard]] auto has_deadly_step(const uint64_t cost) -> bool
{
    return (cost / step_base) >= deadly_weight;
}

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
[[nodiscard]] auto get_step_cost(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position, const Path_mode mode) -> uint64_t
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
    if (move_cost > unit_type.move_points[0]) {
        return 0;
    }
    uint64_t weight = static_cast<uint64_t>(move_cost);
    if (mode == Path_mode::avoid_terrain_damage) {
        if (is_deadly_step(tiles, state, unit, position)) {
            weight += deadly_weight;
        } else {
            const int damage = get_max_terrain_damage(tiles, state, unit, position); // less than the hit points
            weight += static_cast<uint64_t>((damage * full_damage_rounds * unit_type.move_points[0]) / std::max(1, unit.hit_points));
        }
    }
    return (weight * step_base) + 1;
}

// The other unit keeps the unit out of its hex
[[nodiscard]] auto is_in_the_way(const Tiles& tiles, const Game_state& state, const Unit& unit, const Unit& other) -> bool
{
    if ((other.carrier != no_unit_id) || (other.id == unit.id)) {
        return false;
    }
    return
        (other.player != unit.player) ||
        (has_own_city(tiles, state, unit.player, other.location)
            ? (count_hex_units(state, other.location) >= own_city_stack_limit)
            : (tiles.get_unit_type(other.type).battle_type == tiles.get_unit_type(unit.type).battle_type));
}

class Path_search
{
public:
    Path_search(const Tiles& tiles, const Game_state& state, const Unit& unit, const Path_mode mode)
        : m_tiles    {tiles}
        , m_state    {state}
        , m_unit     {unit}
        , m_mode     {mode}
        , m_blocked  (static_cast<std::size_t>(state.map.width()) * static_cast<std::size_t>(state.map.height()), false)
    {
        for (const Unit& other : state.units) {
            if (is_in_the_way(tiles, state, unit, other)) {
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
                const uint64_t        cost     = get_step_cost(m_tiles, m_state, m_unit, neighbor, m_mode);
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
    const Path_mode   m_mode;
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
        case Path_result::target_taken:     return "The target is taken";
        case Path_result::no_way:           return "There is no way to the target";
        default:                            return "?";
    }
}

auto find_path(
    const Tiles&                  tiles,
    const Game_state&             state,
    const Unit&                   unit,
    const Tile_coordinate         target,
    const Path_mode               mode,
    std::vector<Tile_coordinate>& out_path
) -> Path_result
{
    const bool has_enemy = std::any_of(
        state.units.begin(),
        state.units.end(),
        [&unit, target](const Unit& other) -> bool { return (other.player != unit.player) && (other.location == target); }
    );
    if (has_enemy && state.known_terrain[unit.player].is_known(target)) {
        out_path.clear();
        return Path_result::enemy_in_target;
    }
    return find_path_toward(tiles, state, unit, target, mode, out_path);
}

auto find_path_toward(
    const Tiles&                  tiles,
    const Game_state&             state,
    const Unit&                   unit,
    const Tile_coordinate         target,
    const Path_mode               mode,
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
    const Path_search        search{tiles, state, unit, mode};
    std::vector<uint64_t>    costs;
    std::vector<std::size_t> previous;
    search.run(target, costs, previous);
    if (costs[search.get_index(target)] == unreached) {
        return Path_result::no_way;
    }
    collect_path(previous, static_cast<std::size_t>(state.map.width()), search.get_index(unit.location), search.get_index(target), out_path);
    return Path_result::ok;
}

auto is_taken(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> bool
{
    return std::any_of(
        state.units.begin(),
        state.units.end(),
        [&tiles, &state, &unit, position](const Unit& other) -> bool { return (other.location == position) && is_in_the_way(tiles, state, unit, other); }
    );
}

auto can_enter_terrain(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> bool
{
    return get_step_cost(tiles, state, unit, position, Path_mode::fewest_move_points) != 0;
}

auto is_deadly_step(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> bool
{
    const int damage = get_max_terrain_damage(tiles, state, unit, position);
    return (damage > 0) && (damage >= unit.hit_points);
}

auto get_way_damage(const Tiles& tiles, const Game_state& state, const Unit& unit, const std::vector<Tile_coordinate>& path) -> Way_damage
{
    Way_damage way;
    Unit       weakest = unit; // after the most damage so far
    for (const Tile_coordinate position : path) {
        if (!way.stop_hex.has_value() && is_deadly_step(tiles, state, weakest, position)) {
            way.stop_hex = position;
        }
        if (is_deadly_step(tiles, state, unit, position)) {
            break; // it comes no farther, whatever happens before
        }
        const int damage = get_max_terrain_damage(tiles, state, weakest, position);
        if (damage > 0) {
            way.max_damage         += damage;
            weakest.hit_points      = std::max(1, weakest.hit_points - damage);
            weakest.terrain_defense = std::max(0, weakest.terrain_defense - 1);
        }
    }
    way.max_damage = std::min(way.max_damage, unit.hit_points - 1);
    return way;
}

auto find_nearest_reachable(
    const Tiles&                           tiles,
    const Game_state&                      state,
    const Unit&                            unit,
    const Tile_coordinate                  target,
    const Path_mode                        mode,
    const std::span<const Tile_coordinate> left_out
) -> Tile_coordinate
{
    const Path_search        search{tiles, state, unit, mode};
    const std::size_t        width = static_cast<std::size_t>(state.map.width());
    std::vector<uint64_t>    costs;
    std::vector<std::size_t> previous;
    search.run(std::nullopt, costs, previous);

    Tile_coordinate nearest       = unit.location;
    int             best_distance = state.map.distance(unit.location, target);
    uint64_t        best_cost     = 0;
    for (std::size_t index = 0; index < costs.size(); ++index) {
        if ((costs[index] == unreached) || has_deadly_step(costs[index]) || search.is_blocked(index)) {
            continue;
        }
        const Tile_coordinate position = get_position(index, width);
        const int             distance = state.map.distance(position, target);
        const bool            is_best  = (distance < best_distance) || ((distance == best_distance) && (costs[index] < best_cost));
        if (is_best && (std::find(left_out.begin(), left_out.end(), position) == left_out.end())) {
            nearest       = position;
            best_distance = distance;
            best_cost     = costs[index];
        }
    }
    return nearest;
}

void Reach_map::update(const Tiles& tiles, const Game_state& state, const Unit& unit, const Path_mode mode)
{
    const Path_search search{tiles, state, unit, mode};
    m_width = static_cast<std::size_t>(state.map.width());
    m_start = search.get_index(unit.location);
    search.run(std::nullopt, m_costs, m_previous);
}

auto Reach_map::get_weight(const Tile_coordinate position) const -> std::optional<uint64_t>
{
    const uint64_t cost = m_costs.at(get_hex_index(position, m_width));
    return (cost == unreached) ? std::nullopt : std::optional<uint64_t>{cost / step_base};
}

void Reach_map::get_path(const Tile_coordinate target, std::vector<Tile_coordinate>& out_path) const
{
    collect_path(m_previous, m_width, m_start, get_hex_index(target, m_width), out_path);
}

} // namespace hextiles

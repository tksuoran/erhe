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
#include <utility>

namespace power_deluxe {

namespace {

constexpr uint64_t unreached = std::numeric_limits<uint64_t>::max();
constexpr uint64_t step_base = 1u << 15; // a cost is a weight, and then steps to choose among equal ways

// The weight of a hex is its move points and the damage it can do: all hit points count as the move points of this many turns
constexpr int      full_damage_turns = 6;
constexpr uint64_t deadly_weight      = uint64_t{1} << 30u; // more than any way without a deadly step

static_assert(Map::max_tile_count < static_cast<int>(step_base));

// For the ways through units, with Path_mode::fewest_move_points: an own unit weighs more than any way, an enemy more than all own units
constexpr uint64_t own_unit_weight   = uint64_t{1} << 22u;
constexpr uint64_t enemy_unit_weight = uint64_t{1} << 32u;

// How other units block a hex
enum class Hex_block : unsigned char {
    none = 0,
    pass,     // own units that leave it
    own_unit,
    enemy_unit
};

// What a search may do that a unit can not
class Passage
{
public:
    bool through_units     {false};
    bool through_unexplored{false};
    bool no_deadly_steps   {false};
};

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

// From a hex next to it, where the unit is in the mode; 0 when the unit can not enter the terrain
[[nodiscard]] auto get_step_cost(const Tiles& tiles, const Game_state& state, const Unit& unit, const Unit_mode unit_mode, const Tile_coordinate position, const Path_mode mode) -> uint64_t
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
    const int max_move_points = get_mode_values(unit_type, unit_mode).move_points;
    if (move_cost > max_move_points) {
        return 0;
    }
    if ((mode == Path_mode::fewest_steps) || (mode == Path_mode::least_fuel)) {
        return step_base + 1;
    }
    uint64_t weight = static_cast<uint64_t>(move_cost);
    if (mode == Path_mode::avoid_terrain_damage) {
        if (is_deadly_step(tiles, state, unit, position)) {
            weight += deadly_weight;
        } else {
            const int damage = get_max_terrain_damage(tiles, state, unit, position); // less than the hit points
            weight += static_cast<uint64_t>((damage * full_damage_turns * max_move_points) / std::max(1, unit.hit_points));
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
        (is_city_terrain(tiles, state.map, other.location) && has_own_city(tiles, state, unit.player, other.location)
            ? (count_hex_units(state, other.location) >= own_city_stack_limit)
            : (tiles.get_unit_type(other.type).battle_type == tiles.get_unit_type(unit.type).battle_type));
}

class Path_search
{
public:
    Path_search(
        const Tiles&                     tiles,
        const Game_state&                state,
        const Unit&                      unit,
        const Path_mode                  mode,
        const std::span<const unit_id_t> pass_units = {}
    )
        : m_tiles    {tiles}
        , m_state    {state}
        , m_unit     {unit}
        , m_mode     {mode}
        , m_blocks   (static_cast<std::size_t>(state.map.width()) * static_cast<std::size_t>(state.map.height()), Hex_block::none)
    {
        for (const Unit& other : state.units) {
            if (is_in_the_way(tiles, state, unit, other)) {
                const Hex_block block =
                    (other.player != unit.player)                                                   ? Hex_block::enemy_unit :
                    (std::find(pass_units.begin(), pass_units.end(), other.id) == pass_units.end()) ? Hex_block::own_unit   :
                                                                                                      Hex_block::pass;
                Hex_block& hex_block = m_blocks[get_index(other.location)];
                hex_block = std::max(hex_block, block);
            }
        }
        if (mode == Path_mode::least_fuel) {
            m_own_cities.assign(m_blocks.size(), false);
            for (const Unit& other : state.units) {
                if ((other.player == unit.player) && is_city(tiles, other)) {
                    m_own_cities[get_index(other.location)] = true;
                }
            }
        }
    }

    [[nodiscard]] auto get_index(const Tile_coordinate position) const -> std::size_t
    {
        return get_hex_index(position, static_cast<std::size_t>(m_state.map.width()));
    }

    [[nodiscard]] auto is_blocked(const std::size_t index) const -> bool { return m_blocks[index] != Hex_block::none; }
    [[nodiscard]] auto get_block (const std::size_t index) const -> Hex_block { return m_blocks[index]; }

    // Until the target is reached, or everything when there is none. A blocked hex can be entered and not left, since
    // another unit of the player can leave the target before the unit arrives.
    void run(
        const std::optional<Tile_coordinate> target,
        Ways&                                out_ways,
        const Passage&                       passage = {}
    ) const
    {
        out_ways.reset(m_blocks.size(), static_cast<std::size_t>(m_state.map.width()), get_index(m_unit.location), m_unit.mode);
        go_on(target, out_ways, passage);
    }

    // To every hex, from all the starts together
    void run_from(const std::span<const Tile_coordinate> starts, Ways& out_ways) const
    {
        out_ways.reset(m_blocks.size(), static_cast<std::size_t>(m_state.map.width()), get_index(starts.front()), Unit_mode::normal);
        for (const Tile_coordinate position : starts.subspan(1)) {
            out_ways.add_start(get_index(position));
        }
        go_on(std::nullopt, out_ways, Passage{});
    }

private:
    void go_on(const std::optional<Tile_coordinate> target, Ways& out_ways, const Passage& passage) const
    {
        using Entry = std::pair<uint64_t, std::size_t>; // cost, node

        static thread_local std::vector<Entry> queue; // a heap with the lowest cost first
        const Unit_type&                       unit_type    = m_tiles.get_unit_type(m_unit.type);
        const std::size_t                      width        = out_ways.width;
        const std::size_t                      hex_count    = out_ways.hex_count;
        const std::size_t                      target_index = target.has_value() ? get_index(target.value()) : hex_count;
        const auto                             push         = [](const Entry& entry) -> void {
            queue.push_back(entry);
            std::push_heap(queue.begin(), queue.end(), std::greater<Entry>{});
        };
        // The cost of a step depends on the mode of the unit and the terrain; filled when a terrain is met first
        static thread_local std::vector<uint64_t> step_costs;
        const std::size_t                         terrain_count = static_cast<std::size_t>(m_tiles.get_terrain_type_count());
        step_costs.assign(2 * terrain_count, unreached);
        const Known_terrain& known_terrain = m_state.known_terrain[static_cast<std::size_t>(m_unit.player)];
        const auto           get_next_cost = [this, &passage, &known_terrain, terrain_count](const Tile_coordinate to, const std::size_t terrain, const Unit_mode unit_mode) -> uint64_t {
            if (!known_terrain.is_known(to)) {
                return passage.through_unexplored ? (step_base + 1) : 0;
            }
            uint64_t& cost = step_costs[terrain + ((unit_mode == Unit_mode::low) ? terrain_count : 0)];
            if (cost == unreached) {
                cost = get_cost(to, unit_mode, passage);
            }
            return cost;
        };
        const bool is_one_mode = out_ways.costs.size() == hex_count;
        queue.clear();
        for (const std::size_t start : out_ways.starts) {
            push(Entry{0, start});
        }
        while (!queue.empty()) {
            const Entry entry = queue.front();
            std::pop_heap(queue.begin(), queue.end(), std::greater<Entry>{});
            queue.pop_back();
            const std::size_t hex_index = entry.second % hex_count;
            const Unit_mode   unit_mode = out_ways.get_mode(entry.second);
            if (hex_index == target_index) {
                break;
            }
            const uint64_t block_weight = out_ways.is_start(entry.second) ? 0 : get_weight(m_blocks[hex_index]);
            if ((entry.first > out_ways.costs[entry.second]) || ((block_weight > 0) && !passage.through_units)) {
                continue;
            }
            const uint64_t cost_here = entry.first + (block_weight * step_base);
            const Tile_coordinate position = get_position(hex_index, width);
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                const Tile_coordinate neighbor = m_state.map.neighbor(position, direction);
                const std::size_t     index    = get_index(neighbor);
                if (is_one_mode && (out_ways.costs[index] <= cost_here)) {
                    continue; // no step is free
                }
                const std::size_t     terrain  = static_cast<std::size_t>(m_tiles.get_terrain_from_tile(m_state.map.get_terrain_tile(neighbor)));
                uint64_t              cost     = get_next_cost(neighbor, terrain, unit_mode);
                if (cost == 0) {
                    continue;
                }
                if (!m_own_cities.empty() && m_own_cities[index]) {
                    cost = 1; // a step without weight
                }
                const Unit_mode   next_mode = get_mode_on(unit_type, m_tiles.get_terrain_type(static_cast<terrain_t>(terrain)), unit_mode);
                const std::size_t node      = out_ways.get_node(index, next_mode);
                if ((cost_here + cost) >= out_ways.costs[node]) {
                    continue;
                }
                out_ways.costs   [node] = cost_here + cost;
                out_ways.previous[node] = entry.second;
                push(Entry{out_ways.costs[node], node});
            }
        }
    }

    [[nodiscard]] static auto get_weight(const Hex_block block) -> uint64_t
    {
        return (block == Hex_block::enemy_unit) ? enemy_unit_weight : (block == Hex_block::own_unit) ? own_unit_weight : 0;
    }

    // Of an explored hex; 0 when the unit can not go there
    [[nodiscard]] auto get_cost(const Tile_coordinate position, const Unit_mode unit_mode, const Passage& passage) const -> uint64_t
    {
        const uint64_t cost = get_step_cost(m_tiles, m_state, m_unit, unit_mode, position, m_mode);
        return (passage.no_deadly_steps && (cost != 0) && is_deadly_step(m_tiles, m_state, m_unit, position)) ? 0 : cost;
    }

    const Tiles&           m_tiles;
    const Game_state&      m_state;
    const Unit&            m_unit;
    const Path_mode        m_mode;
    std::vector<Hex_block> m_blocks;     // the worst one of each hex
    std::vector<bool>      m_own_cities; // for each hex, with Path_mode::least_fuel only
};

// The first enemy on the way, or else the first own unit; the target does not count
[[nodiscard]] auto find_unit_on_way(
    const Tiles&                        tiles,
    const Game_state&                   state,
    const Unit&                         unit,
    const Path_search&                  search,
    const std::vector<Tile_coordinate>& path
) -> std::optional<No_way_cause>
{
    for (const Hex_block block : {Hex_block::enemy_unit, Hex_block::own_unit}) {
        for (std::size_t i = 0; (i + 1) < path.size(); ++i) {
            if (search.get_block(search.get_index(path[i])) == block) {
                return No_way_cause{
                    .obstacle = (block == Hex_block::enemy_unit) ? Way_obstacle::enemy_unit : Way_obstacle::own_unit,
                    .unit     = find_unit_in_the_way(tiles, state, unit, path[i])->id,
                    .hex      = path[i]
                };
            }
        }
    }
    return std::nullopt;
}

// Whether the unit would come nearer to the target if it came up first
[[nodiscard]] auto is_kept_by_low_mode(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate target, const Path_mode mode) -> bool
{
    if (unit.mode == Unit_mode::normal) {
        return false;
    }
    Unit normal_unit = unit;
    normal_unit.mode = Unit_mode::normal;
    const Map& map = state.map;
    return
        map.distance(find_nearest_reachable(tiles, state, normal_unit, target, mode), target) <
        map.distance(find_nearest_reachable(tiles, state, unit,        target, mode), target);
}

}

void Ways::reset(const std::size_t new_hex_count, const std::size_t new_width, const std::size_t start_hex, const Unit_mode start_mode)
{
    hex_count = new_hex_count;
    width     = new_width;
    const std::size_t start      = start_hex + ((start_mode == Unit_mode::low) ? hex_count : 0);
    const std::size_t node_count = (start_mode == Unit_mode::low) ? (2 * hex_count) : hex_count;
    costs   .assign(node_count, unreached);
    previous.assign(node_count, start);
    costs[start] = 0;
    starts.assign(1, start);
}

void Ways::add_start(const std::size_t start_hex)
{
    costs   [start_hex] = 0;
    previous[start_hex] = start_hex;
    starts.push_back(start_hex);
}

auto Ways::is_start(const std::size_t node) const -> bool
{
    return previous[node] == node;
}

auto Ways::get_mode(const std::size_t node) const -> Unit_mode
{
    return (node >= hex_count) ? Unit_mode::low : Unit_mode::normal;
}

auto Ways::get_node(const std::size_t hex_index, const Unit_mode mode) const -> std::size_t
{
    return hex_index + ((mode == Unit_mode::low) ? hex_count : 0);
}

auto Ways::find_best_node(const std::size_t hex_index) const -> std::size_t
{
    const std::size_t low_node = hex_index + hex_count;
    return ((low_node < costs.size()) && (costs[low_node] < costs[hex_index])) ? low_node : hex_index;
}

auto Ways::get_cost(const std::size_t hex_index) const -> uint64_t
{
    return costs[find_best_node(hex_index)];
}

void Ways::collect_path(const std::size_t target_hex, std::vector<Tile_coordinate>& out_path) const
{
    out_path.clear();
    for (std::size_t node = find_best_node(target_hex); !is_start(node); node = previous[node]) {
        out_path.push_back(get_position(node % hex_count, width));
    }
    std::reverse(out_path.begin(), out_path.end());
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
    const Path_mode                  mode,
    std::vector<Tile_coordinate>&    out_path,
    const std::span<const unit_id_t> pass_units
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
    return find_path_toward(tiles, state, unit, target, mode, out_path, pass_units);
}

auto find_path_toward(
    const Tiles&                     tiles,
    const Game_state&                state,
    const Unit&                      unit,
    const Tile_coordinate            target,
    const Path_mode                  mode,
    std::vector<Tile_coordinate>&    out_path,
    const std::span<const unit_id_t> pass_units
) -> Path_result
{
    out_path.clear();
    if (unit.location == target) {
        return Path_result::already_there;
    }
    if (!state.known_terrain[unit.player].is_known(target)) {
        return Path_result::target_not_known;
    }
    const Path_search        search{tiles, state, unit, mode, pass_units};
    Ways                     ways;
    search.run(target, ways);
    if (ways.get_cost(search.get_index(target)) == unreached) {
        return Path_result::no_way;
    }
    ways.collect_path(search.get_index(target), out_path);
    return Path_result::ok;
}

auto is_taken(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> bool
{
    return find_unit_in_the_way(tiles, state, unit, position) != nullptr;
}

auto find_unit_in_the_way(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> const Unit*
{
    const std::vector<Unit>::const_iterator i = std::find_if(
        state.units.begin(),
        state.units.end(),
        [&tiles, &state, &unit, position](const Unit& other) -> bool { return (other.location == position) && is_in_the_way(tiles, state, unit, other); }
    );
    return (i != state.units.end()) ? &*i : nullptr;
}

auto find_no_way_cause(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate target, const Path_mode mode) -> std::optional<No_way_cause>
{
    const bool is_explored = state.known_terrain[unit.player].is_known(target);
    if (is_explored && !can_enter_terrain(tiles, state, unit, target)) {
        return No_way_cause{.obstacle = Way_obstacle::target_terrain, .unit = no_unit_id, .hex = find_nearest_reachable(tiles, state, unit, target, mode)};
    }
    if (is_kept_by_low_mode(tiles, state, unit, target, mode)) {
        return No_way_cause{.obstacle = Way_obstacle::low_mode, .unit = unit.id, .hex = unit.location};
    }
    const Path_search            search{tiles, state, unit, Path_mode::fewest_move_points};
    const std::size_t            width = static_cast<std::size_t>(state.map.width());
    const std::size_t            start = search.get_index(unit.location);
    Ways                         ways;
    std::vector<Tile_coordinate> path;
    if (!is_explored) {
        // Whether a free hex is nearer behind other units than the nearest one that has a way
        search.run(std::nullopt, ways, Passage{.through_units = true, .no_deadly_steps = (mode == Path_mode::avoid_terrain_damage)});
        std::size_t best          = start;
        int         best_distance = state.map.distance(find_nearest_reachable(tiles, state, unit, target, mode), target);
        for (std::size_t index = 0; index < ways.hex_count; ++index) {
            const uint64_t cost = ways.get_cost(index);
            if ((cost == unreached) || search.is_blocked(index)) {
                continue;
            }
            const int distance = state.map.distance(get_position(index, width), target);
            if ((distance < best_distance) || ((distance == best_distance) && (best != start) && (cost < ways.get_cost(best)))) {
                best          = index;
                best_distance = distance;
            }
        }
        ways.collect_path(best, path);
        return find_unit_on_way(tiles, state, unit, search, path);
    }
    search.run(target, ways, Passage{.through_units = true});
    if (ways.get_cost(search.get_index(target)) != unreached) {
        ways.collect_path(search.get_index(target), path);
        return find_unit_on_way(tiles, state, unit, search, path);
    }
    search.run(target, ways, Passage{.through_units = true, .through_unexplored = true});
    if (ways.get_cost(search.get_index(target)) == unreached) {
        return No_way_cause{};
    }
    ways.collect_path(search.get_index(target), path);
    const std::vector<Tile_coordinate>::const_iterator first = std::find_if(
        path.begin(), path.end(), [&state, &unit](const Tile_coordinate position) -> bool { return !state.known_terrain[unit.player].is_known(position); }
    );
    return No_way_cause{.obstacle = Way_obstacle::unexplored, .unit = no_unit_id, .hex = *first};
}

auto can_enter_terrain(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> bool
{
    return get_step_cost(tiles, state, unit, Unit_mode::normal, position, Path_mode::fewest_move_points) != 0;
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
    const std::span<const Tile_coordinate> left_out,
    const std::span<const unit_id_t>       pass_units
) -> Tile_coordinate
{
    const Path_search        search{tiles, state, unit, mode, pass_units};
    const std::size_t        width = static_cast<std::size_t>(state.map.width());
    Ways                     ways;
    search.run(std::nullopt, ways);

    Tile_coordinate nearest       = unit.location;
    int             best_distance = state.map.distance(unit.location, target);
    uint64_t        best_cost     = 0;
    for (std::size_t index = 0; index < ways.hex_count; ++index) {
        const uint64_t cost = ways.get_cost(index);
        if ((cost == unreached) || has_deadly_step(cost) || search.is_blocked(index)) {
            continue;
        }
        const Tile_coordinate position = get_position(index, width);
        const int             distance = state.map.distance(position, target);
        const bool            is_best  = (distance < best_distance) || ((distance == best_distance) && (cost < best_cost));
        if (is_best && (std::find(left_out.begin(), left_out.end(), position) == left_out.end())) {
            nearest       = position;
            best_distance = distance;
            best_cost     = cost;
        }
    }
    return nearest;
}

void Reach_map::update(const Tiles& tiles, const Game_state& state, const Unit& unit, const Path_mode mode)
{
    const Path_search search{tiles, state, unit, mode};
    search.run(std::nullopt, m_ways);
}

auto Reach_map::get_weight(const Tile_coordinate position) const -> std::optional<uint64_t>
{
    const uint64_t cost = m_ways.get_cost(get_hex_index(position, m_ways.width));
    return (cost == unreached) ? std::nullopt : std::optional<uint64_t>{cost / step_base};
}

void Reach_map::get_path(const Tile_coordinate target, std::vector<Tile_coordinate>& out_path) const
{
    m_ways.collect_path(get_hex_index(target, m_ways.width), out_path);
}

void Return_map::update(const Tiles& tiles, const Game_state& state, const Unit& unit, const std::span<const Tile_coordinate> places)
{
    if (places.empty()) {
        m_ways.reset(static_cast<std::size_t>(state.map.width()) * static_cast<std::size_t>(state.map.height()), static_cast<std::size_t>(state.map.width()), 0, Unit_mode::normal);
        m_ways.costs[0] = unreached;
        return;
    }
    const Path_search search{tiles, state, unit, Path_mode::fewest_steps};
    search.run_from(places, m_ways);
}

auto Return_map::get_step_count(const Tile_coordinate position) const -> std::optional<int>
{
    const uint64_t cost = m_ways.get_cost(get_hex_index(position, m_ways.width));
    return (cost == unreached) ? std::nullopt : std::optional<int>{static_cast<int>(cost / step_base)};
}

void Return_map::get_path(const Tile_coordinate position, std::vector<Tile_coordinate>& out_path) const
{
    m_ways.collect_path(get_hex_index(position, m_ways.width), out_path); // as if it began at the place
    if (out_path.empty()) {
        return;
    }
    std::size_t start = get_hex_index(position, m_ways.width);
    while (!m_ways.is_start(start)) {
        start = m_ways.previous[start];
    }
    out_path.pop_back();
    std::reverse(out_path.begin(), out_path.end());
    out_path.push_back(get_position(start, m_ways.width));
}

} // namespace power_deluxe

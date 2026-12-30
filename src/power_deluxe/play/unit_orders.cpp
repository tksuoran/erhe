#include "unit_orders.hpp"

#include "agent_advice.hpp"
#include "agent_format.hpp"
#include "combat.hpp"
#include "game_state.hpp"
#include "movement.hpp"
#include "path_search.hpp"
#include "route_planner.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <iterator>
#include <utility>

namespace power_deluxe {

namespace {

[[nodiscard]] auto contains(const std::vector<unit_id_t>& units, const unit_id_t unit) -> bool
{
    return std::find(units.begin(), units.end(), unit) != units.end();
}

void find_near_enemies(const Game_state& state, const Unit& unit, std::vector<unit_id_t>& out_enemies)
{
    out_enemies.clear();
    for (const Unit& other : state.units) {
        if ((other.player != unit.player) && is_neighbor(state.map, unit.location, other.location)) {
            out_enemies.push_back(other.id);
        }
    }
}

[[nodiscard]] auto make_weakest(const Unit& unit, const int hit_points, const int terrain_defense) -> Unit
{
    Unit weakest = unit;
    weakest.hit_points      = std::min(unit.hit_points,      hit_points);
    weakest.terrain_defense = std::min(unit.terrain_defense, terrain_defense);
    return weakest;
}

[[nodiscard]] auto describe_deadly_step(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> std::string
{
    return fmt::format(
        "the terrain of {} on its way could destroy it, it takes 0-{} hp and the unit has {}",
        to_text(position), get_max_terrain_damage(tiles, state, unit, position), unit.hit_points
    );
}

}

auto can_act(const Tiles& tiles, const Game_state& state, const Unit& unit) -> bool
{
    if ((unit.move_points <= 0) || (unit.carrier != no_unit_id) || is_city(tiles, unit)) {
        return false;
    }
    const bool is_protected = state.turn <= state.parameters.protection_turn_count;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Command_result result = check_enter_hex(tiles, state, unit, state.map.neighbor(unit.location, direction));
        if ((result == Command_result::ok) || ((result == Command_result::target_has_enemy) && !is_protected)) {
            return true;
        }
    }
    return false;
}

void find_fire_targets(const Tiles& tiles, const Game_state& state, const Unit& unit, std::vector<Tile_coordinate>& out_targets)
{
    out_targets.clear();
    if (check_fire(tiles, state, unit) != Command_result::ok) {
        return;
    }
    const Unit_type& unit_type = tiles.get_unit_type(unit.type);
    for (const Unit& other : state.units) {
        const bool is_target = (other.player != unit.player) && is_in_firing_range(unit_type, unit.mode, state.map.distance(unit.location, other.location));
        if (is_target && (std::find(out_targets.begin(), out_targets.end(), other.location) == out_targets.end())) {
            out_targets.push_back(other.location);
        }
    }
}

void find_other_fire_hexes(const Tiles& tiles, const Game_state& state, const Unit& unit, std::vector<Tile_coordinate>& out_hexes)
{
    out_hexes.clear();
    const Known_terrain& known_terrain = state.known_terrain[static_cast<std::size_t>(unit.player)];
    const int            range         = get_mode_values(tiles, unit).range;
    state.map.hex_circle(
        unit.location, 2, range,
        [&state, &unit, &known_terrain, &out_hexes](const Tile_coordinate position) -> void {
            const bool is_free = std::none_of(state.units.begin(), state.units.end(), [position](const Unit& other) -> bool { return other.location == position; });
            const bool is_new  = std::find(out_hexes.begin(), out_hexes.end(), position) == out_hexes.end(); // a small torus has a hex twice
            if (is_free && is_new && known_terrain.is_known(position) && (state.map.distance(unit.location, position) > 1)) {
                out_hexes.push_back(position);
            }
        }
    );
}

void Unit_orders::clear()
{
    m_skipped .clear();
    m_sentries.clear();
    m_can_act    .clear();
    m_idle_cities.clear();
    m_finished_cities.clear();
    m_finished_hexes.clear();
    m_is_turn_start = false;
    m_can_move   .clear();
    m_move_tos.clear();
    m_ends    .clear();
    m_carried .clear();
}

void Unit_orders::set_path_mode(const Path_mode mode)
{
    m_path_mode = mode;
}

void Unit_orders::start_turn()
{
    m_skipped.clear();
    m_ends   .clear();
    m_finished_hexes.clear();
    m_is_turn_start = true;
    for (Move_to& order : m_move_tos) {
        if (order.blocker != no_unit_id) {
            ++order.blocked_count;
            order.blocker = no_unit_id;
        }
    }
}

void Unit_orders::add_finished_production(const Tile_coordinate city)
{
    m_finished_hexes.push_back(city);
}

void Unit_orders::update(const Tiles& tiles, const Game_state& state, const int player)
{
    m_can_act    .clear();
    m_idle_cities.clear();
    m_can_move   .clear();
    m_was_carried.swap(m_carried);
    m_carried.clear();
    for (const Unit& unit : state.units) {
        if ((unit.player == player) && (unit.carrier != no_unit_id)) {
            m_carried.push_back(unit.id); // state.units are in the order of the ids
            if (!std::binary_search(m_was_carried.begin(), m_was_carried.end(), unit.id)) {
                wake(unit.id); // just loaded: the orders of the unit end
            }
        }
        if ((unit.player != player) || (unit.building != Building::none)) {
            continue;
        }
        if (is_idle_city(tiles, unit)) {
            m_idle_cities.push_back(unit.id);
        }
        find_fire_targets(tiles, state, unit, m_fire_targets);
        const bool has_move = can_act(tiles, state, unit);
        if (has_move) {
            m_can_move.push_back(unit.id);
        }
        if (has_move || !m_fire_targets.empty()) {
            m_can_act.push_back(unit.id);
        }
    }
    if (m_is_turn_start) {
        m_is_turn_start = false;
        m_finished_cities.clear();
        for (const Unit& unit : state.units) {
            if ((unit.player != player) || !is_city(tiles, unit) || (unit.production == Unit_none) || (unit.pause_turns_left > 0)) {
                continue;
            }
            // The news of it are gone after a rejoin; at the start of a turn a progress of 0 says the same
            const bool is_told = std::find(m_finished_hexes.begin(), m_finished_hexes.end(), unit.location) != m_finished_hexes.end();
            if (is_told || (unit.production_progress == 0)) {
                m_finished_cities.push_back(Finished_city{.city = unit.id, .production = unit.production});
            }
        }
        m_finished_hexes.clear();
    } else {
        std::erase_if(
            m_finished_cities,
            [&state, player](const Finished_city& finished) -> bool {
                const Unit* const city = state.find_unit(finished.city);
                return (city == nullptr) || (city->player != player) || (city->pause_turns_left > 0) || (city->production != finished.production);
            }
        );
    }
    // A unit that became a city or was loaded has nothing to carry out
    const auto has_no_orders = [&tiles, &state](const unit_id_t id) -> bool {
        const Unit* unit = state.find_unit(id);
        return (unit == nullptr) || is_city(tiles, *unit);
    };
    std::erase_if(m_skipped,  has_no_orders);
    std::erase_if(m_sentries, has_no_orders);
    std::erase_if(
        m_move_tos,
        [&state, &has_no_orders](const Move_to& order) -> bool {
            return has_no_orders(order.unit) || (state.find_unit(order.unit)->carrier != no_unit_id);
        }
    );
}

auto fits(const Saved_order& order, const Game_state& state, const int player) -> bool
{
    const Unit* const unit = state.find_unit(order.unit);
    return (unit != nullptr) && (unit->player == player) && (unit->type == order.type) && (unit->location == order.location);
}

void Unit_orders::save(const Game_state& state, const int player, std::vector<Saved_order>& out_orders) const
{
    out_orders.clear();
    for (const Unit& unit : state.units) {
        if (unit.player != player) {
            continue;
        }
        const auto move_to = std::find_if(
            m_move_tos.begin(), m_move_tos.end(),
            [&unit](const Move_to& order) -> bool { return (order.unit == unit.id) && (order.rule == Target_rule::stop_when_taken); }
        );
        Saved_order order{.unit = unit.id, .type = unit.type, .location = unit.location, .is_skipped = is_skipped(unit.id), .is_on_sentry = is_on_sentry(unit.id)};
        if (move_to != m_move_tos.end()) {
            order.target          = move_to->target;
            order.hit_points      = move_to->hit_points;
            order.terrain_defense = move_to->terrain_defense;
            order.near_enemies    = move_to->near_enemies;
        }
        if (order.is_skipped || order.is_on_sentry || order.target.has_value()) {
            out_orders.push_back(std::move(order));
        }
    }
}

void Unit_orders::restore(const Game_state& state, const int player, const std::span<const Saved_order> orders, const Skip_rule skip_rule)
{
    for (const Saved_order& order : orders) {
        if (!fits(order, state, player)) {
            continue;
        }
        if (order.is_skipped && (skip_rule == Skip_rule::restore)) {
            skip(order.unit);
        }
        if (order.is_on_sentry) {
            set_sentry(order.unit);
        }
        if (order.target.has_value() && state.map.contains(order.target.value()) && (state.find_unit(order.unit)->carrier == no_unit_id)) {
            set_move_to(state, order.unit, order.target.value());
            Move_to& move_to = m_move_tos.back();
            move_to.hit_points      = std::min(move_to.hit_points,      order.hit_points);
            move_to.terrain_defense = std::min(move_to.terrain_defense, order.terrain_defense);
            move_to.near_enemies    = order.near_enemies; // one that has come since stops the unit
        }
    }
}

void Unit_orders::skip(const unit_id_t unit)
{
    if (!is_skipped(unit)) {
        m_skipped.push_back(unit);
    }
}

void Unit_orders::set_sentry(const unit_id_t unit)
{
    if (!is_on_sentry(unit)) {
        m_sentries.push_back(unit);
    }
}

void Unit_orders::toggle_sentry(const unit_id_t unit)
{
    if (is_on_sentry(unit)) {
        std::erase(m_sentries, unit);
    } else {
        set_sentry(unit);
    }
}

void Unit_orders::wake(const unit_id_t unit)
{
    std::erase(m_skipped,  unit);
    std::erase(m_sentries, unit);
}

void Unit_orders::set_move_to(const Game_state& state, const unit_id_t unit, const Tile_coordinate target, const Fuel_rule fuel_rule)
{
    cancel_move_to(unit);
    const Unit& own_unit = *state.find_unit(unit);
    Move_to&    order    = m_move_tos.emplace_back();
    order.unit            = unit;
    order.fuel_rule       = fuel_rule;
    order.target          = target;
    order.hit_points      = own_unit.hit_points;
    order.terrain_defense = own_unit.terrain_defense;
    find_near_enemies(state, own_unit, order.near_enemies);
}

void Unit_orders::set_move_toward(const Game_state& state, const unit_id_t unit, const Tile_coordinate target, const std::optional<Tile_coordinate> stage, const Fuel_rule fuel_rule)
{
    set_move_to(state, unit, target);
    Move_to& order = m_move_tos.back();
    order.rule                = Target_rule::go_near;
    order.fuel_rule           = fuel_rule;
    order.stage               = stage;
    order.waiting_move_points = get_searched_move_points(order);
}

// Toward a stage nothing is searched without move points; elsewhere the order can end then
auto Unit_orders::get_searched_move_points(const Move_to& order) -> int
{
    return order.stage.has_value() ? 0 : -1;
}

void Unit_orders::cancel_move_to(const unit_id_t unit)
{
    std::erase_if(m_move_tos, [unit](const Move_to& order) -> bool { return order.unit == unit; });
}

void Unit_orders::stop_move_to(const unit_id_t unit, const std::string& reason)
{
    const std::optional<Tile_coordinate> target = get_move_to(unit);
    if (target.has_value()) {
        m_ends.push_back(Order_end{.unit = unit, .target = target.value(), .kind = Order_end_kind::stopped, .reason = reason});
        cancel_move_to(unit);
    }
}

void Unit_orders::take_ends(std::vector<Order_end>& out_ends)
{
    std::move(m_ends.begin(), m_ends.end(), std::back_inserter(out_ends));
    m_ends.clear();
}

auto Unit_orders::is_skipped(const unit_id_t unit) const -> bool
{
    return contains(m_skipped, unit);
}

auto Unit_orders::is_on_sentry(const unit_id_t unit) const -> bool
{
    return contains(m_sentries, unit);
}

auto Unit_orders::get_move_to(const unit_id_t unit) const -> std::optional<Tile_coordinate>
{
    for (const Move_to& order : m_move_tos) {
        if (order.unit == unit) {
            return order.target;
        }
    }
    return std::nullopt;
}

auto Unit_orders::find_way(const Tiles& tiles, const Game_state& state, const unit_id_t unit, std::vector<Tile_coordinate>& out_path) const -> Path_result
{
    out_path.clear();
    for (const Move_to& order : m_move_tos) {
        if (order.unit == unit) {
            const Unit&       own_unit = *state.find_unit(unit);
            const Path_result result   = find_order_path(tiles, state, own_unit, order, get_way_kind(tiles, own_unit, order), out_path);
            return ((result == Path_result::no_way) && (order.rule == Target_rule::go_near))
                ? find_order_path(tiles, state, *state.find_unit(unit), order, Way_kind::through_moving_units, out_path)
                : result;
        }
    }
    return Path_result::no_way;
}

auto Unit_orders::get_blocker(const unit_id_t unit) const -> unit_id_t
{
    for (const Move_to& order : m_move_tos) {
        if (order.unit == unit) {
            return order.blocker;
        }
    }
    return no_unit_id;
}

void Unit_orders::find_moving_units(std::vector<unit_id_t>& out_units) const
{
    out_units.clear();
    for (const Move_to& order : m_move_tos) {
        out_units.push_back(order.unit);
    }
}

auto Unit_orders::can_move(const unit_id_t unit) const -> bool
{
    return std::binary_search(m_can_move.begin(), m_can_move.end(), unit);
}

auto Unit_orders::is_waiting(const unit_id_t unit) const -> bool
{
    return contains(m_can_act, unit) && !is_skipped(unit) && !is_on_sentry(unit) && !get_move_to(unit).has_value();
}

auto Unit_orders::get_waiting_count() const -> int
{
    return static_cast<int>(std::count_if(m_can_act.begin(), m_can_act.end(), [this](const unit_id_t unit) -> bool { return is_waiting(unit); }));
}

auto Unit_orders::find_waiting(const unit_id_t from, const Search_direction direction) const -> unit_id_t
{
    return find_waiting(from, direction, Waiting_filter::units);
}

void Unit_orders::look_at(const unit_id_t city)
{
    for (Finished_city& finished : m_finished_cities) {
        finished.is_seen = finished.is_seen || (finished.city == city);
    }
}

auto Unit_orders::find_next(const unit_id_t from, const Search_direction direction) const -> unit_id_t
{
    return find_waiting(from, direction, Waiting_filter::units_and_cities);
}

auto Unit_orders::find_waiting(const unit_id_t from, const Search_direction direction, const Waiting_filter filter) const -> unit_id_t
{
    // The least and the greatest id of all, and those next to from
    unit_id_t first    = no_unit_id;
    unit_id_t previous = no_unit_id;
    unit_id_t next     = no_unit_id;
    unit_id_t last     = no_unit_id;
    const auto add = [&first, &previous, &next, &last, from](const unit_id_t unit) -> void {
        first = (first == no_unit_id) ? unit : std::min(first, unit);
        last  = std::max(last, unit);
        if (unit < from) {
            previous = std::max(previous, unit);
        }
        if (unit > from) {
            next = (next == no_unit_id) ? unit : std::min(next, unit);
        }
    };
    for (const unit_id_t unit : m_can_act) {
        if (is_waiting(unit)) {
            add(unit);
        }
    }
    if (filter == Waiting_filter::units_and_cities) {
        for (const unit_id_t city : m_idle_cities) {
            add(city);
        }
        for (const Finished_city& finished : m_finished_cities) {
            if (!finished.is_seen || (direction == Search_direction::previous)) {
                add(finished.city);
            }
        }
    }
    if (direction == Search_direction::next) {
        return (next != no_unit_id) ? next : first;
    }
    return (previous != no_unit_id) ? previous : last;
}

// Each stage is nearer to the target than the last one, so an order has a bounded number of searches and ends
auto Unit_orders::find_next_stage(const Tiles& tiles, const Game_state& state, const Unit& unit, Move_to& order, const Way_kind kind) const -> bool
{
    std::vector<unit_id_t> moving;
    if (kind == Way_kind::through_moving_units) {
        find_moving_units(moving);
    }
    const Tile_coordinate next = find_nearest_reachable(tiles, state, unit, order.target, m_path_mode, {}, moving);
    if (state.map.distance(next, order.target) >= state.map.distance(order.stage.value(), order.target)) {
        return false;
    }
    order.stage = next;
    return true;
}

// No hex is tried twice in an order, so this happens a bounded number of times
auto Unit_orders::find_next_place(const Tiles& tiles, const Game_state& state, const Unit& unit, Move_to& order) const -> bool
{
    order.given_up.push_back(order.place.value_or(order.target));
    const Tile_coordinate next = find_nearest_reachable(tiles, state, make_weakest(unit, order.hit_points, order.terrain_defense), order.target, m_path_mode, order.given_up);
    if (next == unit.location) {
        return false;
    }
    order.place = next;
    return true;
}

auto Unit_orders::find_order_path(
    const Tiles&                  tiles,
    const Game_state&             state,
    const Unit&                   unit,
    const Move_to&                order,
    const Way_kind                kind,
    std::vector<Tile_coordinate>& out_path
) const -> Path_result
{
    const bool is_explored = state.known_terrain[unit.player].is_known(order.target);
    const Unit weakest     = make_weakest(unit, order.hit_points, order.terrain_defense);
    std::vector<unit_id_t> moving;
    if (kind == Way_kind::through_moving_units) {
        find_moving_units(moving);
    }
    if (order.rule == Target_rule::stop_when_taken) {
        return find_path(tiles, state, weakest, order.target, m_path_mode, out_path, moving);
    }
    const Tile_coordinate stage = (order.stage.has_value() && !is_explored) ? order.stage.value() : order.target;
    return find_path_toward(tiles, state, weakest, order.place.value_or(stage), m_path_mode, out_path, moving);
}

// An aircraft loses fuel while it waits
auto Unit_orders::can_wait_for_units(const Tiles& tiles, const Unit& unit, const Move_to& order) -> bool
{
    return (order.blocked_count < max_blocked_count) && !is_aircraft(tiles.get_unit_type(unit.type));
}

// A move-to of the player goes through own units on their way and waits for them, as long as it can wait
auto Unit_orders::get_way_kind(const Tiles& tiles, const Unit& unit, const Move_to& order) const -> Way_kind
{
    return ((order.rule == Target_rule::stop_when_taken) && can_wait_for_units(tiles, unit, order)) ? Way_kind::through_moving_units : Way_kind::free;
}

auto Unit_orders::waits_for(const unit_id_t unit, const unit_id_t other) const -> bool
{
    unit_id_t current = unit;
    for (std::size_t i = 0; (i <= m_move_tos.size()) && (current != no_unit_id); ++i) {
        if (current == other) {
            return true;
        }
        current = get_blocker(current);
    }
    return false;
}

// When no way is free. The last hex can be taken too, when the unit there is on its way.
auto Unit_orders::find_way_through_moving_units(const Tiles& tiles, const Game_state& state, const Unit& unit, Move_to& order) -> bool
{
    const auto can_follow = [this, &tiles, &state, &unit, &order]() -> bool {
        const Path_result result = find_order_path(tiles, state, unit, order, Way_kind::through_moving_units, m_path);
        if ((result != Path_result::ok) || must_stop_before(tiles, state, unit, m_path.front())) {
            return false;
        }
        const Unit* const other = (m_path.size() == 1) ? find_unit_in_the_way(tiles, state, unit, m_path.front()) : nullptr;
        return (other == nullptr) || ((other->player == unit.player) && get_move_to(other->id).has_value());
    };
    if (!can_wait_for_units(tiles, unit, order)) {
        return false;
    }
    const bool has_stage = order.stage.has_value() && !state.known_terrain[unit.player].is_known(order.target);
    if (!can_follow() && !(has_stage && find_next_stage(tiles, state, unit, order, Way_kind::through_moving_units) && can_follow())) {
        return false;
    }
    // The way gets shorter with each step, or the order comes nearer to its end
    if (m_path.size() > order.blocked_length) {
        ++order.blocked_count;
    }
    order.blocked_length = m_path.size();
    return true;
}

auto Unit_orders::is_waiting_for_blocker(const Game_state& state, const Move_to& order) const -> bool
{
    const Unit* const blocker = (order.blocker != no_unit_id) ? state.find_unit(order.blocker) : nullptr;
    return (blocker != nullptr) && (blocker->location == order.blocker_hex) && get_move_to(order.blocker).has_value();
}

auto Unit_orders::describe_no_way(const Tiles& tiles, const Game_state& state, const Unit& unit, const Move_to& order) const -> std::string
{
    const std::optional<No_way_cause> cause = find_no_way_cause(tiles, state, unit, order.target, m_path_mode);
    if (!cause.has_value()) {
        return {};
    }
    std::string advice{get_advice(get_error(cause.value().obstacle))};
    advice.pop_back(); // the news end the sentence
    return fmt::format("{}. {}", describe_cause(cause.value(), unit, *this), advice);
}

auto Unit_orders::must_stop_before(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) const -> bool
{
    return (m_path_mode == Path_mode::avoid_terrain_damage) && is_deadly_step(tiles, state, unit, position);
}

auto Unit_orders::loses_way_back(const Tiles& tiles, const Game_state& state, const Unit& unit, const Tile_coordinate position) -> bool
{
    find_refuel_places(tiles, state, unit, Refuel_place::own_city_or_carrier, m_places);
    m_return_map.update(tiles, state, unit, m_places);
    const std::optional<int> steps_now  = m_return_map.get_step_count(unit.location);
    const std::optional<int> steps_then = m_return_map.get_step_count(position);
    const int                fuel_then  = unit.fuel - (has_own_city(tiles, state, unit.player, position) ? 0 : 1);
    return steps_now.has_value() && (steps_now.value() <= unit.fuel) && (!steps_then.has_value() || (steps_then.value() > fuel_then));
}

// Why a unit that found no next stage stops; path_result and m_path are of the way to the last one
auto Unit_orders::describe_last_stage(const Tiles& tiles, const Game_state& state, const Unit& unit, const Move_to& order, const Path_result path_result) -> std::string
{
    if ((path_result == Path_result::ok) && must_stop_before(tiles, state, unit, m_path.front())) {
        return describe_deadly_step(tiles, state, unit, m_path.front());
    }
    if (m_path_mode == Path_mode::avoid_terrain_damage) {
        const Tile_coordinate nearest = find_nearest_reachable(tiles, state, unit, order.target, Path_mode::fewest_move_points);
        const bool            is_next = state.map.distance(nearest, order.target) < state.map.distance(order.stage.value(), order.target);
        if (is_next && (find_path(tiles, state, unit, nearest, m_path_mode, m_path) == Path_result::ok)) {
            for (const Tile_coordinate position : m_path) {
                if (is_deadly_step(tiles, state, unit, position)) {
                    return describe_deadly_step(tiles, state, unit, position);
                }
            }
        }
    }
    const std::string no_way = describe_no_way(tiles, state, unit, order);
    if (!no_way.empty()) {
        return "it can come no nearer to that hex, which is still not explored: " + no_way;
    }
    return (path_result == Path_result::already_there)
        ? "it can come no nearer to that hex, which is still not explored"
        : "its way is blocked, and it can come no nearer to that hex, which is still not explored";
}

// Whether m_path leads to a hex that has room for the unit now, and its first step is not one to stop before
auto Unit_orders::can_follow_path(const Tiles& tiles, const Game_state& state, const Unit& unit, const Path_result path_result) const -> bool
{
    if ((path_result != Path_result::ok) || must_stop_before(tiles, state, unit, m_path.front())) {
        return false;
    }
    if (m_path.size() > 1) {
        return true;
    }
    const Command_result result = check_enter_hex(tiles, state, unit, m_path.front());
    return (result != Command_result::battle_type_taken) && (result != Command_result::stack_full);
}

auto Unit_orders::plan_step(
    const Tiles&      tiles,
    const Game_state& state,
    Move_to&          order,
    Tile_coordinate&  out_target,
    std::string&      out_stop_reason
) -> Step
{
    const Unit& unit = *state.find_unit(order.unit);
    if (unit.location == order.target) {
        return Step::stop;
    }
    if (order.place == unit.location) {
        return Step::stop_near_target;
    }
    const Unit_type& unit_type = tiles.get_unit_type(unit.type);

    find_near_enemies(state, unit, m_near_enemies);
    const bool has_new_enemy = std::any_of(
        m_near_enemies.begin(),
        m_near_enemies.end(),
        [&order](const unit_id_t enemy) -> bool { return !contains(order.near_enemies, enemy); }
    );
    if (has_new_enemy) {
        out_stop_reason = "an enemy is next to it";
        return Step::stop;
    }
    order.near_enemies    = m_near_enemies;
    order.hit_points      = std::min(order.hit_points,      unit.hit_points);
    order.terrain_defense = std::min(order.terrain_defense, unit.terrain_defense);

    if (is_waiting_for_blocker(state, order)) {
        return Step::wait; // without a search
    }
    order.blocker = no_unit_id;

    const bool has_stages = order.stage.has_value();
    if ((order.rule == Target_rule::go_near) && (unit.move_points <= order.waiting_move_points)) {
        return Step::wait; // without a search
    }
    const bool  is_explored         = state.known_terrain[unit.player].is_known(order.target);
    bool        passes_moving_units = false;
    Path_result path_result         = find_order_path(tiles, state, unit, order, get_way_kind(tiles, unit, order), m_path);
    if (has_stages && !is_explored && !can_follow_path(tiles, state, unit, path_result)) {
        if (find_next_stage(tiles, state, unit, order, Way_kind::free)) {
            path_result = find_order_path(tiles, state, unit, order, Way_kind::free, m_path);
        } else if (find_way_through_moving_units(tiles, state, unit, order)) {
            path_result         = Path_result::ok;
            passes_moving_units = true;
        } else {
            path_result     = find_order_path(tiles, state, unit, order, Way_kind::free, m_path);
            out_stop_reason = describe_last_stage(tiles, state, unit, order, path_result);
            return Step::stop;
        }
    }
    if ((order.rule == Target_rule::go_near) && is_explored) {
        const Unit* const taker         = find_unit_in_the_way(tiles, state, unit, order.place.value_or(order.target));
        const bool        is_goal_taken = taker != nullptr;
        const bool        can_wait      = is_goal_taken && get_move_to(taker->id).has_value() && can_wait_for_units(tiles, unit, order); // an own unit that goes on
        const bool        can_go        =
            (path_result == Path_result::ok) && !must_stop_before(tiles, state, unit, m_path.front()) && (!is_goal_taken || (m_path.size() > 1) || can_wait);
        if (!can_go && (is_goal_taken || order.place.has_value())) {
            if (!find_next_place(tiles, state, unit, order)) {
                return Step::stop_near_target;
            }
            path_result = find_order_path(tiles, state, unit, order, Way_kind::free, m_path);
        }
    }
    if ((path_result == Path_result::no_way) && find_way_through_moving_units(tiles, state, unit, order)) {
        path_result         = Path_result::ok;
        passes_moving_units = true;
    }
    if (path_result != Path_result::ok) {
        const bool is_of_agent = (path_result == Path_result::no_way) && (order.rule == Target_rule::go_near);
        out_stop_reason = is_of_agent ? describe_no_way(tiles, state, unit, order) : std::string{};
        if (out_stop_reason.empty()) {
            out_stop_reason = c_str(path_result);
        } else if (has_stages) {
            out_stop_reason = "that hex is explored now: " + out_stop_reason;
        }
        return Step::stop;
    }
    out_target = m_path.front();
    if (must_stop_before(tiles, state, unit, out_target)) {
        out_stop_reason = describe_deadly_step(tiles, state, unit, out_target);
        return Step::stop;
    }
    const Command_result result = check_enter_hex(tiles, state, unit, out_target);
    if (result == Command_result::not_enough_move_points) {
        order.waiting_move_points = unit.move_points;
        return Step::wait;
    }
    const Unit* const other      = (result != Command_result::ok) ? find_unit_in_the_way(tiles, state, unit, out_target) : nullptr;
    const bool        is_on_way  = (other != nullptr) && (other->player == unit.player) && get_move_to(other->id).has_value();
    if (is_on_way && can_wait_for_units(tiles, unit, order)) {
        if (!waits_for(other->id, unit.id)) {
            order.blocker     = other->id;
            order.blocker_hex = other->location;
            return Step::wait;
        }
        // The two wait for each other: from now on this one takes free ways only
        order.blocked_count = max_blocked_count;
        return plan_step(tiles, state, order, out_target, out_stop_reason);
    }
    if (result != Command_result::ok) {
        out_stop_reason = c_str(result);
        return Step::stop;
    }
    // The step would take the last fuel, and the aircraft with it
    if (is_aircraft(unit_type) && (unit.fuel <= 1) && !has_own_city(tiles, state, unit.player, out_target)) {
        out_stop_reason = "it is almost out of fuel";
        return Step::stop;
    }
    const bool keeps_way_back = order.fuel_rule == Fuel_rule::keep_way_back;
    if (keeps_way_back && is_aircraft(unit_type) && loses_way_back(tiles, state, unit, out_target)) {
        out_stop_reason = "farther on its fuel would not bring it back to an own city or carrier";
        return Step::stop;
    }
    order.waiting_move_points = get_searched_move_points(order);
    if (passes_moving_units) {
        --order.blocked_length;
    }
    return Step::take;
}

auto Unit_orders::take_step(const Tiles& tiles, const Game_state& state, std::string& out_stop_reason) -> std::optional<Move_command>
{
    std::size_t move_count = 0; // bounds the reordering of one call
    for (std::size_t i = 0; i < m_move_tos.size();) {
        Tile_coordinate target;
        std::string     reason;
        const unit_id_t unit = m_move_tos[i].unit;
        const Step      step = plan_step(tiles, state, m_move_tos[i], target, reason);
        if (step == Step::take) {
            return Move_command{.unit = unit, .target = target};
        }
        if (step != Step::wait) {
            Order_end_kind kind = reason.empty() ? Order_end_kind::arrived : Order_end_kind::stopped;
            if (step == Step::stop_near_target) {
                kind   = Order_end_kind::near_target;
                reason = "that hex was taken, and no free hex that it can reach is nearer";
            }
            if (!reason.empty()) {
                out_stop_reason = fmt::format("{} has stopped: {}", tiles.get_unit_type(state.find_unit(unit)->type).name, reason);
            }
            m_ends.push_back(Order_end{.unit = unit, .target = m_move_tos[i].target, .kind = kind, .reason = std::move(reason)});
            m_move_tos.erase(m_move_tos.begin() + static_cast<std::ptrdiff_t>(i));
        } else if (!move_behind_blocker(i, move_count)) {
            ++i;
        }
    }
    return std::nullopt;
}

// A unit that waits for another goes after it, so that the units in front move first
auto Unit_orders::move_behind_blocker(const std::size_t index, std::size_t& move_count) -> bool
{
    const unit_id_t blocker = m_move_tos[index].blocker;
    if ((blocker == no_unit_id) || (move_count >= m_move_tos.size())) {
        return false;
    }
    const std::vector<Move_to>::iterator blocker_order = std::find_if(
        m_move_tos.begin() + static_cast<std::ptrdiff_t>(index) + 1, m_move_tos.end(), [blocker](const Move_to& order) -> bool { return order.unit == blocker; }
    );
    if (blocker_order == m_move_tos.end()) {
        return false; // in front already, or without an order
    }
    std::rotate(m_move_tos.begin() + static_cast<std::ptrdiff_t>(index), m_move_tos.begin() + static_cast<std::ptrdiff_t>(index) + 1, blocker_order + 1);
    ++move_count;
    return true;
}

} // namespace power_deluxe

#include "bot.hpp"

#include "path_search.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"
#include "unit_orders.hpp"

#include <algorithm>
#include <cstddef>
#include <limits>

namespace power_deluxe {

namespace {

constexpr int nearest_goal_count   = 3;
constexpr int goal_attempt_count   = 3;
constexpr int blacklist_turn_count = 10;
constexpr int fuel_margin          = 2;
constexpr int commands_per_unit    = 8;
constexpr int command_reserve      = 8;

[[nodiscard]] auto get_battle_index(const Unit_type& unit_type) -> std::size_t
{
    return static_cast<std::size_t>((unit_type.battle_type == Battle_type::bit_city) ? Battle_type::bit_ground : unit_type.battle_type);
}

}

Bot::Bot(const Tiles& tiles, const uint64_t seed, const int player, const Bot_settings& settings)
    : m_tiles     {tiles}
    , m_player    {player}
    , m_settings  {settings}
    , m_random    {seed + (static_cast<uint64_t>(player + 1) * 0x9e3779b97f4a7c15ull)}
    , m_regions   {tiles}
    , m_valuation {tiles, settings, Random{seed ^ static_cast<uint64_t>(player + 1)}}
    , m_production{tiles, settings}
    , m_routes    {tiles}
    , m_delays    {tiles}
    , m_traffic   {tiles}
    , m_bridge_planner{tiles}
    , m_crossings {tiles}
{
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(tiles.get_unit_type_count()); ++type_id) {
        const Unit_type& type = tiles.get_unit_type(type_id);
        m_aircraft_bits |= is_aircraft(type) ? type.move_type_bits : 0u;
    }
}

void Bot::start_turn(const Player_view& view)
{
    m_turn          = view.turn;
    m_turn_over    = false;
    m_command_count = 0;
    m_command_limit = (commands_per_unit * static_cast<int>(view.own_units.size())) + command_reserve;
    m_scan_valid    = false;
    ++m_serial;
    m_done_units.clear();
    m_produced_cities.clear();
    m_refused_units  .clear();
    m_seen_enemies   .clear();
    m_exposed_units  .clear();
    m_asked_aboard   .clear();
    m_asked_boarding .clear();
    m_launched_carriers.clear();
    m_waiting_units  .clear();
    m_has_traffic = false;
    m_is_rising_over     = false;
    m_is_disbanding_over = false;
    m_is_shelling_over   = false;
    m_valuation.start_turn();
    m_regions.clear();
}

void Bot::scan_map()
{
    if (m_scan_valid) {
        return;
    }
    m_frontier.clear();
    m_city_hexes.clear();
    m_bridges   .clear();
    const Game_state&    state = m_known.get_state();
    const Known_terrain& known = state.known_terrain[m_player];
    state.map.for_each_tile(
        [this, &state, &known](const Tile_coordinate position) -> void {
            if (!known.is_known(position)) {
                return;
            }
            if (is_city_terrain(m_tiles, state.map, position)) {
                m_city_hexes.push_back(position);
            }
            if (is_bridge(position)) {
                m_bridges.push_back(position);
            }
            if (is_frontier(position)) {
                m_frontier.push_back(position);
            }
        }
    );
    m_scan_valid = true;
}

auto Bot::is_frontier(const Tile_coordinate position) const -> bool
{
    const Game_state& state = m_known.get_state();
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        if (!state.known_terrain[m_player].is_known(state.map.neighbor(position, direction))) {
            return true;
        }
    }
    return false;
}

auto Bot::can_enter_terrain(const Unit_type& type, const Tile_coordinate position) const -> bool
{
    const Game_state& state = m_known.get_state();
    return state.known_terrain[m_player].is_known(position) &&
        ((get_terrain_type_at(m_tiles, state.map, position).move_type_allow_mask & type.move_type_bits) != 0u);
}

auto Bot::has_enemy_at(const Tile_coordinate position) const -> bool
{
    for (const Unit& other : m_known.get_state().units) {
        if ((other.player != m_player) && (other.location == position)) {
            return true;
        }
    }
    return false;
}

auto Bot::is_capture_target(const Tile_coordinate position) const -> bool
{
    const Game_state& state = m_known.get_state();
    return is_city_terrain(m_tiles, state.map, position) && (find_city_unit(m_tiles, state, position) == nullptr);
}

auto Bot::count_capture_targets() -> int
{
    scan_map();
    return static_cast<int>(std::count_if(m_city_hexes.begin(), m_city_hexes.end(), [this](const Tile_coordinate position) -> bool { return is_capture_target(position); }));
}

auto Bot::end_round() -> Game_command
{
    m_pending_unit = no_unit_id;
    m_pending_end  = true;
    return End_round_command{};
}

void Bot::on_view(const Player_view& view)
{
    const bool is_own_turn = view.current_player == m_player;
    if (is_own_turn && (view.turn != m_seen_turn)) {
        m_seen_turn = view.turn;
        m_enemies.repair(m_tiles, view);
    }
    m_enemies.add_damage(view);
    m_enemies.update(m_tiles, view);
    m_has_met_enemy = m_has_met_enemy || !view.enemy_units.empty();
    if (is_own_turn && (m_settings.scouts != Scout_policy::never)) {
        note_seen(view);
    }
}

auto Bot::next_command(const Player_view& view) -> Game_command
{
    m_known.update(m_tiles, view);
    if (m_turn_over || (view.turn != m_turn)) {
        start_turn(view);
    }
    m_pending_unit = no_unit_id;
    m_pending_end  = false;
    if ((view.current_player != m_player) || (view.winner != no_player) || (m_command_count >= m_command_limit)) {
        return end_round();
    }

    for (const Enemy_unit& enemy : view.enemy_units) {
        m_seen_enemies.insert(enemy.id);
    }

    if (m_goal_serial != m_serial) {
        prune_goals();
    }
    if (m_siege_serial != m_serial) {
        update_sieges();
    }
    if (m_scout_serial != m_serial) {
        update_scouts();
    }
    std::optional<Game_command> first = next_production();
    if (!first.has_value()) {
        first = next_disbanding();
    }
    if (!first.has_value()) {
        first = next_rise();
    }
    if (!first.has_value()) {
        first = next_paving();
    }
    if (!first.has_value()) {
        first = next_crossing();
    }
    if (!first.has_value()) {
        first = next_launch();
    }
    if (!first.has_value() && (m_settings.attack == Attack_policy::oracle)) {
        first = next_attack();
    }
    if (first.has_value()) {
        ++m_command_count;
        return first.value();
    }
    const Game_state& state = m_known.get_state();
    for (const Unit& unit : state.units) {
        if ((unit.player != m_player) || (unit.carrier != no_unit_id) || is_city(m_tiles, unit) || (m_done_units.count(unit.id) != 0)) {
            continue;
        }
        const bool may_land_on_carrier = (m_settings.carriers == Carrier_policy::air_base) && is_aircraft(m_tiles.get_unit_type(unit.type));
        m_routes.start(state, unit, m_settings.path_mode, may_land_on_carrier ? Refuel_place::own_city_or_carrier : Refuel_place::own_city);
        std::optional<Game_command> command = decide(unit);
        if (command.has_value() && must_dive_before(unit, command.value())) {
            command = change_mode(unit);
        }
        if (command.has_value() && must_raze_before(unit, command.value())) {
            command = Build_command{.unit = unit.id, .building = Building::plain};
        }
        if (!command.has_value()) {
            m_waiting_units.insert(unit.id);
        }
        if (command.has_value() && (m_known.check(m_tiles, command.value()) == Command_result::ok)) {
            m_pending_unit = unit.id;
            ++m_command_count;
            return command.value();
        }
        m_done_units.insert(unit.id);
    }
    std::optional<Game_command> last = next_shelling(view);
    if (!last.has_value()) {
        last = next_boarding();
    }
    if (!last.has_value()) {
        last = next_hiding();
    }
    if (!last.has_value()) {
        last = next_digging();
    }
    if (!last.has_value()) {
        last = retry_crossings();
    }
    if (last.has_value()) {
        ++m_command_count;
        return last.value();
    }
    return end_round();
}

void Bot::on_result(const Command_result result)
{
    on_crossing_result(result);
    if (m_pending_end) {
        m_turn_over = (result == Command_result::ok);
    } else if ((result != Command_result::ok) && (m_pending_unit != no_unit_id)) {
        m_done_units   .insert(m_pending_unit);
        m_refused_units.insert(m_pending_unit);
    }
}

auto Bot::choose_production(const Unit& city, const Production_goal goal) -> unit_t
{
    const Game_state& state      = m_known.get_state();
    const int         technology = get_usable_technology(state.players[m_player].technology, state.parameters.technology_factor);
    unit_t            best       = Unit_none;
    int               best_score = 0;
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type_id) {
        const Unit_type& type = m_tiles.get_unit_type(type_id);
        const int        attack = type.attack[Battle_type::bit_ground];
        if (!can_be_produced(type) || (type.tech_level > technology) || (type.cargo_space > 0) || (attack <= 0)) {
            continue;
        }
        if ((goal == Production_goal::capture) && !is_bot_capturer(type, m_settings.gun_use)) {
            continue;
        }
        bool can_leave = false;
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            can_leave = can_leave || can_enter_terrain(type, state.map.neighbor(city.location, direction));
        }
        // What the attack against a city has left over the defense of the enemies known, per time of production
        int defense_sum = 0;
        for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
            defense_sum += m_tiles.get_unit_type(entry.second.type).defense[get_battle_index(type)];
        }
        const int defense = m_enemies.get_notes().empty() ? 0 : (defense_sum / static_cast<int>(m_enemies.get_notes().size()));
        const int score   = (((attack * std::max(type.city_attack_modifier, 10)) / 10) - defense) * 1000 / type.production_time;
        if (can_leave && (score > best_score)) {
            best       = type_id;
            best_score = score;
        }
    }
    return best;
}

auto Bot::choose_by_need(const Unit& city) -> unit_t
{
    const Game_state& state = m_known.get_state();
    const bool has_defender = std::any_of(
        state.units.begin(),
        state.units.end(),
        [this, &city](const Unit& unit) -> bool {
            return (unit.player == m_player) && (unit.location == city.location) && (unit.carrier == no_unit_id) &&
                is_city_defender(m_tiles.get_unit_type(unit.type));
        }
    );
    unit_t wanted = Unit_none;
    if (!has_defender && (has_enemy_within(city.location, m_settings.threat_distance) || is_landing_expected(city))) {
        wanted = m_production.choose(state, m_player, city, m_enemies, m_regions, Production_need::defender);
    }
    if (wanted == Unit_none) {
        wanted = choose_air_base(city);
    }
    if (wanted == Unit_none) {
        wanted = choose_overseas(city);
        if (!can_be_produced_at(m_tiles, state.map, m_tiles.get_unit_type(wanted), city.location)) {
            wanted = Unit_none; // such as land units of a city that only ships leave
        }
    }
    if (wanted == Unit_none) {
        // Those that other cities are building count too
        const std::ptrdiff_t capturer_count = std::count_if(
            state.units.begin(),
            state.units.end(),
            [this, &city](const Unit& unit) -> bool {
                const unit_t type = is_city(m_tiles, unit) ? unit.production : unit.type;
                return (unit.player == m_player) && (unit.id != city.id) && is_bot_capturer(m_tiles.get_unit_type(type), m_settings.gun_use);
            }
        );
        const Production_need need = needs_capturer(city, capturer_count) ? Production_need::capturer : Production_need::counter;
        const unit_t          builder = (need == Production_need::counter) ? choose_builder(city) : Unit_none;
        if (builder != Unit_none) {
            return builder;
        }
        const bool is_at_limit = (m_settings.disband == Disband_policy::at_unit_limit) && (count_free_places() <= 0);
        wanted = m_production.choose(
            state, m_player, city, m_enemies, m_regions, need, is_at_limit ? Production_measure::per_unit : Production_measure::per_production_time
        );
    }
    return wanted;
}

auto Bot::next_production() -> std::optional<Game_command>
{
    const Game_state& state = m_known.get_state();
    for (const Unit& city : state.units) {
        if ((city.player != m_player) || !is_city(m_tiles, city) || !m_produced_cities.insert(city.id).second) {
            continue;
        }
        const int capturer_count = static_cast<int>(
            std::count_if(
                state.units.begin(),
                state.units.end(),
                [this](const Unit& unit) -> bool { return (unit.player == m_player) && is_bot_capturer(m_tiles.get_unit_type(unit.type), m_settings.gun_use); }
            )
        );
        unit_t wanted = Unit_none;
        if (m_settings.production == Production_policy::counters) {
            wanted = (m_settings.demands == Demand_policy::by_plan) ? choose_by_plan(city) : choose_by_need(city);
        }
        const bool keeps = (m_settings.production == Production_policy::counters) && (m_settings.product_change == Product_change_policy::clearly_better) && (city.production != Unit_none);
        if ((wanted == Unit_none) && keeps) {
            continue; // no type scores, so what it makes is as good as any
        }
        if ((wanted == Unit_none) && (count_capture_targets() > capturer_count)) {
            wanted = choose_production(city, Production_goal::capture);
        }
        if (wanted == Unit_none) {
            wanted = choose_production(city, Production_goal::any);
        }
        if ((wanted == Unit_none) || (wanted == city.production)) {
            continue;
        }
        const Set_production_command command{.city = city.id, .type = wanted};
        if (m_known.check(m_tiles, command) == Command_result::ok) {
            return command;
        }
    }
    return std::nullopt;
}

auto Bot::decide(const Unit& unit) -> std::optional<Game_command>
{
    const Game_state& state       = m_known.get_state();
    const Unit_type&  type        = m_tiles.get_unit_type(unit.type);
    if (is_capturer(type) && is_capture_target(unit.location)) {
        return Capture_command{.unit = unit.id, .name = {}};
    }
    if (!can_act(m_tiles, state, unit)) {
        return std::nullopt;
    }
    // A unit with a fuel tank turns back while the fuel still covers the way
    if ((type.fuel > 0) && !has_own_city(m_tiles, state, m_player, unit.location) && must_turn_back(unit, unit.location, unit.fuel - 1)) {
        return step_home(unit);
    }
    bool is_decided = false;
    const std::optional<Game_command> escort_step = decide_escort(unit, is_decided);
    if (is_decided) {
        return escort_step;
    }
    const std::optional<Tile_coordinate> carrier_to_join = find_carrier_to_join(unit);
    if (carrier_to_join.has_value()) {
        return step_along(unit, carrier_to_join.value());
    }
    if (is_air_base(type)) {
        const std::optional<Game_command> station_step = decide_air_base(unit, is_decided);
        if (is_decided) {
            return station_step;
        }
    }
    const std::optional<Game_command> port_step = decide_at_port(unit, is_decided);
    if (is_decided) {
        return port_step;
    }
    if (m_settings.attack == Attack_policy::oracle) {
        return decide_by_value(unit, type);
    }
    if (is_bot_capturer(type, m_settings.gun_use)) {
        const std::optional<Move_command> capture_step = plan_goal_step(unit, Goal_kind::capture, Goal_kind::capture);
        if (capture_step.has_value()) {
            return capture_step;
        }
    }
    const std::optional<Move_command> attack = attack_nearest(unit, type);
    if (attack.has_value()) {
        return attack;
    }
    const std::optional<Move_command> step = plan_goal_step(unit, Goal_kind::enemy, Goal_kind::patrol);
    if (step.has_value()) {
        return step;
    }
    if ((type.fuel > 0) && !has_own_city(m_tiles, state, m_player, unit.location)) {
        return step_home(unit);
    }
    return std::nullopt;
}

auto Bot::find_home(const Unit& unit) const -> std::optional<Tile_coordinate>
{
    const Game_state&              state = m_known.get_state();
    std::optional<Tile_coordinate> best;
    int                            best_distance = std::numeric_limits<int>::max();
    for (const Unit& city : state.units) {
        const int distance = state.map.distance(unit.location, city.location);
        if ((city.player == m_player) && is_city(m_tiles, city) && (distance < best_distance)) {
            best          = city.location;
            best_distance = distance;
        }
    }
    return best;
}

auto Bot::find_way_home(const Unit& unit) -> bool
{
    if (m_settings.home == Home_policy::by_way) {
        return m_routes.find_path_home(m_path);
    }
    const std::optional<Tile_coordinate> home = find_home(unit);
    if (!home.has_value() || (home.value() == unit.location) || !m_routes.get_weight(home.value()).has_value()) {
        return false;
    }
    m_routes.get_path(home.value(), m_path);
    return true;
}

auto Bot::must_turn_back(const Unit& unit, const Tile_coordinate position, const int fuel) -> bool
{
    if (m_settings.home == Home_policy::by_way) {
        // A unit that can not get home any more does something else with the fuel it has
        const std::optional<Way_back> way_back     = m_routes.find_way_back(position);
        const std::optional<Way_back> way_back_now = m_routes.find_way_back(unit.location);
        const bool                    can_return   = way_back_now.has_value() && (way_back_now.value().steps <= unit.fuel);
        return can_return && (!way_back.has_value() || (fuel < (way_back.value().steps + fuel_margin)));
    }
    const std::optional<Tile_coordinate> home = find_home(unit);
    return home.has_value() && (fuel < (m_known.get_state().map.distance(position, home.value()) + fuel_margin));
}

auto Bot::step_home(const Unit& unit) -> std::optional<Move_command>
{
    if (!find_way_home(unit) || is_step_refused(unit, m_path.front())) {
        return std::nullopt;
    }
    return Move_command{.unit = unit.id, .target = m_path.front()};
}

auto Bot::is_step_refused(const Unit& unit, const Tile_coordinate position) const -> bool
{
    return (m_settings.path_mode == Path_mode::avoid_terrain_damage) && is_deadly_step(m_tiles, m_known.get_state(), unit, position);
}

auto Bot::step_along(const Unit& unit, const Tile_coordinate target) -> std::optional<Move_command>
{
    const Game_state& state = m_known.get_state();
    if ((target == unit.location) || has_enemy_at(target) || !m_routes.get_weight(target).has_value()) {
        return std::nullopt;
    }
    m_routes.get_path(target, m_path);
    const Tile_coordinate next = m_path.front();
    if ((m_tiles.get_unit_type(unit.type).fuel > 0) && !has_own_city(m_tiles, state, m_player, next) && must_turn_back(unit, next, unit.fuel - 1)) {
        return step_home(unit);
    }
    if (is_step_refused(unit, next)) {
        return std::nullopt;
    }
    return Move_command{.unit = unit.id, .target = next};
}

auto Bot::attack_nearest(const Unit& unit, const Unit_type& type) -> std::optional<Move_command>
{
    const Game_state& state = m_known.get_state();
    const Unit*       enemy = nullptr;
    int               enemy_distance = std::numeric_limits<int>::max();
    for (const Unit& other : state.units) {
        const int distance = state.map.distance(unit.location, other.location);
        if ((other.player != m_player) && (type.attack[get_battle_index(m_tiles.get_unit_type(other.type))] > 0) && (distance < enemy_distance)) {
            enemy          = &other;
            enemy_distance = distance;
        }
    }
    if (enemy == nullptr) {
        return std::nullopt;
    }
    if (enemy_distance <= 1) {
        return Move_command{.unit = unit.id, .target = enemy->location};
    }
    return step_next_to(unit, enemy->location);
}

// The nearest hex first
auto Bot::step_next_to(const Unit& unit, const Tile_coordinate enemy_location) -> std::optional<Move_command>
{
    const Game_state& state = m_known.get_state();
    const Unit_type&  type  = m_tiles.get_unit_type(unit.type);
    m_candidates.clear();
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate next_to_enemy = state.map.neighbor(enemy_location, direction);
        if (can_enter_terrain(type, next_to_enemy) && !has_enemy_at(next_to_enemy)) {
            m_candidates.push_back(next_to_enemy);
        }
    }
    sort_by_way(unit);
    const std::size_t try_count = std::min<std::size_t>(m_candidates.size(), 2);
    for (std::size_t i = 0; i < try_count; ++i) {
        const std::optional<Move_command> step = step_along(unit, m_candidates[i]);
        if (step.has_value()) {
            return step;
        }
    }
    return std::nullopt;
}

auto Bot::is_blacklisted(const unit_id_t unit, const Tile_coordinate target) -> bool
{
    const std::map<std::pair<unit_id_t, Tile_coordinate>, int>::iterator i = m_blacklist.find(std::pair<unit_id_t, Tile_coordinate>{unit, target});
    if (i == m_blacklist.end()) {
        return false;
    }
    if ((m_turn - i->second) >= blacklist_turn_count) {
        m_blacklist.erase(i);
        return false;
    }
    return true;
}

auto Bot::is_claimed(const unit_id_t unit, const Goal_kind kind, const Tile_coordinate target) const -> bool
{
    const Game_state& state     = m_known.get_state();
    const Unit* const self      = state.find_unit(unit);
    const bool        can_take  = (kind == Goal_kind::capture) && (m_settings.claims == Claim_policy::nearest) && (self != nullptr);
    for (const std::pair<const unit_id_t, Goal>& entry : m_goals) {
        if ((entry.first == unit) || (entry.second.kind != kind) || (entry.second.target != target)) {
            continue;
        }
        const Unit* const other = can_take ? state.find_unit(entry.first) : nullptr;
        if (can_take && ((other == nullptr) || (state.map.distance(self->location, target) < state.map.distance(other->location, target)))) {
            continue;
        }
        return true;
    }
    return false;
}

void Bot::gather(const Unit& unit, const Goal_kind kind, std::vector<Tile_coordinate>& out_hexes)
{
    scan_map();
    const Game_state& state = m_known.get_state();
    const Unit_type&  type  = m_tiles.get_unit_type(unit.type);
    out_hexes.clear();
    const auto add = [&](const Tile_coordinate position) -> void {
        // Without the regions the units of Attack_policy::nearest find out by searching a way
        const bool can_connect = (m_settings.attack == Attack_policy::nearest) ||
            m_regions.can_connect(state, m_player, type.move_type_bits, unit.location, position);
        const bool is_candidate = (position != unit.location) && can_enter_terrain(type, position) && can_connect && !is_blacklisted(unit.id, position);
        if (is_candidate && ((m_settings.target == Target_policy::by_distance) || m_routes.get_weight(position).has_value())) {
            out_hexes.push_back(position);
        }
    };
    switch (kind) {
        case Goal_kind::capture: {
            for (const Tile_coordinate position : m_city_hexes) {
                if (is_capture_target(position)) {
                    add(position);
                }
            }
            break;
        }
        case Goal_kind::enemy: {
            for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
                if (!has_enemy_at(entry.second.location)) {
                    add(entry.second.location);
                }
            }
            break;
        }
        case Goal_kind::explore: {
            for (const Tile_coordinate position : m_frontier) {
                add(position);
            }
            break;
        }
        case Goal_kind::patrol: {
            for (const Tile_coordinate position : m_city_hexes) {
                if (!has_own_city(m_tiles, state, m_player, position)) {
                    add(position);
                }
            }
            break;
        }
    }
    if ((kind == Goal_kind::capture) || (kind == Goal_kind::explore)) {
        out_hexes.erase(
            std::remove_if(
                out_hexes.begin(),
                out_hexes.end(),
                [this, &unit, kind](const Tile_coordinate position) -> bool { return is_claimed(unit.id, kind, position); }
            ),
            out_hexes.end()
        );
    }
}

void Bot::sort_by_way(const Unit& unit)
{
    const Map& map = m_known.get_state().map;
    m_ways.clear();
    for (const Tile_coordinate position : m_candidates) {
        const uint64_t way = (m_settings.target == Target_policy::by_way)
            ? m_routes.get_weight(position).value_or(std::numeric_limits<uint64_t>::max())
            : static_cast<uint64_t>(map.distance(unit.location, position));
        m_ways.emplace_back(way, position);
    }
    std::stable_sort(
        m_ways.begin(), m_ways.end(),
        [](const std::pair<uint64_t, Tile_coordinate>& lhs, const std::pair<uint64_t, Tile_coordinate>& rhs) -> bool { return lhs.first < rhs.first; }
    );
    for (std::size_t i = 0; i < m_ways.size(); ++i) {
        m_candidates[i] = m_ways[i].second;
    }
}

auto Bot::pick(const Unit& unit, const Goal_kind kind) -> Tile_coordinate
{
    if (kind == Goal_kind::patrol) {
        return m_candidates[static_cast<std::size_t>(m_random.uniform(static_cast<int>(m_candidates.size())))];
    }
    sort_by_way(unit);
    if (kind == Goal_kind::capture) {
        return m_candidates.front();
    }
    const bool has_tank = (m_settings.crossing != Crossing_policy::never) && (m_tiles.get_unit_type(unit.type).fuel > 0);
    if ((kind == Goal_kind::explore) && (has_tank || (m_settings.exploring == Explore_policy::outward))) {
        return pick_unknown_sea(unit);
    }
    const int count = std::min(nearest_goal_count, static_cast<int>(m_candidates.size()));
    return m_candidates[static_cast<std::size_t>(m_random.uniform(count))];
}

auto Bot::is_goal_valid(const Unit& unit, const Goal& goal) const -> bool
{
    if ((goal.target == unit.location) || m_blacklist.contains(std::pair<unit_id_t, Tile_coordinate>{unit.id, goal.target})) {
        return false;
    }
    switch (goal.kind) {
        case Goal_kind::capture: return is_capture_target(goal.target) && !has_enemy_at(goal.target);
        case Goal_kind::enemy: {
            return std::any_of(
                m_enemies.get_notes().begin(),
                m_enemies.get_notes().end(),
                [&goal](const std::pair<const unit_id_t, Enemy_note>& entry) -> bool { return entry.second.location == goal.target; }
            );
        }
        case Goal_kind::explore: return is_frontier(goal.target);
        case Goal_kind::patrol:  return !has_own_city(m_tiles, m_known.get_state(), m_player, goal.target);
    }
    return false;
}

auto Bot::get_goal(const Unit& unit, const Goal_kind first, const Goal_kind last) -> std::optional<Goal>
{
    const std::map<unit_id_t, Goal>::iterator existing = m_goals.find(unit.id);
    const bool        has_goal = (existing != m_goals.end()) && (existing->second.kind >= first) && (existing->second.kind <= last);
    if (has_goal && (existing->second.serial == m_serial) && is_goal_valid(unit, existing->second)) {
        return existing->second;
    }
    for (const Goal_kind kind : {Goal_kind::capture, Goal_kind::enemy, Goal_kind::explore, Goal_kind::patrol}) {
        if ((kind < first) || (kind > last)) {
            continue;
        }
        gather(unit, kind, m_candidates);
        if (m_candidates.empty()) {
            continue;
        }
        // An earlier goal of the kind stays, so that the unit does not change its mind in each turn
        if (has_goal && (existing->second.kind == kind) && is_goal_valid(unit, existing->second) && (kind != Goal_kind::capture)) {
            existing->second.serial = m_serial;
            return existing->second;
        }
        const Goal goal{.kind = kind, .target = pick(unit, kind), .serial = m_serial};
        if ((kind == Goal_kind::capture) && (m_settings.claims == Claim_policy::nearest)) {
            // Whoever went there is farther away and looks for another city
            std::erase_if(
                m_goals,
                [&unit, &goal](const std::pair<const unit_id_t, Goal>& entry) -> bool {
                    return (entry.first != unit.id) && (entry.second.kind == Goal_kind::capture) && (entry.second.target == goal.target);
                }
            );
        }
        m_goals.insert_or_assign(unit.id, goal);
        return goal;
    }
    if (has_goal) {
        m_goals.erase(unit.id);
    }
    return std::nullopt;
}

void Bot::prune_goals()
{
    m_goal_serial = m_serial;
    if (m_settings.goals != Goal_policy::pursued) {
        return;
    }
    const Game_state& state = m_known.get_state();
    std::erase_if(
        m_goals,
        [this, &state](const std::pair<const unit_id_t, Goal>& entry) -> bool {
            const Unit* const unit = state.find_unit(entry.first);
            return (unit == nullptr) || (unit->player != m_player) || (entry.second.serial < (m_serial - 1));
        }
    );
}

void Bot::forget_goal(const Unit& unit, const Tile_coordinate target)
{
    m_goals.erase(unit.id);
    m_blacklist.insert_or_assign(std::pair<unit_id_t, Tile_coordinate>{unit.id, target}, m_turn);
}

auto Bot::plan_goal_step(const Unit& unit, const Goal_kind first, const Goal_kind last) -> std::optional<Move_command>
{
    for (int attempt = 0; attempt < goal_attempt_count; ++attempt) {
        const std::optional<Goal> goal = get_goal(unit, first, last);
        if (!goal.has_value()) {
            return std::nullopt;
        }
        const std::optional<Move_command> step = step_along(unit, goal->target);
        if (step.has_value()) {
            return step;
        }
        forget_goal(unit, goal->target);
    }
    return std::nullopt;
}

} // namespace power_deluxe

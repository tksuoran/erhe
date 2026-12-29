#include "bot.hpp"

#include "cargo.hpp"
#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace power_deluxe {

namespace {

constexpr int      port_distance        = 2;  // from which a unit is at the port
constexpr int      closed_turns         = 10; // until a target with a closed way is looked at again
constexpr int      order_turns          = 25; // after which a carrier that was not made is ordered again
constexpr int      least_invaders       = 8;
constexpr int      full_group           = 10; // to an own city on land with enemies, and fewer after a while
constexpr int      least_group          = 4;
constexpr int      colonist_count       = 3;
constexpr int      ready_turns          = 5;  // after which fewer units go
constexpr int      largest_group        = 14; // units with one carrier
constexpr int      aboard_turns         = 6;  // for which units without an open target wait in their carrier
constexpr int      targets_per_option   = 3;
constexpr int      carriers_per_question = 2; // of ships and of aircraft
constexpr int      last_question_count  = 2;  // at the end of a turn, where each takes time
constexpr int      launches_per_turn    = 4;
constexpr int      longest_crossing     = 30; // turns
constexpr int      cargo_per_transport  = 12;
constexpr int      cities_per_transport = 5;
constexpr int      most_transports      = 10;
constexpr int      least_detour         = 8;  // hexes that another port has to be nearer
constexpr int      crowded_places       = 10;
constexpr double   least_land_share     = 0.65; // of the units while enemies are over water
constexpr int      scout_count          = 2;
constexpr int      landing_distance     = 12; // of an enemy transport that a city prepares for
constexpr int      landing_turns        = 3;
constexpr int      threat_radius        = 5;
constexpr int      threat_turns         = 10;
constexpr double   source_ratio         = 3.0; // that many times the enemies on the same land stay there
constexpr double   force_ratio          = 1.5; // that many times the enemies around the target
constexpr int      inland_distance      = 6;  // that a city without a shore counts as farther
constexpr int      port_hysteresis      = 6;
constexpr int      most_explorers       = 4;   // on one land
constexpr int      hexes_per_explorer   = 8;   // beside unknown ones
constexpr int      gathering_distance   = 10;  // from the port, for units that go together
constexpr double   carrier_priority     = 90.0; // of the demands of the production plan
constexpr double   scout_priority       = 60.0;
constexpr double   colonist_priority    = 55.0;
constexpr double   invader_priority     = 50.0;
constexpr uint32_t land_types           = (1u << Movement_type::bit_light_ground) | (1u << Movement_type::bit_heavy_ground);

[[nodiscard]] auto contains(const std::vector<unit_id_t>& units, const unit_id_t unit) -> bool
{
    return std::find(units.begin(), units.end(), unit) != units.end();
}

}

auto Bot::is_transport(const Unit_type& type) const -> bool
{
    return (type.cargo_space > 0) && ((type.cargo_types & land_types) != 0u);
}

auto Bot::is_kept_transport(const Unit_type& type) const -> bool
{
    return (m_settings.crossing != Crossing_policy::never) && is_transport(type);
}

auto Bot::is_assigned(const unit_id_t unit) const -> bool
{
    return std::any_of(
        m_crossings.expeditions.begin(), m_crossings.expeditions.end(),
        [unit](const Expedition& expedition) -> bool { return (expedition.carrier == unit) || contains(expedition.units, unit); }
    );
}

auto Bot::is_free_cargo(const unit_id_t id, const unit_id_t carrier) const -> bool
{
    const Unit* const unit = m_known.get_state().find_unit(id);
    return (unit != nullptr) && (unit->player == m_player) && !is_city(m_tiles, *unit) && (unit->carrier == carrier) && !is_assigned(id);
}

auto Bot::count_transports(const Transport_kind kind) const -> int
{
    const std::vector<Unit>& units = m_known.get_state().units;
    return static_cast<int>(
        std::count_if(
            units.begin(), units.end(),
            [this, kind](const Unit& unit) -> bool {
                const Unit_type& type = m_tiles.get_unit_type(unit.type);
                return (unit.player == m_player) && is_transport(type) && ((kind == Transport_kind::any) || ((kind == Transport_kind::aircraft) == is_aircraft(type)));
            }
        )
    );
}

auto Bot::count_wanted_transports() const -> int
{
    const std::vector<Unit>& units      = m_known.get_state().units;
    const int                city_count = static_cast<int>(std::count_if(units.begin(), units.end(), [this](const Unit& unit) -> bool { return (unit.player == m_player) && is_city(m_tiles, unit); }));
    return std::min({1 + (city_count / cities_per_transport), 1 + (static_cast<int>(m_crossings.cargo.size()) / cargo_per_transport), most_transports});
}

auto Bot::get_enemy_worth(const Land_region& region) const -> double
{
    return region.enemy_worth + (static_cast<double>(region.enemy_cities.size()) * m_settings.city_worth);
}

auto Bot::is_source(const Land_region& region) const -> bool
{
    const double enemy_worth = get_enemy_worth(region);
    return !region.own_cities.empty() && (static_cast<int>(region.free_cities.size()) <= region.unit_count) && ((enemy_worth == 0.0) || (region.own_worth > (source_ratio * enemy_worth)));
}

auto Bot::is_sink(const Land_region& region) const -> bool
{
    return !region.free_cities.empty() || !region.enemy_cities.empty() || (!region.own_cities.empty() && (region.enemy_worth > 0.0)) || (static_cast<int>(region.unexplored.size()) >= hexes_per_explorer);
}

// Units for the free cities, and to find more of them
auto Bot::count_capturers_wanted(const Land_region& region) const -> int
{
    return static_cast<int>(region.free_cities.size()) + std::min(most_explorers, static_cast<int>(region.unexplored.size()) / hexes_per_explorer);
}

auto Bot::is_port(const Tile_coordinate city) const -> bool
{
    const Game_state& state = m_known.get_state();
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate neighbor = state.map.neighbor(city, direction);
        const uint32_t        mask     = get_terrain_type_at(m_tiles, state.map, neighbor).move_type_allow_mask;
        if (state.known_terrain[static_cast<std::size_t>(m_player)].is_known(neighbor) && ((mask & (1u << Movement_type::bit_light_sea)) != 0u) && !is_city_terrain(m_tiles, state.map, neighbor)) {
            return true;
        }
    }
    return false;
}

auto Bot::is_colony(const std::size_t region) const -> bool
{
    const std::vector<Land_region>& regions = m_crossings.land.get_regions();
    for (std::size_t other = 0; other < regions.size(); ++other) {
        if (!regions[other].own_cities.empty() && m_crossings.land.is_overseas(other, region) && (regions[other].own_cities.size() > regions[region].own_cities.size())) {
            return true;
        }
    }
    return false;
}

auto Bot::find_port(const std::size_t source) const -> std::optional<Tile_coordinate>
{
    for (const Tile_coordinate port : m_crossings.ports) {
        if (m_crossings.land.find(port) == source) {
            return port;
        }
    }
    return std::nullopt;
}

auto Bot::get_threat_at(const Tile_coordinate target) const -> double
{
    const Map& map   = m_known.get_state().map;
    double     worth = 0.0;
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const Enemy_note& note = entry.second;
        const Unit_type&  type = m_tiles.get_unit_type(note.type);
        if ((type.city_size == 0) && ((m_turn - note.turn) <= threat_turns) && (map.distance(target, note.location) <= threat_radius)) {
            worth += static_cast<double>(type.production_time);
        }
    }
    return worth;
}

auto Bot::get_unit_worth(const std::vector<unit_id_t>& units) const -> double
{
    double worth = 0.0;
    for (const unit_id_t id : units) {
        const Unit* const unit = m_known.get_state().find_unit(id);
        worth += (unit != nullptr) ? static_cast<double>(m_tiles.get_unit_type(unit->type).production_time) : 0.0;
    }
    return worth;
}

// A port for each land with more units than it needs, the nearest one to a land that needs some
void Bot::find_ports()
{
    const Map&                         map       = m_known.get_state().map;
    const std::vector<Land_region>&    regions   = m_crossings.land.get_regions();
    const std::vector<Tile_coordinate> old_ports = m_crossings.ports;
    m_crossings.ports.clear();
    for (std::size_t source = 0; source < regions.size(); ++source) {
        if (!is_source(regions[source])) {
            continue;
        }
        std::optional<Tile_coordinate> best;
        int                            best_distance = std::numeric_limits<int>::max();
        for (const Tile_coordinate city : regions[source].own_cities) {
            const int  inland   = is_port(city) ? 0 : inland_distance;
            const bool is_old   = std::find(old_ports.begin(), old_ports.end(), city) != old_ports.end();
            int        distance = std::numeric_limits<int>::max();
            for (std::size_t sink = 0; sink < regions.size(); ++sink) {
                if ((sink == source) || !is_sink(regions[sink]) || !m_crossings.land.is_overseas(source, sink)) {
                    continue;
                }
                for (const std::vector<Tile_coordinate>* const cities : {&regions[sink].free_cities, &regions[sink].enemy_cities, &regions[sink].own_cities, &regions[sink].unexplored}) {
                    for (const Tile_coordinate target : *cities) {
                        distance = std::min(distance, map.distance(city, target) + inland - (is_old ? port_hysteresis : 0));
                    }
                }
            }
            if (distance < best_distance) {
                best          = city;
                best_distance = distance;
            }
        }
        if (best.has_value()) {
            m_crossings.ports.push_back(best.value());
        }
    }
}

void Bot::collect_cargo()
{
    m_crossings.cargo.clear();
    for (const Unit& unit : m_known.get_state().units) {
        const Unit_type& type = m_tiles.get_unit_type(unit.type);
        if (
            (unit.player != m_player) || (unit.carrier != no_unit_id) || (type.battle_type != Battle_type::bit_ground) || (type.city_size > 0) ||
            (unit.building != Building::none) || is_assigned(unit.id) || is_needed_in_city(unit) || (find_siege(unit.id) != nullptr) ||
            m_scouts.contains(unit.id)
        ) {
            continue;
        }
        const std::optional<std::size_t>     region = m_crossings.land.find(unit.location);
        const std::optional<Tile_coordinate> port   = region.has_value() ? find_port(region.value()) : std::nullopt;
        if (!port.has_value() || !m_regions.can_connect(m_known.get_state(), m_player, type.move_type_bits, unit.location, port.value())) {
            continue;
        }
        m_crossings.cargo.push_back(unit.id);
    }

    // The nearest unit stays for each city that is still free, and others look for more of them
    const Game_state& state = m_known.get_state();
    for (const Tile_coordinate port : m_crossings.ports) {
        const std::size_t  index  = m_crossings.land.find(port).value();
        const Land_region& region = m_crossings.land.get_regions()[index];
        const auto         keep_nearest = [this, &state, index](const Tile_coordinate position) -> double {
            std::vector<unit_id_t>::iterator best          = m_crossings.cargo.end();
            int                              best_distance = std::numeric_limits<int>::max();
            for (std::vector<unit_id_t>::iterator i = m_crossings.cargo.begin(); i != m_crossings.cargo.end(); ++i) {
                const Unit& unit     = *state.find_unit(*i);
                const int   distance = state.map.distance(unit.location, position);
                if ((distance < best_distance) && (m_crossings.land.find(unit.location) == index) && m_regions.can_connect(state, m_player, m_tiles.get_unit_type(unit.type).move_type_bits, unit.location, position)) {
                    best          = i;
                    best_distance = distance;
                }
            }
            if (best == m_crossings.cargo.end()) {
                return 0.0;
            }
            const double worth = static_cast<double>(m_tiles.get_unit_type(state.find_unit(*best)->type).production_time);
            m_crossings.cargo.erase(best);
            return worth;
        };
        for (const Tile_coordinate city : region.free_cities) {
            static_cast<void>(keep_nearest(city));
        }
        const int explorer_count = count_capturers_wanted(region) - static_cast<int>(region.free_cities.size());
        double    kept_worth     = 0.0;
        for (std::size_t i = 0; !region.enemy_places.empty() && (kept_worth < (source_ratio * get_enemy_worth(region))); ++i) { // who fights here
            const std::size_t count = m_crossings.cargo.size();
            kept_worth += keep_nearest(region.enemy_places[i % region.enemy_places.size()]);
            if (m_crossings.cargo.size() == count) {
                break;
            }
        }
        for (int i = 0; i < explorer_count; ++i) {
            static_cast<void>(keep_nearest(region.unexplored[(static_cast<std::size_t>(i) * region.unexplored.size()) / static_cast<std::size_t>(explorer_count)]));
        }
    }
}

void Bot::update_order()
{
    std::optional<Carrier_order>& order = m_crossings.order;
    if (!order.has_value()) {
        return;
    }
    const Unit* const city = find_city_unit(m_tiles, m_known.get_state(), order->city);
    if ((city == nullptr) || (city->player != m_player) || (count_transports(Transport_kind::any) > order->carrier_count) || ((m_serial - order->serial) > order_turns)) {
        order.reset();
    }
}

void Bot::start_crossings()
{
    m_crossings.serial        = m_serial;
    m_crossings.start_command = m_command_count;
    m_crossings.launch_count  = 0;
    m_crossings.is_crowded    = count_free_places() <= crowded_places;
    m_crossings.has_retried   = false;
    m_crossings.pending       = nullptr;
    m_crossings.land_counters.clear();
    m_crossings.land.update(m_known.get_state(), m_player, m_enemies, m_regions);
    const auto is_old = [this](const std::pair<const std::pair<Tile_coordinate, Tile_coordinate>, int>& entry) -> bool { return (m_serial - entry.second) > closed_turns; };
    std::erase_if(m_crossings.closed_targets, is_old);
    std::erase_if(m_crossings.closed_orders,  is_old);
    for (Expedition& expedition : m_crossings.expeditions) {
        expedition.is_waiting = false;
        m_done_units.insert(expedition.carrier);
        m_done_units.insert(expedition.units.begin(), expedition.units.end());
    }
    update_order();
    find_ports();
    collect_cargo();
    if (!has_crossing_question()) {
        collect_options();
    }
}

auto Bot::has_crossing_question() const -> bool
{
    return (m_crossings.option < m_crossings.options.size()) || m_crossings.has_order_question;
}

// Units of one land for one that needs some
void Bot::add_sink_options(const std::size_t source, const Tile_coordinate port, const std::size_t sink, const std::vector<unit_id_t>& units)
{
    const Map&         map    = m_known.get_state().map;
    const Land_region& region = m_crossings.land.get_regions()[sink];
    if ((sink == source) || !is_sink(region) || !m_crossings.land.is_overseas(source, sink)) {
        return;
    }
    int underway = 0;
    for (const Expedition& expedition : m_crossings.expeditions) {
        underway += (m_crossings.land.find(expedition.target) == sink) ? static_cast<int>(expedition.units.size()) : 0;
    }
    const auto add = [&](const Crossing_goal goal, std::vector<Tile_coordinate> targets, const int count) -> void {
        std::erase_if(targets, [this, port](const Tile_coordinate target) -> bool { return m_crossings.closed_targets.contains({port, target}); });
        if (targets.empty()) {
            return;
        }
        std::stable_sort(
            targets.begin(), targets.end(),
            [&map, port](const Tile_coordinate lhs, const Tile_coordinate rhs) -> bool { return map.distance(port, lhs) < map.distance(port, rhs); }
        );
        targets.resize(std::min<std::size_t>(targets.size(), targets_per_option));
        Crossing_option option{.start = port, .goal = goal, .targets = targets, .units = units, .score = (static_cast<int>(goal) * 1000) + map.distance(port, targets.front())};
        option.wanted_count = count;
        option.units.resize(std::min(option.units.size(), static_cast<std::size_t>(count)));
        m_crossings.options.push_back(option);
    };

    const auto add_open_land = [this, &region](std::vector<Tile_coordinate>& out_targets) -> void {
        for (const Tile_coordinate position : region.unexplored) {
            const bool is_open_land = (get_terrain_type_at(m_tiles, m_known.get_state().map, position).move_type_allow_mask & (1u << Movement_type::bit_heavy_ground)) != 0u;
            if (is_open_land && (get_threat_at(position) == 0.0)) {
                out_targets.push_back(position);
            }
        }
    };
    const int  demand        = count_capturers_wanted(region) - region.unit_count - underway;
    const bool is_plenty     = units.size() >= (2 * full_group);
    const bool is_enemy_land = region.has_enemies && region.own_cities.empty();
    if (is_enemy_land && (static_cast<int>(units.size()) >= least_invaders)) {
        std::vector<Tile_coordinate> places = region.enemy_cities;
        places.insert(places.end(), region.free_cities.begin(), region.free_cities.end());
        if (places.size() < targets_per_option) { // most of it is still unknown
            add_open_land(places);
        }
        add(Crossing_goal::invade, places, std::numeric_limits<int>::max());
        return;
    }

    std::vector<Tile_coordinate> targets;
    for (const Tile_coordinate city : region.free_cities) {
        if (get_threat_at(city) == 0.0) {
            targets.push_back(city);
        }
    }
    if (targets.empty() && region.enemy_cities.empty()) { // units on foot find the cities
        add_open_land(targets);
    }
    if ((demand > 0) && !targets.empty()) {
        add(Crossing_goal::colonize, targets, is_plenty ? full_group : std::min(demand, largest_group));
    }
    const bool has_enemies = !region.enemy_cities.empty() || (region.enemy_worth > 0.0);
    if (!has_enemies || region.own_cities.empty()) {
        return;
    }
    const std::vector<Tile_coordinate>& places = region.enemy_cities.empty() ? region.free_cities : region.enemy_cities;
    // The own city that is nearest to the enemies
    targets = region.own_cities;
    if (!places.empty()) {
        const auto get_distance = [&map, &places](const Tile_coordinate city) -> int {
            int distance = std::numeric_limits<int>::max();
            for (const Tile_coordinate place : places) {
                distance = std::min(distance, map.distance(city, place));
            }
            return distance;
        };
        std::stable_sort(targets.begin(), targets.end(), [&get_distance](const Tile_coordinate lhs, const Tile_coordinate rhs) -> bool { return get_distance(lhs) < get_distance(rhs); });
        targets.resize(std::min<std::size_t>(targets.size(), targets_per_option));
    }
    add(Crossing_goal::reinforce, targets, std::numeric_limits<int>::max());
}

void Bot::collect_options()
{
    const Game_state&               state   = m_known.get_state();
    const std::vector<Land_region>& regions = m_crossings.land.get_regions();
    m_crossings.options.clear();
    m_crossings.option = 0;
    m_crossings.target = 0;
    m_crossings.best.reset();
    m_crossings.has_order_question = false;

    for (std::size_t source = 0; source < regions.size(); ++source) {
        const std::optional<Tile_coordinate> port = find_port(source);
        if (!port.has_value()) {
            continue;
        }
        std::vector<unit_id_t> units;
        for (const unit_id_t id : m_crossings.cargo) {
            const Unit* const unit = state.find_unit(id);
            if ((unit != nullptr) && (m_crossings.land.find(unit->location) == source) && !is_assigned(id) && (state.map.distance(unit->location, port.value()) <= gathering_distance)) {
                units.push_back(id);
            }
        }
        std::stable_sort(
            units.begin(), units.end(),
            [&state, &port](const unit_id_t lhs, const unit_id_t rhs) -> bool {
                return state.map.distance(state.find_unit(lhs)->location, port.value()) < state.map.distance(state.find_unit(rhs)->location, port.value());
            }
        );
        if (units.empty()) {
            m_crossings.ready_serials.erase(port.value());
        } else {
            m_crossings.ready_serials.emplace(port.value(), m_serial);
        }
        const std::size_t option_count = m_crossings.options.size();
        for (std::size_t sink = 0; sink < regions.size(); ++sink) {
            add_sink_options(source, port.value(), sink, units);
        }
        // Only the enemies are left, and from other land the way to them is shorter
        if ((m_crossings.options.size() > option_count) && (static_cast<int>(units.size()) >= least_invaders)) {
            const Tile_coordinate          goal = m_crossings.options[option_count].targets.front();
            std::optional<Tile_coordinate> nearer;
            for (const Tile_coordinate other : m_crossings.ports) {
                const int distance = state.map.distance(other, goal);
                if ((distance + least_detour) <= state.map.distance(nearer.value_or(port.value()), goal) && !m_crossings.closed_targets.contains({port.value(), other})) {
                    nearer = other;
                }
            }
            if (nearer.has_value()) {
                Crossing_option option{.start = port.value(), .goal = Crossing_goal::come_nearer, .targets = {nearer.value()}, .units = units, .score = static_cast<int>(Crossing_goal::come_nearer) * 1000};
                m_crossings.options.push_back(option);
            }
        }
    }

    // Units that a transport left aboard
    for (const Unit& carrier : state.units) {
        if ((carrier.player != m_player) || (carrier.cargo_used == 0) || !is_transport(m_tiles.get_unit_type(carrier.type)) || is_assigned(carrier.id) || (carrier.carrier != no_unit_id)) {
            continue;
        }
        Crossing_option option{.start = carrier.location, .goal = Crossing_goal::unload, .carrier = carrier.id, .score = -1};
        for (const Unit& unit : state.units) {
            if (unit.carrier == carrier.id) {
                option.units.push_back(unit.id);
            }
        }
        for (const Crossing_option& other : m_crossings.options) {
            if (option.targets.size() < targets_per_option) {
                option.targets.push_back(other.targets.front());
            }
        }
        std::optional<Tile_coordinate> home;
        for (const Unit& city : state.units) {
            const bool is_own = (city.player == m_player) && is_city(m_tiles, city);
            if (is_own && (!home.has_value() || (state.map.distance(carrier.location, city.location) < state.map.distance(carrier.location, home.value())))) {
                home = city.location;
            }
        }
        // They stay aboard for a while, and the carrier goes to a port
        const int loaded_serial = m_crossings.loaded_serials.emplace(carrier.id, m_serial).first->second;
        if (home.has_value() && ((m_serial - loaded_serial) >= aboard_turns)) {
            option.targets.push_back(home.value());
        }
        std::erase_if(option.targets, [this, &carrier](const Tile_coordinate target) -> bool { return m_crossings.closed_targets.contains({carrier.location, target}); });
        if (!option.targets.empty()) {
            m_crossings.options.push_back(option);
        }
    }
    std::stable_sort(m_crossings.options.begin(), m_crossings.options.end(), [](const Crossing_option& lhs, const Crossing_option& rhs) -> bool { return lhs.score < rhs.score; });
    m_crossings.has_order_question = !m_crossings.options.empty();
}

// One question about the first target that has none yet. With an answer for all of an option the best one is carried out.
void Bot::ask_about_option()
{
    const Game_state& state = m_known.get_state();
    while (m_crossings.option < m_crossings.options.size()) {
        Crossing_option& option = m_crossings.options[m_crossings.option];
        const auto       skip   = [this]() -> void {
            ++m_crossings.option;
            m_crossings.target = 0;
            m_crossings.best.reset();
        };
        if (m_crossings.target >= option.targets.size()) {
            // The questions can be from earlier turns
            const bool is_there = m_crossings.best.has_value() && (state.find_unit(m_crossings.best->carrier.unit) != nullptr) && !is_assigned(m_crossings.best->carrier.unit) &&
                std::any_of(option.units.begin(), option.units.end(), [this, &option](const unit_id_t id) -> bool { return is_free_cargo(id, option.carrier); });
            if (is_there) {
                const Transport_plan  plan   = m_crossings.best.value();
                const Tile_coordinate target = m_crossings.best_target;
                launch(option, plan, target);
                return;
            }
            skip();
            continue;
        }
        std::erase_if(option.units, [this, &option](const unit_id_t id) -> bool { return !is_free_cargo(id, option.carrier); });
        const int  count      = static_cast<int>(option.units.size());
        const std::map<Tile_coordinate, int>::const_iterator ready = m_crossings.ready_serials.find(option.start);
        const bool is_waiting_long = (ready != m_crossings.ready_serials.end()) && ((m_serial - ready->second) >= ready_turns);
        const Tile_coordinate target = option.targets[m_crossings.target];
        bool is_enough = count > 0;
        if (option.goal == Crossing_goal::colonize) {
            is_enough = is_enough && (is_waiting_long || (count >= std::min(colonist_count, option.wanted_count)));
        } else if (option.goal == Crossing_goal::reinforce) {
            is_enough = (count >= full_group) || (is_waiting_long && (count >= least_group));
        } else if (option.goal == Crossing_goal::come_nearer) {
            is_enough = count >= least_invaders;
        } else if (option.goal == Crossing_goal::invade) {
            is_enough = (count >= least_invaders) && (get_unit_worth(option.units) >= (force_ratio * get_threat_at(target)));
        }
        if (!is_enough) {
            skip();
            continue;
        }

        ++m_crossings.target;
        m_crossings.units.clear();
        for (const unit_id_t id : option.units) {
            if (m_crossings.units.size() < largest_group) {
                m_crossings.units.push_back(*state.find_unit(id));
            }
        }
        m_crossings.planner.find_carriers(m_crossings.units, m_crossings.carriers);
        std::erase_if(
            m_crossings.carriers,
            [this, &option](const Transport_carrier& carrier) -> bool {
                return (carrier.unit == no_unit_id) || is_assigned(carrier.unit) || ((option.carrier != no_unit_id) && (carrier.unit != option.carrier));
            }
        );
        if (m_crossings.carriers.empty()) {
            skip();
            continue;
        }
        keep_nearest_carriers(option.start);
        const Transport_plans       plans = m_crossings.planner.plan_all(Transport_request{.units = m_crossings.units, .target = target, .carriers = m_crossings.carriers, .max_risk = get_crossing_risk()});
        const Transport_plan* const plan  = find_best(plans);
        if (plan == nullptr) {
            const auto is_heavy = [this, &state](const unit_id_t id) -> bool {
                return (m_tiles.get_unit_type(state.find_unit(id)->type).move_type_bits & (1u << Movement_type::bit_heavy_ground)) != 0u;
            };
            if ((option.goal != Crossing_goal::unload) && (std::erase_if(option.units, is_heavy) > 0)) {
                --m_crossings.target; // once more with the others
            } else {
                m_crossings.closed_targets.insert_or_assign({option.start, target}, m_serial);
            }
        } else if ((option.goal != Crossing_goal::unload) && (plan->turns > longest_crossing)) {
            m_crossings.closed_targets.insert_or_assign({option.start, target}, m_serial);
        } else if (!m_crossings.best.has_value() || (plan->turns < m_crossings.best->turns)) {
            m_crossings.best        = *plan;
            m_crossings.best_target = target;
            if (option.goal == Crossing_goal::unload) {
                m_crossings.target = option.targets.size(); // the first one that is open
            }
        }
        return;
    }
    if (m_crossings.has_order_question) {
        m_crossings.has_order_question = false;
        ask_for_carrier();
    }
}

// The time that an answer takes grows with them
void Bot::keep_nearest_carriers(const Tile_coordinate start)
{
    const Game_state&               state    = m_known.get_state();
    std::vector<Transport_carrier>& carriers = m_crossings.carriers;
    std::stable_sort(
        carriers.begin(), carriers.end(),
        [&state, start](const Transport_carrier& lhs, const Transport_carrier& rhs) -> bool {
            return state.map.distance(state.find_unit(lhs.unit)->location, start) < state.map.distance(state.find_unit(rhs.unit)->location, start);
        }
    );
    std::array<int, 2> counts{};
    std::erase_if(
        carriers,
        [this, &counts](const Transport_carrier& carrier) -> bool {
            int& count = counts[is_aircraft(m_tiles.get_unit_type(carrier.type)) ? 1 : 0];
            return ++count > carriers_per_question;
        }
    );
}

void Bot::ask_for_carrier()
{
    const Game_state& state = m_known.get_state();
    if (m_crossings.order.has_value()) {
        return;
    }
    const int  wanted_count     = count_wanted_transports();
    const bool is_ship_wanted   = count_transports(Transport_kind::ship)     < wanted_count;
    const bool is_flight_wanted = count_transports(Transport_kind::aircraft) < wanted_count;
    for (const Crossing_option& option : m_crossings.options) {
        if ((option.goal == Crossing_goal::unload) || m_crossings.ports.empty() || m_crossings.closed_orders.contains({option.start, option.targets.front()})) {
            continue;
        }
        m_crossings.units.clear();
        for (const unit_id_t id : option.units) {
            if (is_free_cargo(id, option.carrier) && (m_crossings.units.size() < largest_group)) {
                m_crossings.units.push_back(*state.find_unit(id));
            }
        }
        if (m_crossings.units.empty()) {
            Tile_coordinate port = m_crossings.ports.front();
            for (const Tile_coordinate other : m_crossings.ports) {
                port = (state.map.distance(other, option.targets.front()) < state.map.distance(port, option.targets.front())) ? other : port;
            }
            m_crossings.units.push_back(make_possible_unit(m_tiles, m_player, find_cheap_capturer(port), port));
        }
        m_crossings.planner.find_carriers(m_crossings.units, m_crossings.carriers);
        std::erase_if(
            m_crossings.carriers,
            [&](const Transport_carrier& carrier) -> bool { return (carrier.unit != no_unit_id) || !(is_aircraft(m_tiles.get_unit_type(carrier.type)) ? is_flight_wanted : is_ship_wanted); }
        );
        if (m_crossings.carriers.empty()) {
            return;
        }
        const Transport_plans       plans = m_crossings.planner.plan_all(
            Transport_request{.units = m_crossings.units, .target = option.targets.front(), .carriers = m_crossings.carriers, .max_risk = get_crossing_risk()}
        );
        const Transport_plan* const plan = find_best(plans);
        if (plan != nullptr) {
            m_crossings.order = Carrier_order{.city = plan->carrier.city, .type = plan->carrier.type, .serial = m_serial, .carrier_count = count_transports(Transport_kind::any)};
        } else {
            m_crossings.closed_orders.insert_or_assign({option.start, option.targets.front()}, m_serial);
        }
        return;
    }
}

// With all that fits aboard
void Bot::launch(const Crossing_option& option, const Transport_plan& plan, const Tile_coordinate target)
{
    const Game_state& state   = m_known.get_state();
    const Unit&       carrier = *state.find_unit(plan.carrier.unit);
    int               space   = m_tiles.get_unit_type(carrier.type).cargo_space - carrier.cargo_used;
    std::vector<unit_id_t> units;
    for (const unit_id_t id : option.units) {
        if (!is_free_cargo(id, option.carrier)) {
            continue;
        }
        const Unit& unit = *state.find_unit(id);
        const int   size = (unit.carrier != no_unit_id) ? 0 : get_cargo_size(m_tiles, unit);
        if ((size <= space) && (units.size() < largest_group)) {
            space -= size;
            units.push_back(id);
        }
    }
    for (const unit_id_t id : units) {
        m_goals.erase(id);
        m_done_units.insert(id);
    }
    m_done_units.insert(carrier.id);
    m_crossings.expeditions.push_back(
        Expedition{
            .transport = Transport{m_tiles, carrier.id, units, target, get_crossing_risk(), Landed_units::are_free},
            .goal      = option.goal,
            .carrier   = carrier.id,
            .start     = option.start,
            .target    = target,
            .units     = units
        }
    );
    m_crossings.loaded_serials.erase(carrier.id);
    m_crossings.ready_serials.erase(option.start);
    ++m_crossings.launch_count;
    m_crossings.options.clear();
    if (m_crossings.launch_count < launches_per_turn) {
        collect_options();
    }
}

void Bot::set_free(Expedition& expedition)
{
    std::erase_if(
        expedition.units,
        [this, &expedition](const unit_id_t id) -> bool {
            if (expedition.transport.has_member(id)) {
                return false;
            }
            m_done_units.erase(id);
            return true;
        }
    );
}

auto Bot::next_of_expeditions(const std::size_t count) -> std::optional<Game_command>
{
    constexpr int attempt_count = 3;
    std::size_t   asked_count   = 0;
    for (std::list<Expedition>::iterator i = m_crossings.expeditions.begin(); i != m_crossings.expeditions.end();) {
        Expedition& expedition = *i;
        bool        has_ended  = false;
        if (expedition.is_waiting) {
            ++i;
            continue;
        }
        if (asked_count++ == count) {
            break;
        }
        for (int attempt = 0; (attempt < attempt_count) && !expedition.is_waiting && !has_ended; ++attempt) {
            const Transport_step step = expedition.transport.next(m_crossings.planner);
            set_free(expedition);
            if (step.wait != Transport_wait::none) {
                expedition.is_waiting = true;
            } else if (step.end != Transport_end::none) {
                has_ended = true;
            } else if (m_known.check(m_tiles, step.command.value()) == Command_result::ok) {
                m_crossings.pending = &expedition;
                return step.command;
            } else {
                expedition.transport.on_refused(m_crossings.planner);
            }
        }
        if (!has_ended) {
            ++i;
            continue;
        }
        const Transport_end end = expedition.transport.get_end();
        if ((end != Transport_end::arrived) && (end != Transport_end::units_lost)) {
            m_crossings.closed_targets.insert_or_assign({expedition.start, expedition.target}, m_serial);
        }
        m_done_units.erase(expedition.carrier);
        for (const unit_id_t id : expedition.units) {
            m_done_units.erase(id);
        }
        i = m_crossings.expeditions.erase(i);
    }
    return std::nullopt;
}

auto Bot::next_crossing() -> std::optional<Game_command>
{
    if (m_settings.crossing == Crossing_policy::never) {
        return std::nullopt;
    }
    if (m_crossings.serial != m_serial) {
        start_crossings();
    }
    const bool has_question  = has_crossing_question();
    const bool has_transport = std::any_of(m_crossings.expeditions.begin(), m_crossings.expeditions.end(), [](const Expedition& expedition) -> bool { return !expedition.is_waiting; });
    if ((!has_question && !has_transport) || (m_crossings.start_command == m_command_count)) {
        return std::nullopt; // each part of the work goes into a command of its own, since it takes time
    }
    m_crossings.planner.update(m_known.get_state(), m_player, m_enemies);
    if (has_transport) {
        return next_of_expeditions(1);
    }
    ask_about_option();
    return std::nullopt;
}

auto Bot::retry_crossings() -> std::optional<Game_command>
{
    if ((m_settings.crossing == Crossing_policy::never) || (m_crossings.expeditions.empty() && !has_crossing_question())) {
        return std::nullopt;
    }
    const bool is_first = !m_crossings.has_retried;
    m_crossings.has_retried = true;
    if (is_first) {
        for (Expedition& expedition : m_crossings.expeditions) {
            expedition.is_waiting = false;
        }
    }
    m_crossings.planner.update(m_known.get_state(), m_player, m_enemies);
    std::optional<Game_command> command = next_of_expeditions(m_crossings.expeditions.size());
    for (int count = 0; is_first && !command.has_value() && (count < last_question_count) && has_crossing_question(); ++count) {
        ask_about_option();
        command = next_of_expeditions(m_crossings.expeditions.size());
    }
    return command;
}

void Bot::on_crossing_result(const Command_result result)
{
    if ((m_crossings.pending != nullptr) && (result != Command_result::ok)) {
        m_crossings.pending->transport.on_refused(m_crossings.planner);
    }
    m_crossings.pending = nullptr;
}

auto Bot::needs_capturer(const Unit& city, const std::ptrdiff_t capturer_count) -> bool
{
    if (m_settings.crossing == Crossing_policy::never) {
        return count_capture_targets() > capturer_count;
    }
    if (m_crossings.serial != m_serial) {
        start_crossings();
    }
    const std::optional<std::size_t> region = m_crossings.land.find(city.location);
    if (!region.has_value()) {
        return false;
    }
    int target_count = 0;
    scan_map();
    for (const Tile_coordinate position : m_city_hexes) {
        target_count += (is_capture_target(position) && (m_crossings.land.find(position) == region)) ? 1 : 0;
    }
    if (is_colony(region.value())) {
        const Land_region& land = m_crossings.land.get_regions()[region.value()];
        target_count += count_capturers_wanted(land) - static_cast<int>(land.free_cities.size());
    }
    int count = 0;
    for (const Unit& unit : m_known.get_state().units) {
        const unit_t type = is_city(m_tiles, unit) ? unit.production : unit.type;
        count += ((unit.player == m_player) && (unit.id != city.id) && (unit.carrier == no_unit_id) && is_bot_capturer(m_tiles.get_unit_type(type), m_settings.gun_use) && (m_crossings.land.find(unit.location) == region)) ? 1 : 0;
    }
    return target_count > count;
}

auto Bot::find_cheap_capturer(const Tile_coordinate city) const -> unit_t
{
    const Game_state& state      = m_known.get_state();
    const int         technology = get_usable_technology(state.players[static_cast<std::size_t>(m_player)].technology, state.parameters.technology_factor);
    unit_t            best       = Unit_none;
    const auto        can_drop   = [this](const unit_t id) -> bool { return (m_tiles.get_unit_type(id).flags & (1u << Unit_flags::bit_has_parachute)) != 0u; };
    for (unit_t id = 1; id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++id) {
        const Unit_type& type = m_tiles.get_unit_type(id);
        if (!can_be_produced_at(m_tiles, state.map, type, city) || !is_bot_capturer(type, m_settings.gun_use) || (type.tech_level > technology)) {
            continue;
        }
        const int time      = type.production_time;
        const int best_time = (best != Unit_none) ? m_tiles.get_unit_type(best).production_time : std::numeric_limits<int>::max();
        if ((time < best_time) || ((time == best_time) && can_drop(id) && !can_drop(best))) {
            best = id;
        }
    }
    return best;
}

auto Bot::choose_overseas(const Unit& city) -> unit_t
{
    if ((m_settings.crossing == Crossing_policy::never) || (m_settings.production != Production_policy::counters)) {
        return Unit_none;
    }
    if (m_crossings.serial != m_serial) {
        start_crossings();
    }
    if (m_crossings.order.has_value() && (m_crossings.order->city == city.location)) {
        return m_crossings.order->type;
    }
    const Game_state&                state  = m_known.get_state();
    const std::optional<std::size_t> region = m_crossings.land.find(city.location);
    if (!region.has_value() || !is_source(m_crossings.land.get_regions()[region.value()]) || needs_capturer(city, 0)) {
        return Unit_none;
    }
    // Who looks for other land
    const int city_count = state.parameters.coastal_city_count + state.parameters.land_city_count;
    if ((static_cast<int>(m_city_hexes.size()) < city_count) && is_port(city.location)) {
        const auto is_ship = [this](const unit_t id) -> bool { return (m_tiles.get_unit_type(id).battle_type == Battle_type::bit_sea) && !is_transport(m_tiles.get_unit_type(id)); };
        const std::ptrdiff_t ship_count = std::count_if(
            state.units.begin(), state.units.end(),
            [this, &city, &is_ship](const Unit& unit) -> bool { return (unit.player == m_player) && (unit.id != city.id) && is_ship(is_city(m_tiles, unit) ? unit.production : unit.type); }
        );
        if (ship_count < scout_count) {
            const int technology = get_usable_technology(state.players[static_cast<std::size_t>(m_player)].technology, state.parameters.technology_factor);
            unit_t    best       = Unit_none;
            double    best_score = 0.0;
            for (unit_t id = 1; id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++id) {
                const Unit_type& type  = m_tiles.get_unit_type(id);
                const double     score = static_cast<double>(((2 * type.vision_range[0]) + 1) * type.move_points[0]) / static_cast<double>(std::max(1, type.production_time));
                if (can_be_produced_at(m_tiles, state.map, type, city.location) && is_ship(id) && (type.tech_level <= technology) && (score > best_score)) {
                    best       = id;
                    best_score = score;
                }
            }
            return best;
        }
    }
    return choose_cargo(city);
}

auto Bot::choose_cargo(const Unit& city) -> unit_t
{
    const Game_state&                state  = m_known.get_state();
    const std::optional<std::size_t> source = m_crossings.land.find(city.location);
    if (!find_port(source.value()).has_value()) {
        return Unit_none;
    }
    int cargo_count = static_cast<int>(m_crossings.cargo.size());
    for (const Unit& other : state.units) {
        if ((other.player == m_player) && (other.id != city.id) && is_city(m_tiles, other) && (m_tiles.get_unit_type(other.production).battle_type == Battle_type::bit_ground)) {
            const std::optional<std::size_t> region = m_crossings.land.find(other.location);
            cargo_count += (region.has_value() && is_source(m_crossings.land.get_regions()[region.value()])) ? 1 : 0;
        }
    }
    int                             demand = 0;
    std::optional<Tile_coordinate>  enemy_place;
    const std::vector<Land_region>& regions = m_crossings.land.get_regions();
    for (std::size_t sink = 0; sink < regions.size(); ++sink) {
        const Land_region& region = regions[sink];
        if ((sink == source.value()) || !is_sink(region) || !m_crossings.land.is_overseas(source.value(), sink)) {
            continue;
        }
        demand += std::max(0, count_capturers_wanted(region) - region.unit_count);
        if (!enemy_place.has_value() && !region.enemy_cities.empty()) {
            enemy_place = region.enemy_cities.front();
        }
    }
    for (const Expedition& expedition : m_crossings.expeditions) {
        demand -= (expedition.goal == Crossing_goal::colonize) ? static_cast<int>(expedition.units.size()) : 0;
    }
    if (cargo_count < std::min(demand, largest_group)) {
        return find_cheap_capturer(city.location);
    }
    if (enemy_place.has_value() && ((cargo_count < (cargo_per_transport * count_wanted_transports())) || is_short_of_land_units())) {
        const std::map<Tile_coordinate, unit_t>::const_iterator known = m_crossings.land_counters.find(enemy_place.value());
        if (known != m_crossings.land_counters.end()) {
            return known->second;
        }
        Unit landed = city;
        landed.location = enemy_place.value();
        const unit_t type = m_production.choose(state, m_player, landed, m_enemies, m_regions, Production_need::land_counter);
        m_crossings.land_counters.emplace(enemy_place.value(), type);
        return type;
    }
    return Unit_none;
}

// With Demand_policy::by_plan: the carrier that the planner ordered, the scouts and the cargo of the lands with more units than they need
void Bot::state_transport_demands()
{
    if ((m_settings.crossing == Crossing_policy::never) || (m_settings.production != Production_policy::counters)) {
        return;
    }
    if (m_crossings.serial != m_serial) {
        start_crossings();
    }
    const Game_state& state = m_known.get_state();
    if (m_crossings.order.has_value()) {
        const Unit* const city = find_city_unit(m_tiles, state, m_crossings.order->city);
        if ((city != nullptr) && (city->player == m_player)) {
            m_demands.add(Production_demand{.type = m_crossings.order->type, .priority = carrier_priority, .city = city->id, .source = Demand_source::transport});
        }
    }
    scan_map();
    const int                       city_count  = state.parameters.coastal_city_count + state.parameters.land_city_count;
    const std::vector<Land_region>& regions     = m_crossings.land.get_regions();
    int                             scout_ships = 0;
    for (const Unit& unit : state.units) {
        const Unit_type& type = m_tiles.get_unit_type(unit.type);
        scout_ships += ((unit.player == m_player) && (type.battle_type == Battle_type::bit_sea) && !is_transport(type)) ? 1 : 0;
    }
    const int cargo_count = static_cast<int>(m_crossings.cargo.size());
    for (std::size_t source = 0; source < regions.size(); ++source) {
        if (!is_source(regions[source])) {
            continue;
        }
        if (static_cast<int>(m_city_hexes.size()) < city_count) {
            m_demands.add(
                Production_demand{.need = Demand_need::ship, .count = scout_count - scout_ships, .priority = scout_priority, .land = source, .source = Demand_source::transport}
            );
        }
        const std::optional<Tile_coordinate> port = find_port(source);
        if (!port.has_value()) {
            continue;
        }
        int                            demand = 0;
        std::optional<Tile_coordinate> enemy_place;
        for (std::size_t sink = 0; sink < regions.size(); ++sink) {
            const Land_region& region = regions[sink];
            if ((sink == source) || !is_sink(region) || !m_crossings.land.is_overseas(source, sink)) {
                continue;
            }
            demand += std::max(0, count_capturers_wanted(region) - region.unit_count);
            if (!enemy_place.has_value() && !region.enemy_cities.empty()) {
                enemy_place = region.enemy_cities.front();
            }
        }
        for (const Expedition& expedition : m_crossings.expeditions) {
            demand -= (expedition.goal == Crossing_goal::colonize) ? static_cast<int>(expedition.units.size()) : 0;
        }
        const int colonists = std::min(demand, largest_group) - cargo_count;
        m_demands.add(
            Production_demand{
                .need = Demand_need::capturer, .count = colonists, .place = port, .priority = colonist_priority, .land = source, .source = Demand_source::transport
            }
        );
        if (!enemy_place.has_value()) {
            continue;
        }
        const int wanted = is_short_of_land_units()
            ? static_cast<int>(regions[source].own_cities.size())
            : ((cargo_per_transport * count_wanted_transports()) - cargo_count - std::max(0, colonists));
        if (wanted <= 0) {
            continue;
        }
        std::map<Tile_coordinate, unit_t>::const_iterator known = m_crossings.land_counters.find(enemy_place.value());
        const Unit* const port_city = find_city_unit(m_tiles, state, port.value());
        if ((known == m_crossings.land_counters.end()) && (port_city != nullptr)) {
            Unit landed = *port_city;
            landed.location = enemy_place.value();
            known = m_crossings.land_counters.emplace(enemy_place.value(), m_production.choose(state, m_player, landed, m_enemies, m_regions, Production_need::land_counter)).first;
        }
        if ((known != m_crossings.land_counters.end()) && (known->second != Unit_none)) {
            m_demands.add(
                Production_demand{
                    .need = Demand_need::ground, .type = known->second, .count = wanted, .place = port, .priority = invader_priority, .land = source,
                    .source = Demand_source::transport
                }
            );
        }
    }
}

auto Bot::get_crossing_risk() const -> double
{
    return is_crowded() ? m_settings.crowded_risk : m_settings.crossing_risk;
}

auto Bot::is_crowded() const -> bool
{
    return m_crossings.is_crowded;
}

auto Bot::is_short_of_land_units() const -> bool
{
    if ((m_settings.crossing == Crossing_policy::never) || m_crossings.ports.empty()) {
        return false;
    }
    int land_count = 0;
    int unit_count = 0;
    for (const Unit& unit : m_known.get_state().units) {
        if ((unit.player == m_player) && !is_city(m_tiles, unit)) {
            ++unit_count;
            land_count += (m_tiles.get_unit_type(unit.type).battle_type == Battle_type::bit_ground) ? 1 : 0;
        }
    }
    return static_cast<double>(land_count) < (least_land_share * static_cast<double>(unit_count));
}

// Coastal cities keep a defender while transports of the enemies are near
auto Bot::is_landing_expected(const Unit& city) const -> bool
{
    if ((m_settings.crossing == Crossing_policy::never) || !is_port(city.location)) {
        return false;
    }
    const std::map<unit_id_t, Enemy_note>& notes = m_enemies.get_notes();
    return std::any_of(
        notes.begin(), notes.end(),
        [this, &city](const std::pair<const unit_id_t, Enemy_note>& entry) -> bool {
            return is_transport(m_tiles.get_unit_type(entry.second.type)) && ((m_turn - entry.second.turn) <= landing_turns) &&
                (m_known.get_state().map.distance(city.location, entry.second.location) <= landing_distance);
        }
    );
}

auto Bot::decide_at_port(const Unit& unit, bool& out_is_decided) -> std::optional<Game_command>
{
    out_is_decided = false;
    if (m_settings.crossing == Crossing_policy::never) {
        return std::nullopt;
    }
    const Game_state& state      = m_known.get_state();
    const bool        is_carrier = is_transport(m_tiles.get_unit_type(unit.type));
    if (!is_carrier && !contains(m_crossings.cargo, unit.id)) {
        return std::nullopt;
    }
    std::optional<Tile_coordinate> port;
    if (is_carrier) {
        for (const Tile_coordinate other : m_crossings.ports) {
            if (!port.has_value() || (state.map.distance(unit.location, other) < state.map.distance(unit.location, port.value()))) {
                port = other;
            }
        }
    } else {
        port = find_port(m_crossings.land.find(unit.location).value_or(0));
        if (!port.has_value() || (!m_crossings.order.has_value() && (count_transports(Transport_kind::any) == 0))) {
            return std::nullopt;
        }
    }
    out_is_decided = true;
    if (port.has_value() && (port.value() != unit.location) && (is_carrier || (state.map.distance(unit.location, port.value()) > port_distance))) {
        const std::optional<Move_command> step = step_along(unit, port.value());
        if (step.has_value()) {
            return step;
        }
    }
    const bool is_out = is_carrier && !has_own_city(m_tiles, state, m_player, unit.location);
    return is_out ? step_home(unit) : std::nullopt;
}

// Away from the own cities, since other land is there, and along the land that others have
auto Bot::pick_unknown_sea(const Unit& unit) const -> Tile_coordinate
{
    const Game_state& state      = m_known.get_state();
    const bool        flies      = is_aircraft(m_tiles.get_unit_type(unit.type));
    Tile_coordinate   best       = m_candidates.front();
    int               best_score = std::numeric_limits<int>::min();
    for (const Tile_coordinate position : m_candidates) {
        int home_distance = std::numeric_limits<int>::max();
        for (const Unit& city : state.units) {
            if ((city.player == m_player) && is_city(m_tiles, city)) {
                home_distance = std::min(home_distance, state.map.distance(position, city.location));
            }
        }
        if (flies && ((2 * home_distance) > m_tiles.get_unit_type(unit.type).fuel)) {
            continue;
        }
        int other_distance = 20; // to where others go
        for (const std::pair<const unit_id_t, Goal>& entry : m_goals) {
            if ((entry.first != unit.id) && (entry.second.kind == Goal_kind::explore)) {
                other_distance = std::min(other_distance, state.map.distance(position, entry.second.target));
            }
        }
        const int score = std::min(home_distance, 30) + (other_distance / 2) - (2 * state.map.distance(unit.location, position));
        if (score > best_score) {
            best       = position;
            best_score = score;
        }
    }
    return best;
}

} // namespace power_deluxe

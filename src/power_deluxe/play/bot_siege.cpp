#include "bot.hpp"

#include "building.hpp"
#include "cargo.hpp"
#include "danger_map.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <limits>

namespace power_deluxe {

namespace {

constexpr double   fighter_priority    = 40.0; // of the demands of the production plan
constexpr double   gun_priority        = 45.0;
constexpr int      gather_distance     = 4;    // of the gathering place from the city
constexpr int      gather_radius       = 2;    // around the gathering place
constexpr int      wait_radius         = 6;    // around the gathering place, where a gun looks for a hex out of reach
constexpr int      gather_turns        = 10;   // after which a group that is not ready goes with less
constexpr int      longest_siege       = 60;   // turns
constexpr int      recruit_distance    = 15;   // from the gathering place
constexpr int      largest_siege_group = 10;
constexpr int      carry_turns         = 4;    // a gun with a longer way to the gathering place is carried
constexpr int      hexes_per_turn      = 3;    // of a land unit, for the way to a target
constexpr double   way_cost            = 2.0;  // for each turn of the way
constexpr double   city_factor         = 1.5;  // of a unit in the city, for its defense
constexpr double   repair_factor       = 2.0;  // of a garrison that nobody can keep from repairing (rule R23)
constexpr int      near_reach          = 2;    // enemies this near to the city help it
constexpr int      given_up_turns      = 20;   // until a target is chosen again
constexpr int      dropped_turns       = 10;
constexpr int      engage_distance     = 3;    // a member attacks an enemy this near instead of going on
constexpr int      sync_turns          = 3;    // a fighter with a longer way to the ring is not waited for
constexpr uint32_t light_bits          = 1u << Movement_type::bit_light_ground;
constexpr uint32_t heavy_bits          = 1u << Movement_type::bit_heavy_ground;

}

auto Bot::get_sieges() const -> const std::vector<Siege_group>&
{
    return m_sieges;
}

auto Bot::get_siege_counts() const -> const Siege_counts&
{
    return m_siege_counts;
}

auto Bot::find_siege(const unit_id_t unit) const -> const Siege_group*
{
    for (const Siege_group& group : m_sieges) {
        for (const Siege_member& member : group.members) {
            if (member.unit == unit) {
                return &group;
            }
        }
    }
    return nullptr;
}

auto Bot::find_siege_member(const unit_id_t unit) const -> const Siege_member*
{
    for (const Siege_group& group : m_sieges) {
        for (const Siege_member& member : group.members) {
            if (member.unit == unit) {
                return &member;
            }
        }
    }
    return nullptr;
}

auto Bot::get_siege_role(const Unit_type& type) const -> std::optional<Siege_role>
{
    if (is_siege_gun(type)) {
        return Siege_role::gun;
    }
    if (is_aircraft(type) && (type.cargo_space > 0) && unloads_anywhere(type) && ((type.cargo_types & heavy_bits) != 0u)) {
        return Siege_role::carrier;
    }
    if (is_bot_capturer(type, m_settings.gun_use) && (type.attack[Battle_type::bit_ground] > 0)) {
        return Siege_role::fighter;
    }
    return std::nullopt;
}

// A type that the technology allows, that carries guns and sets them down in any hex (rule R26)
auto Bot::find_siege_carrier() const -> unit_t
{
    const Game_state& state      = m_known.get_state();
    const int         technology = get_usable_technology(state.players[static_cast<std::size_t>(m_player)].technology, state.parameters.technology_factor);
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type_id) {
        const Unit_type& type = m_tiles.get_unit_type(type_id);
        if (can_be_produced(type) && (type.tech_level <= technology) && (get_siege_role(type) == Siege_role::carrier)) {
            return type_id;
        }
    }
    return Unit_none;
}

auto Bot::get_member_worth(const Unit& unit) const -> double
{
    const Unit_type& type = m_tiles.get_unit_type(unit.type);
    return static_cast<double>(type.production_time) * static_cast<double>(std::max(0, unit.hit_points)) / static_cast<double>(std::max(1, type.hit_points));
}

auto Bot::find_nearest_city(const Tile_coordinate position) const -> const Unit*
{
    const Game_state& state = m_known.get_state();
    const Unit*       best  = nullptr;
    for (const Unit& city : state.units) {
        if ((city.player == m_player) && is_city(m_tiles, city) && ((best == nullptr) || (state.map.distance(city.location, position) < state.map.distance(best->location, position)))) {
            best = &city;
        }
    }
    return best;
}

auto Bot::can_ring(const Tile_coordinate city) const -> bool
{
    const Game_state& state = m_known.get_state();
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate position = state.map.neighbor(city, direction);
        if (state.known_terrain[m_player].is_known(position) && ((get_terrain_type_at(m_tiles, state.map, position).move_type_allow_mask & (light_bits | heavy_bits)) != 0u)) {
            return true;
        }
    }
    return false;
}

// The garrison and the enemies near the city that the bot remembers, in production time
auto Bot::get_garrison_cost(const Tile_coordinate city) const -> double
{
    const Game_state& state = m_known.get_state();
    double            cost  = 0.0;
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const Enemy_note& note = entry.second;
        const Unit_type&  type = m_tiles.get_unit_type(note.type);
        const int         distance = state.map.distance(note.location, city);
        if ((type.city_size > 0) || (distance > near_reach)) {
            continue;
        }
        const double share = static_cast<double>(m_enemies.get_hit_points(m_tiles, entry.first, note.type)) / static_cast<double>(std::max(1, type.hit_points));
        cost += static_cast<double>(type.production_time) * share * ((distance == 0) ? city_factor : 1.0);
    }
    return can_ring(city) ? cost : (cost * repair_factor);
}

auto Bot::is_staging() const -> bool
{
    return m_settings.staging == Staging_policy::out_of_sight;
}

// Cities are remembered for good, other enemies for remembered_turns; each sees by the vision range of its mode
auto Bot::is_out_of_sight(const Tile_coordinate position) const -> bool
{
    const Map& map = m_known.get_state().map;
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const Enemy_note& note    = entry.second;
        const Unit_type&  type    = m_tiles.get_unit_type(note.type);
        const bool        is_city = type.city_size > 0;
        if (!is_city && ((m_turn - note.turn) > m_settings.remembered_turns)) {
            continue;
        }
        const Mode_values values   = get_mode_values(type, note.mode);
        const int         distance = map.distance(position, note.location);
        if (distance <= values.vision_range) {
            return false;
        }
        if (is_city) {
            continue;
        }
        const int  steps = get_steps_in_turn(type, note.mode);
        const int  range = has_ranged_attack(type, note.mode) ? values.range : 0;
        if ((distance <= (steps + 1)) || ((range > 0) && (distance <= (steps + range)))) {
            return false;
        }
    }
    return true;
}

// Out of reach of the city, on the side of the own city, where land units can come from there; with Staging_policy::out_of_sight
// the nearest ring around the city that has such a hex out of sight of the remembered enemies
auto Bot::find_gather_hex(const Tile_coordinate city, const Tile_coordinate home) -> std::optional<Tile_coordinate>
{
    const Game_state& state = m_known.get_state();
    const uint32_t    bits  = m_regions.can_come_next_to(state, m_player, heavy_bits, home, city) ? heavy_bits : light_bits;
    const auto is_place = [&](const Tile_coordinate position) -> bool {
        if (!state.known_terrain[m_player].is_known(position) || ((get_terrain_type_at(m_tiles, state.map, position).move_type_allow_mask & bits) == 0u)) {
            return false;
        }
        const bool is_near_enemy = std::any_of(
            m_enemies.get_notes().begin(), m_enemies.get_notes().end(),
            [&state, position](const std::pair<const unit_id_t, Enemy_note>& entry) -> bool { return state.map.distance(position, entry.second.location) <= 1; }
        );
        return !is_near_enemy && m_regions.can_connect(state, m_player, bits, home, position);
    };
    if (is_staging()) {
        for (int radius = gather_distance; radius <= m_settings.staging_distance; ++radius) {
            std::optional<Tile_coordinate> best;
            state.map.hex_circle(
                city, radius, radius,
                [&](const Tile_coordinate position) -> void {
                    if (best.has_value() && (state.map.distance(position, home) >= state.map.distance(best.value(), home))) {
                        return;
                    }
                    if (is_out_of_sight(position) && is_place(position)) {
                        best = position;
                    }
                }
            );
            if (best.has_value()) {
                return best;
            }
        }
    }
    for (const int radius : {gather_distance, gather_distance + 1, gather_distance - 1}) {
        std::optional<Tile_coordinate> best;
        state.map.hex_circle(
            city, radius, radius,
            [&](const Tile_coordinate position) -> void {
                if (!state.known_terrain[m_player].is_known(position) || ((get_terrain_type_at(m_tiles, state.map, position).move_type_allow_mask & bits) == 0u)) {
                    return;
                }
                if (best.has_value() && (state.map.distance(position, home) >= state.map.distance(best.value(), home))) {
                    return;
                }
                if (is_place(position)) {
                    best = position;
                }
            }
        );
        if (best.has_value()) {
            return best;
        }
    }
    return std::nullopt;
}

auto Bot::is_free_for_siege(const Unit& unit) const -> bool
{
    const Unit_type& type = m_tiles.get_unit_type(unit.type);
    if (
        (unit.player != m_player) || (type.city_size > 0) || (unit.carrier != no_unit_id) || (unit.building != Building::none) || is_assigned(unit.id) ||
        (find_siege(unit.id) != nullptr) || is_needed_in_city(unit) || m_scouts.contains(unit.id)
    ) {
        return false;
    }
    // Builders have their own work
    if (can_build(type, Building::road) || can_build(type, Building::field) || can_build(type, Building::bridge)) {
        return false;
    }
    const std::map<unit_id_t, Goal>::const_iterator goal = m_goals.find(unit.id);
    return (goal == m_goals.end()) || (goal->second.kind != Goal_kind::capture);
}

auto Bot::is_gathered(const Siege_group& group, const Unit& unit) const -> bool
{
    const Map& map = m_known.get_state().map;
    return (map.distance(unit.location, group.gather) <= gather_radius) || (!is_staging() && (map.distance(unit.location, group.target) <= gather_distance));
}

// The gathered members are worth enough against the garrison, or have waited long enough
auto Bot::is_ready(const Siege_group& group) -> bool
{
    const Game_state& state    = m_known.get_state();
    int               fighters = 0;
    double            worth    = 0.0;
    for (const Siege_member& member : group.members) {
        const Unit* const unit = state.find_unit(member.unit);
        if ((unit == nullptr) || (member.role == Siege_role::carrier) || !is_gathered(group, *unit)) {
            continue;
        }
        fighters += (member.role == Siege_role::fighter) ? 1 : 0;
        worth    += get_member_worth(*unit);
    }
    if (fighters == 0) {
        return false;
    }
    const double cost = get_garrison_cost(group.target);
    if ((worth >= (m_settings.siege_force_ratio * cost)) && (fighters >= std::min(2, m_settings.siege_fighters))) {
        return true;
    }
    return ((m_serial - group.phase_serial) >= gather_turns) && (worth >= cost);
}

void Bot::recruit(Siege_group& group)
{
    const Game_state& state    = m_known.get_state();
    int               fighters = 0;
    int               guns     = 0;
    int               carriers = 0;
    double            worth    = 0.0;
    for (const Siege_member& member : group.members) {
        fighters += (member.role == Siege_role::fighter) ? 1 : 0;
        guns     += (member.role == Siege_role::gun)     ? 1 : 0;
        carriers += (member.role == Siege_role::carrier) ? 1 : 0;
        const Unit* const unit = state.find_unit(member.unit);
        worth    += ((unit != nullptr) && (member.role != Siege_role::carrier)) ? get_member_worth(*unit) : 0.0;
    }
    m_recruits.clear();
    for (const Unit& unit : state.units) {
        if (!is_free_for_siege(unit)) {
            continue;
        }
        const Unit_type&                type     = m_tiles.get_unit_type(unit.type);
        const std::optional<Siege_role> role     = get_siege_role(type);
        const int                       distance = state.map.distance(unit.location, group.gather);
        if (!role.has_value() || ((role != Siege_role::carrier) && (distance > recruit_distance))) {
            continue;
        }
        if ((role != Siege_role::carrier) && !m_regions.can_connect(state, m_player, type.move_type_bits, unit.location, group.gather)) {
            continue;
        }
        m_recruits.emplace_back(static_cast<double>(distance), unit.id);
    }
    std::stable_sort(
        m_recruits.begin(), m_recruits.end(),
        [](const std::pair<double, unit_id_t>& lhs, const std::pair<double, unit_id_t>& rhs) -> bool { return lhs.first < rhs.first; }
    );
    const double wanted_worth = m_settings.siege_force_ratio * get_garrison_cost(group.target);
    for (const std::pair<double, unit_id_t>& recruit : m_recruits) {
        if (static_cast<int>(group.members.size()) >= largest_siege_group) {
            break;
        }
        const Unit&      unit = *state.find_unit(recruit.second);
        const Siege_role role = get_siege_role(m_tiles.get_unit_type(unit.type)).value();
        bool             is_wanted = false;
        switch (role) {
            case Siege_role::fighter: is_wanted = (fighters < m_settings.siege_fighters) || (worth < wanted_worth); break;
            case Siege_role::gun:     is_wanted = guns < m_settings.siege_guns; break;
            case Siege_role::carrier: is_wanted = group.wants_carrier && (carriers == 0); break;
        }
        if (!is_wanted) {
            continue;
        }
        fighters += (role == Siege_role::fighter) ? 1 : 0;
        guns     += (role == Siege_role::gun)     ? 1 : 0;
        carriers += (role == Siege_role::carrier) ? 1 : 0;
        worth    += (role != Siege_role::carrier) ? get_member_worth(unit) : 0.0;
        group.members.push_back(Siege_member{.unit = unit.id, .type = unit.type, .role = role});
        m_goals.erase(unit.id);
    }
}

// A gun in an own city with a long way goes with the carrier of the group (rule R26)
void Bot::carry_guns(Siege_group& group)
{
    const Game_state& state = m_known.get_state();
    group.wants_carrier = false;
    if ((m_settings.crossing == Crossing_policy::never) || (find_siege_carrier() == Unit_none)) {
        return;
    }
    int         guns    = 0;
    const Unit* carrier = nullptr;
    for (const Siege_member& member : group.members) {
        guns += (member.role == Siege_role::gun) ? 1 : 0;
        const Unit* const unit = state.find_unit(member.unit);
        if ((member.role == Siege_role::carrier) && (unit != nullptr) && !is_assigned(unit->id) && (unit->cargo_used == 0)) {
            carrier = unit;
        }
    }
    // Guns that are still to be made come from the own cities
    const Unit* const home = find_nearest_city(group.gather);
    if ((guns < m_settings.siege_guns) && (home != nullptr) && (state.map.distance(home->location, group.gather) > (carry_turns * hexes_per_turn))) {
        group.wants_carrier = true;
    }
    for (const Siege_member& member : group.members) {
        const Unit* const unit = state.find_unit(member.unit);
        if ((member.role != Siege_role::gun) || (unit == nullptr) || (unit->carrier != no_unit_id) || is_assigned(unit->id) || !has_own_city(m_tiles, state, m_player, unit->location)) {
            continue;
        }
        m_routes.start(state, *unit, m_settings.path_mode, Refuel_place::own_city);
        const std::optional<int> turns = m_routes.get_turns(group.gather);
        if (turns.has_value() && (turns.value() <= carry_turns)) {
            continue;
        }
        group.wants_carrier = true;
        if (carrier == nullptr) {
            continue;
        }
        const std::vector<unit_id_t> units{unit->id};
        m_crossings.expeditions.push_back(
            Expedition{
                .transport = Transport{m_tiles, carrier->id, units, group.gather, get_crossing_risk(), Landed_units::are_free},
                .goal      = Crossing_goal::siege,
                .carrier   = carrier->id,
                .start     = unit->location,
                .target    = group.gather,
                .units     = units
            }
        );
        m_done_units.insert(carrier->id);
        m_done_units.insert(unit->id);
        return; // one at a time
    }
}

void Bot::end_siege(const std::size_t index, int Siege_counts::* const count, const int blocked_turns)
{
    ++(m_siege_counts.*count);
    if (blocked_turns > 0) {
        m_siege_blocks.insert_or_assign(m_sieges[index].target, m_serial + blocked_turns);
    }
    m_sieges.erase(m_sieges.begin() + static_cast<std::ptrdiff_t>(index));
}

// The enemy city worth the most against the cost to take it: the garrison, rule R23 and the way
void Bot::start_siege()
{
    const Game_state&              state = m_known.get_state();
    std::optional<Tile_coordinate> best_target;
    int                            best_player = no_player;
    double                         best_score  = 0.0;
    double                         best_cost   = 0.0;
    const Unit*                    best_home   = nullptr;
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const Enemy_note& note   = entry.second;
        const bool        is_new = std::none_of(m_sieges.begin(), m_sieges.end(), [&note](const Siege_group& group) -> bool { return group.target == note.location; });
        const std::map<Tile_coordinate, int>::const_iterator block = m_siege_blocks.find(note.location);
        if ((m_tiles.get_unit_type(note.type).city_size == 0) || !is_new || ((block != m_siege_blocks.end()) && (block->second > m_serial))) {
            continue;
        }
        const Unit* const home = find_nearest_city(note.location);
        if (
            (home == nullptr) ||
            (!m_regions.can_come_next_to(state, m_player, heavy_bits, home->location, note.location) &&
             !m_regions.can_come_next_to(state, m_player, light_bits, home->location, note.location))
        ) {
            continue;
        }
        const double cost  = get_garrison_cost(note.location);
        const double way   = static_cast<double>(state.map.distance(home->location, note.location)) / static_cast<double>(hexes_per_turn);
        const double score = m_settings.city_worth / (cost + (way_cost * way) + 1.0);
        if (score > best_score) {
            best_target = note.location;
            best_player = note.player;
            best_score  = score;
            best_cost   = cost;
            best_home   = home;
        }
    }
    if (!best_target.has_value()) {
        return;
    }
    const std::optional<Tile_coordinate> gather = find_gather_hex(best_target.value(), best_home->location);
    if (!gather.has_value()) {
        m_siege_blocks.insert_or_assign(best_target.value(), m_serial + dropped_turns);
        return;
    }
    m_sieges.push_back(
        Siege_group{
            .target        = best_target.value(),
            .target_player = best_player,
            .gather        = gather.value(),
            .start_serial  = m_serial,
            .phase_serial  = m_serial,
            .worth         = m_settings.city_worth,
            .cost          = best_cost
        }
    );
    ++m_siege_counts.started;
}

// Once in a turn: losses, ends, new groups, recruits and the phase (doc/power_deluxe.md "Bot")
void Bot::update_sieges()
{
    m_siege_serial = m_serial;
    m_ring_claims.clear();
    if ((m_settings.siege != Siege_policy::groups) || (m_settings.attack != Attack_policy::oracle)) {
        return;
    }
    const Game_state& state = m_known.get_state();
    std::erase_if(m_siege_blocks, [this](const std::pair<const Tile_coordinate, int>& entry) -> bool { return entry.second <= m_serial; });
    for (std::size_t index = m_sieges.size(); index-- > 0;) {
        Siege_group& group = m_sieges[index];
        std::erase_if(
            group.members,
            [this, &state, &group](const Siege_member& member) -> bool {
                const Unit* const unit = state.find_unit(member.unit);
                if (unit == nullptr) {
                    group.lost += static_cast<double>(m_tiles.get_unit_type(member.type).production_time);
                    return true;
                }
                return (unit->player != m_player) || is_city(m_tiles, *unit); // one that took a city is no loss
            }
        );
        const int age = m_serial - group.start_serial;
        if (has_own_city(m_tiles, state, m_player, group.target)) {
            end_siege(index, &Siege_counts::taken, 0);
        } else if (group.lost > group.worth) {
            end_siege(index, &Siege_counts::given_up, given_up_turns);
        } else if (
            (age > longest_siege) || (group.members.empty() && (age > gather_turns)) ||
            ((group.phase == Siege_phase::gathering) && ((m_serial - group.phase_serial) > (2 * gather_turns)))
        ) {
            end_siege(index, &Siege_counts::dropped, dropped_turns);
        }
    }
    for (int count = static_cast<int>(m_sieges.size()); count < m_settings.siege_groups; ++count) {
        const std::size_t before = m_sieges.size();
        start_siege();
        if (m_sieges.size() == before) {
            break;
        }
    }
    for (Siege_group& group : m_sieges) {
        // A gathering place that an enemy has come to see moves
        if (is_staging() && (group.phase == Siege_phase::gathering) && !is_out_of_sight(group.gather)) {
            const Unit* const home = find_nearest_city(group.target);
            const std::optional<Tile_coordinate> gather = (home != nullptr) ? find_gather_hex(group.target, home->location) : std::nullopt;
            if (gather.has_value()) {
                group.gather = gather.value();
            }
        }
        carry_guns(group); // states whether a carrier is wanted
        recruit(group);
        if ((group.phase == Siege_phase::gathering) && is_ready(group)) {
            group.phase        = Siege_phase::ring;
            group.phase_serial = m_serial;
            ++m_siege_counts.ringed;
        }
        update_ring_turns(group);
    }
}

// Capturers, guns and a carrier for each group, at its gathering place
void Bot::state_siege_demands()
{
    if ((m_settings.siege != Siege_policy::groups) || (m_settings.attack != Attack_policy::oracle)) {
        return;
    }
    if (m_siege_serial != m_serial) {
        update_sieges();
    }
    const unit_t carrier_type = find_siege_carrier();
    for (const Siege_group& group : m_sieges) {
        int fighters = 0;
        int guns     = 0;
        int carriers = 0;
        for (const Siege_member& member : group.members) {
            fighters += (member.role == Siege_role::fighter) ? 1 : 0;
            guns     += (member.role == Siege_role::gun)     ? 1 : 0;
            carriers += (member.role == Siege_role::carrier) ? 1 : 0;
        }
        m_demands.add(
            Production_demand{
                .need = Demand_need::capturer, .count = m_settings.siege_fighters - fighters, .place = group.gather, .priority = fighter_priority, .source = Demand_source::siege
            }
        );
        m_demands.add(
            Production_demand{.need = Demand_need::siege_gun, .count = m_settings.siege_guns - guns, .place = group.gather, .priority = gun_priority, .source = Demand_source::siege}
        );
        if (group.wants_carrier && (carriers == 0) && (carrier_type != Unit_none)) {
            m_demands.add(
                Production_demand{.need = Demand_need::type, .type = carrier_type, .count = 1, .place = group.gather, .priority = gun_priority, .source = Demand_source::siege}
            );
        }
    }
}

// The turns to the ring of the slowest fighter that is near it; with Staging_policy::out_of_sight
void Bot::update_ring_turns(Siege_group& group)
{
    group.ring_turns = 0;
    if (!is_staging() || (group.phase != Siege_phase::ring)) {
        return;
    }
    const Game_state& state = m_known.get_state();
    for (const Siege_member& member : group.members) {
        const Unit* const unit = state.find_unit(member.unit);
        if ((member.role != Siege_role::fighter) || (unit == nullptr) || (unit->carrier != no_unit_id)) {
            continue;
        }
        m_routes.start(state, *unit, m_settings.path_mode, Refuel_place::own_city);
        const std::optional<int> turns = get_way_turns(*unit, group.target);
        if (turns.has_value() && (turns.value() <= sync_turns)) {
            group.ring_turns = std::max(group.ring_turns, turns.value());
        }
    }
}

// The neighbor hex of the city that no other member goes to, the one with the best way first. With Staging_policy::out_of_sight
// a fighter out of sight waits there while the slowest fighter needs more turns, so that they come in together.
auto Bot::step_to_ring(const Unit& unit, const Siege_group& group) -> std::optional<Game_command>
{
    const Game_state& state = m_known.get_state();
    const Unit_type&  type  = m_tiles.get_unit_type(unit.type);
    if (state.map.distance(unit.location, group.target) <= 1) {
        m_ring_claims.emplace_back(unit.id, unit.location);
        return std::nullopt;
    }
    if (is_staging() && (group.ring_turns > 1) && is_out_of_sight(unit.location)) {
        const std::optional<int> turns = get_way_turns(unit, group.target);
        if (turns.has_value() && (turns.value() < group.ring_turns)) {
            return std::nullopt;
        }
    }
    std::optional<Tile_coordinate> best;
    uint64_t                       best_way = std::numeric_limits<uint64_t>::max();
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate position  = state.map.neighbor(group.target, direction);
        const bool            is_claimed = std::any_of(
            m_ring_claims.begin(), m_ring_claims.end(),
            [&unit, position](const std::pair<unit_id_t, Tile_coordinate>& claim) -> bool { return (claim.first != unit.id) && (claim.second == position); }
        );
        const std::optional<uint64_t> way = m_routes.get_weight(position);
        if (!can_enter_terrain(type, position) || has_enemy_at(position) || is_claimed || !way.has_value() || (way.value() >= best_way)) {
            continue;
        }
        best     = position;
        best_way = way.value();
    }
    if (best.has_value()) {
        m_ring_claims.emplace_back(unit.id, best.value());
        const std::optional<Move_command> step = step_along(unit, best.value());
        if (step.has_value()) {
            return step;
        }
    }
    if (!is_gathered(group, unit)) {
        return step_along(unit, group.gather);
    }
    return std::nullopt;
}

// What a member of a group does; not decided for carriers, and while the city is empty, when the capture goals take it
auto Bot::decide_siege(const Unit& unit, bool& out_is_decided) -> std::optional<Game_command>
{
    out_is_decided = false;
    const Siege_group* const  group  = find_siege(unit.id);
    const Siege_member* const member = find_siege_member(unit.id);
    if ((group == nullptr) || (member->role == Siege_role::carrier)) {
        return std::nullopt;
    }
    // An enemy city out of sight is not in the known state, but in the memory
    const bool is_remembered = std::any_of(
        m_enemies.get_notes().begin(), m_enemies.get_notes().end(),
        [this, group](const std::pair<const unit_id_t, Enemy_note>& entry) -> bool {
            return (entry.second.location == group->target) && (m_tiles.get_unit_type(entry.second.type).city_size > 0);
        }
    );
    if (!is_remembered && is_capture_target(group->target)) {
        return std::nullopt;
    }
    // An enemy near that pays to attack comes first
    const std::optional<Approach> approach = plan_approach(unit);
    if (approach.has_value() && (approach->target != group->target) && (m_known.get_state().map.distance(unit.location, approach->target) <= engage_distance)) {
        return std::nullopt;
    }
    out_is_decided = true;
    if (group->phase == Siege_phase::gathering) {
        return wait_for_siege(unit, *group);
    }
    if (member->role == Siege_role::fighter) {
        return step_to_ring(unit, *group);
    }
    // Without a spotter the gun would have to come into its own vision range
    if ((m_settings.gun_position == Gun_position_policy::safe_and_far) && !is_known_to_be_at(unit, group->target)) {
        return wait_for_siege(unit, *group);
    }
    const std::optional<Tile_coordinate> hex = find_firing_hex(unit, group->target, get_gun_position(unit, group->target));
    if (hex.has_value()) {
        if (hex.value() == unit.location) {
            return std::nullopt;
        }
        const std::optional<Move_command> step = step_along(unit, hex.value());
        if (step.has_value()) {
            return step;
        }
    }
    return wait_for_siege(unit, *group);
}

auto Bot::is_kept_back(const Unit_type& type) const -> bool
{
    return (m_settings.gun_use == Gun_use_policy::kept_back) && is_siege_gun(type);
}

// The hex nearest to the gathering place that no remembered enemy reaches and that is not nearer to the city, of these the current one, then the farthest from the city
auto Bot::find_gun_wait_hex(const Unit& unit, const Siege_group& group) -> std::optional<Tile_coordinate>
{
    const Game_state& state       = m_known.get_state();
    const Unit_type&  type        = m_tiles.get_unit_type(unit.type);
    const int         gather_away = state.map.distance(group.gather, group.target);
    const auto is_safe = [this, &state, &unit](const Tile_coordinate position) -> bool {
        const terrain_t terrain = m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(position));
        return (!is_staging() || is_out_of_sight(position)) && (get_threat(unit, position, terrain, m_settings.remembered_turns) <= m_settings.least_value);
    };
    const bool is_behind = (state.map.distance(unit.location, group.gather) <= gather_radius) && (state.map.distance(unit.location, group.target) >= gather_away);
    if (is_behind && is_safe(unit.location)) {
        return unit.location;
    }
    std::optional<Tile_coordinate> best;
    int                            best_away = 0;
    const auto consider = [&](const Tile_coordinate position) -> void {
        const int away = (position == unit.location) ? std::numeric_limits<int>::max() : state.map.distance(position, group.target);
        if ((state.map.distance(position, group.target) < gather_away) || (best.has_value() && (away <= best_away))) {
            return;
        }
        const bool can_stand = (position == unit.location) ||
            (can_enter_terrain(type, position) && !has_enemy_at(position) && m_routes.get_weight(position).has_value() && (count_hex_units(state, position) < max_stack_size));
        if (can_stand && is_safe(position)) {
            best      = position;
            best_away = away;
        }
    };
    // The rings around the gathering place as Map::hex_circle() walks them, without its std::function
    consider(group.gather);
    for (int radius = 1; (radius <= wait_radius) && !best.has_value(); ++radius) {
        Tile_coordinate position = group.gather;
        for (int i = 0; i < radius; ++i) {
            position = state.map.neighbor(position, direction_north);
        }
        for (direction_t direction = direction_first; direction < direction_count; ++direction) {
            for (int i = 0; i < radius; ++i) {
                position = state.map.neighbor(position, static_cast<direction_t>((direction + 2) % direction_count));
                consider(position);
            }
        }
    }
    return best;
}

auto Bot::wait_for_siege(const Unit& unit, const Siege_group& group) -> std::optional<Game_command>
{
    if (is_kept_back(m_tiles.get_unit_type(unit.type))) {
        const std::optional<Tile_coordinate> hex = find_gun_wait_hex(unit, group);
        if (hex.has_value()) {
            return (hex.value() == unit.location) ? std::nullopt : step_along(unit, hex.value());
        }
    }
    if (is_gathered(group, unit) && is_staging() && (unit.location != group.gather) && !is_out_of_sight(unit.location)) {
        return step_along(unit, group.gather);
    }
    return is_gathered(group, unit) ? std::nullopt : step_along(unit, group.gather);
}

} // namespace power_deluxe

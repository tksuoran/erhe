#include "bot.hpp"

#include "player_view.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <limits>

namespace power_deluxe {

namespace {

constexpr double scout_priority   = 35.0; // of the demands of the production plan
constexpr double scout_type_share = 0.75; // of the score of the best scout type, that a unit needs to become a scout
constexpr int    edge_age         = 1000; // turns, that a known hex beside an unknown one counts as unseen
constexpr double enemy_scale      = 6.0;  // hexes; a hex so far from the expected enemy counts half
constexpr int    safe_tries       = 8;    // of the best hexes, whose threat is weighed
constexpr int    scout_spacing    = 4;    // hexes between the targets of two scouts
constexpr int    land_move_cost   = 15;   // of a typical hex
constexpr int    damaged_parts    = 3;    // a scout with less than 2 of 3 of its hit points goes home

}

auto Bot::get_scouts() const -> const std::set<unit_id_t>&
{
    return m_scouts;
}

auto Bot::get_scout_counts() const -> const Scout_counts&
{
    return m_scout_counts;
}

void Bot::note_seen(const Player_view& view)
{
    const int         width  = view.known_terrain.terrain.width();
    const std::size_t count  = view.visible.size();
    if ((m_seen_width != width) || (m_seen_turns.size() != count)) {
        m_seen_width = width;
        m_seen_turns.assign(count, 0);
    }
    for (std::size_t i = 0; i < count; ++i) {
        if (view.visible[i]) {
            m_seen_turns[i] = view.turn;
        }
    }
}

auto Bot::get_seen_turn(const Tile_coordinate position) const -> int
{
    const std::size_t index = static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(m_seen_width));
    return (index < m_seen_turns.size()) ? m_seen_turns[index] : 0;
}

auto Bot::count_scouts_wanted() const -> int
{
    const Game_state& state  = m_known.get_state();
    const int         cities = static_cast<int>(
        std::count_if(state.units.begin(), state.units.end(), [this](const Unit& unit) -> bool { return (unit.player == m_player) && is_city(m_tiles, unit); })
    );
    if (cities == 0) {
        return 0;
    }
    return std::min(m_settings.most_scouts, std::max(1, cities / std::max(1, m_settings.cities_per_scout)));
}

// Losses, then free units of a type that scouts nearly as well as the best one, the best first
void Bot::update_scouts()
{
    m_scout_serial = m_serial;
    if ((m_settings.scouts == Scout_policy::never) || (m_settings.attack != Attack_policy::oracle)) {
        return;
    }
    const Game_state& state = m_known.get_state();
    for (std::set<unit_id_t>::iterator i = m_scouts.begin(); i != m_scouts.end();) {
        const Unit* const unit = state.find_unit(*i);
        if ((unit == nullptr) || (unit->player != m_player)) {
            m_scout_counts.lost += (unit == nullptr) ? 1 : 0;
            m_scout_targets.erase(*i);
            i = m_scouts.erase(i);
        } else {
            ++i;
        }
    }
    const int wanted = count_scouts_wanted();
    if (static_cast<int>(m_scouts.size()) >= wanted) {
        return;
    }
    const unit_t best = choose_scout_type(m_tiles, state, m_player);
    if (best == Unit_none) {
        return;
    }
    const double least_score = scout_type_share * get_scout_score(m_tiles.get_unit_type(best));
    m_recruits.clear();
    for (const Unit& unit : state.units) {
        if (!is_free_for_siege(unit)) {
            continue;
        }
        const double score = get_scout_score(m_tiles.get_unit_type(unit.type));
        if (score >= least_score) {
            m_recruits.emplace_back(-score, unit.id);
        }
    }
    std::stable_sort(
        m_recruits.begin(), m_recruits.end(),
        [](const std::pair<double, unit_id_t>& lhs, const std::pair<double, unit_id_t>& rhs) -> bool { return lhs.first < rhs.first; }
    );
    for (const std::pair<double, unit_id_t>& recruit : m_recruits) {
        if (static_cast<int>(m_scouts.size()) >= wanted) {
            break;
        }
        m_scouts.insert(recruit.second);
        m_goals.erase(recruit.second);
        ++m_scout_counts.recruited;
    }
}

// The scouts that are missing, of the best type that the technology allows
void Bot::state_scout_demands()
{
    if ((m_settings.scouts == Scout_policy::never) || (m_settings.attack != Attack_policy::oracle)) {
        return;
    }
    if (m_scout_serial != m_serial) {
        update_scouts();
    }
    const unit_t type = choose_scout_type(m_tiles, m_known.get_state(), m_player);
    if (type == Unit_none) {
        return;
    }
    m_demands.add(
        Production_demand{
            .need = Demand_need::type, .type = type, .count = count_scouts_wanted() - static_cast<int>(m_scouts.size()), .priority = scout_priority, .source = Demand_source::scout
        }
    );
}

// The remembered enemy city nearest to the position, else the nearest remembered enemy
auto Bot::find_expected_enemy(const Tile_coordinate position) const -> std::optional<Tile_coordinate>
{
    const Map&                     map = m_known.get_state().map;
    std::optional<Tile_coordinate> best;
    bool                           is_best_city  = false;
    int                            best_distance = std::numeric_limits<int>::max();
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies.get_notes()) {
        const bool is_enemy_city = m_tiles.get_unit_type(entry.second.type).city_size > 0;
        const int  distance      = map.distance(position, entry.second.location);
        if ((is_enemy_city && !is_best_city) || ((is_enemy_city == is_best_city) && (distance < best_distance))) {
            best          = entry.second.location;
            is_best_city  = is_enemy_city;
            best_distance = distance;
        }
    }
    return best;
}

auto Bot::is_threatened_at(const Unit& unit, const Tile_coordinate position) -> bool
{
    const terrain_t terrain = m_tiles.get_terrain_from_tile(m_known.get_state().map.get_terrain_tile(position));
    return get_threat(unit, position, terrain, m_settings.remembered_turns) > m_settings.least_value;
}

// The hexes unseen for longest, the edge of the known map first, near the expected enemy, with a short way, out of reach of the enemies
auto Bot::find_scout_target(const Unit& unit) -> std::optional<Tile_coordinate>
{
    const std::map<unit_id_t, Scout_target>::const_iterator cached = m_scout_targets.find(unit.id);
    if (
        (cached != m_scout_targets.end()) && (cached->second.serial == m_serial) && (cached->second.target != unit.location) &&
        !m_blacklist.contains(std::pair<unit_id_t, Tile_coordinate>{unit.id, cached->second.target})
    ) {
        return cached->second.target;
    }
    const Game_state&                    state    = m_known.get_state();
    const Known_terrain&                 known    = state.known_terrain[m_player];
    const Unit_type&                     type     = m_tiles.get_unit_type(unit.type);
    const Mode_values                    values   = get_mode_values(type, unit.mode);
    const double                         steps    = std::max(1.0, is_aircraft(type) ? static_cast<double>(values.move_points) : (static_cast<double>(values.move_points) / land_move_cost));
    const std::optional<Tile_coordinate> expected = find_expected_enemy(unit.location);
    m_scout_candidates.clear();
    for (coordinate_t y = 0; y < state.map.height(); ++y) {
        for (coordinate_t x = 0; x < state.map.width(); ++x) {
            const Tile_coordinate position{x, y};
            if ((position == unit.location) || !known.is_known(position) || !can_enter_terrain(type, position) || !m_routes.get_weight(position).has_value()) {
                continue;
            }
            const int age = (m_turn - get_seen_turn(position)) + (is_frontier(position) ? edge_age : 0);
            if (age <= 0) {
                continue;
            }
            const double nearness = expected.has_value() ? (1.0 / (1.0 + (static_cast<double>(state.map.distance(position, expected.value())) / enemy_scale))) : 1.0;
            const double turns    = static_cast<double>(state.map.distance(unit.location, position)) / steps;
            m_scout_candidates.emplace_back(-(static_cast<double>(age) * nearness / (1.0 + turns)), position);
        }
    }
    std::stable_sort(
        m_scout_candidates.begin(), m_scout_candidates.end(),
        [](const std::pair<double, Tile_coordinate>& lhs, const std::pair<double, Tile_coordinate>& rhs) -> bool { return lhs.first < rhs.first; }
    );
    int tries = 0;
    for (const std::pair<double, Tile_coordinate>& candidate : m_scout_candidates) {
        const Tile_coordinate position = candidate.second;
        if (is_blacklisted(unit.id, position) || has_enemy_at(position)) {
            continue;
        }
        const bool is_near_other = std::any_of(
            m_scout_targets.begin(), m_scout_targets.end(),
            [this, &state, &unit, position](const std::pair<const unit_id_t, Scout_target>& entry) -> bool {
                return (entry.first != unit.id) && (entry.second.serial == m_serial) && (state.map.distance(entry.second.target, position) < scout_spacing);
            }
        );
        if (is_near_other) {
            continue;
        }
        if (++tries > safe_tries) {
            break;
        }
        if (!is_threatened_at(unit, position)) {
            m_scout_targets.insert_or_assign(unit.id, Scout_target{.target = position, .serial = m_serial});
            return position;
        }
    }
    m_scout_targets.erase(unit.id);
    return std::nullopt;
}

// A scout repairs at home, takes a free city next to it, and goes to its target while the next step is out of reach of the enemies
auto Bot::decide_scout(const Unit& unit, bool& out_is_decided) -> std::optional<Game_command>
{
    out_is_decided = false;
    if (!m_scouts.contains(unit.id)) {
        return std::nullopt;
    }
    const Game_state& state      = m_known.get_state();
    const Unit_type&  type       = m_tiles.get_unit_type(unit.type);
    const bool        is_in_city = has_own_city(m_tiles, state, m_player, unit.location);
    out_is_decided = true;
    if (is_in_city && (unit.hit_points < type.hit_points)) {
        return std::nullopt; // until it is repaired
    }
    if (!is_in_city && ((unit.hit_points * damaged_parts) < (type.hit_points * (damaged_parts - 1)))) {
        const std::optional<Move_command> step = step_home(unit);
        if (step.has_value()) {
            return step;
        }
    }
    if (is_capturer(type)) {
        const std::optional<Move_command> capture_step = step_to_free_city(unit);
        if (capture_step.has_value()) {
            return capture_step;
        }
    }
    if (!is_in_city && is_threatened_at(unit, unit.location)) {
        const std::optional<Move_command> step = step_home(unit);
        if (step.has_value() && !is_threatened_at(unit, step->target)) {
            return step;
        }
    }
    for (int attempt = 0; attempt < 2; ++attempt) {
        const std::optional<Tile_coordinate> target = find_scout_target(unit);
        if (!target.has_value()) {
            out_is_decided = false;
            return std::nullopt;
        }
        const std::optional<Move_command> step = step_along(unit, target.value());
        if (step.has_value() && !is_threatened_at(unit, step->target)) {
            return step;
        }
        forget_goal(unit, target.value());
        m_scout_targets.erase(unit.id);
    }
    return std::nullopt;
}

} // namespace power_deluxe

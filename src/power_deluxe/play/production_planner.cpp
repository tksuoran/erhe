#include "production_planner.hpp"

#include "building.hpp"
#include "combat.hpp"
#include "enemy_memory.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "production_demands.hpp"
#include "region_map.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace power_deluxe {

namespace {

constexpr double fight_turns         = 3.0;  // how long a unit is expected to find fights, in turns
constexpr int    typical_move_cost   = 15;
constexpr double exposed_share       = 0.5;  // of the fights of a unit that keeps its distance, the ones in which it is attacked
constexpr double smallest_loss       = 0.01;

}

auto is_capturer(const Unit_type& unit_type) -> bool
{
    return (unit_type.battle_type == Battle_type::bit_ground) && (unit_type.fuel == 0) && (unit_type.city_attack_modifier > 0) && (unit_type.city_size == 0);
}

auto is_bot_capturer(const Unit_type& unit_type, const Gun_use_policy gun_use) -> bool
{
    return is_capturer(unit_type) && ((gun_use == Gun_use_policy::like_capturers) || !is_siege_gun(unit_type));
}

auto is_submarine(const Unit_type& unit_type) -> bool
{
    return has_low_mode(unit_type) && ((unit_type.move_type_bits & (1u << Movement_type::bit_underwater)) != 0u);
}

auto is_city_defender(const Unit_type& unit_type) -> bool
{
    return (unit_type.city_size == 0) && ((unit_type.flags & (1u << Unit_flags::bit_city_defense)) != 0u);
}

Production_planner::Production_planner(const Tiles& tiles, const Bot_settings& settings)
    : m_tiles   {tiles}
    , m_settings{settings}
    , m_oracle  {tiles}
{
}

// A submarine fights dived
auto Production_planner::get_mode(const Unit_type& type) const -> Unit_mode
{
    return ((m_settings.stealth == Stealth_policy::when_it_pays) && is_submarine(type)) ? Unit_mode::low : Unit_mode::normal;
}

auto Production_planner::get_worth(const Unit_type& type) const -> double
{
    return (type.city_size > 0) ? m_settings.city_worth : static_cast<double>(type.production_time);
}

auto Production_planner::get_bias(const Unit_type& type) const -> double
{
    if (is_aircraft(type)) {
        return m_settings.air_bias;
    }
    if ((type.battle_type == Battle_type::bit_sea) || (type.battle_type == Battle_type::bit_underwater)) {
        return m_settings.sea_bias;
    }
    if (is_siege_gun(type)) {
        return m_settings.gun_bias;
    }
    const bool is_light = (type.move_type_bits & (1u << Movement_type::bit_light_ground)) != 0u;
    return is_light ? m_settings.infantry_bias : m_settings.armor_bias;
}

auto Production_planner::get_loss(const Duel_side_state& side, const Unit_type& type) const -> double
{
    const double kept = side.expected_hit_points / static_cast<double>(type.hit_points);
    return get_worth(type) * std::max(0.0, 1.0 - kept);
}

auto Production_planner::get_exchange(const unit_t type, const unit_t enemy_type, const terrain_t enemy_terrain, const Production_need need) -> const Exchange&
{
    const std::tuple<unit_t, unit_t, terrain_t, Production_need> key{type, enemy_type, enemy_terrain, need};
    const std::map<std::tuple<unit_t, unit_t, terrain_t, Production_need>, Exchange>::const_iterator i = m_exchanges.find(key);
    if (i != m_exchanges.end()) {
        return i->second;
    }
    Exchange&         exchange   = m_exchanges[key];
    const Unit_type&  own_info   = m_tiles.get_unit_type(type);
    const Unit_type&  enemy_info = m_tiles.get_unit_type(enemy_type);
    const Unit_mode   own_mode   = get_mode(own_info);
    Battle_unit       own        = make_new_battle_unit(m_tiles, type);
    own.mode = own_mode;
    const Battle_unit enemy      = make_new_battle_unit(m_tiles, enemy_type);
    if (need != Production_need::defender) {
        m_oracle.predict(Duel{.attacker = own, .defender = enemy, .attacker_terrain = Terrain_default, .defender_terrain = enemy_terrain}, m_prediction);
        exchange.destroyed += get_loss(m_prediction.get_result().defender, enemy_info);
        exchange.lost      += get_loss(m_prediction.get_result().attacker, own_info);
    }
    if (enemy_info.city_size == 0) {
        const terrain_t own_terrain = (need == Production_need::defender) ? enemy_terrain : Terrain_default;
        m_oracle.predict(Duel{.attacker = enemy, .defender = own, .attacker_terrain = Terrain_default, .defender_terrain = own_terrain}, m_prediction);
        exchange.reply_destroyed = get_loss(m_prediction.get_result().attacker, enemy_info);
        exchange.reply_lost      = get_loss(m_prediction.get_result().defender, own_info);
        exchange.destroyed += exchange.reply_destroyed;
        exchange.lost      += exchange.reply_lost;
    }
    if ((m_settings.fire == Fire_policy::when_it_pays) && (need != Production_need::defender) && has_ranged_attack(own_info, own_mode)) {
        m_oracle.predict(
            Duel{
                .attacker         = own,
                .defender         = enemy,
                .attacker_terrain = Terrain_default,
                .defender_terrain = enemy_terrain,
                .kind             = Attack_kind::ranged,
                .shots            = get_shots_in_turn(own_info, own_mode)
            },
            m_prediction
        );
        exchange.shot = get_loss(m_prediction.get_result().defender, enemy_info);
    }
    return exchange;
}

// The same as get_return() for a unit that fires from a distance and is attacked now and then
auto Production_planner::get_fire_return(const Unit_type& type, const Exchange& exchange) const -> double
{
    if (exchange.shot <= 0.0) {
        return 0.0;
    }
    const double turns_of_ammunition = (type.ranged_attack_ammo > 0)
        ? (static_cast<double>(type.ranged_attack_ammo) / static_cast<double>(get_shots_in_turn(type, get_mode(type))))
        : fight_turns;
    const double destroyed = exchange.shot + (exposed_share * exchange.reply_destroyed);
    const double lost      = exposed_share * exchange.reply_lost;
    return std::min(
        std::min(fight_turns, turns_of_ammunition) * destroyed / static_cast<double>(type.production_time),
        destroyed / std::max(lost, smallest_loss)
    );
}

// What a unit destroys for its production time until it is lost, or until it finds no more fights
auto Production_planner::get_return(const unit_t type_id, const Opponent& opponent, const Production_need need) -> double
{
    const Unit_type& type        = m_tiles.get_unit_type(type_id);
    const Exchange&  exchange    = get_exchange(type_id, opponent.type, opponent.terrain, need);
    const int        move_points = get_mode_values(type, get_mode(type)).move_points;
    const double     attacks     = static_cast<double>(is_aircraft(type) ? move_points : std::max(1, move_points / typical_move_cost));
    const double     fights      = fight_turns * attacks;
    const double     close       = std::min(
        fights * exchange.destroyed / static_cast<double>(type.production_time),
        exchange.destroyed / std::max(exchange.lost, smallest_loss)
    );
    return std::max(close, get_fire_return(type, exchange));
}

void Production_planner::gather_opponents(const Game_state& state, const int player, const Enemy_memory& enemies)
{
    m_opponents.clear();
    for (const std::pair<const unit_id_t, Enemy_note>& entry : enemies.get_notes()) {
        const Enemy_note& note    = entry.second;
        const terrain_t   terrain = is_city_terrain(m_tiles, state.map, note.location)
            ? m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(note.location))
            : Terrain_default;
        std::vector<Opponent>::iterator i = std::find_if(
            m_opponents.begin(),
            m_opponents.end(),
            [&note, terrain](const Opponent& opponent) -> bool { return (opponent.type == note.type) && (opponent.terrain == terrain); }
        );
        if (i == m_opponents.end()) {
            m_opponents.push_back(Opponent{.type = note.type, .terrain = terrain});
            i = m_opponents.end() - 1;
        }
        i->weight += get_worth(m_tiles.get_unit_type(note.type));
        i->locations.push_back(note.location);
    }
    if (!m_opponents.empty()) {
        return;
    }
    const int technology = get_usable_technology(state.players[player].technology, state.parameters.technology_factor);
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type_id) {
        const Unit_type& type = m_tiles.get_unit_type(type_id);
        if (can_be_produced(type) && (type.tech_level <= technology) && (type.hit_points > 0)) {
            m_opponents.push_back(Opponent{.type = type_id, .terrain = Terrain_default, .weight = 10.0});
        }
    }
}

// The own units, and what the other cities make, answer a part of the enemies already, so that the cities together build
// a mixed army and not one of a single type
void Production_planner::weigh_opponents(const Game_state& state, const int player, const unit_id_t chosen_city)
{
    for (Opponent& opponent : m_opponents) {
        double answered = 0.0;
        for (const Unit& unit : state.units) {
            if (unit.player != player) {
                continue;
            }
            const bool   is_city_unit = m_tiles.get_unit_type(unit.type).city_size > 0;
            const bool   counts_plan  = (m_settings.production_plan == Production_plan::all_cities) && (unit.id != chosen_city);
            const unit_t type_id      = is_city_unit ? (counts_plan ? unit.production : Unit_none) : unit.type;
            if (type_id == Unit_none) {
                continue;
            }
            const Unit_type& type   = m_tiles.get_unit_type(type_id);
            const double     result = get_return(type_id, opponent, Production_need::counter);
            answered += (result > 1.0) ? static_cast<double>(type.production_time) : 0.0;
        }
        opponent.weight *= opponent.weight / (opponent.weight + answered);
    }
}

// The share of the opponents that the type can come next to from the city, or of the map while none was seen
auto Production_planner::get_reach(
    const Game_state&     state,
    const int             player,
    const Tile_coordinate location,
    const Unit_type&      type,
    const Opponent&       opponent,
    Region_map&           regions
) const -> double
{
    const std::optional<int> region = regions.find_region(state, player, type.move_type_bits, location);
    if (!region.has_value()) {
        return 0.0;
    }
    if (opponent.locations.empty()) {
        return regions.get_share(state, player, type.move_type_bits, region.value());
    }
    const std::ptrdiff_t reached_count = std::count_if(
        opponent.locations.begin(),
        opponent.locations.end(),
        [&](const Tile_coordinate target) -> bool {
            const bool is_too_far = is_aircraft(type) && ((2 * state.map.distance(location, target)) > type.fuel);
            return !is_too_far && regions.can_come_next_to(state, player, type.move_type_bits, location, target);
        }
    );
    return static_cast<double>(reached_count) / static_cast<double>(opponent.locations.size());
}

auto Production_planner::get_score(const Game_state& state, const int player, const Tile_coordinate location, const unit_t type_id, Region_map& regions) -> double
{
    double score = 0.0;
    for (const Opponent& opponent : m_opponents) {
        const double reach = get_reach(state, player, location, m_tiles.get_unit_type(type_id), opponent, regions);
        score += (reach > 0.0) ? (reach * opponent.weight * get_return(type_id, opponent, Production_need::counter)) : 0.0;
    }
    return score;
}

void Production_planner::start_unit_values(const Game_state& state, const int player, const Enemy_memory& enemies)
{
    gather_opponents(state, player, enemies);
    weigh_opponents(state, player, no_unit_id);
}

auto Production_planner::get_unit_value(const Game_state& state, const int player, const unit_t type, const Tile_coordinate location, Region_map& regions) -> double
{
    return get_score(state, player, location, type, regions) * static_cast<double>(m_tiles.get_unit_type(type).production_time);
}

auto Production_planner::choose(
    const Game_state&        state,
    const int                player,
    const Unit&              city,
    const Enemy_memory&      enemies,
    Region_map&              regions,
    const Production_need    need,
    const Production_measure measure
) -> unit_t
{
    gather_opponents(state, player, enemies);
    weigh_opponents(state, player, city.id);
    const int       technology   = get_usable_technology(state.players[player].technology, state.parameters.technology_factor);
    const terrain_t city_terrain = m_tiles.get_terrain_from_tile(state.map.get_terrain_tile(city.location));
    // What the other cities make, so that the cities spread the types among them
    m_other_products.clear();
    int other_city_count = 0;
    for (const Unit& unit : state.units) {
        if ((unit.player == player) && (unit.id != city.id) && (m_tiles.get_unit_type(unit.type).city_size > 0)) {
            ++other_city_count;
            ++m_other_products[unit.production];
        }
    }
    const auto serves_need = [&](const unit_t type_id) -> bool {
        const Unit_type& type = m_tiles.get_unit_type(type_id);
        if (!can_be_produced_at(m_tiles, state.map, type, city.location) || (type.hit_points <= 0) || (type.tech_level > technology) || (type.cargo_space > 0)) {
            return false;
        }
        if (((need == Production_need::capturer) && !is_bot_capturer(type, m_settings.gun_use)) || ((need == Production_need::defender) && !is_city_defender(type))) {
            return false;
        }
        const bool builds = can_build(type, Building::road) || can_build(type, Building::field) || can_build(type, Building::bridge);
        if (builds && ((need == Production_need::army) || ((need == Production_need::defender) && (m_settings.garrison != Garrison_policy::when_threatened)))) {
            return false; // a garrison stays, and a builder does not
        }
        return (need != Production_need::land_counter) || (type.battle_type == Battle_type::bit_ground);
    };
    // A product that serves the need is changed only where the change loses no progress (rule R6), such as when a unit is
    // finished; a defender is wanted at once
    const bool keeps_progress = (m_settings.product_change == Product_change_policy::clearly_better) && (need != Production_need::defender) &&
        (city.production != Unit_none) && serves_need(city.production);
    unit_t          best         = Unit_none;
    double          best_score   = 0.0;
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(m_tiles.get_unit_type_count()); ++type_id) {
        if (!serves_need(type_id)) {
            continue;
        }
        const Unit_type& type = m_tiles.get_unit_type(type_id);
        double score = 0.0;
        if (need == Production_need::defender) {
            for (const Opponent& opponent : m_opponents) {
                const bool is_city_opponent = m_tiles.get_unit_type(opponent.type).city_size > 0;
                if (!is_city_opponent) {
                    score += opponent.weight * get_return(type_id, Opponent{.type = opponent.type, .terrain = city_terrain}, need);
                }
            }
        } else {
            score = get_score(state, player, city.location, type_id, regions);
        }
        score *= (measure == Production_measure::per_unit) ? static_cast<double>(type.production_time) : 1.0;
        score *= ((need == Production_need::defender) || (need == Production_need::capturer)) ? 1.0 : get_bias(type);
        // The progress that a change of the product loses (rule R6) is paid on top of the production time
        const int lost_progress = city.production_progress - get_kept_progress(m_tiles, city, type_id);
        if (keeps_progress && (lost_progress > 0) && (type_id != city.production)) {
            continue;
        }
        const int time          = std::max(1, get_production_time(m_tiles, state.map, city, type_id, state.parameters.production_factor));
        score *= static_cast<double>(time) / static_cast<double>(time + lost_progress);
        if ((m_settings.production_plan == Production_plan::all_cities) && (need != Production_need::defender) && (other_city_count > 0)) {
            const std::map<unit_t, int>::const_iterator same  = m_other_products.find(type_id);
            const double                                share = (same != m_other_products.end()) ? (static_cast<double>(same->second) / static_cast<double>(other_city_count)) : 0.0;
            score /= 1.0 + (m_settings.product_spread * share);
        }
        // Scores move with each enemy that is seen; the product changes only for a clearly better one
        const bool is_kept = (m_settings.product_change == Product_change_policy::clearly_better) && (type_id == city.production);
        score *= is_kept ? m_settings.product_keep_ratio : 1.0;
        if (score > best_score) {
            best       = type_id;
            best_score = score;
        }
    }
    return best;
}

} // namespace power_deluxe

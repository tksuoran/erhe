#include "danger_map.hpp"

#include "combat.hpp"
#include "enemy_memory.hpp"
#include "game_state.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace hextiles {

namespace {

constexpr int land_move_cost   = 15; // typical ones, for how far an enemy comes in a round
constexpr int sea_move_cost    = 20;
constexpr int remembered_turns = 1;  // an enemy that was seen earlier can be anywhere

[[nodiscard]] auto get_steps_in_round(const Unit_type& type, const Unit_mode mode) -> int
{
    const int  move_points = get_mode_values(type, mode).move_points;
    const bool is_ship     = (type.battle_type == Battle_type::bit_sea) || (type.battle_type == Battle_type::bit_underwater);
    return is_aircraft(type) ? move_points : (move_points / (is_ship ? sea_move_cost : land_move_cost));
}

}

Danger_map::Danger_map(const Tiles& tiles)
    : m_tiles  {tiles}
    , m_regions{tiles}
    , m_oracle {tiles}
{
}

void Danger_map::start(const Game_state& state, const int player, const Enemy_memory& enemies)
{
    m_state        = &state;
    m_player       = player;
    m_enemies      = &enemies;
    m_danger_count = 0;
    m_regions.clear();
}

auto Danger_map::get_index(const Tile_coordinate position) const -> std::size_t
{
    return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(m_state->map.width()));
}

auto Danger_map::get_chance(const Enemy_note& enemy, const unit_t victim, const Attack_kind kind) -> double
{
    const std::tuple<unit_t, Unit_mode, unit_t, Attack_kind> key{enemy.type, enemy.mode, victim, kind};
    const std::map<std::tuple<unit_t, Unit_mode, unit_t, Attack_kind>, double>::const_iterator existing = m_chances.find(key);
    if (existing != m_chances.end()) {
        return existing->second;
    }
    Duel duel{
        .attacker         = make_new_battle_unit(m_tiles, enemy.type),
        .defender         = make_new_battle_unit(m_tiles, victim),
        .attacker_terrain = Terrain_default,
        .defender_terrain = Terrain_default,
        .kind             = kind,
        .shots            = (kind == Attack_kind::ranged) ? get_shots_in_round(m_tiles.get_unit_type(enemy.type), enemy.mode) : 1
    };
    duel.attacker.mode = enemy.mode;
    m_oracle.predict(duel, m_prediction);
    const double chance = m_prediction.get_result().defender.destroyed;
    m_chances[key] = chance;
    return chance;
}

void Danger_map::add_enemy(const Enemy_note& enemy, Dangers& dangers)
{
    const Unit_type& type  = m_tiles.get_unit_type(enemy.type);
    const int        steps = get_steps_in_round(type, enemy.mode);
    const int        range = has_ranged_attack(type, enemy.mode) ? get_mode_values(type, enemy.mode).range : 0;
    const double     close = get_chance(enemy, dangers.type, Attack_kind::close);
    const double     shot  = (range > 0) ? get_chance(enemy, dangers.type, Attack_kind::ranged) : 0.0;
    const Map&       map   = m_state->map;
    const int        reach = std::min(steps + std::max(1, range), (std::min(map.width(), map.height()) - 1) / 2); // each hex once
    const auto       add   = [&](const Tile_coordinate position) -> void {
        const int  distance = map.distance(position, enemy.location);
        const bool can_come = (distance <= (steps + 1)) && m_regions.can_come_next_to(*m_state, m_player, type.move_type_bits, enemy.location, position);
        const bool can_fire = (range > 0) && (distance <= (steps + range));
        const double chance = std::max(can_come ? close : 0.0, can_fire ? shot : 0.0);
        double&      value  = dangers.values[get_index(position)];
        value = 1.0 - ((1.0 - value) * (1.0 - chance));
        dangers.has_any = dangers.has_any || (chance > 0.0);
    };
    map.hex_circle(enemy.location, 0, reach, [&add](const Tile_coordinate position) -> void { add(position); });
}

auto Danger_map::find_dangers(const unit_t type) -> const Dangers&
{
    for (std::size_t i = 0; i < m_danger_count; ++i) {
        if (m_dangers[i].type == type) {
            return m_dangers[i];
        }
    }
    if (m_danger_count == m_dangers.size()) {
        m_dangers.emplace_back();
    }
    Dangers& dangers = m_dangers[m_danger_count++];
    dangers.type    = type;
    dangers.has_any = false;
    dangers.values.assign(static_cast<std::size_t>(m_state->map.width()) * static_cast<std::size_t>(m_state->map.height()), 0.0);
    if (m_state->turn < m_state->parameters.protection_turn_count) {
        return dangers; // nobody attacks before the next own round
    }
    for (const std::pair<const unit_id_t, Enemy_note>& entry : m_enemies->get_notes()) {
        const bool is_city_note = m_tiles.get_unit_type(entry.second.type).city_size > 0;
        if (!is_city_note && ((m_state->turn - entry.second.turn) <= remembered_turns)) {
            add_enemy(entry.second, dangers);
        }
    }
    return dangers;
}

auto Danger_map::get_dangers(const unit_t type) -> const std::vector<double>&
{
    return find_dangers(type).values;
}

auto Danger_map::has_danger(const unit_t type) -> bool
{
    return find_dangers(type).has_any;
}

auto Danger_map::get_danger(const unit_t type, const Tile_coordinate position) -> double
{
    return get_dangers(type)[get_index(position)];
}

} // namespace hextiles

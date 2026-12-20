#include "known_state.hpp"

#include "player_view.hpp"
#include "tiles.hpp"

#include <algorithm>

namespace hextiles {

namespace {

constexpr int new_unit_experience = 10;

void set_parameters(const Public_parameters& from, Game_parameters& to)
{
    to.seed                  = 0;
    to.coastal_city_count    = from.coastal_city_count;
    to.land_city_count       = from.land_city_count;
    to.minimum_city_distance = from.minimum_city_distance;
    to.starting_city_count   = from.starting_city_count;
    to.protection_turn_count = from.protection_turn_count;
    to.starting_technology   = from.starting_technology;
    to.technology_factor     = from.technology_factor;
    to.production_factor     = from.production_factor;
    to.max_turn_count        = from.max_turn_count;
    to.enemy_health          = from.enemy_health;
    to.production_rule       = from.production_rule;
    to.progress_rule         = from.progress_rule;
}

}

void Known_state::update(const Tiles& tiles, const Player_view& view)
{
    m_player = view.player;
    set_parameters(view.parameters, m_state.parameters);
    m_state.map            = view.known_terrain.terrain;
    m_state.turn           = view.turn;
    m_state.round          = view.round;
    m_state.current_player = view.current_player;
    m_state.winner         = view.winner;

    m_state.players.resize(view.players.size());
    m_state.known_terrain.resize(view.players.size()); // those of the other players stay empty
    for (std::size_t player = 0; player < view.players.size(); ++player) {
        m_state.players[player].name       = view.players[player].name;
        m_state.players[player].eliminated = view.players[player].eliminated;
        m_state.players[player].technology = 0;
    }
    m_state.players[view.player].technology = view.technology;
    m_state.known_terrain[view.player]      = view.known_terrain;

    m_state.units = view.own_units;
    for (const Enemy_unit& enemy : view.enemy_units) {
        const Unit_type& unit_type = tiles.get_unit_type(enemy.type);
        m_state.units.push_back(
            Unit{
                .id              = enemy.id,
                .player          = enemy.player,
                .type            = enemy.type,
                .location        = enemy.location,
                .experience      = new_unit_experience,
                .hit_points      = enemy.hit_points.value_or(unit_type.hit_points),
                .terrain_defense = unit_type.terrain_defense,
                .fuel            = unit_type.fuel,
                .move_points     = get_mode_values(unit_type, enemy.mode).move_points,
                .ammunition      = unit_type.ranged_attack_ammo,
                .mode            = enemy.mode
            }
        );
    }
    std::sort(m_state.units.begin(), m_state.units.end(), [](const Unit& lhs, const Unit& rhs) -> bool { return lhs.id < rhs.id; });
}

auto Known_state::get_state() const -> const Game_state&
{
    return m_state;
}

auto Known_state::check(const Tiles& tiles, const Game_command& command) -> Command_result
{
    m_scratch = m_state;
    return try_command(tiles, m_scratch, m_player, command, m_events);
}

} // namespace hextiles

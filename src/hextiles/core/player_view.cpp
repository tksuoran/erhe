#include "player_view.hpp"

#include "tiles.hpp"
#include "vision.hpp"

#include <algorithm>
#include <array>

namespace hextiles {

auto get_public_parameters(const Game_parameters& parameters) -> Public_parameters
{
    return Public_parameters{
        .coastal_city_count    = parameters.coastal_city_count,
        .land_city_count       = parameters.land_city_count,
        .minimum_city_distance = parameters.minimum_city_distance,
        .starting_city_count   = parameters.starting_city_count,
        .protection_turn_count = parameters.protection_turn_count,
        .starting_technology   = parameters.starting_technology,
        .technology_factor     = parameters.technology_factor,
        .production_factor     = parameters.production_factor,
        .max_turn_count        = parameters.max_turn_count,
        .enemy_health          = parameters.enemy_health,
        .production_rule       = parameters.production_rule,
        .progress_rule         = parameters.progress_rule
    };
}

auto Player_view::get_tile_index(const Tile_coordinate position) const -> std::size_t
{
    return
        static_cast<std::size_t>(position.x) +
        (static_cast<std::size_t>(position.y) * static_cast<std::size_t>(known_terrain.terrain.width()));
}

auto Player_view::is_visible(const Tile_coordinate position) const -> bool
{
    return known_terrain.terrain.contains(position) && visible[get_tile_index(position)];
}

auto Player_view::find_own_unit(const unit_id_t id) const -> const Unit*
{
    const std::vector<Unit>::const_iterator i = std::find_if(
        own_units.begin(),
        own_units.end(),
        [id](const Unit& unit) -> bool { return unit.id == id; }
    );
    return (i != own_units.end()) ? &*i : nullptr;
}

auto Player_view::find_enemy_unit(const unit_id_t id) const -> const Enemy_unit*
{
    const std::vector<Enemy_unit>::const_iterator i = std::find_if(
        enemy_units.begin(),
        enemy_units.end(),
        [id](const Enemy_unit& unit) -> bool { return unit.id == id; }
    );
    return (i != enemy_units.end()) ? &*i : nullptr;
}

auto Player_view::get_city_name(const Tile_coordinate position) const -> const std::string&
{
    static const std::string no_name;
    for (const Unit& unit : own_units) {
        if ((unit.location == position) && !unit.name.empty()) {
            return unit.name;
        }
    }
    const std::string* const name = find_city_name(city_names, position);
    return (name != nullptr) ? *name : no_name;
}

auto get_win_reason(const Player_view& view) -> Win_reason
{
    const auto is_living = [](const Public_player& player) -> bool { return !player.eliminated; };
    return get_win_reason(view.winner, static_cast<int>(std::count_if(view.players.begin(), view.players.end(), is_living)));
}

auto make_empty_view(
    const int                          player,
    const int                          width,
    const int                          height,
    const Public_parameters&           parameters,
    const std::span<const std::string> player_names
) -> Player_view
{
    Player_view view;
    view.player     = player;
    view.parameters = parameters;
    for (const std::string& name : player_names) {
        view.players.push_back(Public_player{.name = name});
    }
    view.known_terrain.reset(width, height);
    view.visible.assign(view.known_terrain.known.size(), false);
    return view;
}

namespace {

[[nodiscard]] auto has_player(const uint32_t mask, const int player) -> bool
{
    return (mask & (1u << static_cast<uint32_t>(player))) != 0u;
}

// A player learns of each of the two hexes only what it sees there or owns there
[[nodiscard]] auto reduce_battle(const Game_event& event, const int player) -> std::optional<Known_event>
{
    const bool is_owner    = event.player == player;
    const bool is_opponent = event.other_player == player;
    const bool sees_unit   = is_owner || has_player(event.seen_by, player);
    const auto sees_side   = [&event, player](const Battle_side_index side) -> bool {
        return std::any_of(
            event.participants.begin(),
            event.participants.end(),
            [side, player](const Battle_participant& participant) -> bool { return (participant.side == side) && has_player(participant.seen_by, player); }
        );
    };
    const bool knows_attacker = sees_unit || sees_side(Battle_side_index::attacker);
    const bool is_shot        = event.type == Event_type::ranged_attack;
    const bool sees_defender  = sees_side(Battle_side_index::defender);
    const bool knows_defender = (is_owner && !is_shot) || is_opponent || sees_defender;
    if (!knows_attacker && !knows_defender) {
        return std::nullopt;
    }

    Known_event known{.type = event.type, .cause = event.cause};
    if (sees_unit) {
        known.unit      = event.unit;
        known.unit_type = event.unit_type;
    }
    if (knows_attacker) {
        known.location = event.location;
    }
    // Who fires from out of sight stays unknown; who comes next to a unit to attack it does not
    if (knows_attacker || (is_opponent && (event.type == Event_type::attack))) {
        known.player = event.player;
    }
    if (knows_defender) {
        known.other_player = event.other_player;
    }
    // Who fires knows where, but not that somebody unseen is there
    if (knows_defender || is_owner) {
        known.other_location = event.other_location;
    }

    std::array<int, max_battle_participant_count> known_index{};
    for (std::size_t i = 0; i < event.participants.size(); ++i) {
        const Battle_participant& participant = event.participants[i];
        const bool                is_seen     = has_player(participant.seen_by, player);
        known_index.at(i) = is_seen ? static_cast<int>(known.participants.size()) : unseen_participant;
        if (is_seen) {
            known.participants.push_back(Battle_participant{.unit = participant.unit, .unit_type = participant.unit_type, .side = participant.side});
        }
    }
    for (const Strike& strike : event.strikes) {
        const int target = known_index.at(static_cast<std::size_t>(strike.target));
        if (target != unseen_participant) {
            known.strikes.push_back(
                Strike{
                    .striker = known_index.at(static_cast<std::size_t>(strike.striker)),
                    .target  = target,
                    .damage  = (is_owner || is_opponent) ? strike.damage : unknown_damage
                }
            );
        }
    }
    return known;
}

}

auto reduce_event(const Game_event& event, const int player) -> std::optional<Known_event>
{
    if (is_battle(event.type)) {
        return reduce_battle(event, player);
    }
    Known_event known{.type = event.type, .cause = event.cause, .player = event.player};
    if ((event.type == Event_type::player_eliminated) || (event.type == Event_type::game_won)) {
        return known; // for everybody, with the cause
    }

    if (event.type == Event_type::terrain_damaged) {
        if (!has_player(event.seen_by, player)) {
            return std::nullopt; // also for who fired
        }
        const bool knows_who = (event.player == player) || has_player(event.other_seen_by, player);
        known.player   = knows_who ? event.player : no_player;
        known.location = event.location;
        known.amount   = event.amount;
        return known;
    }

    const bool is_owner    = (event.player == player);
    const bool is_opponent = (event.other_player == player);
    const bool sees_unit   = is_owner || has_player(event.seen_by, player);
    if (sees_unit) {
        known.unit      = event.unit;
        known.unit_type = event.unit_type;
        known.location  = event.location;
    }
    if (is_owner || is_opponent) {
        const bool is_opponent_hidden = (event.cause == Event_cause::ranged_attack) && !has_player(event.other_seen_by, player);
        known.other_player = is_opponent_hidden ? no_player : event.other_player;
        known.amount       = event.amount;
    }
    if (event.type == Event_type::unit_damaged) {
        // The state of an enemy unit is told only to the one who damaged it
        return (is_owner || (is_opponent && sees_unit)) ? std::optional<Known_event>{known} : std::nullopt;
    }
    return sees_unit ? std::optional<Known_event>{known} : std::nullopt;
}

void make_player_view(
    const Tiles&                      tiles,
    const Game_state&                 state,
    const int                         player,
    const std::span<const Game_event> events,
    Player_view&                      out_view
)
{
    Player_vision vision;
    compute_vision(tiles, state, player, vision);

    out_view.player     = player;
    out_view.parameters = get_public_parameters(state.parameters);
    out_view.players.resize(state.players.size());
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        out_view.players[i].name       = state.players[i].name;
        out_view.players[i].eliminated = state.players[i].eliminated;
    }
    out_view.turn           = state.turn;
    out_view.round          = state.round;
    out_view.current_player = state.current_player;
    out_view.winner         = state.winner;
    out_view.technology     = state.players[player].technology;
    out_view.known_terrain  = state.known_terrain.at(player);
    out_view.player_counts.clear();
    if (state.winner != no_player) {
        count_players(tiles, state, out_view.player_counts);
    }
    out_view.visible        = vision.visible;

    out_view.city_names.clear();
    for (const City_name& city_name : state.city_names) {
        if (out_view.known_terrain.is_known(city_name.location)) {
            out_view.city_names.push_back(city_name);
        }
    }

    out_view.own_units.clear();
    out_view.enemy_units.clear();
    for (const Unit& unit : state.units) {
        if (unit.player == player) {
            out_view.own_units.push_back(unit);
        } else if (vision.is_enemy_visible(unit.id)) {
            out_view.enemy_units.push_back(
                Enemy_unit{
                    .id         = unit.id,
                    .player     = unit.player,
                    .type       = unit.type,
                    .location   = unit.location,
                    .mode       = unit.mode,
                    .hit_points = (state.parameters.enemy_health == Enemy_health::shown) ? std::optional<int>{unit.hit_points} : std::nullopt
                }
            );
        }
    }

    out_view.events.clear();
    for (const Game_event& event : events) {
        const std::optional<Known_event> known_event = reduce_event(event, player);
        if (known_event.has_value()) {
            out_view.events.push_back(known_event.value());
        }
    }
}

auto hide_foreign_unit(const Command_result result) -> Command_result
{
    return (result == Command_result::not_own_unit) ? Command_result::no_such_unit : result;
}

} // namespace hextiles

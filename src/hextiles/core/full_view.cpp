#include "full_view.hpp"

#include "game_state.hpp"
#include "player_view.hpp"

namespace hextiles {

auto make_full_event(const Game_event& event) -> Known_event
{
    Known_event known{.type = event.type, .cause = event.cause, .player = event.player};
    if ((event.type == Event_type::player_eliminated) || (event.type == Event_type::game_won)) {
        return known; // about no unit and no place
    }
    known.other_player = event.other_player;
    known.unit         = event.unit;
    known.unit_type    = event.unit_type;
    known.location     = event.location;
    known.amount       = event.amount;
    if (is_battle(event.type)) {
        known.other_location = event.other_location;
        known.participants   = event.participants;
        known.strikes        = event.strikes;
        for (Battle_participant& participant : known.participants) {
            participant.seen_by = 0;
        }
    }
    return known;
}

void make_full_view(const Tiles& tiles, const Game_state& state, const std::span<const Game_event> events, Player_view& out_view)
{
    const std::size_t hex_count = static_cast<std::size_t>(state.map.width()) * static_cast<std::size_t>(state.map.height());

    out_view.player     = no_player;
    out_view.parameters = get_public_parameters(state.parameters);
    out_view.players.resize(state.players.size());
    for (std::size_t i = 0; i < state.players.size(); ++i) {
        out_view.players[i].name       = state.players[i].name;
        out_view.players[i].eliminated = state.players[i].eliminated;
    }
    out_view.turn                  = state.turn;
    out_view.round                 = state.round;
    out_view.current_player        = state.current_player;
    out_view.winner                = state.winner;
    out_view.technology            = 0;
    out_view.known_terrain.terrain = state.map;
    out_view.known_terrain.known.assign(hex_count, true);
    out_view.visible.assign(hex_count, true);
    out_view.known_terrain.city_names = state.city_names;
    out_view.own_units = state.units;
    count_players(tiles, state, out_view.player_counts);
    out_view.enemy_units.clear();
    out_view.events.clear();
    for (const Game_event& event : events) {
        out_view.events.push_back(make_full_event(event));
    }
}

} // namespace hextiles

#include "game_recording.hpp"

#include "definition_hash.hpp"
#include "state_hash.hpp"

namespace power_deluxe {

auto is_message_of(const Recorded_message& message, const int player) -> bool
{
    return (message.player == player) || (message.receiver == player) || (message.receiver == no_player);
}

auto make_recording_header(
    const Tiles&                           tiles,
    const Map&                             map,
    const Game_parameters&                 parameters,
    const std::span<const Recorded_player> players
) -> Recording_header
{
    return Recording_header{
        .map             = map,
        .parameters      = parameters,
        .players         = std::vector<Recorded_player>{players.begin(), players.end()},
        .definition_hash = get_definition_hash(tiles),
        .rules_version   = rules_version
    };
}

auto execute_and_record(
    const Tiles&             tiles,
    Game_state&              state,
    const int                player,
    const Command_issuer     issuer,
    const Game_command&      command,
    Game_recording&          recording,
    std::vector<Game_event>& out_events
) -> Command_result
{
    const int            turn   = state.turn;
    const Command_result result = execute(tiles, state, player, command, out_events);
    if (result != Command_result::ok) {
        return result;
    }
    const bool is_turn_end = (state.turn != turn) || (state.winner != no_player);
    recording.commands.push_back(
        Recorded_command{
            .player     = player,
            .issuer     = issuer,
            .command    = command,
            .events     = out_events,
            .state_hash = is_turn_end ? std::optional<uint64_t>{get_state_hash(state)} : std::nullopt
        }
    );
    return result;
}

} // namespace power_deluxe

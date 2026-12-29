#pragma once

#include "game_event.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"
#include "map.hpp"
#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

class Tiles;

class Recorded_player
{
public:
    std::string name;
    Seat_kind   kind{Seat_kind::human};
    std::string style; // of a bot, else empty
    Style_display style_display{Style_display::shown};

    auto operator==(const Recorded_player& other) const -> bool = default;
};

// What create_game() made the game from, and what it was played with. Secret while the game runs: it has the seed.
class Recording_header
{
public:
    Map                          map; // without the cities that create_game() places
    Game_parameters              parameters;
    std::vector<Recorded_player> players;
    uint64_t                     definition_hash{0};
    int                          rules_version  {0};
    Host_role                    host_role      {Host_role::player};

    auto operator==(const Recording_header& other) const -> bool = default;
};

enum class Command_issuer : unsigned int {
    player = 0,
    host // in place of the player
};

// A command that execute() accepted
class Recorded_command
{
public:
    int                     player{no_player};
    Command_issuer          issuer{Command_issuer::player};
    Game_command            command;
    std::vector<Game_event> events;
    std::optional<uint64_t> state_hash; // of the state after it, when it ended a turn or the game

    auto operator==(const Recorded_command& other) const -> bool = default;
};

// What a player wrote during or after the game. It is no part of the game: a replay does not read it.
class Recorded_note
{
public:
    int         player  {no_player};
    std::size_t position{0}; // how many commands were recorded before it
    std::string text;

    auto operator==(const Recorded_note& other) const -> bool = default;
};

// Rule R20: what a player wrote to another one or to all. No part of the game either.
class Recorded_message
{
public:
    int         player  {no_player}; // who wrote it
    int         receiver{no_player}; // no_player: all
    std::size_t position{0};         // how many commands were recorded before it
    std::string text;

    auto operator==(const Recorded_message& other) const -> bool = default;
};

// Whether the player wrote it or got it
[[nodiscard]] auto is_message_of(const Recorded_message& message, int player) -> bool;

// A whole game (doc/power_deluxe.md "Recording and replay"). Commands, notes and messages are only ever added.
class Game_recording
{
public:
    Recording_header              header;
    std::vector<Recorded_command> commands;
    std::vector<Recorded_note>    notes;    // in the order of their positions
    std::vector<Recorded_message> messages; // the same

    auto operator==(const Game_recording& other) const -> bool = default;
};

[[nodiscard]] auto make_recording_header(
    const Tiles&                     tiles,
    const Map&                       map,
    const Game_parameters&           parameters,
    std::span<const Recorded_player> players
) -> Recording_header;

// execute() for a game that is recorded: an accepted command is added to the recording, a refused one is not
[[nodiscard]] auto execute_and_record(
    const Tiles&             tiles,
    Game_state&              state,
    int                      player,
    Command_issuer           issuer,
    const Game_command&      command,
    Game_recording&          recording,
    std::vector<Game_event>& out_events
) -> Command_result;

} // namespace power_deluxe

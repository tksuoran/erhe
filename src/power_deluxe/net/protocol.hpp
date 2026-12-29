#pragma once

// The JSON messages between Host_session and Client_session (D5 of doc/plans/power_deluxe_mvp.md)

#include "definitions.hpp"
#include "game_rules.hpp"
#include "player_view.hpp"
#include "types.hpp"
#include "view_update.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace power_deluxe {

constexpr int         protocol_version        = 21;
constexpr std::size_t max_client_message_size = 4 * 1024; // the host takes nothing larger
constexpr int         max_message_depth       = 8;
constexpr int         max_pending_commands    = 32;       // commands of one client without a result
constexpr const char* c_style_by_seed         = "by_seed"; // in the lobby in place of a style with Style_display::by_seed
constexpr std::size_t max_style_length        = 24;       // bytes
constexpr std::size_t max_note_length         = 1000;     // bytes
constexpr int         max_note_count          = 1000;     // of one player in a game; the host drops the rest
constexpr int         max_turn_message_count  = 10;       // of one player in the turn of anyone (rule R20)
constexpr int         max_game_message_count  = 1000;     // of one player in a game, so that a recording stays readable
constexpr std::size_t max_resent_messages     = 200;      // the newest of the game, for a player who comes back
constexpr std::size_t token_length            = 64;       // digits of Welcome_message::token
constexpr int         max_turn_limit_seconds  = 24 * 60 * 60;
constexpr int         no_turn_limit           = -1;       // Turn_limit_message::seconds_left of a seat without a limit

// Why the host does not serve a connection; it is closed after that
enum class Refusal_reason : unsigned int {
    unknown = 0, // a reason of a later version
    bad_message,
    wrong_version,
    bad_name,
    name_taken,
    game_full,
    game_running,
    already_joined,
    not_joined,
    game_not_running,
    too_many_connections,
    too_many_messages,
    join_timeout,
    bad_token,         // no player has it, or the game does not run
    replaced,          // the player came back with another connection
    game_ended,        // the host has closed the lobby or the game; nobody can come back
    no_seat            // in the lobby of a game that goes on: no free seat has the name (Refusal_message::free_names)
};

[[nodiscard]] auto c_str(Refusal_reason reason) -> const char*;

// Of the lobby of a game that goes on (Host_settings::continued_game)
enum class Seat_state : unsigned int {
    taken = 0,
    open,   // the game waits for its player
    dropped // starts away: the host does not wait for the player, or it was out already
};

// What players see before the game starts
class Lobby_state
{
public:
    std::vector<std::string> player_names;        // the host first when it plays
    std::vector<Seat_kind>   player_kinds;        // for each name
    Host_role                host_role{Host_role::player};
    int                      max_player_count{0};
    int                      map_width       {0}; // 0 until the host chose a map
    int                      map_height      {0};
    Public_parameters        parameters;
    std::vector<Seat_state>  seat_states;         // for each name, in a game that goes on; empty for a new one
    int                      turn            {0}; // where the game goes on; 0 for a new one
    std::vector<std::string> player_styles;       // for each name, empty texts for those who are no bots, or c_style_by_seed; or nothing

    auto operator==(const Lobby_state& other) const -> bool = default;
};

// Client to host

enum class Player_naming : unsigned int {
    chosen,
    by_color // everybody is named after the color of the seat (Android)
};

// Of the unit colors, in seat order
[[nodiscard]] auto get_color_name(int player) -> const char*;

class Join_message
{
public:
    int         version        {protocol_version};
    uint64_t    definition_hash{0}; // of the client; this and the rest are not read from a message of another version
    std::string name;
    Seat_kind   kind           {Seat_kind::human};
    std::string style;              // how a bot plays, else empty; see is_valid_style()
    Style_display style_display {Style_display::shown};
};

// Instead of a join, to come back to a running game
class Rejoin_message
{
public:
    int         version        {protocol_version};
    uint64_t    definition_hash{0}; // of the client; this and the rest are not read from a message of another version
    std::string token;
};

class Command_message
{
public:
    uint32_t     request{0}; // returned with the result
    Game_command command;
};

// A reason for a move or a comment, for the recording of the host only; has no answer
class Note_message
{
public:
    std::string text; // see is_valid_note()
};

// Rule R20: to another player or to all, at any time of the game. The host answers with a Message_result_message.
class Send_message_message
{
public:
    uint32_t    request {0};
    int         receiver{no_player}; // no_player: all
    std::string text;                // not checked by the decoder: the host tells what is wrong with it
};

// Both ways: nothing but a sign of life (Alive_timing)
class Alive_message
{
};

using Client_message = std::variant<Join_message, Rejoin_message, Command_message, Note_message, Send_message_message, Alive_message>;

// Host to client

class Welcome_message
{
public:
    std::string token; // a secret between the host and this player; never log it; see is_valid_token()
};

// Before the welcome or the start, to a client whose definition_hash is not that of the game
class Definitions_message
{
public:
    uint64_t                     definition_hash{0};
    std::vector<Definition_text> texts; // untrusted: see make_tiles()
};

class Lobby_message
{
public:
    int         player{no_player}; // the receiver; changes when another player leaves
    Lobby_state lobby;
};

// Makes the empty view that the next View_message updates; also the answer to a rejoin
class Game_start_message
{
public:
    int                      player{no_player};
    int                      map_width {0};
    int                      map_height{0};
    Public_parameters        parameters;
    std::vector<std::string> player_names;
    std::vector<Seat_kind>   player_kinds; // for each name
    Host_role                host_role {Host_role::player};
};

class View_message
{
public:
    View_update update;
};

// Follows each change, and a rejoin
class Away_message
{
public:
    std::vector<int> away_players; // all of them, in order
};

// To the player whose turn begins: what is left of it
class Turn_limit_message
{
public:
    int seconds_left{no_turn_limit}; // no_turn_limit or 0 to max_turn_limit_seconds
};

class Result_message
{
public:
    uint32_t       request{0};
    Command_result result {Command_result::ok};
};

// Rule R20: one message as its sender and its receivers get it
class Player_message
{
public:
    int         number  {0};         // from 1, of the messages that this player wrote or got in the game
    int         sender  {no_player};
    int         receiver{no_player}; // no_player: all
    int         turn    {0};         // when it came
    std::string text;                // see is_valid_player_message()

    auto operator==(const Player_message& other) const -> bool = default;
};

// New ones, and after a rejoin the newest of the whole game
class Player_messages_message
{
public:
    std::vector<Player_message> messages;
};

enum class Message_result : unsigned int {
    ok = 0,
    bad_text,
    bad_receiver, // nobody has the place, or the sender itself
    turn_limit,   // max_turn_message_count
    game_limit    // max_game_message_count
};

[[nodiscard]] auto c_str(Message_result result) -> const char*;

// Follows the message itself, which the sender gets too
class Message_result_message
{
public:
    uint32_t       request{0};
    Message_result result {Message_result::ok};
};

class Refusal_message
{
public:
    Refusal_reason           reason{Refusal_reason::unknown};
    std::vector<std::string> free_names; // of no_seat, and of bad_token in a game that goes on
};

using Host_message = std::variant<
    Definitions_message,
    Welcome_message,
    Lobby_message,
    Game_start_message,
    View_message,
    Away_message,
    Turn_limit_message,
    Result_message,
    Player_messages_message,
    Message_result_message,
    Refusal_message,
    Alive_message
>;

// The text of a message. Never throws: bytes that are not UTF-8 are replaced.
[[nodiscard]] auto encode(const Join_message&       message) -> std::string;
[[nodiscard]] auto encode(const Rejoin_message&     message) -> std::string;
[[nodiscard]] auto encode(const Command_message&    message) -> std::string;
[[nodiscard]] auto encode(const Note_message&       message) -> std::string;
[[nodiscard]] auto encode(const Alive_message&      message) -> std::string;
[[nodiscard]] auto encode(const Send_message_message&    message) -> std::string;
[[nodiscard]] auto encode(const Player_messages_message& message) -> std::string;
[[nodiscard]] auto encode(const Message_result_message&  message) -> std::string;
[[nodiscard]] auto encode(const Definitions_message& message) -> std::string;
[[nodiscard]] auto encode(const Welcome_message&    message) -> std::string;
[[nodiscard]] auto encode(const Lobby_message&      message) -> std::string;
[[nodiscard]] auto encode(const Game_start_message& message) -> std::string;
[[nodiscard]] auto encode(const View_update&        update ) -> std::string;
[[nodiscard]] auto encode(const Away_message&       message) -> std::string;
[[nodiscard]] auto encode(const Turn_limit_message& message) -> std::string;
[[nodiscard]] auto encode(const Result_message&     message) -> std::string;
[[nodiscard]] auto encode(const Refusal_message&    message) -> std::string;

// Empty for anything but a complete message with values of the right types and ranges; never throws.
// Whether ids, types and places exist is checked by execute() and apply_view_update().
[[nodiscard]] auto decode_client_message(std::string_view text) -> std::optional<Client_message>;
[[nodiscard]] auto decode_host_message  (std::string_view text) -> std::optional<Host_message>;

// 1 to max_name_length bytes of UTF-8 with no control characters and no space at either end
[[nodiscard]] auto is_valid_player_name(std::string_view name) -> bool;

// token_length hexadecimal digits with small letters, as the host makes them
[[nodiscard]] auto is_valid_token(std::string_view token) -> bool;

// At most max_style_length small letters and underscores; empty is no style
[[nodiscard]] auto is_valid_style(std::string_view style) -> bool;

// 1 to max_note_length bytes of UTF-8 with no control characters but line feeds
[[nodiscard]] auto is_valid_note(std::string_view text) -> bool;

} // namespace power_deluxe

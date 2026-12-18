#pragma once

// The JSON messages between Host_session and Client_session (D5 of doc/plans/hextiles_mvp.md)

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

namespace hextiles {

constexpr int         protocol_version        = 3;
constexpr std::size_t max_client_message_size = 4 * 1024; // the host takes nothing larger
constexpr int         max_message_depth       = 8;
constexpr int         max_pending_commands    = 32;       // commands of one client without a result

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
    wrong_definitions, // get_definition_hash() differs
    bad_token,         // no player has it, or the game does not run
    replaced,          // the player came back with another connection
    game_ended         // the host has closed the lobby or the game; nobody can come back
};

[[nodiscard]] auto c_str(Refusal_reason reason) -> const char*;

// What players see before the game starts
class Lobby_state
{
public:
    std::vector<std::string> player_names;        // the host first
    int                      max_player_count{0};
    int                      map_width       {0}; // 0 until the host chose a map
    int                      map_height      {0};
    Public_parameters        parameters;

    auto operator==(const Lobby_state& other) const -> bool = default;
};

// Client to host

class Join_message
{
public:
    int         version        {protocol_version};
    uint64_t    definition_hash{0}; // this and the rest are not read from a message of another version
    std::string name;
};

// Instead of a join, to come back to a running game
class Rejoin_message
{
public:
    int         version        {protocol_version};
    uint64_t    definition_hash{0}; // this and the rest are not read from a message of another version
    std::string token;
};

class Command_message
{
public:
    uint32_t     request{0}; // returned with the result
    Game_command command;
};

// Both ways: nothing but a sign of life (Alive_timing)
class Alive_message
{
};

using Client_message = std::variant<Join_message, Rejoin_message, Command_message, Alive_message>;

// Host to client

class Welcome_message
{
public:
    std::string token; // a secret between the host and this player; never log it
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

class Result_message
{
public:
    uint32_t       request{0};
    Command_result result {Command_result::ok};
};

class Refusal_message
{
public:
    Refusal_reason reason{Refusal_reason::unknown};
};

using Host_message = std::variant<
    Welcome_message,
    Lobby_message,
    Game_start_message,
    View_message,
    Away_message,
    Result_message,
    Refusal_message,
    Alive_message
>;

// The text of a message. Never throws: bytes that are not UTF-8 are replaced.
[[nodiscard]] auto encode(const Join_message&       message) -> std::string;
[[nodiscard]] auto encode(const Rejoin_message&     message) -> std::string;
[[nodiscard]] auto encode(const Command_message&    message) -> std::string;
[[nodiscard]] auto encode(const Alive_message&      message) -> std::string;
[[nodiscard]] auto encode(const Welcome_message&    message) -> std::string;
[[nodiscard]] auto encode(const Lobby_message&      message) -> std::string;
[[nodiscard]] auto encode(const Game_start_message& message) -> std::string;
[[nodiscard]] auto encode(const View_update&        update ) -> std::string;
[[nodiscard]] auto encode(const Away_message&       message) -> std::string;
[[nodiscard]] auto encode(const Result_message&     message) -> std::string;
[[nodiscard]] auto encode(const Refusal_message&    message) -> std::string;

// Empty for anything but a complete message with values of the right types and ranges; never throws.
// Whether ids, types and places exist is checked by execute() and apply_view_update().
[[nodiscard]] auto decode_client_message(std::string_view text) -> std::optional<Client_message>;
[[nodiscard]] auto decode_host_message  (std::string_view text) -> std::optional<Host_message>;

// 1 to max_name_length bytes of UTF-8 with no control characters and no space at either end
[[nodiscard]] auto is_valid_player_name(std::string_view name) -> bool;

} // namespace hextiles

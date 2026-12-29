#pragma once

#include "bot.hpp"
#include "bot_settings.hpp"
#include "client_session.hpp"
#include "game_rules.hpp"
#include "player_view.hpp"

#include "erhe_net/shared_key.hpp"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>

namespace power_deluxe {

class Tiles;
enum class Bot_style : unsigned int;

// A bot that joins a game as a client, like any player (doc/power_deluxe.md "Bot"). It plays by itself in poll().
class Bot_player
{
public:
    Bot_player(std::shared_ptr<const Tiles> tiles, const Program_clock& clock, uint64_t seed, const Bot_settings& settings = Bot_settings{});
    Bot_player(std::shared_ptr<const Tiles> tiles, const Program_clock& clock, uint64_t seed, Bot_style style, Style_display display); // the recording tells the style, the lobby as display says

    // As in Client_session
    [[nodiscard]] auto connect(const std::string& address, int port, const std::string& player_name, const std::optional<erhe::net::Shared_key>& key = std::nullopt) -> bool;
    [[nodiscard]] auto rejoin (const std::string& address, int port, const std::string& token, const std::optional<erhe::net::Shared_key>& key = std::nullopt) -> bool;

    // Sends at most one command
    void poll (int timeout_ms);
    void close();

    [[nodiscard]] auto send_note(const std::string& text) -> bool; // as in Client_session

    [[nodiscard]] auto get_session() const -> const Client_session&;

private:
    void on_start ();
    void on_view  (const Player_view& view);
    void on_result(uint32_t request, Command_result result);

    uint64_t           m_seed;
    Bot_settings       m_settings;
    Client_session     m_session;
    std::shared_ptr<const Tiles> m_bot_tiles;        // of the game that the bot plays
    std::optional<Bot> m_bot;                        // from the start of the game; stays when the player comes back
    uint32_t           m_pending_request{no_request};
};

} // namespace power_deluxe

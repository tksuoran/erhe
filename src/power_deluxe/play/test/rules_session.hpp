#pragma once

#include "game_fixture.hpp"
#include "player_view.hpp"
#include "session.hpp"

#include <functional>
#include <optional>
#include <span>
#include <string>
#include <utility>
#include <vector>

namespace power_deluxe::test {

// Plays one player by the rules without a network. Several can share a state.
class Rules_session : public Session
{
public:
    explicit Rules_session(Game_state& state, const int player = 0)
        : Session{get_shared_tiles()}
        , m_state{state}
    {
        m_session_state = Session_state::playing;
        m_player        = player;
        update({});
    }

    void poll (int) override {}
    void close() override { m_session_state = Session_state::closed; }
    [[nodiscard]] auto get_view() const -> const Player_view* override { return &m_view; }
    [[nodiscard]] auto get_turn_seconds_left() const -> std::optional<int> override { return seconds_left; }

    [[nodiscard]] auto send_command(const Game_command& command) -> uint32_t override
    {
        commands.push_back(command);
        if (before_command) {
            const std::function<void()> action = before_command;
            action();
        }
        m_result      = execute(*get_tiles(), m_state, m_player, command, m_events);
        m_has_command = true;
        return ++m_last_request;
    }

    // The host answers at the next poll
    [[nodiscard]] auto send_message(const int receiver, const std::string& text) -> uint32_t override
    {
        add_message(Player_message{.number = ++m_message_number, .sender = m_player, .receiver = receiver, .turn = m_state.turn, .text = text});
        m_message_request = ++m_last_request;
        return m_message_request;
    }

    void answer_message(const Message_result result) { report_message_result(std::exchange(m_message_request, no_request), result); }

    void receive_message(const int sender, const int receiver, const std::string& text)
    {
        add_message(Player_message{.number = ++m_message_number, .sender = sender, .receiver = receiver, .turn = m_state.turn, .text = text});
    }

    // What the host would send now, of the last command
    void answer()
    {
        m_has_command = false;
        const Command_result result = m_result;
        if (result == Command_result::ok) {
            const std::vector<Game_event> events = m_events;
            show(events);
        }
        report_result(m_last_request, result);
    }

    void report() { show({}); }

    // What a command of anyone did
    void show(const std::span<const Game_event> events)
    {
        update(events);
        report_view(m_view);
    }

    [[nodiscard]] auto has_command() const -> bool { return m_has_command; } // without an answer
    [[nodiscard]] auto get_events () const -> const std::vector<Game_event>& { return m_events; }

    std::vector<Game_command> commands;
    std::function<void()>     before_command; // what the host does before it gets the command; can replace itself
    std::optional<int>        seconds_left;

private:
    void update(const std::span<const Game_event> events) { make_player_view(*get_tiles(), m_state, m_player, events, m_view); }

    Game_state&             m_state;
    Player_view             m_view;
    std::vector<Game_event> m_events;
    Command_result          m_result{Command_result::ok};
    bool                    m_has_command{false};
    int                     m_message_number {0};
    uint32_t                m_message_request{no_request};
};

} // namespace power_deluxe::test

#pragma once

#include "agent_advice.hpp"
#include "agent_format.hpp"
#include "agent_orders.hpp"
#include "command_batch.hpp"
#include "moves_text.hpp"
#include "player_control.hpp"
#include "state_text.hpp"

#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe {

class Session;
class Tiles;

enum class Tool_status : unsigned int {
    ok = 0,
    error // nothing was done; the text has the reason and what to do
};

class Tool_result
{
public:
    Tool_status status{Tool_status::ok};
    std::string text;
};

// The tools of an agent as arguments in and text out, for one player (doc/power_deluxe.md "Texts for agents"). The caller polls
// the session, and calls update() after each poll.
class Agent_tools
{
public:
    Agent_tools();
    ~Agent_tools() noexcept;
    Agent_tools(const Agent_tools&) = delete;
    auto operator=(const Agent_tools&) -> Agent_tools& = delete;

    // Takes the handlers of the session as Player_control does; again for a new session or after a rejoin, nullptr before the
    // session goes. Commands on their way end as connection_lost, and the next state is a full one.
    void set_session(Session* session);

    // Before the session of another game than the last one
    void forget_game();

    // Carries on with the commands
    void update();

    [[nodiscard]] auto get_rules() const -> Tool_result;
    [[nodiscard]] auto get_state(State_detail detail) -> Tool_result;
    [[nodiscard]] auto get_moves(std::string_view unit) -> Tool_result;                  // "u7"
    [[nodiscard]] auto look     (std::string_view center, int radius) const -> Tool_result; // "12,5"; radius 1 to max_look_radius

    // The result is there when take_command_result() is not empty: at once, or after some calls of update()
    void start_commands(std::span<const std::string> commands);
    [[nodiscard]] auto take_command_result() -> std::optional<Tool_result>;

    // Whether wait has something to tell: an own turn has begun and its goto orders have moved, the player is out, the
    // game is over or the connection is lost. Its text is then, and at its timeout, get_state(State_detail::changes).
    [[nodiscard]] auto is_wait_over() const -> bool;

    [[nodiscard]] static auto make_error(Tool_error error, const std::string& values = {}) -> Tool_result;

    [[nodiscard]] auto get_control() const -> const Player_control&;

private:
    void on_change(Control_change change);
    void take_order_ends();

    // All that keeps the definitions of a game, or names made from them
    class Parts
    {
    public:
        Parts(std::shared_ptr<const Tiles> tiles, Player_control& control);

        std::shared_ptr<const Tiles> tiles;
        Agent_names                  names;
        Agent_orders                 agent_orders;
        Command_batch                batch;
        State_text                   state_text;
        Moves_text                   moves_text;
    };

    Player_control             m_control;
    std::unique_ptr<Parts>     m_parts; // nullptr before the first session; made again for a game with other definitions
    Session*                   m_session{nullptr};
    std::vector<Order_end>     m_order_ends; // scratch
    std::vector<std::string>   m_sentry_news; // scratch
    std::optional<Tool_result> m_command_error;
    bool                       m_has_batch {false}; // started, and its result is not taken
    bool                       m_has_played{false}; // a session has brought a view
};

} // namespace power_deluxe

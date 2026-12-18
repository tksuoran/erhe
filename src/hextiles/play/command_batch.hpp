#pragma once

#include "agent_advice.hpp"
#include "coordinate.hpp"
#include "game_rules.hpp"
#include "types.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace hextiles {

class Agent_names;
class Agent_orders;
class Player_control;
class Tiles;
class Unit;

constexpr std::size_t max_batch_size = 100; // commands in one call

// Runs commands given as text through a Player_control, one at a time as the answers arrive (doc/hextiles.md "Texts for
// agents"). A refused command does not keep the others back; the end of the turn, the game or the connection does.
class Command_batch
{
public:
    Command_batch(const Tiles& tiles, const Agent_names& names, Player_control& control, Agent_orders& agent_orders);

    void start(std::span<const std::string> commands);

    // Goes on as far as the answers that arrived allow; after each poll of the session
    void update();

    // For a session that was replaced while commands were on their way
    void abort();

    [[nodiscard]] auto is_running() const -> bool;
    [[nodiscard]] auto get_text  () const -> const std::string&; // a line for each command

    static auto get_command_formats() -> std::string; // a line for each kind

private:
    // A move or an unload of several steps
    class Steps
    {
    public:
        unit_id_t                unit{no_unit_id};
        std::vector<direction_t> directions;
        std::size_t              next{0};
        Tile_coordinate          target; // of the step on its way
    };

    class Goto_order
    {
    public:
        unit_id_t       unit{no_unit_id};
        Tile_coordinate target;
        std::string     remark{}; // when the agent named another hex
    };

    enum class Pause_kind : unsigned int {
        skip = 0,
        sentry
    };

    class Pause_order
    {
    public:
        Pause_kind             kind{Pause_kind::skip};
        std::vector<unit_id_t> units;
        std::string            refused; // the others, with the reason
    };

    class Cancel_order
    {
    public:
        unit_id_t unit{no_unit_id};
    };

    class Parse_error
    {
    public:
        Tool_error  error{Tool_error::unknown_command};
        std::string values;
    };

    using Parsed_command = std::variant<Parse_error, Game_command, Steps, Goto_order, Pause_order, Cancel_order>;

    enum class Progress : unsigned int {
        wait = 0,
        go_on
    };

    [[nodiscard]] auto parse           (std::string_view text) const -> Parsed_command;
    [[nodiscard]] auto parse_steps     (const std::vector<std::string_view>& words) const -> Parsed_command;
    [[nodiscard]] auto parse_target    (const std::vector<std::string_view>& words) const -> Parsed_command;
    [[nodiscard]] auto parse_production(const std::vector<std::string_view>& words, std::string_view rest) const -> Parsed_command;
    [[nodiscard]] auto parse_pause     (const std::vector<std::string_view>& words, Pause_kind kind) const -> Parsed_command;
    [[nodiscard]] auto parse_name      (std::string_view text, std::string& out_name) const -> std::optional<Parse_error>;
    [[nodiscard]] auto find_unit       (std::string_view text, unit_id_t& out_unit) const -> std::optional<Parse_error>;

    [[nodiscard]] auto find_end  () const -> std::optional<Tool_error>; // why no more commands can be given
    [[nodiscard]] auto begin     () -> Progress;                        // the next command
    [[nodiscard]] auto send_step () -> Progress;
    [[nodiscard]] auto send      (const Game_command& command) -> Progress;
    [[nodiscard]] auto begin_goto(const Goto_order& order) -> Progress;
    [[nodiscard]] auto find_missing_orders() const -> std::string; // empty when there is none
    void add_orders  (const Game_command& command);
    void on_answer   (Command_result result);
    void on_step_done();
    void finish_goto (const Goto_order& order);

    void add_line(const std::string& text);
    void succeed (const std::string& detail = {}); // the line of the command, and on to the next one
    void refuse  (const std::string& reason);      // the same for one that was not carried out
    void end     (const std::string& reason);      // as refuse(), and nothing after it is carried out

    const Tiles&       m_tiles;
    const Agent_names& m_names;
    Player_control&    m_control;
    Agent_orders&      m_agent_orders;

    std::vector<std::string>    m_commands;
    std::size_t                 m_index  {0};
    bool                        m_running{false};
    int                         m_turn   {0};
    std::string                 m_text;
    Game_command                m_command;                  // on its way
    uint32_t                    m_request{0};               // of m_command; 0 is none
    std::optional<Steps>        m_steps;
    std::optional<Goto_order>   m_goto;                     // its first steps are on their way
};

} // namespace hextiles

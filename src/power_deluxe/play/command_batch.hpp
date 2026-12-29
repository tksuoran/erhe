#pragma once

#include "agent_advice.hpp"
#include "coordinate.hpp"
#include "game_rules.hpp"
#include "route_planner.hpp"
#include "types.hpp"
#include "unit_orders.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace power_deluxe {

class Agent_names;
class Agent_orders;
class Player_control;
class Tiles;
class Unit;

constexpr std::size_t max_batch_size = 100; // commands in one call

// Runs commands given as text through a Player_control, one at a time as the answers arrive (doc/power_deluxe.md "Texts for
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

    // The ids of a list that can not be used, those with the same reason together
    class Refused_units
    {
    public:
        void add(const std::string& unit, const std::string& reason);
        [[nodiscard]] auto get_count() const -> int;
        [[nodiscard]] auto get_text () const -> std::string; // " 'u5' 'u6' (enemy_unit) 'u99' (unknown_unit)", empty when there is none

    private:
        class Group
        {
        public:
            std::string reason;
            std::string units;
        };

        std::vector<Group> m_groups;
        int                m_count{0};
    };

    // One unit after the other takes its first steps
    class Goto_order
    {
    public:
        class Blocked
        {
        public:
            unit_id_t  unit{no_unit_id};
            Tool_error error{Tool_error::no_way};
        };

        // Of a unit that can not enter the target: the nearest hex that it can reach
        class Nearest
        {
        public:
            unit_id_t       unit{no_unit_id};
            Tile_coordinate hex;
        };

        [[nodiscard]] auto find_nearest(unit_id_t id) const -> std::optional<Tile_coordinate>;

        std::vector<unit_id_t> units;
        Tile_coordinate        target;
        Fuel_rule              fuel_rule{Fuel_rule::keep_way_back};
        std::vector<Nearest>   nearest;
        std::size_t            next{0};            // of units
        unit_id_t              moving{no_unit_id}; // its first steps are on their way
        std::vector<unit_id_t> ordered;
        std::vector<Blocked>   blocked;            // tried again after the others, as long as one of them goes
        std::size_t            pass_begin{0};      // the size of ordered then
        Refused_units          refused;
        std::string            first_refusal;

        // Of the ways that are left
        int                min_turns     {0};
        int                max_turns     {0};
        int                max_damage    {0};
        int                damaged_count {0};
        int                may_stop_count{0};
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
        Refused_units          refused;
    };

    enum class Unit_action : unsigned int {
        hide = 0,
        surface,
        disband
    };

    // One command for each unit, one after the other
    class Unit_list_order
    {
    public:
        Unit_action            action{Unit_action::hide};
        std::vector<unit_id_t> units;
        std::size_t            next      {0}; // of units
        int                    done_count{0};
        Refused_units          refused;
        std::string            first_refusal;
    };

    class Cancel_order
    {
    public:
        unit_id_t unit{no_unit_id};
    };

    // Rule R20; it commands no unit and needs no turn
    class Tell_order
    {
    public:
        int         receiver{no_player}; // no_player: all
        std::string text;
    };

    class Parse_error
    {
    public:
        Tool_error  error{Tool_error::unknown_command};
        std::string values;
    };

    using Parsed_command = std::variant<Parse_error, Game_command, Steps, Goto_order, Pause_order, Unit_list_order, Cancel_order, Tell_order>;

    enum class Progress : unsigned int {
        wait = 0,
        go_on
    };

    [[nodiscard]] auto parse           (std::string_view text) const -> Parsed_command;
    [[nodiscard]] auto parse_steps     (const std::vector<std::string_view>& words) const -> Parsed_command;
    [[nodiscard]] auto parse_goto      (const std::vector<std::string_view>& words, Fuel_rule fuel_rule) const -> Parsed_command;
    [[nodiscard]] auto parse_map_hex   (std::string_view text, Tile_coordinate& out_hex) const -> std::optional<Parse_error>;
    [[nodiscard]] auto parse_target    (const std::vector<std::string_view>& words) const -> Parsed_command;
    [[nodiscard]] auto parse_production(const std::vector<std::string_view>& words, std::string_view rest) const -> Parsed_command;
    [[nodiscard]] auto parse_pause     (const std::vector<std::string_view>& words, Pause_kind kind) const -> Parsed_command;
    [[nodiscard]] auto parse_unit_list (const std::vector<std::string_view>& words, Unit_action action) const -> Parsed_command;
    [[nodiscard]] auto parse_build     (const std::vector<std::string_view>& words) const -> Parsed_command;
    [[nodiscard]] auto parse_tell      (const std::vector<std::string_view>& words, std::string_view rest) const -> Parsed_command;
    [[nodiscard]] auto parse_name      (std::string_view text, std::string& out_name) const -> std::optional<Parse_error>;
    [[nodiscard]] auto find_unit       (std::string_view text, unit_id_t& out_unit) const -> std::optional<Parse_error>;

    [[nodiscard]] auto find_end  () const -> std::optional<Tool_error>; // why no more commands can be given
    [[nodiscard]] auto is_turn   () const -> bool;                      // still the one in which the batch began
    [[nodiscard]] auto begin     () -> Progress;                        // the next command
    [[nodiscard]] auto send_step () -> Progress;
    [[nodiscard]] auto send      (const Game_command& command) -> Progress;
    [[nodiscard]] auto find_missing_orders() const -> std::string; // empty when there is none
    void add_orders  (const Game_command& command);
    void on_answer   (Command_result result);
    void on_step_done();
    void tell        (const Tell_order& order);
    void on_told     ();
    void go_on_goto  ();                        // the next unit, or the line of the command
    void refuse_goto (Goto_order& order, unit_id_t unit, const std::string& name, std::string&& reason) const;
    void refuse_blocked_goto(Goto_order& order, const Goto_order::Blocked& blocked) const; // with the cause
    [[nodiscard]] auto start_goto(Goto_order& order, unit_id_t unit) -> bool; // false when the unit does not go, or not yet
    [[nodiscard]] auto describe_no_way_back(unit_id_t unit, Tile_coordinate target) -> std::string; // empty when an aircraft can come back, or could not do so before
    void note_way    (Goto_order& order, unit_id_t unit) const;
    [[nodiscard]] auto describe_goto     (const Goto_order& order) const -> std::string; // of one unit
    [[nodiscard]] auto describe_many_goto(const Goto_order& order) const -> std::string;
    [[nodiscard]] auto describe_building () const -> std::string;
    [[nodiscard]] auto describe_shot     () const -> std::string;

    void go_on_unit_list(); // the command for the next unit, or the line of the command
    static void refuse_unit(Unit_list_order& order, unit_id_t unit, const char* name, std::string&& reason);
    [[nodiscard]] static auto make_command(Unit_action action, unit_id_t unit) -> Game_command;

    void add_line(const std::string& text);
    void succeed (const std::string& detail = {}); // the line of the command, and on to the next one
    void refuse  (const std::string& reason);      // the same for one that was not carried out
    void end     (const std::string& reason);      // as refuse(), and nothing after it is carried out

    const Tiles&       m_tiles;
    const Agent_names& m_names;
    Player_control&    m_control;
    Agent_orders&      m_agent_orders;
    Route_planner      m_routes;
    Route              m_route; // scratch

    std::vector<std::string>    m_commands;
    std::size_t                 m_index  {0};
    bool                        m_running{false};
    int                         m_turn   {0};
    bool                        m_began_in_turn{false};
    bool                        m_is_telling   {false};     // the answer to a message is on its way
    std::string                 m_text;
    Game_command                m_command;                  // on its way
    uint32_t                    m_request{0};               // of m_command; 0 is none
    std::optional<Steps>        m_steps;
    std::optional<Goto_order>   m_goto;
    std::optional<Unit_list_order> m_unit_list;
};

} // namespace power_deluxe

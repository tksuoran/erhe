#pragma once

#include "agent_connection.hpp"
#include "agent_settings.hpp"
#include "agent_tools.hpp"
#include "mcp_envelope.hpp"

#include <chrono>
#include <deque>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace power_deluxe {

class Tiles;

// The tools of one seat, served as MCP lines (doc/power_deluxe.md "Agent program"). One thread: the caller gives it lines and calls
// update() to carry on; the answers go through the writer.
class Agent_server
{
public:
    using Writer = std::function<bool(const std::string& line)>; // false when the output is gone

    static constexpr std::size_t max_queued_calls = 16;

    Agent_server(std::shared_ptr<const Tiles> tiles, const Program_clock& clock, const Agent_settings& settings, Writer writer);

    void start();
    void on_line(std::string_view line);
    void on_too_long_line();
    void update(); // polls the session and carries the call that waits
    void close();  // the input has ended

    [[nodiscard]] auto is_output_broken() const -> bool;
    [[nodiscard]] auto has_game() const -> bool; // the first view has arrived
    [[nodiscard]] auto get_connection() const -> const Agent_connection&;

private:
    class Active_call
    {
    public:
        Tool_call                 call;
        Program_clock::Time_point deadline;
        bool                      is_cancelled{false};
    };

    void handle(Envelope_input input);
    void reply(const std::string& line);
    void finish(const Tool_call& call, const Tool_result& result);
    void advance();
    void check_active();
    void start_call(Tool_call call);
    void cancel(const std::string& id);

    [[nodiscard]] auto is_wait_over() const -> bool;
    [[nodiscard]] auto make_no_game_text() const -> std::string;
    [[nodiscard]] auto make_no_game_result(Tool_status status) const -> Tool_result;
    [[nodiscard]] auto with_status(Tool_result result) const -> Tool_result;
    [[nodiscard]] auto make_wait_result() -> Tool_result;
    [[nodiscard]] auto make_note_result(const std::string& text) -> Tool_result;

    const Program_clock&     m_clock;
    Writer                   m_writer;
    Mcp_envelope             m_envelope;
    Agent_tools              m_tools;
    Agent_connection         m_connection;
    std::deque<Tool_call>    m_queue;  // in order, behind the active call
    std::optional<Active_call> m_active;
    bool                     m_is_output_broken{false};
};

} // namespace power_deluxe

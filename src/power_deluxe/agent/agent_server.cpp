#include "agent_server.hpp"

#include "agent_log.hpp"
#include "line_reader.hpp"
#include "player_view.hpp"

#include <fmt/format.h>

#include <utility>

namespace power_deluxe {

Agent_server::Agent_server(std::shared_ptr<const Tiles> tiles, const Program_clock& clock, const Agent_settings& settings, Writer writer)
    : m_clock     {clock}
    , m_writer    {std::move(writer)}
    , m_connection{std::move(tiles), clock, m_tools, settings}
{
}

void Agent_server::start()
{
    m_connection.start();
}

auto Agent_server::is_output_broken() const -> bool
{
    return m_is_output_broken;
}

auto Agent_server::get_connection() const -> const Agent_connection&
{
    return m_connection;
}

void Agent_server::reply(const std::string& line)
{
    if (!m_writer(line)) {
        m_is_output_broken = true;
    }
}

void Agent_server::finish(const Tool_call& call, const Tool_result& result)
{
    reply(Mcp_envelope::make_result(call.id, result));
}

void Agent_server::on_line(const std::string_view line)
{
    handle(m_envelope.read_line(line));
    advance();
}

void Agent_server::on_too_long_line()
{
    log_agent->warn("A line over {} bytes was dropped", max_line_bytes);
    handle(m_envelope.read_too_long_line());
}

void Agent_server::handle(Envelope_input input)
{
    if (!input.reply.empty()) {
        reply(input.reply);
    }
    if (input.cancelled.has_value()) {
        cancel(input.cancelled.value());
    }
    if (input.call.has_value()) {
        if (m_queue.size() >= max_queued_calls) {
            finish(input.call.value(), Tool_result{.status = Tool_status::error, .text = "busy: too many calls wait for the one that runs; wait for its result before the next call.\n"});
        } else {
            m_queue.push_back(std::move(input.call.value()));
        }
    }
}

// A call that waits (wait, or command on its way) is dropped without an answer, as MCP says; a command that has been sent runs to its end
void Agent_server::cancel(const std::string& id)
{
    if (m_active.has_value() && (m_active->call.id == id)) {
        if (m_active->call.tool == Agent_tool::wait) {
            m_active.reset();
        } else {
            m_active->is_cancelled = true;
        }
        return;
    }
    for (std::deque<Tool_call>::iterator i = m_queue.begin(); i != m_queue.end(); ++i) {
        if (i->id == id) {
            m_queue.erase(i);
            return;
        }
    }
}

void Agent_server::update()
{
    m_connection.poll(0);
    m_tools.update();
    check_active();
    advance();
}

void Agent_server::advance()
{
    while (!m_active.has_value() && !m_queue.empty()) {
        Tool_call call = std::move(m_queue.front());
        m_queue.pop_front();
        start_call(std::move(call));
    }
}

void Agent_server::close()
{
    m_connection.close();
}

auto Agent_server::has_game() const -> bool
{
    return m_tools.get_control().get_view() != nullptr;
}

auto Agent_server::make_no_game_text() const -> std::string
{
    const std::string status = m_connection.get_status_text();
    return status.empty() ? std::string{"The game has started, but the host has not sent the first view yet. Call wait.\n"} : status;
}

auto Agent_server::make_no_game_result(const Tool_status status) const -> Tool_result
{
    return Tool_result{.status = status, .text = make_no_game_text()};
}

// The state of the connection first, when there is something to say about it
auto Agent_server::with_status(Tool_result result) const -> Tool_result
{
    result.text = m_connection.get_status_text() + result.text;
    return result;
}

auto Agent_server::is_wait_over() const -> bool
{
    if (m_connection.get_state() == Connection_state::ended) {
        return true;
    }
    if (!has_game()) {
        return false;
    }
    if (m_connection.get_state() == Connection_state::lost) {
        return m_tools.get_control().get_view()->winner != no_player; // otherwise the program is rejoining
    }
    return m_tools.is_wait_over();
}

auto Agent_server::make_wait_result() -> Tool_result
{
    if (!has_game()) {
        return make_no_game_result(Tool_status::ok);
    }
    Tool_result result = with_status(m_tools.get_state(State_detail::changes));
    if (!is_wait_over()) {
        result.text += "not your turn yet, call wait again\n";
    }
    return result;
}

auto Agent_server::make_note_result(const std::string& text) -> Tool_result
{
    if (m_connection.send_note(text)) {
        return Tool_result{.text = "noted\n"};
    }
    if (!has_game()) {
        return make_no_game_result(Tool_status::error);
    }
    return with_status(Agent_tools::make_error(
        (m_connection.get_state() == Connection_state::playing) ? Tool_error::not_sent : Tool_error::not_connected,
        (m_connection.get_state() == Connection_state::playing) ? "the host has too many notes of this game or its queue is full" : std::string{}
    ));
}

void Agent_server::start_call(Tool_call call)
{
    log_agent->trace("call {}", get_name(call.tool));
    switch (call.tool) {
        case Agent_tool::get_rules: {
            finish(call, has_game() ? m_tools.get_rules() : make_no_game_result(Tool_status::error));
            return;
        }
        case Agent_tool::get_state: {
            finish(call, has_game() ? with_status(m_tools.get_state(call.is_full ? State_detail::full : State_detail::changes)) : make_no_game_result(Tool_status::ok));
            return;
        }
        case Agent_tool::get_moves: {
            finish(call, has_game() ? m_tools.get_moves(call.unit) : make_no_game_result(Tool_status::error));
            return;
        }
        case Agent_tool::look: {
            finish(call, has_game() ? m_tools.look(call.center, call.radius) : make_no_game_result(Tool_status::error));
            return;
        }
        case Agent_tool::note: {
            finish(call, make_note_result(call.text));
            return;
        }
        case Agent_tool::command: {
            if (!has_game()) {
                finish(call, make_no_game_result(Tool_status::error));
            } else if (m_connection.get_state() != Connection_state::playing) {
                finish(call, with_status(Agent_tools::make_error(Tool_error::not_connected)));
            } else {
                m_tools.start_commands(call.commands);
                m_active = Active_call{.call = std::move(call)};
                check_active();
            }
            return;
        }
        case Agent_tool::wait: {
            const Program_clock::Duration timeout = std::chrono::duration_cast<Program_clock::Duration>(std::chrono::duration<double>{call.timeout_s});
            m_active = Active_call{.call = std::move(call), .deadline = m_clock.get_limit_time() + timeout};
            check_active();
            return;
        }
    }
}

void Agent_server::check_active()
{
    if (!m_active.has_value()) {
        return;
    }
    if (m_active->call.tool == Agent_tool::command) {
        std::optional<Tool_result> result = m_tools.take_command_result();
        if (result.has_value()) {
            if (!m_active->is_cancelled) {
                finish(m_active->call, result.value());
            }
            m_active.reset();
        }
        return;
    }
    if (is_wait_over() || (m_clock.get_limit_time() >= m_active->deadline)) {
        const Tool_call call = m_active->call;
        m_active.reset();
        finish(call, make_wait_result());
    }
}

} // namespace power_deluxe

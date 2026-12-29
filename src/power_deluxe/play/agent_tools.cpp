#include "agent_tools.hpp"

#include "player_view.hpp"
#include "rules_text.hpp"
#include "session.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <utility>

namespace power_deluxe {

Agent_tools::Parts::Parts(std::shared_ptr<const Tiles> game_tiles, Player_control& control)
    : tiles       {std::move(game_tiles)}
    , names       {*tiles}
    , agent_orders{*tiles, names, control}
    , batch       {*tiles, names, control, agent_orders}
    , state_text  {*tiles, names}
    , moves_text  {*tiles, names}
{
}

Agent_tools::Agent_tools()
{
    m_control.set_path_mode(Path_mode::avoid_terrain_damage);
    m_control.set_change_handler([this](const Control_change change) -> void { on_change(change); });
}

Agent_tools::~Agent_tools() noexcept
{
    m_control.set_session(nullptr);
}

void Agent_tools::set_session(Session* const session)
{
    if (m_parts) {
        m_parts->batch.abort();
    }
    m_session = session;
    m_control.set_session(session);
    if ((session != nullptr) && (!m_parts || (m_parts->tiles != session->get_tiles()))) {
        m_parts = std::make_unique<Parts>(session->get_tiles(), m_control);
    }
    if (!m_parts) {
        return;
    }
    m_parts->agent_orders.clear();
    m_parts->state_text.clear();
    if (m_has_played && (session != nullptr)) {
        m_parts->state_text.add_news("You are back in the game after a lost connection. All goto and sentry orders are gone: give them again.");
    }
}

void Agent_tools::forget_game()
{
    m_has_played = false;
    if (m_parts) {
        m_parts->state_text.forget_messages();
    }
}

void Agent_tools::on_change(const Control_change change)
{
    const Player_view* const view = m_control.get_view();
    if (view == nullptr) {
        return;
    }
    if (change == Control_change::view) {
        m_has_played = true;
        m_parts->state_text.on_view(*view);
        m_sentry_news.clear();
        m_parts->agent_orders.on_view(m_sentry_news);
        for (std::string& sentence : m_sentry_news) {
            m_parts->state_text.add_news(std::move(sentence));
        }
    }
    take_order_ends();
}

void Agent_tools::take_order_ends()
{
    m_order_ends.clear();
    m_control.take_order_ends(m_order_ends);
    m_parts->state_text.on_orders_ended(*m_control.get_view(), m_order_ends);
}

void Agent_tools::update()
{
    if (m_parts) {
        m_parts->batch.update();
    }
}

auto Agent_tools::make_error(const Tool_error error, const std::string& values) -> Tool_result
{
    return Tool_result{.status = Tool_status::error, .text = describe_error(error, values) + "\n"};
}

auto Agent_tools::get_control() const -> const Player_control&
{
    return m_control;
}

auto Agent_tools::get_rules() const -> Tool_result
{
    const Player_view* const view = m_control.get_view();
    return (view != nullptr) ? Tool_result{.text = make_rules_text(*m_parts->tiles, m_parts->names, *view)} : make_error(Tool_error::not_in_game);
}

auto Agent_tools::get_state(const State_detail detail) -> Tool_result
{
    if (m_control.get_view() == nullptr) {
        return make_error(Tool_error::not_in_game);
    }
    return Tool_result{.text = m_parts->state_text.make(m_control, m_parts->agent_orders, *m_session, detail)};
}

auto Agent_tools::get_moves(const std::string_view unit) -> Tool_result
{
    const Player_view* const view = m_control.get_view();
    if (view == nullptr) {
        return make_error(Tool_error::not_in_game);
    }
    const std::optional<unit_id_t> id = parse_unit(unit);
    if (!id.has_value()) {
        return make_error(Tool_error::bad_unit, echo_text(unit));
    }
    if (view->find_own_unit(id.value()) == nullptr) {
        const Enemy_unit* const enemy = view->find_enemy_unit(id.value());
        return (enemy != nullptr)
            ? make_error(Tool_error::enemy_unit, fmt::format("{} belongs to {}", to_unit_text(enemy->id), to_player_text(enemy->player)))
            : make_error(Tool_error::unknown_unit, to_unit_text(id.value()));
    }
    return Tool_result{.text = m_parts->moves_text.make(m_control, m_parts->state_text.get_sites(), id.value())};
}

auto Agent_tools::look(const std::string_view center, const int radius) const -> Tool_result
{
    const Player_view* const view = m_control.get_view();
    if (view == nullptr) {
        return make_error(Tool_error::not_in_game);
    }
    const std::optional<Tile_coordinate> position = parse_hex(center);
    if (!position.has_value()) {
        return make_error(Tool_error::bad_hex, echo_text(center));
    }
    const Map& map = view->known_terrain.terrain;
    if (!map.contains(position.value())) {
        return make_error(Tool_error::hex_not_on_map, fmt::format("{} on a map of {}x{}", to_text(position.value()), map.width(), map.height()));
    }
    if ((radius < 1) || (radius > max_look_radius)) {
        return make_error(Tool_error::bad_radius, fmt::format("{}", radius));
    }
    return Tool_result{.text = m_parts->moves_text.look(m_control, position.value(), radius)};
}

void Agent_tools::start_commands(const std::span<const std::string> commands)
{
    m_command_error.reset();
    if (m_parts && m_parts->batch.is_running()) {
        m_command_error = make_error(Tool_error::batch_running);
    } else if (m_control.get_view() == nullptr) {
        m_command_error = make_error(Tool_error::not_in_game);
    } else if (commands.empty()) {
        m_command_error = make_error(Tool_error::no_commands);
    } else if (commands.size() > max_batch_size) {
        m_command_error = make_error(Tool_error::too_many_commands, fmt::format("{} of at most {}", commands.size(), max_batch_size));
    } else {
        m_has_batch = true;
        m_parts->batch.start(commands);
    }
}

auto Agent_tools::take_command_result() -> std::optional<Tool_result>
{
    if (m_command_error.has_value()) {
        return std::exchange(m_command_error, std::nullopt);
    }
    if (!m_has_batch || m_parts->batch.is_running()) {
        return std::nullopt;
    }
    m_has_batch = false;
    // After a rejoin there is no view until the host has sent one
    const std::string changes = (m_control.get_view() != nullptr) ? m_parts->state_text.make(m_control, m_parts->agent_orders, *m_session, State_detail::changes) : std::string{};
    return Tool_result{.text = m_parts->batch.get_text() + changes};
}

auto Agent_tools::is_wait_over() const -> bool
{
    const Player_view* const view = m_control.get_view();
    if (view == nullptr) {
        return false;
    }
    const bool is_at_end = (view->winner != no_player) || !m_control.is_connected() || view->players.at(static_cast<std::size_t>(view->player)).eliminated;
    return is_at_end || m_control.can_command();
}

} // namespace power_deluxe

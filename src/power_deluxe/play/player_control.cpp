#include "player_control.hpp"

#include "building.hpp"
#include "combat.hpp"
#include "movement.hpp"
#include "route_planner.hpp"
#include "rule_helpers.hpp"
#include "session.hpp"
#include "terrain_type.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <type_traits>
#include <utility>
#include <variant>

namespace power_deluxe {

Player_control::Player_control() = default;

Player_control::~Player_control() noexcept = default;

void Player_control::set_session(Session* const session)
{
    if (m_session != nullptr) {
        m_session->set_view_handler({});
        m_session->set_result_handler({});
        m_session->set_message_result_handler({});
    }
    m_session = session;
    m_odds_calculator.reset();
    m_tiles.reset();
    m_orders .clear();
    m_reports.clear();
    m_turn_recording.clear();
    m_message.clear();
    m_path   .clear();
    m_selected_hex.reset();
    m_enemies         = Enemy_memory{};
    m_has_odds        = false;
    m_has_terrain_odds = false;
    m_has_demolition_preview = false;
    m_demolition_hex_count   = 0;
    m_pointed_hex.reset();
    m_odds_target.reset();
    m_selected_unit   = no_unit_id;
    m_aim             = Order_aim{};
    m_neighbor_count  = 0;
    m_can_fire        = false;
    m_waiting_count   = 0;
    m_last_answer     = Command_answer{};
    m_message_answer  = Message_answer{};
    m_pending_message = no_request;
    m_read_message_number = 0;
    m_pending_request = no_request;
    m_stepping_unit   = no_unit_id;
    m_wants_to_resign = false;
    m_has_view        = false;
    m_current_player  = no_player;
    m_turn            = 0;
    if (m_session != nullptr) {
        m_session->set_view_handler  ([this](const Player_view& view) -> void { on_view(view); });
        m_session->set_result_handler([this](const uint32_t request, const Command_result result) -> void { on_result(request, result); });
        m_session->set_message_result_handler(
            [this](const uint32_t request, const Message_result result) -> void {
                if (request == m_pending_message) {
                    m_pending_message = no_request;
                    m_message_answer  = Message_answer{.request = request, .result = result};
                }
            }
        );
    }
}

void Player_control::set_path_mode(const Path_mode mode)
{
    m_path_mode = mode;
    m_orders.set_path_mode(mode);
}

void Player_control::on_session_closed()
{
    m_pending_request = no_request;
    m_stepping_unit   = no_unit_id;
    m_wants_to_resign = false;
    if (get_view() != nullptr) {
        update_hints();
        notify(Control_change::selection);
    }
}

auto Player_control::send_message(const int receiver, const std::string& text) -> uint32_t
{
    if ((m_session == nullptr) || (m_messaging == Messaging::off) || is_message_pending()) {
        return no_request;
    }
    m_pending_message = m_session->send_message(receiver, text);
    return m_pending_message;
}

void Player_control::set_messaging(const Messaging messaging)
{
    m_messaging = messaging;
}

auto Player_control::get_messaging() const -> Messaging
{
    return m_messaging;
}

void Player_control::mark_messages_read(const int number)
{
    if (number <= m_read_message_number) {
        return;
    }
    m_read_message_number = number;
    if (m_read_handler) {
        m_read_handler(number);
    }
}

void Player_control::set_first_view_handler(std::function<void()> handler)
{
    m_first_view_handler = std::move(handler);
}

void Player_control::restore_orders(const std::span<const Saved_order> orders, const Skip_rule skip_rule)
{
    m_orders.restore(m_known.get_state(), get_view()->player, orders, skip_rule);
}

void Player_control::set_orders_handler(std::function<void()> handler)
{
    m_orders_handler = std::move(handler);
}

void Player_control::save_orders(std::vector<Saved_order>& out_orders) const
{
    m_orders.save(m_known.get_state(), get_view()->player, out_orders);
}

void Player_control::set_read_handler(std::function<void(int number)> handler)
{
    m_read_handler = std::move(handler);
}

auto Player_control::get_messages() const -> std::span<const Player_message>
{
    return ((m_session != nullptr) && (m_messaging == Messaging::on)) ? m_session->get_messages() : std::span<const Player_message>{};
}

auto Player_control::get_read_message_number() const -> int
{
    return m_read_message_number;
}

auto Player_control::get_unread_message_count() const -> int
{
    // The numbers grow, so only the unread ones at the end are looked at
    const std::span<const Player_message> messages = get_messages();
    int                                   count    = 0;
    for (std::size_t i = messages.size(); (i > 0) && (messages[i - 1].number > m_read_message_number); --i) {
        count += (messages[i - 1].sender != m_session->get_player()) ? 1 : 0;
    }
    return count;
}

auto Player_control::is_message_pending() const -> bool
{
    return (m_pending_message != no_request) && is_connected(); // a lost connection brings no answer
}

auto Player_control::get_message_answer() const -> const Message_answer&
{
    return m_message_answer;
}

auto Player_control::get_view() const -> const Player_view*
{
    // Before the first update the view is an empty one
    return ((m_session != nullptr) && m_has_view) ? m_session->get_view() : nullptr;
}

auto Player_control::get_tiles() const -> const std::shared_ptr<const Tiles>&
{
    return m_tiles;
}

auto Player_control::is_connected() const -> bool
{
    return (m_session != nullptr) && (m_session->get_session_state() != Session_state::closed);
}

auto Player_control::is_own_turn() const -> bool
{
    const Player_view* const view = get_view();
    return is_connected() && (view != nullptr) && (view->winner == no_player) && (view->current_player == view->player);
}

auto Player_control::is_playing() const -> bool
{
    const Player_view* const view = get_view();
    return is_connected() && (view != nullptr) && (view->winner == no_player) && !view->players[view->player].eliminated;
}

auto Player_control::is_busy() const -> bool
{
    // A lost connection brings no result
    return (m_pending_request != no_request) && is_connected();
}

auto Player_control::can_command() const -> bool
{
    return is_own_turn() && !is_busy();
}

auto Player_control::get_selected_hex() const -> std::optional<Tile_coordinate>
{
    return m_selected_hex;
}

auto Player_control::get_selected_unit() const -> const Unit*
{
    const Player_view* const view = get_view();
    return (view != nullptr) ? view->find_own_unit(m_selected_unit) : nullptr;
}

auto Player_control::get_neighbors() const -> std::span<const Neighbor_hex>
{
    return std::span<const Neighbor_hex>{m_neighbors.data(), m_neighbor_count};
}

auto Player_control::get_move_to_path() const -> std::span<const Tile_coordinate>
{
    return m_path;
}

auto Player_control::get_fire_range() const -> const Fire_range*
{
    return m_can_fire ? &m_fire_range : nullptr;
}

auto Player_control::get_move_area() const -> const Move_area*
{
    return m_move_area.hexes.empty() ? nullptr : &m_move_area;
}

auto Player_control::get_orders() const -> const Unit_orders&
{
    return m_orders;
}

auto Player_control::get_waiting_count() const -> int
{
    return m_waiting_count;
}

auto Player_control::get_reports() const -> const Report_log&
{
    return m_reports;
}

auto Player_control::get_turn_recording() const -> const Turn_recording&
{
    return m_turn_recording;
}

auto Player_control::get_message() const -> const std::string&
{
    return m_message;
}

auto Player_control::get_known_state() const -> const Game_state&
{
    return m_known.get_state();
}

auto Player_control::get_enemy_memory() const -> const Enemy_memory&
{
    return m_enemies;
}

auto Player_control::get_last_answer() const -> const Command_answer&
{
    return m_last_answer;
}

auto Player_control::get_attack_odds() const -> const Attack_odds*
{
    return m_has_odds ? &m_odds : nullptr;
}

auto Player_control::get_pointed_odds() const -> const Attack_odds*
{
    return (m_has_odds && (m_pointed_hex == m_odds.target)) ? &m_odds : nullptr;
}

auto Player_control::check(const Game_command& command) -> Command_result
{
    return (is_connected() && m_has_view) ? m_known.check(*m_tiles, command) : Command_result::not_current_player;
}

void Player_control::on_view(const Player_view& view)
{
    const bool is_first      = !m_has_view;
    const bool is_mine       = view.current_player == view.player;
    const bool was_mine      = m_current_player == view.player;
    const bool turn_started  = is_mine && (!was_mine || (m_turn != view.turn)) && (view.winner == no_player);
    if (!m_has_view) {
        m_tiles = m_session->get_tiles(); // they do not change after the start
        m_odds_calculator.emplace(*m_tiles);
        m_turn_summary.clear();
    }
    if (was_mine && !is_mine && m_has_view) {
        m_turn_summary.clear(); // the own turn has ended: what comes now is for the next one
    }
    m_turn_summary.add(view);
    if (has_step_handler()) {
        make_view_step(view, m_step);
        notify_step(m_step, m_has_view ? Step_kind::next : Step_kind::jump); // the first one after a rejoin too
    }
    m_view_reports.clear();
    for (const Known_event& event : view.events) {
        m_view_reports.push_back(make_report(*m_tiles, view, event));
        m_view_reports.back().is_new = !was_mine;
    }
    if (has_step_handler()) {
        record_view(view);
    }
    m_has_view       = true;
    m_current_player = view.current_player;
    m_turn           = view.turn;

    m_known.update(*m_tiles, view);
    if (turn_started) {
        m_enemies.repair(*m_tiles, view);
    }
    m_enemies.add_damage(view);
    m_enemies.update(*m_tiles, view);
    for (const Report& report : m_view_reports) {
        m_reports.add(report);
    }
    if (turn_started) {
        m_orders.start_turn();
        for (const Known_event& event : view.events) {
            if ((event.type == Event_type::production_finished) && (event.player == view.player) && event.location.has_value()) {
                m_orders.add_finished_production(event.location.value());
            }
        }
    }
    m_orders.update(*m_tiles, m_known.get_state(), view.player);
    if (is_first && m_first_view_handler) {
        m_first_view_handler();
    }

    const Unit* const unit = view.find_own_unit(m_selected_unit);
    if (unit != nullptr) {
        m_selected_hex = unit->location;
    } else {
        m_selected_unit = no_unit_id;
    }
    if (turn_started) {
        const unit_id_t   first_unit = m_orders.find_waiting(no_unit_id, Search_direction::next);
        const Unit* const first      = view.find_own_unit(first_unit);
        if (first != nullptr) {
            m_selected_unit = first_unit;
            m_selected_hex  = first->location;
        }
    }
    update_hints();
    notify(Control_change::view);
    if (turn_started) {
        notify(Control_change::turn_started);
    }
    take_steps();
}

// What comes during the own turn is no part of it. A view can skip the turns of the others, when nobody else is left in the game.
void Player_control::record_view(const Player_view& view)
{
    const bool is_mine       = view.current_player == view.player;
    const bool was_mine      = m_current_player == view.player;
    const bool is_own_turn   = is_mine && was_mine && (m_turn == view.turn);
    const bool is_in_game    = !view.players[static_cast<std::size_t>(view.player)].eliminated;
    if (!is_own_turn && is_in_game) {
        if (was_mine) {
            m_turn_recording.begin();
        }
        m_turn_recording.add(view, m_step, m_view_reports);
    }
    if (is_mine) {
        m_turn_recording.set_start(view);
    }
}

void Player_control::show_again()
{
    const Player_view* const view = get_view();
    if (view == nullptr) {
        return;
    }
    if (has_step_handler()) {
        make_view_step(*view, m_step);
        notify_step(m_step, Step_kind::jump);
    }
    notify(Control_change::view);
}

void Player_control::on_result(const uint32_t request, const Command_result result)
{
    if (request != m_pending_request) {
        return;
    }
    m_pending_request = no_request;
    if (result != Command_result::ok) {
        m_message = c_str(result);
        // After a turn that the host ended the order goes on in the next one
        if ((m_stepping_unit != no_unit_id) && (result != Command_result::not_current_player)) {
            m_orders.stop_move_to(m_stepping_unit, m_message);
        }
    }
    if (m_stepping_unit == no_unit_id) {
        m_last_answer = Command_answer{.request = request, .result = result};
    }
    m_stepping_unit = no_unit_id;
    if (m_wants_to_resign) {
        resign();
        return;
    }
    take_steps();
}

// One step; the view and the result it brings call this again
void Player_control::take_steps()
{
    if (!can_command()) {
        return;
    }
    const std::optional<Move_command> step = m_orders.take_step(*m_tiles, m_known.get_state(), m_message);
    if (step.has_value()) {
        m_pending_request = m_session->send_command(step.value());
        m_stepping_unit   = is_busy() ? step.value().unit : no_unit_id;
    }
    update_hints();
    notify(Control_change::selection);
}

namespace {

// Whom the command sends away or lets fire; no_unit_id for the other commands, which leave the orders as they are
[[nodiscard]] auto get_acting_unit(const Game_command& command) -> unit_id_t
{
    return std::visit(
        [](const auto& concrete_command) -> unit_id_t {
            using Command = std::remove_cvref_t<decltype(concrete_command)>;
            if constexpr (std::is_same_v<Command, Move_command> || std::is_same_v<Command, Unload_command> || std::is_same_v<Command, Ranged_attack_command>) {
                return concrete_command.unit;
            } else {
                return no_unit_id;
            }
        },
        command
    );
}

}

auto Player_control::send_command(const Game_command& command) -> uint32_t
{
    if (is_busy() || !is_playing() || (!is_own_turn() && !std::holds_alternative<Resign_command>(command))) {
        return no_request;
    }
    const unit_id_t unit = get_acting_unit(command);
    if (unit != no_unit_id) {
        m_orders.cancel_move_to(unit);
        m_orders.wake(unit);
    }
    const Build_command* const build   = std::get_if<Build_command>(&command);
    const Unit* const          builder = (build != nullptr) ? m_known.get_state().find_unit(build->unit) : nullptr;
    if ((builder != nullptr) && (build->building != Building::none)) {
        const Game_state& state = m_known.get_state();
        if (get_build_turns(m_tiles->get_unit_type(builder->type), build->building, get_terrain_type_at(*m_tiles, state.map, builder->location)) > 0) {
            m_orders.cancel_move_to(builder->id); // its next step would end the building
        }
    }
    if (std::holds_alternative<End_round_command>(command)) {
        m_reports.mark_all_read();
    }
    m_aim = Order_aim{};
    m_message.clear();
    m_pending_request = m_session->send_command(command);
    if (!is_busy()) {
        m_message = "The command could not be sent";
    }
    return m_pending_request;
}

void Player_control::set_selection(const std::optional<Tile_coordinate> position, const unit_id_t unit)
{
    m_selected_hex  = position;
    m_selected_unit = unit;
    m_aim           = Order_aim{};
    m_orders.look_at(unit);
    m_message.clear();
    update_hints();
    notify(Control_change::selection);
}

void Player_control::set_pointed_hex(const std::optional<Tile_coordinate> position)
{
    m_pointed_hex = position;
    update_odds();
}

void Player_control::set_fire_aim(const Fire_aim aim)
{
    if (aim == m_fire_aim) {
        return;
    }
    m_fire_aim = aim;
    if (get_view() != nullptr) {
        update_hints();
        notify(Control_change::selection);
    }
}

auto Player_control::get_fire_aim() const -> Fire_aim
{
    return m_fire_aim;
}

auto Player_control::get_terrain_odds() const -> const Terrain_odds*
{
    return m_has_terrain_odds ? &m_terrain_odds : nullptr;
}

auto Player_control::has_visible_enemy(const Tile_coordinate position) const -> bool
{
    const Player_view* const view = get_view();
    return (view != nullptr) && std::any_of(
        view->enemy_units.begin(),
        view->enemy_units.end(),
        [position](const Enemy_unit& enemy) -> bool { return enemy.location == position; }
    );
}

auto Player_control::get_attack_kind(const Unit& unit, const Tile_coordinate target) const -> Attack_kind
{
    const int  distance  = m_known.get_state().map.distance(unit.location, target);
    const bool is_ranged = is_in_firing_range(m_tiles->get_unit_type(unit.type), unit.mode, distance) && has_visible_enemy(target);
    return is_ranged ? Attack_kind::ranged : Attack_kind::close;
}

void Player_control::update_odds()
{
    m_has_odds               = false;
    m_has_terrain_odds       = false;
    m_has_demolition_preview = false;
    if (m_pointed_hex.has_value() && has_visible_enemy(m_pointed_hex.value())) {
        m_odds_target = m_pointed_hex;
    }
    if (m_odds_target.has_value() && !has_visible_enemy(m_odds_target.value())) {
        m_odds_target.reset();
    }
    const Unit* const unit = get_selected_unit();
    if (!is_connected() || (unit == nullptr)) {
        return;
    }
    if (wants_demolition(*unit) && m_pointed_hex.has_value()) {
        m_has_demolition_preview = make_demolition_preview(*unit, m_pointed_hex.value(), m_demolition_preview);
    } else if (aims_at_any_hex() && m_pointed_hex.has_value()) {
        const Command_result now = check(Ranged_attack_command{.unit = unit->id, .target = m_pointed_hex.value()});
        m_has_terrain_odds = calculate_terrain_odds(*m_tiles, m_known.get_state(), *unit, m_pointed_hex.value(), now, m_terrain_odds);
    }
    if (!m_odds_target.has_value()) {
        return;
    }
    const Tile_coordinate target = m_odds_target.value();
    const Attack_kind     kind   = get_attack_kind(*unit, target);
    const Command_result  now    = (kind == Attack_kind::ranged)
        ? check(Ranged_attack_command{.unit = unit->id, .target = target})
        : check(Move_command         {.unit = unit->id, .target = target});
    m_has_odds = m_odds_calculator.value().calculate(m_known.get_state(), m_enemies, *unit, target, kind, now, m_odds);
}

auto Player_control::make_demolition_preview(const Unit& unit, const Tile_coordinate target, Demolition_preview& out_preview) -> bool
{
    const Game_state& state = m_known.get_state();
    if (!state.map.contains(target) || !state.known_terrain[static_cast<std::size_t>(unit.player)].is_known(target)) {
        return false;
    }
    const Command_result now = check(Build_command{
        .unit     = unit.id,
        .building = Building::demolition,
        .target   = (target == unit.location) ? std::nullopt : std::optional<Tile_coordinate>{target}
    });
    const terrain_t                terrain = m_tiles->get_terrain_from_tile(state.map.get_terrain_tile(target));
    const std::optional<terrain_t> result  = find_demolished_terrain(*m_tiles, terrain);
    out_preview.target = target;
    out_preview.now    = now;
    out_preview.text   = (now == Command_result::ok)
        ? fmt::format("Demolish: {} -> {}", describe_terrain(m_tiles->get_terrain_type(terrain)), describe_terrain(m_tiles->get_terrain_type(result.value())))
        : fmt::format("Cannot demolish the {}", describe_terrain(m_tiles->get_terrain_type(terrain)));
    out_preview.note   = (now == Command_result::ok) ? "A right click demolishes at once" : fmt::format("Not now: {}", c_str(now));
    return true;
}

void Player_control::update_fire_range(const Unit& unit)
{
    m_can_fire = check_fire(*m_tiles, m_known.get_state(), unit) == Command_result::ok;
    if (m_can_fire) {
        m_fire_range.center   = unit.location;
        m_fire_range.distance = get_mode_values(*m_tiles, unit).range;
        find_fire_targets(*m_tiles, m_known.get_state(), unit, m_fire_range.targets);
        m_fire_range.other_hexes.clear();
        if (aims_at_any_hex()) {
            find_other_fire_hexes(*m_tiles, m_known.get_state(), unit, m_fire_range.other_hexes);
        }
    }
}

// The ways by the move points as find_path() goes them; a unit with a tank also needs a fuel for each step, which an aircraft pays with each move point
void Player_control::update_move_area(const Unit& unit)
{
    if (unit.carrier != no_unit_id) {
        return; // it unloads to a neighbor hex
    }
    const Game_state& state     = m_known.get_state();
    const Unit_type&  unit_type = m_tiles->get_unit_type(unit.type);
    const int         limit     = (unit_type.fuel > 0) ? std::min(unit.move_points, unit.fuel) : unit.move_points;
    if (limit <= 0) {
        return;
    }
    m_move_reach.update(*m_tiles, state, unit, Path_mode::fewest_move_points);
    const std::size_t width = static_cast<std::size_t>(state.map.width());
    m_move_area_mask.assign(width * static_cast<std::size_t>(state.map.height()), uint8_t{0});
    const auto get_index = [width](const Tile_coordinate position) -> std::size_t {
        return static_cast<std::size_t>(position.x) + (static_cast<std::size_t>(position.y) * width);
    };
    m_move_area.hexes.push_back(unit.location);
    m_move_area_mask[get_index(unit.location)] = 1;
    for (int y = 0; y < state.map.height(); ++y) {
        for (int x = 0; x < state.map.width(); ++x) {
            const Tile_coordinate         position{static_cast<coordinate_t>(x), static_cast<coordinate_t>(y)};
            const std::optional<uint64_t> weight = m_move_reach.get_weight(position);
            if (!weight.has_value() || (weight.value() == 0) || (weight.value() > static_cast<uint64_t>(limit)) || is_taken(*m_tiles, state, unit, position)) {
                continue;
            }
            m_move_area.hexes.push_back(position);
            m_move_area_mask[get_index(position)] = 1;
            if (get_max_terrain_damage(*m_tiles, state, unit, position) > 0) {
                m_move_area.damage_hexes.push_back(position);
            }
        }
    }
    if (m_move_area.hexes.size() == 1) {
        m_move_area.hexes.clear();
        m_move_area.damage_hexes.clear();
        return;
    }
    for (const Tile_coordinate position : m_move_area.hexes) {
        for (direction_t side = direction_first; side <= direction_last; ++side) {
            if (m_move_area_mask[get_index(state.map.neighbor(position, side))] == 0) {
                m_move_area.edges.push_back(Area_edge{.position = position, .side = side});
            }
        }
    }
}

void Player_control::update_move_fuel_risk(const Unit& unit)
{
    if (m_move_area.hexes.empty() || (m_tiles->get_unit_type(unit.type).fuel == 0)) {
        return;
    }
    const Game_state& state = m_known.get_state();
    find_refuel_places(*m_tiles, state, unit, Refuel_place::own_city_or_carrier, m_move_refuel_places);
    m_move_return.update(*m_tiles, state, unit, m_move_refuel_places);
    for (const Tile_coordinate position : std::span{m_move_area.hexes}.subspan(1)) {
        const std::optional<int> steps = m_move_return.get_step_count(position);
        // A right click on a neighbor moves directly, even when a detour costs fewer move points.
        if (is_neighbor(state.map, unit.location, position)) {
            m_move_fuel_path.assign(1, position);
        } else {
            m_move_reach.get_path(position, m_move_fuel_path);
        }
        const Way_progress arrival = follow_way(*m_tiles, state, unit, m_move_fuel_path);
        if (!arrival.dry_hex.has_value() && steps.has_value() && (arrival.fuel >= steps.value())) {
            continue;
        }
        Fuel_risk risk{.position = position};
        if (!arrival.dry_hex.has_value()) {
            risk.fuel_left = arrival.fuel;
        }
        if (steps.has_value()) {
            m_move_return.get_path(position, m_move_fuel_path);
            risk.step_count = steps.value();
            risk.place      = m_move_fuel_path.empty() ? position : m_move_fuel_path.back();
        }
        m_move_area.fuel_risks.push_back(risk);
    }
}

void Player_control::update_hints()
{
    m_neighbor_count       = 0;
    m_can_fire             = false;
    m_demolition_hex_count = 0;
    m_move_area.hexes.clear();
    m_move_area.damage_hexes.clear();
    m_move_area.fuel_risks.clear();
    m_move_area.edges.clear();
    m_path.clear();
    m_waiting_count = m_orders.get_waiting_count();
    if (m_orders_handler && !is_busy() && (get_view() != nullptr)) {
        m_orders_handler();
    }
    check_aim();
    update_odds();

    const Unit* const unit = get_selected_unit();
    if ((unit == nullptr) || is_city(*m_tiles, *unit)) {
        return;
    }
    const std::optional<Tile_coordinate> target = m_orders.get_move_to(unit->id);
    if (target.has_value()) {
        static_cast<void>(m_orders.find_way(*m_tiles, m_known.get_state(), unit->id, m_path)); // empty when there is none
    }
    if (!is_own_turn()) {
        return;
    }
    update_fire_range(*unit);
    update_demolition_hexes(*unit);
    update_move_area(*unit);
    update_move_fuel_risk(*unit);
    const Game_state& state = m_known.get_state();
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate position   = state.map.neighbor(unit->location, direction);
        const bool            is_carried = unit->carrier != no_unit_id;
        if (check_step(*unit, position) != Command_result::ok) {
            continue;
        }
        const bool has_enemy = std::any_of(
            state.units.begin(),
            state.units.end(),
            [unit, position](const Unit& other) -> bool { return (other.player != unit->player) && (other.location == position); }
        );
        m_neighbors[m_neighbor_count] = Neighbor_hex{
            .position = position,
            .use      = is_carried ? Neighbor_use::unload : (has_enemy ? Neighbor_use::attack : Neighbor_use::move)
        };
        ++m_neighbor_count;
    }
    if (m_aim.target.has_value()) {
        update_preview(*unit);
    }
}

void Player_control::select_hex(const Tile_coordinate position)
{
    const Player_view* const view = get_view();
    if (view == nullptr) {
        return;
    }
    set_selection(position, find_next_unit(*m_tiles, *view, position, m_selected_unit));
}

void Player_control::select_unit(const unit_id_t unit)
{
    const Player_view* const view = get_view();
    const Unit* const        own  = (view != nullptr) ? view->find_own_unit(unit) : nullptr;
    if (own != nullptr) {
        set_selection(own->location, unit);
    }
}

void Player_control::select_next(const Search_direction direction)
{
    const unit_id_t unit = find_next(direction);
    if (unit != no_unit_id) {
        pick_unit(unit);
    }
}

auto Player_control::find_next(const Search_direction direction) const -> unit_id_t
{
    return is_own_turn() ? m_orders.find_next(m_selected_unit, direction) : no_unit_id;
}

void Player_control::go(const Unit& unit, const Tile_coordinate target)
{
    if (unit.carrier != no_unit_id) {
        send_command(Unload_command{.unit = unit.id, .target = target});
    } else {
        send_command(Move_command{.unit = unit.id, .target = target});
    }
}

void Player_control::move_selected(const direction_t direction)
{
    const Unit* const unit = get_selected_unit();
    if (can_command() && (unit != nullptr)) {
        go(*unit, m_known.get_state().map.neighbor(unit->location, direction));
    }
}

void Player_control::order_selected(const Tile_coordinate target, const Fuel_rule fuel_rule)
{
    const Unit* const unit = get_selected_unit();
    if (!can_command() || (unit == nullptr)) {
        return;
    }
    const Game_state& state = m_known.get_state();
    if (target == unit->location) {
        cancel_selected_orders();
        return;
    }
    if (is_neighbor(state.map, unit->location, target)) {
        if (!select_unit_in_the_way(*unit, target)) {
            go(*unit, target);
        }
        return;
    }
    if (get_attack_kind(*unit, target) == Attack_kind::ranged) {
        fire_selected(target);
        return;
    }
    if (is_city(*m_tiles, *unit)) {
        m_message = c_str(Command_result::city_can_not_move);
        return;
    }
    if (unit->carrier != no_unit_id) {
        m_message = c_str(Command_result::unit_is_carried);
        return;
    }
    static_cast<void>(order_move_to(unit->id, target, fuel_rule)); // a refusal is the message
}

auto Player_control::check_step(const Unit& unit, const Tile_coordinate target) -> Command_result
{
    return (unit.carrier != no_unit_id)
        ? check(Unload_command{.unit = unit.id, .target = target})
        : check(Move_command  {.unit = unit.id, .target = target});
}

auto Player_control::has_no_room(const Unit& unit, const Tile_coordinate target) -> bool
{
    const Command_result result = check_step(unit, target);
    return (result == Command_result::battle_type_taken) || (result == Command_result::stack_full);
}

// A step into a neighbor hex where an own unit leaves no room for the unit selects that unit instead
auto Player_control::select_unit_in_the_way(const Unit& unit, const Tile_coordinate target) -> bool
{
    if (!has_no_room(unit, target)) {
        return false;
    }
    const Unit* const other = find_unit_in_the_way(*m_tiles, m_known.get_state(), unit, target);
    if ((other != nullptr) && !is_city(*m_tiles, *other)) {
        select_unit(other->id); // of the same battle type
    } else {
        select_hex(target); // a full own city
    }
    return true;
}

auto Player_control::loses_way_back(const Tile_coordinate target, const Order_mode mode) -> bool
{
    const Unit* const unit = get_selected_unit();
    if (!can_command() || (unit == nullptr) || (unit->carrier != no_unit_id) || is_city(*m_tiles, *unit) || has_visible_enemy(target)) {
        return false;
    }
    if (is_neighbor(m_known.get_state().map, unit->location, target) && has_no_room(*unit, target)) {
        return false; // order_selected() selects the unit there
    }
    const Unit_type& unit_type = m_tiles->get_unit_type(unit->type);
    if (unit_type.fuel == 0) {
        return false;
    }
    const Game_state& state = m_known.get_state();
    Route_planner planner{*m_tiles};
    planner.start(state, *unit, m_path_mode, Refuel_place::own_city_or_carrier);
    const std::optional<int> steps_now = planner.get_steps_back(unit->location);
    if (!steps_now.has_value() || (steps_now.value() > unit->fuel)) {
        return false; // it has no way back to lose
    }
    Route route;
    planner.find_route(target, route);
    return (route.result == Path_result::ok) && !route.can_return;
}

void Player_control::go_to_selected(const Tile_coordinate target, const Fuel_rule fuel_rule)
{
    const Unit* const unit = get_selected_unit();
    if (!can_command() || (unit == nullptr)) {
        return;
    }
    const Command_result result = check_order(Order_mode::go_to);
    if (result != Command_result::ok) {
        m_message = c_str(result);
        return;
    }
    m_aim = Order_aim{};
    static_cast<void>(order_move_to(unit->id, target, fuel_rule)); // a refusal is the message
}

void Player_control::order_way_back()
{
    const Unit* const unit = get_selected_unit();
    if (!can_command() || (unit == nullptr)) {
        return;
    }
    Route_planner planner{*m_tiles};
    planner.start(m_known.get_state(), *unit, m_path_mode, Refuel_place::own_city_or_carrier);
    const std::optional<Way_back> way_back = planner.find_way_back(unit->location);
    if (!way_back.has_value()) {
        m_message = "No own city or carrier with room is in reach";
        return;
    }
    if (way_back.value().place != unit->location) {
        static_cast<void>(order_move_to(unit->id, way_back.value().place)); // a refusal is the message
    }
}

auto Player_control::find_move_to_path(const Unit& unit, const Tile_coordinate target, std::vector<Tile_coordinate>& out_path) const -> Path_result
{
    const Game_state& state  = m_known.get_state();
    const Path_result result = find_path(*m_tiles, state, unit, target, m_path_mode, out_path);
    if (result != Path_result::no_way) {
        return result;
    }
    std::vector<unit_id_t> moving; // the order waits for them; once per order
    m_orders.find_moving_units(moving);
    return find_path(*m_tiles, state, unit, target, m_path_mode, out_path, moving);
}

auto Player_control::order_move_to(const unit_id_t unit, const Tile_coordinate target, const Fuel_rule fuel_rule) -> Path_result
{
    const Game_state& state  = m_known.get_state();
    const Path_result result = find_move_to_path(*state.find_unit(unit), target, m_path);
    m_message = (result == Path_result::ok) ? "" : c_str(result);
    if (result == Path_result::ok) {
        m_orders.wake(unit);
        m_orders.set_move_to(state, unit, target, fuel_rule);
    }
    take_steps();
    return result;
}

auto Player_control::order_move_toward(const unit_id_t unit, const Tile_coordinate target, const Fuel_rule fuel_rule) -> Path_result
{
    const Game_state&              state    = m_known.get_state();
    const Unit&                    own_unit = *state.find_unit(unit);
    std::optional<Tile_coordinate> stage;
    Path_result                    result = Path_result::ok;
    std::vector<unit_id_t>         moving; // the order waits for them
    m_orders.find_moving_units(moving);
    if (!state.known_terrain[own_unit.player].is_known(target)) {
        stage = find_nearest_reachable(*m_tiles, state, own_unit, target, m_path_mode);
        // When only a step that could destroy the unit leads on, the order ends at once and tells which
        const bool is_unsafe =
            (m_path_mode == Path_mode::avoid_terrain_damage) &&
            (stage == own_unit.location) &&
            (find_nearest_reachable(*m_tiles, state, own_unit, target, Path_mode::fewest_move_points) != own_unit.location);
        if ((stage == own_unit.location) && !is_unsafe) {
            stage = find_nearest_reachable(*m_tiles, state, own_unit, target, m_path_mode, {}, moving);
        }
        result = ((stage != own_unit.location) || is_unsafe) ? Path_result::ok : Path_result::target_not_known;
    } else if ((target != own_unit.location) && is_taken(*m_tiles, state, own_unit, target)) {
        if (find_nearest_reachable(*m_tiles, state, own_unit, target, m_path_mode) == own_unit.location) {
            result = has_visible_enemy(target) ? Path_result::enemy_in_target : Path_result::target_taken;
        }
    } else {
        result = find_path_toward(*m_tiles, state, own_unit, target, m_path_mode, m_path);
        if (result == Path_result::no_way) {
            result = find_path_toward(*m_tiles, state, own_unit, target, m_path_mode, m_path, moving);
        }
    }
    m_message = (result == Path_result::ok) ? "" : c_str(result);
    if (result == Path_result::ok) {
        m_orders.wake(unit);
        m_orders.set_move_toward(state, unit, target, stage, fuel_rule);
    }
    take_steps();
    return result;
}

void Player_control::take_order_ends(std::vector<Order_end>& out_ends)
{
    m_orders.take_ends(out_ends);
}

void Player_control::fire_selected(const Tile_coordinate target)
{
    const Unit* const unit = get_selected_unit();
    if (!can_command() || (unit == nullptr)) {
        return;
    }
    send_command(Ranged_attack_command{.unit = unit->id, .target = target});
}

void Player_control::capture_with_selected(const std::string& name)
{
    const Unit* const unit = get_selected_unit();
    if (unit != nullptr) {
        send_command(Capture_command{.unit = unit->id, .name = name});
    }
}

void Player_control::toggle_mode_selected()
{
    const Unit* const unit = get_selected_unit();
    if (unit != nullptr) {
        send_command(Set_mode_command{.unit = unit->id, .mode = (unit->mode == Unit_mode::low) ? Unit_mode::normal : Unit_mode::low});
    }
}

void Player_control::build_with_selected(const Building building)
{
    const Unit* const unit = get_selected_unit();
    if (unit != nullptr) {
        send_command(Build_command{.unit = unit->id, .building = building});
    }
}

void Player_control::begin_demolition_selected()
{
    const Unit* const unit = get_selected_unit();
    if ((unit == nullptr) || !can_command()) {
        return;
    }
    if (is_aiming_demolition()) {
        demolish_at(unit->location); // the key again
        return;
    }
    const Command_result result = check_demolition_near(*m_tiles, m_known.get_state(), *unit);
    if (result != Command_result::ok) {
        m_message = c_str(result);
        return;
    }
    m_aim     = Order_aim{.mode = Order_mode::demolish, .unit = unit->id};
    m_message = "Demolish: click the hex of the unit or a neighbor hex; M again for the own hex, Escape cancels";
}

void Player_control::demolish_at(const Tile_coordinate target)
{
    const Unit* const unit = m_known.get_state().find_unit(m_aim.unit);
    m_aim = Order_aim{};
    if (unit == nullptr) {
        m_message.clear();
        return;
    }
    demolish(*unit, target);
}

void Player_control::demolish_with_selected(const Tile_coordinate target)
{
    const Unit* const unit = get_selected_unit();
    if ((unit == nullptr) || !can_command()) {
        return;
    }
    demolish(*unit, target);
}

void Player_control::demolish(const Unit& unit, const Tile_coordinate target)
{
    const Build_command  command{
        .unit     = unit.id,
        .building = Building::demolition,
        .target   = (target == unit.location) ? std::nullopt : std::optional<Tile_coordinate>{target}
    };
    const Command_result result = check(command);
    if (result != Command_result::ok) {
        m_message = c_str(result);
        return;
    }
    send_command(command);
}

auto Player_control::wants_demolition(const Unit& unit) const -> bool
{
    const Unit_type& type = m_tiles->get_unit_type(unit.type);
    if ((m_aim.mode == Order_mode::demolish) && (m_aim.confirmation == Aim_confirmation::second_tap)) {
        return true;
    }
    return (m_fire_aim == Fire_aim::any_hex) && can_build(type, Building::demolition) && !has_ranged_attack(type, unit.mode); // a unit that fires keeps Shift for firing
}

auto Player_control::is_shift_demolition() const -> bool
{
    const Unit* const unit = get_selected_unit();
    return (unit != nullptr) && wants_demolition(*unit);
}

auto Player_control::get_demolition_preview() const -> const Demolition_preview*
{
    return m_has_demolition_preview ? &m_demolition_preview : nullptr;
}

auto Player_control::get_demolition_hexes() const -> std::span<const Tile_coordinate>
{
    return std::span<const Tile_coordinate>{m_demolition_hexes.data(), m_demolition_hex_count};
}

void Player_control::update_demolition_hexes(const Unit& unit)
{
    if (!wants_demolition(unit) || (unit.carrier != no_unit_id)) {
        return;
    }
    const Game_state& state = m_known.get_state();
    if (check_build(*m_tiles, state, unit, Building::demolition) == Command_result::ok) {
        m_demolition_hexes[m_demolition_hex_count] = unit.location;
        ++m_demolition_hex_count;
    }
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate neighbor = state.map.neighbor(unit.location, direction);
        if (state.map.contains(neighbor) && (check_build(*m_tiles, state, unit, Building::demolition, neighbor) == Command_result::ok)) {
            m_demolition_hexes[m_demolition_hex_count] = neighbor;
            ++m_demolition_hex_count;
        }
    }
}

auto Player_control::is_aiming_demolition() const -> bool
{
    return (m_aim.mode == Order_mode::demolish) && (m_aim.confirmation == Aim_confirmation::none);
}

auto Player_control::aims_at_any_hex() const -> bool
{
    return (m_fire_aim == Fire_aim::any_hex) || (m_aim.mode == Order_mode::fire);
}

void Player_control::drop_aim()
{
    m_aim = Order_aim{};
    m_message.clear();
}

void Player_control::check_aim()
{
    if ((m_aim.mode == Order_mode::none) || (is_own_turn() && (m_aim.unit == m_selected_unit))) {
        return;
    }
    drop_aim();
}

void Player_control::cancel_aim()
{
    if (m_aim.mode == Order_mode::none) {
        return;
    }
    const bool has_marks = m_aim.confirmation == Aim_confirmation::second_tap;
    drop_aim();
    if (has_marks) {
        update_hints();
        notify(Control_change::selection);
    }
}

void Player_control::show_message(const std::string& message)
{
    m_message = message;
}

auto Player_control::get_aim() const -> const Order_aim&
{
    return m_aim;
}

auto Player_control::get_preview() const -> const Order_preview*
{
    return m_aim.target.has_value() ? &m_preview : nullptr;
}

auto Player_control::check_order(const Order_mode mode) -> Command_result
{
    const Unit* const unit = get_selected_unit();
    if (!is_own_turn()) {
        return Command_result::not_current_player;
    }
    if (unit == nullptr) {
        return Command_result::no_such_unit;
    }
    const Game_state& state = m_known.get_state();
    switch (mode) {
        case Order_mode::go_to: {
            return
                is_city(*m_tiles, *unit)      ? Command_result::city_can_not_move :
                (unit->carrier != no_unit_id) ? Command_result::unit_is_carried   : Command_result::ok;
        }
        case Order_mode::fire: {
            return check_fire(*m_tiles, state, *unit);
        }
        case Order_mode::demolish: {
            return check_demolition_near(*m_tiles, state, *unit);
        }
        case Order_mode::unload: {
            if (unit->carrier == no_unit_id) {
                return Command_result::unit_not_carried;
            }
            // What keeps it from every hex tells more than the terrain of one of them
            Command_result reason = Command_result::terrain_not_passable;
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                const Command_result result = check_step(*unit, state.map.neighbor(unit->location, direction));
                if (result == Command_result::ok) {
                    return result;
                }
                reason = (reason == Command_result::terrain_not_passable) ? result : reason;
            }
            return reason;
        }
        case Order_mode::load: {
            return
                (unit->carrier != no_unit_id)                       ? Command_result::unit_is_carried      :
                (m_tiles->get_unit_type(unit->type).cargo_space == 0) ? Command_result::not_cargo_of_carrier : Command_result::ok;
        }
        default: {
            return Command_result::no_such_unit;
        }
    }
}

void Player_control::arm_order(const Order_mode mode)
{
    const Command_result result = check_order(mode);
    drop_aim();
    if (result == Command_result::ok) {
        m_aim = Order_aim{.mode = mode, .confirmation = Aim_confirmation::second_tap, .unit = m_selected_unit};
    } else {
        m_message = c_str(result);
    }
    if (get_view() != nullptr) {
        update_hints();
        notify(Control_change::selection);
    }
}

void Player_control::aim_at(const Tile_coordinate target)
{
    if ((m_aim.mode == Order_mode::none) || (m_aim.mode == Order_mode::load) || (m_aim.confirmation != Aim_confirmation::second_tap)) {
        return;
    }
    m_aim.target = target;
    m_message.clear();
    update_hints(); // makes the preview
    notify(Control_change::selection);
}

void Player_control::aim_attack(const Tile_coordinate target)
{
    if (!is_own_turn() || (get_selected_unit() == nullptr)) {
        return;
    }
    m_aim = Order_aim{.mode = Order_mode::attack, .confirmation = Aim_confirmation::second_tap, .unit = m_selected_unit};
    aim_at(target);
}

// After the hints, of which a move-to in sight has the path
void Player_control::update_preview(const Unit& unit)
{
    const Game_state&     state  = m_known.get_state();
    const Tile_coordinate target = m_aim.target.value();
    switch (m_aim.mode) {
        case Order_mode::attack: {
            const Command_result now = check_step(unit, target);
            if (m_odds_calculator.value().calculate(state, m_enemies, unit, target, Attack_kind::close, now, m_step_odds)) {
                describe_attack(*m_tiles, m_step_odds, m_preview);
            } else {
                drop_aim(); // the enemy is gone
            }
            break;
        }
        case Order_mode::go_to: {
            std::vector<Tile_coordinate> path;
            const Path_result            result = find_move_to_path(unit, target, path);
            Route                        route;
            if (result == Path_result::ok) {
                Route_planner planner{*m_tiles};
                planner.start(state, unit, m_path_mode, Refuel_place::own_city_or_carrier);
                planner.find_route(target, route);
                if (route.result != Path_result::ok) { // through the hexes of units that are on their way
                    route.progress.turns = count_turns(*m_tiles, state, unit, path);
                }
                m_path = path;
            }
            route.result = result;
            describe_way(*m_tiles, state, unit, route, target, get_view()->get_city_name(target), m_preview);
            break;
        }
        case Order_mode::fire: {
            const Command_result now = check(Ranged_attack_command{.unit = unit.id, .target = target});
            Terrain_odds         terrain_odds;
            if (now != Command_result::ok) {
                describe_refusal(c_str(now), m_preview);
            } else if (m_odds_calculator.value().calculate(state, m_enemies, unit, target, Attack_kind::ranged, now, m_step_odds)) {
                describe_shot(*m_tiles, m_step_odds, m_preview);
            } else if (calculate_terrain_odds(*m_tiles, state, unit, target, now, terrain_odds)) {
                describe_shot(terrain_odds, m_preview);
            } else {
                drop_aim(); // nothing tells what the shot would do
            }
            break;
        }
        case Order_mode::demolish: {
            Demolition_preview demolition;
            if (make_demolition_preview(unit, target, demolition)) {
                describe_demolition(demolition, m_preview);
            } else {
                describe_refusal(c_str(Command_result::target_not_explored), m_preview);
            }
            break;
        }
        case Order_mode::unload: {
            const Command_result now = check_step(unit, target);
            if (now == Command_result::ok) {
                describe_unloading(*m_tiles, state, unit, target, m_preview);
            } else {
                describe_refusal(c_str(now), m_preview);
            }
            break;
        }
        case Order_mode::load: // has no target
        case Order_mode::none: {
            break;
        }
    }
}

auto Player_control::find_carrier(const Unit& unit, const Tile_coordinate position) -> unit_id_t
{
    if (unit.carrier != no_unit_id) {
        return no_unit_id;
    }
    for (const Unit& other : get_view()->own_units) {
        if ((other.location == position) && (other.carrier == no_unit_id) && (check(Load_command{.carrier = other.id, .unit = unit.id}) == Command_result::ok)) {
            return other.id;
        }
    }
    return no_unit_id;
}

auto Player_control::find_direction_state(const direction_t direction) -> Direction_state
{
    Direction_state   state;
    const Unit* const unit = get_selected_unit();
    if (unit == nullptr) {
        state.reason = is_own_turn() ? "No unit is selected" : c_str(Command_result::not_current_player);
        return state;
    }
    const Game_state& game_state = m_known.get_state();
    state.position = game_state.map.neighbor(unit->location, direction);
    const Command_result result = check_step(*unit, state.position);
    if (result != Command_result::ok) {
        state.carrier = find_carrier(*unit, state.position);
        state.use     = (state.carrier != no_unit_id) ? Direction_use::load : Direction_use::blocked;
        state.reason  = (state.carrier != no_unit_id) ? "" : c_str(result);
        return state;
    }
    if (has_visible_enemy(state.position)) {
        state.use = Direction_use::attack;
        if (m_odds_calculator.value().calculate(game_state, m_enemies, *unit, state.position, Attack_kind::close, result, m_step_odds)) {
            state.win  = m_step_odds.defender_destroyed;
            state.lose = m_step_odds.attacker_destroyed;
        }
        return state;
    }
    state.use = (unit->carrier != no_unit_id) ? Direction_use::unload : Direction_use::move;
    if (m_move_area.find_fuel_risk(state.position) != nullptr) {
        state.risk = Step_risk::fuel;
    } else if (get_max_terrain_damage(*m_tiles, game_state, *unit, state.position) > 0) {
        state.risk = Step_risk::terrain_damage;
    }
    return state;
}

void Player_control::disband(const unit_id_t unit)
{
    send_command(Disband_command{.unit = unit});
}

void Player_control::skip_selected()
{
    const Unit* const unit = get_selected_unit();
    if (!is_own_turn() || (unit == nullptr) || is_city(*m_tiles, *unit)) {
        return;
    }
    m_orders.skip(unit->id);
    update_hints();
    select_next(Search_direction::next);
}

void Player_control::toggle_sentry_selected()
{
    const Unit* const unit = get_selected_unit();
    if (!is_connected() || (unit == nullptr) || is_city(*m_tiles, *unit)) {
        return;
    }
    m_orders.toggle_sentry(unit->id);
    update_hints();
    if (m_orders.is_on_sentry(unit->id)) {
        select_next(Search_direction::next);
    }
}

void Player_control::cancel_selected_orders()
{
    cancel_orders(m_selected_unit);
}

void Player_control::cancel_orders(const unit_id_t unit)
{
    if (!is_connected() || (get_view() == nullptr)) {
        return;
    }
    m_orders.cancel_move_to(unit);
    m_orders.wake(unit);
    update_hints();
    notify(Control_change::selection);
}

void Player_control::skip_unit(const unit_id_t unit)
{
    const Player_view* const view     = get_view();
    const Unit* const        own_unit = (view != nullptr) ? view->find_own_unit(unit) : nullptr;
    if (!is_own_turn() || (own_unit == nullptr) || is_city(*m_tiles, *own_unit)) {
        return;
    }
    m_orders.skip(unit);
    update_hints();
    notify(Control_change::selection);
}

void Player_control::set_sentry(const unit_id_t unit)
{
    const Player_view* const view     = get_view();
    const Unit* const        own_unit = (view != nullptr) ? view->find_own_unit(unit) : nullptr;
    if (!is_connected() || (own_unit == nullptr) || is_city(*m_tiles, *own_unit)) {
        return;
    }
    m_orders.set_sentry(unit);
    update_hints();
    notify(Control_change::selection);
}

void Player_control::load(const unit_id_t carrier, const unit_id_t unit)
{
    send_command(Load_command{.carrier = carrier, .unit = unit});
}

void Player_control::set_production(const unit_id_t city, const unit_t type)
{
    send_command(Set_production_command{.city = city, .type = type});
}

void Player_control::pause_city(const unit_id_t city, const int turns)
{
    send_command(Pause_city_command{.city = city, .turns = turns});
}

void Player_control::rename_city(const unit_id_t city, const std::string& name)
{
    send_command(Rename_city_command{.city = city, .name = name});
}

void Player_control::end_round()
{
    send_command(End_round_command{});
}

void Player_control::resign()
{
    m_wants_to_resign = is_playing() && is_busy();
    send_command(Resign_command{});
}

} // namespace power_deluxe

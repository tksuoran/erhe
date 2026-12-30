#include "game/game.hpp"

#include "bot_style.hpp"
#include "continued_game.hpp"
#include "definition_hash.hpp"
#include "game_recording.hpp"
#include "power_deluxe_log.hpp"
#include "listen_address.hpp"
#include "map_window.hpp"
#include "menu_window.hpp"
#include "protocol.hpp"
#include "tiles.hpp"
#include "touch_ui.hpp"
#include "ui_scale.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_commands/input_arguments.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cstddef>
#include <initializer_list>
#include <optional>
#include <span>
#include <utility>

namespace power_deluxe {

namespace {

constexpr float       game_start_zoom    = 3.0f;
constexpr float       observer_zoom      = 2.0f; // the land map of the host window fits
constexpr const char* c_rejoin_directory = "state/power_deluxe/rejoin";
constexpr const char* c_unit_order_path = "state/power_deluxe/unit_orders.json";
constexpr const char* c_host_key_directory = "state/power_deluxe/host_keys";
constexpr const char* c_read_message_path = "state/power_deluxe/read_messages.json";
constexpr const char* c_connection_path  = "state/power_deluxe/connection.json";
constexpr const char* c_view_path        = "state/power_deluxe/view.json";
constexpr const char* c_recording_path   = "state/power_deluxe/recordings"; // every game of this program is written here

}

Game_key_command::Game_key_command(erhe::commands::Commands& commands, const std::string_view name, std::function<void()> action)
    : Command {commands, name}
    , m_action{std::move(action)}
{
}

auto Game_key_command::try_call_with_input(erhe::commands::Input_arguments& input) -> bool
{
    const bool was_pressed = m_is_pressed;
    m_is_pressed = input.variant.button_pressed;
    if (!was_pressed || m_is_pressed) {
        return false;
    }
    m_action();
    return true;
}

Game::Game(
    erhe::commands::Commands&    commands,
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Map_editor&                  map_editor,
    Map_window&                  map_window,
    Menu_window&                 menu_window,
    Tile_renderer&               tile_renderer,
    const Tiles&                 tiles,
    Touch_ui&                    touch_ui,
    const Program_clock&         clock,
    const Sound_device           sound_device,
    const Router_settings&       router_settings,
    const Settings_repair        settings_repair
)
    : m_commands        {commands}
    , m_clock           {clock}
    , m_map_window      {map_window}
    , m_program_tiles   {tiles}
    , m_listen_address  {make_listen_address()}
    , m_search_port     {make_search_port()}
    , m_internet_port   {router_settings, clock}
    , m_touch_ui        {touch_ui}
    , m_view_settings_store{c_view_path, settings_repair}
    , m_host_key_store  {c_host_key_directory}
    , m_read_message_store{c_read_message_path}
    , m_rejoin_store    {c_rejoin_directory}
    , m_unit_order_store{c_unit_order_path}
    , m_connection_store{c_connection_path, settings_repair}
    , m_recording_directory{c_recording_path}
    , m_sound_player    {sound_device}
    , m_map_presenter   {map_window, m_control, tile_renderer, m_sound_player}
    , m_game_window     {imgui_renderer, imgui_windows, *this, menu_window, tile_renderer}
    , m_host_window     {imgui_renderer, imgui_windows, *this, map_editor, menu_window, tile_renderer, tiles}
    , m_join_window     {imgui_renderer, imgui_windows, *this, menu_window, tile_renderer}
    , m_replay_window   {imgui_renderer, imgui_windows, m_replay_control, tile_renderer}
    , m_replays_window  {imgui_renderer, imgui_windows, *this, menu_window}
    , m_reports_window  {imgui_renderer, imgui_windows, *this, m_control, map_window}
    , m_messages_window {imgui_renderer, imgui_windows, m_control}
    , m_units_window    {imgui_renderer, imgui_windows, m_control, tile_renderer}
    , m_cities_window   {imgui_renderer, imgui_windows, m_control, tile_renderer}
    , m_selection_window{imgui_renderer, imgui_windows, m_control, menu_window, tile_renderer, m_map_presenter.get_fuel_range()}
    , m_hex_info_window {imgui_renderer, imgui_windows, map_window, m_map_presenter}
{
    if (get_ui_mode() == Ui_mode::touch) {
        m_touch_panel = std::make_unique<Touch_panel>(imgui_renderer, imgui_windows, *this, m_game_window, m_map_window, m_reports_window, m_selection_window, touch_ui);
        m_touch_menu  = std::make_unique<Touch_menu> (imgui_renderer, imgui_windows, touch_ui, menu_window);
        m_touch_lists = std::make_unique<Touch_lists>(imgui_renderer, imgui_windows, *this, touch_ui);
        m_touch_end_turn = std::make_unique<Touch_end_turn>(imgui_renderer, imgui_windows, *m_touch_panel, touch_ui);
    }
    m_control       .set_first_view_handler([this]() -> void { restore_orders(); });
    m_control       .set_orders_handler([this]() -> void { save_orders(); });
    m_control       .set_read_handler  ([this](const int number) -> void { on_messages_read(number); });
    m_control       .set_change_handler([this](const Control_change change) -> void { on_control_change(change); });
    m_recap         .set_change_handler([this](const Control_change change) -> void { on_change(change); });
    m_replay_control.set_change_handler([this](const Control_change change) -> void { on_change(change); });
    m_control       .set_step_handler(
        [this](const View_step& step, const Step_kind kind) -> void {
            if (!m_recap.is_open()) {
                m_map_presenter.add_step(step, kind);
            }
        }
    );
    m_recap         .set_step_handler([this](const View_step& step, const Step_kind kind) -> void { m_map_presenter.add_step(step, kind); });
    m_recap         .set_place_handler(
        [this](const Tile_coordinate location) -> Scroll_result {
            const Tile_coordinate before = m_map_window.get_center_tile();
            m_map_window.show_tile(location);
            return (m_map_window.get_center_tile() == before) ? Scroll_result::was_in_view : Scroll_result::scrolled;
        }
    );
    m_control.set_path_mode(Path_mode::avoid_terrain_damage); // the move-to orders of the player take safe ways, as those of agents
    m_replay_control.set_step_handler([this](const View_step& step, const Step_kind kind) -> void { m_map_presenter.add_step(step, kind); });
    apply_view_settings();
    m_map_window.set_click_handler(
        [this](const Tile_coordinate position, const erhe::window::Mouse_button button) -> void {
            if (!m_is_playing) {
                return;
            }
            if (m_control.is_aiming_demolition() && (m_source == &m_control) && !m_recap.is_open()) {
                m_map_presenter.get_animation().finish();
                m_control.demolish_at(position); // rule R25: either button names the hex
                return;
            }
            if (button == erhe::window::Mouse_button_left) {
                select_hex_of_player(position);
            } else if (m_recap.is_open()) {
                show_now(); // an order is for the units as they are now
            } else if (m_source == &m_control) {
                finish_others();
                if (m_control.is_shift_demolition()) {
                    m_control.demolish_with_selected(position); // rule R25
                } else if (m_control.get_fire_aim() == Fire_aim::any_hex) {
                    m_control.fire_selected(position);
                } else {
                    order_selected(position);
                }
            }
        }
    );

    m_map_window.set_tap_handler([this](const Tile_coordinate position, const int tap_count) -> Tap_use { return tap_hex(position, tap_count); });
    touch_ui.set_page_handler([this]() -> void { cancel_waiting_order(); });
    m_map_window.set_hover_handler(
        [this](const std::optional<Tile_coordinate> position) -> void { m_control.set_pointed_hex(is_commanding() ? position : std::nullopt); }
    );
    m_map_window.set_shift_handler(
        [this](const Shift_key shift_key) -> void {
            m_control.set_fire_aim((shift_key == Shift_key::pressed) ? Fire_aim::any_hex : Fire_aim::enemies_in_sight);
        }
    );

    using namespace erhe::window;
    const auto add_move = [this](const std::string_view name, const std::initializer_list<Keycode> keys, const direction_t direction) -> void {
        add_key(Key_use::move, name, std::span<const Keycode>{keys.begin(), keys.size()}, [this, direction]() -> void { move_selected(direction); });
    };
    // Three blocks of keys, each laid out as the hexes around the unit. The letters are for keyboards without the others.
    add_move("Game.move_unit_n",  {Key_i, Key_home,      Key_kp_8},           direction_north);
    add_move("Game.move_unit_ne", {Key_o, Key_page_up,   Key_kp_9},           direction_north_east);
    add_move("Game.move_unit_se", {Key_l, Key_page_down, Key_kp_6, Key_kp_3}, direction_south_east);
    add_move("Game.move_unit_s",  {Key_k, Key_end,       Key_kp_5, Key_kp_2}, direction_south);
    add_move("Game.move_unit_sw", {Key_j, Key_delete,    Key_kp_4, Key_kp_1}, direction_south_west);
    add_move("Game.move_unit_nw", {Key_u, Key_insert,    Key_kp_7},           direction_north_west);
    add_key(Key_use::other, "Game.select_previous_unit", std::array{Key_left},  [this]() -> void { m_control.select_next(Search_direction::previous); });
    add_key(Key_use::other, "Game.select_next_unit",     std::array{Key_right}, [this]() -> void { m_control.select_next(Search_direction::next); });
    add_key(Key_use::other, "Game.skip_unit",            std::array{Key_space}, [this]() -> void { m_control.skip_selected(); });
    add_key(Key_use::other, "Game.sentry",               std::array{Key_f},     [this]() -> void { m_control.toggle_sentry_selected(); });
    add_key(Key_use::other, "Game.toggle_mode",          std::array{Key_h},     [this]() -> void { m_control.toggle_mode_selected(); });
    add_key(Key_use::other, "Game.build_plain",          std::array{Key_p},     [this]() -> void { m_control.build_with_selected(Building::plain); });
    add_key(Key_use::other, "Game.build_road",           std::array{Key_r},     [this]() -> void { m_control.build_with_selected(Building::road); });
    add_key(Key_use::other, "Game.build_field",          std::array{Key_c},     [this]() -> void { m_control.build_with_selected(Building::field); });
    add_key(Key_use::other, "Game.build_fortress",       std::array{Key_t},     [this]() -> void { m_control.build_with_selected(Building::fortress); });
    add_key(Key_use::other, "Game.build_bridge",         std::array{Key_b},     [this]() -> void { m_control.build_with_selected(Building::bridge); });
    add_key(Key_use::other, "Game.demolish",             std::array{Key_m},     [this]() -> void { m_control.begin_demolition_selected(); });
    add_key(Key_use::other, "Game.cancel_demolition",    std::array{Key_escape}, [this]() -> void { m_control.cancel_aim(); });
    add_key(Key_use::other, "Game.cancel_orders",        std::array{Key_x},     [this]() -> void { m_control.cancel_selected_orders(); });
}

Game::~Game() noexcept
{
    m_definitions_handler = {}; // its owner is gone
    leave();
    if (m_session) {
        m_session->poll(0); // sends what is queued
    }
}

void Game::select_hex_of_player(const Tile_coordinate position)
{
    m_map_presenter.get_animation().finish();
    m_source->select_hex(position);
}

void Game::finish_others()
{
    const Unit* const unit = m_control.get_selected_unit();
    m_map_presenter.get_animation().finish((unit != nullptr) ? unit->id : no_unit_id);
}

void Game::run_order(const Key_use use, const std::function<void()>& action)
{
    if (!is_commanding()) {
        show_now();
        return;
    }
    if (use == Key_use::move) {
        finish_others();
    } else {
        m_map_presenter.get_animation().finish();
    }
    action();
}

// Only a hex that an order waits for is no selection; an attack waits for the second tap on its button
auto Game::tap_hex(const Tile_coordinate position, const int tap_count) -> Tap_use
{
    if (!m_is_playing) {
        return Tap_use::none;
    }
    const Order_aim& aim = m_control.get_aim();
    if (aim.mode == Order_mode::load) {
        m_control.cancel_aim();
    }
    if (is_commanding() && m_control.is_aiming_demolition()) { // by the key, without a second tap
        m_touch_ui.vibrate();
        m_map_presenter.get_animation().finish();
        m_control.demolish_at(position);
        return Tap_use::taken;
    }
    if (is_commanding() && (aim.mode != Order_mode::none) && (aim.mode != Order_mode::attack)) {
        m_touch_ui.vibrate();
        m_map_presenter.get_animation().finish();
        const Order_preview* const preview = m_control.get_preview();
        if ((aim.target == position) && (preview != nullptr) && preview->is_possible) {
            give_aimed_order();
        } else {
            m_control.aim_at(position);
        }
        return Tap_use::taken;
    }
    if (tap_count > 1) {
        return Tap_use::none;
    }
    select_hex_of_player(position);
    if (m_touch_panel) {
        m_touch_panel->show_selection();
    }
    return Tap_use::taken;
}

void Game::give_aimed_order()
{
    if (!m_control.can_command()) {
        return; // a command is on its way: the aim stays
    }
    const Order_aim       aim    = m_control.get_aim();
    const Tile_coordinate target = aim.target.value();
    m_control.cancel_aim(); // also when a question comes first
    switch (aim.mode) {
        case Order_mode::attack:
        case Order_mode::unload:   order_selected(target); break;
        case Order_mode::go_to:    order_selected(target, Order_mode::go_to); break;
        case Order_mode::fire:     m_control.fire_selected(target); break;
        case Order_mode::demolish: m_control.demolish_with_selected(target); break;
        case Order_mode::load: // has no target
        case Order_mode::none:     break;
    }
}

void Game::center_map(const Tile_coordinate position)
{
    m_map_window.scroll_to(position);
}

void Game::on_gestures(const std::span<const erhe::window::Gesture> gestures, const float scale)
{
    using erhe::window::Gesture_type;
    using erhe::window::Gesture_phase;
    for (std::size_t i = 0; i < gestures.size(); ++i) {
        const erhe::window::Gesture& gesture = gestures[i];
        if (m_touch_panel && (gesture.type == Gesture_type::drag)) {
            // The recognizer ends a drag just before starting a pinch in the same batch.
            const bool pinch = (gesture.phase == Gesture_phase::end) && ((i + 1) < gestures.size()) && (gestures[i + 1].type == Gesture_type::pinch);
            if (m_touch_panel->on_drag(pinch ? Gesture_phase::cancel : gesture.phase, gesture.total / scale)) {
                continue;
            }
        }
        m_map_window.on_gesture(gesture);
    }
}

void Game::tap_direction(const direction_t direction)
{
    run_order(
        Key_use::move,
        [this, direction]() -> void {
            const Direction_state state     = m_control.find_direction_state(direction);
            const Order_aim&      aim       = m_control.get_aim();
            const bool            is_second = (aim.mode == Order_mode::attack) && (aim.target == state.position);
            if (state.use == Direction_use::attack) {
                if (is_second) {
                    give_aimed_order();
                } else {
                    m_control.aim_attack(state.position);
                }
                return;
            }
            m_control.cancel_aim();
            switch (state.use) {
                case Direction_use::load:    m_control.load(state.carrier, m_control.get_selected_unit()->id); break;
                case Direction_use::blocked: m_control.show_message(state.reason); break;
                default:                     order_selected(state.position); break;
            }
        }
    );
}

void Game::tap_order_mode(const Order_mode mode)
{
    run_order(
        Key_use::other,
        [this, mode]() -> void {
            if (m_control.get_aim().mode == mode) {
                m_control.cancel_aim();
            } else {
                m_control.arm_order(mode);
            }
        }
    );
}

void Game::order_by_player(const std::function<void()>& action)
{
    run_order(
        Key_use::other,
        [this, &action]() -> void {
            m_control.cancel_aim();
            action();
        }
    );
}

void Game::add_key(const Key_use use, const std::string_view name, const std::span<const erhe::window::Keycode> keys, std::function<void()> action)
{
    Game_key_command* const command = m_key_commands.emplace_back(
        std::make_unique<Game_key_command>(
            m_commands,
            name,
            [this, use, action = std::move(action)]() -> void { run_order(use, action); }
        )
    ).get();
    m_commands.register_command(command);
    for (const erhe::window::Keycode key : keys) {
        m_commands.bind_command_to_key(command, key, erhe::commands::Button_trigger::Any);
    }
}

void Game::update(const double time_s)
{
    update_recap_pace(time_s - m_time_s);
    m_time_s = time_s;
    m_map_presenter.set_time(m_held_time_s.value_or(time_s - m_time_behind_s));
    if (m_request.has_value()) {
        const Session_request request = std::move(m_request.value());
        m_request.reset();
        m_resume_rejoin.stop();
        std::visit([this](const auto& concrete_request) -> void { carry_out(concrete_request); }, request);
        update_background_hosting();
        report_change();
    }
    if (m_session) {
        m_session->poll(0); // calls on_change()
        poll_bots();
    }
    update_lan_search();
    rejoin_after_resume(); // before a frame shows the loss
    m_replay_control.update(time_s); // calls on_change()
    update_recap();
    if (m_is_playing) {
        m_map_presenter.update_sprites();
    }
}

auto Game::has_others_to_host() const -> bool
{
    if ((m_host_session == nullptr) || (m_host_session->get_session_state() == Session_state::closed)) {
        return false;
    }
    if (m_host_session->get_session_state() == Session_state::lobby) {
        return true;
    }
    const Lobby_state& lobby       = m_host_session->get_lobby();
    const int          other_count = static_cast<int>(lobby.player_names.size()) - ((lobby.host_role == Host_role::observer) ? 0 : 1);
    return other_count > static_cast<int>(m_bots.size());
}

void Game::update_background_hosting()
{
    const Background_hosting hosting = has_others_to_host() ? Background_hosting::on : Background_hosting::off;
    if (hosting != m_background_hosting) {
        m_background_hosting = hosting;
        set_background_hosting(hosting);
    }
    // A lobby that requires an invitation is not shown to those without one
    const bool is_open_lobby = (m_host_session != nullptr) && (m_host_session->get_session_state() == Session_state::lobby) && !m_host_session->get_key().has_value();
    if (!is_open_lobby) {
        m_lan_beacon.close();
    } else if (!m_lan_beacon.is_open()) {
        m_lan_beacon.open(m_listen_address, m_search_port);
    }
}

void Game::update_lan_search()
{
    if (m_host_session != nullptr) {
        m_lan_beacon.poll(*m_host_session, m_host_port);
    }
    const bool is_wanted = m_join_window.is_window_visible() && (!m_session || (m_session->get_session_state() == Session_state::closed));
    if (is_wanted && !m_lan_search.is_active() && (m_search_port != 0)) {
        m_lan_search.start(m_listen_address, m_search_port);
    } else if (!is_wanted && m_lan_search.is_active()) {
        m_lan_search.stop();
    }
    if (m_lan_search.poll(m_clock)) {
        report_change();
    }
}

auto Game::get_lan_search() const -> const Lan_search&
{
    return m_lan_search;
}

auto Game::get_background_hosting() const -> Background_hosting
{
    return m_background_hosting;
}

void Game::suspend()
{
    m_is_suspended = true;
    m_sound_player.suspend();
    save_view_settings(); // a slider that is held has not stored them yet, and the system can end the program from now on
}

void Game::resume()
{
    m_is_suspended        = false;
    m_bot_rejoin_failures = 0;
    m_sound_player.resume();
    m_resume_rejoin.on_resume();
    if (is_lost()) {
        m_resume_rejoin.on_lost();
    }
    report_change();
}

void Game::add_standstill(const Program_clock::Duration duration)
{
    if (m_host_session != nullptr) {
        m_host_session->add_standstill(duration);
    }
}

auto Game::is_lost() const -> bool
{
    if (get_rejoin_ticket() == nullptr) {
        return false;
    }
    const Session_end end = m_client_session->get_end();
    return (end == Session_end::connection_lost) || (end == Session_end::closed_by_host) || (end == Session_end::connect_failed);
}

void Game::rejoin_after_resume()
{
    if (m_resume_rejoin.take_due() && is_lost()) {
        log_new_game->info("Rejoining after the program was in the background");
        carry_out(Rejoin_request{.ticket = *get_rejoin_ticket()});
        report_change();
    }
}

void Game::set_change_handler(std::function<void()> handler)
{
    m_change_handler = std::move(handler);
}

void Game::set_play_handler(std::function<void()> handler)
{
    m_play_handler = std::move(handler);
}

void Game::report_change()
{
    if (m_change_handler) {
        m_change_handler();
    }
}

auto Game::get_time_to_change() const -> std::optional<double>
{
    if (m_recap.is_playing() || m_replay_control.is_playing()) {
        return 0.0;
    }
    return m_is_playing ? m_map_presenter.get_time_to_change() : std::nullopt;
}

auto Game::needs_updates() const -> bool
{
    return (m_session && (m_session->get_session_state() != Session_state::closed)) || m_replay_control.is_open() || m_request.has_value() || m_lan_search.is_active();
}

void Game::update_definitions()
{
    const Session_state          state = m_session ? m_session->get_session_state() : Session_state::closed;
    std::shared_ptr<const Tiles> definitions;
    if (m_replay_control.is_open()) {
        definitions = m_replay_control.get_tiles();
    } else if ((state == Session_state::lobby) || (state == Session_state::playing)) {
        definitions = m_session->get_tiles();
    } else if (m_control.get_view() != nullptr) {
        definitions = m_control.get_tiles(); // the last view of a lost game is still shown
    }
    if (definitions == m_definitions) {
        return;
    }
    m_definitions         = std::move(definitions);
    m_has_own_definitions = m_definitions && (get_definition_hash(*m_definitions) != get_definition_hash(m_program_tiles));
    if (m_definitions_handler) {
        m_definitions_handler();
    }
}

auto Game::get_definitions() const -> const std::shared_ptr<const Tiles>&
{
    return m_definitions;
}

auto Game::has_own_definitions() const -> bool
{
    return m_has_own_definitions;
}

// None when no game can be played with what the editors made: then a game that comes from elsewhere still has its own
auto Game::get_program_definitions() const -> std::shared_ptr<const Tiles>
{
    std::string                  error;
    std::shared_ptr<const Tiles> tiles = copy_for_game(m_program_tiles, error);
    return tiles ? tiles : std::make_shared<const Tiles>(Definitions{});
}

void Game::set_definitions_handler(std::function<void()> handler)
{
    m_definitions_handler = std::move(handler);
}

auto Game::is_commanding() const -> bool
{
    return m_is_playing && (m_source == &m_control);
}

auto Game::is_reviewing() const -> bool
{
    return m_is_reviewing;
}

auto Game::get_reviewed_path() const -> const std::filesystem::path&
{
    return m_reviewed_path;
}

auto Game::get_recording_directory() const -> const std::filesystem::path&
{
    return m_recording_directory;
}

void Game::request_open_recording(const std::filesystem::path& path)
{
    m_request = Open_recording_request{.path = path};
}

auto Game::is_observer() const -> bool
{
    return (m_host_session != nullptr) && (m_host_session->get_lobby().host_role == Host_role::observer);
}

void Game::poll_bots()
{
    if (m_bots.empty()) {
        return;
    }
    const bool is_playing    = m_session->get_session_state() == Session_state::playing;
    const bool is_bot_only   = !has_others_to_host(); // before a bot is erased
    bool       is_bot_gone   = false;
    bool       are_all_there = true;
    std::erase_if(
        m_bots,
        [this, is_playing, &is_bot_gone, &are_all_there](const std::unique_ptr<Bot_player>& bot) -> bool {
            bot->poll(0);
            const Client_session& client = bot->get_session();
            are_all_there = are_all_there && (client.get_session_state() == Session_state::playing);
            if (client.get_session_state() != Session_state::closed) {
                return false;
            }
            // A process that stood still for too long loses the connection to itself, at either end of it
            const std::string token = client.get_token();
            const bool is_lost =
                (client.get_end() == Session_end::connection_lost) || (client.get_end() == Session_end::closed_by_host) ||
                ((client.get_end() == Session_end::connect_failed) && !token.empty()); // Android blocks the network of a program in the background
            if ((client.get_end() == Session_end::connect_failed) && !m_is_suspended) {
                ++m_bot_rejoin_failures;
            }
            const bool can_return = is_lost && is_playing;
            const bool is_erased  = !can_return || !bot->rejoin(get_own_host_address(m_listen_address), m_host_port, token, m_host_session->get_key());
            is_bot_gone = is_bot_gone || (is_erased && is_playing);
            return is_erased;
        }
    );

    constexpr int max_rejoin_failures = 3;
    if (is_playing && are_all_there && !is_bot_gone) {
        m_bot_rejoin_failures   = 0;
        m_has_restarted_for_bot = false;
    } else if ((is_bot_gone || (m_bot_rejoin_failures >= max_rejoin_failures)) && is_bot_only && !m_is_suspended && !m_has_restarted_for_bot) {
        restart_for_bot();
    }
}

void Game::restart_for_bot()
{
    const std::filesystem::path& path = m_host_session->get_recording_path();
    if (path.empty()) {
        return;
    }
    log_new_game->warn("A bot cannot come back: the game is left and continued from its recording");
    m_has_restarted_for_bot = true;
    m_bot_rejoin_failures   = 0;
    request_continue(path, m_host_port, std::nullopt, std::nullopt, Start_policy::when_complete);
}

auto Game::can_add_bot() const -> bool
{
    if ((m_host_session == nullptr) || (m_host_session->get_session_state() != Session_state::lobby) || m_host_session->is_continued()) {
        return false;
    }
    const std::ptrdiff_t joining_count = std::count_if(
        m_bots.begin(),
        m_bots.end(),
        [](const std::unique_ptr<Bot_player>& bot) -> bool { return bot->get_session().get_session_state() == Session_state::connecting; }
    );
    const Lobby_state& lobby = m_host_session->get_lobby();
    return (joining_count == 0) && (static_cast<int>(lobby.player_names.size()) < lobby.max_player_count);
}

void Game::set_session(std::unique_ptr<Session> session)
{
    leave();
    m_host_session   = nullptr;
    m_client_session = nullptr;
    m_session        = std::move(session);
    m_session->set_change_handler([this]() -> void { report_change(); });
    m_session->set_message_handler([this](const Player_message& message) -> void { on_message(message); });
    m_read_mark = 0;
    m_saved_orders = Saved_game_orders{};
    m_next_join.reset();
    m_ticket.reset();
}

auto Game::is_game_going_on() const -> bool
{
    const Lobby_state& lobby           = m_session->get_lobby();
    const bool         is_after_rejoin = lobby.max_player_count == 0; // it has no lobby
    return is_after_rejoin || (lobby.turn > 0);
}

void Game::restore_orders()
{
    if (!is_game_going_on()) {
        return;
    }
    const Player_view& view = *m_control.get_view();
    m_unit_order_store.load();
    const Saved_game_orders* const game = m_unit_order_store.find(get_players_hash(m_session->get_lobby().player_names, view.player), m_control.get_known_state(), view.player);
    if (game != nullptr) {
        m_saved_orders = *game;
        m_control.restore_orders(m_saved_orders.orders, (m_saved_orders.turn == view.turn) ? Skip_rule::restore : Skip_rule::drop);
    }
}

void Game::save_orders()
{
    const Player_view& view    = *m_control.get_view();
    const bool         is_over = (view.winner != no_player) || view.players[static_cast<std::size_t>(view.player)].eliminated;
    m_control.save_orders(m_new_orders.orders);
    if (is_over) {
        m_new_orders.orders.clear();
    }
    const bool has_skips = std::any_of(m_new_orders.orders.begin(), m_new_orders.orders.end(), [](const Saved_order& order) -> bool { return order.is_skipped; });
    if ((m_new_orders.orders == m_saved_orders.orders) && (!has_skips || (m_saved_orders.turn == view.turn))) {
        return;
    }
    m_new_orders.id      = m_saved_orders.id;
    m_new_orders.players = get_players_hash(m_session->get_lobby().player_names, view.player);
    m_new_orders.turn    = view.turn;
    m_new_orders.id      = m_unit_order_store.save(m_new_orders);
    m_saved_orders       = m_new_orders;
}

void Game::on_message(const Player_message& message)
{
    const Lobby_state& lobby = m_session->get_lobby();
    if (is_game_going_on() && m_read_message_store.has(get_read_mark(lobby.player_names, m_session->get_player(), message))) {
        m_control.mark_messages_read(message.number);
    }
}

void Game::on_messages_read(const int number)
{
    for (const Player_message& message : m_session->get_messages()) {
        if (message.number == number) {
            const uint64_t mark = get_read_mark(m_session->get_lobby().player_names, m_session->get_player(), message);
            m_read_message_store.replace(m_read_mark, mark);
            m_read_mark = mark;
        }
    }
}

void Game::request_host(const Host_settings& settings)
{
    m_request = Host_request{.settings = settings};
}

void Game::request_join(const std::string& address, const int port, const std::string& player_name, const std::optional<erhe::net::Shared_key>& key)
{
    m_request = Join_request{.address = address, .port = port, .player_name = player_name, .key = key};
}

void Game::request_rejoin(const Rejoin_ticket& ticket)
{
    m_request = Rejoin_request{.ticket = ticket};
}

void Game::request_leave()
{
    m_request = Leave_request{};
}

auto Game::get_bot_count() const -> std::size_t
{
    return m_bots.size();
}

void Game::request_remove_bot(const std::string& name)
{
    m_request = Remove_bot_request{.name = name};
}

auto Game::can_remove_bot(const std::string& name) const -> bool
{
    return
        (m_host_session != nullptr) && (m_host_session->get_session_state() == Session_state::lobby) && !m_host_session->is_continued() &&
        std::any_of(m_bots.begin(), m_bots.end(), [&name](const std::unique_ptr<Bot_player>& bot) -> bool { return bot->get_session().get_player_name() == name; });
}

void Game::request_add_bot(const std::optional<Bot_style> style)
{
    m_request = Add_bot_request{.style = style};
}

void Game::request_continue(
    const std::filesystem::path& path,
    const std::optional<int>     port,
    const std::optional<int>     turn_limit_seconds,
    const std::optional<Host_access> access,
    const Start_policy           start_policy
)
{
    m_request = Continue_request{.path = path, .port = port, .turn_limit_seconds = turn_limit_seconds, .access = access, .start_policy = start_policy};
}

auto Game::get_host_port() const -> int
{
    return m_host_port;
}

auto Game::get_listen_address() const -> const std::string&
{
    return m_listen_address;
}

void Game::on_hosted_game_started()
{
    update_background_hosting();
    if (m_host_session->get_key().has_value() && !m_host_session->get_recording_path().empty()) {
        m_host_key_store.save(m_host_session->get_recording_path(), m_host_session->get_key().value());
    }
    if (is_observer()) {
        m_request = Observe_request{};
    }
}

auto Game::has_request() const -> bool
{
    return m_request.has_value();
}

void Game::carry_out(const Host_request& request)
{
    std::string                  definition_error;
    std::shared_ptr<const Tiles> tiles = copy_for_game(m_program_tiles, definition_error);
    if (!tiles) {
        m_host_window.on_definitions_refused(definition_error);
        return;
    }
    m_start_policy = Start_policy::by_hand;
    if (is_valid_player_name(request.settings.player_name)) { // an observer needs none
        m_connection_store.remember_host(request.settings.player_name, request.settings.port, request.settings.access, request.settings.reach, request.settings.public_address);
    }
    m_host_window.on_lobby_opened(open_host(std::move(tiles), request.settings));
}

auto Game::open_host(std::shared_ptr<const Tiles> tiles, Host_settings settings) -> Host_result
{
    settings.naming = m_player_naming;
    if (m_player_naming == Player_naming::by_color) {
        settings.player_name = get_color_name(0); // a new game; a continued one has the names of its recording
    }
    std::optional<Public_address> public_address;
    if (settings.reach == Host_reach::forwarded_by_hand) {
        public_address = parse_public_address(settings.public_address);
        if (!public_address.has_value()) {
            return Host_result::bad_public_address;
        }
    }
    if (m_listen_address.empty()) { // Windows would take it for every address of the computer
        log_new_game->error("ERHE_POWER_DELUXE_LISTEN_ADDRESS is empty: the lobby is not opened");
        return Host_result::listen_failed;
    }
    std::unique_ptr<Host_session> session = std::make_unique<Host_session>(std::move(tiles), m_clock);
    Host_session* const           host    = session.get();
    settings.recording_directory = m_recording_directory;
    settings.address = m_listen_address; // one that cannot be used fails the listen
    settings.access = get_required_access(settings.reach, settings.access);
    set_session(std::move(session));
    m_host_session = host;
    m_session->set_lobby_handler(
        [this](const Lobby_state& lobby) -> void {
            update_definitions();
            m_host_window.on_lobby_changed();
            const bool is_complete = std::find(lobby.seat_states.begin(), lobby.seat_states.end(), Seat_state::open) == lobby.seat_states.end();
            if ((m_start_policy == Start_policy::when_complete) && is_complete) {
                m_request = Start_request{};
            }
        }
    );
    host->set_recording_handler([this]() -> void { m_replay_control.on_recording_grew(); });
    m_control.set_session(m_session.get());
    m_host_port = settings.port;
    m_public_address = std::move(public_address);
    m_bot_count = 0;
    const Host_result result = host->open(settings);
    if ((result == Host_result::ok) && (settings.reach == Host_reach::opened_by_router)) {
        open_to_internet();
    }
    return result;
}

void Game::open_to_internet()
{
    if ((m_host_session != nullptr) && !m_public_address.has_value()) {
        m_internet_port.open(*m_host_session, m_host_port);
    }
}

auto Game::get_public_address() const -> const std::optional<Public_address>&
{
    return m_public_address;
}

auto Game::get_internet_status() const -> erhe::net::Port_mapping_status
{
    return m_internet_port.get_status();
}

void Game::carry_out(const Continue_request& request)
{
    m_replays_window.set_message({});
    const std::string                           file_name = request.path.filename().string();
    std::string                                 error;
    const std::shared_ptr<const Tiles>          tiles     = get_program_definitions();
    const std::shared_ptr<const Continued_game> game      = load_continued_game(tiles, request.path, error);
    if (!game) {
        m_replays_window.set_message(fmt::format("{}: {}", file_name, error)); // a game that runs goes on
        return;
    }
    Host_settings settings;
    settings.port           = request.port.value_or(m_connection_store.get_settings().host_port.value_or(default_port));
    settings.turn_limit     = std::chrono::seconds{request.turn_limit_seconds.value_or(static_cast<int>(settings.turn_limit.count()))};
    settings.continued_game = game;
    settings.key            = m_host_key_store.find(request.path);
    const Host_access default_access =
        settings.key.has_value()                               ? Host_access::by_invitation : // the players have it already
        (request.start_policy == Start_policy::when_complete) ? Host_access::open :
        m_connection_store.get_settings().host_access.value_or(Host_access::open);
    settings.access = request.access.value_or(default_access);
    const Connection_settings& stored = m_connection_store.get_settings();
    if ((settings.access == Host_access::by_invitation) && (stored.host_reach == Host_reach::forwarded_by_hand) && stored.public_address.has_value()) {
        settings.reach          = Host_reach::forwarded_by_hand; // opens nothing; the router has its rule already
        settings.public_address = stored.public_address.value();
    }
    m_start_policy = request.start_policy;
    const Host_result result = open_host(tiles, settings);
    if (result != Host_result::ok) {
        leave();
        m_replays_window.set_message(fmt::format("{}: {} (port {})", file_name, c_str(result), settings.port));
        return;
    }
    m_replays_window.hide_window();
    m_host_window.on_continue_opened(file_name);
    const Lobby_state lobby = m_host_session->get_lobby();
    for (std::size_t player = 0; player < lobby.player_names.size(); ++player) {
        if ((lobby.player_kinds[player] == Seat_kind::bot) && (lobby.seat_states[player] == Seat_state::open)) {
            // A recording from before there were styles has none: then that of the seed, as at the start of the game
            const Recorded_player&         recorded = game->recording.header.players[player];
            const std::optional<Bot_style> style    = parse_bot_style(recorded.style);
            const uint64_t                 seed     = take_bot_seed(game->recording.header.parameters.seed);
            add_bot(recorded.name, seed, style.value_or(get_bot_style(seed)), style.has_value() ? recorded.style_display : Style_display::by_seed);
        }
    }
}

void Game::carry_out(const Start_request&)
{
    if ((m_host_session == nullptr) || (m_host_session->get_session_state() != Session_state::lobby)) {
        return;
    }
    const Host_result result = m_host_session->start_game(); // a player can have left since
    if (result == Host_result::ok) {
        on_hosted_game_started();
    }
}

void Game::carry_out(const Join_request& request)
{
    Client_session& client = make_client_session(get_program_definitions());
    m_connection_store.remember_join(request.player_name, request.address, request.port);
    m_ticket = Rejoin_ticket{.address = request.address, .port = request.port, .player_name = request.player_name, .token = {}, .key = request.key}; // the host gives the token
    m_rejoin_store.load();
    const std::span<const Rejoin_ticket> tickets = m_rejoin_store.get_tickets();
    const auto stored = std::find_if(
        tickets.begin(), tickets.end(),
        [&request](const Rejoin_ticket& ticket) -> bool {
            // With another key it is the ticket of another game
            return (ticket.address == request.address) && (ticket.port == request.port) && (ticket.player_name == request.player_name) && (ticket.key == request.key);
        }
    );
    if ((request.ticket_use == Ticket_use::first) && (stored != tickets.end())) {
        m_ticket = *stored;
        m_next_join = request;
        m_next_join.value().ticket_use = Ticket_use::none;
        static_cast<void>(client.rejoin(request.address, request.port, stored->token, request.key));
        return;
    }
    static_cast<void>(client.connect(request.address, request.port, request.player_name, Seat_kind::human, request.key)); // the session has the reason when it fails
}

void Game::carry_out(const Rejoin_request& request)
{
    const Rejoin_ticket& ticket = request.ticket;
    Client_session&      client = make_client_session(get_program_definitions());
    m_ticket = ticket;
    m_join_window.set_ticket(ticket);
    m_join_window.show_window();
    static_cast<void>(client.rejoin(ticket.address, ticket.port, ticket.token, ticket.key)); // the session has the reason when it fails
}

void Game::carry_out(const Take_seat_request& request)
{
    const Rejoin_ticket& ticket = request.ticket;
    Client_session&      client = make_client_session(get_program_definitions());
    m_ticket = ticket;
    m_ticket.value().token.clear(); // the host gives a new one
    static_cast<void>(client.connect(ticket.address, ticket.port, ticket.player_name, Seat_kind::human, ticket.key));
}

void Game::carry_out(const Leave_request&)
{
    leave();
}

void Game::carry_out(const Add_bot_request& request)
{
    if (!can_add_bot()) {
        return;
    }
    const std::vector<std::string>& names = m_host_session->get_lobby().player_names;
    std::string                     name;
    for (int number = 1; name.empty() || (std::find(names.begin(), names.end(), name) != names.end()); ++number) {
        name = fmt::format("Bot {}", number);
    }
    const uint64_t seed = take_bot_seed(m_host_window.get_parameters().seed);
    add_bot(name, seed, request.style.value_or(get_bot_style(seed)), request.style.has_value() ? Style_display::shown : Style_display::by_seed);
}

void Game::carry_out(const Remove_bot_request& request)
{
    if (can_remove_bot(request.name)) {
        std::erase_if(m_bots, [&request](const std::unique_ptr<Bot_player>& bot) -> bool { return bot->get_session().get_player_name() == request.name; });
    }
}

auto Game::take_bot_seed(const uint64_t game_seed) -> uint64_t
{
    return game_seed + static_cast<uint64_t>(++m_bot_count);
}

void Game::add_bot(const std::string& name, const uint64_t seed, const Bot_style style, const Style_display display)
{
    std::unique_ptr<Bot_player> bot = std::make_unique<Bot_player>(m_host_session->get_tiles(), m_clock, seed, style, display);
    log_new_game->info("{} plays the style {}", name, (display == Style_display::by_seed) ? c_style_by_seed : c_str(style));
    if (bot->connect(get_own_host_address(m_listen_address), m_host_port, name, m_host_session->get_key())) {
        m_bots.push_back(std::move(bot));
    }
}

void Game::carry_out(const Observe_request&)
{
    m_host_window.hide_window();
    m_game_window.start();
    const std::shared_ptr<const Game_recording> recording = m_host_session->get_live_recording();
    if (!recording) {
        return; // a human plays; the game window tells it
    }
    show_source(m_replay_control, nullptr);
    m_replay_control.open(m_host_session->get_tiles(), recording); // calls on_change()
    if (m_host_session->is_continued()) {
        m_replay_control.go_live(); // what happened before was seen already
    } else {
        m_replay_control.play();
    }
}

void Game::carry_out(const Open_recording_request& request)
{
    m_replays_window.set_message({});
    const Recording_result result = read_recording_file(get_program_definitions(), request.path);
    if (result.recording_status != Recording_status::ok) {
        m_replays_window.set_message(fmt::format("{}: {}", request.path.filename().string(), result.message)); // a game that runs goes on
        return;
    }
    leave();
    m_is_reviewing  = true;
    m_reviewed_path = request.path;
    m_game_window.start();
    show_source(m_replay_control, nullptr);
    m_replay_control.open(result.tiles, result.recording, Replay_source::file); // calls on_change()
    if (!m_replay_control.is_open()) {
        const std::string reason = m_replay_control.get_error();
        leave();
        m_replays_window.set_message(fmt::format("{}: {}", request.path.filename().string(), reason));
        return;
    }
    m_replays_window.hide_window();
}

void Game::show_source(Map_view_source& source, Player_control* const control)
{
    m_source = &source;
    m_map_presenter   .set_source(source, control);
    m_reports_window  .set_source(source);
    m_units_window    .set_source(source, control);
    m_cities_window   .set_source(source, control);
    m_selection_window.set_source(source, control);
}

auto Game::make_client_session(std::shared_ptr<const Tiles> tiles) -> Client_session&
{
    std::unique_ptr<Client_session> session = std::make_unique<Client_session>(std::move(tiles), m_clock);
    Client_session* const           client  = session.get();
    set_session(std::move(session));
    m_client_session = client;
    client->set_player_naming(m_player_naming);
    m_client_session->set_lobby_handler([this](const Lobby_state&) -> void { update_definitions(); });
    m_client_session->set_start_handler([this]() -> void { save_ticket(); m_resume_rejoin.on_start(); });
    m_client_session->set_end_handler(
        [this](const Session_end end) -> void {
            const Refusal_reason refusal = m_client_session->get_refusal();
            const std::span<const std::string> free_names = m_client_session->get_free_names();
            const bool was_rejoin    = m_ticket.has_value() && !m_ticket.value().token.empty(); // else the name was tried already
            const bool has_free_seat = was_rejoin && (std::find(free_names.begin(), free_names.end(), m_ticket.value().player_name) != free_names.end());
            if ((end == Session_end::refused) && (refusal == Refusal_reason::bad_token) && has_free_seat) {
                log_new_game->info("The game goes on from its recording: joining with the name");
                m_request = Take_seat_request{.ticket = m_ticket.value()};
            } else if ((end == Session_end::refused) && (refusal == Refusal_reason::bad_token) && m_next_join.has_value()) {
                m_request = m_next_join.value(); // another game than that of the ticket, which the new one replaces
            } else if ((end == Session_end::refused) && ((refusal == Refusal_reason::bad_token) || (refusal == Refusal_reason::game_ended))) {
                drop_ticket();
            }
            if (is_lost()) {
                m_resume_rejoin.on_lost();
            }
            m_control.on_session_closed();
        }
    );
    m_control.set_session(m_session.get());
    return *client;
}

void Game::save_ticket()
{
    m_ticket.value().token       = m_client_session->get_token();
    m_ticket.value().player_name = m_client_session->get_player_name(); // the host can have named the seat
    const Lobby_state& lobby = m_client_session->get_lobby();
    if ((lobby.host_role == Host_role::player) && !lobby.player_names.empty()) {
        m_ticket.value().host_name = lobby.player_names.front();
    }
    m_rejoin_store.save(m_ticket.value());
}

void Game::drop_ticket()
{
    if (m_ticket.has_value()) {
        m_rejoin_store.remove(m_ticket.value());
        m_ticket.reset();
    }
}

// The closed session stays, and polling it sends what is queued
void Game::leave()
{
    m_fuel_question.reset();
    if (m_is_playing) {
        m_map_window.set_card_handler({});
        m_map_window.set_map(nullptr);
        m_map_window.hide_window();
        m_is_playing = false;
    }
    m_is_turn_to_confirm = false;
    m_recap.close(); // before the recording that it shows
    m_control.set_session(nullptr);
    m_replay_control.close();
    m_is_reviewing = false;
    m_reviewed_path.clear();
    show_source(m_control, &m_control); // after both, since the windows read the source at once
    m_replay_window   .stop();
    m_game_window     .hide_window();
    m_reports_window  .hide_window();
    m_messages_window .stop();
    m_units_window    .hide_window();
    m_cities_window   .hide_window();
    m_selection_window.hide_window();
    hide_touch_windows();
    m_internet_port.close();
    if (m_session) {
        m_session->close();
    }
    m_bots.clear();
    update_definitions();
}

auto Game::get_recap() -> Turn_recap&
{
    return m_recap;
}

auto Game::has_recap() const -> bool
{
    return m_is_playing && !is_turn_to_confirm() && !m_recap.is_holding() && (m_recap.is_open() || (is_commanding() && m_control.is_own_turn() && (get_recap_end() > 0)));
}

auto Game::get_recap_end() const -> std::size_t
{
    return m_control.get_turn_recording().get_end();
}

void Game::show_recap()
{
    if (m_recap.is_open() || !has_recap()) {
        return;
    }
    m_recap.open(m_control.get_tiles(), m_control.get_turn_recording());
    show_source(m_recap, nullptr);
    m_map_presenter.start();
    m_recap.start();
    if (m_touch_panel) {
        m_touch_panel->begin_recap();
    }
}

void Game::order_selected(const Tile_coordinate target)
{
    order_selected(target, Order_mode::none);
}

// The map stays where it is
void Game::order_selected(const Tile_coordinate target, const Order_mode mode)
{
    if (m_fuel_question.has_value()) {
        return; // the popup takes the answer first
    }
    const Unit* const unit = m_control.get_selected_unit();
    if ((unit != nullptr) && (m_view_settings_store.get().fuel_warning == Fuel_warning::on) && m_control.loses_way_back(target, mode)) {
        m_fuel_question = Fuel_question{.unit = unit->id, .target = target, .mode = mode};
        if (!m_touch_panel) { // which is there already
            m_game_window.show_window();
        }
        return;
    }
    // Without the question the player has opted out: the aircraft flies where it is told
    const Fuel_rule fuel_rule = (m_view_settings_store.get().fuel_warning == Fuel_warning::on) ? Fuel_rule::keep_way_back : Fuel_rule::may_be_lost;
    if (mode == Order_mode::go_to) {
        m_control.go_to_selected(target, fuel_rule);
    } else {
        m_control.order_selected(target, fuel_rule);
    }
}

void Game::move_selected(const direction_t direction)
{
    const Unit* const unit = m_control.get_selected_unit();
    if (unit != nullptr) {
        order_selected(m_control.get_known_state().map.neighbor(unit->location, direction));
    }
}

auto Game::get_fuel_question() const -> const std::optional<Fuel_question>&
{
    return m_fuel_question;
}

void Game::answer_fuel_question(const Fuel_answer answer)
{
    if (!m_fuel_question.has_value()) {
        return;
    }
    const Fuel_question question = m_fuel_question.value();
    m_fuel_question.reset();
    const Unit* const unit = m_control.get_selected_unit();
    if ((unit == nullptr) || (unit->id != question.unit)) {
        return; // the selection changed while the popup was open
    }
    switch (answer) {
        case Fuel_answer::ignore: {
            if (question.mode == Order_mode::go_to) {
                m_control.go_to_selected(question.target, Fuel_rule::may_be_lost);
            } else {
                m_control.order_selected(question.target, Fuel_rule::may_be_lost);
            }
            break;
        }
        case Fuel_answer::return_to_refuel: m_control.order_way_back(); break;
        case Fuel_answer::cancel:           break;
    }
}

void Game::show_now()
{
    if (m_recap.is_open() && !m_recap.is_holding()) {
        show_present();
    }
}

void Game::end_recap()
{
    show_now();
    const Unit* const unit = m_control.get_selected_unit();
    if ((unit != nullptr) && m_control.is_own_turn() && m_touch_panel && (m_touch_panel->get_tab() != Touch_tab::reports)) {
        m_control.pick_unit(unit->id); // the map goes to it, as at the start of a turn
    }
}

auto Game::is_computer_turn() const -> bool
{
    if (!m_control.is_playing() || m_control.is_own_turn()) {
        return false;
    }
    const std::vector<Seat_kind>& kinds  = m_session->get_lobby().player_kinds;
    const int                     player = m_control.get_view()->current_player;
    return (player >= 0) && (static_cast<std::size_t>(player) < kinds.size()) && (kinds[static_cast<std::size_t>(player)] != Seat_kind::human);
}

void Game::hold_map()
{
    m_recap.hold(m_control.get_tiles(), *m_control.get_view(), m_control.get_reports());
    show_source(m_recap, nullptr);
    m_map_presenter.start();
    m_recap.start();
}

void Game::show_present()
{
    m_recap.close();
    show_source(m_control, &m_control);
    m_map_presenter.start();
    m_shown_hex = m_control.get_selected_hex();
    m_control.show_again();
    if (m_touch_panel) {
        m_touch_panel->end_recap();
    }
}

// The steps and what they show have the same pace
void Game::update_recap_pace(const double elapsed_s)
{
    if (m_recap.is_playing()) {
        m_time_behind_s += elapsed_s * (1.0 - get_rate(get_view_settings().recap_speed));
    }
}

void Game::update_recap()
{
    const Map_animation& animation = m_map_presenter.get_animation();
    const Map_motion     motion    = animation.is_running() ? Map_motion::running : Map_motion::none;
    if (m_recap.update(animation.get_time(), motion) == Recap_state::played_to_end) {
        show_now();
        on_change(Control_change::turn_started); // to the unit that can act
    }
}

void Game::on_control_change(const Control_change change)
{
    if (m_recap.is_open()) {
        const bool stays = m_recap.is_holding() ? is_computer_turn() : m_control.is_own_turn();
        if (!stays) {
            show_present(); // comes back here with the view
        }
        return; // otherwise the orders of the own units go on, which is shown after the recap
    }
    on_change(change);
    if (is_computer_turn()) {
        hold_map();
        return;
    }
    if (change != Control_change::turn_started) {
        return;
    }
    if ((m_turn_dialog == Turn_dialog::on) && m_touch_panel && is_commanding()) {
        m_is_turn_to_confirm = true; // confirm_turn() goes on
        return;
    }
    start_recap_of_turn();
}

void Game::start_recap_of_turn()
{
    if ((get_view_settings().recap_start == Recap_start::at_once) && has_recap()) {
        show_recap();
        m_recap.play();
    }
}

void Game::set_turn_features(const Messaging messaging, const Turn_dialog turn_dialog)
{
    m_control.set_messaging(messaging);
    m_turn_dialog = turn_dialog;
}

void Game::set_player_naming(const Player_naming naming)
{
    m_player_naming = naming;
}

auto Game::get_player_naming() const -> Player_naming
{
    return m_player_naming;
}

// A turn that has ended by its time limit needs no answer
auto Game::is_turn_to_confirm() const -> bool
{
    return m_is_turn_to_confirm && m_is_playing && m_control.is_own_turn();
}

void Game::confirm_turn()
{
    m_is_turn_to_confirm = false;
    start_recap_of_turn();
}

void Game::status_imgui()
{
    if (!m_is_playing) {
        return;
    }
    // The hex under the pointer is in the Hex Info window
    if (m_recap.is_holding()) {
        ImGui::TextDisabled("The computer plays: you see its moves when your turn starts    Left click: select    Right drag: scroll    Wheel: zoom    G: grid");
        return;
    }
    if (m_recap.is_open()) {
        ImGui::TextDisabled("Looking back: a right click or a key of the game goes back to now    Left click: select    Right drag: scroll    Wheel: zoom    G: grid");
        return;
    }
    if (!is_commanding()) {
        ImGui::TextDisabled("Left click: select    Right drag: scroll    Wheel: zoom    G: grid");
        return;
    }
    ImGui::TextDisabled(
        "Left click: select    Right click: go, attack, fire, unload; Shift: fire at any hex, or demolish    Right drag: scroll    Wheel: zoom    "
        "Left / Right: next unit    U I O J K L: move    Space: skip    F: sentry    H: hide    R T B C P: build    M: demolish    X: cancel    F1: help"
    );
}

void Game::hide_windows()
{
    m_game_window     .hide_window();
    m_host_window     .hide_window();
    m_join_window     .hide_window();
    m_replay_window   .hide_window();
    m_replays_window  .hide_window();
    m_reports_window  .hide_window();
    m_messages_window .hide_window();
    m_units_window    .hide_window();
    m_cities_window   .hide_window();
    m_selection_window.hide_window();
    m_hex_info_window .hide_window();
    hide_touch_windows();
}

void Game::cancel_waiting_order()
{
    m_control.cancel_aim();
    if (m_touch_panel) {
        m_touch_panel->cancel_waiting();
    }
}

void Game::hide_touch_windows()
{
    if (m_touch_panel) {
        m_touch_panel->end();
        m_touch_menu ->hide_window();
        m_touch_lists->hide_window();
        m_touch_end_turn->hide_window();
    }
}

auto Game::is_shown() const -> bool
{
    return m_is_playing;
}

auto Game::get_touch_panel() const -> const Touch_panel*
{
    return m_touch_panel.get();
}

void Game::leave_game_imgui(const ImVec2& button_size)
{
    m_game_window.leave_game_imgui(button_size);
}

void Game::start_play()
{
    m_is_playing = true;
    if (m_play_handler) {
        m_play_handler();
    }
    update_definitions();
    m_shown_hex.reset();
    m_map_presenter.start();
    m_map_window.set_first_zoom(is_commanding() ? game_start_zoom : observer_zoom);
    m_map_window.set_card_handler(
        [this](const Tile_coordinate position) -> void { m_map_presenter.hover_imgui(position, Hex_info_layout::card); }
    );
    m_map_window.show_window();
    m_host_window     .hide_window();
    m_join_window     .hide_window();
    m_game_window     .start();
    if (m_touch_panel) { // a long press shows the hex
        m_touch_panel->start();
        m_touch_menu ->show_window();
        m_touch_lists->show_window();
        m_touch_end_turn->show_window();
    } else {
        m_reports_window  .show_window();
        m_selection_window.show_window();
        m_hex_info_window .show_window();
    }
    if (is_commanding()) {
        m_messages_window.start();
    } else {
        m_replay_window.start();
    }
}

void Game::on_change(const Control_change change)
{
    report_change();
    if (!m_is_playing) {
        start_play();
        const Player_view&       view      = *m_source->get_view();
        const std::vector<Unit>& own_units = view.own_units;
        if (!is_commanding()) {
            const Map& map = view.known_terrain.terrain;
            m_map_window.scroll_to(Tile_coordinate{static_cast<coordinate_t>(map.width() / 2), static_cast<coordinate_t>(map.height() / 2)});
        } else if (!own_units.empty()) {
            m_map_window.scroll_to(own_units.front().location);
        }
    }
    if (is_commanding() && (m_control.get_view()->winner != no_player)) {
        drop_ticket();
    }
    const std::optional<Tile_coordinate> selected_hex = m_source->get_selected_hex();
    if ((change == Control_change::turn_started) || (change == Control_change::unit_picked)) {
        if (selected_hex.has_value()) {
            m_map_window.scroll_to(selected_hex.value());
        }
        if ((change == Control_change::unit_picked) && m_touch_panel) {
            m_touch_panel->show_selection(); // of a unit picked from a list, also from a tab that stays else
        }
        return; // the map and the windows have the selection since the change before
    }
    if (change == Control_change::view) {
        m_map_presenter.update_view();
    } else {
        m_map_presenter.update_selection();
    }
    m_selection_window.on_change();
    if (m_touch_panel) {
        m_touch_panel->on_change();
    }
    m_units_window    .on_change();
    m_cities_window   .on_change();
    if (selected_hex.has_value() && (selected_hex != m_shown_hex) && (change == Control_change::view)) {
        m_map_window.show_tile(selected_hex.value()); // the unit has moved; what the player points at stays where it is
    }
    m_shown_hex = selected_hex;
}

auto Game::get_session() -> Session*
{
    return m_session.get();
}

auto Game::get_host_session() -> Host_session*
{
    return m_host_session;
}

auto Game::get_client_session() -> Client_session*
{
    return m_client_session;
}

auto Game::get_control() -> Player_control&
{
    return m_control;
}

auto Game::get_replay_control() -> Replay_control&
{
    return m_replay_control;
}

auto Game::get_view_source() -> Map_view_source&
{
    return *m_source;
}

auto Game::get_rejoin_store() -> Rejoin_store&
{
    return m_rejoin_store;
}

auto Game::get_connection_store() const -> const Connection_store&
{
    return m_connection_store;
}

auto Game::get_rejoin_ticket() const -> const Rejoin_ticket*
{
    const bool is_lost = (m_client_session != nullptr) && (m_client_session->get_session_state() == Session_state::closed);
    return (is_lost && m_ticket.has_value() && !m_ticket.value().token.empty()) ? &m_ticket.value() : nullptr;
}

auto Game::get_host_window() -> Host_window&
{
    return m_host_window;
}

auto Game::get_join_window() -> Join_window&
{
    return m_join_window;
}

auto Game::get_messages_window() -> Messages_window&
{
    return m_messages_window;
}

auto Game::get_units_window() -> Units_window&
{
    return m_units_window;
}

auto Game::get_cities_window() -> Cities_window&
{
    return m_cities_window;
}

auto Game::get_map_presenter() -> Map_presenter&
{
    return m_map_presenter;
}

void Game::set_view_settings(const View_settings& settings)
{
    m_view_settings_store.set(settings);
    apply_view_settings();
}

void Game::apply_view_settings()
{
    const View_settings& settings = m_view_settings_store.get();
    m_map_presenter.set_settings(settings);
    m_touch_ui.set_press_vibration((settings.press_vibration == Press_vibration::on) ? settings.vibration_strength : 0);
}

void Game::save_view_settings()
{
    m_view_settings_store.save();
}

auto Game::get_sound_state() const -> Sound_state
{
    return m_sound_player.get_state();
}

auto Game::get_view_settings() const -> const View_settings&
{
    return m_view_settings_store.get();
}

void Game::step_presentation_time(const double seconds)
{
    m_held_time_s = m_held_time_s.value_or(m_time_s - m_time_behind_s) + seconds;
}

void Game::run_presentation_time()
{
    if (m_held_time_s.has_value()) {
        m_time_behind_s = m_time_s - m_held_time_s.value();
        m_held_time_s.reset();
    }
}

auto Game::get_replays_window() -> Replays_window&
{
    return m_replays_window;
}

} // namespace power_deluxe

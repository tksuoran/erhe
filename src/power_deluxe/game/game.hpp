#pragma once

#include "power_deluxe.hpp"
#include "game/game_window.hpp"
#include "game/hex_info_window.hpp"
#include "game/host_window.hpp"
#include "game/join_window.hpp"
#include "game/map_presenter.hpp"
#include "game/cities_window.hpp"
#include "game/messages_window.hpp"
#include "game/replay_window.hpp"
#include "game/replays_window.hpp"
#include "game/reports_window.hpp"
#include "game/selection_window.hpp"
#include "game/sound_player.hpp"
#include "game/touch_panel.hpp"
#include "game/units_window.hpp"

#include "android_activity.hpp"
#include "bot_player.hpp"
#include "client_session.hpp"
#include "connection_store.hpp"
#include "coordinate.hpp"
#include "host_session.hpp"
#include "internet_port.hpp"
#include "lan_search.hpp"
#include "player_control.hpp"
#include "host_key_store.hpp"
#include "read_message_store.hpp"
#include "rejoin_store.hpp"
#include "unit_order_store.hpp"
#include "resume_rejoin.hpp"
#include "replay_control.hpp"
#include "turn_recap.hpp"
#include "types.hpp"
#include "view_settings_store.hpp"

#include "erhe_commands/command.hpp"
#include "erhe_net/shared_key.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <imgui/imgui.h>
#include <cstddef>
#include <filesystem>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace erhe::commands { class Commands; }
namespace erhe::imgui {
    class Imgui_renderer;
    class Imgui_windows;
}

namespace power_deluxe {

class Map_editor;
class Map_window;
class Menu_window;
class Tile_renderer;
class Tiles;
class Touch_ui;

// Runs when a key is released that was pressed for the game: a press that closed a popup was not
class Game_key_command final : public erhe::commands::Command
{
public:
    Game_key_command(erhe::commands::Commands& commands, std::string_view name, std::function<void()> action);

    auto try_call_with_input(erhe::commands::Input_arguments& input) -> bool override;

private:
    std::function<void()> m_action;
    bool                  m_is_pressed{false};
};

enum class Start_policy : unsigned int {
    by_hand = 0,
    when_complete // as soon as each seat is taken, for a program without a window
};

// What the player answers when a move would take a unit beyond the fuel to come back
enum class Fuel_answer : unsigned int {
    ignore = 0,      // the move is made
    cancel,
    return_to_refuel // a move-to to the nearest own city or carrier with room
};

// A move of the player that waits for a Fuel_answer
class Fuel_question
{
public:
    unit_id_t       unit{no_unit_id};
    Tile_coordinate target;
    Order_mode      mode{Order_mode::none}; // go_to: a move-to, also to a neighbor hex
};

// Owns the session of a network game, the bots that play in it from this process, and the windows to host, join, play and observe it
class Game
{
public:
    Game(
        erhe::commands::Commands&    commands,
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Map_editor&                  map_editor,
        Map_window&                  map_window,
        Menu_window&                 menu_window,
        Tile_renderer&               tile_renderer,
        const Tiles&                 tiles, // of the editors: a new game gets a copy
        Touch_ui&                    touch_ui,
        const Program_clock&         clock,
        Sound_device                 sound_device,
        const Router_settings&       router_settings,
        Settings_repair              settings_repair
    );
    ~Game() noexcept;

    // Carries out the request, polls the session and draws what changed; once per frame, also while the windows are hidden
    void update(double time_s);

    // The program goes to the background and comes back (doc/power_deluxe.md "In the background"); update() is called meanwhile too
    void suspend       ();
    void resume        ();
    void add_standstill(Program_clock::Duration duration); // update() was not called for so long, since the system had stopped the program

    // For a program that draws on demand: the handler is called when something changes that a window can show, and
    // get_time_to_change() tells after update() when the map changes by itself, 0 for at once
    void set_change_handler(std::function<void()> handler);
    void set_play_handler  (std::function<void()> handler); // called when the map of a game or of a recording is opened
    [[nodiscard]] auto get_time_to_change() const -> std::optional<double>;
    [[nodiscard]] auto needs_updates() const -> bool; // often: there is a session or a replay

    // The next update() does it, since the windows use the session while they draw. The last request counts.
    void request_host  (const Host_settings& settings); // the host window gets the result
    void request_join  (const std::string& address, int port, const std::string& player_name, const std::optional<erhe::net::Shared_key>& key);
    void request_rejoin(const Rejoin_ticket& ticket); // shows the join window, which tells how it goes
    void request_leave (); // closes the session and hides the windows of the game
    void request_remove_bot(const std::string& name); // from the own lobby
    void request_add_bot(std::optional<Bot_style> style); // to the own lobby; without a style that of the seed
    void request_open_recording(const std::filesystem::path& path); // shown with the windows of observing, with no session
    // Opens the lobby of a recorded game that has no winner; the replays window tells why when it can not go on.
    // The port of the last hosted game unless given, and 60 seconds for the turns of agents and bots. Who can join is as in the last hosted
    // game unless given; a game that starts by itself is open, since there is no window to take an invitation from.
    // It is never opened to the Internet by itself: the lobby has a button. A port forwarded by hand needs none: the lobby has its invitation.
    void request_continue(
        const std::filesystem::path& path,
        std::optional<int>           port,
        std::optional<int>           turn_limit_seconds,
        std::optional<Host_access>   access,
        Start_policy                 start_policy
    );
    void on_hosted_game_started(); // a host with a seat gets a view, the one that observes is shown the game by the next update()
    [[nodiscard]] auto has_request() const -> bool;
    [[nodiscard]] auto can_add_bot() const -> bool;
    [[nodiscard]] auto can_remove_bot(const std::string& name) const -> bool; // of this process, in the lobby of a new game
    [[nodiscard]] auto get_bot_count() const -> std::size_t; // of this process
    [[nodiscard]] auto get_host_port() const -> int; // of the last own lobby
    [[nodiscard]] auto get_listen_address() const -> const std::string&; // of every own lobby
    [[nodiscard]] auto get_public_address() const -> const std::optional<Public_address>&; // of the last own lobby, when its port is forwarded by hand
    void open_to_internet(); // the own lobby or game, which has to have a key and no port forwarded by hand; also to ask the router once more
    [[nodiscard]] auto get_internet_status() const -> erhe::net::Port_mapping_status;
    [[nodiscard]] auto is_observer() const -> bool; // this computer hosts and has no seat
    [[nodiscard]] auto is_reviewing() const -> bool; // a recording from a file is shown
    [[nodiscard]] auto get_reviewed_path() const -> const std::filesystem::path&;
    [[nodiscard]] auto get_recording_directory() const -> const std::filesystem::path&;

    [[nodiscard]] auto get_session       () -> Session*;        // nullptr before the first one
    [[nodiscard]] auto get_background_hosting() const -> Background_hosting;
    [[nodiscard]] auto get_lan_search    () const -> const Lan_search&;
    [[nodiscard]] auto get_host_session  () -> Host_session*;   // nullptr when this computer does not host
    [[nodiscard]] auto get_client_session() -> Client_session*;
    [[nodiscard]] auto get_control       () -> Player_control&;
    [[nodiscard]] auto get_replay_control() -> Replay_control&;    // open while this computer observes a game

    // The definitions of the open game, of which everything in the windows of the game is (doc/power_deluxe.md "Definitions"): of its
    // session from the lobby on, or of the recording that is shown. nullptr when no game is open.
    [[nodiscard]] auto get_definitions        () const -> const std::shared_ptr<const Tiles>&;
    [[nodiscard]] auto has_own_definitions    () const -> bool; // not those that this program had when the game was opened
    [[nodiscard]] auto get_program_definitions() const -> std::shared_ptr<const Tiles>; // a copy of them as they are now
    void set_definitions_handler(std::function<void()> handler); // after another game was opened, or left

    [[nodiscard]] auto get_view_source   () -> Map_view_source&;   // what the windows show: one of these two, or the recap

    // Looking back at what the others did, on the own turn (doc/power_deluxe.md "The turn recap")
    [[nodiscard]] auto get_recap    () -> Turn_recap&; // open while it is shown
    [[nodiscard]] auto has_recap    () const -> bool;  // there is something to look back at, or it is shown
    [[nodiscard]] auto get_recap_end() const -> std::size_t; // the count of its steps, also before it is shown
    void show_recap(); // paused at its end; does nothing when it is shown
    void show_now  (); // the own game again; does nothing when it is shown
    void end_recap (); // Now of the panel: also to the selected unit, unless the player was on the Reports tab before

    // The orders of the map and the keys to the selected unit. With Fuel_warning::on, one that loses the way back to fuel waits for the answer.
    void order_selected(Tile_coordinate target);
    void move_selected (direction_t direction);
    void order_selected(Tile_coordinate target, Order_mode mode);

    // The touch interface (doc/power_deluxe.md "Orders by touch"). While the recap is shown each only goes back to now, as a key does.
    void tap_direction (direction_t direction);
    void on_gestures(std::span<const erhe::window::Gesture> gestures, float scale);
    void center_map    (Tile_coordinate position);
    void tap_order_mode(Order_mode mode); // arms it, or drops it when it is armed
    void order_by_player(const std::function<void()>& action); // drops what waits for a target
    [[nodiscard]] auto is_commanding() const -> bool; // the windows show the own game, not a replay
    [[nodiscard]] auto get_fuel_question() const -> const std::optional<Fuel_question>&;
    void answer_fuel_question(Fuel_answer answer);
    [[nodiscard]] auto get_rejoin_store  () -> Rejoin_store&;
    [[nodiscard]] auto get_connection_store() const -> const Connection_store&;
    [[nodiscard]] auto get_rejoin_ticket () const -> const Rejoin_ticket*; // nullptr when the last game can not be rejoined
    [[nodiscard]] auto get_host_window   () -> Host_window&;
    [[nodiscard]] auto get_join_window   () -> Join_window&;
    [[nodiscard]] auto get_replays_window() -> Replays_window&;
    [[nodiscard]] auto get_messages_window() -> Messages_window&;
    [[nodiscard]] auto get_units_window   () -> Units_window&;
    [[nodiscard]] auto get_cities_window  () -> Cities_window&;
    [[nodiscard]] auto get_map_presenter () -> Map_presenter&;

    void set_turn_features(Messaging messaging, Turn_dialog turn_dialog);
    [[nodiscard]] auto is_turn_to_confirm() const -> bool;
    void confirm_turn();
    void start_recap_of_turn();
    void set_player_naming(Player_naming naming);
    [[nodiscard]] auto get_player_naming() const -> Player_naming;
    void set_view_settings (const View_settings& settings); // takes effect at once
    void save_view_settings(); // for the next start of the program
    [[nodiscard]] auto get_view_settings() const -> const View_settings&;
    [[nodiscard]] auto get_sound_state  () const -> Sound_state;

    // For a script: the time of the animation goes on by this and then stands still, until it runs again
    void step_presentation_time(double seconds);
    void run_presentation_time ();

    [[nodiscard]] auto is_shown       () const -> bool; // the map shows a game
    [[nodiscard]] auto get_touch_panel() const -> const Touch_panel*; // nullptr on the desktop
    void cancel_waiting_order(); // what waits for a target or for a second tap
    void leave_game_imgui(const ImVec2& button_size); // the button with its question

    void hide_windows();
    void status_imgui(); // the line at the bottom of the application window

private:
    void apply_view_settings();
    class Host_request
    {
    public:
        Host_settings settings;
    };

    enum class Ticket_use : unsigned int {
        first, // a stored place with the same address, port and name; without one in the game it joins as new
        none
    };
    class Join_request
    {
    public:
        std::string address;
        int         port{0};
        std::string player_name;
        std::optional<erhe::net::Shared_key> key;
        Ticket_use                           ticket_use{Ticket_use::first};
    };

    class Rejoin_request
    {
    public:
        Rejoin_ticket ticket;
    };
    class Take_seat_request // with the name of the ticket, whose token is of the game before it went on
    {
    public:
        Rejoin_ticket ticket;
    };

    class Leave_request
    {
    };

    class Add_bot_request
    {
    public:
        std::optional<Bot_style> style;
    };

    class Remove_bot_request
    {
    public:
        std::string name;
    };

    class Observe_request
    {
    };

    class Open_recording_request
    {
    public:
        std::filesystem::path path;
    };

    class Continue_request
    {
    public:
        std::filesystem::path path;
        std::optional<int>    port;
        std::optional<int>    turn_limit_seconds;
        std::optional<Host_access> access;
        Start_policy          start_policy{Start_policy::by_hand};
    };

    class Start_request
    {
    };

    using Session_request = std::variant<
        Host_request, Join_request, Rejoin_request, Take_seat_request, Leave_request, Add_bot_request, Remove_bot_request, Observe_request, Open_recording_request, Continue_request, Start_request
    >;

    void carry_out  (const Host_request&   request);
    void carry_out  (const Join_request&   request);
    void carry_out  (const Rejoin_request& request);
    void carry_out  (const Take_seat_request& request);
    void carry_out  (const Leave_request&  request);
    void carry_out  (const Add_bot_request& request);
    void carry_out  (const Remove_bot_request& request);
    void carry_out  (const Observe_request& request);
    void carry_out  (const Open_recording_request& request);

    void carry_out  (const Continue_request& request);
    void carry_out  (const Start_request& request);

    [[nodiscard]] auto open_host(std::shared_ptr<const Tiles> tiles, Host_settings settings) -> Host_result; // a new host session
    void add_bot    (const std::string& name, uint64_t seed, Bot_style style, Style_display display);
    [[nodiscard]] auto take_bot_seed(uint64_t game_seed) -> uint64_t;

    void show_source(Map_view_source& source, Player_control* control);
    void restart_for_bot(); // leaves and continues the game from its recording
    void poll_bots  ();

    void on_change        (Control_change change);
    void on_control_change(Control_change change); // of the own game, which can go on while the recap is shown
    void update_recap_pace(double elapsed_s);
    void update_recap     ();
    void hold_map         (); // the map stays as it is while a computer plays; the recap shows what it did
    void show_present     (); // closes the recap or the hold
    void report_change();
    void update_background_hosting(); // after a request and when the hosted game starts
    void update_lan_search(); // while Join Game is shown without a session
    [[nodiscard]] auto has_others_to_host() const -> bool; // a lobby is open, or a player other than the own bots has a seat
    void rejoin_after_resume();
    void on_message         (const Player_message& message); // one that was read before the player came back is not new
    void on_messages_read   (int number);
    void restore_orders     (); // in the first view of a game that goes on
    void save_orders        (); // when they have changed
    [[nodiscard]] auto is_game_going_on() const -> bool; // the session came to it after its start
    [[nodiscard]] auto is_lost() const -> bool; // the connection of the client session, which can come back
    [[nodiscard]] auto is_computer_turn() const -> bool; // of a bot or an AI agent, while this player is in the game
    void start_play ();
    void update_definitions(); // when a game may have been opened or left
    void leave      ();
    void hide_touch_windows();
    void save_ticket();
    void set_session(std::unique_ptr<Session> session);
    void drop_ticket();

    [[nodiscard]] auto make_client_session(std::shared_ptr<const Tiles> tiles) -> Client_session&;

    void finish_others(); // all of the animation but the slide of the selected unit
    void select_hex_of_player(Tile_coordinate position); // by a left click or a tap
    [[nodiscard]] auto tap_hex(Tile_coordinate position, int tap_count) -> Tap_use;
    void give_aimed_order(); // that of the preview

    // What the key does to the animation that still runs: a move joins the slide of the unit that it moves
    enum class Key_use : unsigned int {
        move = 0,
        other
    };
    void run_order  (Key_use use, const std::function<void()>& action); // shows the own game first, when something else is shown
    void add_key    (Key_use use, std::string_view name, std::span<const erhe::window::Keycode> keys, std::function<void()> action);

    erhe::commands::Commands& m_commands;
    const Program_clock&      m_clock;
    Map_window&               m_map_window;
    const Tiles&              m_program_tiles; // of the editors

    std::shared_ptr<const Tiles> m_definitions; // of the open game
    bool                      m_has_own_definitions{false};
    std::function<void()>     m_definitions_handler;
    std::optional<Session_request> m_request;
    std::unique_ptr<Session>  m_session;
    Host_session*             m_host_session  {nullptr};
    Client_session*           m_client_session{nullptr};
    std::vector<std::unique_ptr<Bot_player>> m_bots; // clients of the own host session; gone when it is left
    std::string               m_listen_address; // of every own host session; the bots use it too
    int                       m_search_port  {0}; // 0: no lobby is searched for, and the own one does not answer
    Internet_port             m_internet_port; // of the own host session
    Player_control            m_control;      // after the session, which it uses
    Replay_control            m_replay_control;
    Turn_recap                m_recap;        // after the control, whose recording it shows
    Map_view_source*          m_source       {&m_control};
    int                       m_bot_count    {0}; // joined so far, for their seeds
    Background_hosting        m_background_hosting{Background_hosting::off};
    Lan_beacon                m_lan_beacon;
    Lan_search                m_lan_search;
    int                       m_host_port    {0}; // of the own host session; the bots use it too
    std::optional<Public_address> m_public_address; // of the own host session, while its port is forwarded by hand
    Start_policy              m_start_policy {Start_policy::by_hand};
    Touch_ui&                 m_touch_ui;
    View_settings_store       m_view_settings_store;
    double                    m_time_s       {0.0};  // of the last update()
    double                    m_time_behind_s{0.0};  // of the animation, after it stood still
    std::optional<double>     m_held_time_s;         // of the animation while it stands still
    Host_key_store            m_host_key_store;
    Player_naming             m_player_naming{Player_naming::chosen};
    int                       m_bot_rejoin_failures{0};     // in a row, while in front
    bool                      m_is_suspended{false};
    bool                      m_has_restarted_for_bot{false}; // until the bots play again
    Turn_dialog               m_turn_dialog{Turn_dialog::off};
    bool                      m_is_turn_to_confirm{false};
    Read_message_store        m_read_message_store;
    uint64_t                  m_read_mark    {0}; // of the session, in the store
    Rejoin_store              m_rejoin_store;
    Unit_order_store          m_unit_order_store;
    Saved_game_orders         m_saved_orders; // of the session, as in the store
    Saved_game_orders         m_new_orders;   // scratch
    Resume_rejoin             m_resume_rejoin{m_clock};
    std::function<void()>     m_change_handler;
    Connection_store          m_connection_store; // the windows fill in what was used last
    std::optional<Join_request> m_next_join;       // when the host does not know the token of the ticket
    std::optional<Rejoin_ticket> m_ticket;         // of the client session; stored when the game starts
    std::function<void()>     m_play_handler;
    bool                      m_is_playing{false}; // the map window shows the view
    bool                      m_is_reviewing{false}; // the replay is a file, with no session
    std::filesystem::path     m_reviewed_path;
    std::filesystem::path     m_recording_directory;
    std::optional<Tile_coordinate> m_shown_hex;    // the selected hex the map has followed
    std::optional<Fuel_question>   m_fuel_question;

    Sound_player              m_sound_player;
    Map_presenter             m_map_presenter; // after the sound player, which it uses
    Game_window               m_game_window;
    Host_window               m_host_window;
    Join_window               m_join_window;
    Replay_window             m_replay_window;
    Replays_window            m_replays_window;
    Reports_window            m_reports_window;
    Messages_window           m_messages_window;
    Units_window              m_units_window;
    Cities_window             m_cities_window;
    Selection_window          m_selection_window;
    Hex_info_window           m_hex_info_window;

    // Only in touch mode, in place of the windows of a game
    std::unique_ptr<Touch_panel> m_touch_panel;
    std::unique_ptr<Touch_menu>  m_touch_menu;
    std::unique_ptr<Touch_lists> m_touch_lists;
    std::unique_ptr<Touch_end_turn> m_touch_end_turn;

    std::vector<std::unique_ptr<Game_key_command>> m_key_commands;
};

} // namespace power_deluxe

#pragma once

#include "attack_odds.hpp"
#include "coordinate.hpp"
#include "enemy_memory.hpp"
#include "game_rules.hpp"
#include "known_state.hpp"
#include "map_view_source.hpp"
#include "order_aim.hpp"
#include "path_search.hpp"
#include "player_view.hpp"
#include "protocol.hpp"
#include "report.hpp"
#include "turn_recording.hpp"
#include "types.hpp"
#include "unit_orders.hpp"
#include "view_step.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

class Session;
class Tiles;

// What the host said to a command that was not a step of an order
class Command_answer
{
public:
    uint32_t       request{0};
    Command_result result {Command_result::ok};
};

// The same for a message (rule R20)
class Message_answer
{
public:
    uint32_t       request{0};
    Message_result result {Message_result::ok};
};

// What a demolition of the pointed hex would do, while Shift aims a unit that demolishes (rule R25)
class Demolition_preview
{
public:
    Tile_coordinate target{0, 0};
    Command_result  now   {Command_result::ok};
    std::string     text; // "Demolish: road -> broken road", or why not
    std::string     note;
};

// How one player plays through a session: the selection, the commands to the selected unit, the orders that go on by
// themselves, and the reports. One command at a time is on its way; until it is answered no other is sent.
enum class Messaging : unsigned int {
    off, // nothing is sent and nothing received is told (Android)
    on
};

class Player_control : public Map_view_source
{
public:
    Player_control();
    ~Player_control() noexcept override;

    // Takes the view and the result handler of the session; nullptr ends the play.
    // The session must outlive the play or set_session(nullptr).
    void set_session(Session* session);

    // Of the move-to orders; fewest_move_points when not set. It stays for the next sessions.
    void set_path_mode(Path_mode mode);

    // For a lost connection: the view, the selection and the reports stay, and nothing can be commanded
    void on_session_closed();

    // Tells the view again as a jump, for a map that has shown something else
    void show_again();

    // Selection
    void select_hex (Tile_coordinate position) override; // again: the next own unit in the hex
    void select_unit(unit_id_t unit) override;
    void select_next(Search_direction direction); // of the units that can still act and the cities that make nothing or have finished a unit
    [[nodiscard]] auto find_next(Search_direction direction) const -> unit_id_t; // which select_next() selects; no_unit_id for none

    // The hex under the pointer of the player; empty when none. The odds of an attack on a visible enemy there follow.
    void set_pointed_hex(std::optional<Tile_coordinate> position);

    // With any_hex the fire range has every hex that the unit can fire at, and a pointed hex without an enemy has odds for its terrain
    void set_fire_aim(Fire_aim aim);
    [[nodiscard]] auto get_fire_aim() const -> Fire_aim;

    // Commands to the selected unit; nothing happens when the player can not command
    void move_selected         (direction_t direction); // or attack, or unload
    void order_selected(Tile_coordinate target, Fuel_rule fuel_rule = Fuel_rule::keep_way_back); // the same for a neighbor hex, a shot at an enemy in range, a move-to for others
    void fire_selected         (Tile_coordinate target); // rules R15 and R21, at any hex; a refusal is the message
    void capture_with_selected (const std::string& name);
    void toggle_mode_selected  (); // rule R16; a refusal is the message
    void build_with_selected   (Building building); // rule R17; a refusal is the message
    void begin_demolition_selected(); // rule R25: the next demolish_at() names the hex; again: the own hex. A refusal is the message
    void demolish_at           (Tile_coordinate target); // ends the aim; a refusal is the message
    [[nodiscard]] auto is_aiming_demolition() const -> bool;
    void demolish_with_selected(Tile_coordinate target); // Shift and a right click (rule R25); a refusal is the message
    [[nodiscard]] auto is_shift_demolition() const -> bool; // the any_hex aim demolishes with the selected unit, which can not fire
    void skip_selected         ();
    void toggle_sentry_selected();
    void cancel_selected_orders();
    // order_selected(), or with go_to go_to_selected(), would take the selected unit beyond the fuel to come back
    [[nodiscard]] auto loses_way_back(Tile_coordinate target, Order_mode mode = Order_mode::none) -> bool;
    void go_to_selected(Tile_coordinate target, Fuel_rule fuel_rule = Fuel_rule::keep_way_back); // a move-to, also to a neighbor hex; a refusal is the message
    void order_way_back(); // a move-to of the selected unit to the nearest own city or carrier with room; a refusal is the message

    // The one order of the selected unit that waits for its target or for its second tap (doc/power_deluxe.md "Orders by touch").
    // A command, another selection and the end of the turn drop it.
    void arm_order    (Order_mode mode); // not attack; waits for aim_at(). A refusal is the message
    void aim_at       (Tile_coordinate target); // of the armed order: makes the preview
    void aim_attack   (Tile_coordinate target); // of a neighbor hex, with its preview
    void cancel_aim   ();
    void show_message (const std::string& message); // why something did not happen
    [[nodiscard]] auto check_order   (Order_mode mode) -> Command_result; // whether arm_order() arms it
    [[nodiscard]] auto get_aim       () const -> const Order_aim&;
    [[nodiscard]] auto get_preview   () const -> const Order_preview*; // of the target of the aim; nullptr without one
    [[nodiscard]] auto find_direction_state(direction_t direction) -> Direction_state; // of the selected unit; makes the odds of an attack

    // Other commands
    void load          (unit_id_t carrier, unit_id_t unit);
    void set_production(unit_id_t city, unit_t type);
    void pause_city    (unit_id_t city, int turns); // rule R29; 0 ends the pause
    void rename_city   (unit_id_t city, const std::string& name);
    void disband       (unit_id_t unit);
    void end_round     ();
    void resign        (); // also outside the own turn; after the command that is on its way

    // Without a selection: any command, with the request of its answer, or no_request when the player can not command.
    // A unit that is told to move, unload or fire forgets its orders, and its move-to when it builds for some turns.
    auto send_command (const Game_command& command) -> uint32_t;
    auto order_move_to(unit_id_t unit, Tile_coordinate target, Fuel_rule fuel_rule = Fuel_rule::keep_way_back) -> Path_result; // on the own turn, for a unit on the map that can move
    auto order_move_toward(unit_id_t unit, Tile_coordinate target, Fuel_rule fuel_rule = Fuel_rule::keep_way_back) -> Path_result; // as agents go: a target that is not explored or is taken is refused only when the unit can come no nearer
    void cancel_orders(unit_id_t unit);
    void skip_unit    (unit_id_t unit); // on the own turn; not for a city, as the next one
    void set_sentry   (unit_id_t unit);
    void take_order_ends(std::vector<Order_end>& out_ends); // as Unit_orders::take_ends()

    // Messages (rule R20), to one player or to all (no_player), at any time. Returns the request of the answer, or no_request.
    void set_messaging(Messaging messaging);
    [[nodiscard]] auto get_messaging() const -> Messaging;
    auto send_message(int receiver, const std::string& text) -> uint32_t;
    void mark_messages_read(int number); // up to this one; a new session has none read
    // Called in the first view of a session, before the units take steps: the time for restore_orders()
    void set_first_view_handler(std::function<void()> handler);
    void restore_orders    (std::span<const Saved_order> orders, Skip_rule skip_rule);
    void set_orders_handler(std::function<void()> handler); // called when the orders can have changed, not between the steps of a unit
    void save_orders       (std::vector<Saved_order>& out_orders) const;

    void set_read_handler  (std::function<void(int number)> handler); // called when more messages are read
    [[nodiscard]] auto get_messages            () const -> std::span<const Player_message>; // the oldest first
    [[nodiscard]] auto get_read_message_number () const -> int;
    [[nodiscard]] auto get_unread_message_count() const -> int; // of the others
    [[nodiscard]] auto is_message_pending      () const -> bool; // no answer yet
    [[nodiscard]] auto get_message_answer      () const -> const Message_answer&;

    [[nodiscard]] auto get_view           () const -> const Player_view* override;
    [[nodiscard]] auto get_tiles          () const -> const std::shared_ptr<const Tiles>& override; // of the session, from the first view on
    [[nodiscard]] auto is_connected       () const -> bool; // the session is not closed
    [[nodiscard]] auto is_own_turn        () const -> bool;
    [[nodiscard]] auto can_command        () const -> bool; // on the own turn, when no command is on its way
    [[nodiscard]] auto is_playing         () const -> bool; // in the game, and it is not over
    [[nodiscard]] auto is_busy            () const -> bool; // a command is on its way
    [[nodiscard]] auto get_selected_hex   () const -> std::optional<Tile_coordinate> override;
    [[nodiscard]] auto get_selected_unit  () const -> const Unit* override;
    [[nodiscard]] auto get_neighbors      () const -> std::span<const Neighbor_hex> override;
    [[nodiscard]] auto get_move_to_path   () const -> std::span<const Tile_coordinate> override;
    [[nodiscard]] auto get_fire_range     () const -> const Fire_range* override;
    [[nodiscard]] auto get_move_area      () const -> const Move_area* override;
    [[nodiscard]] auto get_orders         () const -> const Unit_orders&;
    [[nodiscard]] auto get_waiting_count  () const -> int; // units that can still act, updated with the view and the orders
    [[nodiscard]] auto get_reports        () const -> const Report_log& override;
    [[nodiscard]] auto get_turn_recording () const -> const Turn_recording&; // since the last own turn; only with a step handler
    [[nodiscard]] auto get_message        () const -> const std::string&; // why something did not happen, or empty
    [[nodiscard]] auto get_turn_summary() const -> const Turn_summary& { return m_turn_summary; }
    [[nodiscard]] auto get_known_state    () const -> const Game_state&;
    [[nodiscard]] auto get_enemy_memory   () const -> const Enemy_memory&;
    [[nodiscard]] auto get_last_answer    () const -> const Command_answer&;

    // The odds of the selected unit against the enemies of the last pointed hex that had one, while they are visible; nullptr when none
    [[nodiscard]] auto get_attack_odds    () const -> const Attack_odds*;
    [[nodiscard]] auto get_pointed_odds   () const -> const Attack_odds*; // the same, when the pointer is on that hex
    [[nodiscard]] auto get_terrain_odds   () const -> const Terrain_odds*; // of the pointed hex, while the player aims at any hex; nullptr when none
    [[nodiscard]] auto get_demolition_preview() const -> const Demolition_preview*; // of the pointed hex, while is_shift_demolition() or an armed demolition; nullptr when none
    [[nodiscard]] auto get_demolition_hexes() const -> std::span<const Tile_coordinate>; // the own hex and neighbors it can demolish now, while is_shift_demolition() or an armed demolition

    // What the rules say to a command now; without a connection nobody has the turn
    [[nodiscard]] auto check(const Game_command& command) -> Command_result;

private:
    void on_view      (const Player_view& view);
    void record_view  (const Player_view& view); // after m_step and m_view_reports, before the turn is taken over
    void on_result    (uint32_t request, Command_result result);
    void go           (const Unit& unit, Tile_coordinate target);
    [[nodiscard]] auto check_step            (const Unit& unit, Tile_coordinate target) -> Command_result; // of go()
    [[nodiscard]] auto has_no_room           (const Unit& unit, Tile_coordinate target) -> bool; // an own unit there or a full own city
    [[nodiscard]] auto select_unit_in_the_way(const Unit& unit, Tile_coordinate target) -> bool; // true when it did
    void take_steps   ();
    [[nodiscard]] auto find_move_to_path(const Unit& unit, Tile_coordinate target, std::vector<Tile_coordinate>& out_path) const -> Path_result; // of order_move_to()
    void set_selection(std::optional<Tile_coordinate> position, unit_id_t unit);
    void update_hints (); // what depends on the selection, the view and the orders
    void update_odds  (); // when the pointed hex, the selection or the view changes
    void update_move_area     (const Unit& unit);
    void update_move_fuel_risk(const Unit& unit);
    void update_fire_range(const Unit& unit);
    void update_demolition_hexes(const Unit& unit);
    [[nodiscard]] auto make_demolition_preview(const Unit& unit, Tile_coordinate target, Demolition_preview& out_preview) -> bool; // false for a hex that is not explored
    void drop_aim      (); // with its message
    void check_aim     (); // drops one that is over
    void update_preview(const Unit& unit);
    [[nodiscard]] auto find_carrier   (const Unit& unit, Tile_coordinate position) -> unit_id_t; // that can load the unit now, or no_unit_id
    [[nodiscard]] auto aims_at_any_hex() const -> bool; // Shift, or an armed shot
    void demolish(const Unit& unit, Tile_coordinate target); // a refusal is the message
    [[nodiscard]] auto wants_demolition(const Unit& unit) const -> bool;
    [[nodiscard]] auto has_visible_enemy(Tile_coordinate position) const -> bool;
    [[nodiscard]] auto get_attack_kind  (const Unit& unit, Tile_coordinate target) const -> Attack_kind; // ranged for an enemy in sight and in range

    std::shared_ptr<const Tiles> m_tiles; // for everything below that keeps or is computed from types; nullptr before the first view
    Session*                     m_session{nullptr};

    Known_state                            m_known;
    Enemy_memory                           m_enemies;
    std::optional<Attack_odds_calculator>  m_odds_calculator; // with the tiles
    Attack_odds                            m_odds;
    bool                                   m_has_odds{false};
    Terrain_odds                           m_terrain_odds;
    bool                                   m_has_terrain_odds{false};
    Demolition_preview                     m_demolition_preview;
    bool                                   m_has_demolition_preview{false};
    std::array<Tile_coordinate, direction_count + 1> m_demolition_hexes;
    std::size_t                            m_demolition_hex_count{0};
    Fire_aim                               m_fire_aim{Fire_aim::enemies_in_sight};
    std::optional<Tile_coordinate>         m_pointed_hex;
    std::optional<Tile_coordinate>         m_odds_target; // the last pointed hex with a visible enemy
    Path_mode                              m_path_mode{Path_mode::fewest_move_points};
    Unit_orders                            m_orders;
    Turn_summary                           m_turn_summary;
    Report_log                             m_reports;
    Turn_recording                         m_turn_recording;
    std::vector<Report>                    m_view_reports; // scratch
    std::string                            m_message;
    std::optional<Tile_coordinate>         m_selected_hex;
    unit_id_t                              m_selected_unit{no_unit_id};
    Order_aim                              m_aim;
    Order_preview                          m_preview; // of the target of the aim
    Attack_odds                            m_step_odds; // scratch, of the preview and of find_direction_state()
    std::array<Neighbor_hex, direction_count> m_neighbors;
    std::size_t                            m_neighbor_count{0};
    std::vector<Tile_coordinate>           m_path;
    Fire_range                             m_fire_range;
    Move_area                              m_move_area;
    Reach_map                              m_move_reach;
    Return_map                             m_move_return;
    std::vector<Tile_coordinate>           m_move_refuel_places;
    std::vector<Tile_coordinate>           m_move_fuel_path; // scratch
    std::vector<uint8_t>                   m_move_area_mask; // for each hex: 1 in the area
    bool                                   m_can_fire      {false};
    int                                    m_waiting_count {0};

    Command_answer m_last_answer;

    Message_answer m_message_answer;
    Messaging      m_messaging{Messaging::on};
    uint32_t       m_pending_message    {0}; // 0 is none
    int            m_read_message_number{0};
    std::function<void(int number)> m_read_handler;
    std::function<void()>           m_first_view_handler;
    std::function<void()>           m_orders_handler;

    uint32_t  m_pending_request{0};          // 0 is none
    unit_id_t m_stepping_unit  {no_unit_id}; // the pending command is a step of its move-to order
    bool      m_wants_to_resign{false};

    bool      m_has_view       {false}; // the session has brought its first one
    View_step m_step;                   // of the last view

    // Of the last view
    int m_current_player{no_player};
    int m_turn          {0};
};

} // namespace power_deluxe

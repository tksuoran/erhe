#pragma once

#include "attack_odds.hpp"
#include "coordinate.hpp"
#include "enemy_memory.hpp"
#include "game_rules.hpp"
#include "known_state.hpp"
#include "player_view.hpp"
#include "report.hpp"
#include "types.hpp"
#include "unit_orders.hpp"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace hextiles {

class Session;
class Tiles;

enum class Control_change : unsigned int {
    selection = 0,
    view,         // the selection can have changed too
    turn_started  // follows the view; the first unit that can act is selected
};

// What the selected unit can do with a neighbor hex
enum class Neighbor_use : unsigned int {
    none = 0,
    move,
    unload,
    attack
};

class Neighbor_hex
{
public:
    Tile_coordinate position;
    Neighbor_use    use{Neighbor_use::none};
};

// How one player plays through a session: the selection, the commands to the selected unit, the orders that go on by
// themselves, and the reports. One command at a time is on its way; until it is answered no other is sent.
class Player_control
{
public:
    using Change_handler = std::function<void(Control_change change)>;

    explicit Player_control(const Tiles& tiles);

    // Takes the view and the result handler of the session; nullptr ends the play.
    // The session must outlive the play or set_session(nullptr).
    void set_session       (Session* session);
    void set_change_handler(Change_handler handler);

    // For a lost connection: the view, the selection and the reports stay, and nothing can be commanded
    void on_session_closed();

    // Selection
    void select_hex (Tile_coordinate position); // again: the next own unit in the hex
    void select_unit(unit_id_t unit);
    void select_next(Search_direction direction);

    // The hex under the pointer of the player; empty when none. The odds of an attack on a visible enemy there follow.
    void set_pointed_hex(std::optional<Tile_coordinate> position);

    // Commands to the selected unit; nothing happens when the player can not command
    void move_selected         (direction_t direction); // or attack, or unload
    void order_selected        (Tile_coordinate target); // the same for a neighbor hex, a move-to for others
    void capture_with_selected (const std::string& name);
    void skip_selected         ();
    void toggle_sentry_selected();
    void cancel_selected_orders();

    // Other commands
    void load          (unit_id_t carrier, unit_id_t unit);
    void set_production(unit_id_t city, unit_t type);
    void rename_city   (unit_id_t city, const std::string& name);
    void end_round     ();
    void resign        (); // also outside the own turn; after the command that is on its way

    [[nodiscard]] auto get_view           () const -> const Player_view*; // nullptr when there is no game
    [[nodiscard]] auto is_connected       () const -> bool; // the session is not closed
    [[nodiscard]] auto is_own_turn        () const -> bool;
    [[nodiscard]] auto can_command        () const -> bool; // on the own turn, when no command is on its way
    [[nodiscard]] auto is_playing         () const -> bool; // in the game, and it is not over
    [[nodiscard]] auto is_busy            () const -> bool; // a command is on its way
    [[nodiscard]] auto get_selected_hex   () const -> std::optional<Tile_coordinate>;
    [[nodiscard]] auto get_selected_unit  () const -> const Unit*;
    [[nodiscard]] auto get_neighbors      () const -> std::span<const Neighbor_hex>;    // of the selected unit
    [[nodiscard]] auto get_move_to_path   () const -> std::span<const Tile_coordinate>; // of the selected unit
    [[nodiscard]] auto get_orders         () const -> const Unit_orders&;
    [[nodiscard]] auto get_waiting_count  () const -> int; // units that can still act, updated with the view and the orders
    [[nodiscard]] auto get_reports        () const -> const Report_log&;
    [[nodiscard]] auto get_message        () const -> const std::string&; // why something did not happen, or empty
    [[nodiscard]] auto get_known_state    () const -> const Game_state&;

    // The odds of the selected unit against the enemies of the last pointed hex that had one, while they are visible; nullptr when none
    [[nodiscard]] auto get_attack_odds    () const -> const Attack_odds*;
    [[nodiscard]] auto get_pointed_odds   () const -> const Attack_odds*; // the same, when the pointer is on that hex

    // What the rules say to a command now; without a connection nobody has the turn
    [[nodiscard]] auto check(const Game_command& command) -> Command_result;

private:
    void on_view      (const Player_view& view);
    void on_result    (uint32_t request, Command_result result);
    void send         (const Game_command& command); // when the player can command
    void send_now     (const Game_command& command);
    void go           (const Unit& unit, Tile_coordinate target);
    void take_steps   ();
    void set_selection(std::optional<Tile_coordinate> position, unit_id_t unit);
    void update_hints (); // what depends on the selection, the view and the orders
    void update_odds  (); // when the pointed hex, the selection or the view changes
    [[nodiscard]] auto has_visible_enemy(Tile_coordinate position) const -> bool;
    void notify       (Control_change change) const;

    const Tiles&   m_tiles;
    Session*       m_session{nullptr};
    Change_handler m_change_handler;

    Known_state                            m_known;
    Enemy_memory                           m_enemies;
    Attack_odds_calculator                 m_odds_calculator;
    Attack_odds                            m_odds;
    bool                                   m_has_odds{false};
    std::optional<Tile_coordinate>         m_pointed_hex;
    std::optional<Tile_coordinate>         m_odds_target; // the last pointed hex with a visible enemy
    Unit_orders                            m_orders;
    Report_log                             m_reports;
    std::string                            m_message;
    std::optional<Tile_coordinate>         m_selected_hex;
    unit_id_t                              m_selected_unit{no_unit_id};
    std::array<Neighbor_hex, direction_count> m_neighbors;
    std::size_t                            m_neighbor_count{0};
    std::vector<Tile_coordinate>           m_path;
    int                                    m_waiting_count {0};

    uint32_t  m_pending_request{0};          // 0 is none
    unit_id_t m_stepping_unit  {no_unit_id}; // the pending command is a step of its move-to order
    bool      m_wants_to_resign{false};

    bool      m_has_view       {false}; // the session has brought its first one

    // Of the last view
    int m_current_player{no_player};
    int m_turn          {0};
    int m_round         {0};
};

} // namespace hextiles

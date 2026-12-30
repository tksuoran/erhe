#pragma once

#include "coordinate.hpp"
#include "game_rules.hpp"
#include "path_search.hpp"
#include "types.hpp"
#include "unit_type.hpp"

#include <cstddef>
#include <limits>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

class Game_state;
class Tiles;
class Unit;

// A move-to order of an agent ends when own units on their way have blocked it so often: turns without a step, and ways that got longer
constexpr int max_blocked_count = 5;

// In the order of the unit ids
enum class Search_direction : unsigned int {
    next = 0,
    previous
};

enum class Order_end_kind : unsigned int {
    arrived = 0,
    near_target, // on the nearest free hex, since the target was taken
    stopped
};

// For the move-to orders of aircraft
enum class Fuel_rule : unsigned int {
    keep_way_back = 0, // stops where the next step would leave too little fuel for the way to an own city or carrier
    may_be_lost
};

// A move-to order that is no more
class Order_end
{
public:
    unit_id_t       unit{no_unit_id};
    Tile_coordinate target;
    Order_end_kind  kind{Order_end_kind::arrived};
    std::string     reason; // why the unit stopped on its way; empty when it arrived
};

// The orders of one unit, to give them again when the player comes back to the game
class Saved_order
{
public:
    unit_id_t                      unit{no_unit_id};
    unit_t                         type{0};
    Tile_coordinate                location;
    bool                           is_skipped  {false};
    bool                           is_on_sentry{false};
    std::optional<Tile_coordinate> target; // of a move-to order of the player; the next ones are of it too
    int                            hit_points     {0};
    int                            terrain_defense{0};
    std::vector<unit_id_t>         near_enemies;

    auto operator==(const Saved_order& other) const -> bool = default;
};

// The unit is there, belongs to the player and stands where it was
[[nodiscard]] auto fits(const Saved_order& order, const Game_state& state, int player) -> bool;

enum class Skip_rule : unsigned int {
    restore = 0,
    drop // the turn is another one
};

// What the player has told its units beyond single commands: the host and the rules know nothing of it
class Unit_orders
{
public:
    void clear(); // the path mode stays

    // For the move-to orders. With avoid_terrain_damage a unit also stops before a step that could destroy it.
    void set_path_mode(Path_mode mode);

    // Skipped units are asked again in each turn
    void start_turn();
    void add_finished_production(Tile_coordinate city); // before the update() of the view that tells of it

    // Finds the units that can move, attack or fire and do not build; state is of a Known_state
    void update(const Tiles& tiles, const Game_state& state, int player);

    // Clears and fills out_orders, in the order of the unit ids. Those of agents (set_move_toward()) are left out.
    void save   (const Game_state& state, int player, std::vector<Saved_order>& out_orders) const;
    void restore(const Game_state& state, int player, std::span<const Saved_order> orders, Skip_rule skip_rule); // those that fit; after update()

    void skip          (unit_id_t unit);
    void set_sentry    (unit_id_t unit);
    void toggle_sentry (unit_id_t unit);
    void wake          (unit_id_t unit); // no longer skipped or on sentry
    void look_at       (unit_id_t city); // the player has seen what a city goes on with
    void set_move_to   (const Game_state& state, unit_id_t unit, Tile_coordinate target, Fuel_rule fuel_rule = Fuel_rule::keep_way_back);

    // Of agents: ends on the nearest free hex when the target is taken, and waits for own units in the way that have an order.
    // For a target that is not explored there is a stage, an explored hex nearer to it, and then the next ones.
    void set_move_toward(const Game_state& state, unit_id_t unit, Tile_coordinate target, std::optional<Tile_coordinate> stage, Fuel_rule fuel_rule = Fuel_rule::keep_way_back);

    void cancel_move_to(unit_id_t unit);
    void stop_move_to  (unit_id_t unit, const std::string& reason); // as cancel_move_to(), with an Order_end

    [[nodiscard]] auto is_skipped     (unit_id_t unit) const -> bool;
    [[nodiscard]] auto is_on_sentry   (unit_id_t unit) const -> bool;
    [[nodiscard]] auto get_move_to    (unit_id_t unit) const -> std::optional<Tile_coordinate>;

    // The unit that the move-to order waits for, or no_unit_id
    [[nodiscard]] auto get_blocker    (unit_id_t unit) const -> unit_id_t;

    // Clears and fills out_units with those that have a move-to order
    void find_moving_units(std::vector<unit_id_t>& out_units) const;

    // The way of the move-to order, up to its stage while the target is not explored; no_way without an order
    [[nodiscard]] auto find_way       (const Tiles& tiles, const Game_state& state, unit_id_t unit, std::vector<Tile_coordinate>& out_path) const -> Path_result;

    // As can_act(), for those that do not build
    [[nodiscard]] auto can_move         (unit_id_t unit) const -> bool;

    // Units that can still move, attack or fire at something and wait for the player
    [[nodiscard]] auto is_waiting       (unit_id_t unit) const -> bool;
    [[nodiscard]] auto get_waiting_count() const -> int;
    [[nodiscard]] auto find_waiting     (unit_id_t from, Search_direction direction) const -> unit_id_t; // wraps around; no_unit_id when none waits

    // The same, and with the own cities that make nothing, or have finished a unit for this turn: next comes to these once, previous goes back to them
    [[nodiscard]] auto find_next        (unit_id_t from, Search_direction direction) const -> unit_id_t;

    // The next step of the move-to orders, never an attack; empty when no unit can take a step now.
    // An order that has arrived or can not go on is removed; out_stop_reason tells why the last one stopped.
    // Each is also an Order_end.
    [[nodiscard]] auto take_step(const Tiles& tiles, const Game_state& state, std::string& out_stop_reason) -> std::optional<Move_command>;

    // Appends the ends since the last call; those of earlier turns are dropped
    void take_ends(std::vector<Order_end>& out_ends);

private:
    enum class Target_rule : unsigned int {
        stop_when_taken = 0,
        go_near
    };

    class Finished_city
    {
    public:
        unit_id_t city      {no_unit_id};
        unit_t    production{Unit_none}; // what it goes on with
        bool      is_seen   {false};
    };

    class Move_to
    {
    public:
        unit_id_t              unit{no_unit_id};
        Tile_coordinate        target;
        Target_rule            rule{Target_rule::stop_when_taken};
        std::vector<unit_id_t> near_enemies; // already known to be next to the unit

        // The least since the order was given, which weigh the ways: weights that only grow keep a unit from going back and forth
        int hit_points     {0};
        int terrain_defense{0};

        // Only when the target was not explored at first
        std::optional<Tile_coordinate> stage; // where it goes until the target is explored

        // Only with go_near
        Fuel_rule                      fuel_rule{Fuel_rule::keep_way_back};
        std::optional<Tile_coordinate> place;                   // where it goes since the target was taken
        std::vector<Tile_coordinate>   given_up;                // the target and the places that were taken; none is tried again
        int                            waiting_move_points{-1}; // with these or fewer no step was possible
        unit_id_t                      blocker{no_unit_id};     // the own unit in the next hex, which is on its way
        Tile_coordinate                blocker_hex;
        int                            blocked_count{0};        // see max_blocked_count
        std::size_t                    blocked_length{std::numeric_limits<std::size_t>::max()}; // of the way through moving units
    };

    enum class Way_kind : unsigned int {
        free = 0,
        through_moving_units
    };

    enum class Step : unsigned int {
        take = 0,
        wait, // for move points
        stop,
        stop_near_target
    };

    enum class Waiting_filter : unsigned int {
        units = 0,
        units_and_cities
    };

    [[nodiscard]] auto find_waiting(unit_id_t from, Search_direction direction, Waiting_filter filter) const -> unit_id_t;
    [[nodiscard]] static auto get_searched_move_points(const Move_to& order) -> int; // waiting_move_points before the next search
    [[nodiscard]] auto find_next_stage(const Tiles& tiles, const Game_state& state, const Unit& unit, Move_to& order, Way_kind kind) const -> bool; // false when none is nearer
    [[nodiscard]] auto find_next_place(const Tiles& tiles, const Game_state& state, const Unit& unit, Move_to& order) const -> bool; // false when it stands on the nearest one
    [[nodiscard]] auto find_order_path(const Tiles& tiles, const Game_state& state, const Unit& unit, const Move_to& order, Way_kind kind, std::vector<Tile_coordinate>& out_path) const -> Path_result;
    [[nodiscard]] auto find_way_through_moving_units(const Tiles& tiles, const Game_state& state, const Unit& unit, Move_to& order) -> bool; // fills m_path
    [[nodiscard]] static auto can_wait_for_units(const Tiles& tiles, const Unit& unit, const Move_to& order) -> bool;
    [[nodiscard]] auto is_waiting_for_blocker(const Game_state& state, const Move_to& order) const -> bool;
    [[nodiscard]] auto waits_for(unit_id_t unit, unit_id_t other) const -> bool; // through the chain of blockers
    [[nodiscard]] auto get_way_kind(const Tiles& tiles, const Unit& unit, const Move_to& order) const -> Way_kind; // of the first search
    [[nodiscard]] auto describe_no_way(const Tiles& tiles, const Game_state& state, const Unit& unit, const Move_to& order) const -> std::string; // empty when nothing is in the way
    [[nodiscard]] auto must_stop_before(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate position) const -> bool;
    [[nodiscard]] auto loses_way_back(const Tiles& tiles, const Game_state& state, const Unit& unit, Tile_coordinate position) -> bool; // it has one now and not after the step
    [[nodiscard]] auto describe_last_stage(const Tiles& tiles, const Game_state& state, const Unit& unit, const Move_to& order, Path_result path_result) -> std::string;
    [[nodiscard]] auto can_follow_path(const Tiles& tiles, const Game_state& state, const Unit& unit, Path_result path_result) const -> bool;
    [[nodiscard]] auto move_behind_blocker(std::size_t index, std::size_t& move_count) -> bool; // true when it was moved
    [[nodiscard]] auto plan_step(const Tiles& tiles, const Game_state& state, Move_to& order, Tile_coordinate& out_target, std::string& out_stop_reason) -> Step;

    Path_mode                    m_path_mode{Path_mode::fewest_move_points};
    std::vector<unit_id_t>       m_skipped;
    std::vector<unit_id_t>       m_sentries;
    std::vector<unit_id_t>       m_can_act;      // in the order of the ids, also those that do not wait
    std::vector<unit_id_t>       m_idle_cities;  // in the order of the ids
    std::vector<Finished_city>   m_finished_cities;
    std::vector<Tile_coordinate> m_finished_hexes; // of cities, for the next update()
    bool                         m_is_turn_start{false}; // the next update() finds the finished cities
    std::vector<unit_id_t>       m_can_move;     // those of them that can do more than fire
    std::vector<Move_to>         m_move_tos;
    std::vector<Order_end>       m_ends;
    std::vector<Tile_coordinate> m_path;         // scratch
    std::vector<unit_id_t>       m_near_enemies; // scratch
    std::vector<Tile_coordinate> m_fire_targets; // scratch
    std::vector<Tile_coordinate> m_places;       // scratch
    Return_map                   m_return_map;   // scratch
    std::vector<unit_id_t>       m_carried;      // own units that were carried at the last update, in the order of the ids
    std::vector<unit_id_t>       m_was_carried;  // scratch
};

// The unit can move to or attack a neighbor hex now; cities and carried units can not
[[nodiscard]] auto can_act(const Tiles& tiles, const Game_state& state, const Unit& unit) -> bool;

// The hexes with enemies that the unit can fire at now, each once; state is of a Known_state. Clears and fills out_targets.
void find_fire_targets(const Tiles& tiles, const Game_state& state, const Unit& unit, std::vector<Tile_coordinate>& out_targets);

// Rule R21: the explored hexes in range without anyone that the player sees, for a unit that can fire now. Clears and fills out_hexes.
void find_other_fire_hexes(const Tiles& tiles, const Game_state& state, const Unit& unit, std::vector<Tile_coordinate>& out_hexes);

} // namespace power_deluxe

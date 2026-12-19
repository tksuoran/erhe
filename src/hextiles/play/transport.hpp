#pragma once

#include "coordinate.hpp"
#include "game_rules.hpp"
#include "transport_planner.hpp"
#include "types.hpp"

#include <optional>
#include <string>
#include <vector>

namespace hextiles {

class Tiles;

// Why a transport has no command now and goes on in the next round
enum class Transport_wait : unsigned int {
    none = 0,
    units_on_their_way,    // to the carrier
    carrier_on_its_way,    // to the units, to the place to land, or home
    loading_limit,         // of rule R11
    refueling,
    place_taken,           // an own unit stands in the place to load or to land, or in the way
    landed_units_on_their_way
};

enum class Transport_end : unsigned int {
    none = 0,
    arrived,         // a unit is in the target, or next to it when somebody else is there; the others are as near as they can
    units_lost,
    carrier_lost,    // before all units were ashore
    closed,          // Transport::get_obstacle() tells why the rest of the way is
    way_blocked,     // units ashore can not come to the target, or nobody can come to the carrier
    takes_too_long
};

[[nodiscard]] auto c_str(Transport_wait wait) -> const char*;
[[nodiscard]] auto c_str(Transport_end end) -> const char*;

// Exactly one of the three is there
class Transport_step
{
public:
    std::optional<Game_command> command;
    Transport_wait              wait{Transport_wait::none};
    Transport_end               end {Transport_end::none};
};

// What a transport does with the units that it has set down
enum class Landed_units : unsigned int {
    go_to_target = 0,
    are_free // somebody else moves them
};

// Brings units to a target with one own carrier, over as many rounds and trips as it takes (doc/hextiles.md "Transport")
class Transport
{
public:
    Transport(
        const Tiles&                  tiles,
        unit_id_t                     carrier,
        const std::vector<unit_id_t>& units,
        Tile_coordinate               target,
        double                        max_risk,
        Landed_units                  landed_units = Landed_units::go_to_target
    );

    // In the own round: the next command, or why there is none. The planner has the state after the last command.
    [[nodiscard]] auto next(Transport_planner& planner) -> Transport_step;

    // The host refused the last command
    void on_refused(Transport_planner& planner);

    [[nodiscard]] auto get_end        () const -> Transport_end;
    [[nodiscard]] auto get_obstacle   () const -> Transport_obstacle;
    [[nodiscard]] auto get_text       () const -> std::string;                   // what it waits for, or why it has ended
    [[nodiscard]] auto get_plan       () const -> const Transport_plan&;         // the last one
    [[nodiscard]] auto get_left_behind() const -> const std::vector<unit_id_t>&; // units that were not carried, after the end also those that are still aboard
    [[nodiscard]] auto needs_carrier  () const -> bool;                          // false when it can do something else, though units are still on their way
    [[nodiscard]] auto has_member     (unit_id_t unit) const -> bool;            // false for units that are free again

private:
    enum class Phase : unsigned int {
        gathering = 0,
        carrying,
        going_home, // an aircraft
        done        // the carrier is free
    };

    enum class Member_state : unsigned int {
        waiting = 0,
        aboard,
        landed
    };

    class Member
    {
    public:
        unit_id_t                    unit{no_unit_id};
        Member_state                 state{Member_state::waiting};
        std::vector<Tile_coordinate> path;           // what is left of it
        int                          path_revision{-1};
        bool                         is_settled{false}; // ashore, and as near as it can come while nobody moves
    };

    // What became of an attempt to move a unit
    enum class Move_result : unsigned int {
        command = 0,
        no_move_points,
        there,
        stands // it can not come nearer
    };

    void update_members(const Game_state& state);
    void start_round   (const Game_state& state);
    void close         (const Game_state& state, Transport_obstacle obstacle);
    void fail          (const Game_state& state, Transport_end end);
    void leave_behind  (Member_state state);
    void clear_paths   ();
    void finish        (const Game_state& state);

    [[nodiscard]] auto next_of_landed  (Transport_planner& planner, Transport_step& out_step) -> bool; // false when nobody has anything to do or to wait for
    [[nodiscard]] auto next_of_carrier (Transport_planner& planner, Transport_step& out_step) -> bool;
    [[nodiscard]] auto gather          (Transport_planner& planner, Transport_step& out_step) -> bool;
    [[nodiscard]] auto carry           (Transport_planner& planner, Transport_step& out_step) -> bool;
    [[nodiscard]] auto go_home         (Transport_planner& planner, Transport_step& out_step) -> bool;
    [[nodiscard]] auto refuel          (Transport_planner& planner, Transport_step& out_step) -> bool; // closes the transport when that does not help
    [[nodiscard]] auto unload          (Transport_planner& planner, const Unit& carrier, Transport_step& out_step) -> bool;
    [[nodiscard]] auto move_waiting    (Transport_planner& planner, Transport_step& out_step) -> bool; // those for the next trip
    [[nodiscard]] auto leave_unreachable(Transport_planner& planner) -> bool; // false when nobody is left
    [[nodiscard]] auto make_plan       (Transport_planner& planner) -> bool;
    [[nodiscard]] auto move_member     (Transport_planner& planner, Member& member, Transport_step& out_step) -> Move_result;
    [[nodiscard]] auto step_carrier    (Transport_planner& planner, Transport_step& out_step) -> Move_result; // along m_carrier_path
    [[nodiscard]] auto find_unit       (const Game_state& state, unit_id_t id) const -> const Unit*; // own, and no city
    [[nodiscard]] auto count           (Member_state state) const -> int;
    [[nodiscard]] auto give            (const Game_command& command, Tile_coordinate hex, Transport_step& out_step) -> bool;
    [[nodiscard]] auto wait_for        (Transport_wait wait, Transport_step& out_step) -> bool;

    const Tiles&           m_tiles;
    unit_id_t              m_carrier;
    Tile_coordinate        m_target;
    double                 m_max_risk;
    Landed_units           m_landed_units;
    int                    m_player{no_player};
    std::vector<Member>    m_members;
    std::vector<unit_id_t> m_left_behind;
    Phase                  m_phase{Phase::gathering};
    Transport_plan         m_plan;
    bool                   m_is_refueling{false};

    // The end of the part of the carrier, while landed units or the aircraft itself still go on
    Transport_end      m_failure {Transport_end::none};
    Transport_end      m_end     {Transport_end::none};
    Transport_obstacle m_obstacle{Transport_obstacle::none};
    Transport_wait     m_wait    {Transport_wait::none};

    int  m_turn          {0};
    int  m_round         {0};
    int  m_round_count   {0};
    int  m_round_limit   {0};
    int  m_idle_rounds   {0}; // one after another without a command
    bool m_has_acted     {false};
    bool m_was_refueled  {false}; // in this round, which is no idle one
    bool m_must_plan     {true};
    bool m_has_arrived   {false};
    int  m_refused_count {0};
    int  m_carrier_path_revision{-1};

    Tile_coordinate              m_command_hex;
    std::vector<Tile_coordinate> m_carrier_path;
    std::vector<Tile_coordinate> m_path;     // scratch
    std::vector<Unit>            m_units;    // scratch
    std::vector<unit_id_t>       m_mates;    // scratch
    std::vector<Transport_carrier> m_carriers; // scratch
};

} // namespace hextiles

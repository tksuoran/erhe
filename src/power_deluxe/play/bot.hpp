#pragma once

#include "attack_valuation.hpp"
#include "bot_settings.hpp"
#include "bridge_planner.hpp"
#include "coordinate.hpp"
#include "crossing.hpp"
#include "delay_valuation.hpp"
#include "enemy_memory.hpp"
#include "game_rules.hpp"
#include "known_state.hpp"
#include "production_demands.hpp"
#include "production_planner.hpp"
#include "random.hpp"
#include "region_map.hpp"
#include "route_planner.hpp"
#include "siege.hpp"
#include "types.hpp"
#include "unit_type.hpp"
#include "way_traffic.hpp"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <utility>
#include <vector>

namespace power_deluxe {

class Player_view;
class Tiles;

// The scouts of a Bot, with Scout_policy::fast_and_far
class Scout_counts
{
public:
    int recruited{0};
    int lost     {0};
};

// Plays one seat from its Player_view only (doc/power_deluxe.md "Bot"). Decides one command at a time.
class Bot
{
public:
    Bot(const Tiles& tiles, uint64_t seed, int player, const Bot_settings& settings = Bot_settings{});

    // Once for each view that arrives, also during the turns of the others, before next_command() gets it
    void on_view(const Player_view& view);

    // The next command of the own turn; End_round_command when nothing useful is left
    [[nodiscard]] auto next_command(const Player_view& view) -> Game_command;

    // The answer to the command that next_command() gave; a refused command makes its unit done for the turn
    void on_result(Command_result result);

    // With Demand_policy::by_plan, as filled in the last own turn
    [[nodiscard]] auto get_production_demands() const -> const Production_demands&;

    // With Siege_policy::groups (bot_siege.cpp)
    [[nodiscard]] auto get_sieges     () const -> const std::vector<Siege_group>&;
    [[nodiscard]] auto get_siege_counts() const -> const Siege_counts&;

    // With Scout_policy::fast_and_far (bot_scouts.cpp)
    [[nodiscard]] auto get_scouts      () const -> const std::set<unit_id_t>&;
    [[nodiscard]] auto get_scout_counts() const -> const Scout_counts&;

private:
    enum class Goal_kind : unsigned int {
        capture = 0,
        enemy,
        explore,
        patrol
    };

    class Goal
    {
    public:
        Goal_kind       kind  {Goal_kind::patrol};
        Tile_coordinate target;
        int             serial{0};
    };

    // Where a unit goes to attack the target: next to it, or to a hex to fire from
    class Approach
    {
    public:
        Tile_coordinate target;
        Attack_kind     kind{Attack_kind::close};
        Tile_coordinate hex; // of a ranged attack
    };

    // An attack or a shot that is possible now, or the change of mode that comes before it
    class Planned_attack
    {
    public:
        double       value{0.0};
        unit_id_t    unit {no_unit_id};
        Game_command command;
    };

    // The last change of the mode of a unit that the bot made
    class Mode_change
    {
    public:
        Unit_mode       mode  {Unit_mode::normal};
        int             serial{0}; // of the turn
        Tile_coordinate location;
        int             wait  {0}; // turns until the next change in the same hex
    };

    // The last fortress that a unit began because it waited
    class Digging
    {
    public:
        Tile_coordinate location;
        int             serial{0}; // of the turn
    };

    // Where a scout goes in the turn
    class Scout_target
    {
    public:
        Tile_coordinate target;
        int             serial{0}; // of the turn
    };

    class Road_site
    {
    public:
        double          value{0.0};
        Tile_coordinate location;
    };

    // A type that a city makes for a demand, kept while the plan is filled
    class Production_choice
    {
    public:
        unit_id_t     city    {no_unit_id};
        Demand_need   need    {Demand_need::type};
        Demand_source source  {Demand_source::other};
        Building      building{Building::none};
        unit_t        type    {Unit_none};
    };

    // The plans of the bot answer for the production plan (bot_production.cpp)
    class Production_chooser : public IProduction_chooser
    {
    public:
        explicit Production_chooser(Bot& bot);

        auto choose (const Unit& city, const Production_demand& demand) -> unit_t override;
        auto accepts(const Unit& city, const Production_demand& demand) -> bool override;

    private:
        Bot& m_bot;
    };

    enum class Production_goal : unsigned int {
        capture = 0, // types that can take a city
        any
    };

    void start_turn         (const Player_view& view);
    void scan_map           ();
    auto end_round          () -> Game_command;
    auto next_production    () -> std::optional<Game_command>;
    auto decide             (const Unit& unit) -> std::optional<Game_command>;
    auto attack_nearest     (const Unit& unit, const Unit_type& type) -> std::optional<Move_command>;
    auto step_next_to       (const Unit& unit, Tile_coordinate enemy_location) -> std::optional<Move_command>;
    auto plan_goal_step     (const Unit& unit, Goal_kind first, Goal_kind last) -> std::optional<Move_command>;
    auto step_along         (const Unit& unit, Tile_coordinate target) -> std::optional<Move_command>; // home when the fuel would not last
    auto step_home          (const Unit& unit) -> std::optional<Move_command>;
    auto get_goal           (const Unit& unit, Goal_kind first, Goal_kind last) -> std::optional<Goal>;
    void forget_goal        (const Unit& unit, Tile_coordinate target);
    void prune_goals        ();                                                   // once in a turn, with Goal_policy::pursued
    void gather             (const Unit& unit, Goal_kind kind, std::vector<Tile_coordinate>& out_hexes);
    auto pick               (const Unit& unit, Goal_kind kind) -> Tile_coordinate; // from m_candidates
    void sort_by_way        (const Unit& unit);                                    // m_candidates, the nearest first; by Target_policy
    auto is_step_refused    (const Unit& unit, Tile_coordinate position) const -> bool; // the terrain could destroy it
    auto find_way_home      (const Unit& unit) -> bool;                            // in m_path; by Home_policy
    auto must_turn_back     (const Unit& unit, Tile_coordinate position, int fuel) -> bool; // that it has at the position
    auto choose_production  (const Unit& city, Production_goal goal) -> unit_t;
    auto choose_by_need     (const Unit& city) -> unit_t;

    // Production by plan, with Demand_policy::by_plan (bot_production.cpp)
    void plan_production    ();                                                   // once in a turn
    void state_defense_demands  ();
    void state_transport_demands();
    void state_capture_demands  ();
    void state_builder_demands  ();
    void state_siege_demands    ();
    void state_scout_demands    ();
    auto choose_by_plan     (const Unit& city) -> unit_t;
    auto choose_for_demand  (const Unit& city, const Production_demand& demand) -> unit_t;
    auto accepts_demand     (const Unit& city, const Production_demand& demand) const -> bool;
    auto find_scout_ship    (const Unit& city) const -> unit_t;
    auto find_builder_type  (const Unit* city, Building building) const -> unit_t; // the first one of the technology, that the city can make when given
    auto has_city_defender  (const Unit& city) const -> bool;
    auto has_garrison       (const Unit& city) const -> bool;                     // a defender that stays
    auto keeps_garrisons    () const -> bool;                                     // by Garrison_policy
    auto is_guard           (const Unit_type& type) const -> bool;                // strikes for a city and builds nothing, so it can stay
    auto has_land_to_explore() -> bool;                                           // beside unknown hexes, where land units of an own city walk to

    // With Attack_policy::oracle (bot_attack.cpp)
    auto next_attack        () -> std::optional<Game_command>; // or shot; sets m_pending_unit
    auto decide_by_value    (const Unit& unit, const Unit_type& type) -> std::optional<Game_command>;
    auto plan_approach      (const Unit& unit) -> std::optional<Approach>;        // to the target worth going to
    auto value_approach     (const Unit& unit, Tile_coordinate target, Attack_kind kind) -> double; // of the group; 0 when it does not pay
    auto get_way_turns      (const Unit& unit, Tile_coordinate target) -> std::optional<int>; // to the best hex next to it
    auto find_firing_hex    (const Unit& unit, Tile_coordinate target, Gun_position_policy policy) -> std::optional<Tile_coordinate>;
    auto get_gun_position   (const Unit& unit, Tile_coordinate target) const -> Gun_position_policy; // the setting for siege guns at cities, else nearest
    auto is_known_to_be_at  (const Unit& unit, Tile_coordinate target) const -> bool; // an enemy that the unit could fire at
    auto can_fire_from      (const Unit& unit, Tile_coordinate position) -> bool; // and no enemy is next to it
    auto fires              (const Unit_type& type) const -> bool;
    auto value_attack       (Tile_coordinate target) -> std::optional<Planned_attack>; // of everyone who can attack it now
    auto value_mode_changes (Tile_coordinate target, double least_value) -> std::optional<Planned_attack>; // one of them changes its mode before
    auto get_planned        (const Unit& unit) const -> Unit;                     // in the other mode when it is m_changed_unit
    auto get_approach_mode  (const Unit_type& type) const -> Unit_mode;           // in which it attacks after it has moved
    void gather_attack_targets();                                                 // to m_targets
    void add_attackers_near (Tile_coordinate target);                             // to m_attackers and m_forces
    void add_shooters       (Tile_coordinate target);                             // the same
    auto can_come_next_to   (const Unit& unit, Tile_coordinate target) -> bool;
    auto is_threatened      (const Unit& unit) -> bool;                           // an enemy near would win against it
    auto is_needed_in_city  (const Unit& unit) const -> bool;
    auto has_enemy_within   (Tile_coordinate position, int distance) const -> bool; // cities not counted
    auto can_attack_now     (const Unit& unit, Tile_coordinate target) const -> bool;
    auto get_worth          (const Unit& unit) const -> double;
    void add_remembered     (Tile_coordinate location, Force& out_force) const;
    void add_own            (Tile_coordinate location, Force& out_force) const;
    void add_one            (const Unit& unit, terrain_t terrain, Force& out_force) const;

    // Hiding, disbanding and damaging terrain (bot_features.cpp)
    auto next_rise          () -> std::optional<Game_command>;                    // before the moves
    auto next_hiding        () -> std::optional<Game_command>;                    // after the moves
    auto next_disbanding    () -> std::optional<Game_command>;
    auto next_shelling      (const Player_view& view) -> std::optional<Game_command>; // with the shots that are left
    auto change_mode        (const Unit& unit) -> Game_command;                   // to the other one
    auto can_change_mode    (const Unit& unit) const -> bool;                     // and has not done so lately
    auto must_dive_before   (const Unit& unit, const Game_command& command) -> bool;
    auto is_in_danger       (const Unit& unit, Tile_coordinate position, int remembered_turns) -> bool; // an enemy can come and would win against it in normal mode
    auto get_threat         (const Unit& unit, Tile_coordinate position, terrain_t terrain, int remembered_turns) -> double; // the best attack of one enemy
    auto is_safer_hidden    (const Unit& unit) -> bool;                           // than on open land; a dived unit takes its cover along
    auto is_watching        (const Unit& unit) const -> bool;                     // the only one who sees an enemy that an own unit can fire at
    auto count_free_places  () const -> int;
    auto is_dispensable     (const Unit& unit, int capturer_count) const -> bool;
    auto is_refilled_soon   (const Unit& unit, const Unit_type& type) -> bool;
    auto is_bridge          (Tile_coordinate position) const -> bool;
    void start_delays       ();

    // Building (bot_building.cpp)
    auto next_paving        () -> std::optional<Game_command>;                    // a road or a plain under an own unit
    auto next_digging       () -> std::optional<Game_command>;                    // after the moves
    auto next_work          (const Unit& unit, const Unit_type& type) -> std::optional<Game_command>; // of a builder
    auto next_road_step     (const Unit& unit) -> std::optional<Game_command>;
    auto next_bridge_step   (const Unit& unit) -> std::optional<Game_command>;
    auto is_busy_building   (const Unit& unit) const -> bool;                     // at a bridge
    auto is_digging_in      (const Unit& unit) -> bool;
    auto must_raze_before   (const Unit& unit, const Game_command& command) const -> bool;
    auto choose_builder     (const Unit& city) -> unit_t;                         // Unit_none when there is no work for one
    auto count_road_builders_wanted() const -> int;
    auto is_first_of        (const Unit& unit, Building building, int count) const -> bool; // of the own units that can build it
    auto get_saved_move_points(Tile_coordinate position, Building building) const -> int;   // by a road or a plain
    void start_traffic      ();                                                   // once in a turn

    // Crossing water (bot_transport.cpp)
    auto next_crossing      () -> std::optional<Game_command>;                    // of a transport; asks the planner one question
    auto retry_crossings    () -> std::optional<Game_command>;                    // at the end of the turn, when others have made room
    auto next_of_expeditions(std::size_t count) -> std::optional<Game_command>;   // asks so many of them
    void on_crossing_result (Command_result result);
    void start_crossings    ();                                                   // once in a turn
    void update_order       ();
    void find_ports         ();
    void collect_cargo      ();                                                   // units that have nothing to do on their land
    void collect_options    ();
    void add_sink_options   (std::size_t source, Tile_coordinate port, std::size_t sink, const std::vector<unit_id_t>& units);
    auto has_crossing_question() const -> bool;
    void ask_about_option   ();
    void keep_nearest_carriers(Tile_coordinate start);
    void ask_for_carrier    ();
    void launch             (const Crossing_option& option, const Transport_plan& plan, Tile_coordinate target);
    void set_free           (Expedition& expedition);                             // the units that the transport does not need any more
    auto choose_overseas    (const Unit& city) -> unit_t;                         // a carrier, a scout or cargo; Unit_none for none of them
    auto choose_cargo       (const Unit& city) -> unit_t;
    auto find_cheap_capturer(Tile_coordinate city) const -> unit_t;
    auto needs_capturer     (const Unit& city, std::ptrdiff_t capturer_count) -> bool;
    auto is_landing_expected(const Unit& city) const -> bool;
    auto decide_at_port     (const Unit& unit, bool& out_is_decided) -> std::optional<Game_command>; // idle carriers, and units that wait for one
    auto pick_unknown_sea   (const Unit& unit) const -> Tile_coordinate;          // from m_candidates
    auto is_transport       (const Unit_type& type) const -> bool;                // carries land units
    auto is_kept_transport  (const Unit_type& type) const -> bool;                // not disbanded
    auto is_assigned        (unit_id_t unit) const -> bool;                       // to a transport
    auto is_short_of_land_units() const -> bool;
    auto get_crossing_risk  () const -> double;
    auto is_crowded         () const -> bool;                                     // so near to the unit limit that a loss makes room
    auto is_free_cargo      (unit_id_t id, unit_id_t carrier) const -> bool;      // aboard the carrier, or of none
    auto get_enemy_worth    (const Land_region& region) const -> double;
    auto is_source          (const Land_region& region) const -> bool;            // has more units than it needs
    auto is_sink            (const Land_region& region) const -> bool;            // has cities to take
    auto is_port            (Tile_coordinate city) const -> bool;
    auto find_port          (std::size_t source) const -> std::optional<Tile_coordinate>;
    auto is_colony          (std::size_t region) const -> bool;                   // over water from more of the own cities
    auto count_capturers_wanted(const Land_region& region) const -> int;
    auto is_city_field        (Tile_coordinate position) const -> bool;
    auto next_field_step      (const Unit& unit) -> std::optional<Game_command>;
    auto count_transports   (Transport_kind kind) const -> int;
    auto count_wanted_transports() const -> int;
    auto get_threat_at      (Tile_coordinate target) const -> double;             // the enemies around it, in production time
    auto get_unit_worth     (const std::vector<unit_id_t>& units) const -> double;

    // Carriers as air bases (bot_carriers.cpp)
    auto is_air_base        (const Unit_type& type) const -> bool;               // with Carrier_policy::air_base
    auto can_take_off_from  (const Unit& carrier, const Unit_type& type) const -> bool;
    auto find_strike_target (const Unit& aircraft, Tile_coordinate from) const -> std::optional<Tile_coordinate>;
    auto next_launch        () -> std::optional<Game_command>;                    // before the attacks
    auto next_boarding      () -> std::optional<Game_command>;                    // after the moves
    auto has_aircraft_out   (const Unit& carrier) const -> bool;
    auto find_carrier_to_join(const Unit& aircraft) const -> std::optional<Tile_coordinate>;
    auto find_station       (const Unit& carrier) -> std::optional<Tile_coordinate>; // m_routes is of the carrier
    auto decide_air_base    (const Unit& carrier, bool& out_is_decided) -> std::optional<Game_command>;
    auto choose_air_base    (const Unit& city) -> unit_t;                         // Unit_none for none

    // Siege groups (bot_siege.cpp)
    void update_sieges      ();                                                   // once in a turn
    void end_siege          (std::size_t index, int Siege_counts::* count, int blocked_turns);
    void start_siege        ();
    void recruit            (Siege_group& group);
    void carry_guns         (Siege_group& group);
    auto is_ready           (const Siege_group& group) -> bool;
    auto is_gathered        (const Siege_group& group, const Unit& unit) const -> bool;
    auto find_siege         (unit_id_t unit) const -> const Siege_group*;
    auto find_siege_member  (unit_id_t unit) const -> const Siege_member*;
    auto is_free_for_siege  (const Unit& unit) const -> bool;
    auto get_siege_role     (const Unit_type& type) const -> std::optional<Siege_role>;
    auto get_garrison_cost  (Tile_coordinate city) const -> double;
    auto can_ring           (Tile_coordinate city) const -> bool;                 // a land unit can stand next to it (rule R23)
    auto find_gather_hex    (Tile_coordinate city, Tile_coordinate home) -> std::optional<Tile_coordinate>;
    auto find_nearest_city  (Tile_coordinate position) const -> const Unit*;      // own
    auto find_siege_carrier () const -> unit_t;                                   // a type that carries guns and unloads anywhere
    auto get_member_worth   (const Unit& unit) const -> double;
    auto decide_siege       (const Unit& unit, bool& out_is_decided) -> std::optional<Game_command>;
    auto step_to_ring       (const Unit& unit, const Siege_group& group) -> std::optional<Game_command>;
    auto is_kept_back       (const Unit_type& type) const -> bool;                // a siege gun with Gun_use_policy::kept_back
    auto find_gun_wait_hex  (const Unit& unit, const Siege_group& group) -> std::optional<Tile_coordinate>;
    auto wait_for_siege     (const Unit& unit, const Siege_group& group) -> std::optional<Game_command>; // at the gathering place
    auto step_to_free_city  (const Unit& unit) -> std::optional<Move_command>;    // an empty city next to the unit that no enemy reaches
    auto is_out_of_sight    (Tile_coordinate position) const -> bool;             // of every remembered enemy, and out of its reach
    auto is_staging         () const -> bool;                                     // Staging_policy::out_of_sight
    void update_ring_turns  (Siege_group& group);

    // Scouts (bot_scouts.cpp)
    void update_scouts      ();                                                   // once in a turn
    auto count_scouts_wanted() const -> int;
    auto decide_scout       (const Unit& unit, bool& out_is_decided) -> std::optional<Game_command>;
    auto find_scout_target  (const Unit& unit) -> std::optional<Tile_coordinate>; // m_routes is of the unit
    auto find_expected_enemy(Tile_coordinate position) const -> std::optional<Tile_coordinate>;
    auto get_seen_turn      (Tile_coordinate position) const -> int;              // 0 for never
    auto is_threatened_at   (const Unit& unit, Tile_coordinate position) -> bool;
    void note_seen          (const Player_view& view);

    // Escorts (bot_escorts.cpp)
    auto is_warship         (const Unit_type& type) const -> bool;
    void update_escorts     ();                                                   // once in a turn
    auto decide_escort      (const Unit& unit, bool& out_is_decided) -> std::optional<Game_command>;

    auto find_home          (const Unit& unit) const -> std::optional<Tile_coordinate>;
    auto is_goal_valid      (const Unit& unit, const Goal& goal) const -> bool;
    auto is_blacklisted     (unit_id_t unit, Tile_coordinate target) -> bool;
    auto is_claimed         (unit_id_t unit, Goal_kind kind, Tile_coordinate target) const -> bool;
    auto is_frontier        (Tile_coordinate position) const -> bool;
    auto can_enter_terrain  (const Unit_type& type, Tile_coordinate position) const -> bool;
    auto has_enemy_at       (Tile_coordinate position) const -> bool;
    auto is_capture_target  (Tile_coordinate position) const -> bool;
    auto count_capture_targets() -> int;

    const Tiles& m_tiles;
    int          m_player;
    uint32_t     m_aircraft_bits{0}; // the move types of the aircraft
    Bot_settings m_settings;
    Random       m_random;
    Known_state  m_known;
    Enemy_memory m_enemies;

    Region_map         m_regions;    // as at the start of the turn
    Attack_valuation   m_valuation;
    Production_planner m_production;
    Route_planner      m_routes;     // of the unit that decides
    Delay_valuation    m_delays;
    Way_traffic        m_traffic;
    Bridge_planner     m_bridge_planner;
    Crossings          m_crossings;

    // The last own turn that on_view() has seen
    int m_seen_turn{0};

    bool m_has_met_enemy{false}; // a view has shown a unit or city of another player

    // Of the turn
    int                          m_turn         {0};
    int                          m_serial       {0}; // of the turn, for the goals
    bool                         m_turn_over   {true};
    int                          m_command_count{0};
    int                          m_command_limit{0};
    bool                         m_scan_valid   {false};
    std::set<unit_id_t>          m_done_units;
    std::set<unit_id_t>          m_produced_cities;
    std::set<unit_id_t>          m_refused_units;
    std::set<unit_id_t>          m_seen_enemies;             // enemies do not move in the own turn, so they are still there
    std::set<unit_id_t>          m_exposed_units;            // those that were asked whether they hide, and did not
    bool                         m_is_rising_over    {false};
    bool                         m_is_disbanding_over{false};
    bool                         m_is_shelling_over  {false};
    std::vector<Tile_coordinate> m_frontier;
    std::vector<Tile_coordinate> m_city_hexes;
    std::vector<Tile_coordinate> m_bridges;
    std::set<unit_id_t>          m_waiting_units;            // found nothing to do
    std::set<unit_id_t>          m_asked_aboard;             // aircraft on a carrier, whether they take off
    std::set<unit_id_t>          m_asked_boarding;           // aircraft, whether they go aboard
    std::set<unit_id_t>          m_launched_carriers;        // that stay for their aircraft
    bool                         m_has_traffic       {false};
    std::vector<Road_site>       m_road_sites;
    double                       m_road_value        {0.0};  // of all of them

    // Of the game
    std::map<unit_id_t, Goal>                           m_goals;
    int                                                 m_goal_serial{0}; // of the turn when m_goals was pruned
    std::map<std::pair<unit_id_t, Tile_coordinate>, int> m_blacklist;   // goals with no way, and the turn
    std::map<unit_id_t, Mode_change>                    m_mode_changes;
    std::map<Tile_coordinate, int>                      m_shells;      // shots at the terrain of a hex

    std::map<unit_id_t, Digging>                        m_diggings;
    std::map<unit_id_t, unit_id_t>                      m_escorts;     // the escort of each protected ship
    int                                                 m_escort_serial{0}; // of the turn when m_escorts was updated
    std::vector<unit_id_t>                              m_protected;   // scratch
    std::optional<Bridge_project>                       m_bridge;
    int                                                 m_bridge_serial {0};
    int                                                 m_builder_serial{0}; // when a city chose one
    Production_demands                                  m_demands;       // the production plan
    int                                                 m_demand_serial{0}; // of the turn when it was filled
    std::vector<Production_choice>                      m_choices;       // scratch, of m_demands
    std::vector<Tile_coordinate>                        m_capture_places; // scratch, cities to take that no capturer goes to
    std::vector<Tile_coordinate>                        m_free_capturers; // scratch, capturers without such a city
    std::vector<int>                                    m_home_regions;   // scratch, the land of the own cities
    std::vector<Siege_group>                            m_sieges;
    Siege_counts                                        m_siege_counts;
    std::map<Tile_coordinate, int>                      m_siege_blocks;  // targets left alone until the turn
    int                                                 m_siege_serial{0}; // of the turn when the groups were updated
    std::vector<std::pair<unit_id_t, Tile_coordinate>>  m_ring_claims;   // of the turn, the neighbor hex of a city that a member goes to
    std::vector<std::pair<double, unit_id_t>>           m_recruits;      // scratch, by distance
    std::set<unit_id_t>                                 m_scouts;
    std::map<unit_id_t, Scout_target>                   m_scout_targets;
    Scout_counts                                        m_scout_counts;
    int                                                 m_scout_serial{0}; // of the turn when the scouts were updated
    std::vector<int>                                    m_seen_turns;    // of each hex, the last turn that an own view showed it
    int                                                 m_seen_width{0};
    std::vector<std::pair<double, Tile_coordinate>>     m_scout_candidates; // scratch

    // Of the command that is on its way
    unit_id_t m_pending_unit{no_unit_id};
    bool      m_pending_end {false};

    unit_id_t m_changed_unit{no_unit_id}; // while an attack is valued

    std::vector<Tile_coordinate> m_path;       // scratch
    std::vector<Tile_coordinate> m_candidates; // scratch
    std::vector<Tile_coordinate> m_targets;    // scratch
    std::vector<std::pair<uint64_t, Tile_coordinate>> m_ways; // scratch, by the weight of the way
    std::vector<Force>           m_forces;     // scratch
    std::vector<Attacker>        m_attackers;  // scratch
    std::vector<unit_id_t>       m_attacker_ids; // scratch, of m_attackers
    Force                        m_target;     // scratch
    std::vector<unit_id_t>       m_changeable; // scratch, units that can change their mode now
    std::vector<const Unit*>     m_waiting_cities;  // scratch
    std::vector<double>          m_product_values;  // scratch, of the waiting cities
    std::vector<std::optional<double>> m_bridge_delays; // scratch, of m_candidates
    Travelers                    m_enemy_travelers; // scratch
    Travelers                    m_own_travelers;   // scratch
    std::vector<Tile_coordinate> m_homes;           // scratch
    std::vector<Road_site>       m_sites;           // scratch
};

} // namespace power_deluxe

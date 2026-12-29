#include "game_fixture.hpp"

#include "bot.hpp"
#include "player_view.hpp"
#include "production_demands.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr unit_t anti_tank = 4;
constexpr unit_t mech_inf  = 6;
constexpr unit_t heavy_panzer = 8;
constexpr unit_t helichop  = 15;
constexpr unit_t artillery = 25;

// The unit types of the tests, with an Artillery that is a siege gun and a HeliChop that unloads anywhere, as the shipped ones
[[nodiscard]] auto make_siege_tiles() -> std::shared_ptr<const Tiles>
{
    Tiles tiles = get_tiles();
    tiles.get_unit_type(artillery).city_attack_modifier = 13;
    tiles.get_unit_type(helichop).flags &= ~(1u << Unit_flags::bit_city_load);
    std::string                        error;
    const std::shared_ptr<const Tiles> siege_tiles = copy_for_game(tiles, error);
    EXPECT_NE(siege_tiles, nullptr) << error;
    return siege_tiles;
}

// The bot of B4: the units that a test places near the city are gathered, and none of them scouts
[[nodiscard]] auto make_near_settings() -> Bot_settings
{
    return Bot_settings{.scouts = Scout_policy::never, .staging = Staging_policy::near_city};
}

}

// Player 0 has its city in the west; player 1 its city in the east and a second one farther in the south east. All terrain is known to player 0.
class Bot_siege : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        tiles = make_siege_tiles();
        state.turn = state.parameters.protection_turn_count + 1;
        state.map  = make_map(40, 32, Terrain_default); // the maps wrap around, so that a gathering place far from the own city needs room
        for (Known_terrain& known : state.known_terrain) {
            known.reset(40, 32);
        }
        set_terrain(get_city_location(0), find_city_terrain(4));
        set_terrain(east, find_city_terrain(4));
        set_terrain(south_east, find_city_terrain(4));
        state.find_unit(cities[1])  ->location = east;
        state.find_unit(infantry[1])->location = east;
        static_cast<void>(add(1, get_tiles().get_city_unit_type(4), south_east));
        state.map.for_each_tile(
            [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); }
        );
    }

    // Own infantry two hexes from each enemy city, so that player 0 sees them
    void add_scouts()
    {
        static_cast<void>(add(0, infantry_unit_type, Tile_coordinate{static_cast<coordinate_t>(east.x - 2), east.y}));
        static_cast<void>(add(0, infantry_unit_type, Tile_coordinate{static_cast<coordinate_t>(south_east.x - 2), south_east.y}));
    }

    // Plays the turn of player 0 and returns its commands as they were sent
    auto play_turn(Bot& bot) -> std::vector<Game_command>
    {
        std::vector<Game_command> commands;
        Player_view               view;
        events.clear();
        for (int i = 0; i < 1000; ++i) {
            make_player_view(*tiles, state, 0, events, view);
            bot.on_view(view);
            const Game_command command = bot.next_command(view);
            commands.push_back(command);
            const Command_result result = execute(*tiles, state, 0, command, events);
            EXPECT_EQ(result, Command_result::ok) << c_str(result);
            bot.on_result(result);
            if (std::holds_alternative<End_round_command>(command)) {
                return commands;
            }
        }
        ADD_FAILURE() << "the turn does not end";
        return commands;
    }

    void end_enemy_round()
    {
        ASSERT_EQ(state.current_player, 1);
        ASSERT_EQ(execute(*tiles, state, 1, End_round_command{}, events), Command_result::ok);
    }

    // The first command only, in which the bot chooses its groups and states its production plan
    void begin_turn(Bot& bot)
    {
        Player_view view;
        make_player_view(*tiles, state, 0, events, view);
        bot.on_view(view);
        static_cast<void>(bot.next_command(view));
    }

    [[nodiscard]] auto count_own_next_to(const Tile_coordinate city) const -> int
    {
        return static_cast<int>(
            std::count_if(
                state.units.begin(), state.units.end(),
                [this, city](const Unit& unit) -> bool { return (unit.player == 0) && (state.map.distance(unit.location, city) == 1); }
            )
        );
    }

    std::shared_ptr<const Tiles> tiles;
    const Tile_coordinate        east      {14, 4};
    const Tile_coordinate        south_east{24, 16};
};

TEST_F(Bot_siege, takes_the_city_that_is_worth_the_most_for_its_cost)
{
    add_scouts();
    static_cast<void>(add(1, infantry_unit_type, south_east));
    const Game_state start = state;
    {
        Bot bot{*tiles, 1, 0};
        begin_turn(bot);
        ASSERT_EQ(bot.get_sieges().size(), 1u);
        EXPECT_EQ(bot.get_sieges().front().target, east); // the nearer one, with the same garrison
        EXPECT_GE(state.map.distance(bot.get_sieges().front().gather, east), 3); // out of reach
        EXPECT_EQ(bot.get_siege_counts().started, 1);
    }
    state = start;
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(add(1, heavy_panzer, east));
    }
    Bot bot{*tiles, 1, 0};
    begin_turn(bot);
    ASSERT_EQ(bot.get_sieges().size(), 1u);
    EXPECT_EQ(bot.get_sieges().front().target, south_east); // a strong garrison costs more than a longer way
    EXPECT_GT(bot.get_sieges().front().cost, 0.0);

    Bot without{*tiles, 1, 0, make_settings_without_siege()};
    begin_turn(without);
    EXPECT_TRUE(without.get_sieges().empty());
}

TEST_F(Bot_siege, states_its_demands_at_the_gathering_place)
{
    add_scouts();
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(add(1, heavy_panzer, east));
    }
    state.players[0].technology = 100;
    Bot bot{*tiles, 1, 0};
    begin_turn(bot);
    ASSERT_EQ(bot.get_sieges().size(), 1u);
    const Siege_group& group = bot.get_sieges().front();
    bool has_fighters = false;
    bool has_guns     = false;
    bool has_carrier  = false;
    for (const Production_demand& demand : bot.get_production_demands().get_demands()) {
        if (demand.source != Demand_source::siege) {
            continue;
        }
        EXPECT_EQ(demand.place, group.gather);
        has_fighters = has_fighters || (demand.need == Demand_need::capturer);
        has_guns     = has_guns     || (demand.need == Demand_need::siege_gun);
        has_carrier  = has_carrier  || ((demand.need == Demand_need::type) && (demand.type == helichop));
    }
    EXPECT_TRUE(has_fighters);
    EXPECT_TRUE(has_guns);
    EXPECT_TRUE(has_carrier); // the gathering place is far from the own city (rule R26)
    EXPECT_TRUE(group.wants_carrier);
}

TEST_F(Bot_siege, the_group_takes_the_neighbor_hexes_so_that_the_garrison_is_not_repaired)
{
    const Tile_coordinate near_east{static_cast<coordinate_t>(east.x - 2), east.y}; // in sight of the city
    for (int i = 0; i < 4; ++i) {
        static_cast<void>(add(0, mech_inf, near_east));
    }
    const unit_id_t guard = add(1, anti_tank, east);
    state.find_unit(guard)->hit_points = 3;
    Bot bot{*tiles, 1, 0, make_near_settings()};
    static_cast<void>(play_turn(bot));
    ASSERT_EQ(bot.get_sieges().size(), 1u);
    EXPECT_EQ(bot.get_sieges().front().phase, Siege_phase::ring);
    EXPECT_GE(count_own_next_to(east), 1);
    EXPECT_TRUE(is_besieged(*tiles, state, 1, east));
    const Unit* const guard_after = state.find_unit(guard);
    if (guard_after != nullptr) {
        EXPECT_LE(guard_after->hit_points, 3); // the start of the turn of player 1 repaired nothing (rule R23)
    }
}

TEST_F(Bot_siege, guns_fire_before_the_attack)
{
    for (direction_t direction : {direction_north_west, direction_south_west}) {
        for (int i = 0; i < 2; ++i) {
            static_cast<void>(add(0, mech_inf, state.map.neighbor(east, direction)));
        }
    }
    const unit_id_t gun = add(0, artillery, Tile_coordinate{static_cast<coordinate_t>(east.x - 4), east.y});
    state.find_unit(infantry[1])->hit_points = 4;
    Bot bot{*tiles, 1, 0, make_near_settings()};
    const std::vector<Game_command> commands = play_turn(bot);
    ASSERT_EQ(bot.get_siege_counts().ringed, 1);
    std::optional<std::size_t> first_shot;
    std::optional<std::size_t> first_attack;
    for (std::size_t i = 0; i < commands.size(); ++i) {
        const Ranged_attack_command* const shot = std::get_if<Ranged_attack_command>(&commands[i]);
        const Move_command* const          move = std::get_if<Move_command>(&commands[i]);
        if ((shot != nullptr) && (shot->unit == gun) && (shot->target == east) && !first_shot.has_value()) {
            first_shot = i;
        }
        if ((move != nullptr) && (move->target == east) && !first_attack.has_value()) {
            first_attack = i;
        }
    }
    ASSERT_TRUE(first_shot.has_value());
    if (first_attack.has_value()) {
        EXPECT_LT(first_shot.value(), first_attack.value());
    }
}

// A garrison that reaches the hexes 2 - 4 from its city in a turn; the gun fires from out of its reach
TEST_F(Bot_siege, guns_fire_from_out_of_reach_of_the_garrison)
{
    for (direction_t direction : {direction_north_west, direction_south_west}) {
        for (int i = 0; i < 2; ++i) {
            static_cast<void>(add(0, mech_inf, state.map.neighbor(east, direction)));
        }
    }
    static_cast<void>(add(1, heavy_panzer, east));
    const Tile_coordinate start{static_cast<coordinate_t>(east.x - 3), east.y};
    const unit_id_t       gun = add(0, artillery, start);
    const Game_state      before = state;
    {
        Bot nearest{
            *tiles, 1, 0,
            Bot_settings{.gun_position = Gun_position_policy::nearest, .scouts = Scout_policy::never, .staging = Staging_policy::near_city, .siege_force_ratio = 0.1}
        };
        static_cast<void>(play_turn(nearest));
        ASSERT_NE(state.find_unit(gun), nullptr);
        EXPECT_LE(state.map.distance(state.find_unit(gun)->location, east), 4); // the nearest firing hex, in reach
    }
    state = before;
    Bot bot{*tiles, 1, 0, Bot_settings{.scouts = Scout_policy::never, .staging = Staging_policy::near_city, .siege_force_ratio = 0.1}}; // the ring begins at once
    static_cast<void>(play_turn(bot));
    ASSERT_EQ(bot.get_sieges().size(), 1u);
    EXPECT_NE(bot.get_sieges().front().phase, Siege_phase::gathering);
    ASSERT_NE(state.find_unit(gun), nullptr);
    EXPECT_GE(state.map.distance(state.find_unit(gun)->location, east), 5);
}

// Nobody sees the city when the gun moves: it waits at the gathering place instead of coming into its own vision range
TEST_F(Bot_siege, a_gun_without_a_spotter_waits_at_the_gathering_place)
{
    const Tile_coordinate scout_place{static_cast<coordinate_t>(east.x - 2), east.y};
    Tile_coordinate       gather;
    {
        const Game_state start = state;
        static_cast<void>(add(0, mech_inf, scout_place));
        Bot bot{*tiles, 1, 0};
        begin_turn(bot);
        ASSERT_EQ(bot.get_sieges().size(), 1u);
        gather = bot.get_sieges().front().gather;
        state = start;
    }
    // The other city is seen with its garrison, so that the gun, which can capture, has no free city to go to
    static_cast<void>(add(1, infantry_unit_type, south_east));
    static_cast<void>(add(0, infantry_unit_type, Tile_coordinate{static_cast<coordinate_t>(south_east.x - 2), south_east.y}));
    const unit_id_t gun = add(0, artillery, gather); // decided before the fighters, that see the city when they come next to it
    for (int i = 0; i < 4; ++i) {
        static_cast<void>(add(0, mech_inf, gather));
    }
    const unit_id_t scout  = add(0, mech_inf, scout_place);
    const Game_state before = state;
    const auto play = [this, scout](Bot& bot) -> void {
        begin_turn(bot); // the scout shows the city, then it is gone
        std::erase_if(state.units, [scout](const Unit& unit) -> bool { return unit.id == scout; });
        static_cast<void>(play_turn(bot));
    };
    {
        Bot nearest{*tiles, 1, 0, Bot_settings{.gun_position = Gun_position_policy::nearest}};
        play(nearest);
        ASSERT_NE(state.find_unit(gun), nullptr);
        EXPECT_NE(state.find_unit(gun)->location, gather); // into its vision range
    }
    state = before;
    Bot bot{*tiles, 1, 0};
    play(bot);
    ASSERT_EQ(bot.get_sieges().size(), 1u);
    EXPECT_EQ(bot.get_sieges().front().gather, gather);
    EXPECT_NE(bot.get_sieges().front().phase, Siege_phase::gathering);
    ASSERT_NE(state.find_unit(gun), nullptr);
    EXPECT_EQ(state.find_unit(gun)->location, gather);
}

// A free city in the south of the own city; the only own unit that could take it is a siege gun
TEST_F(Bot_siege, a_gun_is_not_sent_alone_to_a_free_city)
{
    const Tile_coordinate free_city{0, 12};
    set_terrain(free_city, find_city_terrain(4));
    state.known_terrain[0].learn(free_city, state.map.get_terrain_tile(free_city));
    std::erase_if(state.units, [this](const Unit& unit) -> bool { return unit.id == infantry[0]; });
    const unit_id_t  gun      = add(0, artillery, Tile_coordinate{0, 8});
    const int        distance = state.map.distance(Tile_coordinate{0, 8}, free_city);
    const Game_state before   = state;
    {
        Bot like_capturers{*tiles, 1, 0, Bot_settings{.gun_use = Gun_use_policy::like_capturers}};
        static_cast<void>(play_turn(like_capturers));
        ASSERT_NE(state.find_unit(gun), nullptr);
        EXPECT_LT(state.map.distance(state.find_unit(gun)->location, free_city), distance);
    }
    state = before;
    Bot bot{*tiles, 1, 0};
    static_cast<void>(play_turn(bot));
    ASSERT_NE(state.find_unit(gun), nullptr);
    EXPECT_GE(state.map.distance(state.find_unit(gun)->location, free_city), distance);
}

TEST_F(Bot_siege, a_gun_is_not_counted_toward_a_capturer_demand)
{
    const Tile_coordinate free_city{0, 12};
    set_terrain(free_city, find_city_terrain(4));
    state.known_terrain[0].learn(free_city, state.map.get_terrain_tile(free_city));
    std::erase_if(state.units, [this](const Unit& unit) -> bool { return unit.id == infantry[0]; });
    static_cast<void>(add(0, artillery, Tile_coordinate{0, 8}));
    const auto has_capture_demand = [&free_city](const Bot& bot) -> bool {
        const std::vector<Production_demand>& demands = bot.get_production_demands().get_demands();
        return std::any_of(
            demands.begin(), demands.end(),
            [&free_city](const Production_demand& demand) -> bool { return (demand.need == Demand_need::capturer) && (demand.place == free_city); }
        );
    };
    Bot like_capturers{*tiles, 1, 0, Bot_settings{.gun_use = Gun_use_policy::like_capturers}};
    begin_turn(like_capturers);
    EXPECT_FALSE(has_capture_demand(like_capturers));
    Bot bot{*tiles, 1, 0};
    begin_turn(bot);
    EXPECT_TRUE(has_capture_demand(bot));
    for (const Demand_assignment& assignment : bot.get_production_demands().get_assignments()) {
        const Production_demand& demand = bot.get_production_demands().get_demands()[assignment.demand];
        if (demand.need == Demand_need::capturer) {
            EXPECT_FALSE(is_siege_gun(tiles->get_unit_type(assignment.type)));
        }
    }
}

TEST_F(Bot_siege, a_gun_takes_an_empty_city_next_to_it)
{
    const Tile_coordinate free_city{0, 12};
    set_terrain(free_city, find_city_terrain(4));
    state.known_terrain[0].learn(free_city, state.map.get_terrain_tile(free_city));
    const unit_id_t gun = add(0, artillery, state.map.neighbor(free_city, direction_north));
    Bot bot{*tiles, 1, 0};
    static_cast<void>(play_turn(bot));
    ASSERT_NE(state.find_unit(gun), nullptr);
    EXPECT_TRUE(has_own_city(*tiles, state, 0, free_city));
}

// A garrison that reaches 6 hexes from its city in a turn; a gathered gun in its reach that sees nothing to fire at goes back out of it
TEST_F(Bot_siege, a_gathering_gun_waits_out_of_reach_of_the_garrison)
{
    const unit_id_t scout_east       = add(0, infantry_unit_type, Tile_coordinate{static_cast<coordinate_t>(east.x - 2), east.y});
    const unit_id_t scout_south_east = add(0, infantry_unit_type, Tile_coordinate{static_cast<coordinate_t>(south_east.x - 2), south_east.y});
    static_cast<void>(add(1, heavy_panzer, east));
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(add(1, heavy_panzer, south_east)); // so that the target is the nearer city
    }
    const Tile_coordinate start{static_cast<coordinate_t>(east.x - 3), east.y};
    const unit_id_t       gun    = add(0, artillery, start);
    const Game_state      before = state;
    const auto play = [this, scout_east, scout_south_east](Bot& bot) -> void {
        begin_turn(bot); // the scouts show the cities, then they are gone
        std::erase_if(state.units, [scout_east, scout_south_east](const Unit& unit) -> bool { return (unit.id == scout_east) || (unit.id == scout_south_east); });
        static_cast<void>(play_turn(bot));
    };
    {
        Bot like_capturers{*tiles, 1, 0, Bot_settings{.gun_use = Gun_use_policy::like_capturers}};
        play(like_capturers);
        ASSERT_EQ(like_capturers.get_sieges().size(), 1u);
        ASSERT_EQ(like_capturers.get_sieges().front().phase, Siege_phase::gathering);
        ASSERT_NE(state.find_unit(gun), nullptr);
        EXPECT_LE(state.map.distance(state.find_unit(gun)->location, east), 6); // in reach
    }
    state = before;
    Bot bot{*tiles, 1, 0};
    play(bot);
    for (int turn = 0; turn < 3; ++turn) { // the way out takes turns
        end_enemy_round();
        static_cast<void>(play_turn(bot));
    }
    ASSERT_EQ(bot.get_sieges().size(), 1u);
    ASSERT_EQ(bot.get_sieges().front().target, east);
    ASSERT_EQ(bot.get_sieges().front().phase, Siege_phase::gathering);
    ASSERT_NE(state.find_unit(gun), nullptr);
    EXPECT_GE(state.map.distance(state.find_unit(gun)->location, east), 7);
}

TEST_F(Bot_siege, a_member_takes_the_city_when_it_is_empty)
{
    const Tile_coordinate near_east{static_cast<coordinate_t>(east.x - 2), east.y}; // in sight of the city
    for (int i = 0; i < 4; ++i) {
        static_cast<void>(add(0, mech_inf, near_east));
    }
    static_cast<void>(add(1, anti_tank, east));
    Bot bot{*tiles, 1, 0, make_near_settings()};
    static_cast<void>(play_turn(bot));
    ASSERT_EQ(bot.get_sieges().size(), 1u);
    ASSERT_EQ(bot.get_sieges().front().phase, Siege_phase::ring);
    end_enemy_round();
    // The garrison and the city are destroyed, rule R9
    std::erase_if(state.units, [this](const Unit& unit) -> bool { return (unit.player == 1) && (unit.location == east); });
    static_cast<void>(play_turn(bot));
    EXPECT_TRUE(has_own_city(*tiles, state, 0, east));
    end_enemy_round();
    begin_turn(bot);
    EXPECT_EQ(bot.get_siege_counts().taken, 1);
    EXPECT_TRUE(std::none_of(bot.get_sieges().begin(), bot.get_sieges().end(), [this](const Siege_group& group) -> bool { return group.target == east; }));
}

TEST_F(Bot_siege, gives_up_when_its_losses_pass_the_worth_of_the_city)
{
    const Tile_coordinate near_east{static_cast<coordinate_t>(east.x - 2), east.y}; // in sight of the city
    for (int i = 0; i < 6; ++i) {
        static_cast<void>(add(0, mech_inf, near_east));
    }
    static_cast<void>(add(1, anti_tank, east));
    Bot bot{*tiles, 1, 0, Bot_settings{.siege_fighters = 8}};
    static_cast<void>(play_turn(bot));
    ASSERT_EQ(bot.get_sieges().size(), 1u);
    const Siege_group group = bot.get_sieges().front();
    ASSERT_GE(group.members.size(), 6u);
    end_enemy_round();
    // Members worth more than the city are lost
    double lost = 0.0;
    for (std::size_t i = 0; (i < group.members.size()) && (lost <= group.worth); ++i) {
        const unit_id_t id = group.members[i].unit;
        lost += static_cast<double>(tiles->get_unit_type(state.find_unit(id)->type).production_time);
        std::erase_if(state.units, [id](const Unit& unit) -> bool { return unit.id == id; });
    }
    ASSERT_GT(lost, group.worth);
    begin_turn(bot);
    EXPECT_EQ(bot.get_siege_counts().given_up, 1);
    EXPECT_TRUE(std::none_of(bot.get_sieges().begin(), bot.get_sieges().end(), [this](const Siege_group& other) -> bool { return other.target == east; }));
}

// The gathering place is where no remembered enemy sees it or reaches it in a turn
TEST_F(Bot_siege, gathers_out_of_sight_and_reach_of_the_remembered_enemies)
{
    add_scouts();
    static_cast<void>(add(1, infantry_unit_type, south_east)); // so that the nearer city is the target
    const Tile_coordinate panzer_place{static_cast<coordinate_t>(east.x - 4), east.y}; // seen by the own infantry at 12,4
    static_cast<void>(add(1, heavy_panzer, panzer_place));
    const Unit_type& city_type    = tiles->get_unit_type(state.find_unit(cities[1])->type);
    const Unit_type& panzer_type  = tiles->get_unit_type(heavy_panzer);
    const int        panzer_reach = std::max(panzer_type.vision_range[0], (panzer_type.move_points[0] / 15) + 1);
    {
        Bot bot{*tiles, 1, 0, Bot_settings{.scouts = Scout_policy::never}};
        begin_turn(bot);
        ASSERT_EQ(bot.get_sieges().size(), 1u);
        EXPECT_EQ(bot.get_sieges().front().target, east);
        const Tile_coordinate gather = bot.get_sieges().front().gather;
        EXPECT_GT(state.map.distance(gather, east), city_type.vision_range[0]);
        EXPECT_GT(state.map.distance(gather, panzer_place), panzer_reach);
    }
    Bot near_city{*tiles, 1, 0, make_near_settings()};
    begin_turn(near_city);
    ASSERT_EQ(near_city.get_sieges().size(), 1u);
    EXPECT_EQ(near_city.get_sieges().front().target, east);
    EXPECT_LE(state.map.distance(near_city.get_sieges().front().gather, east), city_type.vision_range[0]);
}

// Two Mech Inf at the gathering place wait for an Infantry that needs a turn more, then they go in together
TEST_F(Bot_siege, a_group_does_not_move_in_until_it_can_close_the_ring)
{
    const Bot_settings    settings{.scouts = Scout_policy::never};
    const Tile_coordinate spotter_place{static_cast<coordinate_t>(east.x - 2), east.y};
    const unit_id_t       spotter = add(0, infantry_unit_type, spotter_place);
    Player_view           view;
    make_player_view(*tiles, state, 0, events, view);
    state.units.erase(std::find_if(state.units.begin(), state.units.end(), [spotter](const Unit& unit) -> bool { return unit.id == spotter; }));
    Tile_coordinate gather;
    {
        Bot probe{*tiles, 1, 0, settings};
        probe.on_view(view); // remembers the city, which nobody sees any more
        begin_turn(probe);
        ASSERT_EQ(probe.get_sieges().size(), 1u);
        gather = probe.get_sieges().front().gather;
    }
    ASSERT_GT(state.map.distance(gather, east), 4);
    const unit_id_t fast_a = add(0, mech_inf, gather);
    const unit_id_t fast_b = add(0, mech_inf, gather);
    // The neighbor hex of the gathering place with the longest way to the city
    Tile_coordinate slow_place = gather;
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate next = state.map.neighbor(gather, direction);
        if (state.map.distance(next, east) > state.map.distance(slow_place, east)) {
            slow_place = next;
        }
    }
    static_cast<void>(add(0, infantry_unit_type, slow_place));
    const auto count_near = [this]() -> int {
        return static_cast<int>(
            std::count_if(
                state.units.begin(), state.units.end(),
                [this](const Unit& unit) -> bool { return (unit.player == 0) && !is_city(*tiles, unit) && (state.map.distance(unit.location, east) <= 1); }
            )
        );
    };
    Bot bot{*tiles, 1, 0, settings};
    bot.on_view(view);
    static_cast<void>(play_turn(bot));
    ASSERT_EQ(bot.get_sieges().size(), 1u);
    EXPECT_EQ(bot.get_sieges().front().phase, Siege_phase::ring);
    EXPECT_GT(bot.get_sieges().front().ring_turns, 1);
    EXPECT_EQ(state.find_unit(fast_a)->location, gather); // out of sight, while the Infantry needs more turns
    EXPECT_EQ(state.find_unit(fast_b)->location, gather);
    int first_count = count_near();
    for (int turn = 1; (turn < 8) && (first_count == 0); ++turn) {
        end_enemy_round();
        static_cast<void>(play_turn(bot));
        first_count = count_near();
    }
    EXPECT_GE(first_count, 2);
}

} // namespace power_deluxe::test

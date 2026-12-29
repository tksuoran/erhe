#include "game_fixture.hpp"

#include "bot.hpp"
#include "player_view.hpp"
#include "production_demands.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr unit_t mech_inf     = 6;
constexpr unit_t heavy_panzer = 8;
constexpr unit_t helichop     = 15;

// The unit types of the tests, with the vision of the shipped Mech Inf and HeliChop
[[nodiscard]] auto make_scout_tiles() -> std::shared_ptr<const Tiles>
{
    Tiles tiles = get_tiles();
    tiles.get_unit_type(mech_inf).vision_range[0] = 3;
    tiles.get_unit_type(helichop).vision_range[0] = 4;
    std::string                        error;
    const std::shared_ptr<const Tiles> scout_tiles = copy_for_game(tiles, error);
    EXPECT_NE(scout_tiles, nullptr) << error;
    return scout_tiles;
}

[[nodiscard]] auto find_type(const Tiles& tiles, const std::string& name) -> unit_t
{
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(tiles.get_unit_type_count()); ++type_id) {
        if (tiles.get_unit_type(type_id).name == name) {
            return type_id;
        }
    }
    ADD_FAILURE() << "no unit type " << name;
    return Unit_none;
}

}

class Scout_type : public Game_fixture
{
};

// The shipped unit types: Mech Inf with the starting technology, an aircraft later, never a tank
TEST_F(Scout_type, is_chosen_by_its_values)
{
    const Tiles shipped{POWER_DELUXE_TEST_RESOURCE_DIR};
    const unit_t shipped_mech_inf = find_type(shipped, "Mech Inf");
    state.players[0].technology = 0;
    EXPECT_EQ(choose_scout_type(shipped, state, 0), shipped_mech_inf);
    for (const int technology : {0, 25, 40, 50, 70, 1000}) {
        state.players[0].technology = technology;
        const unit_t chosen = choose_scout_type(shipped, state, 0);
        ASSERT_NE(chosen, Unit_none);
        for (const char* const tank : {"Panzer", "H. Panzer", "Buggy"}) {
            EXPECT_NE(chosen, find_type(shipped, tank)) << technology;
        }
    }
    state.players[0].technology = 1000;
    EXPECT_TRUE(is_aircraft(shipped.get_unit_type(choose_scout_type(shipped, state, 0))));
    EXPECT_LT(get_scout_score(shipped.get_unit_type(find_type(shipped, "Buggy"))), get_scout_score(shipped.get_unit_type(shipped_mech_inf)));
    EXPECT_EQ(get_scout_score(shipped.get_unit_type(find_type(shipped, "Engineers"))), 0.0);   // a builder
    EXPECT_EQ(get_scout_score(shipped.get_unit_type(find_type(shipped, "Air Transport"))), 0.0); // carries, does not fight
}

// Player 0 has its city at 0,4 and knows the hexes within 8 of it; player 1 is far away and unknown
class Bot_scouts : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        tiles = make_scout_tiles();
        state.turn = state.parameters.protection_turn_count + 1;
        state.map  = make_map(40, 32, Terrain_default);
        for (Known_terrain& known : state.known_terrain) {
            known.reset(40, 32);
        }
        set_terrain(home, find_city_terrain(4));
        set_terrain(far_away, find_city_terrain(4));
        state.find_unit(cities[1])  ->location = far_away;
        state.find_unit(infantry[1])->location = far_away;
        state.map.hex_circle(
            home, 0, known_radius, [this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); }
        );
    }

    // Plays the turn of player 0 and then ends the one of player 1
    void play_turn(Bot& bot)
    {
        Player_view view;
        events.clear();
        for (int i = 0; i < 1000; ++i) {
            make_player_view(*tiles, state, 0, events, view);
            bot.on_view(view);
            const Game_command   command = bot.next_command(view);
            const Command_result result  = execute(*tiles, state, 0, command, events);
            EXPECT_EQ(result, Command_result::ok) << c_str(result);
            bot.on_result(result);
            if (std::holds_alternative<End_round_command>(command)) {
                ASSERT_EQ(execute(*tiles, state, 1, End_round_command{}, events), Command_result::ok);
                return;
            }
        }
        ADD_FAILURE() << "the turn does not end";
    }

    void begin_turn(Bot& bot)
    {
        Player_view view;
        make_player_view(*tiles, state, 0, events, view);
        bot.on_view(view);
        static_cast<void>(bot.next_command(view));
    }

    [[nodiscard]] auto count_scout_demand(const Bot& bot) const -> int
    {
        int count = 0;
        for (const Production_demand& demand : bot.get_production_demands().get_demands()) {
            if (demand.source == Demand_source::scout) {
                EXPECT_EQ(demand.type, mech_inf);
                count += demand.count;
            }
        }
        return count;
    }

    std::shared_ptr<const Tiles> tiles;
    const Tile_coordinate        home        {0, 4};
    const Tile_coordinate        far_away    {24, 20};
    const int                    known_radius{8};
};

TEST_F(Bot_scouts, a_scout_goes_to_the_edge_of_the_known_map)
{
    const unit_id_t scout = add(0, mech_inf, home);
    Bot bot{*tiles, 1, 0};
    for (int turn = 0; turn < 4; ++turn) {
        play_turn(bot);
    }
    EXPECT_TRUE(bot.get_scouts().contains(scout));
    EXPECT_EQ(bot.get_scout_counts().recruited, 1);
    ASSERT_NE(state.find_unit(scout), nullptr);
    EXPECT_GE(state.map.distance(state.find_unit(scout)->location, home), known_radius - 1); // at the edge, or beyond it
    EXPECT_FALSE(bot.get_scouts().contains(infantry[0])); // too slow to scout

    Bot without{*tiles, 1, 0, make_settings_without_scouts()};
    play_turn(without);
    EXPECT_TRUE(without.get_scouts().empty());
}

TEST_F(Bot_scouts, a_scout_keeps_out_of_reach_of_a_known_enemy)
{
    const unit_id_t  scout = add(0, mech_inf, home);
    const Game_state start = state;
    {
        Bot bot{*tiles, 1, 0};
        play_turn(bot);
    }
    const Tile_coordinate free_end = state.find_unit(scout)->location;
    ASSERT_NE(free_end, home);
    // Two hexes beyond where it went alone, seen by an own infantry
    Tile_coordinate enemy_place = free_end;
    for (int i = 0; i < 2; ++i) {
        Tile_coordinate farther = enemy_place;
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            const Tile_coordinate next = state.map.neighbor(enemy_place, direction);
            if (state.map.distance(next, home) > state.map.distance(farther, home)) {
                farther = next;
            }
        }
        enemy_place = farther;
    }
    state = start;
    static_cast<void>(add(1, heavy_panzer, enemy_place));
    static_cast<void>(add(0, infantry_unit_type, free_end));
    Bot bot{*tiles, 1, 0};
    play_turn(bot);
    const int reach = (get_mode_values(tiles->get_unit_type(heavy_panzer), Unit_mode::normal).move_points / 15) + 1;
    EXPECT_LE(state.map.distance(free_end, enemy_place), reach);
    ASSERT_NE(state.find_unit(scout), nullptr);
    EXPECT_GT(state.map.distance(state.find_unit(scout)->location, enemy_place), reach);
}

TEST_F(Bot_scouts, states_a_bounded_demand_for_scouts)
{
    for (const coordinate_t y : std::initializer_list<coordinate_t>{12, 20}) {
        set_terrain(Tile_coordinate{0, y}, find_city_terrain(4));
        static_cast<void>(add(0, get_tiles().get_city_unit_type(4), Tile_coordinate{0, y}));
    }
    {
        Bot bot{*tiles, 1, 0}; // 3 cities, one scout for 4 and at least one
        begin_turn(bot);
        EXPECT_EQ(count_scout_demand(bot), 1);
    }
    {
        Bot bot{*tiles, 1, 0, Bot_settings{.cities_per_scout = 1, .most_scouts = 2}};
        begin_turn(bot);
        EXPECT_EQ(count_scout_demand(bot), 2);
    }
    static_cast<void>(add(0, mech_inf, home));
    {
        Bot bot{*tiles, 1, 0}; // the Mech Inf becomes the scout
        begin_turn(bot);
        EXPECT_EQ(count_scout_demand(bot), 0);
        EXPECT_EQ(bot.get_scouts().size(), 1u);
    }
    Bot without{*tiles, 1, 0, make_settings_without_scouts()};
    begin_turn(without);
    EXPECT_EQ(count_scout_demand(without), 0);
}

} // namespace power_deluxe::test

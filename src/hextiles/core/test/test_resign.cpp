#include "game_fixture.hpp"

#include "random_game.hpp"
#include "rule_helpers.hpp"

#include <vector>

namespace hextiles::test {

namespace {

constexpr unit_t transport_type = 21;

}

class Resignation : public Game_fixture
{
protected:
    void SetUp() override
    {
        make_game(3);
        state.turn = 5;
    }
};

TEST_F(Resignation, on_the_own_turn_removes_units_cities_and_cargo_and_ends_the_turn)
{
    const unit_id_t       transport = add(0, transport_type, get_city_location(0));
    const unit_id_t       cargo     = add(0, infantry_unit_type, get_city_location(0));
    const unit_id_t       far_unit  = add(0, infantry_unit_type, Tile_coordinate{10, 12});
    const Tile_coordinate home      = get_city_location(0);
    const Map             map       = state.map;
    load(transport, cargo);
    state.find_unit(infantry[1])->move_points = 0;
    EXPECT_EQ(send(0, Resign_command{}), Command_result::ok);

    EXPECT_EQ(state.get_unit_count(0), 0);
    EXPECT_EQ(state.units.size(),      4u);
    EXPECT_TRUE(state.map == map); // the city is terrain again
    EXPECT_TRUE(is_city_terrain(get_tiles(), state.map, home));
    EXPECT_EQ(find_city_unit(get_tiles(), state, home), nullptr);
    EXPECT_TRUE(state.players[0].eliminated);
    EXPECT_EQ(state.winner,         no_player);
    EXPECT_EQ(state.current_player, 1);
    EXPECT_EQ(state.turn,           5);
    EXPECT_EQ(state.round,          1);
    EXPECT_GT(state.find_unit(infantry[1])->move_points, 0); // its round has begun

    EXPECT_EQ(count_events(Event_type::unit_destroyed),    5);
    EXPECT_EQ(count_events(Event_type::player_eliminated), 1);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, far_unit).cause,  Event_cause::resigned);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, cities[0]).cause, Event_cause::resigned);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, cargo).cause,     Event_cause::carrier_destroyed);
    EXPECT_FALSE(is_known_to(find_event(Event_type::unit_destroyed, far_unit), 1)); // nobody saw it
}

TEST_F(Resignation, outside_the_own_turn_leaves_the_turn_alone)
{
    state.find_unit(infantry[0])->move_points = 7;
    const Random random = state.random;
    EXPECT_EQ(send(2, Resign_command{}), Command_result::ok);
    EXPECT_TRUE(state.players[2].eliminated);
    EXPECT_EQ(state.get_unit_count(2), 0);
    EXPECT_EQ(state.current_player,    0);
    EXPECT_EQ(state.find_unit(infantry[0])->move_points, 7);
    EXPECT_TRUE(state.random == random);
    EXPECT_EQ(state.winner, no_player);

    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.current_player, 0);
    EXPECT_EQ(state.turn,           6);
}

TEST_F(Resignation, of_the_last_but_one_gives_the_victory)
{
    EXPECT_EQ(send(2, Resign_command{}), Command_result::ok);
    EXPECT_EQ(send(0, Resign_command{}), Command_result::ok);
    EXPECT_EQ(state.winner, 1);
    EXPECT_EQ(count_events(Event_type::game_won), 1);
    EXPECT_EQ(send(1, Resign_command{}), Command_result::game_over);

    make_game(2);
    EXPECT_EQ(send(1, Resign_command{}), Command_result::ok); // not its turn
    EXPECT_EQ(state.winner, 0);
}

TEST_F(Resignation, is_for_living_players_of_the_game)
{
    EXPECT_EQ(send(1, Resign_command{}), Command_result::ok);
    EXPECT_EQ(send(1, Resign_command{}),    Command_result::player_is_out);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::not_current_player);
    EXPECT_EQ(send(-1, Resign_command{}),   Command_result::not_current_player);
    EXPECT_EQ(send(3, Resign_command{}),    Command_result::not_current_player);
    state = Game_state{};
    EXPECT_EQ(send(0, Resign_command{}),    Command_result::not_current_player);
}

TEST_F(Resignation, a_free_city_can_be_captured)
{
    const unit_id_t settler = add(0, Unit_settler, get_city_location(0));
    EXPECT_EQ(send(1, Resign_command{}), Command_result::ok);
    state.find_unit(settler)->location = get_city_location(1);
    EXPECT_EQ(send(0, Capture_command{.unit = settler, .name = "Mine"}), Command_result::ok);
}

} // namespace hextiles::test

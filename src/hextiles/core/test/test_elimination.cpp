#include "game_fixture.hpp"

namespace hextiles::test {

namespace {

constexpr unit_t    fighter_type = 10;
constexpr terrain_t peak         = 28; // threat 19

}

class Elimination : public Game_fixture
{
protected:
    void make_late_game(const int player_count)
    {
        make_game(player_count);
        state.turn = 5;
    }

    // Leaves the player one fighter with the last fuel, away from its city
    auto leave_last_fighter(const int player) -> unit_id_t
    {
        state.remove_unit(cities[player]);
        state.remove_unit(infantry[player]);
        const unit_id_t fighter = add(player, fighter_type, Tile_coordinate{static_cast<coordinate_t>(2 + (5 * player)), 10});
        state.find_unit(fighter)->fuel = 1;
        return fighter;
    }

    [[nodiscard]] auto use_last_fuel(const int player, const unit_id_t fighter) -> Command_result
    {
        return send(player, Move_command{.unit = fighter, .target = state.map.neighbor(state.find_unit(fighter)->location, direction_north)});
    }
};

TEST_F(Elimination, the_last_player_left_wins)
{
    make_late_game(2);
    state.remove_unit(cities[1]);
    const Tile_coordinate target = state.map.neighbor(get_city_location(0), direction_north);
    Unit* enemy = state.find_unit(infantry[1]);
    enemy->location   = target;
    enemy->experience = 0;
    enemy->hit_points = 1;
    EXPECT_EQ(send(0, Move_command{.unit = infantry[0], .target = target}), Command_result::ok);
    EXPECT_FALSE(state.players[0].eliminated);
    EXPECT_TRUE (state.players[1].eliminated);
    EXPECT_EQ(state.winner, 0);
    ASSERT_EQ(events.size(), 4u);
    EXPECT_EQ(events[0].type,   Event_type::attack);
    EXPECT_EQ(events[1].type,   Event_type::unit_destroyed);
    EXPECT_EQ(events[2].type,   Event_type::player_eliminated);
    EXPECT_EQ(events[2].player, 1);
    EXPECT_EQ(events[3].type,   Event_type::game_won);
    EXPECT_EQ(events[3].player, 0);
    EXPECT_TRUE(is_known_to(events[3], 1));

    EXPECT_EQ(send(0, End_round_command{}), Command_result::game_over);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::game_over);
}

TEST_F(Elimination, one_unit_or_one_city_keeps_a_player_in)
{
    make_late_game(3);
    state.remove_unit(cities[1]);
    state.remove_unit(infantry[2]);
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_FALSE(state.players[1].eliminated);
    EXPECT_FALSE(state.players[2].eliminated);
    EXPECT_EQ(state.winner, no_player);
}

TEST_F(Elimination, a_player_who_loses_the_last_unit_in_its_own_round_is_followed_by_the_next)
{
    make_late_game(3);
    const unit_id_t fighter = leave_last_fighter(0);
    state.find_unit(infantry[1])->move_points = 0;
    const int technology = state.players[0].technology;
    EXPECT_EQ(use_last_fuel(0, fighter), Command_result::ok);
    EXPECT_TRUE(state.players[0].eliminated);
    EXPECT_EQ(state.winner,                no_player);
    EXPECT_EQ(state.current_player,        1);
    EXPECT_EQ(state.turn,                  5);
    EXPECT_EQ(state.round,                 1);
    EXPECT_EQ(state.players[0].technology, technology);
    EXPECT_EQ(state.find_unit(infantry[1])->move_points, 30); // its round has begun
    EXPECT_EQ(find_event(Event_type::unit_destroyed, fighter).cause, Event_cause::out_of_fuel);
    EXPECT_EQ(count_events(Event_type::player_eliminated), 1);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_EQ(send(2, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.current_player, 1);
    EXPECT_EQ(state.turn,           6);
}

TEST_F(Elimination, rounds_left_in_the_turn_are_dropped)
{
    make_game(3);
    state.round = 3; // of 12 in turn 1
    EXPECT_EQ(use_last_fuel(0, leave_last_fighter(0)), Command_result::ok);
    EXPECT_EQ(state.current_player, 1);
    EXPECT_EQ(state.round,          1);
}

TEST_F(Elimination, after_the_last_player_the_turn_increases)
{
    make_late_game(3);
    state.current_player = 2;
    EXPECT_EQ(use_last_fuel(2, leave_last_fighter(2)), Command_result::ok);
    EXPECT_EQ(state.current_player, 0);
    EXPECT_EQ(state.turn,           6);
}

TEST_F(Elimination, the_own_loss_ends_a_game_of_two)
{
    make_late_game(2);
    EXPECT_EQ(use_last_fuel(0, leave_last_fighter(0)), Command_result::ok);
    EXPECT_EQ(state.winner, 1);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::game_over);
}

TEST_F(Elimination, loss_by_the_threat_of_the_terrain)
{
    make_late_game(2);
    state.remove_unit(cities[0]);
    const Tile_coordinate target = state.map.neighbor(get_city_location(0), direction_north);
    set_terrain(target, peak);
    Unit* unit = state.find_unit(infantry[0]);
    unit->terrain_defense = 0;
    unit->hit_points      = 1;
    state.random          = Random{7};
    Random probe{7};
    ASSERT_GT(probe.uniform(19), 0);
    EXPECT_EQ(send(0, Move_command{.unit = infantry[0], .target = target}), Command_result::ok);
    const Game_event event = find_event(Event_type::unit_destroyed, infantry[0]);
    EXPECT_EQ(event.cause, Event_cause::terrain);
    EXPECT_TRUE(event.location == target);
    EXPECT_EQ(state.winner, 1);
}

TEST_F(Elimination, at_the_start_of_the_round)
{
    make_late_game(3);
    const unit_id_t fighter = leave_last_fighter(1);
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.find_unit(fighter), nullptr);
    EXPECT_TRUE(state.players[1].eliminated);
    EXPECT_EQ(state.current_player, 2);
    EXPECT_EQ(state.round,          1);
    EXPECT_EQ(state.winner,         no_player);
}

TEST_F(Elimination, two_players_at_the_start_of_their_rounds)
{
    make_late_game(3);
    leave_last_fighter(1);
    leave_last_fighter(2);
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(count_events(Event_type::player_eliminated), 2);
    EXPECT_EQ(state.winner, 0);
}

TEST_F(Elimination, a_finished_product_is_reported)
{
    make_late_game(2);
    state.find_unit(cities[0])->production          = infantry_unit_type;
    state.find_unit(cities[0])->production_progress = 100;
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    const unit_id_t  product = state.units.back().id;
    const Game_event event   = find_event(Event_type::production_finished, product);
    EXPECT_EQ(event.player,    0);
    EXPECT_EQ(event.unit_type, infantry_unit_type);
    EXPECT_TRUE(event.location == get_city_location(0));
}

} // namespace hextiles::test

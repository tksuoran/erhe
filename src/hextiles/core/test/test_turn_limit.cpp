#include "game_fixture.hpp"

#include "full_view.hpp"
#include "player_view.hpp"
#include "state_hash.hpp"
#include "view_update.hpp"

#include <string>
#include <vector>

namespace hextiles::test {

// Rule R19
class Turn_limit : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        start(5);
    }

    void start(const int limit)
    {
        state.turn                      = 5; // after the protection of 4 turns
        state.parameters.max_turn_count = limit;
    }

    auto add_city(const int player, const Tile_coordinate position) -> unit_id_t
    {
        set_terrain(position, find_city_terrain(2));
        return add(player, get_tiles().get_city_unit_type(2), position);
    }

    void end_turn()
    {
        const int turn = state.turn;
        for (int i = 0; (i < 4) && (state.turn == turn) && (state.winner == no_player); ++i) {
            ASSERT_EQ(send(state.current_player, End_round_command{}), Command_result::ok);
        }
    }

    void expect_win(const int player, const int turn)
    {
        EXPECT_EQ(state.winner, player);
        EXPECT_EQ(state.turn,   turn);
        ASSERT_EQ(count_events(Event_type::game_won), 1);
        EXPECT_EQ(events.back().type,   Event_type::game_won);
        EXPECT_EQ(events.back().cause,  Event_cause::turn_limit);
        EXPECT_EQ(events.back().player, player);
        EXPECT_EQ(get_win_reason(state), Win_reason::turn_limit);
        EXPECT_EQ(send(state.current_player, End_round_command{}), Command_result::game_over);
    }
};

TEST_F(Turn_limit, the_most_cities_win_when_the_last_player_has_ended_the_turn)
{
    add_city(1, {12, 12});
    for (int x = 8; x < 12; ++x) { // more units do not count
        add(0, infantry_unit_type, {static_cast<coordinate_t>(x), 8});
    }
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.winner, no_player);
    const int technology = state.players[0].technology;
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    expect_win(1, 5);
    EXPECT_EQ(state.players[0].technology, technology); // no further round has begun
}

TEST_F(Turn_limit, without_one_the_game_goes_on)
{
    start(0);
    add_city(1, {12, 12});
    end_turn();
    EXPECT_EQ(state.winner, no_player);
    EXPECT_EQ(state.turn,   6);
}

TEST_F(Turn_limit, it_does_not_end_the_game_earlier)
{
    start(7);
    add_city(1, {12, 12});
    end_turn();
    end_turn();
    EXPECT_EQ(state.winner, no_player);
    EXPECT_EQ(state.turn,   7);
    end_turn();
    expect_win(1, 7);
}

TEST_F(Turn_limit, units_break_a_tie_of_the_cities)
{
    add(0, infantry_unit_type, {10, 8});
    end_turn();
    expect_win(0, 5);
}

TEST_F(Turn_limit, a_tie_in_both_goes_on_until_a_turn_ends_with_a_difference)
{
    end_turn();
    EXPECT_EQ(state.winner, no_player);
    EXPECT_EQ(state.turn,   6);
    EXPECT_EQ(state.current_player, 0);
    end_turn();
    EXPECT_EQ(state.winner, no_player);
    EXPECT_EQ(state.turn,   7);
    add(1, infantry_unit_type, {10, 8});
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(state.winner, no_player); // not inside the turn
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    expect_win(1, 7);
}

TEST_F(Turn_limit, of_several_players_only_the_best_two_matter)
{
    make_game(4);
    start(5);
    add_city(1, {12, 12});
    add_city(2, {15, 12});
    end_turn();
    EXPECT_EQ(state.winner, no_player); // players 1 and 2 are equal, the others have less
    add(2, infantry_unit_type, {10, 8});
    end_turn();
    expect_win(2, 6);
}

TEST_F(Turn_limit, who_is_out_does_not_count)
{
    make_game(4);
    start(5);
    for (const int player : {1, 3}) {
        state.remove_unit(cities  [player]);
        state.remove_unit(infantry[player]);
        state.players[player].eliminated = true;
    }
    end_turn();
    EXPECT_EQ(state.winner, no_player); // the two who are left are equal
    add(2, infantry_unit_type, {10, 8});
    end_turn();
    expect_win(2, 6);
}

TEST_F(Turn_limit, a_player_who_resigns_in_the_last_turn)
{
    // Player 2, who would win, resigns as the last one to play: the others are compared
    make_game(3);
    start(5);
    add_city(2, {12, 12});
    add(1, infantry_unit_type, {10, 8});
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_EQ(send(2, Resign_command{}),    Command_result::ok);
    EXPECT_EQ(count_events(Event_type::player_eliminated), 1);
    expect_win(1, 5);
}

TEST_F(Turn_limit, a_player_who_resigns_outside_its_turn_does_not_end_the_last_one)
{
    make_game(3);
    start(5);
    add_city(0, {12, 12});
    add(1, infantry_unit_type, {10, 8});
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_EQ(send(0, Resign_command{}),    Command_result::ok);
    EXPECT_EQ(state.winner, no_player);
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);
    EXPECT_EQ(send(2, End_round_command{}), Command_result::ok);
    expect_win(1, 5);
}

TEST_F(Turn_limit, the_last_player_left_wins_as_before)
{
    EXPECT_EQ(send(0, Resign_command{}), Command_result::ok);
    EXPECT_EQ(state.winner, 1);
    EXPECT_EQ(events.back().type,    Event_type::game_won);
    EXPECT_EQ(events.back().cause,   Event_cause::none);
    EXPECT_EQ(get_win_reason(state), Win_reason::last_player);
}

TEST_F(Turn_limit, a_turn_with_several_rounds_ends_with_its_last_round)
{
    state.parameters.protection_turn_count = 2;
    state.parameters.max_turn_count        = 3;
    state.turn                             = 1;
    add_city(1, {12, 12});
    int command_count = 0;
    while (state.winner == no_player) {
        ASSERT_LT(command_count, 100);
        ASSERT_EQ(send(state.current_player, End_round_command{}), Command_result::ok);
        ++command_count;
    }
    const Game_parameters& p = state.parameters;
    EXPECT_EQ(command_count, 2 * (get_round_count(p, 1) + get_round_count(p, 2) + get_round_count(p, 3)));
    expect_win(1, 3);
}

// While the game runs a player is not told how many cities the others have; at the end everybody is told all
TEST_F(Turn_limit, the_counts_are_told_at_the_end_only)
{
    add_city(1, {12, 12});
    std::vector<Player_view> views(2);
    for (int player = 0; player < 2; ++player) {
        make_player_view(get_tiles(), state, player, {}, views[player]);
        EXPECT_TRUE(views[player].player_counts.empty());
        EXPECT_EQ(views[player].parameters.max_turn_count, 5);
        EXPECT_EQ(get_win_reason(views[player]), Win_reason::none);
    }
    const std::vector<Player_count> counts{Player_count{.cities = 1, .units = 1}, Player_count{.cities = 2, .units = 1}};
    Player_view full;
    make_full_view(get_tiles(), state, {}, full);
    EXPECT_TRUE(full.player_counts == counts);

    end_turn();
    for (int player = 0; player < 2; ++player) {
        Player_view after;
        View_update update;
        make_player_view(get_tiles(), state, player, events, after);
        EXPECT_TRUE(after.player_counts == counts);
        EXPECT_EQ(get_win_reason(after), Win_reason::turn_limit);
        EXPECT_EQ(after.events.back().cause, Event_cause::turn_limit);
        EXPECT_EQ(make_view_update(views[player], after, update), View_change::changed);

        Player_view refused = views[player];
        View_update changed = update;
        changed.player_counts.pop_back();
        EXPECT_EQ(apply_view_update(get_tiles(), changed, refused), View_update_result::does_not_fit);
        changed        = update;
        changed.winner = no_player;
        EXPECT_EQ(apply_view_update(get_tiles(), changed, refused), View_update_result::does_not_fit);
        EXPECT_EQ(apply_view_update(get_tiles(), update, views[player]), View_update_result::ok);
        EXPECT_TRUE(views[player] == after);
    }
}

TEST_F(Turn_limit, turns_left)
{
    EXPECT_EQ(get_turns_left(40, 1),  40);
    EXPECT_EQ(get_turns_left(40, 40), 1);
    EXPECT_EQ(get_turns_left(40, 41), 0);
    EXPECT_EQ(get_turns_left(0,  7),  0);
}

TEST_F(Turn_limit, changes_the_state_hash_only_when_there_is_one)
{
    const uint64_t with_limit = get_state_hash(state);
    state.parameters.max_turn_count = 6;
    EXPECT_NE(get_state_hash(state), with_limit);
    state.parameters.max_turn_count = 0;
    EXPECT_NE(get_state_hash(state), with_limit);
}

} // namespace hextiles::test

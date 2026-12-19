#include "game_fixture.hpp"

#include "full_view.hpp"
#include "player_view.hpp"

namespace hextiles::test {

namespace {

[[nodiscard]] auto full_view_of(const Game_state& state, const std::vector<Game_event>& events = {}) -> Player_view
{
    Player_view view;
    make_full_view(get_tiles(), state, events, view);
    return view;
}

}

class Full_view : public Game_fixture
{
};

TEST_F(Full_view, has_every_hex_and_every_unit_in_full)
{
    load(add(1, 21, get_city_location(1)), infantry[1]);
    state.turn = 3;
    const Player_view view = full_view_of(state);
    EXPECT_TRUE(view.own_units == state.units);
    EXPECT_TRUE(view.enemy_units.empty());
    EXPECT_TRUE(view.known_terrain.terrain == state.map);
    state.map.for_each_tile(
        [&view](const Tile_coordinate position) -> void {
            EXPECT_TRUE(view.known_terrain.is_known(position));
            EXPECT_TRUE(view.is_visible(position));
        }
    );
    EXPECT_EQ(view.player,          no_player);
    EXPECT_EQ(view.turn,            3);
    EXPECT_EQ(view.round,           state.round);
    EXPECT_EQ(view.current_player,  state.current_player);
    EXPECT_EQ(view.winner,          no_player);
    EXPECT_EQ(view.players.size(),  2u);
    EXPECT_EQ(view.players[1].name, "Player 2");
    EXPECT_TRUE(view.parameters == get_public_parameters(state.parameters));
}

TEST_F(Full_view, has_the_events_in_full)
{
    const Game_event attack{
        .type = Event_type::attack, .player = 1, .other_player = 0, .unit = 7, .unit_type = 2,
        .location = Tile_coordinate{3, 4}, .other_location = Tile_coordinate{3, 5}
    };
    const Game_event damage{
        .type = Event_type::unit_damaged, .cause = Event_cause::terrain, .player = 1, .unit = 7, .unit_type = 2,
        .location = Tile_coordinate{3, 4}, .amount = 2
    };
    const Game_event  won{.type = Event_type::game_won, .player = 1};
    const Player_view view = full_view_of(state, {attack, damage, won});
    ASSERT_EQ(view.events.size(), 3u);
    EXPECT_TRUE(
        view.events[0] == (Known_event{
            .type = Event_type::attack, .player = 1, .other_player = 0, .unit = 7, .unit_type = 2,
            .location = Tile_coordinate{3, 4}, .other_location = Tile_coordinate{3, 5}
        })
    );
    EXPECT_TRUE(
        view.events[1] == (Known_event{
            .type = Event_type::unit_damaged, .cause = Event_cause::terrain, .player = 1, .unit = 7, .unit_type = 2,
            .location = Tile_coordinate{3, 4}, .amount = 2
        })
    );
    EXPECT_TRUE(view.events[2] == (Known_event{.type = Event_type::game_won, .player = 1}));
}

TEST_F(Full_view, keeps_nothing_of_what_the_view_held)
{
    Player_view view;
    make_player_view(get_tiles(), state, 0, {}, view);
    make_full_view(get_tiles(), state, {}, view);
    EXPECT_TRUE(view == full_view_of(state));
}

} // namespace hextiles::test

#include "game_fixture.hpp"
#include "random_game.hpp"

#include "player_view.hpp"
#include "view_update.hpp"

#include <string>

namespace hextiles::test {

class View_updates : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        make_player_view(get_tiles(), state, 0, {}, view);
    }

    // The update from the current view to the view of the state
    [[nodiscard]] auto make_update() -> View_change
    {
        Player_view after;
        make_player_view(get_tiles(), state, 0, {}, after);
        return make_view_update(view, after, update);
    }

    [[nodiscard]] auto is_refused() -> bool
    {
        const Player_view  before = view;
        const bool         result = (apply_view_update(get_tiles(), update, view) == View_update_result::does_not_fit);
        EXPECT_TRUE(view == before);
        return result;
    }

    Player_view view;
    View_update update;
};

TEST_F(View_updates, what_the_player_can_not_notice_makes_no_update)
{
    add(1, infantry_unit_type, Tile_coordinate{10, 12});
    state.players[1].technology = 50;
    EXPECT_EQ(make_update(), View_change::none);
    state.players[0].technology = 50;
    EXPECT_EQ(make_update(), View_change::changed);
}

TEST_F(View_updates, an_update_has_only_the_changes)
{
    state.find_unit(infantry[0])->fuel = 3;
    EXPECT_EQ(make_update(), View_change::changed);
    ASSERT_EQ(update.own_units.size(), 1u);
    EXPECT_EQ(update.own_units[0].id, infantry[0]);
    EXPECT_TRUE(update.terrain.empty());
    EXPECT_TRUE(update.shown.empty());
    EXPECT_TRUE(update.hidden.empty());
    EXPECT_TRUE(update.enemy_units.empty());
}

TEST_F(View_updates, an_update_that_does_not_fit_changes_nothing)
{
    ASSERT_EQ(make_update(), View_change::none);
    const View_update valid = update;
    const Unit        unit  = view.own_units.at(0);
    const Enemy_unit  enemy{.id = 99, .player = 1, .type = 1, .location = Tile_coordinate{1, 1}};

    update.current_player = 2;                                                            EXPECT_TRUE(is_refused()); update = valid;
    update.current_player = -1;                                                           EXPECT_TRUE(is_refused()); update = valid;
    update.winner = 2;                                                                    EXPECT_TRUE(is_refused()); update = valid;
    update.eliminated_players = {3};                                                      EXPECT_TRUE(is_refused()); update = valid;
    update.shown  = {Tile_coordinate{20, 0}};                                             EXPECT_TRUE(is_refused()); update = valid;
    update.hidden = {Tile_coordinate{0, -1}};                                             EXPECT_TRUE(is_refused()); update = valid;
    update.terrain = {Terrain_change{.position = Tile_coordinate{0, 16}}};                EXPECT_TRUE(is_refused()); update = valid;
    update.terrain = {Terrain_change{.terrain_tile = 65535}};                             EXPECT_TRUE(is_refused()); update = valid;
    update.removed_own_units   = {infantry[1]};                                           EXPECT_TRUE(is_refused()); update = valid;
    update.removed_enemy_units = {99};                                                    EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].player     = 1;                        EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].type       = 1000;                     EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].production = -1;                       EXPECT_TRUE(is_refused()); update = valid;
    update.own_units = {unit}; update.own_units[0].location   = Tile_coordinate{-1, 0};   EXPECT_TRUE(is_refused()); update = valid;
    update.enemy_units = {enemy}; update.enemy_units[0].player = 0;                       EXPECT_TRUE(is_refused()); update = valid;
    update.enemy_units = {enemy}; update.enemy_units[0].type   = -1;                      EXPECT_TRUE(is_refused()); update = valid;
    update.events = {Known_event{.player = 7}};                                           EXPECT_TRUE(is_refused()); update = valid;
    update.events = {Known_event{.player = 0, .location = Tile_coordinate{50, 50}}};      EXPECT_TRUE(is_refused()); update = valid;
    update.enemy_units = {enemy};
    EXPECT_EQ(apply_view_update(get_tiles(), update, view), View_update_result::ok);
}

TEST(View_updates_of_a_game, the_updates_of_a_random_game_give_the_full_views)
{
    for (const Start start : {Start::with_city, Start::without_city}) {
        for (int player_count = 2; player_count <= 4; ++player_count) {
            Game_state               state = make_random_game_state(uint64_t{30} + static_cast<uint64_t>(player_count), player_count, start);
            Random                   random{77};
            std::vector<Game_event>  events;
            std::vector<std::string> names;
            for (const Player& player : state.players) {
                names.push_back(player.name);
            }
            std::vector<Player_view> views;
            for (int player = 0; player < player_count; ++player) {
                views.push_back(make_empty_view(player, state.map.width(), state.map.height(), get_public_parameters(state.parameters), names));
            }
            Player_view full;
            View_update update;
            int         unnoticed_count = 0;
            for (int attempt = 0; (attempt < 8000) && (state.winner == no_player); ++attempt) {
                const Game_command command = make_random_command(state, start, random);
                if (execute(get_tiles(), state, state.current_player, command, events) != Command_result::ok) {
                    continue;
                }
                for (int player = 0; player < player_count; ++player) {
                    Player_view& view = views[player];
                    make_player_view(get_tiles(), state, player, events, full);
                    if (make_view_update(view, full, update) == View_change::none) {
                        ++unnoticed_count;
                        view.events.clear();
                    } else {
                        ASSERT_EQ(apply_view_update(get_tiles(), update, view), View_update_result::ok);
                    }
                    ASSERT_TRUE(view == full) << "attempt " << attempt << " player " << player;
                }
            }
            EXPECT_GT(unnoticed_count, 0);
        }
    }
}

} // namespace hextiles::test

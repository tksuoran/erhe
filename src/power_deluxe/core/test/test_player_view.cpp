#include "game_fixture.hpp"
#include "random_game.hpp"

#include "player_view.hpp"
#include "vision.hpp"

#include <algorithm>
#include <optional>

namespace power_deluxe::test {

namespace {

[[nodiscard]] auto view_of(const Game_state& state, const int player, const std::vector<Game_event>& events = {}) -> Player_view
{
    Player_view view;
    make_player_view(get_tiles(), state, player, events, view);
    return view;
}

[[nodiscard]] auto has_bit(const uint32_t mask, const int player) -> bool
{
    return (mask & (1u << static_cast<uint32_t>(player))) != 0u;
}

// Changes everything about the others that the player may not know
[[nodiscard]] auto change_secrets(const Game_state& state, const int player) -> Game_state
{
    Game_state changed = state;
    changed.random          = Random{12345};
    changed.parameters.seed = 12345;
    for (int other = 0; other < state.get_player_count(); ++other) {
        if (other != player) {
            changed.players[other].technology += 7;
            changed.known_terrain[other].learn(Tile_coordinate{0, 0}, 1);
        }
    }
    state.map.for_each_tile(
        [&state, &changed, player](const Tile_coordinate position) -> void {
            if (!state.known_terrain[player].is_known(position)) {
                changed.map.set_terrain_tile(position, 1);
            }
        }
    );
    for (Unit& unit : changed.units) {
        if (unit.player == player) {
            continue;
        }
        unit.experience          += 1;
        unit.hit_points          += 1;
        unit.terrain_defense     += 1;
        unit.fuel                += 1;
        unit.move_points         += 1;
        unit.moved                = !unit.moved;
        unit.cargo_used          += 1;
        unit.loading_count       += 1;
        unit.production          += 1;
        unit.production_progress += 1;
        unit.name                 = "secret";
    }
    std::erase_if(
        changed.units,
        [&state, player](const Unit& unit) -> bool { return !has_bit(get_witness_mask(get_tiles(), state, unit), player); }
    );
    return changed;
}

}

class Player_views : public Game_fixture
{
};

TEST_F(Player_views, a_player_has_its_own_units_in_full_and_the_public_data)
{
    const unit_id_t transport = add(0, 21, get_city_location(0));
    load(transport, infantry[0]);
    state.players[0].technology = 41;
    state.turn                  = 3;
    const Player_view view = view_of(state, 0);
    ASSERT_EQ(view.own_units.size(), 3u);
    for (const Unit& unit : view.own_units) {
        EXPECT_TRUE(unit == *state.find_unit(unit.id));
    }
    EXPECT_EQ(view.player,          0);
    EXPECT_EQ(view.technology,      41);
    EXPECT_EQ(view.turn,            3);
    EXPECT_EQ(view.current_player,  0);
    EXPECT_EQ(view.winner,          no_player);
    EXPECT_EQ(view.players.size(),  2u);
    EXPECT_EQ(view.players[1].name, "Player 2");
    EXPECT_TRUE(view.known_terrain == state.known_terrain[0]);
    EXPECT_TRUE(view.parameters == get_public_parameters(state.parameters));
}

TEST_F(Player_views, an_enemy_is_in_the_view_only_while_it_is_seen)
{
    const unit_id_t enemy = add(1, infantry_unit_type, Tile_coordinate{3, 4});
    const Player_view view = view_of(state, 0);
    ASSERT_EQ(view.enemy_units.size(), 1u);
    EXPECT_TRUE(view.enemy_units[0] == (Enemy_unit{.id = enemy, .player = 1, .type = infantry_unit_type, .location = Tile_coordinate{3, 4}}));
    state.find_unit(enemy)->location = Tile_coordinate{10, 12};
    EXPECT_TRUE(view_of(state, 0).enemy_units.empty());
}

// Rule R22
TEST_F(Player_views, the_hit_points_of_an_enemy_in_sight_are_told_when_the_game_shows_them)
{
    const unit_id_t enemy = add(1, infantry_unit_type, Tile_coordinate{3, 4});
    state.find_unit(enemy)->hit_points = 2;
    EXPECT_FALSE(view_of(state, 0).enemy_units.at(0).hit_points.has_value());
    state.parameters.enemy_health = Enemy_health::shown;
    EXPECT_EQ(view_of(state, 0).enemy_units.at(0).hit_points, std::optional<int>{2});
}

TEST_F(Player_views, an_attack_by_an_unseen_unit_does_not_tell_where_it_is)
{
    const Game_event event{
        .type           = Event_type::attack,
        .player         = 1,
        .other_player   = 0,
        .unit           = 77,
        .unit_type      = 22,
        .location       = Tile_coordinate{3, 4},
        .other_location = Tile_coordinate{2, 4},
        .seen_by        = 1u << 1u
    };
    const std::optional<Known_event> attacked = reduce_event(event, 0);
    ASSERT_TRUE(attacked.has_value());
    EXPECT_EQ(attacked->player,    1);
    EXPECT_EQ(attacked->unit,      no_unit_id);
    EXPECT_EQ(attacked->unit_type, Unit_none);
    EXPECT_FALSE(attacked->location.has_value());
    EXPECT_TRUE(attacked->other_location.value() == event.other_location);
    EXPECT_FALSE(reduce_event(event, 2).has_value());

    // One who sees the attacker does not learn whom it attacks
    Game_event seen = event;
    seen.seen_by |= 1u << 2u;
    const std::optional<Known_event> witnessed = reduce_event(seen, 2);
    ASSERT_TRUE(witnessed.has_value());
    EXPECT_EQ(witnessed->unit,         77u);
    EXPECT_EQ(witnessed->other_player, no_player);
    EXPECT_FALSE(witnessed->other_location.has_value());
}

TEST_F(Player_views, damage_is_known_to_the_owner_and_to_an_opponent_who_sees_the_unit)
{
    Game_event event{
        .type         = Event_type::unit_damaged,
        .cause        = Event_cause::combat,
        .player       = 1,
        .other_player = 0,
        .unit         = 77,
        .unit_type    = infantry_unit_type,
        .amount       = 3,
        .seen_by      = (1u << 1u) | (1u << 2u)
    };
    EXPECT_EQ   (reduce_event(event, 1).value().amount, 3);
    EXPECT_FALSE(reduce_event(event, 0).has_value()); // an unseen unit of the attacking stack
    EXPECT_FALSE(reduce_event(event, 2).has_value()); // sees the unit but does not fight it
    event.seen_by |= 1u;
    EXPECT_EQ   (reduce_event(event, 0).value().amount, 3);
}

TEST_F(Player_views, everyone_learns_who_is_out_and_who_has_won)
{
    for (const Event_type type : {Event_type::player_eliminated, Event_type::game_won}) {
        const std::optional<Known_event> event = reduce_event(Game_event{.type = type, .player = 1}, 0);
        ASSERT_TRUE(event.has_value());
        EXPECT_EQ(event->player, 1);
    }
}

TEST_F(Player_views, a_refusal_does_not_tell_that_a_unit_exists)
{
    EXPECT_EQ(hide_foreign_unit(Command_result::not_own_unit), Command_result::no_such_unit);
    EXPECT_EQ(hide_foreign_unit(Command_result::no_such_unit), Command_result::no_such_unit);
    EXPECT_EQ(hide_foreign_unit(Command_result::out_of_fuel),  Command_result::out_of_fuel);
}

TEST(Player_view_secrets, a_view_does_not_depend_on_what_the_player_can_not_know)
{
    int hidden_unit_count = 0;
    int seen_unit_count   = 0;
    for (int player_count = 2; player_count <= 4; ++player_count) {
        Game_state              state = make_random_game_state(uint64_t{20} + static_cast<uint64_t>(player_count), player_count, Start::with_city);
        Random                  random{99};
        std::vector<Game_event> events;
        Player_vision           vision;
        for (int attempt = 0; (attempt < 4000) && (state.winner == no_player); ++attempt) {
            const Game_command   command = make_random_command(state, Start::with_city, random);
            const Command_result result  = execute(get_tiles(), state, state.current_player, command, events);
            if ((result != Command_result::ok) || ((attempt % 20) != 0)) {
                continue;
            }
            for (int player = 0; player < player_count; ++player) {
                const Player_view view    = view_of(state, player, events);
                const Game_state  changed = change_secrets(state, player);
                hidden_unit_count += static_cast<int>(state.units.size() - changed.units.size());
                ASSERT_TRUE(view_of(changed, player, events) == view) << "attempt " << attempt;

                compute_vision(get_tiles(), state, player, vision);
                ASSERT_TRUE(view.visible == vision.visible);
                ASSERT_EQ(view.enemy_units.size(), vision.enemy_units.size());
                for (const Enemy_unit& enemy : view.enemy_units) {
                    ASSERT_TRUE(vision.is_enemy_visible(enemy.id));
                    ++seen_unit_count;
                }
            }
        }
    }
    EXPECT_GT(hidden_unit_count, 0);
    EXPECT_GT(seen_unit_count,   0);
}

} // namespace power_deluxe::test

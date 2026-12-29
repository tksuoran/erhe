#include "game_fixture.hpp"

#include "vision.hpp"

namespace power_deluxe::test {

class Vision : public Game_fixture
{
protected:
    [[nodiscard]] auto see(const int player = 0) -> const Player_vision&
    {
        compute_vision(get_tiles(), state, player, vision);
        return vision;
    }

    Player_vision vision;
};

TEST_F(Vision, a_player_sees_the_hexes_within_the_vision_range_of_its_units)
{
    // City size 4 has range 4, infantry 2, so the city covers the infantry
    const Player_vision& seen = see();
    int visible_count = 0;
    state.map.for_each_tile(
        [this, &seen, &visible_count](const Tile_coordinate position) -> void {
            const bool expected = state.map.distance(get_city_location(0), position) <= 4;
            EXPECT_EQ(seen.is_visible(position), expected) << position.x << "," << position.y;
            visible_count += seen.is_visible(position) ? 1 : 0;
        }
    );
    // 1 + 3 * 4 * 5 hexes in 4 rings
    EXPECT_EQ(visible_count, 61);
}

TEST_F(Vision, a_carried_unit_sees_nothing)
{
    const unit_id_t carried = add(0, infantry_unit_type, Tile_coordinate{10, 10});
    EXPECT_TRUE(see().is_visible(Tile_coordinate{10, 10}) == true);
    state.find_unit(carried)->carrier = cities[0];
    EXPECT_FALSE(see().is_visible(Tile_coordinate{10, 10}));
}

TEST_F(Vision, an_enemy_is_seen_when_it_is_within_its_visible_from_range_of_an_own_unit)
{
    // Infantry is visible from 3 hexes. The city (0, 4) has the distance 3 to (3, 4) and 4 to (4, 4)
    ASSERT_EQ(state.map.distance(get_city_location(0), Tile_coordinate{3, 4}), 3);
    ASSERT_EQ(state.map.distance(get_city_location(0), Tile_coordinate{4, 4}), 4);
    const unit_id_t near_enemy = add(1, infantry_unit_type, Tile_coordinate{3, 4});
    const unit_id_t far_enemy  = add(1, infantry_unit_type, Tile_coordinate{4, 4}); // visible hex, too far to be seen

    const Player_vision& seen = see();
    EXPECT_TRUE(seen.is_visible(Tile_coordinate{4, 4}));
    EXPECT_TRUE (seen.is_enemy_visible(near_enemy));
    EXPECT_FALSE(seen.is_enemy_visible(far_enemy));
}

TEST_F(Vision, one_unit_must_both_see_far_enough_and_be_close_enough)
{
    // A submarine is visible from 2. The buggy is at 2 but sees 1, the fighter sees 4 but is at 4.
    constexpr unit_t buggy_type     = 9;
    constexpr unit_t fighter_type   = 10;
    constexpr unit_t submarine_type = 22;
    const Tile_coordinate position{10, 8};
    const unit_id_t submarine = add(1, submarine_type, position);
    const unit_id_t buggy     = add(0, buggy_type,     Tile_coordinate{10, 10});
    add(0, fighter_type, Tile_coordinate{10, 4});
    EXPECT_TRUE (see().is_visible(position));
    EXPECT_FALSE(see().is_enemy_visible(submarine));
    EXPECT_EQ(get_witness_mask(get_tiles(), state, *state.find_unit(submarine)), 2u);

    state.find_unit(buggy)->location = Tile_coordinate{10, 9};
    EXPECT_TRUE(see().is_enemy_visible(submarine));
    EXPECT_EQ(get_witness_mask(get_tiles(), state, *state.find_unit(submarine)), 3u);
}

TEST_F(Vision, a_settler_is_visible_from_four_hexes)
{
    const unit_id_t settler = add(1, Unit_settler, Tile_coordinate{4, 4});
    EXPECT_TRUE(see().is_enemy_visible(settler));
}

TEST_F(Vision, an_enemy_in_a_hex_nobody_sees_is_not_seen)
{
    const unit_id_t enemy = add(1, Unit_settler, Tile_coordinate{10, 10});
    EXPECT_FALSE(see().is_enemy_visible(enemy));
}

TEST_F(Vision, a_carried_enemy_is_not_seen_and_the_own_units_are_never_enemies)
{
    const unit_id_t enemy = add(1, Unit_settler, Tile_coordinate{3, 4});
    EXPECT_TRUE(see().is_enemy_visible(enemy));
    state.find_unit(enemy)->carrier = cities[1];
    EXPECT_FALSE(see().is_enemy_visible(enemy));
    EXPECT_FALSE(see().is_enemy_visible(infantry[0]));
}

TEST_F(Vision, a_carried_unit_does_not_see_an_enemy)
{
    // Only the carried unit is near the enemy; the city is far
    const unit_id_t scout = add(0, infantry_unit_type, Tile_coordinate{10, 10});
    const unit_id_t enemy = add(1, infantry_unit_type, Tile_coordinate{11, 10});
    EXPECT_TRUE(see().is_enemy_visible(enemy));
    state.find_unit(scout)->carrier = cities[0];
    EXPECT_FALSE(see().is_enemy_visible(enemy));
}

TEST_F(Vision, the_vision_of_the_other_player_is_its_own)
{
    EXPECT_FALSE(see(1).is_visible(get_city_location(0))); // distance 5 from the city of player 1
}

TEST_F(Vision, terrain_known_at_the_start_is_what_the_units_see)
{
    const Known_terrain& known = state.known_terrain.at(0);
    state.map.for_each_tile(
        [this, &known](const Tile_coordinate position) -> void {
            EXPECT_EQ(known.is_known(position), state.map.distance(get_city_location(0), position) <= 4);
        }
    );
    EXPECT_FALSE(state.known_terrain.at(0).is_known(Tile_coordinate{10, 10}));
    EXPECT_FALSE(state.known_terrain.at(1).is_known(Tile_coordinate{10, 10}));
}

TEST_F(Vision, a_move_reveals_terrain_and_known_terrain_stays_known)
{
    const unit_id_t scout = add(0, infantry_unit_type, Tile_coordinate{10, 10}); // vision 2
    EXPECT_TRUE (state.known_terrain[0].is_known(Tile_coordinate{10, 12}));
    EXPECT_FALSE(state.known_terrain[0].is_known(Tile_coordinate{10, 7}));

    // The terrain is remembered as it was seen
    const terrain_tile_t seen_tile = state.map.get_terrain_tile(Tile_coordinate{10, 12});
    state.map.set_terrain_tile(Tile_coordinate{10, 12}, get_tiles().get_terrain_tile_from_terrain(1));

    EXPECT_EQ(send(0, Move_command{.unit = scout, .target = Tile_coordinate{10, 9}}), Command_result::ok);
    EXPECT_TRUE(state.known_terrain[0].is_known(Tile_coordinate{10, 7})); // distance 2 from (10, 9)
    EXPECT_TRUE(state.known_terrain[0].is_known(Tile_coordinate{10, 12})); // distance 3 now
    EXPECT_EQ(state.known_terrain[0].terrain.get_terrain_tile(Tile_coordinate{10, 12}), seen_tile);
    EXPECT_FALSE(state.known_terrain[1].is_known(Tile_coordinate{10, 7}));
}

TEST(Vision_of_the_definitions, every_unit_sees_the_enemies_next_to_it)
{
    // check_enter_hex() gives other refusals for a hex with an enemy, also for one the player does not see
    constexpr const char* reason =
        ": the refusals of moves and unloads would tell of an enemy the player does not see (rule R12). "
        "Hide that in check_enter_hex() and execute() before a type like this is allowed.";
    const Tiles& tiles = get_tiles();
    for (unit_t type = Unit_none + 1; type < static_cast<unit_t>(tiles.get_unit_type_count()); ++type) {
        const Unit_type& unit_type   = tiles.get_unit_type(type);
        const bool       is_in_games = can_be_produced(unit_type) || ((unit_type.city_size > 0) && (tiles.get_city_unit_type(unit_type.city_size) == type));
        if (!is_in_games) {
            continue;
        }
        for (const Unit_mode mode : {Unit_mode::normal, Unit_mode::low}) {
            if ((mode == Unit_mode::low) && !has_low_mode(unit_type)) {
                continue;
            }
            const Mode_values values = get_mode_values(unit_type, mode);
            EXPECT_GE(values.visible_from_range, 1) << unit_type.name << " is not visible from the next hex" << reason;
            EXPECT_GE(values.vision_range,       1) << unit_type.name << " does not see the next hex"        << reason;
        }
    }
    EXPECT_TRUE(can_be_produced(tiles.get_unit_type(Unit_settler))); // the units of the start are among them
}

} // namespace power_deluxe::test

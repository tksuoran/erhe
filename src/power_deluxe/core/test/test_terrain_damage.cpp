#include "game_fixture.hpp"

#include "building.hpp"
#include "combat.hpp"
#include "player_view.hpp"
#include "tile_shape.hpp"
#include "view_update.hpp"

#include <algorithm>
#include <cstdint>
#include <optional>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr terrain_t swamp          = 8; // has no strength
constexpr terrain_t broken_bridge  = 10;
constexpr terrain_t bridge_ns      = 11;
constexpr terrain_t broken_road    = 22;
constexpr terrain_t broken_plain   = 40;
constexpr terrain_t forest         = 41;
constexpr terrain_t jungle         = 43;
constexpr unit_t    engineers_type = 5;
constexpr unit_t    artillery_type = 25; // range 8, attack 4 against ground, 3 shots, 18 turns, vision 2
constexpr int       many_hit_points = 100;

}

// Rule R21. Player 0 has a gun 4 hexes from the target and a unit that sees the target, and nobody is there.
class Terrain_damage : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn = 5; // after the protection
        gun        = add(0, artillery_type,     home);
        spotter    = add(0, infantry_unit_type, beside_target);
    }

    [[nodiscard]] auto fire(const Tile_coordinate position) -> Command_result
    {
        return send(0, Ranged_attack_command{.unit = gun, .target = position});
    }

    // With the first seed that damages the terrain, or with the first one that does not
    void fire_until_damage(const int wanted_count)
    {
        const Game_state before = state;
        for (uint64_t seed = 1; seed < 1000; ++seed) {
            state        = before;
            state.random = Random{seed};
            ASSERT_EQ(fire(target), Command_result::ok);
            if (count_events(Event_type::terrain_damaged) == wanted_count) {
                return;
            }
        }
        FAIL() << "no seed gives the result";
    }

    [[nodiscard]] auto get_terrain(const Tile_coordinate position) const -> terrain_t
    {
        return get_tiles().get_terrain_from_tile(state.map.get_terrain_tile(position));
    }

    [[nodiscard]] auto get_view(const int player, const Game_state& of_state) const -> Player_view
    {
        Player_view view;
        make_player_view(get_tiles(), of_state, player, events, view);
        return view;
    }

    // A unit in low mode in the target, which nobody who is 2 hexes away sees
    void hide_enemy()
    {
        hidden = add(1, infantry_unit_type, target);
        Unit& unit = *state.find_unit(hidden);
        unit.mode       = Unit_mode::low;
        unit.hit_points = many_hit_points;
    }

    const Tile_coordinate home         {10, 13};
    const Tile_coordinate target       {10,  9};
    const Tile_coordinate beside_target{10, 11}; // 2 hexes away
    unit_id_t             gun    {no_unit_id};
    unit_id_t             spotter{no_unit_id};
    unit_id_t             hidden {no_unit_id};
};

TEST_F(Terrain_damage, refusals)
{
    EXPECT_EQ(fire(beside_target), Command_result::own_unit_in_target);
    set_terrain(target, forest);
    state.known_terrain[0].known[static_cast<std::size_t>(target.x) + (static_cast<std::size_t>(target.y) * 20u)] = false;
    EXPECT_EQ(fire(target), Command_result::target_not_explored);
    state.known_terrain[0].learn(target, state.map.get_terrain_tile(target));
    state.turn = 4;
    EXPECT_EQ(fire(target), Command_result::protection_in_force);
    state.turn = 5;
    EXPECT_EQ(fire(state.map.neighbor(home, direction_north)), Command_result::target_not_in_range);
    const Unit before = *state.find_unit(gun);
    EXPECT_EQ(fire(target), Command_result::ok);
    EXPECT_EQ(state.find_unit(gun)->shots_fired, 1);
    EXPECT_EQ(state.find_unit(gun)->ammunition,  before.ammunition - 1);
    EXPECT_EQ(state.find_unit(gun)->move_points, before.move_points);
    state.find_unit(gun)->shots_fired = 3;
    EXPECT_EQ(fire(target), Command_result::no_shot_left);
}

TEST_F(Terrain_damage, the_roll_reaches_the_strength)
{
    // Attack 4 * (10 + 10) / 10 = 8 against the strength 5 of a forest and 4 of plain
    const Unit_type& type = get_tiles().get_unit_type(artillery_type);
    EXPECT_DOUBLE_EQ(get_terrain_damage_chance(get_tiles(), type, 10, forest),                3.0 / 8.0);
    EXPECT_DOUBLE_EQ(get_terrain_damage_chance(get_tiles(), type, 10, Terrain_default),       4.0 / 8.0);
    EXPECT_DOUBLE_EQ(get_terrain_damage_chance(get_tiles(), type, 15, Terrain_default),       6.0 / 10.0);
    EXPECT_DOUBLE_EQ(get_terrain_damage_chance(get_tiles(), type, 10, swamp),                 0.0);
    EXPECT_DOUBLE_EQ(get_terrain_damage_chance(get_tiles(), type, 10, Terrain_fortress),      0.0); // it would become itself
    EXPECT_DOUBLE_EQ(get_terrain_damage_chance(get_tiles(), type, 10, find_city_terrain(4)),  0.0);
    EXPECT_DOUBLE_EQ(get_terrain_damage_chance(get_tiles(), get_tiles().get_unit_type(22), 15, Terrain_default), 0.0); // the submarine has no attack against ground

    set_terrain(target, forest);
    const Game_state before = state;
    int              count  = 0;
    for (uint64_t seed = 1; seed <= 2000; ++seed) {
        state        = before;
        state.random = Random{seed};
        Random    expected   = state.random;
        const int draw       = expected.uniform(80);
        ASSERT_EQ(fire(target), Command_result::ok);
        ASSERT_EQ(get_terrain(target), (draw >= 50) ? broken_plain : forest);
        ASSERT_TRUE(state.random == expected);
        count += (draw >= 50) ? 1 : 0;
    }
    EXPECT_NEAR(static_cast<double>(count) / 2000.0, 3.0 / 8.0, 0.04);
}

TEST_F(Terrain_damage, a_road_breaks_and_can_be_built_again)
{
    const Tile_coordinate north = state.map.neighbor(target, direction_north);
    static_cast<void>(place_terrain(get_tiles(), state.map, north,  Terrain_road));
    static_cast<void>(place_terrain(get_tiles(), state.map, target, Terrain_road));
    reveal_terrain(get_tiles(), state, *state.find_unit(spotter));
    const terrain_tile_t linked = state.map.get_terrain_tile(target);
    ASSERT_NO_FATAL_FAILURE(fire_until_damage(1));
    EXPECT_EQ(get_terrain(target), broken_road);
    EXPECT_EQ(events.back().amount, broken_road);
    EXPECT_TRUE(events.back().location == target);
    EXPECT_EQ(state.map.get_terrain_tile(north), get_tiles().get_terrain_group_tile(get_tiles().get_terrain_type(Terrain_road).group, 1u << direction_south));

    const unit_id_t settler = add(0, Unit_settler, target);
    ASSERT_EQ(send(0, Build_command{.unit = settler, .building = Building::road}), Command_result::ok);
    EXPECT_EQ(get_terrain(target), Terrain_road);
    EXPECT_EQ(state.map.get_terrain_tile(target), linked);
}

TEST_F(Terrain_damage, a_bridge_breaks_and_can_be_built_again)
{
    const Tile_coordinate north = state.map.neighbor(target, direction_north);
    place_terrain(get_tiles(), state.map, north, Terrain_road);
    place_terrain(get_tiles(), state.map, target, Terrain_bridge);
    reveal_terrain(get_tiles(), state, *state.find_unit(spotter));
    const terrain_tile_t linked = state.map.get_terrain_tile(north);
    ASSERT_NO_FATAL_FAILURE(fire_until_damage(1));
    EXPECT_EQ(get_terrain(target), broken_bridge);
    EXPECT_NE(state.map.get_terrain_tile(north), linked);
    const unit_id_t engineers = add(0, engineers_type, target);
    ASSERT_EQ(send(0, Build_command{.unit = engineers, .building = Building::bridge}), Command_result::ok);
    for (int turn = 0; turn < 3; ++turn) {
        ASSERT_EQ(send(0, End_round_command{}), Command_result::ok);
        ASSERT_EQ(send(1, End_round_command{}), Command_result::ok);
    }
    EXPECT_EQ(get_terrain(target), Terrain_bridge);
    EXPECT_EQ(state.map.get_terrain_tile(north), linked);
}

TEST_F(Terrain_damage, a_jungle_becomes_a_forest_with_the_shape_for_its_neighbors)
{
    const Tile_coordinate south = state.map.neighbor(target, direction_south);
    static_cast<void>(place_terrain(get_tiles(), state.map, south, forest));
    set_terrain(target, jungle);
    ASSERT_NO_FATAL_FAILURE(fire_until_damage(1));
    const int group = get_tiles().get_terrain_type(forest).group;
    EXPECT_EQ(state.map.get_terrain_tile(target), get_tiles().get_terrain_group_tile(group, 1u << direction_south));
    EXPECT_EQ(events.back().amount, forest);
}

TEST_F(Terrain_damage, only_who_sees_the_hex_learns_the_terrain)
{
    set_terrain(target, forest);
    const terrain_tile_t old_tile = state.map.get_terrain_tile(target);
    const unit_id_t      witness  = add(1, infantry_unit_type, {10, 7}); // sees the target and not the gun
    for (Known_terrain& known : state.known_terrain) {
        known.learn(target, old_tile);
    }
    const Game_state start = state;
    ASSERT_NO_FATAL_FAILURE(fire_until_damage(1));
    const terrain_tile_t new_tile = state.map.get_terrain_tile(target);
    for (int player = 0; player < 2; ++player) {
        const Player_view view = get_view(player, state);
        EXPECT_EQ(view.known_terrain.terrain.get_terrain_tile(target), new_tile);
        ASSERT_FALSE(view.events.empty());
        const Known_event& event = view.events.back();
        EXPECT_EQ(event.type,   Event_type::terrain_damaged);
        EXPECT_EQ(event.player, (player == 0) ? 0 : no_player);
        EXPECT_EQ(event.unit,   no_unit_id);
        EXPECT_TRUE(event.location == std::optional<Tile_coordinate>{target});
        EXPECT_EQ(view.events.size(), (player == 0) ? 2u : 1u);

        Player_view before;
        View_update update;
        make_player_view(get_tiles(), start, player, {}, before);
        EXPECT_EQ(make_view_update(before, view, update), View_change::changed);
        EXPECT_EQ(apply_view_update(get_tiles(), update, before), View_update_result::ok);
        EXPECT_TRUE(before == view);
    }

    state = start;
    state.remove_unit(spotter);
    state.remove_unit(witness);
    ASSERT_NO_FATAL_FAILURE(fire_until_damage(1));
    for (int player = 0; player < 2; ++player) {
        const Player_view view = get_view(player, state);
        EXPECT_EQ(view.known_terrain.terrain.get_terrain_tile(target), old_tile);
        EXPECT_EQ(view.events.size(), (player == 0) ? 1u : 0u); // who fired knows only that
    }
}

TEST_F(Terrain_damage, a_hidden_unit_is_struck_in_place_of_the_terrain_and_the_shooter_is_not_told)
{
    set_terrain(target, forest);
    state.known_terrain[0].learn(target, state.map.get_terrain_tile(target));
    const Game_state empty = state;
    hide_enemy();
    const Game_state with_hidden = state;
    ASSERT_FALSE(get_view(0, state).find_enemy_unit(hidden) != nullptr);

    // A shot that damages nothing
    state = empty;
    ASSERT_NO_FATAL_FAILURE(fire_until_damage(0));
    const Player_view of_empty = get_view(0, state);
    for (uint64_t seed = 1; seed < 50; ++seed) {
        state        = with_hidden;
        state.random = Random{seed};
        ASSERT_EQ(fire(target), Command_result::ok);
        ASSERT_EQ(get_terrain(target), forest);
        ASSERT_EQ(find_event(Event_type::ranged_attack, gun).strikes.size(), 1u);
        ASSERT_TRUE(get_view(0, state) == of_empty) << seed;
        // The owner of the unit is told
        const Player_view of_owner = get_view(1, state);
        ASSERT_FALSE(of_owner.events.empty());
        EXPECT_EQ(of_owner.events[0].other_player, 1);
        EXPECT_EQ(of_owner.events[0].strikes.size(), 1u);
        EXPECT_EQ(of_owner.events[0].player, no_player);
    }
    EXPECT_EQ(of_empty.events.size(), 1u);
    EXPECT_EQ(of_empty.events[0].other_player, no_player);
    EXPECT_TRUE(of_empty.events[0].other_location == std::optional<Tile_coordinate>{target});
    EXPECT_TRUE(of_empty.events[0].strikes.empty());
}

TEST_F(Terrain_damage, out_of_sight_every_result_looks_the_same)
{
    set_terrain(target, forest);
    state.known_terrain[0].learn(target, state.map.get_terrain_tile(target));
    state.remove_unit(spotter);
    const Game_state empty = state;
    hide_enemy();
    const Game_state         with_hidden = state;
    std::vector<Player_view> views;
    int                      damage_count = 0;
    for (const Game_state* const start : {&empty, &with_hidden}) {
        for (uint64_t seed = 1; seed < 30; ++seed) {
            state        = *start;
            state.random = Random{seed};
            ASSERT_EQ(fire(target), Command_result::ok);
            damage_count += count_events(Event_type::terrain_damaged);
            views.push_back(get_view(0, state));
        }
    }
    EXPECT_GT(damage_count, 0);
    for (const Player_view& view : views) {
        ASSERT_TRUE(view == views.front());
    }
}

TEST_F(Terrain_damage, the_refusals_do_not_tell_of_a_hidden_unit)
{
    hide_enemy();
    state.turn = 4;
    EXPECT_EQ(fire(target), Command_result::protection_in_force);
    state.turn = 5;
    state.find_unit(gun)->ammunition = 0;
    EXPECT_EQ(fire(target), Command_result::out_of_ammunition);
}

TEST_F(Terrain_damage, the_mark_of_a_name_is_told_in_words)
{
    EXPECT_EQ(describe_terrain(get_tiles().get_terrain_type(broken_road)),   "broken road");
    EXPECT_EQ(describe_terrain(get_tiles().get_terrain_type(broken_bridge)), "broken bridge");
    EXPECT_EQ(describe_terrain(get_tiles().get_terrain_type(bridge_ns)),     "bridge");
    EXPECT_EQ(describe_terrain(get_tiles().get_terrain_type(forest)),        "forest");
}

} // namespace power_deluxe::test

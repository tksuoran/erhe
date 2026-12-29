#include "game_fixture.hpp"

#include "enemy_memory.hpp"
#include "known_state.hpp"
#include "player_view.hpp"

namespace power_deluxe::test {

class Known_state_test : public Game_fixture
{
protected:
    void update()
    {
        make_player_view(get_tiles(), state, 0, {}, view);
        known.update(get_tiles(), view);
    }

    Player_view view;
    Known_state known;
};

TEST_F(Known_state_test, answers_like_the_rules)
{
    const Tile_coordinate city_location = get_city_location(0);
    const unit_id_t       transport     = add(0, 21, city_location);
    update();
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        const Tile_coordinate target = state.map.neighbor(city_location, direction);
        for (const unit_id_t unit : {cities[0], infantry[0], transport}) {
            Game_state           copy     = state;
            const Move_command   command  {.unit = unit, .target = target};
            const Command_result expected = execute(get_tiles(), copy, 0, command, events);
            EXPECT_EQ(known.check(get_tiles(), command), expected);
        }
    }
    EXPECT_EQ(known.check(get_tiles(), Load_command{.carrier = transport, .unit = infantry[0]}), Command_result::ok);
    EXPECT_EQ(known.check(get_tiles(), Capture_command{.unit = infantry[0]}), Command_result::city_already_here);
}

TEST_F(Known_state_test, a_check_changes_nothing)
{
    update();
    const Game_state before = known.get_state();
    EXPECT_EQ(known.check(get_tiles(), End_round_command{}), Command_result::ok);
    EXPECT_TRUE(known.get_state() == before);
}

TEST_F(Known_state_test, knows_of_enemies_only_what_is_seen)
{
    const Tile_coordinate next_to_city = state.map.neighbor(get_city_location(0), direction_south);
    const unit_id_t       panzer       = add(1, 7, next_to_city);
    state.find_unit(panzer)->hit_points = 3;
    update();
    const Unit* const known_panzer = known.get_state().find_unit(panzer);
    ASSERT_NE(known_panzer, nullptr);
    EXPECT_EQ(known_panzer->hit_points, get_tiles().get_unit_type(7).hit_points);
    EXPECT_EQ(known.check(get_tiles(), Move_command{.unit = infantry[0], .target = next_to_city}), Command_result::protection_in_force);
}

// With three players and no enemy in sight nobody is left in the known state, and that must not go through the turns
TEST_F(Known_state_test, checks_a_command_that_can_cost_the_last_unit)
{
    make_game(3);
    state.remove_unit(cities[0]);
    Unit* const unit = state.find_unit(infantry[0]);
    unit->location        = Tile_coordinate{10, 13};
    unit->hit_points      = 1;
    unit->terrain_defense = 0;
    const Tile_coordinate swamp = state.map.neighbor(unit->location, direction_south);
    set_terrain(swamp, 8);
    reveal_terrain(get_tiles(), state, *unit);
    update();
    ASSERT_EQ(known.get_state().units.size(), 1u);
    EXPECT_EQ(known.check(get_tiles(), Move_command{.unit = infantry[0], .target = swamp}), Command_result::ok);
    EXPECT_EQ(known.check(get_tiles(), End_round_command{}), Command_result::ok);
}

TEST_F(Known_state_test, answers_for_a_ranged_attack_as_far_as_the_player_sees)
{
    constexpr unit_t      artillery_type = 25;
    constexpr unit_t      submarine_type = 22; // visible from 2
    const Tile_coordinate home     {10, 13};
    const Tile_coordinate target   {10,  9};
    const Tile_coordinate submerged{10,  7};
    state.turn = 5;
    const unit_id_t artillery = add(0, artillery_type,     home);
    const unit_id_t spotter   = add(0, infantry_unit_type, Tile_coordinate{9, 10});
    const unit_id_t enemy     = add(1, infantry_unit_type, target);
    add(1, submarine_type, submerged);
    update();
    const auto check = [this](const unit_id_t unit, const Tile_coordinate position) -> Command_result {
        const Ranged_attack_command command{.unit = unit, .target = position};
        Game_state                  copy = state;
        EXPECT_EQ(known.check(get_tiles(), command), hide_foreign_unit(execute(get_tiles(), copy, 0, command, events)));
        return known.check(get_tiles(), command);
    };
    EXPECT_EQ(check(artillery, target),    Command_result::ok);
    EXPECT_EQ(check(artillery, submerged), Command_result::target_not_explored);
    EXPECT_EQ(check(artillery, Tile_coordinate{10, 10}), Command_result::ok);
    EXPECT_EQ(check(artillery, Tile_coordinate{ 9, 10}), Command_result::own_unit_in_target);
    EXPECT_EQ(check(artillery, home),      Command_result::target_not_in_range);
    EXPECT_EQ(check(spotter,   target),    Command_result::no_ranged_attack);
    EXPECT_EQ(known.get_state().find_unit(artillery)->shots_fired, 0);
    state.find_unit(artillery)->shots_fired = 3;
    update();
    EXPECT_EQ(check(artillery, target), Command_result::no_shot_left);

    // What the shot did is in the memory once, though the attack has the damage too
    state.find_unit(artillery)->shots_fired = 0;
    state.find_unit(enemy)    ->hit_points  = 100;
    update();
    Enemy_memory memory;
    memory.update(get_tiles(), view);
    int damage = 0;
    for (int shot = 0; shot < 3; ++shot) {
        ASSERT_EQ(send(0, Ranged_attack_command{.unit = artillery, .target = target}), Command_result::ok);
        make_player_view(get_tiles(), state, 0, events, view);
        memory.add_damage(view);
        memory.update(get_tiles(), view);
        damage += events[0].strikes[0].damage;
    }
    EXPECT_GT(damage, 0);
    EXPECT_EQ(memory.get_notes().at(enemy).damage, damage);
}

} // namespace power_deluxe::test

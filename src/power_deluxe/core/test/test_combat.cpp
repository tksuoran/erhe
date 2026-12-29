#include "game_fixture.hpp"

#include "combat.hpp"

#include <algorithm>
#include <array>

namespace power_deluxe::test {

namespace {

constexpr unit_t    antitank_type = 4;  // light ground, light ground modifier 2
constexpr unit_t    panzer_type   = 7;  // heavy ground, hit points 24
constexpr unit_t    h_panzer_type = 8;
constexpr unit_t    fighter_type  = 10; // no city defense
constexpr unit_t    helichop_type = 15;
constexpr terrain_t mountain      = 45; // bonus 18

// Plain has bonus 10, a city of size 4 bonus 15

}

class Combat : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        start_fighting();
    }

    void start_fighting()
    {
        state.turn   = 5; // after the protection
        state.random = Random{11};
    }

    auto add(const int player, const unit_t type, const Tile_coordinate position, const int experience, const int hit_points) -> unit_id_t
    {
        const unit_id_t id = Game_fixture::add(player, type, position);
        state.find_unit(id)->experience = experience;
        state.find_unit(id)->hit_points = hit_points;
        return id;
    }

    [[nodiscard]] auto attack(const unit_id_t unit) -> Command_result
    {
        return send(0, Move_command{.unit = unit, .target = target});
    }

    [[nodiscard]] auto get_hit_points(const unit_id_t unit) const -> int
    {
        return state.find_unit(unit)->hit_points;
    }

    // Both at experience 10
    void expect_values(const unit_t striker_type, const unit_t target_type, const int attack_numerator, const int defense_numerator)
    {
        const unit_id_t     striker_id = add(0, striker_type, home,   10, 10);
        const unit_id_t     target_id  = add(1, target_type,  target, 10, 10);
        const Strike_values values     = get_strike_values(get_tiles(), state.map, *state.find_unit(striker_id), *state.find_unit(target_id));
        EXPECT_EQ(values.attack_numerator,  attack_numerator );
        EXPECT_EQ(values.defense_numerator, defense_numerator);
        state.remove_unit(striker_id);
        state.remove_unit(target_id);
    }

    const Tile_coordinate home  {10, 10};
    const Tile_coordinate target{10,  9};
};

TEST_F(Combat, strike_values_on_plain)
{
    // A in 1/1000, D in 1/100
    expect_values(infantry_unit_type, infantry_unit_type,  5000,  500); // 5,  5
    expect_values(infantry_unit_type, panzer_type,         5000, 1000); // 5, 10
    expect_values(infantry_unit_type, fighter_type,        1000, 1000); // 1, 10
    expect_values(fighter_type,       panzer_type,         5000,  800); // 5,  8
}

TEST_F(Combat, light_ground_modifier_applies_to_light_ground_only)
{
    expect_values(antitank_type, infantry_unit_type,  2000,  500); // 10 * 2 / 10
    expect_values(antitank_type, panzer_type,        10000, 1000); // 10
}

TEST_F(Combat, an_attack_needs_move_points_but_no_passable_terrain)
{
    constexpr terrain_t water_deep = 1; // move cost 20, not for light ground
    set_terrain(target, water_deep);
    add(1, infantry_unit_type, target, 10, 5);
    const unit_id_t unit = add(0, infantry_unit_type, home, 10, 5);
    state.find_unit(unit)->move_points = 19;
    EXPECT_EQ(attack(unit), Command_result::not_enough_move_points);
    state.find_unit(unit)->move_points = 20;
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_FALSE(events.empty());
}

TEST_F(Combat, city_attack_modifier_and_terrain_bonus)
{
    set_terrain(target, find_city_terrain(4));
    const int bonus = get_terrain_type_at(get_tiles(), state.map, target).defence_bonus; // in tenths
    EXPECT_GT(bonus, 10);
    expect_values(infantry_unit_type, infantry_unit_type, 6000, 50 * bonus); // 5 * 12 / 10, 5 * bonus / 10
    expect_values(fighter_type,       infantry_unit_type, 1250, 50 * bonus); // 5 * 5 / 10 * 5 / 10
    // The city is on city terrain and counts as ground
    expect_values(infantry_unit_type, get_tiles().get_city_unit_type(4), 6000, 1500); // a city gets no terrain bonus
}

TEST_F(Combat, a_city_strikes_as_ground)
{
    expect_values(get_tiles().get_city_unit_type(4), panzer_type, 5000, 1000);
}

TEST_F(Combat, terrain_bonus_does_not_apply_to_aircraft)
{
    set_terrain(target, mountain);
    expect_values(infantry_unit_type, infantry_unit_type, 5000,  900); // 5 * 18 / 10
    expect_values(infantry_unit_type, fighter_type,       1000, 1000);
}

TEST_F(Combat, experience_scales_both_values_and_keeps_the_fractions)
{
    const unit_id_t     striker = add(0, infantry_unit_type, home,   13, 5);
    const unit_id_t     struck  = add(1, infantry_unit_type, target,  7, 5);
    const Strike_values values  = get_strike_values(get_tiles(), state.map, *state.find_unit(striker), *state.find_unit(struck));
    EXPECT_EQ(values.attack_numerator,  6500); // 6.5
    EXPECT_EQ(values.defense_numerator,  350); // 3.5
}

TEST_F(Combat, a_roll_is_the_integer_part_of_a_draw_from_a_quarter_to_the_value)
{
    // 5.0: the draw is in [1.25, 5), so 1, 2, 3, 4 have 3, 4, 4, 4 parts of 15
    Random             random  {1};
    Random             expected{1};
    std::array<int, 6> counts  {};
    constexpr int      draw_count = 15000;
    for (int i = 0; i < draw_count; ++i) {
        const int value = roll(random, 5000, 1000);
        ASSERT_EQ(value, (5000 + expected.uniform(15000)) / 4000);
        ASSERT_GE(value, 1);
        ASSERT_LE(value, 4);
        ++counts[value];
    }
    EXPECT_NEAR(counts[1], 3000, 250);
    EXPECT_NEAR(counts[2], 4000, 250);
    EXPECT_NEAR(counts[3], 4000, 250);
    EXPECT_NEAR(counts[4], 4000, 250);

    const Random before = random;
    EXPECT_EQ(roll(random, 0, 1000), 0);
    EXPECT_TRUE(random == before);
}

TEST_F(Combat, refused_during_the_protection)
{
    const unit_id_t unit = add(0, infantry_unit_type, home,   10, 5);
    add(1, infantry_unit_type, target, 10, 5);
    state.turn = 4; // protection 4 turns
    EXPECT_EQ(attack(unit), Command_result::protection_in_force);
    state.turn = 5;
    EXPECT_EQ(attack(unit), Command_result::ok);
}

TEST_F(Combat, the_attacker_stays_and_pays_the_move_cost)
{
    const unit_id_t unit    = add(0, infantry_unit_type, home, 0, 5);
    const unit_id_t fighter = add(0, fighter_type,       home, 0, 10);
    add(1, infantry_unit_type, target, 0, 5);
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_TRUE(state.find_unit(unit)->location == home);
    EXPECT_TRUE(state.find_unit(unit)->moved);
    EXPECT_EQ(state.find_unit(unit)->move_points, 15); // 30 - 15
    EXPECT_EQ(attack(fighter), Command_result::ok);
    EXPECT_EQ(state.find_unit(fighter)->move_points, 4); // 5 - 1
    EXPECT_EQ(state.find_unit(fighter)->fuel,       22);
    state.find_unit(unit)->move_points = 14;
    EXPECT_EQ(attack(unit), Command_result::not_enough_move_points);
}

TEST_F(Combat, six_rounds_attacker_first)
{
    const unit_id_t unit  = add(0, infantry_unit_type, home,   10, 100);
    const unit_id_t enemy = add(1, infantry_unit_type, target, 10, 100);
    state.random = Random{5};
    Random          expected   = state.random;
    int             hit_points [2] = {100, 100};
    for (int battle_round = 0; battle_round < 6; ++battle_round) {
        for (int struck = 1; struck >= 0; --struck) {
            const int attack_roll  = (5000 + expected.uniform(15000)) / 4000;
            const int defense_roll = ( 500 + expected.uniform( 1500)) /  400;
            hit_points[struck] -= std::max(0, attack_roll - defense_roll);
        }
    }
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_TRUE(state.random == expected);
    EXPECT_EQ(get_hit_points(unit),  hit_points[0]);
    EXPECT_EQ(get_hit_points(enemy), hit_points[1]);
    ASSERT_LT(hit_points[0], 100);
    ASSERT_LT(hit_points[1], 100);
    ASSERT_EQ(events.size(), 3u);
    EXPECT_EQ(events[0].type, Event_type::attack);
    EXPECT_EQ(find_event(Event_type::unit_damaged, unit ).amount, 100 - hit_points[0]);
    EXPECT_EQ(find_event(Event_type::unit_damaged, enemy).amount, 100 - hit_points[1]);
}

TEST_F(Combat, every_unit_strikes_every_unit)
{
    // Experience 0 does no damage and has no defense
    const unit_id_t unit          = add(0, infantry_unit_type, home,   10, 100);
    const unit_id_t fighter       = add(0, fighter_type,       home,   10, 100);
    const unit_id_t enemy_ground  = add(1, infantry_unit_type, target,  0, 100);
    const unit_id_t enemy_fighter = add(1, fighter_type,       target,  0, 100);
    Random          expected      = state.random;
    int             ground_damage = 0;
    int             air_damage    = 0;
    for (int battle_round = 0; battle_round < 6; ++battle_round) {
        ground_damage += (5000 + expected.uniform(15000)) / 4000; // infantry: 5
        air_damage    += (1000 + expected.uniform( 3000)) / 4000; // infantry: 1
        ground_damage += (2500 + expected.uniform( 7500)) / 4000; // fighter:  5 * 5 / 10
        air_damage    += (5000 + expected.uniform(15000)) / 4000; // fighter:  5
        for (const int defense : {500, 1000, 500, 500}) { // against A = 0: infantry and fighter on ground, then on air
            static_cast<void>(expected.uniform(3 * defense));
        }
    }
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_TRUE(state.random == expected);
    EXPECT_EQ(get_hit_points(enemy_ground),  100 - ground_damage);
    EXPECT_EQ(get_hit_points(enemy_fighter), 100 - air_damage);
    EXPECT_EQ(get_hit_points(unit),          100);
    EXPECT_EQ(get_hit_points(fighter),       100);
}

TEST_F(Combat, a_destroyed_unit_does_not_strike_back)
{
    // A = 12 * 5 / 10 * 1.5 = 9 rolls 2 .. 8, D = 5 * 1 / 10 = 0.5 rolls 0
    const unit_id_t unit  = add(0, h_panzer_type,      home,   15, 28);
    const unit_id_t enemy = add(1, infantry_unit_type, target,  1, 1);
    Random          expected = state.random;
    static_cast<void>(expected.uniform(27000));
    static_cast<void>(expected.uniform(150));
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_EQ(state.find_unit(enemy), nullptr);
    EXPECT_TRUE(state.random == expected);
    EXPECT_TRUE(state.find_unit(unit)->location == home);
    const Game_event event = find_event(Event_type::unit_destroyed, enemy);
    EXPECT_EQ(event.cause,        Event_cause::combat);
    EXPECT_EQ(event.player,       1);
    EXPECT_EQ(event.other_player, 0);
    EXPECT_EQ(event.unit_type,    infantry_unit_type);
    EXPECT_TRUE(event.location == target);
}

TEST_F(Combat, the_attacker_can_be_destroyed)
{
    const unit_id_t unit  = add(0, infantry_unit_type, home,   0, 1);
    const unit_id_t enemy = add(1, infantry_unit_type, target, 10, 5);
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_EQ(state.find_unit(unit), nullptr);
    EXPECT_EQ(state.find_unit(enemy)->experience, 11);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, unit).other_player, 1);
}

TEST_F(Combat, experience_grows_by_one_up_to_fifteen)
{
    const unit_id_t unit = add(0, infantry_unit_type, home, 14, 5);
    add(1, infantry_unit_type, target, 0, 1); // the same hit point maximum
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_EQ(state.find_unit(unit)->experience, 15);
    add(1, infantry_unit_type, target, 0, 1);
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_EQ(state.find_unit(unit)->experience, 15);
    EXPECT_EQ(count_events(Event_type::unit_destroyed), 1);
}

TEST_F(Combat, no_experience_for_a_weaker_unit)
{
    const unit_id_t unit = add(0, panzer_type, home, 10, 24);
    add(1, infantry_unit_type, target, 0, 1); // hit point maximum 5 < 24
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_EQ(count_events(Event_type::unit_destroyed), 1);
    EXPECT_EQ(state.find_unit(unit)->experience, 10);
}

TEST_F(Combat, without_city_defense_a_unit_in_an_owned_city_is_struck_but_does_not_strike)
{
    set_terrain(home, find_city_terrain(4));
    const unit_id_t city = add(0, get_tiles().get_city_unit_type(4), home, 10, 100);
    const unit_id_t fighter = add(0, fighter_type,       home,   10, 100);
    const unit_id_t enemy   = add(1, infantry_unit_type, target, 10, 5);
    state.find_unit(enemy)->hit_points = 1000; // outlives the strikes of the city
    EXPECT_EQ(attack(fighter), Command_result::ok);
    const Game_event attack_event = find_event(Event_type::attack, fighter);
    const auto count_strikes = [&attack_event](const unit_id_t striker, const unit_id_t struck) -> std::ptrdiff_t {
        return std::count_if(
            attack_event.strikes.begin(), attack_event.strikes.end(),
            [&attack_event, striker, struck](const Strike& strike) -> bool {
                return (attack_event.participants[strike.striker].unit == striker) && (attack_event.participants[strike.target].unit == struck);
            }
        );
    };
    EXPECT_EQ(count_strikes(fighter, enemy),   0);
    EXPECT_EQ(count_strikes(city,    enemy),   6);
    EXPECT_EQ(count_strikes(enemy,   fighter), 6);
}

TEST_F(Combat, without_city_defense_a_unit_in_a_free_city_strikes)
{
    set_terrain(home, find_city_terrain(4));
    const unit_id_t fighter = add(0, fighter_type, home,   10, 10);
    const unit_id_t enemy   = add(1, fighter_type, target,  0, 1);
    EXPECT_EQ(attack(fighter), Command_result::ok);
    EXPECT_EQ(state.find_unit(enemy), nullptr);
}

TEST_F(Combat, with_city_defense_a_unit_in_a_city_strikes)
{
    set_terrain(home, find_city_terrain(4));
    const unit_id_t unit  = add(0, infantry_unit_type, home,  10, 5);
    const unit_id_t enemy = add(1, infantry_unit_type, target, 0, 1);
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_EQ(state.find_unit(enemy), nullptr);
}

TEST_F(Combat, without_city_defense_a_unit_outside_a_city_strikes)
{
    const unit_id_t fighter = add(0, fighter_type, home,   10, 10);
    const unit_id_t enemy   = add(1, fighter_type, target,  0, 1);
    EXPECT_EQ(attack(fighter), Command_result::ok);
    EXPECT_EQ(state.find_unit(enemy), nullptr);
}

TEST_F(Combat, cargo_does_not_fight_and_is_destroyed_with_its_carrier)
{
    const unit_id_t unit     = add(0, helichop_type, home,    0, 8);
    const unit_id_t cargo    = add(0, panzer_type,   home,   10, 24);
    const unit_id_t enemy    = add(1, helichop_type, target,  0, 8);
    const unit_id_t enemy_cargo = add(1, panzer_type, target, 10, 24);
    load(unit,  cargo);
    load(enemy, enemy_cargo);
    const Random before = state.random;
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_TRUE(state.random == before); // the helicopters have experience 0

    state.find_unit(enemy)->hit_points = 1;
    const unit_id_t fighter = add(0, panzer_type, home, 15, 24); // attack 2 * 1.5 = 3 on air, rolls 0 .. 2
    state.random = Random{1};
    while (state.find_unit(enemy) != nullptr) {
        state.find_unit(fighter)->move_points = 35;
        ASSERT_EQ(attack(fighter), Command_result::ok);
    }
    EXPECT_EQ(state.find_unit(enemy_cargo), nullptr);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, enemy).cause, Event_cause::combat);
    const Game_event event = find_event(Event_type::unit_destroyed, enemy_cargo);
    EXPECT_EQ(event.cause, Event_cause::carrier_destroyed);
    EXPECT_TRUE (is_known_to(event, 1));
    EXPECT_FALSE(is_known_to(event, 0)); // cargo is not seen
}

TEST_F(Combat, a_city_alone_is_destroyed_and_leaves_free_city_terrain)
{
    set_terrain(target, find_city_terrain(3));
    const unit_id_t unit = add(0, panzer_type, home, 10, 24);
    const unit_id_t city = add(1, get_tiles().get_city_unit_type(3), target, 0, 1);
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_EQ(state.find_unit(city), nullptr);
    EXPECT_EQ(get_terrain_type_at(get_tiles(), state.map, target).city_size, 3);
    EXPECT_EQ(state.find_unit(unit)->experience, 11); // both have 24 hit points

    state.find_unit(unit)->move_points = 35;
    EXPECT_EQ(attack(unit), Command_result::ok); // now a move
    EXPECT_EQ(send(0, Capture_command{.unit = unit}), Command_result::ok);
}

class Fallen_city : public Combat
{
protected:
    void SetUp() override
    {
        Combat::SetUp();
        set_terrain(target, find_city_terrain(3));
        unit     = add(0, panzer_type, home, 10, 24);
        city     = add(1, get_tiles().get_city_unit_type(3), target, 0, 1);
        defender = add(1, infantry_unit_type, target, 0, 100);
        EXPECT_EQ(attack(unit), Command_result::ok);
        state.find_unit(unit)->move_points = 35;
    }

    unit_id_t unit    {no_unit_id};
    unit_id_t city    {no_unit_id};
    unit_id_t defender{no_unit_id};
};

TEST_F(Fallen_city, it_stays_while_another_unit_is_in_it)
{
    ASSERT_NE(state.find_unit(city), nullptr);
    EXPECT_LE(get_hit_points(city), 0);
    EXPECT_EQ(count_events(Event_type::unit_destroyed), 0);
    EXPECT_EQ(find_event(Event_type::unit_damaged, city).amount, 1 - get_hit_points(city));
    EXPECT_EQ(state.find_unit(unit)->experience, 10);
}

TEST_F(Fallen_city, it_falls_with_its_last_defender)
{
    state.find_unit(defender)->hit_points = 1;
    EXPECT_EQ(attack(unit), Command_result::ok);
    EXPECT_EQ(state.find_unit(defender), nullptr);
    EXPECT_EQ(state.find_unit(city),     nullptr);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, city).cause, Event_cause::combat);
    EXPECT_EQ(state.find_unit(unit)->experience, 11); // for the city, not for the infantry
}

TEST_F(Fallen_city, it_is_lost_when_the_last_unit_leaves)
{
    state.current_player = 1;
    const Tile_coordinate away = state.map.neighbor(target, direction_north);
    EXPECT_EQ(send(1, Move_command{.unit = defender, .target = away}), Command_result::ok);
    EXPECT_EQ(state.find_unit(city), nullptr);
    const Game_event event = find_event(Event_type::unit_destroyed, city);
    EXPECT_EQ(event.cause, Event_cause::city_undefended);
    EXPECT_TRUE(is_known_to(event, 0)); // the panzer sees it
}

TEST_F(Fallen_city, repair_saves_it)
{
    // Not while the attacker stands next to it (rule R23)
    state.find_unit(city)->hit_points = -3;
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_LE(get_hit_points(city), -2); // 1 more with luck
    EXPECT_EQ(send(1, End_round_command{}), Command_result::ok);

    state.find_unit(city)->hit_points = -3;
    state.find_unit(unit)->location   = state.map.neighbor(home, direction_south);
    EXPECT_EQ(send(0, End_round_command{}), Command_result::ok);
    EXPECT_GE(get_hit_points(city), 7); // -3 + 10, and 1 more with luck
    EXPECT_LE(get_hit_points(city), 8);
}

TEST_F(Combat, events_tell_who_may_know_them)
{
    make_game(4);
    start_fighting();
    const unit_id_t unit  = add(0, infantry_unit_type, home,   10, 5);
    const unit_id_t enemy = add(1, infantry_unit_type, target, 0,  1);
    add(2, infantry_unit_type, Tile_coordinate{10, 12}, 10, 5); // 2 hexes from home, 3 from the target; sees 2 hexes
    EXPECT_EQ(attack(unit), Command_result::ok);

    const Game_event attack_event = find_event(Event_type::attack, unit);
    EXPECT_EQ(attack_event.player,       0);
    EXPECT_EQ(attack_event.other_player, 1);
    EXPECT_TRUE(attack_event.location       == home);
    EXPECT_TRUE(attack_event.other_location == target);
    EXPECT_TRUE (is_known_to(attack_event, 0));
    EXPECT_TRUE (is_known_to(attack_event, 1));
    EXPECT_TRUE (is_known_to(attack_event, 2));
    EXPECT_FALSE(is_known_to(attack_event, 3));

    const Game_event destroyed_event = find_event(Event_type::unit_destroyed, enemy);
    EXPECT_TRUE (is_known_to(destroyed_event, 0));
    EXPECT_TRUE (is_known_to(destroyed_event, 1));
    EXPECT_FALSE(is_known_to(destroyed_event, 2));
    EXPECT_FALSE(is_known_to(destroyed_event, 3));
}

} // namespace power_deluxe::test

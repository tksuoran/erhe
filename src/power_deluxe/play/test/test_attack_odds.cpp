#include "game_fixture.hpp"

#include "attack_odds.hpp"
#include "battle_oracle.hpp"
#include "enemy_memory.hpp"
#include "known_state.hpp"
#include "player_view.hpp"
#include "tiles.hpp"

namespace power_deluxe::test {

namespace {

constexpr unit_t panzer       = 7;
constexpr unit_t heavy_panzer = 8;
constexpr unit_t fighter      = 10; // no city defense
constexpr unit_t artillery    = 25;

}

class Attack_odds_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        field  = Tile_coordinate{10, 12};
        target = state.map.neighbor(field, direction_south);
    }

    void update()
    {
        make_player_view(get_tiles(), state, 0, {}, view);
        known.update(get_tiles(), view);
        memory.update(get_tiles(), view);
    }

    [[nodiscard]] auto calculate(const unit_id_t unit, const Tile_coordinate at) -> bool
    {
        const Unit* const attacker = known.get_state().find_unit(unit);
        return (attacker != nullptr) && calculator.calculate(known.get_state(), memory, *attacker, at, Attack_kind::close, Command_result::ok, odds);
    }

    Tile_coordinate        field{0, 0};
    Tile_coordinate        target{0, 0};
    Player_view            view;
    Known_state            known;
    Enemy_memory           memory;
    Attack_odds_calculator calculator{get_tiles()};
    Attack_odds            odds;
};

TEST_F(Attack_odds_test, one_against_one_equals_the_oracle)
{
    const unit_id_t attacker = add(0, panzer, field);
    static_cast<void>(add(1, heavy_panzer, target));
    update();
    ASSERT_TRUE(calculate(attacker, target));
    EXPECT_FALSE(odds.is_estimate);
    EXPECT_TRUE(odds.is_adjacent);

    Battle_oracle   oracle{get_tiles()};
    Duel_prediction prediction;
    const Unit*     own = state.find_unit(attacker);
    oracle.predict(
        Duel{
            .attacker         = Battle_unit{.type = panzer, .experience = own->experience, .hit_points = own->hit_points},
            .defender         = make_new_battle_unit(get_tiles(), heavy_panzer),
            .attacker_terrain = get_tiles().get_terrain_from_tile(state.map.get_terrain_tile(field)),
            .defender_terrain = get_tiles().get_terrain_from_tile(state.map.get_terrain_tile(target))
        },
        prediction
    );
    const Duel_round_state& expected = prediction.get_result();
    EXPECT_EQ(odds.defender_destroyed, expected.defender.destroyed);
    EXPECT_EQ(odds.attacker_destroyed, expected.attacker.destroyed);
    EXPECT_EQ(odds.attacker_left,      expected.attacker.expected_hit_points);
    EXPECT_EQ(odds.defender_left,      expected.defender.expected_hit_points);
    EXPECT_FALSE(odds.assumption_text.empty());
}

TEST_F(Attack_odds_test, an_aircraft_attacks_from_a_free_city)
{
    set_terrain(field, find_city_terrain(4));
    const unit_id_t attacker = add(0, fighter, field);
    static_cast<void>(add(1, fighter, target));
    update();
    ASSERT_TRUE(calculate(attacker, target));
    EXPECT_FALSE(odds.is_estimate);
    EXPECT_LT(odds.defender_left, static_cast<double>(get_tiles().get_unit_type(fighter).hit_points));

    static_cast<void>(add(0, get_tiles().get_city_unit_type(4), field));
    update();
    ASSERT_TRUE(calculate(attacker, target));
    EXPECT_TRUE(odds.is_estimate);
    EXPECT_EQ(odds.duel.attacker_city, City_state::owned);
}

TEST_F(Attack_odds_test, the_mode_of_both_sides_counts)
{
    constexpr terrain_t forest = 41;
    set_terrain(field,  forest);
    set_terrain(target, forest);
    const unit_id_t attacker = add(0, infantry_unit_type, field);
    const unit_id_t enemy    = add(1, infantry_unit_type, target);
    update();
    ASSERT_TRUE(calculate(attacker, target));
    const double normal_chance = odds.defender_destroyed;
    const double normal_risk   = odds.attacker_destroyed;
    state.find_unit(enemy)->mode = Unit_mode::low;
    update();
    ASSERT_TRUE(calculate(attacker, target));
    EXPECT_EQ(odds.duel.defender.mode, Unit_mode::low);
    EXPECT_LT(odds.defender_destroyed, normal_chance);
    state.find_unit(enemy)->mode    = Unit_mode::normal;
    state.find_unit(attacker)->mode = Unit_mode::low;
    update();
    ASSERT_TRUE(calculate(attacker, target));
    EXPECT_LT(odds.attacker_destroyed, normal_risk);
}

TEST_F(Attack_odds_test, damage_the_player_has_seen_is_used)
{
    const unit_id_t attacker = add(0, panzer, field);
    const unit_id_t enemy    = add(1, heavy_panzer, target);
    update();
    ASSERT_TRUE(calculate(attacker, target));
    const double chance_before = odds.defender_destroyed;
    const int    full          = odds.duel.defender.hit_points;

    view.events.push_back(Known_event{.type = Event_type::unit_damaged, .player = 1, .unit = enemy, .amount = 10});
    memory.add_damage(view);
    ASSERT_TRUE(calculate(attacker, target));
    EXPECT_EQ(odds.duel.defender.hit_points, full - 10);
    EXPECT_GT(odds.defender_destroyed, chance_before);
    EXPECT_NE(odds.assumption_text.find("damage you have seen"), std::string::npos);
}

TEST_F(Attack_odds_test, a_stack_is_an_estimate_that_does_not_flicker)
{
    const unit_id_t attacker = add(0, panzer, field);
    static_cast<void>(add(1, infantry_unit_type, target));
    static_cast<void>(add(1, heavy_panzer, target));
    update();
    ASSERT_TRUE(calculate(attacker, target));
    EXPECT_TRUE(odds.is_estimate);
    EXPECT_EQ(odds.defender_count, 2);
    EXPECT_EQ(odds.duel.defender.type, heavy_panzer); // the strongest
    ASSERT_FALSE(odds.notes.empty());
    const double destroyed = odds.defender_destroyed;
    const double left      = odds.attacker_left;
    ASSERT_TRUE(calculate(attacker, target));
    EXPECT_EQ(odds.defender_destroyed, destroyed);
    EXPECT_EQ(odds.attacker_left,      left);
}

TEST_F(Attack_odds_test, a_hex_further_away_says_so_and_a_refusal_has_a_reason)
{
    const unit_id_t       attacker = add(0, panzer, field);
    const Tile_coordinate far_hex  = state.map.neighbor(target, direction_south);
    static_cast<void>(add(1, infantry_unit_type, far_hex));
    update();
    const Unit* const unit = known.get_state().find_unit(attacker);
    ASSERT_NE(unit, nullptr);
    ASSERT_TRUE(calculator.calculate(known.get_state(), memory, *unit, far_hex, Attack_kind::close, Command_result::protection_in_force, odds));
    EXPECT_FALSE(odds.is_adjacent);
    ASSERT_EQ(odds.notes.size(), 2u);
    EXPECT_NE(odds.notes[0].find("protection"), std::string::npos);
    EXPECT_NE(odds.notes[1].find("Not next"), std::string::npos);
}

TEST_F(Attack_odds_test, nothing_without_a_visible_enemy)
{
    const unit_id_t attacker = add(0, panzer, field);
    EXPECT_FALSE(calculate(attacker, target)); // an empty hex
    // Out of sight
    update();
    Tile_coordinate hidden{0, 0};
    bool            has_hidden = false;
    state.map.for_each_tile(
        [&](const Tile_coordinate position) -> void {
            if (!view.is_visible(position)) {
                hidden     = position;
                has_hidden = true;
            }
        }
    );
    ASSERT_TRUE(has_hidden);
    static_cast<void>(add(1, heavy_panzer, hidden));
    update();
    EXPECT_FALSE(calculate(attacker, hidden));
    EXPECT_FALSE(calculate(attacker, target));
}

TEST_F(Attack_odds_test, no_odds_for_a_city_or_a_carried_unit)
{
    static_cast<void>(add(1, heavy_panzer, state.map.neighbor(get_city_location(0), direction_south)));
    update();
    EXPECT_FALSE(calculate(cities[0], state.map.neighbor(get_city_location(0), direction_south)));
}

TEST_F(Attack_odds_test, a_shot_is_one_strike_that_nobody_answers)
{
    const Tile_coordinate far_hex = state.map.neighbor(target, direction_south);
    const unit_id_t       gun     = add(0, artillery, field);
    static_cast<void>(add(0, infantry_unit_type, target)); // sees the enemy
    static_cast<void>(add(1, infantry_unit_type, far_hex));
    state.find_unit(gun)->shots_fired = 1;
    update();
    const Unit* const unit = known.get_state().find_unit(gun);
    ASSERT_TRUE(calculator.calculate(known.get_state(), memory, *unit, far_hex, Attack_kind::ranged, Command_result::ok, odds));
    EXPECT_FALSE(odds.is_estimate);
    EXPECT_EQ(odds.shots_left, 2);
    EXPECT_EQ(odds.shots_text, "Shots left: 2 of 3, ammunition 18 of 18");
    EXPECT_TRUE(odds.notes.empty());
    EXPECT_EQ(odds.attacker_destroyed, 0.0);
    EXPECT_EQ(odds.attacker_left,      15.0);

    Battle_oracle   oracle{get_tiles()};
    Duel_prediction prediction;
    oracle.predict(odds.duel, prediction);
    EXPECT_NEAR(odds.defender_destroyed, prediction.get_result().defender.destroyed, 1e-12);
    EXPECT_EQ(get_tone(odds), Odds_tone::good);

    static_cast<void>(add(1, heavy_panzer, far_hex));
    update();
    ASSERT_TRUE(calculator.calculate(known.get_state(), memory, *known.get_state().find_unit(gun), far_hex, Attack_kind::ranged, Command_result::no_shot_left, odds));
    EXPECT_FALSE(odds.is_estimate);
    EXPECT_EQ(odds.duel.defender.type, heavy_panzer);
    ASSERT_EQ(odds.notes.size(), 2u);
    EXPECT_NE(odds.notes[0].find("Not now: "),    std::string::npos);
    EXPECT_NE(odds.notes[1].find("each of the 2 units"), std::string::npos);
    EXPECT_GT(odds.defender_loss, 0.0);
    EXPECT_FALSE(odds.loss_text.empty());
}

TEST_F(Attack_odds_test, an_attack_that_does_nothing_is_neutral)
{
    Attack_odds nothing;
    EXPECT_EQ(get_tone(nothing), Odds_tone::neutral);
    nothing.defender_destroyed = 0.004; // is shown as 0 %
    EXPECT_EQ(get_tone(nothing), Odds_tone::neutral);
    nothing.attacker_loss = 1.0;
    EXPECT_EQ(get_tone(nothing), Odds_tone::bad);
    nothing.defender_loss = 1.5;
    EXPECT_EQ(get_tone(nothing), Odds_tone::good);
    nothing.attacker_destroyed = 0.2; // the chances come first: a city has no production time
    EXPECT_EQ(get_tone(nothing), Odds_tone::bad);
}

} // namespace power_deluxe::test

#include "game_fixture.hpp"

#include "attack_odds.hpp"
#include "battle_oracle.hpp"
#include "enemy_memory.hpp"
#include "known_state.hpp"
#include "player_view.hpp"
#include "tiles.hpp"

namespace hextiles::test {

namespace {

constexpr unit_t panzer       = 7;
constexpr unit_t heavy_panzer = 8;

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
        memory.update(view);
    }

    [[nodiscard]] auto calculate(const unit_id_t unit, const Tile_coordinate at) -> bool
    {
        const Unit* const attacker = known.get_state().find_unit(unit);
        return (attacker != nullptr) && calculator.calculate(known.get_state(), memory, *attacker, at, Command_result::ok, odds);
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
    ASSERT_TRUE(calculator.calculate(known.get_state(), memory, *unit, far_hex, Command_result::protection_in_force, odds));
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

} // namespace hextiles::test

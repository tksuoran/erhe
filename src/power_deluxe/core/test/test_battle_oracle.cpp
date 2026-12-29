#include "game_fixture.hpp"

#include "battle_oracle.hpp"
#include "combat.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr unit_t    antitank_type   = 4;
constexpr unit_t    panzer_type     = 7;
constexpr unit_t    fighter_type    = 10; // no city defense
constexpr unit_t    bomber_type     = 11;
constexpr unit_t    helichop_type   = 15;
constexpr unit_t    t_boat_type     = 16;
constexpr unit_t    battleship_type = 20;
constexpr unit_t    submarine_type  = 22;
constexpr unit_t    heavy_aa_type   = 24;
constexpr unit_t    artillery_type  = 25;
constexpr unit_t    heavy_gun_type  = 26;
constexpr terrain_t water_deep      = 1;
constexpr terrain_t mountain        = 45; // bonus 18

auto make_unit(const unit_t type, const int experience = 10) -> Battle_unit
{
    return Battle_unit{.type = type, .experience = experience, .hit_points = get_tiles().get_unit_type(type).hit_points};
}

auto get_sum(const std::vector<double>& values) -> double
{
    double sum = 0.0;
    for (const double value : values) {
        sum += value;
    }
    return sum;
}

auto get_name(const Duel& duel) -> std::string
{
    const auto describe = [](const Battle_unit& unit, const terrain_t terrain) -> std::string {
        return
            get_tiles().get_unit_type(unit.type).name + " e" + std::to_string(unit.experience) + " h" + std::to_string(unit.hit_points) +
            " on " + std::to_string(terrain);
    };
    return describe(duel.attacker, duel.attacker_terrain) + " attacks " + describe(duel.defender, duel.defender_terrain);
}

}

class Battle_oracle_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.turn   = 5; // after the protection
        state.random = Random{21};
    }

    // Back to the units of both sides, full of move points; the cities of the fixture keep both players in the game
    void place(const Battle_side& attacker, const Battle_side& defender)
    {
        state.units.resize(4);
        attacker_ids.clear();
        defender_ids.clear();
        set_terrain(home,   attacker.terrain);
        set_terrain(target, defender.terrain);
        for (const Battle_unit& unit : attacker.units) {
            attacker_ids.push_back(add_battle_unit(0, unit, home));
        }
        for (const Battle_unit& unit : defender.units) {
            defender_ids.push_back(add_battle_unit(1, unit, target));
        }
    }

    auto add_battle_unit(const int player, const Battle_unit& battle_unit, const Tile_coordinate position) -> unit_id_t
    {
        const unit_id_t id   = add(player, battle_unit.type, position);
        Unit&           unit = *state.find_unit(id);
        unit.experience  = battle_unit.experience;
        unit.hit_points  = battle_unit.hit_points;
        unit.move_points = 1000;
        unit.mode        = battle_unit.mode;
        return id;
    }

    void fight()
    {
        ASSERT_EQ(execute(get_tiles(), state, 0, Move_command{.unit = attacker_ids.front(), .target = target}, events), Command_result::ok);
    }

    // The simulated count of each number of hit points against the exact probability
    void expect_distribution(const std::vector<double>& exact, const std::vector<int>& counts, const std::string& name)
    {
        ASSERT_EQ(exact.size(), counts.size()) << name;
        double pooled_probability = 0.0; // of the results too rare for a normal distribution
        int    pooled_count       = 0;
        const auto check = [this, &name](const double probability, const int count) -> void {
            const double expected = probability * fight_count;
            const double sigma    = std::sqrt(expected * (1.0 - probability));
            ++check_count;
            squared_deviation_sum += ((count - expected) * (count - expected)) / (sigma * sigma);
            EXPECT_NEAR(count, expected, 5.0 * sigma) << name;
        };
        for (std::size_t hit_points = 0; hit_points < exact.size(); ++hit_points) {
            if (exact[hit_points] == 0.0) {
                EXPECT_EQ(counts[hit_points], 0) << name << ", hit points " << hit_points;
            } else if ((exact[hit_points] * (1.0 - exact[hit_points]) * fight_count) >= 10.0) {
                check(exact[hit_points], counts[hit_points]);
            } else if (exact[hit_points] < 0.5) {
                pooled_probability += exact[hit_points];
                pooled_count       += counts[hit_points];
            }
        }
        if ((pooled_probability * (1.0 - pooled_probability) * fight_count) >= 10.0) {
            check(pooled_probability, pooled_count);
        }
    }

    void expect_simulation_agrees(const Duel& duel)
    {
        const std::string name = get_name(duel);
        oracle.predict(duel, prediction);
        const Duel_round_state& exact = prediction.get_result();
        std::vector<int>        attacker_counts(exact.attacker.hit_points.size(), 0);
        std::vector<int>        defender_counts(exact.defender.hit_points.size(), 0);
        for (int i = 0; i < fight_count; ++i) {
            place(
                Battle_side{.units = {&duel.attacker, 1}, .terrain = duel.attacker_terrain},
                Battle_side{.units = {&duel.defender, 1}, .terrain = duel.defender_terrain}
            );
            fight();
            const Unit* attacker = state.find_unit(attacker_ids.front());
            const Unit* defender = state.find_unit(defender_ids.front());
            ++attacker_counts[(attacker != nullptr) ? static_cast<std::size_t>(attacker->hit_points) : 0];
            ++defender_counts[(defender != nullptr) ? static_cast<std::size_t>(defender->hit_points) : 0];
        }
        expect_distribution(exact.attacker.hit_points, attacker_counts, name + ": attacker");
        expect_distribution(exact.defender.hit_points, defender_counts, name + ": defender");
    }

    static constexpr int   fight_count{2000};
    const Tile_coordinate  home  {10, 10};
    const Tile_coordinate  target{10,  9};
    std::vector<unit_id_t> attacker_ids;
    std::vector<unit_id_t> defender_ids;
    Battle_oracle          oracle{get_tiles()};
    Duel_prediction        prediction;
    int                    check_count{0};
    double                 squared_deviation_sum{0.0};
};

TEST_F(Battle_oracle_test, roll_counts_are_those_of_all_draws)
{
    std::vector<int64_t> counts;
    for (const int denominator : {Strike_values::base_attack_denominator, Strike_values::base_defense_denominator}) {
        for (const int numerator : {0, 1, 99, 100, 133, 399, 400, 401, 1000, 1250, 3999, 4000, 5000, 7777, 37500}) {
            std::vector<int64_t> expected;
            for (int draw = 0; draw < std::max(1, 3 * numerator); ++draw) {
                const std::size_t result = static_cast<std::size_t>((numerator + draw) / (4 * denominator));
                expected.resize(std::max(expected.size(), result + 1), 0);
                ++expected[result];
            }
            count_rolls(numerator, denominator, counts);
            EXPECT_EQ(counts, expected) << numerator << " / " << denominator;
        }
    }
}

TEST_F(Battle_oracle_test, two_infantry_by_hand)
{
    // A = D = 5: both roll 1, 2, 3, 4 with 3, 4, 4, 4 of 15. Damage 1: (4*3 + 4*4 + 4*4) / 225, 2: (4*3 + 4*4) / 225, 3: 4*3 / 225
    Duel duel{
        .attacker         = {.type = infantry_unit_type, .experience = 10, .hit_points = 1},
        .defender         = {.type = infantry_unit_type, .experience = 10, .hit_points = 1},
        .attacker_terrain = Terrain_default,
        .defender_terrain = Terrain_default
    };
    oracle.predict(duel, prediction);
    ASSERT_EQ(prediction.attacker_strike.damage.size(), 5u);
    EXPECT_NEAR(prediction.attacker_strike.damage[0], 141.0 / 225.0, 1e-12);
    EXPECT_NEAR(prediction.attacker_strike.damage[1],  44.0 / 225.0, 1e-12);
    EXPECT_NEAR(prediction.attacker_strike.damage[2],  28.0 / 225.0, 1e-12);
    EXPECT_NEAR(prediction.attacker_strike.damage[3],  12.0 / 225.0, 1e-12);
    EXPECT_EQ  (prediction.attacker_strike.damage[4],   0.0);

    // With one hit point any damage ends the battle; the attacker strikes first
    const double miss = 141.0 / 225.0;
    double       both = 1.0;
    double       attacker_destroyed = 0.0;
    double       defender_destroyed = 0.0;
    for (const Duel_round_state& round_state : prediction.get_rounds()) {
        defender_destroyed += both * (1.0 - miss);
        attacker_destroyed += both * miss * (1.0 - miss);
        both               *= miss * miss;
        EXPECT_NEAR(round_state.attacker.destroyed, attacker_destroyed, 1e-12);
        EXPECT_NEAR(round_state.defender.destroyed, defender_destroyed, 1e-12);
    }
    EXPECT_NEAR(prediction.defender_loss.destroyed, 6.0 * defender_destroyed, 1e-12); // production time 6
    EXPECT_NEAR(prediction.defender_loss.damaged,   0.0,                      1e-12);

    // Two of five hit points are left when the strike does 3 damage
    duel.attacker.hit_points = 5;
    duel.defender.hit_points = 5;
    oracle.predict(duel, prediction);
    const Duel_round_state& first = prediction.get_rounds().front();
    EXPECT_NEAR(first.defender.hit_points[2],       12.0 / 225.0,                     1e-12);
    EXPECT_NEAR(first.defender.expected_hit_points, 5.0 - ((44 + 56 + 36) / 225.0),   1e-12);
    EXPECT_NEAR(first.attacker.expected_hit_points, first.defender.expected_hit_points, 1e-12);
    const Duel_side_state& last = prediction.get_result().defender;
    EXPECT_NEAR(prediction.defender_loss.damaged, 6.0 * (((1.0 - last.destroyed) * 5.0) - last.expected_hit_points) / 5.0, 1e-12);
}

TEST_F(Battle_oracle_test, probabilities_sum_to_one_in_each_round)
{
    const Tiles&                   tiles = get_tiles();
    const std::array<terrain_t, 4> terrains{Terrain_default, mountain, find_city_terrain(4), water_deep};
    int                            duel_count = 0;
    for (unit_t attacker = 1; attacker < 28; ++attacker) {
        for (unit_t defender = 1; defender < 36; ++defender) {
            if (tiles.get_unit_type(defender).hit_points == 0) {
                continue;
            }
            const terrain_t terrain = terrains[static_cast<std::size_t>(attacker + defender) % terrains.size()];
            const Duel      duel{
                .attacker         = make_unit(attacker, (attacker * 5) % 16),
                .defender         = make_unit(defender, (defender * 7) % 16),
                .attacker_terrain = terrains[static_cast<std::size_t>(attacker) % terrains.size()],
                .defender_terrain = terrain
            };
            oracle.predict(duel, prediction);
            ++duel_count;
            ASSERT_NEAR(get_sum(prediction.attacker_strike.damage), 1.0, 1e-12) << get_name(duel);
            ASSERT_NEAR(get_sum(prediction.defender_strike.damage), 1.0, 1e-12) << get_name(duel);
            double attacker_destroyed = 0.0;
            double defender_destroyed = 0.0;
            for (const Duel_round_state& round_state : prediction.get_rounds()) {
                ASSERT_NEAR(get_sum(round_state.attacker.hit_points), 1.0, 1e-11) << get_name(duel);
                ASSERT_NEAR(get_sum(round_state.defender.hit_points), 1.0, 1e-11) << get_name(duel);
                ASSERT_GE(round_state.attacker.destroyed, attacker_destroyed);
                ASSERT_GE(round_state.defender.destroyed, defender_destroyed);
                attacker_destroyed = round_state.attacker.destroyed;
                defender_destroyed = round_state.defender.destroyed;
            }
            ASSERT_LE(attacker_destroyed + defender_destroyed, 1.0 + 1e-11); // not both
        }
    }
    EXPECT_GT(duel_count, 800);
}

TEST_F(Battle_oracle_test, agrees_with_simulated_battles)
{
    const terrain_t city = find_city_terrain(4);
    const auto      damaged = [](const unit_t type, const int experience, const int hit_points) -> Battle_unit {
        return Battle_unit{.type = type, .experience = experience, .hit_points = hit_points};
    };
    const auto      low     = [](Battle_unit unit) -> Battle_unit {
        unit.mode = Unit_mode::low;
        return unit;
    };
    const std::vector<Duel> duels{
        {make_unit(panzer_type),         low(make_unit(infantry_unit_type)), Terrain_default, mountain},
        {low(make_unit(infantry_unit_type)), make_unit(infantry_unit_type),  mountain,    Terrain_default},
        {low(make_unit(submarine_type)), make_unit(battleship_type),     water_deep,      water_deep},
        {make_unit(infantry_unit_type),  make_unit(infantry_unit_type),  Terrain_default, Terrain_default},
        {make_unit(infantry_unit_type),  make_unit(infantry_unit_type),  Terrain_default, mountain},
        {make_unit(panzer_type),         make_unit(panzer_type),         Terrain_default, Terrain_default},
        {make_unit(panzer_type),         make_unit(infantry_unit_type),  mountain,        mountain},
        {make_unit(antitank_type),       make_unit(panzer_type),         mountain,        Terrain_default},
        {make_unit(panzer_type),         make_unit(antitank_type),       Terrain_default, Terrain_default},
        {make_unit(fighter_type),        make_unit(bomber_type),         Terrain_default, Terrain_default},
        {make_unit(bomber_type),         make_unit(panzer_type),         Terrain_default, city},
        {make_unit(panzer_type),         make_unit(fighter_type),        Terrain_default, city}, // strikes from a free city
        {make_unit(fighter_type),        make_unit(infantry_unit_type),  city,            Terrain_default}, // strikes from a free city
        {make_unit(infantry_unit_type),  make_unit(antitank_type),       city,            city},
        {make_unit(t_boat_type),         make_unit(submarine_type),      water_deep,      water_deep},
        {make_unit(battleship_type),     make_unit(panzer_type),         water_deep,      Terrain_default},
        {make_unit(submarine_type),      make_unit(battleship_type),     water_deep,      water_deep},
        {make_unit(helichop_type, 15),   make_unit(panzer_type, 3),      Terrain_default, Terrain_default},
        {make_unit(panzer_type, 13),     make_unit(panzer_type, 7),      Terrain_default, mountain},
        {make_unit(infantry_unit_type, 0), make_unit(infantry_unit_type, 15), Terrain_default, Terrain_default},
        {damaged(panzer_type, 10, 3),    damaged(panzer_type, 10, 9),    Terrain_default, Terrain_default},
        {damaged(bomber_type, 12, 4),    damaged(antitank_type, 11, 1),  Terrain_default, city},
        {make_unit(bomber_type),         make_unit(get_tiles().get_city_unit_type(4)),         Terrain_default, city},
        {make_unit(panzer_type, 15),     damaged(get_tiles().get_city_unit_type(4), 10, 8),    Terrain_default, city}
    };
    for (Duel duel : duels) {
        duel.attacker_city = City_state::free; // no city unit is in the simulated hexes
        duel.defender_city = City_state::free;
        expect_simulation_agrees(duel);
        ASSERT_FALSE(HasFatalFailure());
    }
    // The deviations are those of sampling, neither larger nor smaller
    const double mean_square = squared_deviation_sum / check_count;
    RecordProperty("checks",      check_count);
    RecordProperty("mean_square", std::to_string(mean_square));
    EXPECT_GT(check_count, 150);
    EXPECT_NEAR(mean_square, 1.0, 0.3);
}

TEST_F(Battle_oracle_test, a_unit_without_city_defense_does_not_strike_in_an_owned_city)
{
    const Duel duel{make_unit(panzer_type), make_unit(fighter_type), Terrain_default, find_city_terrain(4)};
    oracle.predict(duel, prediction);
    EXPECT_FALSE(prediction.defender_strike.can_strike);
    EXPECT_TRUE (prediction.attacker_strike.can_strike);
    EXPECT_EQ(prediction.get_result().attacker.destroyed,           0.0);
    EXPECT_EQ(prediction.get_result().attacker.expected_hit_points, 24.0);
    EXPECT_EQ(prediction.attacker_loss.get_total(),                 0.0);
}

TEST_F(Battle_oracle_test, a_city_without_hit_points_falls_by_any_damage)
{
    Duel duel{
        make_unit(bomber_type),
        Battle_unit{.type = get_tiles().get_city_unit_type(3), .experience = 10, .hit_points = -4},
        Terrain_default,
        find_city_terrain(3)
    };
    oracle.predict(duel, prediction);
    const double destroyed = prediction.get_result().defender.destroyed;
    int          count     = 0;
    for (int i = 0; i < fight_count; ++i) {
        place(
            Battle_side{.units = {&duel.attacker, 1}, .terrain = duel.attacker_terrain},
            Battle_side{.units = {&duel.defender, 1}, .terrain = duel.defender_terrain}
        );
        fight();
        count += (state.find_unit(defender_ids.front()) == nullptr) ? 1 : 0;
    }
    EXPECT_NEAR(count, destroyed * fight_count, 5.0 * std::sqrt(destroyed * (1.0 - destroyed) * fight_count));
}

TEST_F(Battle_oracle_test, a_result_that_is_used_again_is_filled_anew)
{
    const Duel      large{make_unit(battleship_type),    make_unit(panzer_type),        water_deep,      Terrain_default};
    const Duel      tiny {make_unit(infantry_unit_type), make_unit(infantry_unit_type), Terrain_default, Terrain_default};
    Duel_prediction fresh;
    Battle_oracle{get_tiles()}.predict(tiny, fresh);
    oracle.predict(large, prediction);
    oracle.predict(tiny,  prediction);
    for (std::size_t i = 0; i < fresh.get_rounds().size(); ++i) {
        EXPECT_EQ(prediction.get_rounds()[i].attacker.hit_points, fresh.get_rounds()[i].attacker.hit_points);
        EXPECT_EQ(prediction.get_rounds()[i].defender.hit_points, fresh.get_rounds()[i].defender.hit_points);
    }
    EXPECT_EQ(prediction.attacker_loss.get_total(), fresh.attacker_loss.get_total());
}

TEST_F(Battle_oracle_test, an_estimate_is_the_battle_of_the_game)
{
    const std::array<Battle_unit, 2> attackers{make_unit(panzer_type, 12), make_unit(bomber_type)};
    const std::array<Battle_unit, 4> defenders{
        make_unit(get_tiles().get_city_unit_type(4)), make_unit(infantry_unit_type), make_unit(antitank_type), make_unit(fighter_type)
    };
    const Battle_side attacker{.units = attackers, .terrain = Terrain_default};
    const Battle_side defender{.units = defenders, .terrain = find_city_terrain(4)};
    constexpr int     sample_count = 200;
    const Random      random{77};
    Battle_estimate   estimate;
    oracle.estimate(attacker, defender, sample_count, random, estimate);
    EXPECT_TRUE(random == Random{77});

    // The same random numbers in a game give the same battles
    std::array<int, 4> destroyed {};
    std::array<int, 4> hit_points{};
    int                attackers_gone = 0;
    state.random = random;
    for (int i = 0; i < sample_count; ++i) {
        place(attacker, defender);
        fight();
        for (std::size_t unit_index = 0; unit_index < defenders.size(); ++unit_index) {
            const Unit* unit = state.find_unit(defender_ids[unit_index]);
            destroyed [unit_index] += (unit == nullptr) ? 1 : 0;
            hit_points[unit_index] += (unit == nullptr) ? 0 : std::max(0, unit->hit_points);
        }
        attackers_gone += ((state.find_unit(attacker_ids[0]) == nullptr) && (state.find_unit(attacker_ids[1]) == nullptr)) ? 1 : 0;
    }
    ASSERT_EQ(estimate.defender.units.size(), 4u);
    for (std::size_t unit_index = 0; unit_index < defenders.size(); ++unit_index) {
        EXPECT_NEAR(estimate.defender.units[unit_index].destroyed * sample_count,           destroyed [unit_index], 1e-9);
        EXPECT_NEAR(estimate.defender.units[unit_index].expected_hit_points * sample_count, hit_points[unit_index], 1e-9);
    }
    EXPECT_NEAR(estimate.attacker.destroyed * sample_count, attackers_gone, 1e-9);
    EXPECT_EQ(estimate.defender.units[0].loss.get_total(), 0.0); // a city has no production time
    EXPECT_GT(estimate.defender.units[1].destroyed, 0.0);
    EXPECT_NEAR(
        estimate.defender.loss.get_total(),
        estimate.defender.units[1].loss.get_total() + estimate.defender.units[2].loss.get_total() + estimate.defender.units[3].loss.get_total(),
        1e-9
    );
}

TEST_F(Battle_oracle_test, an_estimate_of_one_against_one_agrees_with_the_exact_result)
{
    const Duel duel{make_unit(infantry_unit_type), make_unit(infantry_unit_type), Terrain_default, Terrain_default};
    oracle.predict(duel, prediction);
    constexpr int   sample_count = 10000;
    Battle_estimate estimate;
    oracle.estimate(
        Battle_side{.units = {&duel.attacker, 1}, .terrain = duel.attacker_terrain},
        Battle_side{.units = {&duel.defender, 1}, .terrain = duel.defender_terrain},
        sample_count,
        Random{5},
        estimate
    );
    const double exact = prediction.get_result().attacker.destroyed;
    ASSERT_GT(exact, 0.01);
    EXPECT_NEAR(estimate.attacker.destroyed, exact, 5.0 * std::sqrt(exact * (1.0 - exact) / sample_count));
    EXPECT_NEAR(estimate.attacker.loss.get_total(), prediction.attacker_loss.get_total(), 0.05 * prediction.attacker_loss.get_total());
    EXPECT_NEAR(estimate.defender.loss.get_total(), prediction.defender_loss.get_total(), 0.05 * prediction.defender_loss.get_total());
}

class Ranged_oracle_test : public Battle_oracle_test
{
protected:
    // One shot at the units on city terrain, simulated and predicted; the exact result is returned in out_exact
    void expect_shots_agree(const Battle_unit& attacker, const std::span<const Battle_unit> units, Battle_side_estimate& out_exact)
    {
        const Battle_side side{.units = units, .terrain = find_city_terrain(4)};
        oracle.predict_shot(attacker, Terrain_default, City_state::free, side, out_exact);

        constexpr int       shot_count = 20000;
        std::vector<int>    destroyed (units.size(), 0);
        std::vector<double> hit_points(units.size(), 0.0);
        int                 empty_count = 0;
        for (int i = 0; i < shot_count; ++i) {
            fire(attacker, Terrain_default, side, 1);
            ASSERT_FALSE(HasFatalFailure());
            bool is_empty = true;
            for (std::size_t unit_index = 0; unit_index < units.size(); ++unit_index) {
                const Unit* const unit = state.find_unit(defender_ids[unit_index]);
                is_empty = is_empty && (unit == nullptr);
                destroyed [unit_index] += (unit == nullptr) ? 1 : 0;
                hit_points[unit_index] += (unit == nullptr) ? 0.0 : static_cast<double>(std::max(0, unit->hit_points));
            }
            empty_count += is_empty ? 1 : 0;
        }
        const auto expect_share = [](const double probability, const int count) -> void {
            ASSERT_GT(probability, 0.001);
            EXPECT_NEAR(count, probability * shot_count, 4.5 * std::sqrt(probability * (1.0 - probability) * shot_count));
        };
        for (std::size_t unit_index = 0; unit_index < units.size(); ++unit_index) {
            expect_share(out_exact.units[unit_index].destroyed, destroyed[unit_index]);
            EXPECT_NEAR(hit_points[unit_index] / shot_count, out_exact.units[unit_index].expected_hit_points, 0.06) << "unit " << unit_index;
            if (get_tiles().get_unit_type(units[unit_index].type).city_size > 0) {
                EXPECT_EQ(out_exact.units[unit_index].destroyed, out_exact.destroyed);
            }
        }
        expect_share(out_exact.destroyed, empty_count);
    }

    // Two hexes away, with a unit of the same player that sees the target
    void fire(const Battle_unit& attacker, const terrain_t attacker_terrain, const Battle_side& defender, const int shots)
    {
        place(Battle_side{.units = {&attacker, 1}, .terrain = attacker_terrain}, defender);
        const Tile_coordinate firing_hex = state.map.neighbor(home, direction_south);
        ASSERT_EQ(state.map.distance(firing_hex, target), 2);
        set_terrain(firing_hex, attacker_terrain);
        state.find_unit(attacker_ids.front())->location = firing_hex;
        static_cast<void>(add(0, infantry_unit_type, home));
        for (int shot = 0; shot < shots; ++shot) {
            const bool has_target = std::any_of(defender_ids.begin(), defender_ids.end(), [this](const unit_id_t id) -> bool { return state.find_unit(id) != nullptr; });
            if (has_target) {
                const Ranged_attack_command command{.unit = attacker_ids.front(), .target = target};
                ASSERT_EQ(execute(get_tiles(), state, 0, command, events), Command_result::ok);
            }
        }
    }
};

TEST_F(Ranged_oracle_test, agrees_with_simulated_shots)
{
    const terrain_t         city = find_city_terrain(4);
    const std::vector<Duel> duels{
        {make_unit(panzer_type),         make_unit(infantry_unit_type), Terrain_default, Terrain_default, Attack_kind::ranged, 1},
        {make_unit(heavy_aa_type),       make_unit(bomber_type),        Terrain_default, Terrain_default, Attack_kind::ranged, 3},
        {make_unit(artillery_type, 13),  make_unit(panzer_type),        Terrain_default, mountain,        Attack_kind::ranged, 3},
        {make_unit(artillery_type),      make_unit(infantry_unit_type), city,            city,            Attack_kind::ranged, 2},
        {make_unit(battleship_type),     make_unit(antitank_type),      water_deep,      Terrain_default, Attack_kind::ranged, 2},
        {make_unit(heavy_aa_type),       make_unit(get_tiles().get_city_unit_type(4)), Terrain_default, city, Attack_kind::ranged, 3}
    };
    for (const Duel& duel : duels) {
        oracle.predict(duel, prediction);
        ASSERT_EQ(prediction.get_rounds().size(), static_cast<std::size_t>(duel.shots));
        const Duel_side_state& exact = prediction.get_result().defender;
        EXPECT_NEAR(prediction.get_result().attacker.expected_hit_points, static_cast<double>(duel.attacker.hit_points), 1e-12);
        EXPECT_EQ(prediction.attacker_loss.get_total(), 0.0);
        EXPECT_FALSE(prediction.defender_strike.can_strike);
        std::vector<int> counts(exact.hit_points.size(), 0);
        for (int i = 0; i < fight_count; ++i) {
            fire(duel.attacker, duel.attacker_terrain, Battle_side{.units = {&duel.defender, 1}, .terrain = duel.defender_terrain}, duel.shots);
            ASSERT_FALSE(HasFatalFailure());
            const Unit* const unit = state.find_unit(defender_ids.front());
            ++counts[(unit != nullptr) ? static_cast<std::size_t>(unit->hit_points) : 0];
        }
        expect_distribution(exact.hit_points, counts, get_name(duel));
    }
}

TEST_F(Ranged_oracle_test, a_shot_at_one_unit_is_the_first_shot_of_the_pair)
{
    const Duel duel{make_unit(artillery_type), make_unit(infantry_unit_type), Terrain_default, Terrain_default, Attack_kind::ranged, 3};
    oracle.predict(duel, prediction);
    Battle_side_estimate shot;
    oracle.predict_shot(duel.attacker, duel.attacker_terrain, duel.attacker_city, Battle_side{.units = {&duel.defender, 1}, .terrain = duel.defender_terrain}, shot);
    const Duel_side_state& first = prediction.get_rounds().front().defender;
    EXPECT_NEAR(shot.destroyed,                    first.destroyed,           1e-12);
    EXPECT_NEAR(shot.units[0].destroyed,           first.destroyed,           1e-12);
    EXPECT_NEAR(shot.units[0].expected_hit_points, first.expected_hit_points, 1e-12);
}

// The attacker gains experience from what it destroys, and the city falls only with the last unit
TEST_F(Ranged_oracle_test, a_shot_at_a_stack_agrees_with_the_rule)
{
    const std::array<Battle_unit, 4> weak{
        Battle_unit{.type = heavy_aa_type, .experience = 10, .hit_points = 4},
        Battle_unit{.type = get_tiles().get_city_unit_type(4), .experience = 10, .hit_points = 4},
        Battle_unit{.type = panzer_type, .experience = 10, .hit_points = 3},
        Battle_unit{.type = panzer_type, .experience = 10, .hit_points = 3}
    };
    Battle_side_estimate exact;
    expect_shots_agree(make_unit(heavy_gun_type), weak, exact);
    EXPECT_GT(exact.units[3].destroyed, exact.units[2].destroyed); // by the experience from the one before
}

// A defended city goes below 0 hit points and falls with its last defender, whatever the shot does to the city
TEST_F(Ranged_oracle_test, a_city_without_hit_points_falls_with_its_last_defender)
{
    const unit_t city_type = get_tiles().get_city_unit_type(4);
    for (const int hit_points : {0, -3}) {
        const Battle_unit                city    {.type = city_type,   .experience = max_experience, .hit_points = hit_points};
        const Battle_unit                defender{.type = panzer_type, .experience = 10,             .hit_points = 2};
        const std::array<Battle_unit, 2> city_first{city, defender};
        const std::array<Battle_unit, 2> city_last {defender, city};
        for (const std::span<const Battle_unit> units : {std::span<const Battle_unit>{city_first}, std::span<const Battle_unit>{city_last}}) {
            Battle_side_estimate exact;
            expect_shots_agree(make_unit(artillery_type), units, exact);
        }
        Battle_side_estimate alone;
        expect_shots_agree(make_unit(artillery_type), {&city, 1}, alone);
    }
}

TEST_F(Ranged_oracle_test, who_can_not_fire_does_nothing)
{
    for (const Duel& duel : {
        Duel{make_unit(infantry_unit_type), make_unit(infantry_unit_type), Terrain_default,      Terrain_default, Attack_kind::ranged, 1},
        Duel{make_unit(helichop_type),      make_unit(infantry_unit_type), find_city_terrain(4), Terrain_default, Attack_kind::ranged, 2}
    }) {
        oracle.predict(duel, prediction);
        EXPECT_FALSE(prediction.attacker_strike.can_strike);
        EXPECT_EQ(prediction.defender_loss.get_total(), 0.0);
        EXPECT_EQ(prediction.get_result().defender.destroyed, 0.0);
    }
}

} // namespace power_deluxe::test

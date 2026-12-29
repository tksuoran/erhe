#include "game_fixture.hpp"

#include "battle_terrain.hpp"
#include "duel_details.hpp"
#include "exchange.hpp"
#include "matchup_matrix.hpp"
#include "oracle_explorer.hpp"

#include <fmt/format.h>

#include <algorithm>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr unit_t infantry      = 2;
constexpr unit_t panzer        = 7;
constexpr unit_t fighter       = 10;
constexpr unit_t heavy_gun     = 26;
constexpr unit_t battle_ship   = 20;
constexpr unit_t city_of_size_4 = 32;

auto get_terrain(const Terrain_class terrain_class) -> terrain_t
{
    return find_battle_terrains(get_tiles()).value()[static_cast<std::size_t>(terrain_class)];
}

auto make_explorer() -> Oracle_explorer
{
    Oracle_explorer explorer{get_tiles()};
    explorer.update_definitions();
    return explorer;
}

auto get_entry(const Strike_explanation& explanation, const Strike_row row) -> const Strike_entry&
{
    return explanation.entries[static_cast<std::size_t>(row)];
}

auto explain(const Duel& duel) -> Strike_explanation
{
    Battle_oracle   oracle{get_tiles()};
    Duel_prediction prediction;
    oracle.predict(duel, prediction);
    return explain_strike(get_tiles(), duel.attacker, duel.defender, duel.defender_terrain, duel.kind, prediction.attacker_strike);
}

auto make_duel(const unit_t attacker, const terrain_t attacker_terrain, const unit_t defender, const terrain_t defender_terrain) -> Duel
{
    return Duel{
        .attacker         = make_new_battle_unit(get_tiles(), attacker),
        .defender         = make_new_battle_unit(get_tiles(), defender),
        .attacker_terrain = attacker_terrain,
        .defender_terrain = defender_terrain
    };
}

}

TEST(Oracle_matrix, is_the_oracle_for_every_shown_pair)
{
    const Oracle_explorer explorer = make_explorer();
    const Matchup_matrix& matrix   = explorer.get_matrix();
    Battle_oracle         oracle{get_tiles()};
    Duel_prediction       prediction;
    ASSERT_EQ(matrix.get_rows().size(), 27u);
    ASSERT_EQ(explorer.get_shown_cells().size(), matrix.get_rows().size() * matrix.get_columns().size());
    for (const Shown_cell& shown : explorer.get_shown_cells()) {
        const Duel duel = matrix.make_duel(Matrix_setup{}, shown.attacker, shown.defender);
        oracle.predict(duel, prediction);
        const Matrix_cell& cell = matrix.get_cell(shown.attacker, shown.defender);
        EXPECT_EQ(cell.attacker_destroyed,        prediction.get_result().attacker.destroyed);
        EXPECT_EQ(cell.defender_destroyed,        prediction.get_result().defender.destroyed);
        EXPECT_EQ(cell.defender_loss.get_total(), prediction.defender_loss.get_total());
        EXPECT_TRUE(shown.is_possible); // the open terrain fits every type
    }
}

TEST(Oracle_matrix, setup_gives_terrain_experience_and_a_share_of_the_hit_points)
{
    const Oracle_explorer explorer = make_explorer();
    const terrain_t       forest   = get_terrain(Terrain_class::defensive);
    const Matrix_setup    setup{
        .attacker = Side_setup{.experience = 12},
        .defender = Side_setup{.terrain = forest, .hit_points_percent = 50}
    };
    const Duel duel = explorer.get_matrix().make_duel(setup, battle_ship, infantry);
    EXPECT_EQ(duel.attacker_terrain,    get_terrain(Terrain_class::water));
    EXPECT_EQ(duel.attacker.experience, 12);
    EXPECT_EQ(duel.defender_terrain,    forest);
    EXPECT_EQ(duel.defender.hit_points, 3); // of 5
    const Matrix_setup almost_dead{.defender = Side_setup{.hit_points_percent = 1}};
    EXPECT_EQ(explorer.get_matrix().make_duel(almost_dead, battle_ship, infantry).defender.hit_points, 1);
}

TEST(Oracle_matrix, filter_by_battle_type_and_technology)
{
    Oracle_explorer explorer = make_explorer();
    explorer.set_filter(
        Matrix_filter{
            .attacker_battle_types = 1u << Battle_type::bit_air,
            .defender_battle_types = (1u << Battle_type::bit_sea) | (1u << Battle_type::bit_city),
            .technology_limit      = 40
        }
    );
    const Matchup_matrix& matrix = explorer.get_matrix();
    ASSERT_FALSE(matrix.get_rows().empty());
    for (const unit_t type : matrix.get_rows()) {
        EXPECT_EQ(get_tiles().get_unit_type(type).battle_type, Battle_type::bit_air);
        EXPECT_LE(get_tiles().get_unit_type(type).tech_level,  40);
    }
    const std::ptrdiff_t city_count = std::count_if(
        matrix.get_columns().begin(), matrix.get_columns().end(), [](const unit_t type) -> bool { return get_tiles().get_unit_type(type).city_size > 0; }
    );
    EXPECT_EQ(city_count, 4);
    EXPECT_GT(matrix.get_columns().size(), 4u);
}

TEST(Oracle_matrix, order_by_technology_and_by_result)
{
    Oracle_explorer       explorer = make_explorer();
    const Matchup_matrix& matrix   = explorer.get_matrix();
    explorer.set_order(Matrix_order::technology);
    EXPECT_TRUE(
        std::is_sorted(
            matrix.get_rows().begin(), matrix.get_rows().end(),
            [](const unit_t lhs, const unit_t rhs) -> bool { return get_tiles().get_unit_type(lhs).tech_level < get_tiles().get_unit_type(rhs).tech_level; }
        )
    );
    explorer.set_order(Matrix_order::result);
    for (const Matrix_measure measure : {Matrix_measure::production_won, Matrix_measure::attacker_destroyed}) {
        explorer.set_measure(measure);
        const double sign = is_good_for_attacker(measure) ? 1.0 : -1.0;
        for (std::size_t row = 0; row < matrix.get_rows().size(); ++row) {
            double sum = 0.0;
            for (const unit_t defender : matrix.get_columns()) {
                sum += get_value(matrix.get_cell(matrix.get_rows()[row], defender), measure);
            }
            EXPECT_NEAR(matrix.get_row_average(row), sum / static_cast<double>(matrix.get_columns().size()), 1e-9);
            if (row > 0) {
                EXPECT_GE(sign * matrix.get_row_average(row - 1), sign * matrix.get_row_average(row));
            }
        }
        for (std::size_t column = 1; column < matrix.get_columns().size(); ++column) {
            EXPECT_GE(sign * matrix.get_column_average(column - 1), sign * matrix.get_column_average(column));
        }
    }
}

TEST(Oracle_matrix, measures_colors_and_texts)
{
    const Matrix_cell cell{
        .attacker_destroyed = 0.25,
        .defender_destroyed = 0.5,
        .attacker_loss      = Production_loss{.destroyed = 4.0, .damaged = 1.0},
        .defender_loss      = Production_loss{.destroyed = 12.0, .damaged = 1.0},
        .attacker_cost      = 16.0
    };
    EXPECT_EQ(get_value(cell, Matrix_measure::defender_destroyed), 0.5);
    EXPECT_EQ(get_value(cell, Matrix_measure::attacker_destroyed), 0.25);
    EXPECT_EQ(get_value(cell, Matrix_measure::production_won),     8.0);
    EXPECT_EQ(get_value(cell, Matrix_measure::production_return),  0.5);

    EXPECT_EQ(get_color_position(Matrix_measure::defender_destroyed, 0.5, 1.0),  0.5);
    EXPECT_EQ(get_color_position(Matrix_measure::attacker_destroyed, 0.5, 1.0), -0.5);
    EXPECT_EQ(get_color_position(Matrix_measure::production_won,  -40.0, 16.0), -1.0);

    EXPECT_EQ(make_cell_text(Matrix_measure::defender_destroyed, 0.0    ).get(), "");
    EXPECT_EQ(make_cell_text(Matrix_measure::defender_destroyed, 0.001  ).get(), "<1");
    EXPECT_EQ(make_cell_text(Matrix_measure::defender_destroyed, 0.424  ).get(), "42");
    EXPECT_EQ(make_cell_text(Matrix_measure::defender_destroyed, 0.997  ).get(), ">99");
    EXPECT_EQ(make_cell_text(Matrix_measure::defender_destroyed, 1.0    ).get(), "100");
    EXPECT_EQ(make_cell_text(Matrix_measure::production_won,     0.01   ).get(), "");
    EXPECT_EQ(make_cell_text(Matrix_measure::production_won,     1.26   ).get(), "+1.3");
    EXPECT_EQ(make_cell_text(Matrix_measure::production_won,     -12.4  ).get(), "-12");
}

TEST(Oracle_matrix, terrains_to_choose_are_different)
{
    const std::vector<terrain_t> terrains = list_battle_terrains(get_tiles());
    EXPECT_NE(std::find(terrains.begin(), terrains.end(), get_terrain(Terrain_class::defensive)), terrains.end());
    EXPECT_LT(terrains.size(), get_tiles().get_terrain_type_count());
    for (const terrain_t terrain : terrains) {
        EXPECT_NE(get_tiles().get_terrain_type(terrain).move_type_allow_mask, 0u);
    }
}

TEST(Duel_details, strike_shows_every_modifier)
{
    const terrain_t city     = get_terrain(Terrain_class::city);
    Duel            duel     = make_duel(panzer, get_terrain(Terrain_class::open), infantry, city);
    duel.attacker.experience = 12;
    const Strike_explanation strike = explain(duel);
    EXPECT_TRUE(strike.can_strike);
    EXPECT_EQ(get_entry(strike, Strike_row::attack).value,               "10");
    EXPECT_EQ(get_entry(strike, Strike_row::attack).reason,              "against Ground");
    EXPECT_EQ(get_entry(strike, Strike_row::attack_experience).value,    "x 1.2");
    EXPECT_EQ(get_entry(strike, Strike_row::light_ground).value,         "x 0.5");
    EXPECT_EQ(get_entry(strike, Strike_row::light_ground).reason,        "Infantry is light ground");
    EXPECT_TRUE(get_entry(strike, Strike_row::city).is_neutral);         // a Panzer is as good in a city
    EXPECT_EQ(get_entry(strike, Strike_row::attack_value).value,         "= 6.0");
    EXPECT_EQ(get_entry(strike, Strike_row::defense).value,              "5");
    EXPECT_TRUE(get_entry(strike, Strike_row::defense_experience).is_neutral);
    const int bonus = get_tiles().get_terrain_type(city).defence_bonus; // in tenths
    EXPECT_EQ(get_entry(strike, Strike_row::terrain).value,              fmt::format("x {}.{}", bonus / 10, bonus % 10));
    EXPECT_EQ(get_entry(strike, Strike_row::terrain).reason,             "City");
    EXPECT_EQ(get_entry(strike, Strike_row::defense_value).value,        fmt::format("= {}.{}", (5 * bonus) / 10, (5 * bonus) % 10));
}

TEST(Duel_details, terrain_does_not_help_aircraft_and_they_do_not_strike_from_a_city)
{
    const terrain_t          city   = get_terrain(Terrain_class::city);
    const Strike_explanation at_air = explain(make_duel(infantry, get_terrain(Terrain_class::open), fighter, city));
    EXPECT_TRUE(get_entry(at_air, Strike_row::terrain).is_neutral);
    EXPECT_EQ(get_entry(at_air, Strike_row::terrain).reason, "does not help aircraft");
    const Strike_explanation from_city = explain(make_duel(fighter, city, infantry, get_terrain(Terrain_class::open)));
    EXPECT_FALSE(from_city.can_strike);
    EXPECT_EQ(get_entry(from_city, Strike_row::hit_chance).value, "none");
}

TEST(Duel_details, issues_tell_what_the_rules_refuse)
{
    const terrain_t land   = get_terrain(Terrain_class::open);
    const terrain_t forest = get_terrain(Terrain_class::defensive);
    const terrain_t water  = get_terrain(Terrain_class::water);
    Duel_checker    checker{get_tiles()};
    EXPECT_TRUE(checker.check(make_duel(panzer, land, infantry, forest)).is_possible());
    EXPECT_TRUE(checker.check(make_duel(battle_ship, water, infantry, land)).is_possible()); // ships strike at the shore

    const Duel        in_water = make_duel(panzer, water, battle_ship, land);
    const Duel_issues issues   = checker.check(in_water);
    EXPECT_TRUE(issues.attacker_can_not_stand);
    EXPECT_TRUE(issues.defender_can_not_stand);
    EXPECT_EQ(get_issue_texts(get_tiles(), in_water, issues).size(), 2u);

    const Duel slow = make_duel(heavy_gun, land, infantry, forest);
    EXPECT_TRUE(checker.check(slow).attacker_lacks_move_points);
    EXPECT_EQ(get_issue_texts(get_tiles(), slow, checker.check(slow)), std::vector<std::string>{"Heavy Gun has too few move points to attack into Forest"});
    EXPECT_TRUE(checker.check(make_duel(city_of_size_4, get_terrain(Terrain_class::city), infantry, land)).attacker_is_city);
}

// Three types in a circle, and a fourth that nobody hurts
TEST(Duel_details, a_hidden_unit_has_its_factors_and_needs_its_terrain)
{
    constexpr terrain_t forest = 41;
    Duel_checker        checker{get_tiles()};
    Duel                duel = make_duel(7, Terrain_default, 2, forest); // a panzer attacks infantry
    duel.defender.mode = Unit_mode::low;
    const Strike_explanation strike = explain(duel);
    EXPECT_EQ(strike.entries[static_cast<std::size_t>(Strike_row::defense_mode)].value, "x 1.5");
    EXPECT_TRUE(strike.entries[static_cast<std::size_t>(Strike_row::attack_mode)].is_neutral);
    EXPECT_TRUE(checker.check(duel).is_possible());
    duel.defender_terrain = Terrain_default;
    const Duel_issues issues = checker.check(duel);
    EXPECT_TRUE(issues.defender_can_not_hide);
    EXPECT_FALSE(issues.is_possible());
    EXPECT_EQ(get_issue_texts(get_tiles(), duel, issues).size(), 1u);
}

TEST(Exchange_table, beats_counters_and_report)
{
    constexpr unit_t a = 2;
    constexpr unit_t b = 3;
    constexpr unit_t c = 4;
    constexpr unit_t d = 5;
    const std::vector<unit_t> types{a, b, c, d};
    Exchange_table            table;
    table.reset(get_tiles(), types);
    const auto set = [&table](const unit_t winner, const unit_t loser, const double destroyed, const double lost) -> void {
        table.set(winner, loser, Exchange{.destroyed = destroyed, .lost = lost,      .is_harmless = false});
        table.set(loser, winner, Exchange{.destroyed = lost,      .lost = destroyed, .is_harmless = false});
    };
    set(a, b, 4.0, 2.0);
    set(b, c, 4.0, 1.0);
    set(c, a, 4.0, 2.0);
    set(d, a, 1.0, 0.0);
    EXPECT_TRUE (table.is_beaten(b, a));
    EXPECT_FALSE(table.is_beaten(a, b));
    EXPECT_FALSE(table.is_beaten(c, d)); // both unhurt
    EXPECT_EQ(get_ratio(table.get(d, a)), highest_ratio);

    Type_report report;
    make_type_report(table, a, types, report);
    ASSERT_EQ(report.beats.size(), 1u);
    EXPECT_EQ(report.beats.front().type, b);
    ASSERT_EQ(report.beaten_by.size(), 2u);
    EXPECT_EQ(report.beaten_by[0].type, d); // the higher ratio first
    EXPECT_EQ(report.beaten_by[1].type, c);
    EXPECT_EQ(report.best_by_ratio,  d);
    EXPECT_EQ(report.best_by_return, c); // it wins 2, the other one 1

    const std::vector<unit_t> without_d{a, b, c};
    EXPECT_EQ(table.find_best_counter(Counter_measure::ratio, a, without_d), c);
    EXPECT_EQ(table.find_best_counter(Counter_measure::ratio, c, std::vector<unit_t>{a, c}), Unit_none);
}

TEST(Oracle_explorer, type_report_keeps_to_the_technology_limit)
{
    Oracle_explorer explorer = make_explorer();
    explorer.select_type(panzer);
    const std::size_t count = explorer.get_type_report().beaten_by.size();
    Matrix_filter     filter;
    filter.technology_limit = 33;
    explorer.set_filter(filter);
    const Type_report& report = explorer.get_type_report();
    EXPECT_LT(report.beaten_by.size(), count);
    ASSERT_FALSE(report.beaten_by.empty());
    for (const Opponent_result& opponent : report.beaten_by) {
        EXPECT_LE(get_tiles().get_unit_type(opponent.type).tech_level, 33);
    }
    EXPECT_EQ(report.best_by_ratio, report.beaten_by.front().type);
}

TEST(Oracle_explorer, exchange_twice_changes_nothing)
{
    Oracle_explorer explorer = make_explorer();
    Matrix_setup    setup;
    setup.defender = Side_setup{.terrain = get_terrain(Terrain_class::defensive), .experience = 13, .hit_points_percent = 40};
    explorer.set_setup(setup);
    explorer.open_pair(panzer, infantry);
    const Duel duel = explorer.get_attack().duel;
    EXPECT_EQ(duel.defender.experience, 13);
    const double destroyed = explorer.get_attack().prediction.get_result().defender.destroyed;

    explorer.exchange_sides();
    EXPECT_EQ(explorer.get_setup().attacker,              setup.defender);
    EXPECT_EQ(explorer.get_attack().duel.attacker,        duel.defender);
    EXPECT_EQ(explorer.get_attack().duel.attacker_terrain, duel.defender_terrain);
    EXPECT_EQ(explorer.get_counter_attack().prediction.get_result().defender.destroyed, destroyed);
    explorer.exchange_sides();
    EXPECT_EQ(explorer.get_setup(),                  setup);
    EXPECT_EQ(explorer.get_attack().duel.attacker,   duel.attacker);

    explorer.reset_to_new_units();
    EXPECT_EQ(explorer.get_setup().defender.terrain, setup.defender.terrain);
    EXPECT_EQ(explorer.get_attack().duel.defender,   make_new_battle_unit(get_tiles(), infantry));
}

TEST(Oracle_explorer, pair_can_differ_from_the_matrix)
{
    Oracle_explorer explorer = make_explorer();
    Duel            duel     = make_duel(panzer, get_terrain(Terrain_class::open), infantry, get_terrain(Terrain_class::city));
    duel.attacker.hit_points = 7;
    explorer.open_pair(duel);
    EXPECT_EQ(explorer.get_attack().duel.attacker.hit_points, 7);
    EXPECT_EQ(explorer.get_setup(), Matrix_setup{});
}

TEST(Oracle_explorer, reads_changed_types)
{
    Tiles           tiles = get_tiles();
    Oracle_explorer explorer{tiles};
    explorer.update_definitions();
    explorer.open_pair(panzer, infantry);
    const double before = explorer.get_matrix().get_cell(panzer, infantry).defender_destroyed;
    tiles.get_unit_type(panzer).attack[Battle_type::bit_ground] *= 2;
    tiles.get_unit_type(panzer).hit_points = 9;
    explorer.update_definitions();
    EXPECT_GT(explorer.get_matrix().get_cell(panzer, infantry).defender_destroyed, before);
    EXPECT_EQ(explorer.get_attack().duel.attacker.hit_points, 9);

    tiles.get_unit_type(infantry).hit_points = 0; // a placeholder now
    explorer.update_definitions();
    EXPECT_FALSE(explorer.has_pair());
    EXPECT_FALSE(explorer.get_matrix().contains(panzer, infantry));
    EXPECT_EQ(explorer.get_matrix().get_rows().size(), 26u);

    for (terrain_t terrain = 0; terrain < static_cast<terrain_t>(tiles.get_terrain_type_count()); ++terrain) {
        tiles.get_terrain_type(terrain).move_type_allow_mask = 0u;
    }
    explorer.update_definitions();
    EXPECT_FALSE(explorer.is_ready());
}

TEST(Oracle_pair, ranged_attacks_show_who_can_fire_and_each_shot)
{
    Oracle_explorer explorer = make_explorer();
    explorer.open_pair(heavy_gun, infantry);
    explorer.set_kind(Attack_kind::ranged);
    const Matchup_matrix& matrix = explorer.get_matrix();
    EXPECT_EQ(matrix.get_rows().size(),    14u);
    EXPECT_EQ(matrix.get_columns().size(), 27u);
    for (const unit_t type : matrix.get_rows()) {
        EXPECT_TRUE(has_ranged_attack(get_tiles().get_unit_type(type), Unit_mode::normal));
        EXPECT_EQ(matrix.get_cell(type, infantry).attacker_loss.get_total(), 0.0);
    }
    const Pair_attack& attack = explorer.get_attack();
    EXPECT_EQ(attack.duel.shots, 3);
    ASSERT_EQ(attack.prediction.get_rounds().size(), 3u);
    EXPECT_GT(attack.prediction.get_rounds()[2].defender.destroyed, attack.prediction.get_rounds()[0].defender.destroyed);
    EXPECT_EQ(attack.prediction.get_result().defender.destroyed, matrix.get_cell(heavy_gun, infantry).defender_destroyed);
    EXPECT_EQ(get_entry(explorer.get_attacker_strike(), Strike_row::ranged).value, "x 3.0");
    EXPECT_FALSE(get_entry(explorer.get_attacker_strike(), Strike_row::ranged).is_neutral);

    // Infantry can not answer
    EXPECT_FALSE(explorer.get_counter_attack().issues.is_possible());
    EXPECT_EQ(explorer.get_counter_attack().issue_texts.front(), "Infantry has no ranged attack");
    EXPECT_EQ(explorer.get_counter_attack().prediction.defender_loss.get_total(), 0.0);
    EXPECT_FALSE(explorer.get_defender_strike().can_strike);

    // A pair brings its kind of attack
    explorer.open_pair(make_duel(panzer, Terrain_default, infantry, Terrain_default));
    EXPECT_EQ(explorer.get_setup().kind, Attack_kind::close);
    EXPECT_EQ(matrix.get_rows().size(), 27u);
    EXPECT_TRUE(get_entry(explorer.get_attacker_strike(), Strike_row::ranged).is_neutral);
}

TEST(Oracle_pair, who_does_not_fire_from_a_city_is_marked)
{
    constexpr unit_t helichop = 15;
    Duel_checker     checker{get_tiles()};
    Duel             duel = make_duel(helichop, get_terrain(Terrain_class::city), infantry, Terrain_default);
    duel.kind = Attack_kind::ranged;
    EXPECT_TRUE(checker.check(duel).attacker_is_silent_in_city);
    duel.attacker_terrain = Terrain_default;
    EXPECT_TRUE(checker.check(duel).is_possible());
}

} // namespace power_deluxe::test

#include "bot_plan_fixture.hpp"

#include "bot.hpp"
#include "bot_style.hpp"
#include "player_view.hpp"
#include "production_demands.hpp"
#include "production_planner.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <set>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr unit_t panzer = 7;

}

TEST(Bot_style, seeds_in_a_row_get_all_styles)
{
    for (const uint64_t first : {uint64_t{1}, uint64_t{1000}, uint64_t{0xfffffffffffffff0ull}}) {
        std::set<Bot_style> styles;
        for (uint64_t i = 0; i < bot_style_count; ++i) {
            styles.insert(get_bot_style(first + i));
        }
        EXPECT_EQ(styles.size(), bot_style_count) << first;
    }
    EXPECT_EQ(get_bot_style(77), get_bot_style(77));
}

TEST(Bot_style, has_a_label_for_people)
{
    for (unsigned int i = 0; i < bot_style_count; ++i) {
        const Bot_style style = static_cast<Bot_style>(i);
        EXPECT_NE(std::string{get_label(style)},       "?");
        EXPECT_NE(std::string{get_description(style)}, "?");
        EXPECT_EQ(get_style_label(c_str(style)), get_label(style));
    }
    EXPECT_EQ(get_style_label("of_a_later_program"), "of_a_later_program");
}

TEST(Bot_style, has_a_name_and_settings_of_its_own)
{
    std::set<std::string> names;
    for (unsigned int i = 0; i < bot_style_count; ++i) {
        const Bot_style style = static_cast<Bot_style>(i);
        EXPECT_TRUE(names.insert(c_str(style)).second) << c_str(style);
        EXPECT_EQ(parse_bot_style(c_str(style)), style);
        for (unsigned int other = 0; other < i; ++other) {
            EXPECT_FALSE(make_style_settings(style) == make_style_settings(static_cast<Bot_style>(other))) << c_str(style);
        }
    }
    EXPECT_FALSE(parse_bot_style("nobody").has_value());
    EXPECT_TRUE(make_style_settings(Bot_style::balanced) == Bot_settings{});
}

TEST_F(Bot_plan, asks_for_explorers_while_land_in_reach_is_unknown)
{
    {
        Bot bot{get_tiles(), 1, 0, Bot_settings{.scouts = Scout_policy::never, .explorers = 3}};
        static_cast<void>(begin_turn(bot));
        EXPECT_EQ(count_demands(bot, Demand_source::explore), 2); // the Infantry in the city is one
    }
    {
        Bot bot{get_tiles(), 1, 0, make_settings_without_scouts()};
        static_cast<void>(begin_turn(bot));
        EXPECT_EQ(count_demands(bot, Demand_source::explore), 0);
    }
    state.map.for_each_tile([this](const Tile_coordinate position) -> void { state.known_terrain[0].learn(position, state.map.get_terrain_tile(position)); });
    Bot bot{get_tiles(), 1, 0, Bot_settings{.scouts = Scout_policy::never, .explorers = 3}};
    static_cast<void>(begin_turn(bot));
    EXPECT_EQ(count_demands(bot, Demand_source::explore), 0);
}

TEST_F(Bot_plan, makes_the_cheapest_capturer_for_a_city_without_an_owner)
{
    add_free_city(Tile_coordinate{7, 4});
    add_free_city(Tile_coordinate{4, 8});
    state.players[0].technology = 100;
    int least_time = 1000;
    for (unit_t type_id = 1; type_id < static_cast<unit_t>(get_tiles().get_unit_type_count()); ++type_id) {
        const Unit_type& type = get_tiles().get_unit_type(type_id);
        if (can_be_produced(type) && is_bot_capturer(type, Gun_use_policy::kept_back)) {
            least_time = std::min(least_time, type.production_time);
        }
    }
    const auto get_product = [this](const Capturer_policy policy) -> unit_t {
        Bot                                 bot{get_tiles(), 1, 0, Bot_settings{.scouts = Scout_policy::never, .capturers = policy}};
        const Game_command                  command    = begin_turn(bot);
        const Set_production_command* const production = std::get_if<Set_production_command>(&command);
        EXPECT_NE(production, nullptr);
        return (production != nullptr) ? production->type : Unit_none;
    };
    const Unit_type& cheap = get_tiles().get_unit_type(get_product(Capturer_policy::cheapest));
    EXPECT_EQ(cheap.production_time, least_time) << cheap.name;
    EXPECT_TRUE(is_bot_capturer(cheap, Gun_use_policy::kept_back)) << cheap.name;
    const Unit_type& best = get_tiles().get_unit_type(get_product(Capturer_policy::best_fighter));
    EXPECT_GT(best.production_time, least_time) << best.name;
}

TEST_F(Bot_plan, a_garrison_stays_in_every_city)
{
    const Game_state   start = state;
    const Bot_settings with_garrison{.scouts = Scout_policy::never, .garrison = Garrison_policy::always};
    Bot guard{get_tiles(), 1, 0, with_garrison};
    play_turn(guard);
    EXPECT_EQ(state.find_unit(infantry[0])->location, home); // the only defender
    EXPECT_EQ(count_demands(guard, Demand_source::defense), 0);

    state = start;
    Bot other{get_tiles(), 1, 0, make_settings_without_scouts()};
    play_turn(other);
    EXPECT_NE(state.find_unit(infantry[0])->location, home); // it explores
    EXPECT_EQ(count_demands(other, Demand_source::defense), 0); // no enemy is near

    state = start;
    state.find_unit(infantry[0])->location = Tile_coordinate{1, 4};
    Bot empty{get_tiles(), 1, 0, with_garrison};
    static_cast<void>(begin_turn(empty));
    EXPECT_EQ(count_demands(empty, Demand_source::defense), 1);
}

TEST_F(Bot_plan, garrisons_after_contact_begin_when_an_enemy_is_seen)
{
    state.find_unit(infantry[0])->location = Tile_coordinate{1, 4};
    const Bot_settings after_contact{.scouts = Scout_policy::never, .garrison = Garrison_policy::after_contact};
    {
        Bot bot{get_tiles(), 1, 0, after_contact};
        static_cast<void>(begin_turn(bot));
        EXPECT_EQ(count_demands(bot, Demand_source::defense), 0);
    }
    static_cast<void>(add(0, infantry_unit_type, Tile_coordinate{8, 4}));
    static_cast<void>(add(1, panzer, Tile_coordinate{10, 4})); // in sight, and too far from the city to threaten it
    Bot bot{get_tiles(), 1, 0, after_contact};
    static_cast<void>(begin_turn(bot));
    EXPECT_EQ(count_demands(bot, Demand_source::defense), 1);
    Bot other{get_tiles(), 1, 0, make_settings_without_scouts()};
    static_cast<void>(begin_turn(other));
    EXPECT_EQ(count_demands(other, Demand_source::defense), 0);
}

TEST_F(Bot_plan, a_garrison_still_takes_a_city_without_an_owner)
{
    const Tile_coordinate free_city{3, 4};
    add_free_city(free_city);
    Bot guard{get_tiles(), 1, 0, Bot_settings{.scouts = Scout_policy::never, .garrison = Garrison_policy::always}};
    for (int turn = 0; turn < 3; ++turn) {
        play_turn(guard);
    }
    EXPECT_TRUE(has_own_city_at(free_city));
}

TEST_F(Bot_plan, a_bias_changes_what_the_cities_make)
{
    state.players[0].technology = 45;
    coordinate_t y = 2;
    for (int i = 0; i < 3; ++i) {
        static_cast<void>(add(1, panzer, Tile_coordinate{2, y++}));
    }
    const auto get_product = [this](const Bot_settings& settings) -> unit_t {
        Bot                                 bot{get_tiles(), 1, 0, settings};
        const Game_command                  command    = begin_turn(bot);
        const Set_production_command* const production = std::get_if<Set_production_command>(&command);
        EXPECT_NE(production, nullptr);
        return (production != nullptr) ? production->type : Unit_none;
    };
    const Bot_settings plain{.siege = Siege_policy::never, .scouts = Scout_policy::never};
    Bot_settings       air   = plain;
    Bot_settings       armor = plain;
    air.air_bias     = 100.0;
    armor.armor_bias = 100.0;
    const Unit_type& usual     = get_tiles().get_unit_type(get_product(plain));
    const Unit_type& air_type  = get_tiles().get_unit_type(get_product(air));
    const Unit_type& land_type = get_tiles().get_unit_type(get_product(armor));
    EXPECT_FALSE(is_aircraft(usual)) << usual.name;
    EXPECT_TRUE(is_aircraft(air_type)) << air_type.name;
    EXPECT_EQ(land_type.move_type_bits & (1u << Movement_type::bit_light_ground), 0u) << land_type.name;
    EXPECT_EQ(land_type.battle_type, Battle_type::bit_ground) << land_type.name;
}

} // namespace power_deluxe::test

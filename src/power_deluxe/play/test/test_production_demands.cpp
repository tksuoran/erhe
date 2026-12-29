#include "game_fixture.hpp"

#include "bot.hpp"
#include "player_view.hpp"

#include "combat.hpp"
#include "game_rules.hpp"
#include "production_planner.hpp"
#include "production_demands.hpp"
#include "region_map.hpp"
#include "rule_helpers.hpp"
#include "tiles.hpp"

namespace power_deluxe::test {

namespace {

constexpr unit_t settler_type   = 1;
constexpr unit_t infantry_type  = 2;
constexpr unit_t mech_inf_type  = 6;
constexpr unit_t panzer_type    = 7;
constexpr unit_t fighter_type   = 10;

// Makes the preferred type, or the first one that serves the need
class Simple_chooser : public IProduction_chooser
{
public:
    auto choose(const Unit& city, const Production_demand& demand) -> unit_t override
    {
        static_cast<void>(city);
        if (demand.type != Unit_none) {
            return demand.type;
        }
        for (unit_t type = 1; type < static_cast<unit_t>(get_tiles().get_unit_type_count()); ++type) {
            if (can_be_produced(get_tiles().get_unit_type(type)) && serves_demand(get_tiles(), type, demand, Gun_use_policy::kept_back)) {
                return type;
            }
        }
        return Unit_none;
    }

    auto accepts(const Unit& city, const Production_demand& demand) -> bool override
    {
        static_cast<void>(demand);
        return city.id != refused_city;
    }

    unit_id_t refused_city{no_unit_id};
};

}

// Player 0 has a second city in the east; the cities make Settlers with no progress
class Production_demands_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        set_terrain(east, find_city_terrain(4));
        east_city = add(0, get_tiles().get_city_unit_type(4), east);
        for (const unit_id_t id : {cities[0], east_city}) {
            state.find_unit(id)->production          = settler_type;
            state.find_unit(id)->production_progress = 0;
        }
    }

    void fill(const std::vector<Production_demand>& demands)
    {
        plan.clear();
        for (const Production_demand& demand : demands) {
            plan.add(demand);
        }
        Region_map regions{get_tiles()};
        plan.fill(get_tiles(), state, 0, regions, chooser, Gun_use_policy::kept_back);
    }

    [[nodiscard]] auto get_type(const unit_id_t city) const -> unit_t
    {
        const Demand_assignment* const assignment = plan.find_assignment(city);
        return (assignment != nullptr) ? assignment->type : Unit_none;
    }

    const Tile_coordinate east{18, 8};
    unit_id_t             east_city{no_unit_id};
    Production_demands    plan;
    Simple_chooser        chooser;
};

TEST_F(Production_demands_test, a_demand_goes_to_the_city_that_fills_it_soonest)
{
    const Tile_coordinate near_east{16, 8};
    fill({Production_demand{.type = infantry_type, .place = near_east}});
    EXPECT_EQ(get_type(east_city), infantry_type);
    EXPECT_EQ(get_type(cities[0]), Unit_none);

    // Without a place the production time decides, and fields shorten it (rule R24)
    const Tile_coordinate home = get_city_location(0);
    for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
        set_terrain(state.map.neighbor(home, direction), Terrain_field);
    }
    ASSERT_EQ(count_city_fields(get_tiles(), state.map, home), max_city_field_count);
    ASSERT_LT(
        get_production_time(get_tiles(), state.map, *state.find_unit(cities[0]), panzer_type, state.parameters.production_factor),
        get_production_time(get_tiles(), state.map, *state.find_unit(east_city), panzer_type, state.parameters.production_factor)
    );
    fill({Production_demand{.type = panzer_type}});
    EXPECT_EQ(get_type(cities[0]), panzer_type);
    EXPECT_EQ(get_type(east_city), Unit_none);

    // The higher priority is filled first, and each city fills one demand
    fill({Production_demand{.type = infantry_type, .priority = 1.0}, Production_demand{.type = panzer_type, .priority = 2.0}});
    EXPECT_EQ(get_type(cities[0]), panzer_type);
    EXPECT_EQ(get_type(east_city), infantry_type);
    EXPECT_EQ(plan.count_filling(0), 1);

    // The constraints of the chooser hold
    chooser.refused_city = cities[0];
    fill({Production_demand{.type = panzer_type}});
    EXPECT_EQ(get_type(east_city), panzer_type);
    EXPECT_EQ(get_type(cities[0]), Unit_none);
}

// Rule R6: a city gives up no progress for a demand
TEST_F(Production_demands_test, a_city_with_progress_keeps_its_product)
{
    state.find_unit(east_city)->production          = panzer_type;
    state.find_unit(east_city)->production_progress = 3;
    const Tile_coordinate near_east{16, 8};
    fill({Production_demand{.type = infantry_type, .place = near_east}});
    EXPECT_EQ(get_type(east_city), Unit_none);
    EXPECT_EQ(get_type(cities[0]), infantry_type); // farther, but without progress to lose

    state.find_unit(cities[0])->production_progress = 3;
    fill({Production_demand{.type = infantry_type, .place = near_east}});
    EXPECT_TRUE(plan.get_assignments().empty());

    // One that makes what the demand needs keeps it
    state.find_unit(east_city)->production = mech_inf_type;
    state.find_unit(cities[0])->production = fighter_type;
    fill({Production_demand{.need = Demand_need::capturer, .count = 2}});
    ASSERT_NE(plan.find_assignment(east_city), nullptr);
    EXPECT_EQ(get_type(east_city), mech_inf_type);
    EXPECT_FALSE(plan.find_assignment(east_city)->is_new);
    EXPECT_EQ(get_type(cities[0]), Unit_none);
}

TEST_F(Production_demands_test, a_defender_demand_changes_the_product_at_once)
{
    state.find_unit(east_city)->production          = fighter_type;
    state.find_unit(east_city)->production_progress = 3;
    ASSERT_FALSE(is_city_defender(get_tiles().get_unit_type(fighter_type)));
    fill({Production_demand{.need = Demand_need::defender, .city = east_city}});
    EXPECT_EQ(get_type(east_city), Unit_none);

    fill({Production_demand{.need = Demand_need::defender, .city = east_city, .change = Demand_change::at_once}});
    ASSERT_NE(plan.find_assignment(east_city), nullptr);
    EXPECT_TRUE(is_city_defender(get_tiles().get_unit_type(get_type(east_city))));
    EXPECT_TRUE(plan.find_assignment(east_city)->is_new);
    EXPECT_EQ(get_type(cities[0]), Unit_none); // a demand of one city
}

TEST_F(Production_demands_test, a_siege_gun_fires_and_takes_more_from_cities)
{
    for (unit_t type = 1; type < static_cast<unit_t>(get_tiles().get_unit_type_count()); ++type) {
        const Unit_type& info = get_tiles().get_unit_type(type);
        EXPECT_EQ(is_siege_gun(info), has_ranged_attack(info, Unit_mode::normal) && (info.city_attack_modifier > 10) && (info.battle_type == Battle_type::bit_ground) && (info.city_size == 0));
    }
    fill({Production_demand{.need = Demand_need::siege_gun}, Production_demand{.count = 0}});
    EXPECT_EQ(plan.get_demands().size(), 1u); // one for no units is no demand
}

// What no demand asks for comes from the counter scores, as without the plan
TEST_F(Production_demands_test, the_counters_fill_what_no_demand_asks_for)
{
    state.turn = state.parameters.protection_turn_count + 1;
    const auto first_products = [this](const Bot_settings& settings) -> std::vector<Game_command> {
        const Game_state          start = state;
        Bot                       bot{get_tiles(), 1, 0, settings};
        Player_view               view;
        std::vector<Game_command> products;
        for (int i = 0; i < 100; ++i) {
            make_player_view(get_tiles(), state, 0, events, view);
            bot.on_view(view);
            const Game_command command = bot.next_command(view);
            if (!std::holds_alternative<Set_production_command>(command)) {
                break;
            }
            EXPECT_EQ(execute(get_tiles(), state, 0, command, events), Command_result::ok);
            bot.on_result(Command_result::ok);
            products.push_back(command);
        }
        if (settings.demands == Demand_policy::by_plan) {
            EXPECT_TRUE(bot.get_production_demands().get_assignments().empty());
        }
        state = start;
        return products;
    };
    const std::vector<Game_command> planned = first_products(Bot_settings{.fields = Field_policy::never});
    EXPECT_EQ(planned.size(), 2u);
    Bot_settings per_city = make_settings_without_production_plan();
    per_city.fields = Field_policy::never;
    EXPECT_EQ(planned, first_products(per_city));
}

} // namespace power_deluxe::test

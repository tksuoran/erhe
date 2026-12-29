#include "game_fixture.hpp"

#include "player_view.hpp"
#include "rule_helpers.hpp"

namespace power_deluxe::test {

namespace {

constexpr unit_t transport_type = 21;

}

// Rule R18
class Disband : public Game_fixture
{
protected:
    [[nodiscard]] auto disband(const unit_id_t unit) -> Command_result { return send(0, Disband_command{.unit = unit}); }

    [[nodiscard]] auto see(const int player) -> const Player_view&
    {
        make_player_view(get_tiles(), state, player, events, view);
        return view;
    }

    Player_view view;
};

TEST_F(Disband, is_refused_for_cities_and_the_units_of_others)
{
    EXPECT_EQ(disband(cities[0]),   Command_result::city_can_not_be_disbanded);
    EXPECT_EQ(disband(infantry[1]), Command_result::not_own_unit);
    EXPECT_EQ(disband(999),         Command_result::no_such_unit);
    EXPECT_EQ(send(1, Disband_command{.unit = infantry[1]}), Command_result::not_current_player);
}

TEST_F(Disband, removes_the_unit_with_its_cargo)
{
    const Tile_coordinate hex{10, 10};
    const unit_id_t       transport = add(0, transport_type,     hex);
    const unit_id_t       cargo     = add(0, infantry_unit_type, hex);
    load(transport, cargo);
    EXPECT_EQ(disband(transport), Command_result::ok);
    EXPECT_EQ(state.find_unit(transport), nullptr);
    EXPECT_EQ(state.find_unit(cargo),     nullptr);
    EXPECT_EQ(events.size(), 2u);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, transport).cause, Event_cause::disbanded);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, cargo).cause,     Event_cause::carrier_destroyed);
    EXPECT_EQ(see(0).events.size(), 2u);
    EXPECT_TRUE(see(1).events.empty()); // nobody saw it
}

TEST_F(Disband, of_a_carried_unit_frees_its_space)
{
    const Tile_coordinate hex{10, 10};
    const unit_id_t       transport = add(0, transport_type,     hex);
    const unit_id_t       cargo     = add(0, infantry_unit_type, hex);
    load(transport, cargo);
    ASSERT_GT(state.find_unit(transport)->cargo_used, 0);
    EXPECT_EQ(disband(cargo), Command_result::ok);
    EXPECT_EQ(state.find_unit(transport)->cargo_used, 0);
}

TEST_F(Disband, is_told_to_an_enemy_that_sees_the_unit_and_not_to_one_from_which_it_hides)
{
    for (const Unit_mode mode : {Unit_mode::normal, Unit_mode::low}) {
        const unit_id_t unit    = add(0, infantry_unit_type, {10, 10});
        const unit_id_t watcher = add(1, infantry_unit_type, {10, 12});
        state.find_unit(unit)->mode = mode;
        EXPECT_EQ(disband(unit), Command_result::ok);
        EXPECT_EQ(see(1).events.size(), (mode == Unit_mode::normal) ? 1u : 0u);
        state.remove_unit(watcher);
    }
}

TEST_F(Disband, of_the_last_defender_lets_a_city_without_hit_points_fall)
{
    state.find_unit(cities[0])->hit_points = 0;
    static_cast<void>(add(0, infantry_unit_type, {10, 10}));
    EXPECT_EQ(disband(infantry[0]), Command_result::ok);
    EXPECT_EQ(state.find_unit(cities[0]), nullptr);
    EXPECT_EQ(find_event(Event_type::unit_destroyed, cities[0]).cause, Event_cause::city_undefended);
}

TEST_F(Disband, of_the_last_unit_ends_the_game_for_the_player)
{
    state.remove_unit(cities[0]);
    EXPECT_EQ(disband(infantry[0]), Command_result::ok);
    EXPECT_TRUE(state.players[0].eliminated);
    EXPECT_EQ(state.winner, 1);
}

} // namespace power_deluxe::test

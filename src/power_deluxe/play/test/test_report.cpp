#include "game_fixture.hpp"

#include "player_view.hpp"
#include "report.hpp"

#include <string>

namespace power_deluxe::test {

class Report_test : public Game_fixture
{
protected:
    void SetUp() override
    {
        Game_fixture::SetUp();
        state.players[0].name = "Ann";
        state.players[1].name = "Bob";
        state.find_unit(cities[0])->name = "Rome";
        make_player_view(get_tiles(), state, 0, {}, view);
    }

    [[nodiscard]] auto get_text(const Known_event& event) const -> std::string
    {
        return make_report(get_tiles(), view, event).text;
    }

    Player_view view;
};

TEST_F(Report_test, attacks)
{
    Known_event event{.type = Event_type::attack, .player = 0, .other_player = 1, .unit = 5, .unit_type = 7, .location = Tile_coordinate{1, 2}, .other_location = Tile_coordinate{1, 3}};
    EXPECT_EQ(get_text(event), "Your Panzer at (1, 2) attacked Bob at (1, 3).");
    event.player         = 1;
    event.other_player   = 0;
    event.other_location = get_city_location(0);
    EXPECT_EQ(get_text(event), "Bob's Panzer at (1, 2) attacked you in Rome.");
    const Report report = make_report(get_tiles(), view, event);
    EXPECT_EQ(report.tone,     Report_tone::bad);
    EXPECT_EQ(report.location, get_city_location(0));
    event.unit      = no_unit_id;
    event.unit_type = Unit_none;
    event.location.reset();
    EXPECT_EQ(get_text(event), "An unseen unit of Bob attacked you in Rome.");
}

TEST_F(Report_test, a_unit_that_its_owner_disbanded)
{
    Known_event event{.type = Event_type::unit_destroyed, .cause = Event_cause::disbanded, .player = 0, .unit = 5, .unit_type = 7, .location = Tile_coordinate{1, 2}};
    EXPECT_EQ(get_text(event), "Your Panzer at (1, 2) was disbanded.");
    EXPECT_EQ(make_report(get_tiles(), view, event).tone, Report_tone::neutral);
    event.player = 1;
    EXPECT_EQ(get_text(event), "Bob's Panzer at (1, 2) was disbanded.");
    EXPECT_EQ(make_report(get_tiles(), view, event).tone, Report_tone::good);
}

TEST_F(Report_test, what_became_of_a_building)
{
    Known_event event{.type = Event_type::building_finished, .player = 0, .unit = 5, .unit_type = 5, .location = Tile_coordinate{1, 2}, .amount = static_cast<int>(Building::bridge)};
    EXPECT_EQ(get_text(event), "Your Engineers at (1, 2) has built a bridge.");
    EXPECT_EQ(make_report(get_tiles(), view, event).tone, Report_tone::good);
    event.type  = Event_type::building_ended;
    event.cause = Event_cause::no_bridge_end;
    EXPECT_EQ(get_text(event), "Your Engineers at (1, 2) no longer builds a bridge: no road, city, fortress or bridge is next to the hex any more.");
    EXPECT_EQ(make_report(get_tiles(), view, event).tone, Report_tone::bad);
    event.cause  = Event_cause::new_order;
    event.amount = 77;
    EXPECT_EQ(get_text(event), "Your Engineers at (1, 2) no longer builds something: it got another order.");
}

TEST_F(Report_test, ranged_attacks)
{
    Known_event event{
        .type = Event_type::ranged_attack, .player = 0, .other_player = 1, .unit = 5, .unit_type = 25,
        .location = Tile_coordinate{1, 2}, .other_location = Tile_coordinate{1, 6}
    };
    EXPECT_EQ(get_text(event), "Your Artillery at (1, 2) fired at Bob at (1, 6).");
    event.player         = 1;
    event.other_player   = 0;
    event.other_location = get_city_location(0);
    EXPECT_EQ(get_text(event), "Bob's Artillery at (1, 2) fired at you in Rome.");
    event.player    = no_player;
    event.unit      = no_unit_id;
    event.unit_type = Unit_none;
    event.location.reset();
    EXPECT_EQ(get_text(event), "An unseen unit fired at you in Rome.");
    EXPECT_EQ(make_report(get_tiles(), view, event).tone,     Report_tone::bad);
    EXPECT_EQ(make_report(get_tiles(), view, event).location, get_city_location(0));

    // A third player who sees only the unit that fires
    event = Known_event{.type = Event_type::ranged_attack, .player = 1, .unit = 5, .unit_type = 25, .location = Tile_coordinate{1, 2}};
    EXPECT_EQ(get_text(event), "Bob's Artillery at (1, 2) fired at something that you do not see.");

    // At terrain (rule R21)
    event = Known_event{
        .type = Event_type::ranged_attack, .player = 0, .unit = 5, .unit_type = 25, .location = Tile_coordinate{1, 2}, .other_location = Tile_coordinate{1, 6}
    };
    EXPECT_EQ(get_text(event), "Your Artillery at (1, 2) fired at the terrain at (1, 6).");
    event = Known_event{.type = Event_type::terrain_damaged, .player = 0, .location = Tile_coordinate{1, 6}, .amount = 22};
    EXPECT_EQ(get_text(event), "The terrain at (1, 6) was damaged by your shot and is a broken road now.");
    event.player = 1;
    EXPECT_EQ(get_text(event), "The terrain at (1, 6) was damaged by a shot of Bob and is a broken road now.");
    event.player = no_player;
    event.amount = 41;
    EXPECT_EQ(get_text(event), "The terrain at (1, 6) was damaged by a shot from out of sight and is a forest now.");

    event = Known_event{
        .type = Event_type::unit_damaged, .cause = Event_cause::ranged_attack, .player = 0, .unit = 5, .unit_type = 2, .location = Tile_coordinate{1, 2}, .amount = 2
    };
    EXPECT_EQ(get_text(event), "Your Infantry at (1, 2) lost 2 hit points to a ranged attack.");
    event.other_player = 1;
    EXPECT_EQ(get_text(event), "Your Infantry at (1, 2) lost 2 hit points to a ranged attack by Bob.");
    event.type         = Event_type::unit_destroyed;
    EXPECT_EQ(get_text(event), "Your Infantry at (1, 2) was destroyed by a ranged attack by Bob.");
    event.other_player = no_player;
    EXPECT_EQ(get_text(event), "Your Infantry at (1, 2) was destroyed by a ranged attack.");
}

TEST_F(Report_test, damage_and_losses)
{
    Known_event event{.type = Event_type::unit_damaged, .cause = Event_cause::terrain, .player = 0, .unit = 5, .unit_type = 2, .location = Tile_coordinate{1, 2}, .amount = 1};
    EXPECT_EQ(get_text(event), "Your Infantry at (1, 2) lost 1 hit point to the terrain.");
    event.cause        = Event_cause::combat;
    event.other_player = 1;
    event.amount       = 3;
    EXPECT_EQ(get_text(event), "Your Infantry at (1, 2) lost 3 hit points in combat with Bob.");
    event.type         = Event_type::unit_destroyed;
    event.player       = 1;
    event.other_player = 0;
    EXPECT_EQ(get_text(event), "Bob's Infantry at (1, 2) was destroyed in combat with you.");
    EXPECT_EQ(make_report(get_tiles(), view, event).tone, Report_tone::good);
    event.unit_type    = 32;
    event.cause        = Event_cause::city_undefended;
    event.other_player = no_player;
    EXPECT_EQ(get_text(event), "Bob's city at (1, 2) fell when its last defender left.");
    event.cause        = Event_cause::resigned;
    EXPECT_EQ(get_text(event), "Bob's city at (1, 2) was given up.");
}

TEST_F(Report_test, cities_and_the_end)
{
    EXPECT_EQ(
        get_text(Known_event{.type = Event_type::production_finished, .player = 0, .unit = 5, .unit_type = 1, .location = get_city_location(0)}),
        "Your Settler in Rome is ready."
    );
    EXPECT_EQ(
        get_text(Known_event{.type = Event_type::city_captured, .player = 0, .unit = cities[0], .unit_type = 32, .location = get_city_location(0)}),
        "You captured the city Rome."
    );
    EXPECT_EQ(
        get_text(Known_event{.type = Event_type::city_captured, .player = 1, .unit = 5, .unit_type = 32, .location = Tile_coordinate{1, 2}}),
        "Bob captured the city at (1, 2)."
    );
    EXPECT_EQ(get_text(Known_event{.type = Event_type::player_eliminated, .player = 0}), "You are out of the game.");
    EXPECT_EQ(get_text(Known_event{.type = Event_type::player_eliminated, .player = 1}), "Bob is out of the game.");
    EXPECT_EQ(get_text(Known_event{.type = Event_type::game_won,          .player = 1}), "Bob has won the game as the last player left!");
    view.player_counts = {Player_count{.cities = 1, .units = 12}, Player_count{.cities = 3, .units = 1}};
    const Known_event by_limit{.type = Event_type::game_won, .cause = Event_cause::turn_limit, .player = 0};
    EXPECT_EQ(get_text(by_limit), "You have won the game by the turn limit! Ann 1 city 12 units, Bob 3 cities 1 unit");
    EXPECT_EQ(make_report(get_tiles(), view, by_limit, Report_wording::ids).text, "You have won the game by the turn limit! P1 1 city 12 units, P2 3 cities 1 unit");
}

TEST_F(Report_test, a_city_without_a_name_is_told_by_its_place)
{
    state.find_unit(cities[0])->name.clear();
    make_player_view(get_tiles(), state, 0, {}, view);
    EXPECT_EQ(
        get_text(Known_event{.type = Event_type::production_finished, .player = 0, .unit = 5, .unit_type = 1, .location = get_city_location(0)}),
        "Your Settler at (0, 4) is ready."
    );
}

TEST(Report_log, groups_by_player_turn_with_the_newest_first)
{
    Report_log log;
    log.add(Report{.turn = 1, .player = 0, .text = "a"});
    log.add(Report{.turn = 1, .player = 0, .text = "b"});
    log.add(Report{.turn = 1, .player = 1, .is_new = true, .text = "c"});
    ASSERT_EQ(log.get_player_turns().size(), 2u);
    EXPECT_EQ(log.get_player_turns()[0].player, 1);
    EXPECT_EQ(log.get_player_turns()[0].begin,  2u);
    EXPECT_EQ(log.get_player_turns()[1].begin,  0u);
    EXPECT_EQ(log.get_player_turns()[1].end,    2u);
    EXPECT_EQ(log.get_new_count(), 1);
    log.mark_all_read();
    EXPECT_EQ(log.get_new_count(), 0);

    for (int i = 0; i < 2000; ++i) {
        log.add(Report{.turn = 2 + i});
    }
    EXPECT_LE(log.get_reports().size(), 600u);
    EXPECT_EQ(log.get_reports().back().turn, 2001);
    EXPECT_EQ(log.get_player_turns().front().end,  log.get_reports().size());
}

} // namespace power_deluxe::test

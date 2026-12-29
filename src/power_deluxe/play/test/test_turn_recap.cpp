#include "player_view.hpp"
#include "report.hpp"
#include "turn_recap.hpp"
#include "turn_recording.hpp"
#include "view_step.hpp"

#include "game_fixture.hpp"

#include <gtest/gtest.h>

#include <memory>
#include <string>
#include <vector>

namespace power_deluxe::test {

// Player 0 looks at an enemy unit that walks along a row, and fires at the third and last hex
class Turn_recap_test : public testing::Test
{
protected:
    void SetUp() override
    {
        const std::vector<std::string> names{"Ann", "Bob"};
        view = make_empty_view(0, 8, 8, Public_parameters{}, names);
        view.visible.assign(view.visible.size(), true);
        view.enemy_units.push_back(Enemy_unit{.id = 5, .player = 1, .type = 1, .location = {1, 1}});
        recording.set_start(view);
        recording.begin();
        view.current_player = 1;
        add({});
        view.enemy_units.front().location = {2, 1};
        add({});
        view.enemy_units.front().location = {3, 1};
        add({});
        add({Report{.text = "fires", .location = Tile_coordinate{6, 6}}});
        recap.set_step_handler([this](const View_step& step, const Step_kind kind) -> void {
            kinds .push_back(kind);
            places.push_back(step.units.front().location);
        });
        recap.set_place_handler([this](const Tile_coordinate location) -> Scroll_result {
            shown_places.push_back(location);
            return scroll_result;
        });
    }

    void add(const std::vector<Report>& reports)
    {
        View_step step;
        make_view_step(view, step);
        recording.add(view, step, reports);
    }

    void open()
    {
        recap.open(std::make_shared<const Tiles>(get_tiles()), recording);
        recap.start();
        kinds .clear();
        places.clear();
    }

    Player_view                  view;
    Turn_recording               recording;
    Turn_recap                   recap;
    Scroll_result                scroll_result{Scroll_result::was_in_view};
    std::vector<Step_kind>       kinds;
    std::vector<Tile_coordinate> places;
    std::vector<Tile_coordinate> shown_places;
};

TEST_F(Turn_recap_test, only_what_the_player_saw_makes_a_step)
{
    ASSERT_EQ(recording.get_end(), 3); // the first view of the others showed nothing new
    EXPECT_FALSE(recording.get_location(0).has_value());
    EXPECT_EQ(recording.get_location(1), (Tile_coordinate{2, 1}));
    EXPECT_EQ(recording.get_location(3), (Tile_coordinate{6, 6}));
    EXPECT_FALSE(recording.has_report(2));
    ASSERT_EQ(recording.get_reports().size(), 1);
    EXPECT_EQ(recording.get_reports().front().position, 3);
    Player_view last;
    recording.get_view(3, last);
    EXPECT_TRUE(last == view) << "with its terrain";

    view.enemy_units.clear();
    add({});
    EXPECT_EQ(recording.get_location(4), (Tile_coordinate{3, 1})) << "where it went out of sight";
    recording.begin();
    EXPECT_EQ(recording.get_end(), 0);
}

TEST_F(Turn_recap_test, steps_and_jumps)
{
    open();
    EXPECT_EQ(recap.get_position(), 3);
    EXPECT_EQ(recap.get_reports().get_reports().size(), 1);
    recap.step(Search_direction::next);
    EXPECT_TRUE(kinds.empty()) << "nothing follows";
    recap.step(Search_direction::previous);
    recap.go_to(0);
    recap.step(Search_direction::previous);
    recap.step(Search_direction::next);
    EXPECT_EQ(recap.get_position(), 1);
    EXPECT_EQ(recap.get_view()->enemy_units.front().location, (Tile_coordinate{2, 1}));
    EXPECT_EQ(kinds.front(), Step_kind::jump);
    EXPECT_EQ(kinds.back(),  Step_kind::next);
    recap.go_to_report(recap.get_reports().get_reports().front());
    EXPECT_EQ(recap.get_position(), 3);
    recap.close();
    EXPECT_EQ(recap.get_view(), nullptr);
}

TEST_F(Turn_recap_test, playing_shows_each_step_to_its_end)
{
    open();
    recap.play(); // from the start
    EXPECT_EQ(recap.get_position(), 0);
    static_cast<void>(recap.update(10.0, Map_motion::none));
    EXPECT_EQ(recap.get_position(), 1);
    static_cast<void>(recap.update(20.0, Map_motion::running));
    EXPECT_EQ(recap.get_position(), 1) << "the unit still slides";
    static_cast<void>(recap.update(20.1, Map_motion::none));
    EXPECT_EQ(recap.get_position(), 2);

    scroll_result = Scroll_result::scrolled;
    static_cast<void>(recap.update(20.2, Map_motion::none));
    EXPECT_EQ(shown_places.back(), (Tile_coordinate{6, 6}));
    EXPECT_EQ(recap.get_position(), 2) << "the player gets time to see the place";
    static_cast<void>(recap.update(20.3, Map_motion::none));
    EXPECT_EQ(recap.get_position(), 2);
    static_cast<void>(recap.update(20.9, Map_motion::none));
    EXPECT_EQ(recap.get_position(), 3);
    EXPECT_EQ(recap.update(22.0, Map_motion::none), Recap_state::shown) << "and to read the report";
    EXPECT_EQ(recap.update(22.2, Map_motion::none), Recap_state::played_to_end);
    EXPECT_FALSE(recap.is_playing());
}

TEST_F(Turn_recap_test, a_hold_stays_where_it_is_while_the_others_play)
{
    Report_log log;
    log.add(Report{.text = "before"});
    recap.hold(std::make_shared<const Tiles>(get_tiles()), view, log);
    recap.start();
    EXPECT_TRUE(recap.is_open());
    EXPECT_TRUE(recap.is_holding());
    view.enemy_units.front().location = {4, 1};
    add({Report{.text = "comes"}});
    recap.play();
    recap.go_to(0);
    recap.step(Search_direction::next);
    static_cast<void>(recap.update(10.0, Map_motion::none));
    EXPECT_FALSE(recap.is_playing());
    EXPECT_EQ(recap.get_position(), 0);
    EXPECT_EQ(recap.get_view()->enemy_units.front().location, (Tile_coordinate{3, 1}));
    ASSERT_EQ(recap.get_reports().get_reports().size(), 1);
    EXPECT_EQ(recap.get_reports().get_reports().front().text, "before");

    open(); // the turn of the player: all of it can be looked at
    EXPECT_FALSE(recap.is_holding());
    EXPECT_EQ(recap.get_end(), 4);
    EXPECT_EQ(recap.get_reports().get_reports().size(), 2);
}

} // namespace power_deluxe::test

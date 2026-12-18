#include "game_fixture.hpp"
#include "random_game.hpp"

#include "full_view.hpp"
#include "game_recording.hpp"
#include "replay_control.hpp"

#include <algorithm>
#include <memory>
#include <string>
#include <vector>

namespace hextiles::test {

// A game of two that goes on when the test says so, and a replay that follows it
class Replay_control_test : public testing::Test
{
protected:
    void SetUp() override
    {
        const std::vector<std::string>     names{"Ann", "Bob"};
        const std::vector<Recorded_player> players{{.name = "Ann", .kind = Seat_kind::bot}, {.name = "Bob", .kind = Seat_kind::bot}};
        const Map                          map        = make_random_game_map(Start::with_city);
        const Game_parameters              parameters = make_random_game_parameters(1, Start::with_city);
        recording->header = make_recording_header(get_tiles(), map, parameters, players);
        ASSERT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
        states.push_back(state);
        control.set_change_handler([this](const Control_change change) -> void { changes.push_back(change); });
    }

    void add(const int player, const Game_command& command)
    {
        ASSERT_EQ(execute_and_record(get_tiles(), state, player, Command_issuer::player, command, *recording, events), Command_result::ok);
        states.push_back(state);
    }

    void grow(const std::size_t count)
    {
        const std::size_t end = recording->commands.size() + count;
        for (int attempt = 0; (attempt < 20000) && (recording->commands.size() < end) && (state.winner == no_player); ++attempt) {
            const std::size_t before = recording->commands.size();
            static_cast<void>(
                execute_and_record(
                    get_tiles(), state, state.current_player, Command_issuer::player,
                    make_random_command(state, Start::with_city, random), *recording, events
                )
            );
            if (recording->commands.size() > before) {
                states.push_back(state);
            }
        }
        ASSERT_EQ(recording->commands.size(), end);
    }

    void end_rounds(const int count)
    {
        for (int i = 0; i < count; ++i) {
            add(state.current_player, End_round_command{});
        }
    }

    // The view is the one of the position
    void expect_view(const std::size_t position, const int player)
    {
        ASSERT_EQ(control.get_position(), position);
        Player_view expected;
        const std::vector<Game_event> no_events;
        const std::vector<Game_event>& last_events = (position > 0) ? recording->commands[position - 1].events : no_events;
        if (player == no_player) {
            make_full_view(states[position], last_events, expected);
        } else {
            make_player_view(get_tiles(), states[position], player, last_events, expected);
        }
        ASSERT_NE(control.get_view(), nullptr);
        EXPECT_TRUE(*control.get_view() == expected) << "position " << position << " player " << player;
    }

    [[nodiscard]] auto get_texts() const -> std::vector<std::string>
    {
        std::vector<std::string> texts;
        for (const Report& report : control.get_reports().get_reports()) {
            texts.push_back(report.text);
        }
        return texts;
    }

    std::shared_ptr<Game_recording> recording{std::make_shared<Game_recording>()};
    Game_state                      state;
    std::vector<Game_state>         states; // of every position
    std::vector<Game_event>         events;
    Random                          random{77};
    Replay_control                  control{get_tiles()};
    std::vector<Control_change>     changes;
};

TEST_F(Replay_control_test, a_growing_recording_is_followed_with_the_pace_of_the_given_time)
{
    control.open(recording);
    EXPECT_TRUE(control.is_open());
    EXPECT_EQ(changes, std::vector<Control_change>{Control_change::view});
    expect_view(0, no_player);
    control.play();
    control.update(100.0);
    ASSERT_NO_FATAL_FAILURE(grow(40));
    EXPECT_EQ(control.get_end(), 40u);

    EXPECT_EQ(control.get_speed(), Replay_speed::commands_4);
    control.update(100.125);
    EXPECT_EQ(control.get_position(), 0u);
    control.update(100.25);
    expect_view(1, no_player);
    control.update(101.25);
    expect_view(5, no_player);
    changes.clear();
    control.update(101.375);
    EXPECT_TRUE(changes.empty()) << "nothing is due";
    control.set_speed(Replay_speed::commands_16);
    control.update(101.875);
    expect_view(13, no_player);
    EXPECT_EQ(changes, std::vector<Control_change>{Control_change::view}) << "one update for all commands of a frame";
    control.set_speed(Replay_speed::commands_1);
    control.update(103.875);
    expect_view(15, no_player);
    control.set_speed(Replay_speed::commands_64);
    control.update(104.0);
    expect_view(23, no_player);
    control.update(200.0);
    expect_view(40, no_player);

    // At the end it waits, and the time there brings no burst
    EXPECT_TRUE(control.is_playing());
    EXPECT_FALSE(control.is_finished());
    control.set_speed(Replay_speed::commands_4);
    control.update(300.0);
    ASSERT_NO_FATAL_FAILURE(grow(20));
    control.update(300.25);
    EXPECT_EQ(control.get_position(), 42u);
    control.set_speed(Replay_speed::unlimited);
    control.update(300.25);
    expect_view(60, no_player);
}

TEST_F(Replay_control_test, pause_and_live)
{
    ASSERT_NO_FATAL_FAILURE(grow(30));
    control.open(recording);
    control.update(1.0);
    control.update(9.0);
    EXPECT_EQ(control.get_position(), 0u) << "it opens paused";
    control.play();
    control.update(10.0);
    control.update(11.0);
    EXPECT_EQ(control.get_position(), 4u);
    control.pause();
    control.update(20.0);
    EXPECT_EQ(control.get_position(), 4u);
    control.play();
    control.update(30.0);
    EXPECT_EQ(control.get_position(), 4u) << "the time of the pause does not count";
    control.go_live();
    expect_view(30, no_player);
    EXPECT_TRUE(control.is_playing());

    // The last player left ends the playback
    ASSERT_NO_FATAL_FAILURE(add(0, Resign_command{}));
    control.update(30.5);
    control.update(31.0);
    expect_view(31, no_player);
    EXPECT_TRUE(control.is_finished());
    EXPECT_FALSE(control.is_playing());
    control.play();
    EXPECT_FALSE(control.is_playing());

    control.close();
    EXPECT_FALSE(control.is_open());
    EXPECT_EQ(control.get_view(), nullptr);
    EXPECT_TRUE(control.get_reports().get_reports().empty());
    control.update(40.0);
    control.step(Replay_unit::turn, Search_direction::next);
    EXPECT_EQ(control.get_position(), 0u);
}

TEST_F(Replay_control_test, steps_by_command_round_and_turn)
{
    ASSERT_NO_FATAL_FAILURE(grow(300));
    control.open(recording);
    const auto get_moment = [this](const std::size_t position, const Replay_unit unit) -> std::vector<int> {
        const Game_state& at = states[position];
        return (unit == Replay_unit::turn) ? std::vector<int>{at.turn} : std::vector<int>{at.turn, at.round, at.current_player};
    };
    for (const Replay_unit unit : {Replay_unit::round, Replay_unit::turn}) {
        std::vector<std::size_t> starts{0};
        for (std::size_t position = 1; position < states.size(); ++position) {
            if (get_moment(position, unit) != get_moment(position - 1, unit)) {
                starts.push_back(position);
            }
        }
        ASSERT_GT(starts.size(), 4u);
        control.go_to(0);
        for (std::size_t i = 1; i < starts.size(); ++i) {
            control.step(unit, Search_direction::next);
            ASSERT_NO_FATAL_FAILURE(expect_view(starts[i], no_player));
        }
        control.step(unit, Search_direction::next);
        EXPECT_EQ(control.get_position(), 300u) << "the end of the recording";
        for (std::size_t i = starts.size(); i > 0; --i) {
            if (control.get_position() != starts[i - 1]) {
                control.step(unit, Search_direction::previous);
            }
            ASSERT_NO_FATAL_FAILURE(expect_view(starts[i - 1], no_player));
            if (i > 1) {
                control.step(unit, Search_direction::previous);
            }
        }
        control.step(unit, Search_direction::previous);
        EXPECT_EQ(control.get_position(), 0u);

        // From the middle: first to the beginning of the same one
        control.go_to(starts[2] - 1);
        control.step(unit, Search_direction::previous);
        EXPECT_EQ(control.get_position(), (starts[1] < (starts[2] - 1)) ? starts[1] : starts[0]);
    }
    control.go_to(10);
    control.play();
    control.step(Replay_unit::command, Search_direction::next);
    expect_view(11, no_player);
    EXPECT_FALSE(control.is_playing()) << "a step pauses";
    control.step(Replay_unit::command, Search_direction::previous);
    control.step(Replay_unit::command, Search_direction::previous);
    expect_view(9, no_player);
    control.go_to(1000);
    EXPECT_EQ(control.get_position(), 300u);
    control.step(Replay_unit::command, Search_direction::next);
    EXPECT_EQ(control.get_position(), 300u);
}

TEST_F(Replay_control_test, the_view_and_the_reports_follow_the_chosen_player_and_the_position)
{
    ASSERT_NO_FATAL_FAILURE(grow(280));
    control.open(recording);
    control.go_to(280);
    const std::vector<std::string> all_reports = get_texts();
    ASSERT_FALSE(all_reports.empty());
    for (const std::string& text : all_reports) {
        EXPECT_EQ(text.find("You"), std::string::npos) << text;
    }
    for (const Report& report : control.get_reports().get_reports()) {
        EXPECT_EQ(report.tone, Report_tone::neutral);
    }
    control.set_view_player(1);
    expect_view(280, 1);
    const std::vector<std::string> reports_of_bob = get_texts();
    EXPECT_NE(reports_of_bob, all_reports);
    EXPECT_LE(reports_of_bob.size(), all_reports.size());
    control.set_view_player(7);
    EXPECT_EQ(control.get_view_player(), 1);

    // Back and forth gives the same as from the beginning
    control.go_to(150);
    expect_view(150, 1);
    const std::vector<std::string> earlier = get_texts();
    EXPECT_LE(earlier.size(), reports_of_bob.size());
    EXPECT_TRUE(std::equal(earlier.begin(), earlier.end(), reports_of_bob.begin()));
    control.go_to(280);
    EXPECT_EQ(get_texts(), reports_of_bob);
    control.set_view_player(no_player);
    expect_view(280, no_player);
    EXPECT_EQ(get_texts(), all_reports);
}

TEST_F(Replay_control_test, the_selection_shows_units_of_everyone_and_follows_them)
{
    ASSERT_NO_FATAL_FAILURE(end_rounds(1));
    control.open(recording);
    changes.clear();
    for (const int player : {0, 1}) {
        const std::vector<Unit>::const_iterator settler = std::find_if(
            states[0].units.begin(),
            states[0].units.end(),
            [player](const Unit& unit) -> bool { return (unit.player == player) && (unit.type == Unit_settler); }
        );
        ASSERT_NE(settler, states[0].units.end());
        control.select_hex(settler->location);
        ASSERT_NE(control.get_selected_unit(), nullptr);
        EXPECT_TRUE(is_city(get_tiles(), *control.get_selected_unit()));
        control.select_hex(settler->location);
        ASSERT_NE(control.get_selected_unit(), nullptr);
        EXPECT_EQ(control.get_selected_unit()->id, settler->id);
        EXPECT_TRUE(control.get_neighbors().empty()) << "nothing can be commanded";
    }
    EXPECT_EQ(changes, std::vector<Control_change>(4, Control_change::selection));

    // The other player does not have the selected unit; its hex stays
    const std::optional<Tile_coordinate> hex = control.get_selected_hex();
    control.set_view_player(0);
    EXPECT_EQ(control.get_selected_unit(), nullptr);
    EXPECT_EQ(control.get_selected_hex(), hex);
}

TEST_F(Replay_control_test, a_recording_that_does_not_fit_has_no_game)
{
    ++recording->header.rules_version;
    control.open(recording);
    EXPECT_FALSE(control.is_open());
    EXPECT_EQ(control.get_view(), nullptr);
    EXPECT_FALSE(control.get_error().empty());
    EXPECT_TRUE(changes.empty());
    control.play();
    control.update(1.0);
    EXPECT_FALSE(control.is_playing());
    control.set_view_player(0);
    control.go_live();
    EXPECT_EQ(control.get_position(), 0u);
}

} // namespace hextiles::test

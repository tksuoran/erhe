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
        control.on_recording_grew();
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
        control.on_recording_grew();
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
            make_full_view(get_tiles(), states[position], last_events, expected);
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
    Replay_control                  control;
    std::vector<Control_change>     changes;
};

TEST_F(Replay_control_test, a_growing_recording_is_followed_with_the_pace_of_the_given_time)
{
    control.open(get_shared_tiles(), recording);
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
    control.open(get_shared_tiles(), recording);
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
    control.open(get_shared_tiles(), recording);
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
    control.open(get_shared_tiles(), recording);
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
    control.open(get_shared_tiles(), recording);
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
    control.open(get_shared_tiles(), recording);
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

// The commands that have an event of the type: the positions after them
[[nodiscard]] auto find_event_positions(const Game_recording& recording, const Event_type type, const std::size_t limit) -> std::vector<std::size_t>
{
    std::vector<std::size_t> positions;
    for (std::size_t i = 0; i < std::min(limit, recording.commands.size()); ++i) {
        const std::vector<Game_event>& events = recording.commands[i].events;
        if (std::any_of(events.begin(), events.end(), [type](const Game_event& event) -> bool { return event.type == type; })) {
            positions.push_back(i + 1);
        }
    }
    return positions;
}

TEST_F(Replay_control_test, the_timeline_of_a_file_is_whole_at_once_and_that_of_a_live_game_follows_the_recording)
{
    ASSERT_NO_FATAL_FAILURE(grow(1000));
    control.open(get_shared_tiles(), recording, Replay_source::file);
    EXPECT_EQ(control.get_source(), Replay_source::file);
    EXPECT_EQ(control.get_index_end(), 1000u);
    EXPECT_EQ(control.get_timeline().get_count(), 1000u);
    EXPECT_EQ(control.get_position(), 0u);
    ASSERT_NE(control.get_index_entry(999), nullptr);
    EXPECT_EQ(control.get_index_entry(1000), nullptr);
    EXPECT_EQ(control.get_index_entry(0)->turn, 1);

    Replay_control live;
    live.open(get_shared_tiles(), recording);
    EXPECT_EQ(live.get_source(), Replay_source::live);
    EXPECT_LT(live.get_index_end(), 1000u) << "the part ahead is taken a few commands at a time";
    const std::size_t first_count = live.get_index_end();
    EXPECT_GT(first_count, 0u);
    live.update(1.0);
    EXPECT_GT(live.get_index_end(), first_count);
    for (int i = 0; (i < 10) && (live.get_index_end() < 1000u); ++i) {
        live.update(2.0 + i);
    }
    EXPECT_EQ(live.get_index_end(), 1000u);
    EXPECT_EQ(live.get_position(), 0u) << "the shown position stays";
    EXPECT_EQ(live.get_timeline().get_markers(Replay_marker::battle).size(), control.get_timeline().get_markers(Replay_marker::battle).size());

    // What the recording gets later is followed too
    ASSERT_NO_FATAL_FAILURE(grow(50));
    live.update(20.0);
    EXPECT_EQ(live.get_index_end(), 1000u) << "nobody told it, and it does not look by itself";
    live.on_recording_grew();
    live.update(21.0);
    EXPECT_EQ(live.get_index_end(), 1050u);
}

TEST_F(Replay_control_test, jumps_go_to_the_next_and_the_previous_battle_capture_and_elimination)
{
    ASSERT_NO_FATAL_FAILURE(grow(1500));
    control.open(get_shared_tiles(), recording, Replay_source::file);
    struct Kind
    {
        Replay_marker marker;
        Event_type    event;
    };
    const std::vector<Kind> kinds{
        {Replay_marker::battle,      Event_type::attack},
        {Replay_marker::capture,     Event_type::city_captured},
        {Replay_marker::elimination, Event_type::player_eliminated}
    };
    for (const Kind& kind : kinds) {
        std::vector<std::size_t> positions = find_event_positions(*recording, kind.event, recording->commands.size());
        if (kind.marker == Replay_marker::battle) {
            const std::vector<std::size_t> shots = find_event_positions(*recording, Event_type::ranged_attack, recording->commands.size());
            EXPECT_FALSE(shots.empty());
            positions.insert(positions.end(), shots.begin(), shots.end());
            std::sort(positions.begin(), positions.end());
        }
        EXPECT_EQ(control.get_timeline().get_markers(kind.marker).size(), positions.size()) << c_str(kind.marker);
        control.go_to(0);
        control.play();
        for (const std::size_t position : positions) {
            control.jump(kind.marker, Search_direction::next);
            ASSERT_EQ(control.get_position(), position) << c_str(kind.marker);
            EXPECT_FALSE(control.is_playing()) << "a jump pauses";
            ASSERT_NO_FATAL_FAILURE(expect_view(position, no_player));
        }
        control.jump(kind.marker, Search_direction::next);
        EXPECT_EQ(control.get_position(), positions.empty() ? 0u : positions.back()) << "no more of them ahead";
        for (std::size_t i = positions.size(); i > 1; --i) {
            control.jump(kind.marker, Search_direction::previous);
            ASSERT_EQ(control.get_position(), positions[i - 2]) << c_str(kind.marker);
        }
        control.jump(kind.marker, Search_direction::previous);
        EXPECT_EQ(control.get_position(), positions.empty() ? 0u : positions.front()) << "none before the first";
    }
    EXPECT_GT(control.get_timeline().get_markers(Replay_marker::battle).size(), 3u) << "the game has battles to jump between";

    // From between two of them
    const std::vector<std::size_t> battles = find_event_positions(*recording, Event_type::attack, recording->commands.size());
    ASSERT_GT(battles.size(), 4u);
    control.go_to(battles[2] + 1);
    control.jump(Replay_marker::battle, Search_direction::previous);
    EXPECT_EQ(control.get_position(), battles[2]);
    control.go_to(battles[2] - 1);
    control.jump(Replay_marker::battle, Search_direction::next);
    EXPECT_EQ(control.get_position(), battles[2]);
}

TEST_F(Replay_control_test, a_drag_moves_the_view_at_once_and_makes_the_reports_when_it_ends)
{
    ASSERT_NO_FATAL_FAILURE(grow(900));
    control.open(get_shared_tiles(), recording, Replay_source::file);
    control.go_to(450);
    const int builds_before = control.get_report_build_count();
    control.play();
    control.begin_scrub();
    EXPECT_TRUE(control.is_scrubbing());
    EXPECT_FALSE(control.is_playing());
    control.scrub_to(100);
    ASSERT_NO_FATAL_FAILURE(expect_view(100, no_player));
    EXPECT_TRUE(control.get_reports().get_reports().empty()) << "the reports of the old position are not shown for the new one";
    for (const std::size_t position : {640u, 20u, 899u, 300u, 301u, 5000u}) {
        control.scrub_to(position);
        ASSERT_NO_FATAL_FAILURE(expect_view(std::min<std::size_t>(position, 900), no_player));
    }
    control.scrub_to(300);
    EXPECT_EQ(control.get_report_build_count(), builds_before) << "none were made during the drag";
    EXPECT_TRUE(control.get_reports().get_reports().empty());
    control.end_scrub();
    EXPECT_FALSE(control.is_scrubbing());
    EXPECT_EQ(control.get_report_build_count(), builds_before + 1) << "once, at the end";
    ASSERT_NO_FATAL_FAILURE(expect_view(300, no_player));

    // The same reports as a jump to the position makes
    Replay_control jumped;
    jumped.open(get_shared_tiles(), recording, Replay_source::file);
    jumped.go_to(300);
    std::vector<std::string> jumped_texts;
    for (const Report& report : jumped.get_reports().get_reports()) {
        jumped_texts.push_back(report.text);
    }
    EXPECT_FALSE(jumped_texts.empty());
    EXPECT_EQ(get_texts(), jumped_texts);

    // A drag that ends where it began changes nothing, and a drag outside one does nothing
    control.begin_scrub();
    control.scrub_to(300);
    control.end_scrub();
    EXPECT_EQ(control.get_report_build_count(), builds_before + 1);
    control.scrub_to(10);
    EXPECT_EQ(control.get_position(), 300u);
    control.end_scrub();
}

// Rule R20
TEST_F(Replay_control_test, messages_appear_for_the_whole_map_and_for_those_who_had_them)
{
    ASSERT_NO_FATAL_FAILURE(grow(60));
    recording->messages.push_back(Recorded_message{.player = 1, .receiver = 0,         .position = 10, .text = "Peace? %s"});
    recording->messages.push_back(Recorded_message{.player = 0, .receiver = no_player, .position = 30, .text = "Hello"});
    recording->notes   .push_back(Recorded_note   {.player = 0, .position = 20, .text = "I do not trust Bob"});
    const auto get_texts = [this]() -> std::vector<std::string> {
        std::vector<std::string> texts;
        for (const Report& report : control.get_reports().get_reports()) {
            if (report.tone == Report_tone::note) {
                texts.push_back(report.text);
            }
        }
        return texts;
    };
    control.open(get_shared_tiles(), recording, Replay_source::file);
    EXPECT_TRUE(get_texts().empty());
    control.go_to(60);
    EXPECT_EQ(get_texts(), (std::vector<std::string>{"Bob to Ann: Peace? %s", "Ann wrote: I do not trust Bob", "Ann to all: Hello"}));
    control.set_view_player(1);
    EXPECT_EQ(get_texts(), (std::vector<std::string>{"Bob to Ann: Peace? %s", "Ann to all: Hello"}));
    recording->messages.front().receiver = no_player;
    recording->messages.back() = Recorded_message{.player = 0, .receiver = 1, .position = 30, .text = "Hello"};
    control.set_view_player(0);
    EXPECT_EQ(get_texts().size(), 2u);
}

TEST_F(Replay_control_test, notes_appear_in_the_reports_of_the_whole_map_in_step_with_the_position)
{
    ASSERT_NO_FATAL_FAILURE(grow(120));
    recording->notes.push_back(Recorded_note{.player = 1, .position = 0, .text = "Before the first command"});
    recording->notes.push_back(Recorded_note{.player = 0, .position = 40, .text = "Between two"});
    recording->notes.push_back(Recorded_note{.player = 1, .position = 40, .text = "Another at the same place"});
    recording->notes.push_back(Recorded_note{.player = 0, .position = 100, .text = "Late"});
    const auto count_notes = [this]() -> std::vector<std::string> {
        std::vector<std::string> texts;
        for (const Report& report : control.get_reports().get_reports()) {
            if (report.tone == Report_tone::note) {
                texts.push_back(report.text);
            }
        }
        return texts;
    };
    control.open(get_shared_tiles(), recording, Replay_source::file);
    EXPECT_EQ(count_notes(), std::vector<std::string>{"Bob wrote: Before the first command"});
    control.go_to(39);
    EXPECT_EQ(count_notes().size(), 1u);
    control.go_to(40);
    EXPECT_EQ(count_notes(), (std::vector<std::string>{"Bob wrote: Before the first command", "Ann wrote: Between two", "Bob wrote: Another at the same place"}));
    control.go_to(120);
    ASSERT_EQ(count_notes().size(), 4u);
    EXPECT_EQ(count_notes().back(), "Ann wrote: Late");
    control.go_to(60);
    EXPECT_EQ(count_notes().size(), 3u) << "going back takes the later ones away";
    const std::span<const Report> reports = control.get_reports().get_reports();
    const Report* first_note = nullptr;
    for (const Report& report : reports) {
        if ((report.tone == Report_tone::note) && !first_note) {
            first_note = &report;
        }
    }
    ASSERT_NE(first_note, nullptr);
    EXPECT_FALSE(first_note->location.has_value());

    // A player reads what happened to it, not what the others wrote
    control.set_view_player(0);
    EXPECT_TRUE(count_notes().empty());
    control.go_to(120);
    EXPECT_TRUE(count_notes().empty());
    control.set_view_player(no_player);
    EXPECT_EQ(count_notes().size(), 4u);

    // Playing walks over them as it goes, and a note that comes at the end appears without a command
    control.go_to(95);
    control.play();
    control.set_speed(Replay_speed::unlimited);
    control.update(1.0);
    control.update(2.0);
    EXPECT_EQ(control.get_position(), 120u);
    EXPECT_EQ(count_notes().back(), "Ann wrote: Late");
    const std::size_t before = count_notes().size();
    recording->notes.push_back(Recorded_note{.player = 1, .position = 120, .text = "Good game"});
    control.on_recording_grew();
    control.update(3.0);
    ASSERT_EQ(count_notes().size(), before + 1);
    EXPECT_EQ(count_notes().back(), "Bob wrote: Good game");
    control.update(4.0);
    EXPECT_EQ(count_notes().size(), before + 1) << "once";
}

TEST_F(Replay_control_test, a_click_on_a_report_moves_the_position_to_it)
{
    ASSERT_NO_FATAL_FAILURE(grow(600));
    recording->notes.push_back(Recorded_note{.player = 0, .position = 500, .text = "Here"});
    control.open(get_shared_tiles(), recording, Replay_source::file);
    control.go_to(600);
    ASSERT_FALSE(control.get_reports().get_reports().empty());
    for (const Report& report : control.get_reports().get_reports()) {
        EXPECT_TRUE(report.position.has_value());
    }
    const std::span<const Report> reports = control.get_reports().get_reports();
    const Report                  clicked = reports[reports.size() / 2];
    control.play();
    control.go_to_report(clicked);
    EXPECT_EQ(control.get_position(), clicked.position.value());
    EXPECT_FALSE(control.is_playing());
    ASSERT_NO_FATAL_FAILURE(expect_view(clicked.position.value(), no_player));
    bool has_report_of_the_position = false;
    for (const Report& report : control.get_reports().get_reports()) {
        has_report_of_the_position = has_report_of_the_position || (report.position == clicked.position);
        EXPECT_LE(report.position.value(), clicked.position.value());
    }
    EXPECT_TRUE(has_report_of_the_position);

    // A note too
    control.go_to(600);
    const std::span<const Report> later = control.get_reports().get_reports();
    const std::span<const Report>::iterator note = std::find_if(later.begin(), later.end(), [](const Report& report) -> bool { return report.tone == Report_tone::note; });
    ASSERT_NE(note, later.end());
    const Report note_report = *note;
    control.go_to_report(note_report);
    EXPECT_EQ(control.get_position(), 500u);

    // The reports of a game of a player have no position, and no source moves anywhere for one
    Report no_position;
    control.go_to_report(no_position);
    EXPECT_EQ(control.get_position(), 500u);
}

TEST_F(Replay_control_test, the_timeline_draws_from_columns_that_are_made_again_only_when_something_changed)
{
    ASSERT_NO_FATAL_FAILURE(grow(1200));
    control.open(get_shared_tiles(), recording, Replay_source::file);
    Replay_timeline& timeline = control.get_timeline();
    EXPECT_EQ(timeline.get_build_count(), 0);
    const std::span<const Timeline_column> columns = timeline.get_columns(300, control.get_end());
    ASSERT_EQ(columns.size(), 300u);
    EXPECT_EQ(timeline.get_build_count(), 1);
    EXPECT_EQ(columns.front().player, states[0].current_player);
    EXPECT_TRUE(columns.front().is_turn_start);
    EXPECT_EQ(columns.back().player, static_cast<int8_t>(control.get_index_entry(1199)->current_player));
    int turn_start_count = 0;
    uint8_t marker_union = 0;
    for (const Timeline_column& column : columns) {
        turn_start_count += column.is_turn_start ? 1 : 0;
        marker_union |= column.marker_mask;
        EXPECT_GE(column.player, 0) << "a whole file is known";
    }
    EXPECT_GT(turn_start_count, 3);
    EXPECT_NE(marker_union & (1u << static_cast<int>(Replay_marker::battle)), 0u);

    // Every frame with the same width, the end and the index asks again for nothing
    for (int frame = 0; frame < 100; ++frame) {
        EXPECT_EQ(timeline.get_columns(300, control.get_end()).data(), columns.data());
    }
    control.go_to(700);
    static_cast<void>(timeline.get_columns(300, control.get_end()));
    EXPECT_EQ(timeline.get_build_count(), 1) << "the position is not part of the columns";
    static_cast<void>(timeline.get_columns(301, control.get_end()));
    EXPECT_EQ(timeline.get_build_count(), 2);
    ASSERT_NO_FATAL_FAILURE(grow(10));
    static_cast<void>(timeline.get_columns(301, control.get_end()));
    EXPECT_EQ(timeline.get_build_count(), 3) << "the end moved, and with it every column";
    static_cast<void>(timeline.get_columns(301, control.get_end()));
    EXPECT_EQ(timeline.get_build_count(), 3);
    control.update(1.0);
    static_cast<void>(timeline.get_columns(301, control.get_end()));
    EXPECT_EQ(timeline.get_build_count(), 4) << "the index took the new commands";
}

} // namespace hextiles::test

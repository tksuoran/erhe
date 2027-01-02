#include "definition_hash.hpp"
#include "session_fixture.hpp"

#include "bot_player.hpp"
#include "game_recording.hpp"
#include "game_setup.hpp"
#include "recording_file.hpp"
#include "replay.hpp"
#include "rule_helpers.hpp"
#include "state_hash.hpp"

#include <chrono>
#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <limits>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {


[[nodiscard]] auto make_bot_parameters(const uint64_t seed, const int player_count) -> Game_parameters
{
    Game_parameters parameters = make_random_game_parameters(seed, Start::with_city);
    parameters.land_city_count    = 3 + player_count;
    parameters.coastal_city_count = 0;
    return parameters;
}

[[nodiscard]] auto read_text(const std::filesystem::path& path) -> std::string
{
    std::ifstream      file{path, std::ios::binary};
    std::ostringstream text;
    text << file.rdbuf();
    return text.str();
}

void write_text(const std::filesystem::path& path, const std::string& text)
{
    std::ofstream file{path, std::ios::binary | std::ios::trunc};
    file << text;
}

[[nodiscard]] auto split_lines(const std::string& text) -> std::vector<std::string>
{
    std::vector<std::string> lines;
    std::istringstream       stream{text};
    for (std::string line; std::getline(stream, line);) {
        lines.push_back(line);
    }
    return lines;
}

[[nodiscard]] auto join_lines(const std::vector<std::string>& lines) -> std::string
{
    std::string text;
    for (const std::string& line : lines) {
        text += line;
        text += '\n';
    }
    return text;
}

[[nodiscard]] auto replace_first(std::string text, const std::string& from, const std::string& to) -> std::string
{
    const std::size_t at = text.find(from);
    EXPECT_NE(at, std::string::npos) << from;
    if (at != std::string::npos) {
        text.replace(at, from.size(), to);
    }
    return text;
}

// The directory of one test, gone with it
class Recording_directory_test : public testing::Test
{
protected:
    void SetUp() override
    {
        const testing::TestInfo* const info = testing::UnitTest::GetInstance()->current_test_info();
        directory = std::filesystem::temp_directory_path() / (std::string{"power_deluxe_recording_"} + info->name());
        std::filesystem::remove_all(directory);
    }

    void TearDown() override
    {
        std::filesystem::remove_all(directory);
    }

    [[nodiscard]] auto count_files() const -> int
    {
        std::error_code error;
        int             count = 0;
        for (std::filesystem::directory_iterator i{directory, error}; !error && (i != std::filesystem::directory_iterator{}); i.increment(error)) {
            ++count;
        }
        return count;
    }

    std::filesystem::path directory;
};

// A short game of random commands, written the way the host writes it
class Written_game
{
public:
    Written_game(const std::filesystem::path& directory, const std::size_t command_count, const std::int64_t started = 1'800'000'000)
    {
        const std::vector<Recorded_player> players{{.name = "Ann", .kind = Seat_kind::bot}, {.name = "Bob", .kind = Seat_kind::agent}};
        const std::vector<std::string>     names{"Ann", "Bob"};
        const Map                          map        = make_random_game_map(Start::with_city);
        const Game_parameters              parameters = make_random_game_parameters(3, Start::with_city);
        recording.header = make_recording_header(get_tiles(), map, parameters, players);
        Game_state state;
        EXPECT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
        const std::vector<Definition_text> definitions = get_tiles().get_definition_texts();
        EXPECT_TRUE(writer->open(directory, recording.header, definitions, started)) << writer->get_error();
        path = writer->get_path();
        Random                  random{5};
        std::vector<Game_event> events;
        for (int attempt = 0; (attempt < 100000) && (recording.commands.size() < command_count); ++attempt) {
            const std::size_t before = recording.commands.size();
            static_cast<void>(
                execute_and_record(
                    get_tiles(), state, state.current_player, Command_issuer::player,
                    make_random_command(state, Start::with_city, random), recording, events
                )
            );
            if (recording.commands.size() > before) {
                writer->write_command(get_tiles(), state, recording.commands.size(), recording.commands.back());
                if ((recording.commands.size() % 10) == 0) {
                    recording.notes.push_back(Recorded_note{.player = 1, .position = recording.commands.size(), .text = "A note\nof two lines"});
                    writer->write_note(recording.notes.back());
                }
            }
        }
        EXPECT_EQ(recording.commands.size(), command_count);
        EXPECT_FALSE(writer->has_failed()) << writer->get_error();
    }

    void close()
    {
        writer.reset();
    }

    Game_recording                    recording;
    std::unique_ptr<Recording_writer> writer{std::make_unique<Recording_writer>()};
    std::filesystem::path             path;
};

class Recording_file_test : public Recording_directory_test
{
};

// A host that records, with bots that play to a winner
class Recorded_host : public Session_fixture
{
protected:
    void SetUp() override
    {
        Session_fixture::SetUp();
        const testing::TestInfo* const info = testing::UnitTest::GetInstance()->current_test_info();
        directory = std::filesystem::temp_directory_path() / (std::string{"power_deluxe_recorded_host_"} + info->name());
        std::filesystem::remove_all(directory);
    }

    void TearDown() override
    {
        bots.clear();
        host.close(); // it holds the recording file open
        std::filesystem::remove_all(directory);
    }

    void open_host(const std::filesystem::path& recording_directory)
    {
        open(Host_settings{.role = Host_role::observer, .recording_directory = recording_directory});
    }

    [[nodiscard]] auto poll_bots_until(const std::function<bool()>& condition) -> bool
    {
        return poll_until(
            [this, &condition]() -> bool {
                for (const std::unique_ptr<Bot_player>& bot : bots) {
                    bot->poll(0);
                }
                return condition();
            }
        );
    }

    void start_bots(const std::vector<std::string>& names)
    {
        for (const std::string& name : names) {
            bots.push_back(std::make_unique<Bot_player>(get_shared_tiles(), clock, uint64_t{7}));
            ASSERT_TRUE(bots.back()->connect("127.0.0.1", port, name));
            ASSERT_TRUE(poll_bots_until([this]() -> bool { return bots.back()->get_session().get_session_state() == Session_state::lobby; }));
        }
        ASSERT_EQ(host.set_game(make_random_game_map(Start::with_city), make_bot_parameters(1, static_cast<int>(names.size()))), Host_result::ok);
        ASSERT_EQ(host.start_game(), Host_result::ok);
    }

    [[nodiscard]] auto have_winner() const -> bool
    {
        return std::all_of(
            bots.begin(), bots.end(),
            [](const std::unique_ptr<Bot_player>& bot) -> bool {
                const Player_view* const view = bot->get_session().get_view();
                return (view != nullptr) && (view->winner != no_player);
            }
        );
    }

    std::filesystem::path                    directory;
    std::vector<std::unique_ptr<Bot_player>> bots;
};

}

TEST_F(Recording_file_test, commands_and_notes_come_back_from_the_file_as_they_were_written)
{
    Written_game game{directory, 60};
    ASSERT_FALSE(game.recording.notes.empty());
    const std::filesystem::path path = game.path;
    game.close();
    const Recording_result read = read_recording_file(get_shared_tiles(), path);
    ASSERT_EQ(read.recording_status, Recording_status::ok) << read.message;
    EXPECT_FALSE(read.dropped_last_line);
    ASSERT_NE(read.recording, nullptr);
    EXPECT_TRUE(*read.recording == game.recording);
    EXPECT_EQ(read.recording->notes.size(), game.recording.notes.size());

    Replay replay{get_tiles(), *read.recording};
    EXPECT_EQ(replay.go_to(read.recording->commands.size()), read.recording->commands.size()) << replay.get_error();

    const std::string text = read_text(path);
    EXPECT_NE(text.find("\"type\":\"turn_end\""), std::string::npos);
    EXPECT_EQ(text.find('\r'), std::string::npos);
    EXPECT_EQ(text.back(), '\n');
}

TEST_F(Recording_file_test, a_cut_last_line_is_dropped_and_nothing_before_it_is_lost)
{
    Written_game game{directory, 30};
    const std::filesystem::path path = game.path;
    game.close();
    const std::string        text  = read_text(path);
    const std::vector<std::string> lines = split_lines(text);
    ASSERT_GT(lines.size(), 3u);
    const std::string complete = join_lines(std::vector<std::string>{lines.begin(), lines.end() - 1});
    for (std::size_t cut = 1; cut < lines.back().size(); cut += 7) {
        const Recording_result result = read_recording_text(get_shared_tiles(), complete + lines.back().substr(0, cut));
        ASSERT_EQ(result.recording_status, Recording_status::ok) << "cut at " << cut << ": " << result.message;
        EXPECT_TRUE(result.dropped_last_line);
        const Recording_result whole = read_recording_text(get_shared_tiles(), complete);
        ASSERT_EQ(whole.recording_status, Recording_status::ok);
        EXPECT_FALSE(whole.dropped_last_line);
        EXPECT_TRUE(*result.recording == *whole.recording);
    }
    // A header that is cut has no game
    EXPECT_EQ(read_recording_text(get_shared_tiles(), lines.front().substr(0, 100)).recording_status, Recording_status::empty);
    EXPECT_EQ(read_recording_text(get_shared_tiles(), "").recording_status, Recording_status::empty);
}

TEST_F(Recording_file_test, a_broken_line_in_the_middle_refuses_the_file_and_names_the_line)
{
    Written_game game{directory, 30};
    const std::filesystem::path path = game.path;
    game.close();
    std::vector<std::string> lines = split_lines(read_text(path));
    lines[4] = "{\"type\":\"command\",";
    const Recording_result result = read_recording_text(get_shared_tiles(), join_lines(lines));
    EXPECT_EQ(result.recording_status, Recording_status::bad_line);
    EXPECT_NE(result.message.find("Line 5"), std::string::npos) << result.message;
    EXPECT_EQ(result.recording, nullptr);
}

TEST_F(Recording_file_test, every_refusal_has_its_own_result_and_names_both_values)
{
    Written_game game{directory, 10};
    const std::filesystem::path path = game.path;
    game.close();
    const std::string text = read_text(path);

    Recording_result result = read_recording_text(get_shared_tiles(), replace_first(text, "\"format\":" + std::to_string(recording_format_version) + ",", "\"format\":77,"));
    EXPECT_EQ(result.recording_status, Recording_status::format_version);
    EXPECT_NE(result.message.find("77"), std::string::npos) << result.message;
    EXPECT_NE(result.message.find(std::to_string(recording_format_version)), std::string::npos) << result.message;

    result = read_recording_text(get_shared_tiles(), replace_first(text, "\"rules_version\":" + std::to_string(rules_version) + ",", "\"rules_version\":55,"));
    EXPECT_EQ(result.recording_status, Recording_status::rules_version);
    EXPECT_NE(result.message.find("55"), std::string::npos) << result.message;
    EXPECT_NE(result.message.find(std::to_string(rules_version)), std::string::npos) << result.message;

    const std::string hash = std::to_string(game.recording.header.definition_hash);
    result = read_recording_text(get_shared_tiles(), replace_first(text, "\"definition_hash\":" + hash, "\"definition_hash\":4096"));
    EXPECT_EQ(result.recording_status, Recording_status::definitions);
    EXPECT_NE(result.message.find("0000000000001000"), std::string::npos) << result.message;
    char expected[32];
    std::snprintf(expected, sizeof(expected), "%016llx", static_cast<unsigned long long>(game.recording.header.definition_hash));
    EXPECT_NE(result.message.find(expected), std::string::npos) << result.message;

    // The list tells the same of a file that does not open, without reading the rest
    write_text(directory / "2000-01-01_00-00-00_old.jsonl", replace_first(text, "\"format\":" + std::to_string(recording_format_version) + ",", "\"format\":77,"));
    const Recording_summary summary = read_recording_summary(get_shared_tiles(), directory / "2000-01-01_00-00-00_old.jsonl");
    EXPECT_EQ(summary.recording_status, Recording_status::format_version);
    EXPECT_NE(summary.message.find("77"), std::string::npos);

    EXPECT_EQ(read_recording_file(get_shared_tiles(), directory / "none.jsonl").recording_status, Recording_status::cannot_open);
}

TEST_F(Recording_file_test, definitions_that_can_not_be_used_refuse_the_file_and_tell_why)
{
    Written_game game{directory, 10};
    const std::filesystem::path path = game.path;
    game.close();
    const std::string text = read_text(path);
    const Recording_result whole = read_recording_text(get_shared_tiles(), text);
    ASSERT_EQ(whole.recording_status, Recording_status::ok) << whole.message;
    EXPECT_EQ(get_definition_hash(*whole.tiles), game.recording.header.definition_hash);

    const auto expect_refused = [this, &path](const std::string& changed, const std::string& reason) -> void {
        const Recording_result result = read_recording_text(get_shared_tiles(), changed);
        EXPECT_EQ(result.recording_status, Recording_status::definitions);
        EXPECT_NE(result.message.find(reason), std::string::npos) << result.message;
        EXPECT_EQ(result.recording, nullptr);
        EXPECT_EQ(result.tiles, nullptr);
        write_text(path, changed);
        const std::vector<Recording_summary> summaries = list_recordings(get_shared_tiles(), directory);
        ASSERT_EQ(summaries.size(), 1u);
        EXPECT_EQ(summaries[0].recording_status, Recording_status::definitions);
        EXPECT_EQ(summaries[0].message, result.message);
        EXPECT_EQ(summaries[0].players.size(), 2u);
    };
    // Texts that can be used, but are not those of the hash
    expect_refused(replace_first(text, "\\\"hitpoints\\\":15", "\\\"hitpoints\\\":16"), "and those in it are");
    expect_refused(replace_first(text, "\\\"hitpoints\\\":15", "\\\"hitpoints\\\":-16"), "unit type 1 (Settler): hitpoints is -16");
    expect_refused(replace_first(text, "unit_types_v2.json", "unit_types_v1.json"), "does not read the file unit_types_v1.json");

    // Without texts only the own ones can be meant
    const std::size_t begin = text.find("\"definitions\":[") + 15;
    const std::size_t end   = text.find("],\"format\":", begin);
    const std::string none  = text.substr(0, begin) + text.substr(end);
    const Recording_result own = read_recording_text(get_shared_tiles(), none);
    ASSERT_EQ(own.recording_status, Recording_status::ok) << own.message;
    EXPECT_EQ(own.tiles, get_shared_tiles());
    EXPECT_EQ(read_recording_text(make_other_tiles(), none).recording_status, Recording_status::definitions);
    EXPECT_EQ(read_recording_text(make_other_tiles(), text).recording_status, Recording_status::ok);
}

TEST_F(Recording_file_test, a_line_that_no_game_writes_refuses_the_file_before_anything_is_made_of_it)
{
    Written_game game{directory, 12};
    const std::filesystem::path path = game.path;
    game.close();
    const std::string              text  = read_text(path);
    const std::vector<std::string> lines = split_lines(text);
    ASSERT_GT(lines.size(), 6u);

    // Line 2 is a command of player 0 or 1; the first command is the one of the first mutation
    const auto with_line = [&lines](const std::size_t index, const std::string& line) -> std::string {
        std::vector<std::string> changed = lines;
        changed[index] = line;
        return join_lines(changed);
    };
    const std::string command = lines[1];
    const std::vector<std::pair<std::string, std::string>> bad_commands{
        {"\"player\":0", "\"player\":9"},
        {"\"issuer\":0", "\"issuer\":5"},
        {"\"player\":0", "\"player\":-1"},
        {"\"events\":", "\"events\":3,\"x\":"},
        {"\"type\":\"command\"", "\"type\":\"launch\""},
        {"\"type\":\"command\"", "\"type\":7"}
    };
    for (const auto& [from, to] : bad_commands) {
        if (command.find(from) == std::string::npos) {
            continue; // the first command is of the other player
        }
        const Recording_result result = read_recording_text(get_shared_tiles(), with_line(1, replace_first(command, from, to)));
        EXPECT_EQ(result.recording_status, Recording_status::bad_line) << from << " -> " << to;
        EXPECT_NE(result.message.find("Line 2"), std::string::npos) << result.message;
    }
    const std::vector<std::string> hostile_lines{
        "{\"type\":\"command\",\"player\":0,\"issuer\":0,\"command\":{\"name\":\"explode\"},\"events\":[]}",
        "{\"type\":\"command\",\"player\":0,\"issuer\":0,\"command\":{\"name\":\"move\",\"unit\":1,\"target\":[99999,0]},\"events\":[]}",
        "{\"type\":\"command\",\"player\":0,\"issuer\":0,\"command\":{\"name\":\"move\",\"unit\":-1,\"target\":[0,0]},\"events\":[]}",
        "{\"type\":\"command\",\"player\":0,\"issuer\":0,\"command\":{\"name\":\"end_round\"},\"events\":[{\"type\":99}]}",
        "{\"type\":\"command\",\"player\":0,\"issuer\":0,\"command\":{\"name\":\"capture\",\"unit\":1,\"city_name\":\"a\\u0001b\"},\"events\":[]}",
        "{\"type\":\"command\",\"player\":0,\"issuer\":0,\"command\":{\"name\":\"capture\",\"unit\":1,\"city_name\":\"0123456789012345678901234567890123456789\"},\"events\":[]}",
        "{\"type\":\"command\",\"player\":0,\"issuer\":0,\"command\":{\"name\":\"end_round\"},\"events\":{}}",
        "{\"type\":\"command\",\"player\":0,\"issuer\":0,\"command\":{\"name\":\"end_round\"},\"events\":[[[[[[[[[[[1]]]]]]]]]]]}",
        "{\"type\":\"note\",\"player\":0,\"position\":999,\"text\":\"late\"}",
        "{\"type\":\"note\",\"player\":0,\"position\":1,\"text\":\"\"}",
        "{\"type\":\"note\",\"player\":0,\"position\":1,\"text\":\"bell \\u0007\"}",
        "{\"type\":\"note\",\"player\":3,\"position\":1,\"text\":\"who\"}",
        "{\"type\":\"turn_end\",\"position\":1}",
        "{\"type\":\"end\",\"winner\":1,\"turn\":1,\"commands\":77}",
        "{\"type\":\"end\",\"winner\":9,\"turn\":1,\"commands\":1}",
        "{\"type\":\"end\",\"winner\":1,\"reason\":\"luck\",\"turn\":1,\"commands\":1}",
        "{\"type\":\"end\",\"winner\":1,\"reason\":7,\"turn\":1,\"commands\":1}",
        "[1,2,3]",
        "42",
        "not json at all",
        "{\"type\":\"command\",\"player\":0,\"issuer\":0,\"command\":{\"name\":\"end_round\"},\"events\":[],\"text\":\"\xff\xfe\"}"
    };
    for (const std::string& line : hostile_lines) {
        const Recording_result result = read_recording_text(get_shared_tiles(), with_line(2, line));
        EXPECT_EQ(result.recording_status, Recording_status::bad_line) << line << ": " << result.message;
        EXPECT_EQ(result.recording, nullptr);
    }

    // After the end of the game only notes follow
    std::vector<std::string> ended = lines;
    ended.insert(ended.begin() + 2, "{\"type\":\"end\",\"winner\":-1,\"turn\":1,\"commands\":1}");
    EXPECT_EQ(read_recording_text(get_shared_tiles(), join_lines(ended)).recording_status, Recording_status::bad_line);

    // A line that is too long, before it is parsed
    std::string long_line = "{\"type\":\"note\",\"player\":0,\"position\":1,\"text\":\"";
    long_line += std::string(max_recording_line_size, 'x');
    long_line += "\"}";
    const Recording_result too_long = read_recording_text(get_shared_tiles(), with_line(2, long_line));
    EXPECT_EQ(too_long.recording_status, Recording_status::line_too_long);
    EXPECT_NE(too_long.message.find("Line 3"), std::string::npos);
}

TEST_F(Recording_file_test, a_header_that_no_game_has_is_refused)
{
    Written_game game{directory, 10};
    const std::filesystem::path path = game.path;
    game.close();
    const std::string text   = read_text(path);
    const std::string header = split_lines(text).front();
    const std::string rest   = text.substr(header.size() + 1);

    const std::vector<std::pair<std::string, std::string>> changes{
        {"\"width\":", "\"width\":0,\"was\":"},
        {"\"width\":", "\"width\":99999,\"was\":"},
        {"\"kind\":1", "\"kind\":7"},
        {"\"name\":\"Bob\"", "\"name\":\"\""},
        {"\"name\":\"Bob\"", "\"name\":\"Bo\\u0001b\""},
        {"\"players\":[", "\"players\":[{\"name\":\"A\",\"kind\":0},{\"name\":\"B\",\"kind\":0},{\"name\":\"C\",\"kind\":0},{\"name\":\"D\",\"kind\":0},{\"name\":\"E\",\"kind\":0},"},
        {"\"coastal_city_count\":", "\"coastal_city_count\":99999999,\"was\":"},
        {"\"seed\":", "\"seed\":-5,\"was\":"},
        {"\"started\":", "\"started\":-5,\"was\":"},
        {"\"definitions\":", "\"definitions\":7,\"was\":"},
        {"\"type\":\"header\"", "\"type\":\"command\""}
    };
    for (const auto& [from, to] : changes) {
        const Recording_result result = read_recording_text(get_shared_tiles(), replace_first(header, from, to) + "\n" + rest);
        EXPECT_NE(result.recording_status, Recording_status::ok) << from << " -> " << to;
        EXPECT_EQ(result.recording, nullptr);
    }

    // A map with too few tiles for its size, and a tile that is no terrain: the first is refused here, the second by the replay
    const std::size_t tiles_at = header.find("\"tiles\":[");
    ASSERT_NE(tiles_at, std::string::npos);
    const Recording_result few = read_recording_text(get_shared_tiles(), header.substr(0, tiles_at + 9) + "1,2,3]}" + header.substr(header.find("]}", tiles_at) + 2) + "\n" + rest);
    EXPECT_EQ(few.recording_status, Recording_status::bad_header);
}

TEST_F(Recording_file_test, a_file_over_the_limit_is_refused_before_it_is_read)
{
    std::filesystem::create_directories(directory);
    const std::filesystem::path path = directory / "huge.jsonl";
    {
        std::ofstream file{path, std::ios::binary};
        file << "x";
    }
    std::filesystem::resize_file(path, max_recording_file_size + 1); // a hole, no disk is used
    const Recording_result result = read_recording_file(get_shared_tiles(), path);
    EXPECT_EQ(result.recording_status, Recording_status::too_large);
    EXPECT_NE(result.message.find(std::to_string(max_recording_file_size)), std::string::npos);
    EXPECT_EQ(read_recording_summary(get_shared_tiles(), path).recording_status, Recording_status::line_too_long) << "no line feed within the limit of a header";
}

TEST_F(Recording_file_test, the_lock_of_the_writer_keeps_the_file_from_being_opened_until_it_ends)
{
    Written_game game{directory, 8};
    const std::filesystem::path path = game.path;
    EXPECT_EQ(read_recording_file(get_shared_tiles(), path).recording_status, Recording_status::locked);
    const Recording_summary locked = read_recording_summary(get_shared_tiles(), path);
    EXPECT_EQ(locked.recording_status, Recording_status::locked);
    EXPECT_FALSE(locked.message.empty());
    const std::vector<Recording_summary> list = list_recordings(get_shared_tiles(), directory);
    ASSERT_EQ(list.size(), 1u);
    EXPECT_EQ(list.front().recording_status, Recording_status::locked);
    game.close();
    EXPECT_EQ(read_recording_file(get_shared_tiles(), path).recording_status, Recording_status::ok);
    EXPECT_EQ(read_recording_summary(get_shared_tiles(), path).recording_status, Recording_status::ok);
}

TEST_F(Recording_file_test, a_recording_is_never_overwritten_and_two_games_of_one_second_have_two_files)
{
    Written_game first{directory, 8, 1'800'000'000};
    Written_game second{directory, 12, 1'800'000'000};
    Written_game third{directory, 12, 1'800'000'000};
    EXPECT_NE(first.path, second.path);
    EXPECT_NE(second.path, third.path);
    EXPECT_NE(first.path, third.path);
    first.close();
    second.close();
    third.close();
    EXPECT_EQ(count_files(), 3);
    int finished_count = 0;
    for (const Recording_summary& summary : list_recordings(get_shared_tiles(), directory)) {
        ASSERT_EQ(summary.recording_status, Recording_status::ok) << summary.message;
        ++finished_count;
    }
    EXPECT_EQ(finished_count, 3);
}

TEST_F(Recording_file_test, a_name_from_another_computer_can_not_change_the_path_or_make_a_bad_file_name)
{
    const std::vector<std::string> names{"../../evil", "a/b\\c:d*?", "..", "CON", "\xc3\xa5\xc3\xa4\xc3\xb6", "x y\"z<>|", "............................................"};
    for (const std::string& name : names) {
        const std::vector<Recorded_player> players{{.name = name, .kind = Seat_kind::bot}, {.name = "Bob", .kind = Seat_kind::bot}};
        const std::string file_name = make_recording_file_name(1'800'000'000, players) + c_recording_extension;
        EXPECT_EQ(file_name.find_first_of("/\\:*?\"<>|"), std::string::npos) << file_name;
        EXPECT_EQ(file_name.find(".."), std::string::npos) << file_name;
        EXPECT_EQ(std::filesystem::path{file_name}.filename().string(), file_name) << file_name;
        EXPECT_LT(file_name.size(), 100u) << file_name;
        EXPECT_EQ(std::filesystem::path{file_name}.extension().string(), c_recording_extension);
        for (const char c : file_name) {
            EXPECT_TRUE((static_cast<unsigned char>(c) >= 0x20u) && (static_cast<unsigned char>(c) < 0x7fu)) << file_name;
        }
        EXPECT_TRUE(is_valid_player_name(name) || (name.size() > 32)) << "the names are ones that a host accepts: " << name;
    }
}

TEST_F(Recording_file_test, the_list_reads_the_first_and_the_last_lines_only_and_shows_the_newest_game_first)
{
    Written_game old_game{directory, 20, 1'700'000'000};
    old_game.close();
    Written_game new_game{directory, 20, 1'800'000'000};
    const std::filesystem::path new_path = new_game.path;
    new_game.close();

    // Garbage in the middle of the older one: the list does not see it, opening the file does
    std::filesystem::path old_path;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{directory}) {
        if (entry.path() != new_path) {
            old_path = entry.path();
        }
    }
    std::vector<std::string> lines = split_lines(read_text(old_path));
    lines.insert(lines.begin() + 5, std::string{"garbage"});
    write_text(old_path, join_lines(lines));
    EXPECT_EQ(read_recording_file(get_shared_tiles(), old_path).recording_status, Recording_status::bad_line);

    const std::vector<Recording_summary> list = list_recordings(get_shared_tiles(), directory);
    ASSERT_EQ(list.size(), 2u);
    EXPECT_EQ(list[0].path, new_path);
    EXPECT_EQ(list[0].started, 1'800'000'000);
    EXPECT_EQ(list[1].started, 1'700'000'000);
    EXPECT_EQ(list[1].recording_status, Recording_status::ok);
    ASSERT_EQ(list[0].players.size(), 2u);
    EXPECT_EQ(list[0].players[0].name, "Ann");
    EXPECT_EQ(list[0].players[1].kind, Seat_kind::agent);
    EXPECT_FALSE(list[0].is_finished) << "a game of random commands does not end, and a file killed in the middle looks the same";

    // A cut last line does not make the file unknown to the list
    const std::string text = read_text(new_path);
    write_text(new_path, text.substr(0, text.size() - 20));
    EXPECT_EQ(read_recording_summary(get_shared_tiles(), new_path).recording_status, Recording_status::ok);
}

TEST_F(Recording_file_test, a_file_refused_for_its_rules_or_definitions_still_shows_who_played_and_when)
{
    Written_game game{directory, 20, 1'750'000'000};
    const std::filesystem::path path = game.path;
    game.close();
    const std::string text = read_text(path);
    write_text(path, replace_first(text, "\"rules_version\":" + std::to_string(rules_version) + ",", "\"rules_version\":55,"));
    Recording_summary summary = read_recording_summary(get_shared_tiles(), path);
    EXPECT_EQ(summary.recording_status, Recording_status::rules_version);
    EXPECT_NE(summary.message.find("55"), std::string::npos) << summary.message;
    EXPECT_EQ(summary.started, 1'750'000'000);
    ASSERT_EQ(summary.players.size(), 2u);
    EXPECT_EQ(summary.players[0].name, "Ann");

    // A format that is not this one has nothing to trust
    write_text(path, replace_first(text, "\"format\":" + std::to_string(recording_format_version), "\"format\":77"));
    summary = read_recording_summary(get_shared_tiles(), path);
    EXPECT_EQ(summary.recording_status, Recording_status::format_version);
    EXPECT_TRUE(summary.players.empty());
    EXPECT_EQ(summary.started, 0);
}

TEST_F(Recording_file_test, a_winner_that_is_not_among_the_players_does_not_end_the_game_in_the_list)
{
    Written_game game{directory, 20, 1'750'000'000};
    const std::filesystem::path path = game.path;
    game.close();
    const std::string text = read_text(path);
    write_text(path, text + "{\"commands\":20,\"turn\":3,\"type\":\"end\",\"winner\":2}\n");
    Recording_summary summary = read_recording_summary(get_shared_tiles(), path);
    EXPECT_EQ(summary.recording_status, Recording_status::ok);
    EXPECT_FALSE(summary.is_finished);
    EXPECT_EQ(summary.winner, no_player);
    write_text(path, text + "{\"commands\":20,\"turn\":3,\"type\":\"end\",\"winner\":1}\n");
    summary = read_recording_summary(get_shared_tiles(), path);
    EXPECT_TRUE(summary.is_finished);
    EXPECT_EQ(summary.winner, 1);
    EXPECT_EQ(summary.win_reason, Win_reason::none); // the file does not tell
    EXPECT_NE(read_recording_file(get_shared_tiles(), path).recording_status, Recording_status::locked);
}

// Rule R19
TEST_F(Recording_file_test, a_game_that_the_turn_limit_ends)
{
    const std::vector<Recorded_player> players{{.name = "Ann", .kind = Seat_kind::bot}, {.name = "Bob", .kind = Seat_kind::agent}};
    const std::vector<std::string>     names{"Ann", "Bob"};
    const Map                          map        = make_random_game_map(Start::with_city);
    Game_parameters                    parameters = make_random_game_parameters(3, Start::with_city);
    parameters.max_turn_count = 3;
    parameters.enemy_health   = Enemy_health::shown;
    Game_recording recording{.header = make_recording_header(get_tiles(), map, parameters, players)};
    Game_state     state;
    ASSERT_EQ(create_game(get_tiles(), map, parameters, names, state), Setup_result::ok);
    std::unique_ptr<Recording_writer> writer = std::make_unique<Recording_writer>();
    ASSERT_TRUE(writer->open(directory, recording.header, get_tiles().get_definition_texts(), 1'750'000'000));
    std::vector<Game_event> events;
    const unit_id_t         unit = std::find_if(state.units.begin(), state.units.end(), [](const Unit& u) -> bool { return (u.player == 0) && !is_city(get_tiles(), u); })->id;
    ASSERT_EQ(execute_and_record(get_tiles(), state, 0, Command_issuer::player, Disband_command{.unit = unit}, recording, events), Command_result::ok); // no tie
    writer->write_command(get_tiles(), state, recording.commands.size(), recording.commands.back());
    while ((state.winner == no_player) && (recording.commands.size() < 100)) {
        ASSERT_EQ(execute_and_record(get_tiles(), state, state.current_player, Command_issuer::player, End_round_command{}, recording, events), Command_result::ok);
        writer->write_command(get_tiles(), state, recording.commands.size(), recording.commands.back());
    }
    EXPECT_EQ(state.winner, 1);
    EXPECT_EQ(state.turn,   3);
    EXPECT_FALSE(writer->has_failed()) << writer->get_error();
    const std::filesystem::path path = writer->get_path();
    writer.reset();

    const Recording_summary summary = read_recording_summary(get_shared_tiles(), path);
    EXPECT_TRUE(summary.is_finished);
    EXPECT_EQ(summary.winner,     1);
    EXPECT_EQ(summary.win_reason, Win_reason::turn_limit);
    EXPECT_EQ(summary.turn,       3);
    const std::string      text   = read_text(path);
    const Recording_result result = read_recording_text(get_shared_tiles(), text);
    ASSERT_EQ(result.recording_status, Recording_status::ok) << result.message;
    EXPECT_TRUE(*result.recording == recording);
    Replay replay{get_tiles(), *result.recording};
    EXPECT_EQ(replay.go_to(recording.commands.size()), recording.commands.size()) << replay.get_error();
    EXPECT_EQ(replay.get_state().winner, 1);

    // Every parameter is needed
    for (const char* const parameter : {"\"max_turn_count\":3,", "\"enemy_health\":1,"}) {
        const Recording_result incomplete = read_recording_text(get_shared_tiles(), replace_first(text, parameter, ""));
        EXPECT_NE(incomplete.recording_status, Recording_status::ok) << parameter;
    }
}

TEST_F(Recording_file_test, notes_after_the_end_of_the_game_do_not_hide_it_from_the_list)
{
    Written_game game{directory, 20, 1'750'000'000};
    const std::filesystem::path path = game.path;
    game.close();
    std::string text = read_text(path) + "{\"commands\":20,\"turn\":3,\"type\":\"end\",\"winner\":1}\n";
    for (int i = 0; i < max_note_count; ++i) {
        text += "{\"player\":1,\"position\":20,\"text\":\"" + std::string(max_note_length, 'x') + "\",\"type\":\"note\"}\n";
    }
    write_text(path, text);
    EXPECT_TRUE(read_recording_file(get_shared_tiles(), path).is_finished);
    const Recording_summary summary = read_recording_summary(get_shared_tiles(), path);
    EXPECT_TRUE(summary.is_finished);
    EXPECT_EQ(summary.winner, 1);
    EXPECT_EQ(summary.turn, 3);
}

TEST_F(Recorded_host, every_game_is_written_as_it_is_played_and_the_file_is_the_recording)
{
    ASSERT_NO_FATAL_FAILURE(open_host(directory));
    ASSERT_NO_FATAL_FAILURE(start_bots({"Ann", "Bob"}));
    const std::shared_ptr<const Game_recording> recording = host.get_live_recording();
    ASSERT_NE(recording, nullptr);
    ASSERT_FALSE(host.get_recording_path().empty());
    EXPECT_TRUE(host.get_recording_error().empty());
    const std::filesystem::path path = host.get_recording_path();
    EXPECT_EQ(path.parent_path(), directory);

    // Notes come from players, in the game and after it
    ASSERT_TRUE(poll_bots_until([&recording]() -> bool { return recording->commands.size() >= 5; }));
    ASSERT_TRUE(bots[0]->send_note("I take the road to the north"));
    ASSERT_TRUE(poll_bots_until([&recording]() -> bool { return recording->notes.size() == 1; }));
    EXPECT_EQ(read_recording_file(get_shared_tiles(), path).recording_status, Recording_status::locked) << "the game runs";
    ASSERT_TRUE(poll_bots_until([this]() -> bool { return have_winner(); })) << recording->commands.size() << " commands";
    ASSERT_TRUE(bots[1]->send_note("Good game"));
    ASSERT_TRUE(poll_bots_until([&recording]() -> bool { return recording->notes.size() == 2; }));
    EXPECT_EQ(read_recording_file(get_shared_tiles(), path).recording_status, Recording_status::locked) << "until the host closes the game";

    host.close();
    const Recording_result result = read_recording_file(get_shared_tiles(), path);
    ASSERT_EQ(result.recording_status, Recording_status::ok) << result.message;
    EXPECT_TRUE(result.is_finished);
    EXPECT_FALSE(result.dropped_last_line);
    EXPECT_TRUE(*result.recording == *recording);
    EXPECT_EQ(result.recording->notes[1].position, recording->commands.size());

    Replay replay{get_tiles(), *result.recording};
    ASSERT_EQ(replay.go_to(result.recording->commands.size()), result.recording->commands.size()) << replay.get_error();
    EXPECT_EQ(replay.get_state().winner, bots[0]->get_session().get_view()->winner);
    EXPECT_EQ(get_state_hash(replay.get_state()), recording->commands.back().state_hash.value());

    const std::vector<Recording_summary> list = list_recordings(get_shared_tiles(), directory);
    ASSERT_EQ(list.size(), 1u);
    EXPECT_EQ(list[0].recording_status, Recording_status::ok);
    EXPECT_TRUE(list[0].is_finished);
    EXPECT_EQ(list[0].winner, replay.get_state().winner);
    EXPECT_EQ(list[0].turn, replay.get_state().turn);
    GTEST_LOG_(INFO) << "the file has " << std::filesystem::file_size(path) << " bytes and " << recording->commands.size() << " commands";
}

TEST_F(Recorded_host, names_of_players_do_not_decide_where_the_file_goes)
{
    ASSERT_NO_FATAL_FAILURE(open_host(directory / "recordings"));
    ASSERT_NO_FATAL_FAILURE(start_bots({"../../outside", "a/b\\c:d"}));
    const std::filesystem::path path = host.get_recording_path();
    ASSERT_FALSE(path.empty());
    EXPECT_EQ(path.parent_path(), directory / "recordings");
    EXPECT_FALSE(std::filesystem::exists(directory / "outside"));
    ASSERT_TRUE(poll_bots_until([this]() -> bool { return have_winner(); }));
    host.close();
    const Recording_result result = read_recording_file(get_shared_tiles(), path);
    ASSERT_EQ(result.recording_status, Recording_status::ok) << result.message;
    EXPECT_EQ(result.recording->header.players[0].name, "../../outside") << "the names are in the file, as text";
    EXPECT_EQ(result.recording->header.players[1].name, "a/b\\c:d");
}

TEST_F(Recorded_host, a_client_can_not_make_the_recording_unreadable_with_the_name_of_a_city)
{
    ASSERT_NO_FATAL_FAILURE(open_host(directory));
    ASSERT_NO_FATAL_FAILURE(join("Ann", Seat_kind::agent));
    ASSERT_NO_FATAL_FAILURE(join("Bob", Seat_kind::agent));
    ASSERT_NO_FATAL_FAILURE(start(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city)));
    const std::filesystem::path path = host.get_recording_path();
    const std::vector<Unit>&    units = clients[0]->get_view()->own_units;
    const std::vector<Unit>::const_iterator city = std::find_if(units.begin(), units.end(), [](const Unit& unit) -> bool { return is_city(get_tiles(), unit); });
    ASSERT_NE(city, units.end());
    std::vector<Command_result> results;
    clients[0]->set_result_handler([&results](const uint32_t, const Command_result result) -> void { results.push_back(result); });
    ASSERT_NE(clients[0]->send_command(Rename_city_command{.city = city->id, .name = "a\x01" "b"}), no_request);
    ASSERT_NE(clients[0]->send_command(Rename_city_command{.city = city->id, .name = "Oulu"}), no_request);
    ASSERT_TRUE(poll_until([&results]() -> bool { return results.size() == 2; }));
    EXPECT_NE(results[0], Command_result::ok);
    EXPECT_EQ(results[1], Command_result::ok);
    host.close();
    const Recording_result result = read_recording_file(get_shared_tiles(), path);
    EXPECT_EQ(result.recording_status, Recording_status::ok) << result.message;
}

TEST_F(Recorded_host, a_host_without_a_directory_writes_nothing)
{
    ASSERT_NO_FATAL_FAILURE(open_host({}));
    ASSERT_NO_FATAL_FAILURE(start_bots({"Ann", "Bob"}));
    EXPECT_TRUE(host.get_recording_path().empty());
    EXPECT_TRUE(host.get_recording_error().empty());
    ASSERT_TRUE(poll_bots_until([this]() -> bool { return have_winner(); }));
    EXPECT_FALSE(std::filesystem::exists(directory));
}

TEST_F(Recorded_host, a_write_error_is_told_once_and_the_game_goes_on)
{
    // A file where the directory should be
    std::filesystem::create_directories(directory);
    const std::filesystem::path blocker = directory / "blocker";
    write_text(blocker, "not a directory");
    ASSERT_NO_FATAL_FAILURE(open_host(blocker / "recordings"));
    ASSERT_NO_FATAL_FAILURE(start_bots({"Ann", "Bob"}));
    EXPECT_FALSE(host.get_recording_error().empty());
    EXPECT_TRUE(host.get_recording_path().empty());
    const std::string error = host.get_recording_error();
    ASSERT_TRUE(poll_bots_until([this]() -> bool { return have_winner(); })) << "the game goes on";
    EXPECT_EQ(host.get_recording_error(), error) << "the first reason stays";
    ASSERT_NE(host.get_live_recording(), nullptr);
    EXPECT_GT(host.get_live_recording()->commands.size(), 10u);
}

TEST_F(Recording_file_test, a_write_that_fails_in_the_middle_stops_the_writer_and_keeps_the_first_reason)
{
    Written_game game{directory, 5};
    // A line longer than any reader takes is the failure that every disk allows
    Recorded_command command = game.recording.commands.back();
    command.command = Capture_command{.unit = 1, .name = std::string(max_recording_line_size, 'x')};
    game.writer->write_command(get_tiles(), Game_state{}, 6, command);
    EXPECT_TRUE(game.writer->has_failed());
    const std::string error = game.writer->get_error();
    game.writer->write_note(Recorded_note{.player = 0, .position = 5, .text = "after"});
    EXPECT_EQ(game.writer->get_error(), error);
}

// 14 units against 14, each with the most digits that a game can give, and all the cargo a player can lose with them
// The recordings of real games, which are in no clone: ERHE_POWER_DELUXE_RECORDINGS names their directory. They are only read.
TEST(Recorded_games, replay_to_their_end_with_their_hashes)
{
    const char* const directory = std::getenv("ERHE_POWER_DELUXE_RECORDINGS");
    if (directory == nullptr) {
        GTEST_SKIP() << "ERHE_POWER_DELUXE_RECORDINGS is not set";
    }
    int game_count = 0;
    for (const std::filesystem::directory_entry& entry : std::filesystem::directory_iterator{directory}) {
        const Recording_result result = read_recording_file(get_shared_tiles(), entry.path());
        if (result.recording_status == Recording_status::rules_version) {
            GTEST_LOG_(INFO) << entry.path().filename() << ": " << result.message;
            continue;
        }
        ASSERT_EQ(result.recording_status, Recording_status::ok) << entry.path() << ": " << result.message;
        const std::size_t end = result.recording->commands.size();
        Replay            replay{get_tiles(), *result.recording};
        EXPECT_EQ(replay.go_to(end), end) << entry.path() << ": " << replay.get_error();
        const std::ptrdiff_t hash_count = std::count_if(
            result.recording->commands.begin(), result.recording->commands.end(), [](const Recorded_command& command) -> bool { return command.state_hash.has_value(); }
        );
        EXPECT_GT(hash_count, 0);
        GTEST_LOG_(INFO) << entry.path().filename() << ": " << replay.get_position() << " of " << end << " commands, " << hash_count << " state hashes";
        ++game_count;
    }
    EXPECT_GT(game_count, 0);
}

TEST_F(Recording_file_test, the_largest_battle_fits_a_line)
{
    Written_game game{directory, 5};
    Game_event   attack{
        .type = Event_type::attack, .player = 0, .other_player = 1, .unit = 999999, .unit_type = 27,
        .location = Tile_coordinate{159, 159}, .other_location = Tile_coordinate{159, 158}, .seen_by = 15
    };
    for (int i = 0; i < max_battle_participant_count; ++i) {
        attack.participants.push_back(
            Battle_participant{
                .unit      = static_cast<unit_id_t>(999900 + i),
                .unit_type = 27,
                .side      = (i < max_stack_size) ? Battle_side_index::attacker : Battle_side_index::defender,
                .seen_by   = 15
            }
        );
    }
    for (int i = 0; i < max_strike_count; ++i) {
        attack.strikes.push_back(Strike{.striker = 10 + (i % 4), .target = 24 + (i % 4), .damage = 99});
    }
    Recorded_command command{.player = 0, .command = Move_command{.unit = 999999, .target = attack.other_location}, .events = {attack}};
    for (int i = 0; i < max_unit_count; ++i) {
        command.events.push_back(
            Game_event{
                .type = Event_type::unit_destroyed, .cause = Event_cause::carrier_destroyed, .player = 1, .unit = static_cast<unit_id_t>(999000 + i),
                .unit_type = 27, .location = Tile_coordinate{159, 158}, .seen_by = 2
            }
        );
    }
    const Game_state state = make_random_game_state(1, 2, Start::with_city);
    game.writer->write_command(get_tiles(), state, game.recording.commands.size() + 1, command);
    EXPECT_FALSE(game.writer->has_failed()) << game.writer->get_error();
    game.close();
    const std::vector<std::string> lines = split_lines(read_text(game.path));
    std::size_t                    size  = 0;
    for (std::size_t i = 1; i < lines.size(); ++i) {
        size = std::max(size, lines[i].size());
    }
    RecordProperty("bytes", static_cast<int>(size));
    EXPECT_GT(size, 40000u);
    EXPECT_LT(size, max_recording_line_size);
    const Recording_result result = read_recording_file(get_shared_tiles(), game.path);
    ASSERT_EQ(result.recording_status, Recording_status::ok) << result.message;
    EXPECT_TRUE(result.recording->commands.back().events == command.events);
}

TEST_F(Recording_file_test, the_most_events_of_a_command_fit_a_line)
{
    Written_game     game{directory, 5};
    Recorded_command command{.player = 0, .command = Resign_command{}};
    const Tile_coordinate far_corner{-32768, -32768};
    const Game_event      largest{
        .type           = static_cast<Event_type >(event_type_count  - 1),
        .cause          = static_cast<Event_cause>(event_cause_count - 1),
        .player         = no_player,
        .other_player   = no_player,
        .unit           = std::numeric_limits<unit_id_t>::max(),
        .unit_type      = 1000,
        .location       = far_corner,
        .other_location = far_corner,
        .amount         = std::numeric_limits<int>::min(),
        .seen_by        = std::numeric_limits<uint32_t>::max(),
        .other_seen_by  = std::numeric_limits<uint32_t>::max()
    };
    command.events.assign(max_recording_event_count, largest);
    const std::size_t count = game.recording.commands.size() + 1;
    game.writer->write_command(get_tiles(), Game_state{}, count, command);
    EXPECT_FALSE(game.writer->has_failed()) << game.writer->get_error();
    const std::filesystem::path path = game.path;
    game.close();
    const Recording_result result = read_recording_file(get_shared_tiles(), path);
    ASSERT_EQ(result.recording_status, Recording_status::ok) << result.message;
    EXPECT_TRUE(result.recording->commands.back().events == command.events);
    // The list looks behind the long line for the turn that the file has reached
    EXPECT_EQ(read_recording_summary(get_shared_tiles(), path).recording_status, Recording_status::ok);

    Written_game other{directory, 5};
    command.events.push_back(largest);
    other.writer->write_command(get_tiles(), Game_state{}, count, command);
    EXPECT_TRUE(other.writer->has_failed());
}

TEST_F(Recording_file_test, the_list_finds_the_end_of_the_game_before_a_long_line)
{
    Written_game     game{directory, 5};
    Game_state       state = make_random_game_state(1, 2, Start::with_city);
    Recorded_command command{.player = 0, .command = End_round_command{}, .state_hash = 5};
    state.turn = 77;
    game.writer->write_command(get_tiles(), state, game.recording.commands.size() + 1, command);
    Recorded_command large{.player = 0, .command = Resign_command{}};
    large.events.assign(max_recording_event_count, Game_event{.type = Event_type::unit_destroyed, .player = 1, .unit = 5, .unit_type = 2});
    game.writer->write_command(get_tiles(), state, game.recording.commands.size() + 2, large);
    ASSERT_FALSE(game.writer->has_failed()) << game.writer->get_error();
    const std::filesystem::path path = game.path;
    game.close();
    EXPECT_EQ(read_recording_summary(get_shared_tiles(), path).turn, 77);
}

TEST_F(Recording_file_test, a_resignation_in_a_large_game_fits_a_line)
{
    const Tiles& tiles         = get_tiles();
    unit_t       aircraft_type = Unit_none;
    for (unit_t type = 1; (type < static_cast<unit_t>(tiles.get_unit_type_count())) && (aircraft_type == Unit_none); ++type) {
        aircraft_type = (is_aircraft(tiles.get_unit_type(type)) && (tiles.get_unit_type(type).fuel > 0)) ? type : Unit_none;
    }
    ASSERT_NE(aircraft_type, Unit_none);
    Written_game game{directory, 5};
    Game_state   state;
    state.map  = make_map(160, 160, Terrain_default);
    state.turn = 150;
    for (int player = 0; player < 3; ++player) {
        state.players.push_back(Player{.name = "Player " + std::to_string(player)});
    }
    // 10 units in a hex; those of player 1 are in the air with their last fuel
    for (int i = 0; i < (3 * max_unit_count); ++i) {
        const int       player      = i % 3;
        const bool      is_airborne = (player == 1) && (i > 1); // the first unit stays, so that the game goes on
        const unit_id_t id          = state.add_unit(
            tiles, player, is_airborne ? aircraft_type : infantry_unit_type,
            Tile_coordinate{static_cast<coordinate_t>(100 + (i / 30)), static_cast<coordinate_t>(100 + (10 * player))}
        );
        state.find_unit(id)->fuel = is_airborne ? 1 : 0;
    }
    Recorded_command command{.player = 0, .command = Resign_command{}};
    ASSERT_EQ(execute(tiles, state, 0, Resign_command{}, command.events), Command_result::ok);
    EXPECT_GE(command.events.size(), static_cast<std::size_t>(2 * max_unit_count));
    game.writer->write_command(tiles, state, game.recording.commands.size() + 1, command);
    EXPECT_FALSE(game.writer->has_failed()) << game.writer->get_error();
    const std::filesystem::path path = game.path;
    game.close();
    const Recording_result result = read_recording_file(get_shared_tiles(), path);
    EXPECT_EQ(result.recording_status, Recording_status::ok) << result.message;
}

TEST_F(Recording_file_test, the_writer_stops_at_the_size_that_a_reader_takes)
{
    Written_game                   game{directory, 5};
    const std::vector<std::string> lines = split_lines(read_text(game.path));
    ASSERT_GE(lines.size(), 2u);
    std::string block;
    while (block.size() < (4 * 1024 * 1024)) {
        block += lines[1] + '\n';
    }
    for (std::uint64_t size = 0; size <= max_recording_file_size; size += block.size()) {
        game.writer->write_lines(block);
    }
    EXPECT_TRUE(game.writer->has_failed());
    const std::filesystem::path path = game.path;
    game.close();
    EXPECT_GT(std::filesystem::file_size(path), max_recording_file_size - block.size());
    // Its bytes only: the commands of this file are no game, and there are many of them
    std::string text;
    EXPECT_EQ(read_recording_bytes(path, text).recording_status, Recording_status::ok);
    EXPECT_EQ(text.back(), '\n');
}

TEST_F(Recording_file_test, the_writer_stops_at_the_commands_that_a_reader_takes)
{
    Written_game           game{directory, 5};
    const Recorded_command command = game.recording.commands.back();
    game.writer->write_command(get_tiles(), Game_state{}, max_recording_command_count, command);
    EXPECT_FALSE(game.writer->has_failed());
    game.writer->write_command(get_tiles(), Game_state{}, max_recording_command_count + 1, command);
    EXPECT_TRUE(game.writer->has_failed());
}

TEST_F(Recorded_host, a_turn_has_a_limited_number_of_orders)
{
    ASSERT_NO_FATAL_FAILURE(open_host(directory));
    ASSERT_NO_FATAL_FAILURE(join("Ann", Seat_kind::human));
    ASSERT_NO_FATAL_FAILURE(join("Bob", Seat_kind::human));
    ASSERT_NO_FATAL_FAILURE(start(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city)));
    std::vector<Command_result> results;
    for (const std::unique_ptr<Client_session>& client : clients) {
        client->set_result_handler([&results](const uint32_t, const Command_result result) -> void { results.push_back(result); });
    }
    const auto send_and_wait = [this, &results](Client_session& client, const Game_command& command, const int count) -> void {
        for (int sent = 0; sent < count;) {
            const std::size_t before = results.size();
            const int         batch  = std::min(max_pending_commands, count - sent);
            for (int i = 0; i < batch; ++i) {
                ASSERT_NE(client.send_command(command), no_request);
            }
            sent += batch;
            ASSERT_TRUE(poll_until([&results, before, batch]() -> bool { return results.size() == (before + static_cast<std::size_t>(batch)); }));
        }
    };
    const auto find_city = [](const Client_session& client) -> unit_id_t {
        for (const Unit& unit : client.get_view()->own_units) {
            if (is_city(get_tiles(), unit)) {
                return unit.id;
            }
        }
        return no_unit_id;
    };
    const Rename_city_command rename{.city = find_city(*clients[0]), .name = "Oulu"};
    ASSERT_NO_FATAL_FAILURE(send_and_wait(*clients[0], rename, max_turn_order_count));
    EXPECT_EQ(std::count(results.begin(), results.end(), Command_result::ok), max_turn_order_count);
    ASSERT_NO_FATAL_FAILURE(send_and_wait(*clients[0], rename, 1));
    EXPECT_EQ(results.back(), Command_result::order_limit_reached);

    // The turn can still be ended, and each turn has the whole number again
    for (std::size_t player = 0; player < 2; ++player) {
        ASSERT_TRUE(poll_until([this, player]() -> bool { return clients[player]->get_view()->current_player == static_cast<int>(player); }));
        while (clients[player]->get_view()->current_player == static_cast<int>(player)) {
            ASSERT_NO_FATAL_FAILURE(send_and_wait(*clients[player], End_round_command{}, 1));
            ASSERT_EQ(results.back(), Command_result::ok);
        }
    }
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_view()->current_player == 0; }));
    ASSERT_NO_FATAL_FAILURE(send_and_wait(*clients[0], rename, 1));
    EXPECT_EQ(results.back(), Command_result::ok);
}

TEST(Recording_file, a_game_is_archived_restored_and_deleted_and_no_file_is_overwritten)
{
    const std::filesystem::path directory = std::filesystem::temp_directory_path() / ("power_deluxe_archive_" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
    const std::filesystem::path file      = directory / "game.jsonl";
    const std::filesystem::path archived  = directory / c_archive_directory / "game.jsonl";
    std::filesystem::create_directories(directory);
    write_text(file, "first");

    EXPECT_FALSE(restore_recording(file)) << "it is not in the archive";
    ASSERT_TRUE(archive_recording(file));
    EXPECT_FALSE(std::filesystem::exists(file));
    EXPECT_EQ(read_text(archived), "first");

    write_text(file, "second");
    EXPECT_FALSE(archive_recording(file));
    EXPECT_FALSE(restore_recording(archived));
    EXPECT_EQ(read_text(file), "second");
    EXPECT_EQ(read_text(archived), "first");

    ASSERT_TRUE(delete_recording(file));
    EXPECT_FALSE(delete_recording(file));
    ASSERT_TRUE(restore_recording(archived));
    EXPECT_EQ(read_text(file), "first");

    std::filesystem::remove_all(directory);
}

} // namespace power_deluxe::test

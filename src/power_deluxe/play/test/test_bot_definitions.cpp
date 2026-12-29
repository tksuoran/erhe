#include "agent_format.hpp"
#include "bot.hpp"
#include "game_fixture.hpp"
#include "oracle_explorer.hpp"
#include "player_view.hpp"
#include "random.hpp"
#include "random_game.hpp"
#include "rules_text.hpp"

#include <nlohmann/json.hpp>

#include <cstdlib>
#include <iterator>
#include <memory>
#include <string>
#include <vector>

namespace power_deluxe::test {

namespace {

using json = nlohmann::json;

// Some numbers of the files are others, often at a limit of what is taken
[[nodiscard]] auto make_random_texts(Random& random) -> std::vector<Definition_text>
{
    constexpr int values[] = {0, 1, 1, 2, 3, 5, 10, 20, 32, 55, 100, 250, 255, 1000};
    std::vector<Definition_text> texts = get_tiles().get_definition_texts();
    const std::size_t            file  = (random.uniform(3) == 0) ? 0 : 3;
    json                         root  = json::parse(texts[file].text);
    json&                        list  = root.begin().value();
    const int                    count = 1 + random.uniform(6);
    for (int i = 0; i < count; ++i) {
        json&       type  = list[static_cast<std::size_t>(random.uniform(36))]; // the rest has no part in a game
        json::iterator field = type.begin();
        std::advance(field, random.uniform(static_cast<int>(type.size())));
        const int value = values[random.uniform(static_cast<int>(std::size(values)))];
        if (field.value().is_number_integer()) {
            field.value() = value;
        } else if (field.value().is_array()) {
            field.value()[static_cast<std::size_t>(random.uniform(static_cast<int>(field.value().size())))] = value;
        }
    }
    texts[file].text = root.dump();
    return texts;
}

// Two bots, for some commands; the end of a turn comes after too many refused ones
void play(const Tiles& tiles, const int command_count)
{
    Game_parameters parameters = make_random_game_parameters(3, Start::with_city);
    parameters.coastal_city_count    = 2;
    parameters.protection_turn_count = 0;
    const std::vector<std::string> names{"A", "B"};
    Game_state                     state;
    ASSERT_EQ(create_game(tiles, make_random_game_map(Start::with_city), parameters, names, state), Setup_result::ok);
    std::vector<Bot> bots;
    bots.reserve(2);
    bots.emplace_back(tiles, uint64_t{1}, 0);
    bots.emplace_back(tiles, uint64_t{2}, 1);
    std::vector<Game_event> events;
    Player_view             view;
    int                     refused_count = 0;
    Command_result          result        = Command_result::ok;
    for (int i = 0; (i < command_count) && (state.winner == no_player); ++i) {
        const int player = state.current_player;
        Bot&      bot    = bots[static_cast<std::size_t>(player)];
        make_player_view(tiles, state, player, events, view);
        if (result == Command_result::ok) {
            bot.on_view(view);
        }
        const Game_command command = bot.next_command(view);
        result        = execute(tiles, state, player, command, events);
        refused_count = (result == Command_result::ok) ? 0 : (refused_count + 1);
        ASSERT_LT(refused_count, 1000);
        bot.on_result(result);
    }
    make_player_view(tiles, state, state.current_player, events, view);
    EXPECT_FALSE(make_rules_text(tiles, Agent_names{tiles}, view).empty());
}

}

// Whatever is taken from a file or a host can be played and shown: nothing aborts and nothing hangs
TEST(Bot_definitions, bots_play_and_the_oracle_shows_whatever_definitions_are_taken)
{
    const char* const count_text  = std::getenv("ERHE_POWER_DELUXE_DEFINITION_COUNT");
    const int         count       = (count_text != nullptr) ? std::atoi(count_text) : 12;
    Random            random{11};
    int               taken_count = 0;
    for (int i = 0; i < count; ++i) {
        const std::vector<Definition_text> texts = make_random_texts(random);
        std::string                        error;
        const std::shared_ptr<const Tiles> tiles = make_tiles(texts, error);
        if (!tiles) {
            EXPECT_FALSE(error.empty());
            continue;
        }
        ++taken_count;
        SCOPED_TRACE("definitions " + std::to_string(i));
        ASSERT_NO_FATAL_FAILURE(play(*tiles, 400));
        Oracle_explorer explorer{*tiles};
        explorer.update_definitions();
    }
    EXPECT_GT(taken_count, count / 4);
}

} // namespace power_deluxe::test

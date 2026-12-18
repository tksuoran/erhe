#include "session_fixture.hpp"

#include "vision.hpp"

#include <nlohmann/json.hpp>

#include <algorithm>
#include <array>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <variant>
#include <vector>

namespace hextiles::test {

enum class Raw_player : unsigned int {
    none = 0,
    last // after the clients
};

// The test plays the same commands on a state of its own, which tells what each player must have in its view
class Network_game : public Session_fixture
{
protected:
    void start_game(const Game_parameters& parameters, const int client_count, const Raw_player raw_player = Raw_player::none)
    {
        for (int i = 0; i < client_count; ++i) {
            join("Client " + std::to_string(i + 1));
        }
        if (raw_player == Raw_player::last) {
            raw = &add_raw();
            raw->send(encode(Join_message{.name = "Raw"}));
            ASSERT_TRUE(poll_until([this]() -> bool { return host.get_lobby().player_names.size() == (clients.size() + 2); }));
        }
        const Map map = make_random_game_map(Start::without_city); // land only, so that all units can meet
        ASSERT_EQ(create_game(get_tiles(), map, parameters, host.get_lobby().player_names, truth), Setup_result::ok);
        sessions.push_back(&host);
        for (const std::unique_ptr<Client_session>& client : clients) {
            sessions.push_back(client.get());
        }
        received_events.resize(sessions.size());
        for (std::size_t player = 0; player < sessions.size(); ++player) {
            sessions[player]->set_view_handler(
                [this, player](const Player_view& view) -> void {
                    received_events[player].insert(received_events[player].end(), view.events.begin(), view.events.end());
                }
            );
            sessions[player]->set_result_handler([this](const uint32_t request, const Command_result result) -> void { results.push_back({request, result}); });
        }
        ASSERT_EQ(host.set_game(map, parameters), Host_result::ok);
        ASSERT_EQ(host.start_game(), Host_result::ok);
        ASSERT_TRUE(poll_until([this]() -> bool { return have_all_views({}); }));
    }

    // Each player has the view and the events that make_player_view() gives for the truth
    [[nodiscard]] auto have_all_views(const std::vector<Game_event>& events) -> bool
    {
        for (std::size_t player = 0; player < sessions.size(); ++player) {
            const Player_view* const view = sessions[player]->get_view();
            if (view == nullptr) {
                return false;
            }
            make_player_view(get_tiles(), truth, static_cast<int>(player), events, expected_view);
            if (received_events[player] != expected_view.events) {
                return false;
            }
            expected_view.events = view->events; // those of the last update, which can be older
            if (!(*view == expected_view)) {
                return false;
            }
        }
        return true;
    }

    // Plays one command of the current player on both states
    void play(const Game_command& command)
    {
        const int player = truth.current_player;
        for (std::vector<Known_event>& player_events : received_events) {
            player_events.clear();
        }
        results.clear();
        const Command_result expected = hide_foreign_unit(execute(get_tiles(), truth, player, command, events));
        if (player < static_cast<int>(sessions.size())) {
            const uint32_t request = sessions[player]->send_command(command);
            ASSERT_NE(request, no_request);
            ASSERT_TRUE(poll_until([this]() -> bool { return !results.empty(); }));
            ASSERT_EQ(results.size(), 1u);
            EXPECT_EQ(results[0].request, request);
            ASSERT_EQ(results[0].result, expected) << c_str(results[0].result) << " instead of " << c_str(expected);
            // The player has the effects before the result
            if (expected == Command_result::ok) {
                make_player_view(get_tiles(), truth, player, events, expected_view);
                ASSERT_TRUE(received_events[player] == expected_view.events);
                expected_view.events = sessions[player]->get_view()->events;
                ASSERT_TRUE(*sessions[player]->get_view() == expected_view);
            }
        } else {
            const std::string result = encode(Result_message{.request = ++raw_request, .result = expected});
            raw->send(encode(Command_message{.request = raw_request, .command = command}));
            ASSERT_TRUE(poll_until([this, &result]() -> bool { return raw->received.back() == result; }));
        }
        ASSERT_TRUE(poll_until([this]() -> bool { return have_all_views(events); })) << "the view of a player is not the full view";
        command_count += (expected == Command_result::ok) ? 1 : 0;
    }

    class Request_result
    {
    public:
        uint32_t       request{no_request};
        Command_result result {Command_result::ok};
    };

    Game_state                            truth;
    std::vector<Game_event>               events;   // of the last command
    std::vector<Session*>                 sessions; // of the first players
    Raw_client*                           raw        {nullptr};
    uint32_t                              raw_request{0};
    std::vector<std::vector<Known_event>> received_events;
    std::vector<Request_result>           results;
    Player_view                           expected_view;
    int                                   command_count{0};
};

namespace {

[[nodiscard]] auto make_fast_parameters(const uint64_t seed) -> Game_parameters
{
    Game_parameters parameters = make_random_game_parameters(seed, Start::with_city);
    parameters.protection_turn_count = 0;
    parameters.coastal_city_count    = 0;
    parameters.land_city_count       = 8;
    parameters.production_factor     = 2;
    return parameters;
}

[[nodiscard]] auto find_strongest_player(const Game_state& state) -> int
{
    int strongest = 0;
    for (int player = 1; player < state.get_player_count(); ++player) {
        if (state.get_unit_count(player) > state.get_unit_count(strongest)) {
            strongest = player;
        }
    }
    return strongest;
}

// Cities make only units that can leave them on a map without water, and not so many that rounds get long
[[nodiscard]] auto make_active_command(const Game_state& state, Random& random) -> Game_command
{
    constexpr std::array<unit_t, 5> products{Unit_settler, infantry_unit_type, 7, 11, 13}; // panzer, bombers
    constexpr int                   enough_units = 25;

    Game_command                  command    = make_random_command(state, Start::with_city, random);
    Set_production_command* const production = std::get_if<Set_production_command>(&command);
    if (production != nullptr) {
        const bool has_enough = state.get_unit_count(state.current_player) >= enough_units;
        production->type = has_enough ? Unit_none : products[random.uniform(static_cast<int>(products.size()))];
    }
    return command;
}

// Leaves the cities, which do not repair while they produce, so that the player loses
[[nodiscard]] auto make_losing_command(const Game_state& state, Random& random) -> Game_command
{
    constexpr unit_t slow_product = 10; // fighter

    for (const Unit& unit : state.units) {
        if ((unit.player == state.current_player) && is_city(get_tiles(), unit) && (unit.production != slow_product)) {
            return Set_production_command{.city = unit.id, .type = slow_product};
        }
    }
    const Game_command command  = make_random_command(state, Start::without_city, random);
    const bool         is_taken = std::holds_alternative<Move_command>(command) || std::holds_alternative<Unload_command>(command);
    return is_taken ? command : Game_command{End_round_command{}};
}

}

TEST_F(Network_game, random_games_give_every_player_its_full_view_after_every_command)
{
    constexpr int fair_attempt_count = 1500; // then only the strongest player tries to win
    constexpr int attempt_count      = 40000;

    for (const int client_count : {1, 3}) {
        clients.clear();
        sessions.clear();
        received_events.clear();
        open(Host_settings{});
        command_count = 0;
        ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(uint64_t{40} + static_cast<uint64_t>(client_count)), client_count));
        Random random           {55};
        int    attempt          = 0;
        int    strongest_player = no_player;
        for (; (attempt < attempt_count) && (truth.winner == no_player); ++attempt) {
            if (attempt == fair_attempt_count) {
                strongest_player = find_strongest_player(truth);
            }
            const bool         is_losing = (strongest_player != no_player) && (truth.current_player != strongest_player);
            const Game_command command   = is_losing ? make_losing_command(truth, random) : make_active_command(truth, random);
            ASSERT_NO_FATAL_FAILURE(play(command)) << "attempt " << attempt;
        }
        RecordProperty("attempts_" + std::to_string(client_count), attempt);
        RecordProperty("commands_" + std::to_string(client_count), command_count);
        ASSERT_NE(truth.winner, no_player) << "the game did not end, another seed may";
        for (Session* session : sessions) {
            EXPECT_EQ(session->get_view()->winner, truth.winner);
        }
        ASSERT_NO_FATAL_FAILURE(play(End_round_command{}));
        EXPECT_EQ(results[0].result, Command_result::game_over);
    }
}

TEST_F(Network_game, commands_out_of_turn_and_for_units_of_others)
{
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(1), 1));
    ASSERT_EQ(truth.current_player, 0);
    const Player_view before = *host.get_view();
    ASSERT_NE(clients[0]->send_command(End_round_command{}), no_request);
    ASSERT_TRUE(poll_until([this]() -> bool { return !results.empty(); }));
    EXPECT_EQ(results[0].result, Command_result::not_current_player);
    EXPECT_TRUE(*host.get_view() == before);

    while (truth.current_player == 0) {
        ASSERT_NO_FATAL_FAILURE(play(End_round_command{}));
    }
    const unit_id_t missing = truth.next_unit_id + 5;
    const unit_id_t own     = clients[0]->get_view()->own_units.at(0).id;
    unit_id_t       unseen  = no_unit_id;
    for (const Unit& unit : truth.units) {
        if ((unit.player == 0) && (clients[0]->get_view()->find_enemy_unit(unit.id) == nullptr)) {
            unseen = unit.id;
        }
    }
    ASSERT_NE(unseen, no_unit_id);
    for (const unit_id_t id : {unseen, missing}) {
        const std::vector<Game_command> commands{
            Move_command          {.unit = id},
            Set_production_command{.city = id, .type = 2},
            Capture_command       {.unit = id},
            Rename_city_command   {.city = id, .name = "Mine"},
            Load_command          {.carrier = id, .unit = own},
            Load_command          {.carrier = own, .unit = id},
            Unload_command        {.unit = id}
        };
        for (const Game_command& command : commands) {
            ASSERT_NO_FATAL_FAILURE(play(command));
            EXPECT_EQ(results[0].result, Command_result::no_such_unit);
        }
    }
}

TEST_F(Network_game, what_a_client_is_sent_never_tells_of_units_it_can_not_see)
{
    using Json = nlohmann::json;

    constexpr uint64_t seed   = 8123456789012345678u;
    const std::string  secret = "SECRET CITY";
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(seed), 1, Raw_player::last));
    const int raw_player = 2;

    std::set<unit_id_t> seen_ids; // the enemies the player saw at any time
    std::set<unit_id_t> enemy_ids;
    Player_vision       vision;
    std::size_t         checked_count      = 0;
    int                 view_message_count = 0;
    int                 enemy_count        = 0;
    int                 event_count        = 0;

    Player_view known;  // what the player must have
    Player_view after;
    View_update update;
    make_player_view(get_tiles(), truth, raw_player, {}, known);
    int expected_view_message_count = 1; // the start

    const auto add_seen = [&]() -> void {
        compute_vision(get_tiles(), truth, raw_player, vision);
        seen_ids.insert(vision.enemy_units.begin(), vision.enemy_units.end());
        for (const Unit& unit : truth.units) {
            if (unit.player != raw_player) {
                enemy_ids.insert(unit.id);
            }
        }
        for (const Game_event& event : events) {
            if (event.player == raw_player) {
                continue;
            }
            enemy_ids.insert(event.unit);
            if ((event.seen_by & (1u << static_cast<uint32_t>(raw_player))) != 0u) {
                seen_ids.insert(event.unit);
            }
        }
    };
    const auto get_keys = [](const Json& object) -> std::set<std::string> {
        std::set<std::string> keys;
        for (const auto& item : object.items()) {
            keys.insert(item.key());
        }
        return keys;
    };
    const auto check_messages = [&]() -> void {
        for (; checked_count < raw->received.size(); ++checked_count) {
            const std::string& text = raw->received[checked_count];
            ASSERT_EQ(text.find(secret),               std::string::npos) << text;
            ASSERT_EQ(text.find(std::to_string(seed)), std::string::npos) << text;
            ASSERT_EQ(text.find("seed"),               std::string::npos) << text;
            const Json message = Json::parse(text);
            if (message["type"] != "view") {
                continue;
            }
            ++view_message_count;
            for (const Json& unit : message["own_units"]) {
                ASSERT_EQ(unit["player"], raw_player) << text;
            }
            for (const Json& unit : message["enemy_units"]) {
                ASSERT_EQ(get_keys(unit), (std::set<std::string>{"id", "location", "player", "type"})) << text;
                ASSERT_NE(unit["player"], raw_player);
                ASSERT_TRUE(vision.is_enemy_visible(unit["id"].get<unit_id_t>())) << text;
                ++enemy_count;
            }
            for (const Json& id : message["removed_enemy_units"]) {
                ASSERT_TRUE(seen_ids.contains(id.get<unit_id_t>())) << text;
            }
            for (const Json& event : message["events"]) {
                const unit_id_t id = event["unit"].get<unit_id_t>();
                ++event_count;
                if (id == no_unit_id) {
                    ASSERT_FALSE(event.contains("location")) << text;
                } else {
                    ASSERT_TRUE((event["player"] == raw_player) || seen_ids.contains(id)) << text;
                }
            }
        }
    };

    Random random{66};
    for (int attempt = 0; (attempt < 6000) && (truth.winner == no_player); ++attempt) {
        Game_command command = make_active_command(truth, random);
        // The cities of the others get a name the player must never see
        for (const Unit& unit : truth.units) {
            if ((unit.player == truth.current_player) && (unit.player != raw_player) && is_city(get_tiles(), unit) && (unit.name != secret)) {
                command = Rename_city_command{.city = unit.id, .name = secret};
            }
        }
        ASSERT_NO_FATAL_FAILURE(play(command)) << "attempt " << attempt;
        make_player_view(get_tiles(), truth, raw_player, events, after);
        if (make_view_update(known, after, update) == View_change::changed) {
            ++expected_view_message_count;
            known = after;
        }
        add_seen();
        // The update is on its way when the player did not act itself
        ASSERT_TRUE(
            poll_until(
                [&]() -> bool {
                    return (view_message_count + std::count_if(
                        raw->received.begin() + static_cast<std::ptrdiff_t>(checked_count),
                        raw->received.end(),
                        [](const std::string& text) -> bool { return text.find("\"type\":\"view\"") != std::string::npos; }
                    )) >= expected_view_message_count;
                }
            )
        );
        ASSERT_NO_FATAL_FAILURE(check_messages()) << "attempt " << attempt;
        ASSERT_EQ(view_message_count, expected_view_message_count) << "an update without a change";
    }
    std::vector<unit_id_t> never_seen;
    std::set_difference(enemy_ids.begin(), enemy_ids.end(), seen_ids.begin(), seen_ids.end(), std::back_inserter(never_seen));
    EXPECT_GT(never_seen.size(), 0u);
    EXPECT_GT(enemy_count, 0);
    EXPECT_GT(event_count, 0);
    EXPECT_GT(command_count, view_message_count);
}

} // namespace hextiles::test

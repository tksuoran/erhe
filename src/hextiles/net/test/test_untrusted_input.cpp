#include "definition_hash.hpp"
#include "enemy_memory.hpp"
#include "game_rules.hpp"
#include "player_control.hpp"
#include "player_view.hpp"
#include "session_fixture.hpp"

#include <algorithm>
#include <chrono>
#include <functional>
#include <limits>
#include <string>
#include <utility>
#include <vector>

namespace hextiles::test {

namespace {

[[nodiscard]] auto join_text(const std::string& name) -> std::string
{
    return encode(make_join(name));
}

[[nodiscard]] auto end_round_text() -> std::string
{
    return encode(Command_message{.request = 1, .command = End_round_command{}});
}

}

// Ann plays fair; what others do must not touch her
class Untrusted_input : public Session_fixture
{
protected:
    void SetUp() override
    {
        open(Host_settings{});
        join("Ann");
    }

    void expect_refused(Raw_client& raw_client, const Refusal_reason reason)
    {
        ASSERT_TRUE(poll_until([&raw_client]() -> bool { return raw_client.is_closed(); }));
        ASSERT_TRUE(raw_client.get_refusal().has_value());
        EXPECT_EQ(raw_client.get_refusal().value(), reason) << c_str(raw_client.get_refusal().value());
        EXPECT_NE(clients[0]->get_session_state(), Session_state::closed);
    }

    [[nodiscard]] auto add_joined_raw(const std::string& name) -> Raw_client&
    {
        Raw_client& raw_client = add_raw();
        raw_client.send(join_text(name));
        EXPECT_TRUE(poll_until([&raw_client]() -> bool { return raw_client.received.size() >= 2; })); // welcome and lobby
        return raw_client;
    }

    void start_game()
    {
        start(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city));
    }

    // Ann's command goes through as ever
    void expect_ann_is_served()
    {
        std::vector<Command_result> results;
        clients[0]->set_result_handler([&results](uint32_t, const Command_result result) -> void { results.push_back(result); });
        ASSERT_NE(clients[0]->send_command(End_round_command{}), no_request);
        ASSERT_TRUE(poll_until([&results]() -> bool { return !results.empty(); }));
        clients[0]->set_result_handler({});
        EXPECT_EQ(results[0], Command_result::not_current_player);
    }
};

TEST_F(Untrusted_input, a_message_before_joining_that_is_not_a_valid_join_is_refused)
{
    const std::vector<std::pair<std::string, Refusal_reason>> cases{
        {"hello",                                                                        Refusal_reason::bad_message},
        {"",                                                                             Refusal_reason::bad_message},
        {"{\"type\":\"join\"",                                                           Refusal_reason::bad_message},
        {R"({"type":"join","version":"1","name":"Bob"})",                                Refusal_reason::bad_message},
        {R"({"type":"join","version":133456789012345678901234567890,"name":"Bob"})",     Refusal_reason::bad_message},
        {std::string(4000, '['),                                                         Refusal_reason::bad_message},
        {std::string(1024 * 1024, '['),                                                  Refusal_reason::bad_message},
        {join_text(std::string(5000, 'x')),                                              Refusal_reason::bad_message},
        {join_text(std::string(4 * 1024 * 1024 - 200, 'x')),                             Refusal_reason::bad_message},
        {encode(Welcome_message{.token = make_test_token()}),                                          Refusal_reason::bad_message},
        {encode(Join_message{.version = protocol_version + 1, .name = "Bob"}),           Refusal_reason::wrong_version},
        {encode(Join_message{.version = 0, .name = "Ann"}),                              Refusal_reason::wrong_version},
        {join_text(""),                                                                  Refusal_reason::bad_name},
        {join_text("a\tb"),                                                              Refusal_reason::bad_name},
        {join_text(std::string(33, 'x')),                                                Refusal_reason::bad_name},
        {join_text("Ann"),                                                               Refusal_reason::name_taken},
        {R"({"type":"join","version":20,"style":"","style_display":0,"definition_hash":5,"name":"Bob","kind":3})",     Refusal_reason::bad_message},
        {end_round_text(),                                                               Refusal_reason::not_joined},
        {encode(Note_message{.text = "Hello"}),                                          Refusal_reason::not_joined}
    };
    for (const std::pair<std::string, Refusal_reason>& item : cases) {
        Raw_client& raw_client = add_raw();
        raw_client.send(item.first);
        ASSERT_NO_FATAL_FAILURE(expect_refused(raw_client, item.second)) << item.first.substr(0, 100);
    }
    EXPECT_EQ(host.get_lobby().player_names.size(), 2u);
}

TEST_F(Untrusted_input, what_a_player_may_not_do_in_the_lobby)
{
    Raw_client& impatient = add_joined_raw("Bob");
    impatient.send(end_round_text());
    expect_refused(impatient, Refusal_reason::game_not_running);
    Raw_client& talkative = add_joined_raw("Bob");
    talkative.send(encode(Note_message{.text = "Hello"}));
    expect_refused(talkative, Refusal_reason::game_not_running);
    Raw_client& forgetful = add_joined_raw("Bob");
    forgetful.send(join_text("Cid"));
    expect_refused(forgetful, Refusal_reason::already_joined);
    EXPECT_TRUE(poll_until([this]() -> bool { return host.get_lobby().player_names == std::vector<std::string>{"Host", "Ann"}; }));
}

TEST_F(Untrusted_input, a_refused_message_is_the_last_one_that_is_read)
{
    Raw_client& raw_client = add_raw();
    raw_client.send("?");
    raw_client.send(join_text("Bob"));
    expect_refused(raw_client, Refusal_reason::bad_message);
    EXPECT_EQ(host.get_lobby().player_names.size(), 2u);
}

TEST_F(Untrusted_input, a_bad_message_in_the_game_ends_only_the_connection_of_its_sender)
{
    Raw_client& raw_client = add_joined_raw("Bob");
    start_game();
    raw_client.send(R"({"type":"command","request":1,"command":{"name":"move","unit":1,"target":[99999,0]}})");
    expect_refused(raw_client, Refusal_reason::bad_message);
    expect_ann_is_served();
}

TEST_F(Untrusted_input, commands_with_any_values_get_a_result_and_change_nothing)
{
    Raw_client& raw_client = add_joined_raw("Bob");
    start_game();
    ASSERT_TRUE(poll_until([this, &raw_client]() -> bool { return raw_client.received.size() >= 4; })); // game_start and view

    const std::vector<Game_command> commands{
        End_round_command{},
        Move_command{},
        Move_command{.unit = 4294967295u, .target = Tile_coordinate{-32768, 32767}},
        Set_production_command{.city = 1, .type = 2147483647},
        Set_production_command{.city = 1, .type = -2147483647},
        Capture_command{.unit = 1, .name = std::string(3000, 'x')},
        Rename_city_command{.city = 1, .name = std::string(3000, 'x')},
        Load_command{.carrier = 1, .unit = 1},
        Unload_command{.unit = 1, .target = Tile_coordinate{-1, -1}}
    };
    const Player_view before = *host.get_view();
    raw_client.received.clear();
    for (std::size_t i = 0; i < commands.size(); ++i) {
        raw_client.send(encode(Command_message{.request = static_cast<uint32_t>(i), .command = commands[i]}));
    }
    ASSERT_TRUE(poll_until([&raw_client, &commands]() -> bool { return raw_client.received.size() == commands.size(); }));
    for (std::size_t i = 0; i < commands.size(); ++i) {
        // It is the turn of the host
        EXPECT_EQ(raw_client.received[i], encode(Result_message{.request = static_cast<uint32_t>(i), .result = Command_result::not_current_player}));
    }
    EXPECT_TRUE(*host.get_view() == before);
    expect_ann_is_served();
}

TEST_F(Untrusted_input, a_flood_of_messages_ends_the_connection)
{
    Raw_client& raw_client = add_joined_raw("Bob");
    start_game();
    for (int i = 0; i < 2000; ++i) {
        raw_client.send(end_round_text());
    }
    expect_refused(raw_client, Refusal_reason::too_many_messages);
    expect_ann_is_served();
}

TEST_F(Untrusted_input, a_note_that_is_too_long_or_no_text_ends_the_connection)
{
    const std::vector<std::string> texts{
        encode(Note_message{.text = ""}),
        encode(Note_message{.text = std::string(max_note_length + 1, 'x')}),
        encode(Note_message{.text = "a\x1b[2J"}),
        "{\"type\":\"note\",\"text\":\"\xff\"}",
        R"({"type":"note","text":["Hello"]})"
    };
    std::vector<Raw_client*> writers;
    for (std::size_t i = 0; i < 2; ++i) {
        writers.push_back(&add_joined_raw("Bob " + std::to_string(i)));
    }
    start_game();
    // Each message needs a connection of its own, so the writers come back
    std::vector<std::string> tokens;
    for (const Raw_client* const writer : writers) {
        tokens.push_back(std::get<Welcome_message>(decode_host_message(writer->received.front()).value()).token);
    }
    for (std::size_t i = 0; i < texts.size(); ++i) {
        const std::size_t seat = i % writers.size();
        writers[seat]->send(texts[i]);
        ASSERT_NO_FATAL_FAILURE(expect_refused(*writers[seat], Refusal_reason::bad_message)) << texts[i].substr(0, 100);
        Raw_client& next = add_raw();
        next.send(encode(make_rejoin(tokens[seat])));
        ASSERT_TRUE(poll_until([&next]() -> bool { return next.received.size() >= 2; }));
        writers[seat] = &next;
    }
    expect_ann_is_served();
}

TEST_F(Untrusted_input, a_player_who_does_not_read_is_dropped_when_its_queue_is_full)
{
    const Raw_client& sleeper = add_joined_raw("Bob");
    const Map         map     = make_random_game_map(Start::with_city);
    Game_parameters   parameters = make_random_game_parameters(1, Start::with_city);
    // Every change goes to all in the lobby; some of it stays in the buffers of the system
    constexpr int change_count = 200000;
    int           change       = 0;
    for (; (change < change_count) && (host.get_lobby().player_names.size() == 3u); ++change) {
        parameters.land_city_count = change % max_city_count;
        ASSERT_EQ(host.set_game(map, parameters), Host_result::ok);
        host.poll(0);
        clients[0]->poll(0);
    }
    EXPECT_LT(change, change_count);
    EXPECT_FALSE(sleeper.is_closed()); // it has not looked
    EXPECT_TRUE(poll_until([this]() -> bool { return clients[0]->get_lobby() == host.get_lobby(); }));
    start_game();
    expect_ann_is_served();
}

TEST_F(Untrusted_input, connections_that_do_not_join_are_limited_in_number_and_time)
{
    open(Host_settings{.waiting_limit = 2, .join_timeout = std::chrono::hours{1}});
    clients.clear();
    join("Ann"); // a player does not count
    Raw_client& first  = add_raw();
    Raw_client& second = add_raw();
    Raw_client& third  = add_raw();
    expect_refused(third, Refusal_reason::too_many_connections);
    EXPECT_FALSE(first.is_closed());
    EXPECT_FALSE(second.is_closed());
    first.disconnect();
    ASSERT_TRUE(poll_until([&first]() -> bool { return first.is_closed(); }));
    join("Bob");

    open(Host_settings{.join_timeout = std::chrono::milliseconds{20}});
    clients.clear();
    join("Ann");
    expect_refused(add_raw(), Refusal_reason::join_timeout);
}

TEST_F(Untrusted_input, the_host_waits_for_a_player_who_vanished_and_serves_the_others)
{
    Raw_client& raw_client = add_joined_raw("Bob");
    start_game();
    std::vector<Command_result> results;
    host.set_result_handler([&results](uint32_t, const Command_result result) -> void { results.push_back(result); });
    clients[0]->set_result_handler([&results](uint32_t, const Command_result result) -> void { results.push_back(result); });
    const auto end_turn = [this, &results](Session& session) -> void {
        const int player = session.get_player();
        while (session.get_view()->current_player == player) {
            results.clear();
            ASSERT_NE(session.send_command(End_round_command{}), no_request);
            ASSERT_TRUE(poll_until([&results]() -> bool { return !results.empty(); }));
            ASSERT_EQ(results[0], Command_result::ok);
        }
    };
    raw_client.disconnect();
    ASSERT_TRUE(poll_until([&raw_client]() -> bool { return raw_client.is_closed(); }));
    end_turn(host);
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_view()->current_player == 1; }));
    end_turn(*clients[0]);
    ASSERT_TRUE(poll_until([this]() -> bool { return host.get_view()->current_player == 2; }));

    // The turn of Bob stays; nobody can act for him
    for (Session* session : {static_cast<Session*>(&host), static_cast<Session*>(clients[0].get())}) {
        results.clear();
        ASSERT_NE(session->send_command(End_round_command{}), no_request);
        ASSERT_TRUE(poll_until([&results]() -> bool { return !results.empty(); }));
        EXPECT_EQ(results[0], Command_result::not_current_player);
    }
    EXPECT_EQ(host.get_view()->current_player, 2);
    EXPECT_EQ(host.get_view()->players.size(), 3u);
}

TEST_F(Untrusted_input, a_client_refuses_a_host_that_sends_something_else)
{
    const std::string lobby = encode(Lobby_message{.player = 1, .lobby = Lobby_state{.player_names = {"Host", "Bob"}, .player_kinds = {Seat_kind::human, Seat_kind::human}}});
    const std::string start_text = encode(Game_start_message{.player = 1, .map_width = 4, .map_height = 4, .parameters = make_test_parameters(), .player_names = {"Host", "Bob"}, .player_kinds = {Seat_kind::human, Seat_kind::human}});
    const std::vector<std::vector<std::string>> cases{
        {"hello"},
        {lobby},                                                          // without a welcome
        {encode(Welcome_message{.token = make_test_token()}), start_text},              // without a lobby
        {encode(Welcome_message{.token = make_test_token()}), lobby, encode(View_update{})},
        {encode(Welcome_message{.token = make_test_token()}), lobby, start_text, encode(View_update{.shown = {Tile_coordinate{4, 0}}})},
        {encode(Welcome_message{.token = make_test_token()}), lobby, start_text, encode(Result_message{.request = 5})},
        {encode(Welcome_message{.token = make_test_token()}), lobby, start_text, encode(View_update{.turn = 0})},
        {encode(Welcome_message{.token = make_test_token()}), lobby, start_text, encode(View_update{.own_units = {Unit{.id = 1, .player = 1, .type = 2, .carrier = 7}}})},
        {encode(Welcome_message{.token = make_test_token()}), lobby, start_text, encode(Away_message{.away_players = {2}})}, // has two players
        {encode(Welcome_message{.token = make_test_token()}), lobby, encode(Away_message{.away_players = {1}})},
        {encode(Welcome_message{.token = make_test_token()}), lobby, encode(Turn_limit_message{.seconds_left = 5})},              // not playing
        {encode(Welcome_message{.token = make_test_token()}), encode(Definitions_message{.definition_hash = get_definition_hash(get_tiles()), .texts = get_tiles().get_definition_texts()})}, // too late
        {R"({"type":"definitions","definition_hash":5})"},
        {R"({"type":"definitions","definition_hash":5,"definitions":[7]})"},
        {R"({"type":"definitions","definition_hash":5,"definitions":[{"name":"unit_types_v2.json","text":7}]})"},
        {encode(Definitions_message{.definition_hash = 5, .texts = std::vector<Definition_text>(17)})},
        {encode(Welcome_message{.token = make_test_token()}), lobby, start_text, R"({"type":"turn_limit","seconds_left":-2})"},
        {encode(Welcome_message{.token = make_test_token()}), lobby, start_text, R"({"type":"turn_limit","seconds_left":86401})"}
    };
    for (const std::vector<std::string>& messages : cases) {
        host.close();
        ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_session_state() == Session_state::closed; }));
        erhe::net::Server server;
        server.set_connected_handler(
            [&server, &messages](const erhe::net::Connection_id connection, const std::string&) -> void {
                for (const std::string& message : messages) {
                    server.send(connection, message);
                }
            }
        );
        ASSERT_TRUE(server.listen("127.0.0.1", port));
        Client_session client{get_shared_tiles()};
        ASSERT_TRUE(client.connect("127.0.0.1", port, "Bob"));
        ASSERT_TRUE(
            poll_until(
                [&server, &client]() -> bool {
                    server.poll(0);
                    client.poll(0);
                    return client.get_session_state() == Session_state::closed;
                }
            )
        );
        EXPECT_EQ(client.get_end(), Session_end::bad_host) << messages.back();
    }
}

// The list of what is refused in them is in the tests of the definitions
TEST_F(Untrusted_input, a_client_tells_why_it_can_not_use_the_definitions_of_a_host)
{
    const std::vector<Definition_text> shipped = get_tiles().get_definition_texts();
    Tiles                              broken  = get_tiles();
    broken.get_unit_type(infantry_unit_type).battle_type = 77;
    const std::vector<std::pair<Definitions_message, std::string>> cases{
        {Definitions_message{.definition_hash = 5, .texts = {}}, "is missing"},
        {Definitions_message{.definition_hash = 5, .texts = shipped}, "not those that it announced"},
        {Definitions_message{.definition_hash = get_definition_hash(broken), .texts = broken.get_definition_texts()}, "unit_types_v2.json: unit type 2 (Infantry): battle_type is 77"}
    };
    host.close();
    for (const std::pair<Definitions_message, std::string>& broken_case : cases) {
        erhe::net::Server server;
        server.set_connected_handler(
            [&server, &broken_case](const erhe::net::Connection_id connection, const std::string&) -> void { server.send(connection, encode(broken_case.first)); }
        );
        ASSERT_TRUE(server.listen("127.0.0.1", port));
        Client_session client{get_shared_tiles()};
        ASSERT_TRUE(client.connect("127.0.0.1", port, "Bob"));
        ASSERT_TRUE(
            poll_until(
                [&server, &client]() -> bool {
                    server.poll(0);
                    client.poll(0);
                    return client.get_session_state() == Session_state::closed;
                }
            )
        );
        EXPECT_EQ(client.get_end(), Session_end::bad_definitions);
        EXPECT_NE(std::string{client.get_end_text()}.find(broken_case.second), std::string::npos) << client.get_end_text();
        EXPECT_EQ(client.get_tiles(), get_shared_tiles());
        EXPECT_FALSE(client.has_own_definitions());
    }
}

// What a host can send to a client that plays with a Player_control
class Host_values : public testing::Test
{
protected:
    // Own infantry (unit 1) at 1,1 and an enemy infantry (unit 2) at 1,2
    void connect(const Public_parameters& parameters, const int technology)
    {
        const Lobby_state lobby{.player_names = {"Host", "Bob"}, .player_kinds = {Seat_kind::human, Seat_kind::human}};
        const Game_start_message game_start{
            .player = 1, .map_width = 4, .map_height = 4, .parameters = parameters, .player_names = lobby.player_names, .player_kinds = lobby.player_kinds
        };
        const View_update view{
            .turn        = 1,
            .current_player = 1,
            .technology  = technology,
            .shown       = {Tile_coordinate{1, 1}, Tile_coordinate{1, 2}},
            .own_units   = {Unit{.id = 1, .player = 1, .type = infantry_unit_type, .location = Tile_coordinate{1, 1}, .hit_points = 1}},
            .enemy_units = {Enemy_unit{.id = 2, .player = 0, .type = infantry_unit_type, .location = Tile_coordinate{1, 2}}}
        };
        const std::vector<std::string> messages{
            encode(Welcome_message{.token = make_test_token()}), encode(Lobby_message{.player = 1, .lobby = lobby}), encode(game_start), encode(view)
        };
        server.set_connected_handler(
            [this, messages](const erhe::net::Connection_id new_connection, const std::string&) -> void {
                connection = new_connection;
                for (const std::string& message : messages) {
                    server.send(connection, message);
                }
            }
        );
        int port = 0;
        for (int candidate = 47000; (candidate < 47200) && (port == 0); ++candidate) {
            port = server.listen("127.0.0.1", candidate) ? candidate : 0;
        }
        ASSERT_NE(port, 0);
        control.set_session(&client);
        ASSERT_TRUE(client.connect("127.0.0.1", port, "Bob"));
        ASSERT_TRUE(poll_until([this]() -> bool { return (control.get_view() != nullptr) || is_closed(); }));
    }

    [[nodiscard]] auto is_closed() const -> bool
    {
        return client.get_session_state() == Session_state::closed;
    }

    [[nodiscard]] auto poll_until(const std::function<bool()>& condition) -> bool
    {
        const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds{20};
        while (!condition() && (std::chrono::steady_clock::now() < deadline)) {
            server.poll(0);
            client.poll(0);
        }
        return condition();
    }

    // The next view, with an event that tells of damage to the enemy unit
    void send_damage(const int amount, const int turn)
    {
        const View_update update{
            .turn           = turn,
            .current_player = 1,
            .events         = {Known_event{.type = Event_type::unit_damaged, .player = 0, .unit = 2, .unit_type = infantry_unit_type, .location = Tile_coordinate{1, 2}, .amount = amount}}
        };
        ASSERT_EQ(server.send(connection, encode(update)), erhe::net::Send_result::queued);
        ASSERT_TRUE(poll_until([this, turn]() -> bool { return is_closed() || (control.get_view()->turn == turn); }));
    }

    void TearDown() override
    {
        control.set_session(nullptr);
    }

    static constexpr Public_parameters fair_parameters{
        .coastal_city_count = 1, .land_city_count = 1, .minimum_city_distance = 1, .starting_city_count = 1, .technology_factor = 10, .production_factor = 10
    };

    erhe::net::Server        server;
    erhe::net::Connection_id connection{};
    Client_session           client{get_shared_tiles()};
    Player_control           control;
};

TEST_F(Host_values, damage_below_zero_does_not_decide_the_size_of_a_buffer)
{
    ASSERT_NO_FATAL_FAILURE(connect(fair_parameters, 0));
    ASSERT_FALSE(is_closed());
    const int full = get_tiles().get_unit_type(infantry_unit_type).hit_points;
    ASSERT_NO_FATAL_FAILURE(send_damage(-2'000'000, 2)); // a small one, so that the test can go on
    if (is_closed()) {
        return; // refused, as it has to be
    }
    ADD_FAILURE() << "damage below zero was taken";
    EXPECT_LE(control.get_enemy_memory().get_hit_points(get_tiles(), 2, infantry_unit_type), full);
    control.select_unit(1);
    const std::chrono::steady_clock::time_point start = std::chrono::steady_clock::now();
    control.set_pointed_hex(Tile_coordinate{1, 2});
    const std::chrono::duration<double> time = std::chrono::steady_clock::now() - start;
    ASSERT_NE(control.get_attack_odds(), nullptr);
    GTEST_LOG_(INFO) << "the odds took " << time.count() << " s, for a defender of " << control.get_attack_odds()->duel.defender.hit_points << " hit points";
    EXPECT_LE(control.get_attack_odds()->duel.defender.hit_points, full);
}

TEST_F(Host_values, damage_does_not_overflow)
{
    ASSERT_NO_FATAL_FAILURE(connect(fair_parameters, 0));
    ASSERT_NO_FATAL_FAILURE(send_damage(std::numeric_limits<int>::max(), 2));
    if (!is_closed()) {
        ASSERT_NO_FATAL_FAILURE(send_damage(std::numeric_limits<int>::max(), 3)); // UBSan: signed integer overflow
    }
    EXPECT_TRUE(is_closed());
}

TEST_F(Host_values, parameters_out_of_range_are_refused)
{
    Public_parameters parameters = fair_parameters;
    parameters.production_factor = std::numeric_limits<int>::max();
    parameters.technology_factor = std::numeric_limits<int>::max();
    ASSERT_NO_FATAL_FAILURE(connect(parameters, std::numeric_limits<int>::max()));
    EXPECT_TRUE(is_closed());
    if (!is_closed()) {
        // What the windows and the texts of an agent call; UBSan: signed integer overflow
        const Player_view& view = *control.get_view();
        static_cast<void>(get_usable_technology(view.technology, view.parameters.technology_factor));
        static_cast<void>(get_production_time(get_tiles(), get_tiles().get_city_unit_type(4), infantry_unit_type, view.parameters.production_factor, 0));
    }
}

TEST_F(Host_values, a_client_keeps_no_more_messages_than_a_game_can_have)
{
    ASSERT_NO_FATAL_FAILURE(connect(fair_parameters, 0));
    constexpr int batch_size    = static_cast<int>(max_resent_messages);
    constexpr int message_limit = 2 * max_game_message_count; // of two players
    for (int first = 1; first <= (message_limit + 1); first += batch_size) {
        std::vector<Player_message> batch;
        for (int i = 0; i < batch_size; ++i) {
            batch.push_back(Player_message{.number = first + i, .sender = 0, .receiver = 1, .turn = 1, .text = std::string(200, 'x')});
        }
        const std::size_t count = static_cast<std::size_t>(first + batch_size - 1);
        ASSERT_EQ(server.send(connection, encode(Player_messages_message{.messages = batch})), erhe::net::Send_result::queued);
        ASSERT_TRUE(poll_until([this, count]() -> bool { return is_closed() || (client.get_messages().size() >= count); }));
        EXPECT_EQ(is_closed(), first > message_limit) << first;
    }
    EXPECT_EQ(client.get_messages().size(), static_cast<std::size_t>(message_limit));
    EXPECT_EQ(client.get_end(), Session_end::bad_host);
}

TEST_F(Host_values, the_numbers_of_messages_rise)
{
    const auto make_message = [](const int number) -> Player_message { return Player_message{.number = number, .sender = 0, .receiver = 1, .turn = 1, .text = "x"}; };
    ASSERT_NO_FATAL_FAILURE(connect(fair_parameters, 0));
    ASSERT_EQ(server.send(connection, encode(Player_messages_message{.messages = {make_message(5), make_message(7)}})), erhe::net::Send_result::queued);
    ASSERT_TRUE(poll_until([this]() -> bool { return is_closed() || (client.get_messages().size() == 2); }));
    ASSERT_FALSE(is_closed());
    ASSERT_EQ(server.send(connection, encode(Player_messages_message{.messages = {make_message(8), make_message(8)}})), erhe::net::Send_result::queued);
    ASSERT_TRUE(poll_until([this]() -> bool { return is_closed() || (client.get_messages().size() > 2); }));
    EXPECT_TRUE(is_closed());
    EXPECT_EQ(client.get_messages().size(), 2u);
}

TEST_F(Host_values, a_view_has_no_more_enemy_units_than_a_game_can_have)
{
    ASSERT_NO_FATAL_FAILURE(connect(fair_parameters, 0));
    View_update update{.turn = 2, .current_player = 1};
    for (int i = 0; i < 20000; ++i) {
        update.enemy_units.push_back(Enemy_unit{.id = static_cast<unit_id_t>(10 + i), .player = 0, .type = infantry_unit_type, .location = Tile_coordinate{1, 2}});
    }
    ASSERT_EQ(server.send(connection, encode(update)), erhe::net::Send_result::queued);
    ASSERT_TRUE(poll_until([this]() -> bool { return is_closed() || (control.get_view()->turn == 2); }));
    EXPECT_TRUE(is_closed());
    EXPECT_LE(control.get_view()->enemy_units.size(), static_cast<std::size_t>(max_unit_count));
}

} // namespace hextiles::test

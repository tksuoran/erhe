#include "network_game_fixture.hpp"

#include "erhe_net/server.hpp"

#include <algorithm>
#include <chrono>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace hextiles::test {

class Rejoin : public Network_game
{
protected:
    // Client i is player i + 1
    void start_with(const int client_count)
    {
        ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(1), client_count));
    }

    void lose(const int player)
    {
        Session* const session = sessions[player];
        session->close();
        set_session(player, nullptr);
        ASSERT_TRUE(poll_until([this, player]() -> bool { return host.is_away(player); }));
    }

    void come_back(const int player, const std::string& token)
    {
        Client_session& client = add_rejoin(token);
        set_session(player, &client);
        ASSERT_TRUE(poll_until([this, player]() -> bool { return has_true_view(player) && !host.is_away(player); })) << c_str(client.get_refusal());
        EXPECT_EQ(client.get_player(), player);
    }

    void expect_refused(const std::string& text, const Refusal_reason reason)
    {
        Raw_client& raw_client = add_raw();
        raw_client.send(text);
        ASSERT_TRUE(poll_until([&raw_client]() -> bool { return raw_client.is_closed(); }));
        ASSERT_TRUE(raw_client.get_refusal().has_value());
        EXPECT_EQ(raw_client.get_refusal().value(), reason) << c_str(raw_client.get_refusal().value());
        EXPECT_EQ(raw_client.received.size(), 1u) << "the host told more than the refusal";
    }
};

TEST_F(Rejoin, on_the_own_turn_the_game_waits_and_goes_on)
{
    ASSERT_NO_FATAL_FAILURE(start_with(2));
    int host_notice_count   = 0;
    int client_notice_count = 0;
    host       .set_away_handler([&host_notice_count  ](std::span<const int>) -> void { ++host_notice_count;   });
    clients[1]->set_away_handler([&client_notice_count](std::span<const int>) -> void { ++client_notice_count; });
    ASSERT_NO_FATAL_FAILURE(end_turn());
    ASSERT_EQ(truth.current_player, 1);
    const std::string token = clients[0]->get_token();
    ASSERT_NO_FATAL_FAILURE(lose(1));
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[1]->is_away(1); }));
    EXPECT_EQ(host_notice_count,   1);
    EXPECT_EQ(client_notice_count, 1);

    // Nobody can go on
    ASSERT_NO_FATAL_FAILURE(play(0, End_round_command{}));
    EXPECT_EQ(results[0].result, Command_result::not_current_player);
    ASSERT_NO_FATAL_FAILURE(play(2, End_round_command{}));
    EXPECT_EQ(results[0].result, Command_result::not_current_player);

    ASSERT_NO_FATAL_FAILURE(come_back(1, token));
    ASSERT_TRUE(poll_until([this]() -> bool { return !clients[1]->is_away(1); }));
    EXPECT_TRUE(clients.back()->get_away_players().empty());
    EXPECT_EQ(clients.back()->get_token(), token);
    EXPECT_EQ(host_notice_count,   2);
    EXPECT_EQ(client_notice_count, 2);
    for (int i = 0; i < 4; ++i) {
        ASSERT_NO_FATAL_FAILURE(end_turn());
    }
}

TEST_F(Rejoin, on_the_turn_of_another_the_news_are_told)
{
    ASSERT_NO_FATAL_FAILURE(start_with(3));
    const std::string first_token  = clients[0]->get_token();
    const std::string second_token = clients[1]->get_token();
    ASSERT_NE(first_token, second_token);
    ASSERT_NO_FATAL_FAILURE(lose(1));
    ASSERT_NO_FATAL_FAILURE(lose(2));
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[2]->get_away_players().size() == 2; }));

    ASSERT_NO_FATAL_FAILURE(play(0, Move_command{.unit = truth.units[1].id, .target = truth.map.neighbor(truth.units[1].location, direction_north)}));
    ASSERT_NO_FATAL_FAILURE(play(3, Resign_command{}));
    ASSERT_NO_FATAL_FAILURE(play(0, End_round_command{}));
    ASSERT_NO_FATAL_FAILURE(come_back(1, first_token));
    ASSERT_TRUE(poll_until([this]() -> bool { return clients.back()->get_away_players().size() == 1; }));
    EXPECT_TRUE(clients.back()->is_away(2));
    const bool has_news = std::any_of(
        received_events[1].begin(),
        received_events[1].end(),
        [](const Known_event& event) -> bool { return (event.type == Event_type::player_eliminated) && (event.player == 3); }
    );
    EXPECT_TRUE(has_news);
    EXPECT_TRUE(sessions[1]->get_view()->players[3].eliminated);

    ASSERT_NO_FATAL_FAILURE(come_back(2, second_token));
    EXPECT_FALSE(received_events[2].empty());
}

TEST_F(Rejoin, a_connection_that_still_looks_open_is_replaced)
{
    ASSERT_NO_FATAL_FAILURE(start_with(2));
    ASSERT_NO_FATAL_FAILURE(end_turn());
    // Nobody polls the old client from here on, but the command is on its way
    const std::unique_ptr<Client_session> old_client = std::move(clients[0]);
    clients.erase(clients.begin());
    set_session(1, nullptr);
    old_client->set_view_handler({});
    old_client->set_result_handler({});
    ASSERT_NE(old_client->send_command(End_round_command{}), no_request);
    old_client->poll(0);
    ASSERT_EQ(truth.current_player, 1);
    ASSERT_EQ(execute(get_tiles(), truth, 1, End_round_command{}, events), Command_result::ok); // once

    int notice_count = 0;
    host.set_away_handler([&notice_count](std::span<const int>) -> void { ++notice_count; });
    ASSERT_NO_FATAL_FAILURE(come_back(1, old_client->get_token()));
    EXPECT_EQ(notice_count, 0); // it was never away

    // What the old one still sends is not read
    static_cast<void>(old_client->send_command(Resign_command{}));
    ASSERT_TRUE(
        poll_until(
            [&old_client]() -> bool {
                old_client->poll(0);
                return old_client->get_session_state() == Session_state::closed;
            }
        )
    );
    EXPECT_EQ(old_client->get_end(),     Session_end::refused);
    EXPECT_EQ(old_client->get_refusal(), Refusal_reason::replaced);
    EXPECT_FALSE(host.is_away(1));
    for (int i = 0; i < 3; ++i) {
        ASSERT_NO_FATAL_FAILURE(end_turn());
    }
    EXPECT_FALSE(truth.players[1].eliminated);
}

TEST_F(Rejoin, commands_without_a_result_do_not_block_the_next_connection)
{
    ASSERT_NO_FATAL_FAILURE(start_with(1));
    Client_session& client = *clients[0];
    for (int i = 0; i < max_pending_commands; ++i) {
        ASSERT_NE(client.send_command(End_round_command{}), no_request); // refused, the host plays
    }
    EXPECT_EQ(client.send_command(End_round_command{}), no_request);
    ASSERT_TRUE(client.rejoin("127.0.0.1", port, std::string{client.get_token()}));
    EXPECT_EQ(client.get_view(), nullptr);
    ASSERT_TRUE(poll_until([this, &client]() -> bool { return (client.get_session_state() == Session_state::playing) && has_true_view(1); }));
    ASSERT_NO_FATAL_FAILURE(play(1, End_round_command{})); // one result, for this command
    EXPECT_EQ(results[0].result, Command_result::not_current_player);
}

TEST_F(Rejoin, a_token_that_is_not_valid_tells_nothing)
{
    ASSERT_NO_FATAL_FAILURE(join("Ann"));
    const std::string token = clients[0]->get_token();
    ASSERT_NO_FATAL_FAILURE(expect_refused(encode(make_rejoin(token)), Refusal_reason::bad_token)); // in the lobby
    clients.clear();
    ASSERT_TRUE(poll_until([this]() -> bool { return host.get_lobby().player_names.size() == 1; }));
    ASSERT_NO_FATAL_FAILURE(start_with(1));
    const std::string valid_token   = clients[0]->get_token();
    std::string       changed_token = valid_token;
    changed_token.back() = (changed_token.back() == '0') ? '1' : '0';
    const std::vector<std::string> bad_tokens{
        "", "0", token, changed_token, valid_token + "0", valid_token.substr(1), std::string(3000, '0')
    };
    for (const std::string& bad_token : bad_tokens) {
        ASSERT_NO_FATAL_FAILURE(expect_refused(encode(make_rejoin(bad_token)), Refusal_reason::bad_token)) << bad_token.size();
    }
    Rejoin_message other_version = make_rejoin(valid_token);
    other_version.version = protocol_version + 1;
    ASSERT_NO_FATAL_FAILURE(expect_refused(encode(other_version), Refusal_reason::wrong_version));
    ASSERT_NO_FATAL_FAILURE(expect_refused(encode(Alive_message{}), Refusal_reason::not_joined));
    ASSERT_NO_FATAL_FAILURE(play(1, End_round_command{})); // the owner of the token is served as ever
}

TEST_F(Rejoin, one_connection_has_one_player)
{
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(1), 1, Raw_player::last));
    raw->send(encode(make_rejoin(clients[0]->get_token())));
    ASSERT_TRUE(poll_until([this]() -> bool { return raw->is_closed(); }));
    EXPECT_EQ(raw->get_refusal().value(), Refusal_reason::already_joined);
    EXPECT_FALSE(host.is_away(1));
}

TEST_F(Rejoin, a_player_who_is_out_can_look_on)
{
    ASSERT_NO_FATAL_FAILURE(start_with(2));
    const std::string token = clients[0]->get_token();
    ASSERT_NO_FATAL_FAILURE(play(1, Resign_command{}));
    ASSERT_NO_FATAL_FAILURE(lose(1));
    ASSERT_NO_FATAL_FAILURE(end_turn());
    ASSERT_NO_FATAL_FAILURE(come_back(1, token));
    EXPECT_TRUE(sessions[1]->get_view()->own_units.empty());
    EXPECT_TRUE(sessions[1]->get_view()->players[1].eliminated);
    ASSERT_NO_FATAL_FAILURE(play(1, Resign_command{}));
    EXPECT_EQ(results[0].result, Command_result::player_is_out);
    ASSERT_NO_FATAL_FAILURE(end_turn());
}

TEST_F(Rejoin, the_host_resigns_only_a_player_who_is_away)
{
    EXPECT_EQ(host.resign_away_player(1), Host_result::not_playing);
    ASSERT_NO_FATAL_FAILURE(start_with(2));
    const std::string token = clients[0]->get_token();
    for (const int player : {-1, 0, 1, 2, 3}) {
        EXPECT_EQ(host.resign_away_player(player), Host_result::player_not_away);
    }
    ASSERT_NO_FATAL_FAILURE(end_turn());
    ASSERT_NO_FATAL_FAILURE(lose(1));
    ASSERT_EQ(host.resign_away_player(1), Host_result::ok);
    ASSERT_EQ(host.resign_away_player(1), Host_result::ok); // the second one finds nothing to do
    ASSERT_EQ(execute(get_tiles(), truth, 1, Resign_command{}, events), Command_result::ok);
    for (std::vector<Known_event>& player_events : received_events) {
        player_events.clear();
    }
    ASSERT_TRUE(poll_until([this]() -> bool { return have_all_views(events); }));
    EXPECT_EQ(truth.current_player, 2); // the turn goes on
    EXPECT_EQ(host.resign_away_player(1), Host_result::player_is_out);
    ASSERT_NO_FATAL_FAILURE(end_turn());
    ASSERT_NO_FATAL_FAILURE(come_back(1, token));
    EXPECT_FALSE(received_events[1].empty());

    ASSERT_NO_FATAL_FAILURE(lose(2));
    ASSERT_EQ(host.resign_away_player(2), Host_result::ok);
    ASSERT_TRUE(poll_until([this]() -> bool { return host.get_view()->winner == 0; }));
    ASSERT_TRUE(poll_until([this]() -> bool { return sessions[1]->get_view()->winner == 0; }));
}

TEST_F(Rejoin, players_with_other_definitions_are_refused)
{
    Tiles other_tiles{HEXTILES_TEST_RESOURCE_DIR};
    ++other_tiles.get_unit_type(infantry_unit_type).hit_points;
    const auto expect_client_refused = [this](Client_session& client) -> void {
        ASSERT_TRUE(
            poll_until(
                [&client]() -> bool {
                    client.poll(0);
                    return client.get_session_state() == Session_state::closed;
                }
            )
        );
        EXPECT_EQ(client.get_end(),     Session_end::refused);
        EXPECT_EQ(client.get_refusal(), Refusal_reason::wrong_definitions);
    };
    Client_session joining{other_tiles};
    ASSERT_TRUE(joining.connect("127.0.0.1", port, "Cid"));
    ASSERT_NO_FATAL_FAILURE(expect_client_refused(joining));

    ASSERT_NO_FATAL_FAILURE(start_with(1));
    const std::string token = clients[0]->get_token();
    ASSERT_NO_FATAL_FAILURE(lose(1));
    Client_session rejoining{other_tiles};
    ASSERT_TRUE(rejoining.rejoin("127.0.0.1", port, token));
    ASSERT_NO_FATAL_FAILURE(expect_client_refused(rejoining));
    EXPECT_TRUE(host.is_away(1));
    ASSERT_NO_FATAL_FAILURE(come_back(1, token));
}

TEST_F(Rejoin, a_player_who_is_silent_is_away)
{
    // Nothing closes the connection, as when the cable is pulled
    alive_timing = Alive_timing{.interval = std::chrono::milliseconds{5}, .silence_limit = std::chrono::milliseconds{300}};
    open(Host_settings{});
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(1), 0, Raw_player::last));
    ASSERT_TRUE(poll_until([this]() -> bool { return host.is_away(1); }));
    const bool got_signs = std::find(raw->received.begin(), raw->received.end(), encode(Alive_message{})) != raw->received.end();
    EXPECT_TRUE(got_signs);
}

TEST_F(Rejoin, a_host_that_is_silent_is_lost)
{
    host.close();
    erhe::net::Server server;
    int               sign_count = 0;
    server.set_connected_handler(
        [&server](const erhe::net::Connection_id connection, const std::string&) -> void {
            server.send(connection, encode(Welcome_message{.token = "x"}));
            server.send(connection, encode(Lobby_message{.player = 1, .lobby = Lobby_state{.player_names = {"Host", "Bob"}}}));
        }
    );
    server.set_receive_handler(
        [&sign_count](const erhe::net::Connection_id, const std::span<const std::byte> message) -> void {
            sign_count += (erhe::net::to_string_view(message) == encode(Alive_message{})) ? 1 : 0;
        }
    );
    ASSERT_TRUE(server.listen("127.0.0.1", port));
    Client_session client{get_tiles()};
    client.set_alive_timing(Alive_timing{.interval = std::chrono::milliseconds{5}, .silence_limit = std::chrono::milliseconds{300}});
    std::vector<Session_end> ends;
    client.set_end_handler([&ends](const Session_end end) -> void { ends.push_back(end); });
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
    EXPECT_EQ(client.get_end(), Session_end::connection_lost);
    EXPECT_EQ(ends, std::vector<Session_end>{Session_end::connection_lost});
    EXPECT_GT(sign_count, 0);
}

TEST_F(Rejoin, a_view_update_waits_for_room_in_the_queue)
{
    // The queue holds 4 MiB and the system some more
    constexpr std::size_t lobby_bytes = 3584 * 1024;
    constexpr std::size_t all_bytes   = 8704 * 1024;

    const Map       map = make_map(8, 8, Terrain_default);
    Game_parameters parameters;
    parameters.coastal_city_count    = 0;
    parameters.land_city_count       = 3;
    parameters.minimum_city_distance = 2;
    parameters.starting_city_count   = 1;
    parameters.protection_turn_count = 100; // many rounds in a turn
    ASSERT_NO_FATAL_FAILURE(join("Ann"));
    raw = &add_raw();
    raw->send(encode(make_join("Raw")));
    ASSERT_TRUE(poll_until([this]() -> bool { return raw->received.size() == 2; })); // welcome and lobby
    const std::size_t lobby_size = raw->received.back().size();
    raw->received.clear();

    // Nobody polls the raw client from here on. What the lobby sends fills most of the queue.
    std::size_t sent_bytes = 0;
    for (; sent_bytes < lobby_bytes; sent_bytes += lobby_size) {
        ASSERT_EQ(host.set_game(map, parameters), Host_result::ok);
        host.poll(0);
        clients[0]->poll(0);
    }
    ASSERT_EQ(host.start_game(), Host_result::ok);
    raw->send(encode(Command_message{.request = 1, .command = Resign_command{}})); // the others play on, and it gets the updates
    const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + std::chrono::seconds{60};
    while (!host.get_view()->players[2].eliminated || (clients[0]->get_session_state() != Session_state::playing)) {
        ASSERT_LT(std::chrono::steady_clock::now(), deadline);
        host.poll(0);
        clients[0]->poll(0);
    }

    const std::size_t update_size = encode(View_update{}).size(); // the smallest there is
    std::size_t       round_count = 0;
    const auto        count_round = [&round_count](uint32_t, const Command_result result) -> void { round_count += (result == Command_result::ok) ? 1 : 0; };
    host       .set_result_handler(count_round);
    clients[0]->set_result_handler(count_round);
    while ((sent_bytes + (round_count * update_size)) < all_bytes) {
        ASSERT_LT(std::chrono::steady_clock::now(), deadline);
        for (Session* const session : {static_cast<Session*>(&host), static_cast<Session*>(clients[0].get())}) {
            const Player_view& view = *session->get_view();
            while ((view.current_player == view.player) && (session->send_command(End_round_command{}) != no_request)) {
            }
            session->poll(0);
        }
    }
    ASSERT_FALSE(host.is_away(2));

    Player_view view; // only the public values
    std::size_t update_count = 0;
    const auto  read = [this, &view, &update_count]() -> bool {
        for (const std::string& text : raw->received) {
            const std::optional<Host_message> message = decode_host_message(text);
            const View_message* const         update  = message.has_value() ? std::get_if<View_message>(&message.value()) : nullptr;
            if (update != nullptr) {
                ++update_count;
                view.turn           = update->update.turn;
                view.round          = update->update.round;
                view.current_player = update->update.current_player;
            }
        }
        return
            !raw->received.empty() &&
            (view.turn           == host.get_view()->turn) &&
            (view.round          == host.get_view()->round) &&
            (view.current_player == host.get_view()->current_player);
    };
    ASSERT_TRUE(
        poll_until(
            [this, &read]() -> bool {
                const bool is_up_to_date = read();
                raw->received.clear();
                return is_up_to_date;
            }
        )
    );
    EXPECT_FALSE(raw->is_closed());
    EXPECT_FALSE(host.is_away(2));
    EXPECT_LT(update_count, round_count) << "the queue was never full, so nothing was tried again";
    RecordProperty("rounds",  static_cast<int>(round_count));
    RecordProperty("updates", static_cast<int>(update_count));
}

} // namespace hextiles::test

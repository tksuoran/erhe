#include "definition_hash.hpp"
#include "network_game_fixture.hpp"

#include "erhe_net/server.hpp"

#include <algorithm>
#include <chrono>
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace power_deluxe::test {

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

    // Player 2 is out and reads nothing, player 1 and the host play on until no update fits into its queue
    void fill_the_queue_of_raw()
    {
        constexpr std::size_t lobby_bytes = 3584 * 1024; // the queue holds 4 MiB, and one that is full ends the connection in the lobby

        const Map       map = make_map(8, 8, Terrain_default);
        Game_parameters parameters;
        parameters.coastal_city_count    = 0;
        parameters.land_city_count       = 3;
        parameters.minimum_city_distance = 2;
        parameters.starting_city_count   = 1;
        parameters.protection_turn_count = 100; // no attacks
        ASSERT_NO_FATAL_FAILURE(join("Ann"));
        raw = &add_raw();
        raw->send(encode(make_join("Raw")));
        ASSERT_TRUE(poll_until([this]() -> bool { return raw->received.size() == 2; })); // welcome and lobby
        const std::size_t lobby_size = raw->received.back().size();
        raw_token = std::get<Welcome_message>(decode_host_message(raw->received.front()).value()).token;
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
        const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + guard_time;
        while (!host.get_view()->players[2].eliminated || (clients[0]->get_session_state() != Session_state::playing)) {
            ASSERT_LT(std::chrono::steady_clock::now(), deadline);
            host.poll(0);
            clients[0]->poll(0);
        }

        ASSERT_NO_FATAL_FAILURE(play_until_the_queue_is_full());
    }

    // How much the system takes before the queue grows differs: the queue is full when the update of raw has waited while turns ended
    void play_until_the_queue_is_full()
    {
        constexpr std::size_t waiting_end_count = 64;

        const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + guard_time;
        std::size_t full_end_count = end_count; // when the update began to wait
        std::size_t sent_count     = 0;
        std::size_t answer_count   = 0;
        const auto  is_full        = [this, &full_end_count]() -> bool { return (end_count - full_end_count) >= waiting_end_count; };
        const auto  count_end      = [this, &answer_count](uint32_t, const Command_result result) -> void {
            ++answer_count;
            end_count += (result == Command_result::ok) ? 1 : 0;
        };
        host       .set_result_handler(count_end);
        clients[0]->set_result_handler(count_end);
        while (!is_full() || (answer_count < sent_count)) {
            ASSERT_LT(std::chrono::steady_clock::now(), deadline);
            for (Session* const session : {static_cast<Session*>(&host), static_cast<Session*>(clients[0].get())}) {
                const Player_view& view = *session->get_view();
                // One at a time: only the first of a turn can succeed
                if (!is_full() && (view.current_player == view.player) && (session->send_command(End_round_command{}) != no_request)) {
                    ++sent_count;
                }
                session->poll(0);
            }
            if (!host.has_waiting_update(2)) {
                full_end_count = end_count;
            }
        }
        host       .set_result_handler({});
        clients[0]->set_result_handler({});
        ASSERT_FALSE(host.is_away(2));
    }

    void send_raw_command(const uint32_t request)
    {
        raw->send(encode(Command_message{.request = request, .command = End_round_command{}}));
    }

    // The raw client reads nothing meanwhile: that would make room in the queue
    [[nodiscard]] auto poll_host_until(const std::function<bool()>& condition) -> bool
    {
        const std::chrono::steady_clock::time_point deadline = std::chrono::steady_clock::now() + guard_time;
        while (!condition()) {
            if (std::chrono::steady_clock::now() > deadline) {
                return false;
            }
            host.poll(0);
        }
        return true;
    }

    // The host reads the note after the commands
    void execute_raw_commands()
    {
        bool has_note = false;
        host.set_recording_handler([&has_note]() -> void { has_note = true; });
        raw->send(encode(Note_message{.text = "sent"}));
        const bool is_in_time = poll_host_until([&has_note]() -> bool { return has_note; });
        host.set_recording_handler({});
        ASSERT_TRUE(is_in_time);
    }

    // Takes what the raw client has received into raw_view
    void read_raw()
    {
        for (const std::string& text : raw->received) {
            const std::optional<Host_message> message = decode_host_message(text);
            const View_message* const         update  = message.has_value() ? std::get_if<View_message>  (&message.value()) : nullptr;
            const Result_message* const       result  = message.has_value() ? std::get_if<Result_message>(&message.value()) : nullptr;
            if (update != nullptr) {
                ++update_count;
                raw_view.turn           = update->update.turn;
                raw_view.current_player = update->update.current_player;
            }
            if (result != nullptr) {
                raw_results.push_back(Raw_result{.request = result->request, .has_last_view = has_last_view()});
            }
        }
        raw->received.clear();
    }

    [[nodiscard]] auto has_last_view() const -> bool
    {
        return
            (raw_view.turn           == host.get_view()->turn) &&
            (raw_view.current_player == host.get_view()->current_player);
    }

    class Raw_result
    {
    public:
        uint32_t request      {no_request};
        bool     has_last_view{false}; // before the result
    };

    std::string             raw_token;
    Player_view             raw_view;     // only the public values
    std::vector<Raw_result> raw_results;
    std::size_t             end_count   {0};
    std::size_t             update_count{0};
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

TEST_F(Rejoin, players_with_other_definitions_play_with_those_of_the_host)
{
    const std::shared_ptr<const Tiles> other_tiles = make_other_tiles();
    ASSERT_NE(get_definition_hash(*other_tiles), get_definition_hash(get_tiles()));
    const auto expect_host_definitions = [](const Client_session& client) -> void {
        EXPECT_TRUE(client.has_own_definitions());
        EXPECT_EQ(get_definition_hash(*client.get_tiles()), get_definition_hash(get_tiles()));
        EXPECT_EQ(client.get_tiles()->get_definition_texts(), get_tiles().get_definition_texts());
    };
    clients.push_back(std::make_unique<Client_session>(other_tiles, clock));
    Client_session& joined = *clients.back();
    joined.set_alive_timing(alive_timing);
    ASSERT_TRUE(joined.connect("127.0.0.1", port, "Client 1"));
    ASSERT_TRUE(poll_until([&joined]() -> bool { return joined.get_session_state() == Session_state::lobby; }));
    ASSERT_NO_FATAL_FAILURE(expect_host_definitions(joined));
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(1), 0));
    ASSERT_NO_FATAL_FAILURE(end_turn());
    const std::string token = joined.get_token();

    ASSERT_NO_FATAL_FAILURE(lose(1));
    clients.push_back(std::make_unique<Client_session>(other_tiles, clock));
    Client_session& back = *clients.back();
    back.set_alive_timing(alive_timing);
    set_session(1, &back);
    ASSERT_TRUE(back.rejoin("127.0.0.1", port, token));
    ASSERT_TRUE(poll_until([this]() -> bool { return has_true_view(1); }));
    ASSERT_NO_FATAL_FAILURE(expect_host_definitions(back));
    ASSERT_NO_FATAL_FAILURE(end_turn());

    // The definitions of the program are there again for another host
    EXPECT_FALSE(back.connect("127.0.0.1", port, ""));
    back.close();
    static_cast<void>(back.connect("127.0.0.1", port, "Cid"));
    EXPECT_EQ(back.get_tiles(), other_tiles);
    EXPECT_FALSE(back.has_own_definitions());
}

TEST_F(Rejoin, a_player_who_is_silent_is_away)
{
    // Nothing closes the connection, as when the cable is pulled
    alive_timing = Alive_timing{};
    open(Host_settings{});
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(1), 0, Raw_player::last));
    const auto got_sign = [this]() -> bool { return std::find(raw->received.begin(), raw->received.end(), encode(Alive_message{})) != raw->received.end(); };
    EXPECT_FALSE(got_sign());
    advance_clock(alive_timing.interval);
    ASSERT_TRUE(poll_until(got_sign));
    advance_clock(alive_timing.silence_limit - alive_timing.interval);
    host.poll(0);
    EXPECT_FALSE(host.is_away(1));
    advance_clock(std::chrono::milliseconds{1});
    ASSERT_TRUE(poll_until([this]() -> bool { return host.is_away(1); }));
}

// The signs come at times of the system, so in a script they do not end the silence that advance_time makes
TEST_F(Rejoin, signs_of_life_end_a_silence_unless_the_clock_is_that_of_one_process)
{
    host.close();
    for (const Clock_scope scope : {Clock_scope::all_ends, Clock_scope::process}) {
        Program_clock     own_clock{Clock_mode::deterministic, scope};
        erhe::net::Server server;
        server.set_clock(clock.get_limit_clock());
        std::optional<erhe::net::Connection_id> player; // that has joined
        server.set_receive_handler([&player](const erhe::net::Connection_id connection, const std::span<const std::byte>) -> void { player = connection; });
        ASSERT_TRUE(server.listen("127.0.0.1", port));
        Client_session client{get_shared_tiles(), own_clock};
        ASSERT_TRUE(client.connect("127.0.0.1", port, "Bob"));
        const auto poll_both_until = [this, &server, &client](const std::function<bool()>& condition) -> bool {
            return poll_until([&server, &client, &condition]() -> bool { server.poll(0); client.poll(0); return condition(); });
        };
        ASSERT_TRUE(poll_both_until([&player]() -> bool { return player.has_value(); }));
        own_clock.advance(std::chrono::seconds{20});
        own_clock.begin_frame();
        own_clock.begin_frame(); // what arrives from here on was sent after it
        ASSERT_FALSE(client.has_host_answered());
        server.send(player.value(), encode(Alive_message{}));
        ASSERT_TRUE(poll_both_until([&client]() -> bool { return client.has_host_answered(); }));
        own_clock.advance(std::chrono::seconds{20});
        own_clock.begin_frame();
        client.poll(0);
        EXPECT_EQ(client.get_session_state() == Session_state::closed, scope == Clock_scope::process);
    }
}

TEST_F(Rejoin, time_in_which_the_program_stood_still_is_no_silence)
{
    alive_timing = Alive_timing{};
    open(Host_settings{});
    ASSERT_NO_FATAL_FAILURE(start_game(make_fast_parameters(1), 0, Raw_player::last));
    advance_clock(std::chrono::minutes{3});
    host.add_standstill(std::chrono::minutes{3});
    host.poll(0);
    host.poll(0);
    EXPECT_FALSE(host.is_away(1));
    advance_clock(std::chrono::minutes{3}); // the time after it is
    EXPECT_TRUE(poll_until([this]() -> bool { return host.is_away(1); }));
}

TEST_F(Rejoin, a_host_that_is_silent_is_lost)
{
    host.close();
    erhe::net::Server server;
    server.set_clock(clock.get_limit_clock());
    int               sign_count = 0;
    server.set_connected_handler(
        [&server](const erhe::net::Connection_id connection, const std::string&) -> void {
            server.send(connection, encode(Welcome_message{.token = make_test_token()}));
            server.send(connection, encode(Lobby_message{.player = 1, .lobby = Lobby_state{.player_names = {"Host", "Bob"}, .player_kinds = {Seat_kind::human, Seat_kind::human}}}));
        }
    );
    server.set_receive_handler(
        [&sign_count](const erhe::net::Connection_id, const std::span<const std::byte> message) -> void {
            sign_count += (erhe::net::to_string_view(message) == encode(Alive_message{})) ? 1 : 0;
        }
    );
    ASSERT_TRUE(server.listen("127.0.0.1", port));
    Client_session client{get_shared_tiles(), clock};
    std::vector<Session_end> ends;
    client.set_end_handler([&ends](const Session_end end) -> void { ends.push_back(end); });
    ASSERT_TRUE(client.connect("127.0.0.1", port, "Bob"));
    const auto poll_both_until = [this, &server, &client](const std::function<bool()>& condition) -> bool {
        return poll_until([&server, &client, &condition]() -> bool { server.poll(0); client.poll(0); return condition(); });
    };
    ASSERT_TRUE(poll_both_until([&client]() -> bool { return client.get_session_state() == Session_state::lobby; }));
    EXPECT_EQ(sign_count, 0);
    advance_clock(Alive_timing{}.interval);
    ASSERT_TRUE(poll_both_until([&sign_count]() -> bool { return sign_count > 0; }));
    EXPECT_EQ(sign_count, 1);
    advance_clock(Alive_timing{}.silence_limit - Alive_timing{}.interval);
    client.poll(0);
    EXPECT_EQ(client.get_session_state(), Session_state::lobby);
    advance_clock(std::chrono::milliseconds{1});
    client.poll(0);
    ASSERT_EQ(client.get_session_state(), Session_state::closed);
    EXPECT_EQ(client.get_end(), Session_end::connection_lost);
    EXPECT_EQ(ends, std::vector<Session_end>{Session_end::connection_lost});
}

TEST_F(Rejoin, a_host_that_leaves_tells_all_that_the_game_is_over)
{
    ASSERT_NO_FATAL_FAILURE(start_with(2));
    std::vector<Session_end> ends;
    for (const std::unique_ptr<Client_session>& client : clients) {
        client->set_end_handler([&ends](const Session_end end) -> void { ends.push_back(end); });
    }
    host.close();
    ASSERT_TRUE(poll_until([&ends]() -> bool { return ends.size() == 2; }));
    for (const std::unique_ptr<Client_session>& client : clients) {
        EXPECT_EQ(client->get_end(),     Session_end::refused);
        EXPECT_EQ(client->get_refusal(), Refusal_reason::game_ended);
        EXPECT_NE(client->get_view(),    nullptr); // to look at
    }
}

TEST_F(Rejoin, the_place_in_the_game_is_known_before_the_first_view)
{
    host.close();
    erhe::net::Server                        server;
    server.set_clock(clock.get_limit_clock());
    std::optional<erhe::net::Connection_id> player;
    server.set_connected_handler(
        [&server, &player](const erhe::net::Connection_id connection, const std::string&) -> void {
            player = connection;
            const std::vector<std::string> names{"Host", "Bob"};
            server.send(connection, encode(Welcome_message{.token = make_test_token()}));
            server.send(connection, encode(Lobby_message{.player = 1, .lobby = Lobby_state{.player_names = names, .player_kinds = {Seat_kind::human, Seat_kind::human}}}));
            server.send(connection, encode(Game_start_message{.player = 1, .map_width = 4, .map_height = 4, .parameters = make_test_parameters(), .player_names = names, .player_kinds = {Seat_kind::human, Seat_kind::human}}));
            server.disconnect(connection); // after what is queued
        }
    );
    ASSERT_TRUE(server.listen("127.0.0.1", port));
    Client_session           client{get_shared_tiles(), clock};
    std::vector<std::string> tokens;
    int                      view_count = 0;
    client.set_view_handler ([&view_count](const Player_view&) -> void { ++view_count; });
    client.set_start_handler(
        [&client, &tokens]() -> void {
            EXPECT_EQ(client.get_session_state(), Session_state::playing);
            tokens.push_back(client.get_token());
        }
    );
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
    EXPECT_EQ(client.get_end(), Session_end::closed_by_host); // a connection that ends without a reason
    EXPECT_EQ(tokens, std::vector<std::string>{make_test_token()});
    EXPECT_EQ(view_count, 0);
}

TEST_F(Rejoin, a_view_update_waits_for_room_in_the_queue)
{
    ASSERT_NO_FATAL_FAILURE(fill_the_queue_of_raw());
    ASSERT_TRUE(
        poll_until(
            [this]() -> bool {
                const bool has_received = !raw->received.empty();
                read_raw();
                return has_received && has_last_view();
            }
        )
    );
    EXPECT_FALSE(raw->is_closed());
    EXPECT_FALSE(host.is_away(2));
    EXPECT_LT(update_count, end_count) << "the queue was never full, so nothing was tried again";
    RecordProperty("ends",    static_cast<int>(end_count));
    RecordProperty("updates", static_cast<int>(update_count));
}

TEST_F(Rejoin, a_result_waits_for_the_view_update_before_it)
{
    ASSERT_NO_FATAL_FAILURE(fill_the_queue_of_raw());
    constexpr uint32_t first_request = 100;
    constexpr uint32_t sent_count = 16;
    for (uint32_t i = 0; i < sent_count; ++i) {
        send_raw_command(first_request + i);
    }
    ASSERT_NO_FATAL_FAILURE(execute_raw_commands());
    ASSERT_TRUE(
        poll_until(
            [this]() -> bool {
                read_raw();
                return raw->is_closed() || (raw_results.size() >= (sent_count + 1)); // the first one is for the resignation
            }
        )
    );
    ASSERT_FALSE(raw->is_closed());
    for (uint32_t i = 0; i < sent_count; ++i) {
        EXPECT_EQ(raw_results[i + 1].request, first_request + i);
        EXPECT_TRUE(raw_results[i + 1].has_last_view) << "result " << i << " came before the view";
    }
    EXPECT_FALSE(host.is_away(2));
}

TEST_F(Rejoin, only_so_many_results_wait)
{
    ASSERT_NO_FATAL_FAILURE(fill_the_queue_of_raw());
    const std::size_t connection_count = host.get_connection_count();
    const auto        is_dropped       = [this, connection_count]() -> bool { return host.get_connection_count() < connection_count; };
    bool              has_note         = false;
    uint32_t          first_request    = 100;
    host.set_recording_handler([&has_note]() -> void { has_note = true; });
    for (;;) {
        ASSERT_TRUE(host.has_waiting_update(2));
        has_note = false;
        for (uint32_t i = 0; i <= static_cast<uint32_t>(max_pending_commands); ++i) {
            send_raw_command(first_request + i);
        }
        raw->send(encode(Note_message{.text = "sent"})); // the host reads it after the commands
        ASSERT_TRUE(poll_host_until([&has_note, &is_dropped]() -> bool { return has_note || is_dropped(); }));
        if (is_dropped()) {
            break;
        }
        // The results may go only when the system took more from the queue meanwhile
        ASSERT_FALSE(host.has_waiting_update(2)) << "more results wait than may";
        first_request += static_cast<uint32_t>(max_pending_commands) + 1;
        ASSERT_NO_FATAL_FAILURE(play_until_the_queue_is_full());
    }
    host.set_recording_handler({});
    ASSERT_TRUE(
        poll_until(
            [this]() -> bool {
                read_raw();
                return raw->is_closed() && host.is_away(2);
            }
        )
    );
    // Older results arrive when the system took them before the queue was dropped
    for (const Raw_result& result : raw_results) {
        EXPECT_LT(result.request, first_request) << "a waiting result was sent";
    }
}

TEST_F(Rejoin, waiting_results_are_gone_with_their_connection)
{
    ASSERT_NO_FATAL_FAILURE(fill_the_queue_of_raw());
    for (uint32_t i = 0; i < 3; ++i) {
        send_raw_command(100 + i);
    }
    ASSERT_NO_FATAL_FAILURE(execute_raw_commands());
    Client_session&       client = add_rejoin(raw_token);
    std::vector<uint32_t> answered_requests;
    client.set_result_handler([&answered_requests](const uint32_t request, const Command_result) -> void { answered_requests.push_back(request); });
    ASSERT_TRUE(
        poll_until(
            [this, &client]() -> bool {
                return
                    (client.get_session_state() == Session_state::closed) ||
                    ((client.get_view() != nullptr) && (client.get_view()->turn == host.get_view()->turn) && (client.get_view()->current_player == host.get_view()->current_player));
            }
        )
    );
    const uint32_t request = client.send_command(End_round_command{});
    ASSERT_NE(request, no_request);
    ASSERT_TRUE(poll_until([&client, &answered_requests]() -> bool { return (client.get_session_state() == Session_state::closed) || !answered_requests.empty(); }));
    EXPECT_EQ(answered_requests, std::vector<uint32_t>{request}); // another result would be one of a bad host
}

} // namespace power_deluxe::test

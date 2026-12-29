#include "session_fixture.hpp"

#include <memory>
#include <string>
#include <vector>

namespace power_deluxe::test {

class Lobby : public Session_fixture
{
protected:
    void expect_refused(const std::string& name, const Refusal_reason reason)
    {
        Client_session& client = add_client(name);
        ASSERT_TRUE(poll_until([&client]() -> bool { return client.get_session_state() == Session_state::closed; }));
        EXPECT_EQ(client.get_end(),     Session_end::refused);
        EXPECT_EQ(client.get_refusal(), reason) << c_str(client.get_refusal());
    }

    void expect_players(const std::vector<std::string>& names)
    {
        EXPECT_TRUE(
            poll_until(
                [this, &names]() -> bool {
                    for (const std::unique_ptr<Client_session>& client : clients) {
                        if ((client->get_session_state() == Session_state::lobby) && (client->get_lobby().player_names != names)) {
                            return false;
                        }
                    }
                    return host.get_lobby().player_names == names;
                }
            )
        );
    }
};

TEST_F(Lobby, everyone_sees_the_players_and_the_game)
{
    join("Ann");
    join("Bob");
    expect_players({"Host", "Ann", "Bob"});
    EXPECT_EQ(host.get_player(),        0);
    EXPECT_EQ(clients[0]->get_player(), 1);
    EXPECT_EQ(clients[1]->get_player(), 2);
    EXPECT_EQ(clients[0]->get_view(),   nullptr);
    EXPECT_EQ(clients[0]->send_command(End_round_command{}), no_request);

    const Game_parameters parameters = make_random_game_parameters(1, Start::with_city);
    ASSERT_EQ(host.set_game(make_random_game_map(Start::with_city), parameters), Host_result::ok);
    EXPECT_TRUE(poll_until([this]() -> bool { return (clients[0]->get_lobby() == host.get_lobby()) && (clients[1]->get_lobby() == host.get_lobby()); }));
    EXPECT_EQ(clients[0]->get_lobby().map_width, 20);
    EXPECT_TRUE(clients[0]->get_lobby().parameters == get_public_parameters(parameters));
}

TEST_F(Lobby, a_player_who_leaves_makes_room)
{
    join("Ann");
    join("Bob");
    clients[0]->close();
    expect_players({"Host", "Bob"});
    EXPECT_EQ(clients[0]->get_end(), Session_end::closed_by_user);
    EXPECT_TRUE(poll_until([this]() -> bool { return clients[1]->get_player() == 1; }));
    join("Ann");
    expect_players({"Host", "Bob", "Ann"});
}

TEST_F(Lobby, refusals)
{
    open(Host_settings{.player_limit = 3});
    join("Ann");
    expect_refused("Ann",  Refusal_reason::name_taken);
    expect_refused("Host", Refusal_reason::name_taken);
    join("Bob");
    expect_refused("Cid",  Refusal_reason::game_full);
    start(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city));
    expect_refused("Dee",  Refusal_reason::game_running);
    EXPECT_EQ(clients[0]->get_session_state(), Session_state::playing);
}

TEST_F(Lobby, the_host_is_told_why_it_can_not_open_or_start)
{
    Host_session other{get_shared_tiles(), clock};
    EXPECT_EQ(other.open(Host_settings{.port = port, .player_name = ""}),                             Host_result::bad_player_name);
    EXPECT_EQ(other.open(Host_settings{.port = port, .player_name = "Other", .player_limit = 5}),     Host_result::bad_player_count);
    EXPECT_EQ(other.open(Host_settings{.address = "127.0.0.1", .port = port, .player_name = "Other"}), Host_result::listen_failed);
    EXPECT_EQ(other.start_game(), Host_result::not_in_lobby);
    EXPECT_EQ(other.set_game(make_random_game_map(Start::with_city), Game_parameters{}), Host_result::not_in_lobby);

    EXPECT_EQ(host.start_game(), Host_result::no_map);
    ASSERT_EQ(host.set_game(make_random_game_map(Start::with_city), make_random_game_parameters(1, Start::with_city)), Host_result::ok);
    EXPECT_EQ(host.start_game(), Host_result::setup_failed);
    EXPECT_EQ(host.get_setup_result(), Setup_result::bad_player_count);
    EXPECT_EQ(host.get_session_state(), Session_state::lobby);
}

TEST_F(Lobby, a_client_is_told_when_the_host_leaves_or_is_not_there)
{
    join("Ann");
    host.close();
    EXPECT_TRUE(poll_until([this]() -> bool { return clients[0]->get_session_state() == Session_state::closed; }));
    EXPECT_EQ(clients[0]->get_end(),     Session_end::refused);
    EXPECT_EQ(clients[0]->get_refusal(), Refusal_reason::game_ended);
    EXPECT_STREQ(clients[0]->get_end_text(), "The host has closed the game");

    Client_session& late = add_client("Bob");
    EXPECT_TRUE(poll_until([&late]() -> bool { return late.get_session_state() == Session_state::closed; }));
    EXPECT_EQ(late.get_end(), Session_end::connect_failed);

    Client_session nameless{get_shared_tiles(), clock};
    EXPECT_FALSE(nameless.connect("127.0.0.1", port, " "));
}

TEST_F(Lobby, a_session_can_be_used_again)
{
    join("Ann");
    open(Host_settings{});
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_session_state() == Session_state::closed; }));
    ASSERT_TRUE(clients[0]->connect("127.0.0.1", port, "Ann"));
    ASSERT_TRUE(poll_until([this]() -> bool { return clients[0]->get_session_state() == Session_state::lobby; }));
    expect_players({"Host", "Ann"});
}

TEST_F(Lobby, parameters_out_of_range_do_not_reach_the_players)
{
    join("Ann");
    const Map       map        = make_random_game_map(Start::with_city);
    Game_parameters parameters = make_random_game_parameters(1, Start::with_city);
    ASSERT_EQ(host.set_game(map, parameters), Host_result::ok);
    const Lobby_state lobby = host.get_lobby();
    parameters.minimum_city_distance = Map::max_tile_count + 1;
    EXPECT_EQ(host.set_game(map, parameters), Host_result::setup_failed);
    EXPECT_EQ(host.get_setup_result(), Setup_result::bad_parameters);
    EXPECT_TRUE(host.get_lobby() == lobby);

    // In range and not possible together: the players see them, and the game does not start
    parameters.minimum_city_distance = 4;
    parameters.max_turn_count        = parameters.protection_turn_count;
    EXPECT_EQ(host.set_game(map, parameters), Host_result::ok);
    EXPECT_TRUE(poll_until([this]() -> bool { return clients[0]->get_lobby() == host.get_lobby(); }));
    EXPECT_EQ(host.start_game(), Host_result::setup_failed);
    EXPECT_EQ(clients[0]->get_session_state(), Session_state::lobby);
}

} // namespace power_deluxe::test

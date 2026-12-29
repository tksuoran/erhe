#include "network_game_fixture.hpp"

#include <memory>
#include <string>

namespace power_deluxe::test {

auto make_fast_parameters(const uint64_t seed) -> Game_parameters
{
    Game_parameters parameters = make_random_game_parameters(seed, Start::with_city);
    parameters.protection_turn_count = 0;
    parameters.coastal_city_count    = 0;
    parameters.land_city_count       = 8;
    parameters.production_factor     = 2;
    return parameters;
}

void Network_game::start_game(const Game_parameters& parameters, const int client_count, const Raw_player raw_player)
{
    for (int i = 0; i < client_count; ++i) {
        join("Client " + std::to_string(i + 1));
    }
    if (raw_player == Raw_player::last) {
        raw = &add_raw();
        raw->send(encode(make_join("Raw")));
        ASSERT_TRUE(poll_until([this]() -> bool { return host.get_lobby().player_names.size() == (clients.size() + 2); }));
    }
    const Map map = make_random_game_map(Start::without_city); // land only, so that all units can meet
    ASSERT_EQ(create_game(*tiles, map, parameters, host.get_lobby().player_names, truth), Setup_result::ok);
    sessions       .resize(clients.size() + 1);
    received_events.resize(sessions.size());
    set_session(0, &host);
    for (std::size_t i = 0; i < clients.size(); ++i) {
        set_session(static_cast<int>(i) + 1, clients[i].get());
    }
    ASSERT_EQ(host.set_game(map, parameters), Host_result::ok);
    ASSERT_EQ(host.start_game(), Host_result::ok);
    ASSERT_TRUE(poll_until([this]() -> bool { return have_all_views({}); }));
}

void Network_game::set_session(const int player, Session* const session)
{
    sessions[player] = session;
    received_events[player].clear();
    if (session == nullptr) {
        return;
    }
    session->set_view_handler(
        [this, player](const Player_view& view) -> void {
            received_events[player].insert(received_events[player].end(), view.events.begin(), view.events.end());
        }
    );
    session->set_result_handler([this](const uint32_t request, const Command_result result) -> void { results.push_back({request, result}); });
}

auto Network_game::has_true_view(const int player) -> bool
{
    const Player_view* const view = sessions[player]->get_view();
    if (view == nullptr) {
        return false;
    }
    make_player_view(*tiles, truth, player, {}, expected_view);
    expected_view.events = view->events; // those of the last update, which can be older
    return *view == expected_view;
}

auto Network_game::have_all_views(const std::vector<Game_event>& expected_events) -> bool
{
    for (int player = 0; player < static_cast<int>(sessions.size()); ++player) {
        if (sessions[player] == nullptr) {
            continue;
        }
        make_player_view(*tiles, truth, player, expected_events, expected_view);
        if ((received_events[player] != expected_view.events) || !has_true_view(player)) {
            return false;
        }
    }
    return true;
}

void Network_game::play(const Game_command& command)
{
    play(truth.current_player, command);
}

void Network_game::end_turn()
{
    const int player = truth.current_player;
    while ((truth.current_player == player) && (truth.winner == no_player)) {
        ASSERT_NO_FATAL_FAILURE(play(End_round_command{}));
    }
}

void Network_game::play(const int player, const Game_command& command)
{
    for (std::vector<Known_event>& player_events : received_events) {
        player_events.clear();
    }
    results.clear();
    const Command_result expected = hide_foreign_unit(execute(*tiles, truth, player, command, events));
    if (player < static_cast<int>(sessions.size())) {
        ASSERT_NE(sessions[player], nullptr);
        const uint32_t request = sessions[player]->send_command(command);
        ASSERT_NE(request, no_request);
        ASSERT_TRUE(poll_until([this]() -> bool { return !results.empty(); }));
        ASSERT_EQ(results.size(), 1u);
        EXPECT_EQ(results[0].request, request);
        ASSERT_EQ(results[0].result, expected) << c_str(results[0].result) << " instead of " << c_str(expected);
        // The player has the effects before the result
        if (expected == Command_result::ok) {
            make_player_view(*tiles, truth, player, events, expected_view);
            ASSERT_TRUE(received_events[player] == expected_view.events);
            ASSERT_TRUE(has_true_view(player));
        }
    } else {
        const std::string result = encode(Result_message{.request = ++raw_request, .result = expected});
        raw->send(encode(Command_message{.request = raw_request, .command = command}));
        ASSERT_TRUE(poll_until([this, &result]() -> bool { return raw->received.back() == result; }));
    }
    ASSERT_TRUE(poll_until([this]() -> bool { return have_all_views(events); })) << "the view of a player is not the full view";
    command_count += (expected == Command_result::ok) ? 1 : 0;
}

} // namespace power_deluxe::test

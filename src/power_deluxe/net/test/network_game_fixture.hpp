#pragma once

#include "session_fixture.hpp"

#include <cstdint>
#include <memory>
#include <vector>

namespace power_deluxe::test {

enum class Raw_player : unsigned int {
    none = 0,
    last // after the clients
};

[[nodiscard]] auto make_fast_parameters(uint64_t seed) -> Game_parameters;

// The test plays the same commands on a state of its own, which tells what each player must have in its view
class Network_game : public Session_fixture
{
protected:
    class Request_result
    {
    public:
        uint32_t       request{no_request};
        Command_result result {Command_result::ok};
    };

    void start_game(const Game_parameters& parameters, int client_count, Raw_player raw_player = Raw_player::none);

    // The session of a player who plays from now on; nullptr for one who is away
    void set_session(int player, Session* session);

    // Each player who is not away has the view and the events that make_player_view() gives for the truth
    [[nodiscard]] auto have_all_views(const std::vector<Game_event>& expected_events) -> bool;

    // Compares without the events
    [[nodiscard]] auto has_true_view(int player) -> bool;

    // Plays one command of the player on both states
    void play    (int player, const Game_command& command);
    void play    (const Game_command& command); // of the current player
    void end_turn(); // of the current player

    std::shared_ptr<const Tiles>          tiles{get_shared_tiles()}; // of the game
    Game_state                            truth;
    std::vector<Game_event>               events;   // of the last command
    std::vector<Session*>                 sessions; // of the first players; nullptr for one who is away
    Raw_client*                           raw        {nullptr};
    uint32_t                              raw_request{0};
    std::vector<std::vector<Known_event>> received_events;
    std::vector<Request_result>           results;
    Player_view                           expected_view;
    int                                   command_count{0};
};

} // namespace power_deluxe::test

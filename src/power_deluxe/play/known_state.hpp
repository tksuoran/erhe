#pragma once

#include "game_event.hpp"
#include "game_rules.hpp"
#include "game_state.hpp"

#include <vector>

namespace power_deluxe {

class Player_view;
class Tiles;

// What a player knows in the form the rules take, so that the rules also answer for the player.
// Enemy units have the values of a new unit, and unknown hexes have terrain 0.
class Known_state
{
public:
    void update(const Tiles& tiles, const Player_view& view);

    [[nodiscard]] auto get_state() const -> const Game_state&;

    // What execute() answers as far as the player can know
    [[nodiscard]] auto check(const Tiles& tiles, const Game_command& command) -> Command_result;

private:
    int                     m_player{no_player};
    Game_state              m_state;
    Game_state              m_scratch; // check() executes the command here
    std::vector<Game_event> m_events;
};

} // namespace power_deluxe

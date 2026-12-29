#pragma once

#include "game_event.hpp"
#include "player_view.hpp"

#include <span>

namespace power_deluxe {

class Game_state;
class Tiles;

// The whole truth in the form of a view, for the observer and the replay only: nothing that a player gets is made from it
// (A7 of doc/plans/power_deluxe_agents.md). own_units holds the units of all players, enemy_units is empty, the player is
// no_player and the technology 0; player_counts is filled always. Clears and fills out_view, which keeps its capacity.
void make_full_view(const Tiles& tiles, const Game_state& state, std::span<const Game_event> events, Player_view& out_view);

// The same for one event
[[nodiscard]] auto make_full_event(const Game_event& event) -> Known_event;

} // namespace power_deluxe

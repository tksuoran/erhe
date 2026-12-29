#pragma once

#include "game_rules.hpp"
#include "game_state.hpp"
#include "map.hpp"
#include "random.hpp"

#include <cstdint>

namespace power_deluxe::test {

enum class Start : unsigned int {
    with_city = 0,
    without_city // nobody captures one and all units can meet, so the game ends
};

[[nodiscard]] auto make_random_game_map       (Start start) -> Map;
[[nodiscard]] auto make_random_game_parameters(uint64_t seed, Start start) -> Game_parameters;

// A new game where each player has many more units
[[nodiscard]] auto make_random_game_state(uint64_t seed, int player_count, Start start) -> Game_state;

// For the current player, which must have a unit; often an illegal one
[[nodiscard]] auto make_random_command(const Game_state& state, Start start, Random& random) -> Game_command;

// The same with the rules R16 to R18
[[nodiscard]] auto make_random_command_of_any_kind(const Game_state& state, Start start, Random& random) -> Game_command;

} // namespace power_deluxe::test

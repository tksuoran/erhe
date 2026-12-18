#pragma once

#include <cstdint>

namespace hextiles {

class Game_state;

// Of everything in the state, the random generator included; the same on every platform
[[nodiscard]] auto get_state_hash(const Game_state& state) -> uint64_t;

} // namespace hextiles

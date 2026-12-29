#pragma once

#include "game_recording.hpp"
#include "game_state.hpp"
#include "types.hpp"

#include <filesystem>
#include <memory>
#include <string>

namespace power_deluxe {

class Tiles;

// A recorded game without a winner, ready to go on (doc/power_deluxe.md "Continuing a game")
class Continued_game
{
public:
    std::shared_ptr<const Tiles> tiles; // of the game
    Game_recording recording;
    Game_state     state;     // after the last command, with the random numbers where they were
    Host_role      host_role{Host_role::player};
    std::string    lines;     // the complete lines of the file behind the header: the new file begins with them
};

// Replays the file to its end; tiles are those of the program (read_recording_text()). nullptr when it does not open, does not replay or the game is over; out_error tells why.
[[nodiscard]] auto load_continued_game(const std::shared_ptr<const Tiles>& tiles, const std::filesystem::path& path, std::string& out_error) -> std::shared_ptr<const Continued_game>;

} // namespace power_deluxe

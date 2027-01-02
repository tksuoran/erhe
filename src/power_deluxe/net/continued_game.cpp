#include "continued_game.hpp"

#include "recording_file.hpp"
#include "replay.hpp"
#include "tiles.hpp"

#include <fmt/format.h>

#include <cstddef>
#include <utility>

namespace power_deluxe {

auto load_continued_game(const std::shared_ptr<const Tiles>& tiles, const std::filesystem::path& path, std::string& out_error) -> std::shared_ptr<const Continued_game>
{
    out_error.clear();
    std::string      text;
    Recording_result result = read_recording_bytes(path, text);
    if (result.recording_status == Recording_status::ok) {
        result = read_recording_text(tiles, text);
    }
    if (result.recording_status != Recording_status::ok) {
        out_error = result.message;
        return {};
    }
    std::shared_ptr<Continued_game> game = std::make_shared<Continued_game>();
    game->tiles     = result.tiles;
    game->recording = std::move(*result.recording);
    {
        const std::size_t end = game->recording.commands.size();
        Replay            replay{*game->tiles, game->recording};
        if (!replay.has_game() || (replay.go_to(end) != end)) {
            out_error = replay.get_error();
            return {};
        }
        game->state = replay.get_state();
    }
    const std::vector<Recorded_player>& players = game->recording.header.players;
    if (game->state.winner != no_player) { // the file can lack the line that tells it
        out_error = fmt::format("The game is over: {} has won it", players[static_cast<std::size_t>(game->state.winner)].name);
        return {};
    }
    // A host with a seat is a human at the first place
    game->host_role = (players.front().kind == Seat_kind::human) ? game->recording.header.host_role : Host_role::observer;
    const std::size_t begin = text.find('\n') + 1;
    copy_without_messages(std::string_view{text}.substr(begin, (text.rfind('\n') + 1) - begin), game->lines);
    return game;
}

} // namespace power_deluxe

#pragma once

#include "game_event.hpp"
#include "game_state.hpp"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace hextiles {

class Game_recording;
class Recording_header;
class Tiles;

// Why this program can not replay a recording with this header; empty when it can, as far as create_game() agrees
[[nodiscard]] auto find_header_error(const Tiles& tiles, const Recording_header& header) -> std::optional<std::string>;

class Replay_settings
{
public:
    std::size_t keyframe_interval {256}; // at first, in commands
    std::size_t max_keyframe_count{256}; // at least 2
};

// What the timeline shows of one command
class Replay_index_entry
{
public:
    [[nodiscard]] auto has_event(Event_type type) const -> bool;

    auto operator==(const Replay_index_entry& other) const -> bool = default;

    // When the command was given. A player who resigns can be another one than the current player.
    int      turn          {1};
    int      round         {1};
    int      current_player{0};
    uint32_t event_types   {0}; // a bit for each Event_type
};

// The state of a recorded game at any position, which is a count of commands (doc/hextiles.md "Recording and replay").
// The recording must outlive the replay and may grow between the calls. It is untrusted: what does not fit ends the replay.
class Replay
{
public:
    Replay(const Tiles& tiles, const Game_recording& recording, const Replay_settings& settings = {});

    // For a game that did not start with the state create_game() gives for the header, which is not read
    Replay(const Tiles& tiles, const Game_recording& recording, const Game_state& start, const Replay_settings& settings = {});

    // Returns the position reached, which is less than asked for at the end
    auto go_to(std::size_t position) -> std::size_t;

    [[nodiscard]] auto has_game    () const -> bool; // false: the header was refused and the state is empty
    [[nodiscard]] auto get_position() const -> std::size_t;
    [[nodiscard]] auto get_end     () const -> std::size_t; // the last position as far as it is known
    [[nodiscard]] auto get_state   () const -> const Game_state&;
    [[nodiscard]] auto get_events  () const -> std::span<const Game_event>;         // of the command before the position
    [[nodiscard]] auto get_index   () const -> std::span<const Replay_index_entry>; // of all commands passed so far
    [[nodiscard]] auto get_error   () const -> const std::string&;                  // why the replay ends before the recording; or empty

private:
    enum class Step_result : unsigned int {
        ok = 0,
        failed // the state is not the one of any position
    };

    void start        ();
    void load_keyframe(std::size_t position);
    void add_keyframe ();
    auto step         () -> Step_result;
    void fail         (const std::string& reason);

    [[nodiscard]] auto get_keyframe_position(std::size_t position) const -> std::size_t;

    const Tiles&                             m_tiles;
    const Game_recording&                    m_recording;
    std::size_t                              m_keyframe_interval;
    std::size_t                              m_max_keyframe_count;
    Game_state                               m_state;
    std::size_t                              m_position{0};
    std::vector<Game_event>                  m_events;    // scratch of step()
    std::vector<std::unique_ptr<Game_state>> m_keyframes; // of the positions 0, interval, 2 * interval, ...
    std::vector<Replay_index_entry>          m_index;
    std::optional<std::size_t>               m_failed_position;
    std::string                              m_error;
};

} // namespace hextiles

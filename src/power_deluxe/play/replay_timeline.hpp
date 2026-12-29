#pragma once

#include "replay.hpp"
#include "unit_orders.hpp"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

namespace power_deluxe {

// What the timeline marks beside the turns
enum class Replay_marker : unsigned int {
    battle = 0,
    capture,
    elimination
};

constexpr int replay_marker_count = 3;

[[nodiscard]] auto c_str(Replay_marker marker) -> const char*;

// What one pixel column of the timeline shows
class Timeline_column
{
public:
    int8_t  player        {-1};    // whose turn it is; -1: nothing is known there yet
    uint8_t marker_mask   {0};     // a bit for each Replay_marker
    bool    is_turn_start {false};
};

// The index of a Replay as what a timeline draws: turns, the player of each turn and the places of battles, captures and
// eliminations. A position is a count of commands; a command is between two positions.
class Replay_timeline
{
public:
    // Takes the entries of the index that it has not taken yet; a shorter index starts it again
    void add  (std::span<const Replay_index_entry> index);
    void clear();

    [[nodiscard]] auto get_count  () const -> std::size_t;
    [[nodiscard]] auto get_markers(Replay_marker marker) const -> std::span<const std::size_t>; // the commands that have one

    // The position after the next or the previous command that has the marker, seen from a position
    [[nodiscard]] auto find_marker(Replay_marker marker, std::size_t position, Search_direction direction) const -> std::optional<std::size_t>;

    // One column for each of width pixels, for a timeline of end commands. Made again when the index, the end or the width changed.
    [[nodiscard]] auto get_columns(int width, std::size_t end) -> std::span<const Timeline_column>;

    [[nodiscard]] auto get_build_count() const -> int; // how many times get_columns() made the columns

private:
    class Segment
    {
    public:
        std::size_t begin{0};
        std::size_t end  {0};
        int         player{0};
        int         turn  {0};
    };

    std::size_t                           m_count{0};
    std::vector<Segment>                  m_segments;     // runs of commands of one player in one turn
    std::vector<std::size_t>              m_turn_starts;  // the first command of each turn
    std::vector<std::size_t>              m_markers[replay_marker_count];
    std::vector<Timeline_column>          m_columns;
    int                                   m_columns_width{-1};
    std::size_t                           m_columns_end  {0};
    std::size_t                           m_columns_count{0};
    int                                   m_build_count  {0};
};

} // namespace power_deluxe

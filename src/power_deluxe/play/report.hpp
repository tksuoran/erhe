#pragma once

#include "coordinate.hpp"
#include "game_event.hpp"
#include "player_view.hpp"

#include <cstddef>
#include <optional>
#include <span>
#include <string>
#include <vector>

namespace power_deluxe {

class Tiles;

enum class Report_tone : unsigned int {
    neutral = 0,
    good, // for the player who reads it
    bad,
    note  // what a player wrote, in a replay of the whole map
};

enum class Report_wording : unsigned int {
    names = 0, // of players and cities, for a person
    ids        // of players (P1), units (u7) and hexes (12,5), for an agent; nothing in it was written by a player
};

// A sentence about one event for the player of a view
class Report
{
public:
    int                            turn  {0};
    int                            player{0};     // whose turn it was when the report came
    bool                           is_new{false}; // came from another player and is not read yet
    Report_tone                    tone  {Report_tone::neutral};
    std::string                    text;
    std::optional<Tile_coordinate> location;
    std::optional<std::size_t>     position; // of a replay: the command it came from has passed
    std::optional<Event_type>      event;         // that it tells of; empty for a note
};

// The view is the one that came with the event
[[nodiscard]] auto make_report(const Tiles& tiles, const Player_view& view, const Known_event& event, Report_wording wording = Report_wording::names) -> Report;

// "by the turn limit"; empty while the game runs
[[nodiscard]] auto describe_win_reason(Win_reason reason) -> const char*;

// "Ann 3 cities 10 units, Bob ..." of Player_view::player_counts; empty while the game runs
[[nodiscard]] auto describe_player_counts(const Player_view& view, Report_wording wording) -> std::string;

// What happened to a player since the end of their last turn, for the "Your turn" question
class Turn_summary
{
public:
    void clear();
    void add  (const Player_view& view); // every view, in order

    [[nodiscard]] auto get_attacked_count() const -> int;
    [[nodiscard]] auto get_lost_count    () const -> int;
    [[nodiscard]] auto get_produced_count() const -> int;
    [[nodiscard]] auto get_seen_count    (int player) const -> int; // different units of that player

private:
    std::vector<unit_id_t>              m_attacked;
    std::vector<std::vector<unit_id_t>> m_seen; // by player
    int                                 m_lost_count    {0};
    int                                 m_produced_count{0};
};

class Report_log
{
public:
    // The reports of the turn of one player, as a range of get_reports()
    class Player_turn
    {
    public:
        int         turn  {0};
        int         player{0};
        std::size_t begin {0};
        std::size_t end   {0};
    };

    void clear();
    void add  (Report report);

    void mark_all_read();

    [[nodiscard]] auto get_reports  () const -> std::span<const Report>; // oldest first
    [[nodiscard]] auto get_player_turns() const -> std::span<const Player_turn>; // newest first
    [[nodiscard]] auto get_new_count() const -> int;

private:
    std::vector<Report> m_reports;
    std::vector<Player_turn> m_player_turns;
    int                 m_new_count{0};
};

} // namespace power_deluxe

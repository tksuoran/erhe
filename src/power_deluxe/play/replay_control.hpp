#pragma once

#include "coordinate.hpp"
#include "map_view_source.hpp"
#include "player_view.hpp"
#include "replay.hpp"
#include "replay_timeline.hpp"
#include "report.hpp"
#include "types.hpp"
#include "unit_orders.hpp"
#include "view_step.hpp"
#include "vision.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace power_deluxe {

class Game_recording;
class Tiles;

enum class Replay_speed : unsigned int {
    commands_1 = 0, // for each second
    commands_4,
    commands_16,
    commands_64,
    unlimited       // as fast as they come
};

constexpr int replay_speed_count = 5;

[[nodiscard]] auto c_str(Replay_speed speed) -> const char*;

// Where the recording comes from: a game that goes on, or a file that is complete as far as it goes
enum class Replay_source : unsigned int {
    live = 0,
    file
};

enum class Replay_unit : unsigned int {
    command = 0,
    player, // the turn of one player
    turn    // of all players
};

// Watches a recorded game, also one that still grows: the position, the pace and whose eyes (doc/power_deluxe.md "Observing a game").
// It shows units and commands nothing.
class Replay_control : public Map_view_source
{
public:
    Replay_control();
    ~Replay_control() noexcept override;

    // Paused at the beginning, with the whole map. Without a game when the recording can not be replayed; get_error() tells why.
    // The timeline of a file is made at once, that of a live game follows the recording a few commands in each update().
    // The tiles are those that the game was played with.
    void open (std::shared_ptr<const Tiles> tiles, std::shared_ptr<const Game_recording> recording, Replay_source source = Replay_source::live);
    void close();

    // Call it when the recording has a new command, note or message: nothing looks at it without that
    void on_recording_grew();

    // Playback follows this time; call it once per frame
    void update(double time_s);

    void play           (); // at the end it waits for more, unless the game is over
    void pause          ();
    void set_speed      (Replay_speed speed);
    void set_view_player(int player); // no_player: the whole map
    void go_to          (std::size_t position);
    void go_live        (); // to the end, and plays on
    void step           (Replay_unit unit, Search_direction direction); // pauses
    void jump           (Replay_marker marker, Search_direction direction); // pauses; does nothing when the timeline knows no such command

    // A drag on the timeline: the view follows, the reports are made again at the end of the drag
    void begin_scrub();
    void scrub_to   (std::size_t position);
    void end_scrub  ();

    [[nodiscard]] auto is_open        () const -> bool;
    [[nodiscard]] auto is_playing     () const -> bool;
    [[nodiscard]] auto is_finished    () const -> bool; // at the end, and nothing can follow
    [[nodiscard]] auto get_position   () const -> std::size_t; // a count of commands
    [[nodiscard]] auto get_end        () const -> std::size_t;
    [[nodiscard]] auto get_speed      () const -> Replay_speed;
    [[nodiscard]] auto get_view_player() const -> int;
    [[nodiscard]] auto get_error      () const -> const std::string&; // why the replay ends before the recording, or empty
    [[nodiscard]] auto is_scrubbing   () const -> bool;
    [[nodiscard]] auto get_source     () const -> Replay_source;
    [[nodiscard]] auto get_recording  () const -> const Game_recording*; // nullptr when closed
    [[nodiscard]] auto get_timeline   () -> Replay_timeline&;
    [[nodiscard]] auto get_index_end  () const -> std::size_t; // commands the timeline knows
    [[nodiscard]] auto get_index_entry(std::size_t command) const -> const Replay_index_entry*; // nullptr when the timeline does not know it
    [[nodiscard]] auto get_report_build_count() const -> int; // how many times the reports were made again from the start of their span

    // Implements Map_view_source
    void select_hex (Tile_coordinate position) override;
    void select_unit(unit_id_t unit) override;
    void go_to_report(const Report& report) override; // pauses
    [[nodiscard]] auto get_view         () const -> const Player_view* override;
    [[nodiscard]] auto get_tiles        () const -> const std::shared_ptr<const Tiles>& override;
    [[nodiscard]] auto get_selected_hex () const -> std::optional<Tile_coordinate> override;
    [[nodiscard]] auto get_selected_unit() const -> const Unit* override;
    [[nodiscard]] auto get_neighbors    () const -> std::span<const Neighbor_hex> override;    // none
    [[nodiscard]] auto get_move_to_path () const -> std::span<const Tile_coordinate> override; // none
    [[nodiscard]] auto get_fire_range   () const -> const Fire_range* override;               // none
    [[nodiscard]] auto get_move_area    () const -> const Move_area* override;                // none
    [[nodiscard]] auto get_player_counts() const -> std::span<const Player_count>;            // at the position, whosever eyes are chosen
    [[nodiscard]] auto get_reports      () const -> const Report_log& override; // up to the position, for the view

private:
    // With Step_kind::next the map shows the last commands of the way one by one
    void move_to      (std::size_t position, Step_kind kind);
    void walk_to      (std::size_t position, Step_kind kind); // forward, with the reports of each command
    void rebuild      (std::size_t position, Step_kind kind); // the reports too
    void show_step    (Step_kind kind);
    void add_reports  ();
    void add_texts_up_to(std::size_t position); // the notes that were written before it, for the whole map, and the messages that the view has
    void extend_index (std::size_t count);
    [[nodiscard]] auto find_next_start(Replay_unit unit) -> std::size_t;
    void update_view  (Step_kind kind);
    void set_selection(std::optional<Tile_coordinate> position, unit_id_t unit);

    std::shared_ptr<const Tiles>          m_tiles;     // outlives the replays too
    std::shared_ptr<const Game_recording> m_recording; // outlives the replays
    std::optional<Replay>                 m_replay;
    std::optional<Replay>                 m_index_replay; // runs ahead of m_replay to make the timeline; has no keyframes
    bool                                  m_is_index_behind{false}; // commands wait for extend_index()
    Replay_timeline                       m_timeline;
    Replay_source                         m_source     {Replay_source::live};
    bool                                  m_is_scrubbing{false};
    bool                                  m_has_stale_reports{false}; // a scrub moved the position without them
    std::size_t                           m_note_cursor{0};           // the next note that has not been reported
    std::size_t                           m_message_cursor{0};        // the same for messages
    int                                   m_report_build_count{0};
    Replay_speed                          m_speed      {Replay_speed::commands_4};
    int                                   m_view_player{no_player};
    bool                                  m_is_playing {false};
    std::optional<double>                 m_last_time_s;        // of update() while it plays
    double                                m_due_count  {0.0};   // commands to show, with the part of the next one
    Player_view                           m_view;
    std::vector<Player_count>             m_player_counts;
    Player_view                           m_report_view;        // only what make_report() reads
    Report_log                            m_reports;
    View_step                             m_step;   // of the last command that was shown
    Player_vision                         m_vision; // scratch
    std::optional<Tile_coordinate>        m_selected_hex;
    unit_id_t                             m_selected_unit{no_unit_id};
};

} // namespace power_deluxe

#pragma once

#include "coordinate.hpp"
#include "map_view_source.hpp"
#include "player_view.hpp"
#include "replay.hpp"
#include "report.hpp"
#include "types.hpp"
#include "unit_orders.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace hextiles {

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

enum class Replay_unit : unsigned int {
    command = 0,
    round, // of one player
    turn   // of all players
};

// Watches a recorded game, also one that still grows: the position, the pace and whose eyes (doc/hextiles.md "Observing a game").
// It shows units and commands nothing.
class Replay_control : public Map_view_source
{
public:
    explicit Replay_control(const Tiles& tiles);

    // Paused at the beginning, with the whole map. Without a game when the recording can not be replayed; get_error() tells why.
    void open (std::shared_ptr<const Game_recording> recording);
    void close();

    // Playback follows this time; call it once per frame
    void update(double time_s);

    void play           (); // at the end it waits for more, unless the game is over
    void pause          ();
    void set_speed      (Replay_speed speed);
    void set_view_player(int player); // no_player: the whole map
    void go_to          (std::size_t position);
    void go_live        (); // to the end, and plays on
    void step           (Replay_unit unit, Search_direction direction); // pauses

    [[nodiscard]] auto is_open        () const -> bool;
    [[nodiscard]] auto is_playing     () const -> bool;
    [[nodiscard]] auto is_finished    () const -> bool; // at the end, and nothing can follow
    [[nodiscard]] auto get_position   () const -> std::size_t; // a count of commands
    [[nodiscard]] auto get_end        () const -> std::size_t;
    [[nodiscard]] auto get_speed      () const -> Replay_speed;
    [[nodiscard]] auto get_view_player() const -> int;
    [[nodiscard]] auto get_error      () const -> const std::string&; // why the replay ends before the recording, or empty

    // Implements Map_view_source
    void select_hex (Tile_coordinate position) override;
    void select_unit(unit_id_t unit) override;
    [[nodiscard]] auto get_view         () const -> const Player_view* override;
    [[nodiscard]] auto get_selected_hex () const -> std::optional<Tile_coordinate> override;
    [[nodiscard]] auto get_selected_unit() const -> const Unit* override;
    [[nodiscard]] auto get_neighbors    () const -> std::span<const Neighbor_hex> override;    // none
    [[nodiscard]] auto get_move_to_path () const -> std::span<const Tile_coordinate> override; // none
    [[nodiscard]] auto get_reports      () const -> const Report_log& override; // up to the position, for the view

private:
    void move_to      (std::size_t position);
    void walk_to      (std::size_t position); // forward, with the reports of each command
    void rebuild      (std::size_t position); // the reports too
    void add_reports  ();
    void update_view  ();
    void set_selection(std::optional<Tile_coordinate> position, unit_id_t unit);

    const Tiles&                          m_tiles;
    std::shared_ptr<const Game_recording> m_recording; // outlives the replay
    std::optional<Replay>                 m_replay;
    Replay_speed                          m_speed      {Replay_speed::commands_4};
    int                                   m_view_player{no_player};
    bool                                  m_is_playing {false};
    std::optional<double>                 m_last_time_s;        // of update() while it plays
    double                                m_due_count  {0.0};   // commands to show, with the part of the next one
    Player_view                           m_view;
    Player_view                           m_report_view;        // only what make_report() reads
    Report_log                            m_reports;
    std::optional<Tile_coordinate>        m_selected_hex;
    unit_id_t                             m_selected_unit{no_unit_id};
};

} // namespace hextiles

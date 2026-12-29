#pragma once

#include "map_view_source.hpp"
#include "player_view.hpp"
#include "report.hpp"
#include "unit_orders.hpp"
#include "view_settings_store.hpp"
#include "view_step.hpp"

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>

namespace power_deluxe {

class Turn_recording;

enum class Recap_state : unsigned int {
    shown = 0,
    played_to_end // nothing is left to see
};

enum class Map_motion : unsigned int {
    none = 0,
    running // a slide or an explosion
};

enum class Scroll_result : unsigned int {
    was_in_view = 0,
    scrolled
};

// Shows a Turn_recording on the map: the position, and playing it step by step. It shows units and commands nothing.
class Turn_recap : public Map_view_source
{
public:
    using Place_handler = std::function<Scroll_result(Tile_coordinate location)>; // brings the hex into view

    static constexpr double report_hold_s = 1.2;  // after what a step with a report shows has ended
    static constexpr double move_hold_s   = 0.05; // the same for a step without one, so that the moves of a unit follow each other
    static constexpr double scroll_hold_s = 0.6;  // after the map has gone elsewhere, before the step

    Turn_recap();
    ~Turn_recap() noexcept override;

    void set_place_handler(Place_handler handler);

    // Paused at the end. The recording has a step, and outlives close().
    void open (std::shared_ptr<const Tiles> tiles, const Turn_recording& recording);
    void close();

    // Shows this view and these reports until close(), whatever happens in the game
    void hold(std::shared_ptr<const Tiles> tiles, const Player_view& view, const Report_log& reports);

    void start(); // tells the view, when the map is ready for it

    // Once per frame with the time of the animation, whose pace is that of the recap too
    auto update(double time_s, Map_motion motion) -> Recap_state;

    void play (); // from the start when it is at the end
    void pause();
    void go_to(std::size_t position);       // at once; pauses
    void step (Search_direction direction); // pauses; forward it is animated

    [[nodiscard]] auto is_open     () const -> bool;
    [[nodiscard]] auto is_holding  () const -> bool; // open, but nothing to look back at yet
    [[nodiscard]] auto is_playing  () const -> bool;
    [[nodiscard]] auto get_position() const -> std::size_t;
    [[nodiscard]] auto get_end     () const -> std::size_t;

    // Implements Map_view_source
    void select_hex  (Tile_coordinate position) override;
    void select_unit (unit_id_t unit) override;
    void go_to_report(const Report& report) override;
    [[nodiscard]] auto get_view         () const -> const Player_view* override;
    [[nodiscard]] auto get_tiles        () const -> const std::shared_ptr<const Tiles>& override;
    [[nodiscard]] auto get_selected_hex () const -> std::optional<Tile_coordinate> override;
    [[nodiscard]] auto get_selected_unit() const -> const Unit* override;
    [[nodiscard]] auto get_neighbors    () const -> std::span<const Neighbor_hex> override;    // none
    [[nodiscard]] auto get_move_to_path () const -> std::span<const Tile_coordinate> override; // none
    [[nodiscard]] auto get_fire_range   () const -> const Fire_range* override;                // none
    [[nodiscard]] auto get_move_area    () const -> const Move_area* override;                 // none
    [[nodiscard]] auto get_reports      () const -> const Report_log& override; // all of the recording, also what is still to come

private:
    void show         (std::size_t position, Step_kind kind);
    void show_view    (Step_kind kind); // m_view
    auto show_place   (std::size_t position) -> Scroll_result;
    void set_selection(std::optional<Tile_coordinate> position, unit_id_t unit);

    std::shared_ptr<const Tiles>   m_tiles;
    const Turn_recording*          m_recording{nullptr};
    Place_handler                  m_place_handler;
    std::size_t                    m_position  {0};
    bool                           m_is_holding{false};
    bool                           m_is_playing{false};
    bool                           m_is_place_shown{false}; // of the next step
    double                         m_hold_s    {0.0};       // left until the next step
    std::optional<double>          m_last_time_s;           // of update() while it plays
    Player_view                    m_view;
    View_step                      m_step;
    Report_log                     m_reports;
    std::optional<Tile_coordinate> m_selected_hex;
    unit_id_t                      m_selected_unit{no_unit_id};
};

} // namespace power_deluxe

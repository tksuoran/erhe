#pragma once

#include "coordinate.hpp"
#include "player_view.hpp"
#include "report.hpp"
#include "view_step.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace power_deluxe {

// What one player saw between two of its own turns (doc/power_deluxe.md "The turn recap"). Made of views, so it tells nothing more.
// Position 0 is the last view of the own turn; position n is the view after the n-th step.
class Turn_recording
{
public:
    void clear();

    void set_start(const Player_view& view); // during the own turn: where the next recording starts
    void begin    ();                        // forgets the last one; does nothing to the start

    // A view that shows nothing new makes no step. The reports get their position.
    void add(const Player_view& view, const View_step& view_step, std::span<const Report> reports);

    [[nodiscard]] auto get_end     () const -> std::size_t; // the count of steps
    [[nodiscard]] auto get_reports () const -> std::span<const Report>;
    [[nodiscard]] auto get_location(std::size_t position) const -> std::optional<Tile_coordinate>; // where the step happened
    [[nodiscard]] auto has_report  (std::size_t position) const -> bool;
    void get_view(std::size_t position, Player_view& out_view) const; // position <= get_end(), with a step or a start

private:
    class Step
    {
    public:
        Player_view                          view;    // without its terrain
        std::shared_ptr<const Known_terrain> terrain; // shared by the steps that did not change it
        std::optional<Tile_coordinate>       location;
        bool                                 has_report{false};
    };

    void add_step(const Player_view& view, std::optional<Tile_coordinate> location, bool has_report);
    [[nodiscard]] auto find_location(const View_step& view_step) const -> std::optional<Tile_coordinate>; // empty when no unit changed its place

    std::optional<Player_view> m_start;
    std::vector<Step>          m_steps;  // the first one is the start
    std::vector<Unit_place>    m_places; // of the last step
    std::vector<Report>        m_reports;
    View_step                  m_start_step; // scratch
};

} // namespace power_deluxe

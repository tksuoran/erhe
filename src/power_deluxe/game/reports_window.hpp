#pragma once

#include "report.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include <cstddef>
#include <optional>

namespace erhe::imgui { class Imgui_windows; }

namespace power_deluxe {

class Game;
class Player_view;
class Map_window;
class Map_view_source;

// What happened, the newest turn first; a click shows the place on the map
class Reports_window : public erhe::imgui::Imgui_window
{
public:
    Reports_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Map_view_source&             source,
        Map_window&                  map_window
    );

    void set_source(Map_view_source& source);

    // Implements Imgui_window
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;

private:
    void recap_imgui  (); // can change the source
    void reports_imgui();

    // Of the Reports tab of the touch interface (doc/power_deluxe.md "Touch interface")
    void touch_recap_imgui  ();
    void touch_reports_imgui();
    void touch_report_row   (const Player_view& view, const Report& report, const Report_log::Player_turn& player_turn);
    void recap_speed_combo  ();

    // Scrolls to the step of the recap and keeps the clicked report
    void report_shown  (const Report& report, bool is_clicked);
    void go_to_clicked ();

    Game&            m_game;
    Map_view_source* m_source;
    Map_window&      m_map_window;
    std::size_t      m_shown_position{0}; // of the recap: the list has scrolled to it
    bool             m_scrolls      {false}; // to the step of the recap, in this frame
    std::optional<Report> m_clicked; // in this frame
};

} // namespace power_deluxe

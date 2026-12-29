#pragma once

#include "replay_control.hpp"

#include "erhe_imgui/imgui_window.hpp"

namespace erhe::imgui { class Imgui_windows; }

namespace power_deluxe {

// Where the observer is in the game, the pace and whose eyes; exists only while there is a game to watch
class Tile_renderer;

class Replay_window : public erhe::imgui::Imgui_window
{
public:
    Replay_window(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Imgui_windows& imgui_windows, Replay_control& control, Tile_renderer& tile_renderer);

    // Implements Imgui_window
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;
    void on_begin() override;
    [[nodiscard]] auto is_available() const -> bool override;

    void start(); // shows the window and its item in the Window menu
    void stop ();

private:
    void status_imgui   (const Player_view& view);
    void transport_imgui();
    void speed_imgui    ();
    void view_imgui     (const Player_view& view);
    void timeline_imgui (const Player_view& view);
    void jump_imgui     ();
    void jump_button    (const char* label, const char* tooltip, Replay_marker marker, Search_direction direction);
    void step_button    (const char* label, const char* tooltip, Replay_unit unit, Search_direction direction);

    Replay_control& m_control;
    Tile_renderer&  m_tile_renderer;
    bool            m_wants_dock{false}; // the stored layout does not have the window
};

} // namespace power_deluxe

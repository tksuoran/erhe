#pragma once

#include "erhe_imgui/imgui_window.hpp"

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Map_window;
class Player_control;

// What happened, the newest round first; a click shows the place on the map
class Reports_window : public erhe::imgui::Imgui_window
{
public:
    Reports_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Player_control&              control,
        Map_window&                  map_window
    );

    // Implements Imgui_window
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;

private:
    Player_control& m_control;
    Map_window&     m_map_window;
};

} // namespace hextiles

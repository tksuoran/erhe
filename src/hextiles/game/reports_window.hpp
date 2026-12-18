#pragma once

#include "erhe_imgui/imgui_window.hpp"

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Map_window;
class Map_view_source;

// What happened, the newest round first; a click shows the place on the map
class Reports_window : public erhe::imgui::Imgui_window
{
public:
    Reports_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Map_view_source&             source,
        Map_window&                  map_window
    );

    void set_source(Map_view_source& source);

    // Implements Imgui_window
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;

private:
    Map_view_source* m_source;
    Map_window&      m_map_window;
};

} // namespace hextiles

#pragma once

#include "erhe_imgui/imgui_window.hpp"

namespace erhe::imgui { class Imgui_windows; }

namespace power_deluxe {

class Map_presenter;
class Map_window;

// What the map knows of the hex under the pointer, apart from the map so that it covers none of it; docked below the map at first
class Hex_info_window : public erhe::imgui::Imgui_window
{
public:
    Hex_info_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Map_window&                  map_window,
        Map_presenter&               map_presenter
    );

    // Implements Imgui_window
    void imgui   () override;
    void on_begin() override;
    auto flags   () -> ImGuiWindowFlags override;

private:
    Map_window&    m_map_window;
    Map_presenter& m_map_presenter;
    bool           m_is_placed           {false};
    bool           m_has_checked_settings{false};
};

} // namespace power_deluxe

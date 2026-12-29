#pragma once

#include "erhe_imgui/imgui_renderer.hpp"

struct ImGuiStyle;

namespace power_deluxe {

class Power_deluxe_settings
{
public:
    Power_deluxe_settings(); // after set_ui_mode()

    // Gives the size of the font, and with it of all in the windows, to ImGui, scaled(), dp() and the touch style
    void apply_ui_font(erhe::imgui::Imgui_renderer& imgui_renderer, erhe::imgui::Layout_scaling layout_scaling);

    erhe::imgui::Imgui_settings imgui;
    ImGuiStyle*                 style{nullptr}; // of the window host
};

}

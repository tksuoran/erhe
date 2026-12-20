#pragma once

#include "erhe_imgui/imgui_renderer.hpp"

namespace hextiles {

class Hextiles_settings
{
public:
    // Gives the size of the font, and with it of all in the windows, to ImGui and to scaled()
    void apply_ui_font(erhe::imgui::Imgui_renderer& imgui_renderer);

    erhe::imgui::Imgui_settings imgui;
};

}

#pragma once

#include "erhe_commands/command.hpp"
#include "erhe_imgui/imgui_window.hpp"

namespace erhe::commands { class Commands; }
namespace erhe::imgui    { class Imgui_windows; }

namespace power_deluxe {

class Manual;
class Tile_renderer;

// The keys and the mouse actions as a picture of a keyboard, and the way to the manual (doc/power_deluxe.md "The Help window")
class Help_window : public erhe::imgui::Imgui_window
{
public:
    Help_window(
        erhe::commands::Commands&    commands,
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Manual&                      manual,
        Tile_renderer&               tile_renderer
    );

    // Implements Imgui_window
    void imgui() override;

    void toggle(); // as the key does

private:
    erhe::commands::Commands&      m_commands;
    Manual&                        m_manual;
    Tile_renderer&                 m_tile_renderer;
    erhe::commands::Lambda_command m_toggle_command;
};

} // namespace power_deluxe

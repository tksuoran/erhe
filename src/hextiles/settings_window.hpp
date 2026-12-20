#pragma once

#include "erhe_imgui/imgui_window.hpp"

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Game;
class Hextiles_settings;

// What the user sets for the whole program
class Settings_window : public erhe::imgui::Imgui_window
{
public:
    Settings_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Hextiles_settings&           settings
    );

    // Implements Imgui_window
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;

private:
    void set_font_size(float font_size);

    Game&              m_game;
    Hextiles_settings& m_settings;
};

} // namespace hextiles

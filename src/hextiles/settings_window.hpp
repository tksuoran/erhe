#pragma once

#include "erhe_imgui/imgui_window.hpp"

#include <string>

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Game;
class Hextiles_settings;
class Tile_renderer;

// What the user sets for the whole program
class Settings_window : public erhe::imgui::Imgui_window
{
public:
    Settings_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Hextiles_settings&           settings,
        Tile_renderer&               tile_renderer
    );

    // Implements Imgui_window
    void imgui() override;
    auto flags           () -> ImGuiWindowFlags override;
    auto has_close_button() const -> bool       override;

    void set_tile_set(const std::string& name); // stores it and requests the switch, as the widget does

private:
    void set_font_size(float font_size);
    void tile_set_combo();

    Game&              m_game;
    Hextiles_settings& m_settings;
    Tile_renderer&     m_tile_renderer;
};

} // namespace hextiles

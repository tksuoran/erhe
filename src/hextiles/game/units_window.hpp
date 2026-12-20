#pragma once

#include "game/unit_list.hpp"

#include "erhe_imgui/imgui_window.hpp"

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Map_view_source;
class Player_control;
class Tile_renderer;
class Tiles;

// All units but the cities, with their condition and the values of their types; a click goes to the unit
class Units_window : public erhe::imgui::Imgui_window
{
public:
    Units_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Player_control&              control,
        Tile_renderer&               tile_renderer
    );

    void set_source(Map_view_source& source, const Player_control* control); // control: nullptr when nothing can be commanded
    void on_change (); // of the view

    // Implements Imgui_window
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;
    [[nodiscard]] auto is_available() const -> bool override;

private:
    [[nodiscard]] auto compare  (const Unit& a, const Unit& b, int column) const -> int;
    [[nodiscard]] auto get_state(const Unit& unit) const -> const char*;
    void unit_row(const Player_view& view, const Unit& unit);

    Map_view_source*      m_source;
    const Player_control* m_control;
    Tile_renderer&        m_tile_renderer;
    Unit_list             m_list;
};

} // namespace hextiles

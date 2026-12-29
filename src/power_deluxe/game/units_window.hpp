#pragma once

#include "game/unit_list.hpp"
#include "page_window.hpp"

namespace erhe::imgui { class Imgui_windows; }

namespace power_deluxe {

class Map_view_source;
class Player_control;
class Tile_renderer;
class Tiles;

// All units but the cities, with their condition and the values of their types; a click goes to the unit
class Units_window : public Page_window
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

    // Implements Page_window
    void content_imgui() override;
    [[nodiscard]] auto get_page_body(const Touch_layout& layout) const -> const Dp_rectangle& override;
    [[nodiscard]] auto get_page_head() const -> Page_head override;
    [[nodiscard]] auto window_flags() const -> ImGuiWindowFlags override;
    [[nodiscard]] auto has_content() const -> bool override;

private:
    [[nodiscard]] auto compare  (const Unit& a, const Unit& b, int column) const -> int;
    [[nodiscard]] auto get_state(const Unit& unit) const -> const char*;
    void unit_row(const Player_view& view, const Unit& unit);
    void touch_content_imgui(const Player_view& view);
    void touch_unit_row     (const Unit& unit, int column_count);

    Map_view_source*      m_source;
    const Player_control* m_control;
    Tile_renderer&        m_tile_renderer;
    Unit_list             m_list;
};

} // namespace power_deluxe

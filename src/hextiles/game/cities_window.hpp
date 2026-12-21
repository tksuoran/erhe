#pragma once

#include "game/unit_list.hpp"

#include "erhe_imgui/imgui_window.hpp"

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Map_view_source;
class Tile_renderer;

// All cities with what they produce and how much of it is done; a click goes to the city
class Cities_window : public erhe::imgui::Imgui_window
{
public:
    Cities_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Map_view_source&             source,
        Tile_renderer&               tile_renderer
    );

    void set_source(Map_view_source& source);
    void on_change (); // of the view

    // Implements Imgui_window
    void imgui() override;
    auto flags() -> ImGuiWindowFlags override;
    [[nodiscard]] auto is_available() const -> bool override;

private:
    [[nodiscard]] auto compare         (const Unit& a, const Unit& b, int column) const -> int;
    [[nodiscard]] auto get_time        (const Unit& city) const -> int; // turns for the whole product
    [[nodiscard]] auto get_production_turns_left (const Unit& city) const -> int; // until it is ready; after all others when nothing is produced
    void city_row(const Player_view& view, const Unit& city);

    Map_view_source* m_source;
    Tile_renderer&   m_tile_renderer;
    Unit_list        m_list;
};

} // namespace hextiles

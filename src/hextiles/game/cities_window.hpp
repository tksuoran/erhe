#pragma once

#include "game/unit_list.hpp"
#include "page_window.hpp"

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Map_view_source;
class Player_control;
class Tile_renderer;

// All cities with what they produce and how much of it is done; a click goes to the city, the combo changes the product
class Cities_window : public Page_window
{
public:
    Cities_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Player_control&              control,
        Tile_renderer&               tile_renderer
    );

    void set_source(Map_view_source& source, Player_control* control); // control: nullptr when nothing can be commanded
    void on_change (); // of the view

    // Implements Page_window
    void content_imgui() override;
    [[nodiscard]] auto get_page_body(const Touch_layout& layout) const -> const Dp_rectangle& override;
    [[nodiscard]] auto window_flags() const -> ImGuiWindowFlags override;
    [[nodiscard]] auto has_content() const -> bool override;

private:
    [[nodiscard]] auto compare         (const Unit& a, const Unit& b, int column) const -> int;
    [[nodiscard]] auto get_field_count (const Unit& city) const -> int; // the fields that count, rule R24
    [[nodiscard]] auto get_time        (const Unit& city) const -> int; // turns for the whole product
    [[nodiscard]] auto get_production_turns_left (const Unit& city) const -> int; // until it is ready; after all others when nothing is produced
    void city_row(const Player_view& view, const Unit& city);
    void touch_content_imgui(const Player_view& view);
    void touch_city_row     (const Unit& city, int column_count);
    void product_imgui(const Player_view& view, const Unit& city); // a combo with a control, otherwise the name

    Map_view_source* m_source;
    Player_control*  m_control;
    Tile_renderer&   m_tile_renderer;
    Unit_list        m_list;
};

} // namespace hextiles

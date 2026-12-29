#pragma once

#include "page_window.hpp"

namespace power_deluxe {

class Tile_renderer;
class Tiles;

// The page of the touch interface that tells what fingers and buttons do (doc/power_deluxe.md "How to Play")
class How_to_play_window : public Page_window
{
public:
    How_to_play_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Tile_renderer&               tile_renderer,
        const Tiles&                 tiles
    );

    // Implements Page_window
    void content_imgui() override;
    [[nodiscard]] auto get_page_body(const Touch_layout& layout) const -> const Dp_rectangle& override;

private:
    Tile_renderer& m_tile_renderer;
    const Tiles&   m_tiles;
};

} // namespace power_deluxe

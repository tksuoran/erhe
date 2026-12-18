#pragma once

#include "coordinate.hpp"
#include "types.hpp"
#include "unit_tile_layer.hpp"

#include <glm/glm.hpp>

#include <vector>

namespace hextiles {

class Attack_odds;
class Map_marker;
class Map_window;
class Map_view_source;
class Tile_renderer;
class Tiles;

// Turns the view of the player into the tiles and the markers of the map window, when they change
class Map_presenter
{
public:
    Map_presenter(Map_window& map_window, Map_view_source& source, const Tile_renderer& tile_renderer, const Tiles& tiles);

    void set_source      (Map_view_source& source); // followed by start() when it has a view
    void start           (); // gives the map of a new view to the map window
    void update_view     ();
    void update_selection();
    void update_blink    (double time_s);

    // The odds of an attack on the hex under the pointer, beside it; inside the map window
    void odds_imgui(const Attack_odds& odds, glm::vec2 center, float half_height);

private:
    [[nodiscard]] auto get_unit_tile(Tile_coordinate position, unit_id_t ignored_unit) const -> unit_tile_t;

    void update_markers     ();
    void restore_blink      ();
    void draw_selected_unit ();

    Map_window&             m_map_window;
    Map_view_source*        m_source;
    const Tile_renderer&    m_tile_renderer;
    const Tiles&            m_tiles;
    Unit_tile_layer         m_unit_tiles;
    std::vector<Map_marker> m_markers;
    Tile_coordinate         m_blink_position{0, 0};
    bool                    m_is_blinking   {false}; // m_blink_position has a tile of the selected unit
    bool                    m_shows_unit    {true};  // blink phase
};

} // namespace hextiles

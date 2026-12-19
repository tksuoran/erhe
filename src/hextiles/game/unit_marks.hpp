#pragma once

#include "map_window.hpp"
#include "types.hpp"
#include "view_settings_store.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <memory>
#include <span>
#include <vector>

namespace hextiles {

class Map_animation;
class Player_control;
class Player_view;
class Tiles;
class Unit;

// The health bars and the marks of the units that can still move (doc/hextiles.md "Drawing the map"), as rectangles of
// whole texels: they have the place, the zoom and the opacity of the image of the unit
class Unit_marks
{
public:
    void set_tiles   (std::shared_ptr<const Tiles> tiles); // of the game of the view, before the first update(); clears the marks
    void set_settings(const View_settings& settings);

    // The marks of the hexes, whose units are tiles: all but those that slide and the selected one. The control is nullptr when nobody commands.
    void update(const Player_view& view, const Player_control* control, const Map_animation& animation, unit_id_t selected_unit);

    [[nodiscard]] auto get_hex_marks() const -> std::span<const Map_sprite>;

    // Appends those of a unit that is a sprite
    void add_unit_marks(const Unit& unit, const Map_place& place, float opacity, std::vector<Map_sprite>& out_sprites) const;

    [[nodiscard]] auto get_moving_units() const -> std::span<const unit_id_t>; // who has a move mark, alone or with others of its hex

private:
    // What the icon of one hex stands for
    class Hex
    {
    public:
        Tile_coordinate position;
        const Unit*     shown_unit{nullptr}; // the city, or else the one with the least health
        bool            can_move  {false};   // any of the units
    };

    [[nodiscard]] auto get_health(const Unit& unit) const -> float; // 1 is without damage

    void add_health_bar(float health, const Map_place& place, float opacity, std::vector<Map_sprite>& out_sprites) const;
    void add_move_mark (const Map_place& place, float opacity, std::vector<Map_sprite>& out_sprites) const;

    std::shared_ptr<const Tiles> m_tiles;
    View_settings           m_settings;
    std::vector<Map_sprite> m_hex_marks;
    std::vector<unit_id_t>  m_moving_units;                     // in the order of the ids
    unit_id_t               m_selected_unit         {no_unit_id};
    bool                    m_can_others_of_hex_move{false};    // of the hex of the selected unit, whose image is over their mark
    std::vector<Hex>        m_hexes;                            // scratch
    std::vector<int>        m_hex_indices;                      // scratch: for each hex of the map its place in m_hexes, or -1
};

} // namespace hextiles

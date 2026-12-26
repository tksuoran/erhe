#pragma once

namespace hextiles {

class Player_control;
class Player_view;
class Tile_renderer;
class Tiles;
class Unit;

// The products as rows, for the list of the combo and the touch interface; the caller disables them outside of the own turn
void product_list(Player_control& control, const Player_view& view, const Tiles& tiles, Tile_renderer& tile_renderer, const Unit& city);

// What the city produces, to choose from the types with their rounds and the progress each keeps; disabled outside of the own turn.
// debug_label names the combo for the item recorder, since ImGui tells it no label of a combo.
void product_combo(
    Player_control&    control,
    const Player_view& view,
    const Tiles&       tiles,
    Tile_renderer&     tile_renderer,
    const Unit&        city,
    const char*        label,
    const char*        debug_label,
    float              width
);

} // namespace hextiles

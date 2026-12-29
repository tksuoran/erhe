#pragma once

#include "types.hpp"

#include <vector>

namespace power_deluxe {

class Player_control;
class Player_view;
class Tile_renderer;
class Tiles;
class Unit;

// Why a city can not make a type now
enum class Product_block : unsigned int {
    none = 0,
    no_way_out,
    technology
};

// Of one type in one city; Unit_none is to make nothing
class Product_state
{
public:
    unit_t        type      {0};
    Product_block block     {Product_block::none};
    int           tech_level{0};
    int           time      {0}; // turns of the whole production
    int           kept      {0}; // progress that stays when the city changes to it
};

[[nodiscard]] auto get_product_state(const Player_view& view, const Tiles& tiles, const Unit& city, unit_t type) -> Product_state;

// None, what can be made now in the order of the types, then the rest
void get_product_states(const Player_view& view, const Tiles& tiles, const Unit& city, std::vector<Product_state>& out_states);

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

} // namespace power_deluxe

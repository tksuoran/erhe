#pragma once

#include "game/unit_card.hpp"
#include "types.hpp"

struct ImFont;

namespace power_deluxe {

class Player_control;
class Player_view;
class Product_state;
class Tile_renderer;
class Touch_place;
class Unit;

// A change of the product of a city that loses progress and waits for its second tap
class Product_question
{
public:
    void clear();
    [[nodiscard]] auto is_asked() const -> bool;
    [[nodiscard]] auto is_valid(const Player_view& view) const -> bool; // what it says is still so

    unit_id_t       city    {no_unit_id}; // no_unit_id: none waits
    unit_t          type    {0};
    unit_t          from    {0};
    int             progress{0};
    int             turn    {0};
    Unit_card::Text title   {};
    Unit_card::Text detail  {};
    Unit_card::Text hint    {};
};

enum class Product_tap : unsigned int {
    refused = 0, // the message of the control says why
    asked,       // the question waits for the second tap
    current,     // the city makes it already
    change
};

// The hexagons of the City tab and of the Cities page (doc/power_deluxe.md "The City tab"); true when pressed
[[nodiscard]] auto pause_button(const Touch_place& place, const Player_control& control, ImFont* icon_font, const Unit& city, int turns) -> bool;
[[nodiscard]] auto product_button(
    const Touch_place&      place,
    const Player_control&   control,
    Tile_renderer&          tile_renderer,
    ImFont*                 icon_font,
    const Unit&             city,
    const Product_state&    state,
    const Product_question& question
) -> bool;

// What a tap on the button of the product means; the caller carries out a change
[[nodiscard]] auto tap_product_of(Player_control& control, const Player_view& view, const Unit& city, const Product_state& state, Product_question& question) -> Product_tap;

} // namespace power_deluxe

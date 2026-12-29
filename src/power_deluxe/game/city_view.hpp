#pragma once

#include "game/product_combo.hpp"
#include "game/unit_card.hpp"
#include "types.hpp"

#include <vector>

namespace power_deluxe {

// What the City tab of the touch interface shows (doc/power_deluxe.md "The City tab").
// Made when the selection or the view changes; the products keep their capacity.
class City_view
{
public:
    void clear()
    {
        city              = no_unit_id;
        idle_city         = no_unit_id;
        has_own_cities    = false;
        has_card          = false;
        has_product_image = false;
        progress          = 0;
        pause_turns_left  = 0;
        time              = 0;
        card.clear();
        products.clear();
        makes     [0] = '\0';
        ready     [0] = '\0';
        fields    [0] = '\0';
        defense   [0] = '\0';
        idle_label[0] = '\0';
    }

    unit_id_t       city          {no_unit_id}; // the own one that is shown
    bool            has_card      {false};      // also of a city that is not own
    Unit_card       card;
    bool            has_product_image{false};
    unit_tile_t     product_image {0};
    Unit_card::Text makes         {};
    Unit_card::Text ready         {}; // empty when the city makes nothing
    int             progress      {0};
    int             time          {0};
    int             pause_turns_left{0};
    Unit_card::Text fields        {};
    Unit_card::Text defense       {};
    std::vector<Product_state> products; // of the own city
    bool            has_own_cities{false};
    unit_id_t       idle_city     {no_unit_id}; // the first own city that makes nothing
    Unit_card::Text idle_label    {};
};

} // namespace power_deluxe

#pragma once

#include "touch_layout.hpp"
#include "types.hpp"

#include <imgui/imgui.h>

#include <array>
#include <cstddef>
#include <optional>

namespace power_deluxe {

class Tile_renderer;

class Card_bar
{
public:
    const char* label    {""};
    int         value    {0};
    int         max_value{0};
    ImVec4      color;
    bool        is_low   {false}; // the numbers stand out
};

// Without a bar, only in a compact card
class Card_value
{
public:
    const char*        label{""};
    int                value{0};
    std::optional<int> max_value;
};

// What the touch interface shows of a unit, own or enemy, a city or an empty hex (doc/power_deluxe.md "The unit card").
// Made when the selection or the view changes; the texts are cut to their arrays, whose names fit.
class Unit_card
{
public:
    using Text = std::array<char, 128>;

    void clear  ();
    void add_bar(const Card_bar& bar);
    void add_value(const Card_value& value);

    bool                    has_image{false};
    unit_tile_t             image    {0};
    Text                    title    {};
    Text                    place    {};
    Text                    state    {}; // can be empty
    bool                    is_warning{false}; // the state
    std::array<Card_bar, 4> bars;
    std::size_t             bar_count{0};
    std::array<Card_value, 4> values; // the most useful first: a compact card has room for some
    std::size_t             value_count{0};
    bool                    is_own_city{false};
};

[[nodiscard]] auto get_health_text_color(int value, int max_value) -> ImVec4; // from red over yellow to green, as the bars on the map

// Over the whole width; a text that is too long for its line gets smaller
// compact: at most three lines, with the place beside the name and two values in a line; nothing is left to scroll to
void unit_card_imgui(Tile_renderer& tile_renderer, const Unit_card& card, Info_density density, float room_dp = 0.0f); // free at the right end

// 52 dp high, with an image, the name and a second line. True when it is tapped.
[[nodiscard]] auto unit_row_imgui(Tile_renderer& tile_renderer, unit_tile_t image, const char* name, const char* detail, float indent_dp) -> bool;

} // namespace power_deluxe

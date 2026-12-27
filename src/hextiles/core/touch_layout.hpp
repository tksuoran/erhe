#pragma once

#include "coordinate.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <optional>

namespace hextiles {

class Dp_rectangle
{
public:
    [[nodiscard]] auto right () const -> float { return position.x + size.x; }
    [[nodiscard]] auto bottom() const -> float { return position.y + size.y; }

    glm::vec2 position{0.0f, 0.0f};
    glm::vec2 size    {0.0f, 0.0f};
};

constexpr std::size_t touch_tab_count     = 4;
constexpr std::size_t touch_list_count    = 2;
constexpr std::size_t touch_command_count = 12;
constexpr std::size_t disband_place       = 7; // of the commands: in the lower right corner of the panel, not in the ring
constexpr std::size_t upright_slot_count      = 6;
constexpr std::size_t upright_near_slot_count = 4; // the first ones touch a direction
constexpr int         product_column_count = 3;

// A hexagon with a flat top fills its rectangle; in a wide rectangle its two points keep the angle of a regular one.
// The position and the point can be in any unit.
[[nodiscard]] auto get_hexagon_point_width(glm::vec2 size) -> float; // of the triangle at the left and at the right end
[[nodiscard]] auto is_in_hexagon          (glm::vec2 position, glm::vec2 size, glm::vec2 point) -> bool;

enum class Info_density : unsigned int
{
    usual,
    compact // the card has its values side by side, for a low info region
};

enum class Command_display : unsigned int
{
    all,      // one that is not possible now is grey and tells why
    possible  // its place is empty
};

// The places of everything in the touch interface, in dp from the top left of the window (doc/hextiles.md "Touch interface")
class Touch_layout
{
public:
    // During a game; map and panel_window go to the edges of the screen, what is in them stays in the safe area
    Dp_rectangle map;
    Dp_rectangle menu_button;  // over the map
    Dp_rectangle end_turn;     // at the right of the menu button
    Dp_rectangle panel_window;
    Dp_rectangle panel;        // at the right, or at the bottom of a screen that is higher than wide
    std::array<Dp_rectangle, touch_tab_count> tabs;
    Dp_rectangle lists_window; // left of the tabs and in their row: over the map, or over the begin of a panel at the bottom
    std::array<Dp_rectangle, touch_list_count> lists; // Units and Cities
    Dp_rectangle map_notices;  // the map below that row, the menu button and End Turn
    Dp_rectangle info;         // of the unit
    Info_density info_density{Info_density::usual}; // of info and city_info
    Dp_rectangle previous;
    Dp_rectangle skip;         // half a hexagon higher than the two beside it; on an upright screen in the lower left corner
    Dp_rectangle next;
    Dp_rectangle honeycomb;    // around the directions and the commands, hexagons whose rectangles overlap
    Dp_rectangle center;       // the hexagon in the middle, for the image of the unit
    std::array<Dp_rectangle, direction_count>     direction_buttons; // by direction_t
    std::array<Dp_rectangle, touch_command_count> commands;          // the ring around them, clockwise from the north; on an upright screen beside them (place_upright_honeycomb())
    Dp_rectangle field;        // of the command Field, which has the place of Fire At in the ring
    std::array<Dp_rectangle, upright_slot_count> command_slots; // on an upright screen, for fill_command_slots(); without those of Go To, Sentry and Disband
    Command_display command_display{Command_display::all};
    Dp_rectangle city_info;    // on the City tab, in place of info
    Dp_rectangle city_previous;
    Dp_rectangle city_next;
    Dp_rectangle first_product; // between these two, half a hexagon higher
    Dp_rectangle products;     // where the others scroll, below city_previous and city_next; the middle column reaches half a hexagon higher
    Dp_rectangle list;         // on the Reports and Game tabs, in place of all below the tabs

    // A page fills the screen
    Dp_rectangle page_window;
    Dp_rectangle page_back;
    Dp_rectangle page_title;
    Dp_rectangle page_body;    // not wider than text is good to read
    Dp_rectangle wide_page_body;
    Dp_rectangle page_list;    // of a page without a title, whose table has Back in its header row
};

constexpr float touch_panel_width        = 360.0f;
constexpr float touch_least_panel_height = 546.0f; // below it the info region gets lower than touch_least_info_height
constexpr float touch_least_info_height  = 96.0f;
constexpr float touch_least_width        = 664.0f; // the panel, and a map with the menu button, End Turn and the lists
constexpr float touch_least_scale        = 0.6f; // of the scale of the display

// A screen that is higher than wide has the panel at the bottom
constexpr float touch_least_upright_width  = 360.0f;
constexpr float touch_least_upright_height = 680.0f; // the lowest panel and a map above it
constexpr float touch_wide_panel_width     = 640.0f; // from here on what is told stands left of the buttons

// Where the commands of an upright screen are, by their places in the ring; without a value: not shown.
// One whose home is taken or touches no direction gets a free slot that does, on its own side when there is one.
using Command_rectangles = std::array<std::optional<Dp_rectangle>, touch_command_count>;
[[nodiscard]] auto fill_command_slots(const Touch_layout& layout, const Command_rectangles& homes) -> Command_rectangles;

// safe_area: the part of the screen that nothing of the system covers
// Of the product with the index, before any scrolling: the first one between Prev and Next, the others from left to right below them
[[nodiscard]] auto get_product_place (const Touch_layout& layout, int index) -> Dp_rectangle;
[[nodiscard]] auto get_product_height(int count) -> float; // of the content of products

// The same pattern for a question with all of them, from the position 0, 0
[[nodiscard]] auto get_choice_column_count(float width) -> int;
[[nodiscard]] auto get_choice_place (float width, int index) -> Dp_rectangle;
[[nodiscard]] auto get_choice_height(float width, int count) -> float;

// Of a screen with a hole for the camera at its top, in dp: beside the hole the corners are free, but for their rounding
class Top_edge
{
public:
    float cutout_left  {0.0f};
    float cutout_right {0.0f};
    float corner_radius{0.0f};
};

// Pixels for each dp: the scale of the display, and less on a screen (safe_size in pixels) that has too little room for the panel and a map
[[nodiscard]] auto get_touch_scale(float display_scale, glm::vec2 safe_size) -> float;

[[nodiscard]] auto get_touch_layout(glm::vec2 screen_size, const Dp_rectangle& safe_area, const std::optional<Top_edge>& top_edge = std::nullopt) -> Touch_layout;

} // namespace hextiles

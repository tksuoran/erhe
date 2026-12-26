#pragma once

#include "coordinate.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>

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
constexpr std::size_t touch_command_count = 12;

// A hexagon with a flat top fills its rectangle; in a wide rectangle its two points keep the angle of a regular one.
// The position and the point can be in any unit.
[[nodiscard]] auto get_hexagon_point_width(glm::vec2 size) -> float; // of the triangle at the left and at the right end
[[nodiscard]] auto is_in_hexagon          (glm::vec2 position, glm::vec2 size, glm::vec2 point) -> bool;

// The places of everything in the touch interface, in dp from the top left of the window (doc/hextiles.md "Touch interface")
class Touch_layout
{
public:
    // During a game; bar_window and panel_window go to the edges of the screen, what is in them stays in the safe area
    Dp_rectangle map;
    Dp_rectangle bar_window;
    Dp_rectangle menu_button;
    Dp_rectangle turn;
    Dp_rectangle news;         // the newest report; empty on a bar without room for it
    Dp_rectangle news_button;  // how many reports are new
    Dp_rectangle end_turn;
    Dp_rectangle panel_window;
    Dp_rectangle panel;
    std::array<Dp_rectangle, touch_tab_count> tabs;
    Dp_rectangle info;         // of the unit or the city
    Dp_rectangle previous;
    Dp_rectangle skip;
    Dp_rectangle next;
    Dp_rectangle honeycomb;    // around the directions and the commands, hexagons whose rectangles overlap
    Dp_rectangle center;       // the hexagon in the middle, for the image of the unit
    std::array<Dp_rectangle, direction_count>     direction_buttons; // by direction_t
    std::array<Dp_rectangle, touch_command_count> commands;          // the ring around them, clockwise from the north
    Dp_rectangle products;     // on the City tab, in place of the directions and the commands
    Dp_rectangle list;         // on the Reports and Game tabs, in place of all below the tabs

    // A page fills the screen
    Dp_rectangle page_window;
    Dp_rectangle page_back;
    Dp_rectangle page_title;
    Dp_rectangle page_body;    // not wider than text is good to read
    Dp_rectangle wide_page_body;
};

constexpr float touch_panel_width        = 360.0f;
constexpr float touch_least_panel_height = 546.0f; // below it the info region gets lower than touch_least_info_height
constexpr float touch_least_info_height  = 120.0f;

// safe_area: the part of the screen that nothing of the system covers
[[nodiscard]] auto get_touch_layout(glm::vec2 screen_size, const Dp_rectangle& safe_area) -> Touch_layout;

} // namespace hextiles

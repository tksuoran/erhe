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
constexpr std::size_t touch_command_count = 4;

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
    Dp_rectangle panel_window;
    Dp_rectangle panel;
    std::array<Dp_rectangle, touch_tab_count> tabs;
    Dp_rectangle info;         // of the unit or the city
    Dp_rectangle previous;
    Dp_rectangle next;
    Dp_rectangle directions;   // around direction_buttons
    std::array<Dp_rectangle, direction_count> direction_buttons; // by direction_t; hexes whose rectangles overlap
    Dp_rectangle skip;         // in their middle
    std::array<Dp_rectangle, touch_command_count> commands;
    Dp_rectangle products;     // on the City tab, in place of the directions and the commands
    Dp_rectangle list;         // on the Reports and Game tabs, in place of all between the tabs and End Turn
    Dp_rectangle end_turn;

    // A page fills the screen
    Dp_rectangle page_window;
    Dp_rectangle page_back;
    Dp_rectangle page_title;
    Dp_rectangle page_body;    // not wider than text is good to read
    Dp_rectangle wide_page_body;
};

constexpr float touch_panel_width        = 360.0f;
constexpr float touch_design_height      = 800.0f; // of the panel in the draft
constexpr float touch_least_panel_height = 544.0f; // below it the info region gets lower than touch_least_info_height
constexpr float touch_least_info_height  = 120.0f;

// safe_area: the part of the screen that nothing of the system covers
[[nodiscard]] auto get_touch_layout(glm::vec2 screen_size, const Dp_rectangle& safe_area) -> Touch_layout;

} // namespace hextiles

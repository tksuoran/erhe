#pragma once

#include "touch_layout.hpp"

#include <glm/glm.hpp>
#include <imgui/imgui.h>

#include <array>
#include <functional>
#include <vector>

namespace power_deluxe {

class Page_window;

// The places and the open pages of the touch interface; not used in Ui_mode::desktop (doc/power_deluxe.md "Touch interface")
class Touch_ui
{
public:
    // After a change of the window, of its safe area or of the scale; in pixels
    void update_layout(glm::vec2 window_size, glm::vec2 safe_position, glm::vec2 safe_size, float pixels_per_dp, const std::optional<Top_edge>& top_edge); // the edge in pixels
    [[nodiscard]] auto get_layout() const -> const Touch_layout&;

    // The window is a page from now on: it fills the screen, and is drawn while it is the last one that was shown
    void add_page   (Page_window& page);
    void open_page  (Page_window& page); // by the page itself, when it is shown or hidden
    void close_page (Page_window& page);
    void set_page_handler(std::function<void()> handler); // before a page covers the game or another page
    [[nodiscard]] auto get_page() const -> Page_window*; // nullptr while no page covers the game

    // At the end of the windows of a frame, in the context of ImGui: the device answers a finger that has pressed a button, not one that scrolls or edits a text
    void answer_press();
    void vibrate(); // also for a tap on the map that an order waits for
    void set_press_vibration(int strength_percent); // 0: none
    [[nodiscard]] auto get_press_vibration() const -> int;
    [[nodiscard]] auto get_press_count() const -> int;

private:
    Touch_layout              m_layout;
    std::vector<Page_window*> m_pages; // the open ones, the shown one last
    std::function<void()>     m_page_handler;
    unsigned int              m_held_item  {0}; // of ImGui, at the end of the last frame; 0: none, or a window
    int                       m_press_count{0};
    int                       m_press_vibration{0};
};

// The pixels of a region, whole ones
class Touch_place
{
public:
    explicit Touch_place(const Dp_rectangle& rectangle);

    [[nodiscard]] auto get_size  () const -> ImVec2;
    [[nodiscard]] auto get_center() const -> ImVec2;

    ImVec2 min;
    ImVec2 max;
};

enum class Key_group : unsigned int;

enum class Button_look : unsigned int {
    normal = 0,
    disabled, // and yet it can be pressed, to tell why
    selected,
    go,  // what goes on with the game
    flat // without a frame
};

// Of a window with a fixed place: no title bar, nothing that moves or scrolls it, and it is not in a layout file
[[nodiscard]] auto get_touch_window_flags() -> ImGuiWindowFlags;
void place_next_window(const Dp_rectangle& rectangle);

// A button that fills the region. The text gets smaller when the region has no room for it; without a text the caller draws an image.
[[nodiscard]] auto region_button(const char* label, const Dp_rectangle& region, Button_look look, const char* text) -> bool;
[[nodiscard]] auto region_button(const char* label, const Touch_place& place, Button_look look, const char* text) -> bool;

class Button_colors
{
public:
    ImVec4 fill;
    ImVec4 border;
    ImVec4 symbol;
    ImVec4 text;
};

[[nodiscard]] auto get_button_colors(Button_look look) -> Button_colors;
[[nodiscard]] auto get_group_colors (Key_group group, Button_look look) -> Button_colors; // normal, disabled or selected

class Hexagon_state
{
public:
    bool is_pressed{false};
    bool is_held   {false};
    bool is_hovered{false};
};

// An item that takes the pointer only inside the hexagon in the place (is_in_hexagon()), so that the rectangles of neighbors can overlap
[[nodiscard]] auto hexagon_item(const char* label, const Touch_place& place) -> Hexagon_state;
void draw_hexagon(const Touch_place& place, const ImVec4& fill, const ImVec4& border, float border_dp);
[[nodiscard]] auto get_hexagon_corners(const Touch_place& place) -> std::array<ImVec2, 6>; // clockwise from the top left

// As region_button(), with this shape
[[nodiscard]] auto hexagon_button(const char* label, const Touch_place& place, Button_look look, const char* text) -> bool;
[[nodiscard]] auto hexagon_button(const char* label, const Touch_place& place, const Button_colors& colors, const Button_colors& held_colors, const char* text) -> bool;

[[nodiscard]] auto get_hexagon_text_place(const Touch_place& place) -> Touch_place; // clear of the points, for a line of text in the middle

// A line of text around the height (shares of the hexagon), with the width that the hexagon has there
[[nodiscard]] auto get_hexagon_line_place(const Touch_place& place, float center_share, float height_share) -> Touch_place;

// One character of an icon font, with its middle at the center
void draw_icon(ImFont* icon_font, ImVec2 center, float size, const ImVec4& color, const char* icon);

// The heavier font of fitted_text() for dark letters and those of Button_look::go; nullptr for the usual one
void set_strong_text_font(ImFont* font);

// In one line, smaller when it does not fit; font_size_dp is that with the usual font of 16
void fitted_text(const Touch_place& place, float font_size_dp, ImVec2 align, const ImVec4& color, const char* text);

// An arrow that points up, turned clockwise
void draw_arrow(ImVec2 center, float length, float turn_degrees, const ImVec4& color);

// A part of the window that scrolls by itself and wraps its texts. Call end_region() also when it is false.
[[nodiscard]] auto begin_region(const char* name, const Dp_rectangle& region, float padding_dp = 8.0f, ImGuiWindowFlags extra_flags = 0) -> bool;
void end_region();

} // namespace power_deluxe

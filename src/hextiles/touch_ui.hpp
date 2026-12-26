#pragma once

#include "touch_layout.hpp"

#include <glm/glm.hpp>
#include <imgui/imgui.h>

#include <functional>
#include <vector>

namespace hextiles {

class Page_window;

// The places and the open pages of the touch interface; not used in Ui_mode::desktop (doc/hextiles.md "Touch interface")
class Touch_ui
{
public:
    // After a change of the window, of its safe area or of the scale; in pixels
    void update_layout(glm::vec2 window_size, glm::vec2 safe_position, glm::vec2 safe_size, float pixels_per_dp);
    [[nodiscard]] auto get_layout() const -> const Touch_layout&;

    // The window is a page from now on: it fills the screen, and is drawn while it is the last one that was shown
    void add_page   (Page_window& page);
    void open_page  (Page_window& page); // by the page itself, when it is shown or hidden
    void close_page (Page_window& page);
    void set_page_handler(std::function<void()> handler); // before a page covers the game or another page
    [[nodiscard]] auto get_page() const -> Page_window*; // nullptr while no page covers the game

private:
    Touch_layout              m_layout;
    std::vector<Page_window*> m_pages; // the open ones, the shown one last
    std::function<void()>     m_page_handler;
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

// In one line, smaller when it does not fit; font_size_dp is that with the usual font of 16
void fitted_text(const Touch_place& place, float font_size_dp, ImVec2 align, const ImVec4& color, const char* text);

// An arrow that points up, turned clockwise
void draw_arrow(ImVec2 center, float length, float turn_degrees, const ImVec4& color);

// A part of the window that scrolls by itself and wraps its texts. Call end_region() also when it is false.
[[nodiscard]] auto begin_region(const char* name, const Dp_rectangle& region) -> bool;
void end_region();

} // namespace hextiles

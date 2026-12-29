#pragma once

#include "touch_layout.hpp"

#include <imgui/imgui.h>

namespace power_deluxe {

// The parts of the pages of the touch interface (doc/power_deluxe.md "Pages"); not used in Ui_mode::desktop

// Two columns that scroll by themselves, or one with the content of both, and a row under them that stays in its place, inside of a page body
class Page_columns
{
public:
    [[nodiscard]] auto is_single() const -> bool;

    Dp_rectangle left;
    Dp_rectangle right;
    Dp_rectangle footer; // empty without one
    const char*  right_name{"##right"}; // of begin_region(): in a narrow page that of the left one, which the right one then goes on with
};

[[nodiscard]] auto get_page_columns(const Dp_rectangle& body, float footer_height) -> Page_columns;

// A row: the label at the left, then a control of this size at the right. Draw it and call end_row().
void begin_row(const char* label, ImVec2 control_size);
void end_row  ();

// The width that the control of a text field or a list of a row has
[[nodiscard]] auto get_row_field_width() -> float;

// The number that is being typed in one of the steppers of a page
class Number_entry
{
public:
    void reset();

    ImGuiID id         {0}; // of the stepper, 0: none
    int     value      {0};
    bool    wants_focus{false};
};

// A row with minus, the value and plus; a held button repeats, and a tap on the value opens it for typing. True when the value changed.
[[nodiscard]] auto stepper_row(Number_entry& entry, const char* label, int& value, int minimum, int maximum, int step = 1) -> bool;

// A row that is one item: the label at the left, a switch at the right. True when it was tapped.
[[nodiscard]] auto switch_row(const char* label, bool is_on) -> bool;

// The button that goes on with what the page is for, in its own color
[[nodiscard]] auto primary_button(const char* label, ImVec2 size) -> bool;

// A line of a smaller and weaker text under an item: what a setting means
void explanation(const char* text);

} // namespace power_deluxe

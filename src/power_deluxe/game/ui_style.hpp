#pragma once

#include "types.hpp"

#include <imgui/imgui.h>

namespace power_deluxe {

constexpr ImVec4 good_color   {0.45f, 0.90f, 0.45f, 1.0f};
constexpr ImVec4 bad_color    {1.00f, 0.45f, 0.40f, 1.0f};
constexpr ImVec4 warning_color{1.00f, 0.75f, 0.35f, 1.0f};
constexpr ImVec4 waiting_color{0.60f, 0.75f, 1.00f, 1.0f};
constexpr ImVec4 new_color    {1.00f, 0.90f, 0.35f, 1.0f};

// Of the borders that the map has around them
constexpr ImVec4 fuel_reach_text_color {1.00f, 0.65f, 0.00f, 1.0f};
constexpr ImVec4 fuel_return_text_color{0.39f, 0.92f, 1.00f, 1.0f};

void big_text(const char* text, const ImVec4& color);

// A text that can be clicked, as wide as the window and with as many lines as it needs. Push an ID for each.
[[nodiscard]] auto wrapped_selectable(const char* text, const ImVec4& color) -> bool;

// The rest is as with a mouse in Ui_mode::desktop. In touch mode each item is large enough for a finger, and what has no room in its line begins the next one.

[[nodiscard]] auto get_button_width(const char* label) -> float; // with its padding
[[nodiscard]] auto get_check_width (const char* label) -> float; // of a check box or a radio button
[[nodiscard]] auto get_field_width (float width) -> float;       // of a text or number field; the width is that of scaled()

[[nodiscard]] auto get_combo_width(float width) -> float;        // the same of a combo, with its arrow

// ImGui::SameLine(0, spacing) for an item of this width in pixels; a negative spacing is that of the style
void same_line_for(float width, float spacing = -1.0f);

// A button of this width, that of scaled(), and in touch mode as wide as its label needs
[[nodiscard]] auto sized_button(const char* label, float width) -> bool;
[[nodiscard]] auto hexagon_text_button(const char* label, float width) -> bool; // the same with the shape of the touch interface, and only there
void same_line_for_sized_button(const char* label, float width);

[[nodiscard]] auto small_button  (const char* label) -> bool; // in a line of text

enum class Button_look : unsigned int;

// ImGui::Button() on the desktop, without a look; in touch mode a hexagon of at least 48 dp, wide enough for its label
[[nodiscard]] auto push_button(const char* label, ImVec2 size = ImVec2{0.0f, 0.0f}) -> bool;
[[nodiscard]] auto push_button(const char* label, ImVec2 size, Button_look look) -> bool;
[[nodiscard]] auto get_push_button_width(const char* label) -> float;
[[nodiscard]] auto row_selectable(const char* label, bool is_selected, ImGuiSelectableFlags flags = ImGuiSelectableFlags_None) -> bool; // of a list
void begin_row_image(float height); // of an image before a row_selectable() of the same line, in the middle of its height
void end_row_image  ();
void push_child_text_wrap(); // a child window does not take over the wrapping of its parent; ImGui::PopTextWrapPos() ends it
void align_text_to_row(); // for a text behind a row_selectable()
void same_line_at(float offset); // for such a text in a column; in touch mode it goes to the next line when the column is outside
void next_header_row(float height); // for a header row with tooltips of its own
void table_headers_row();
[[nodiscard]] auto get_table_flags(ImGuiTableFlags desktop_flags) -> ImGuiTableFlags; // no finger moves or resizes a column

// A question in the middle of the screen, a modal popup. Call end_question() only when it is true.
enum class Question_place : unsigned int {
    middle = 0,
    upper // in touch mode at the top, clear of an on-screen keyboard
};
constexpr float question_width = 600.0f;
[[nodiscard]] auto begin_question(const char* title, Question_place place = Question_place::middle, float touch_width = question_width) -> bool; // in dp, at most the screen
void end_question();
[[nodiscard]] auto question_button(const char* label) -> bool;
void same_line_for_question_button(const char* label);

} // namespace power_deluxe

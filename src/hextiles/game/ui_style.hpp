#pragma once

#include "types.hpp"

#include <imgui/imgui.h>

namespace hextiles {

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

} // namespace hextiles

#pragma once

#include <imgui/imgui.h>

namespace editor {

class Amount_scale;

// What the scale shows besides itself.
class Amount_scale_state
{
public:
    float       value     {0.0f};    // that the edit has
    float       limit     {0.0f};    // infinity without one
    const char* limit_text{nullptr}; // null: the scale has no row for it
};

// The size of a scale with its texts, and where its left end is in it.
[[nodiscard]] auto get_amount_scale_size(const Amount_scale& scale, const Amount_scale_state& state) -> ImVec2;
[[nodiscard]] auto get_amount_scale_inset() -> float;

// Draws into the current ImGui window, with the upper left corner of that size at `min`.
void draw_amount_scale(const Amount_scale& scale, const Amount_scale_state& state, ImVec2 min);

} // namespace editor

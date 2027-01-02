#pragma once

#include <glm/glm.hpp>
#include <imgui/imgui.h>

namespace editor {

class Amount_scale;
class Viewport_scene_view;

// What the scale shows besides itself.
class Amount_scale_state
{
public:
    float       value     {0.0f}; // that the edit has: at its limit where the pointer asks for more
    float       limit     {0.0f}; // infinity without one
    const char* limit_text{""};
};

// The rectangle of a scale with its texts: along the axis at its place on the screen, across it only the size counts.
class Amount_scale_area
{
public:
    ImVec2 min  {0.0f, 0.0f};
    ImVec2 size {0.0f, 0.0f};
    ImVec2 start{0.0f, 0.0f}; // the place where the edit started, on the screen
};
[[nodiscard]] auto get_amount_scale_area(const Amount_scale& scale, const Amount_scale_state& state, const Viewport_scene_view& view) -> Amount_scale_area;

// A point of the screen in the coordinates of Amount_scale::get_value().
[[nodiscard]] auto get_amount_scale_pointer(const Viewport_scene_view& view, ImVec2 screen) -> glm::vec2;

// Draws into the current ImGui window, with the area at `min`.
void draw_amount_scale(const Amount_scale& scale, const Amount_scale_state& state, const Viewport_scene_view& view, ImVec2 min);

// From the pointer over the view toward the scale in its window, into the current ImGui window, which shows the view.
void draw_amount_scale_pointer(const Amount_scale& scale, const Viewport_scene_view& view, ImVec2 min);

} // namespace editor

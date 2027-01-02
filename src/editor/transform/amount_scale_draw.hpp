#pragma once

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

// Draws into the current ImGui window, which shows the view.
void draw_amount_scale(const Amount_scale& scale, const Amount_scale_state& state, const Viewport_scene_view& view);

} // namespace editor

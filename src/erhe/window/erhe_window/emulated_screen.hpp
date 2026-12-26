#pragma once

#include <glm/glm.hpp>

namespace erhe::window {

// The screen of another device, for a window of its size (doc/erhe/window.md "Screen of another device").
class Emulated_screen
{
public:
    glm::ivec2 size_in_pixels;
    float      scale_factor; // in place of that of the display

    [[nodiscard]] auto operator==(const Emulated_screen&) const -> bool = default;
};

// Where there is no room for it, the size and the scale get smaller by the same factor, so a layout by the scale stays the same.
[[nodiscard]] auto fit_emulated_screen(const Emulated_screen& screen, glm::ivec2 room_in_pixels) -> Emulated_screen;

} // namespace erhe::window

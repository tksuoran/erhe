#include "erhe_window/emulated_screen.hpp"

#include <algorithm>

namespace erhe::window {

auto fit_emulated_screen(const Emulated_screen& screen, const glm::ivec2 room_in_pixels) -> Emulated_screen
{
    const glm::vec2 size  {screen.size_in_pixels};
    const glm::vec2 room  {room_in_pixels};
    const float     factor{std::min(room.x / size.x, room.y / size.y)};
    if (factor >= 1.0f) {
        return screen;
    }
    return Emulated_screen{
        .size_in_pixels = glm::max(glm::ivec2{factor * size}, glm::ivec2{1}),
        .scale_factor   = factor * screen.scale_factor
    };
}

} // namespace erhe::window

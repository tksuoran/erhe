#include "graph_editor/preview_texture_size.hpp"

#include <algorithm>

namespace editor {

auto get_preview_visibility(const Preview_screen_rect& box, const Preview_screen_rect& clip) -> Preview_visibility
{
    const float margin_x = (box.max_x - box.min_x) * preview_visibility_margin_ratio;
    const float margin_y = (box.max_y - box.min_y) * preview_visibility_margin_ratio;
    const bool  outside =
        (box.max_x < (clip.min_x - margin_x)) ||
        (box.min_x > (clip.max_x + margin_x)) ||
        (box.max_y < (clip.min_y - margin_y)) ||
        (box.min_y > (clip.max_y + margin_y));
    return outside ? Preview_visibility::off_screen : Preview_visibility::visible;
}

namespace {

// Smallest class that is not smaller than display_size, within [64, limit].
auto fitting_class(const float display_size, const int limit) -> int
{
    int size = preview_min_texture_size;
    while ((static_cast<float>(size) < display_size) && ((size * 2) <= limit)) {
        size *= 2;
    }
    return size;
}

} // namespace

auto choose_preview_texture_size(const int current_size, const float display_size, const Preview_visibility visibility, const int max_size) -> int
{
    const int limit = std::max(preview_min_texture_size, std::min(preview_max_texture_size, max_size));
    const int fit   = fitting_class(display_size, limit);
    if (visibility == Preview_visibility::off_screen) {
        if (current_size <= 0) {
            return std::min(fit, preview_off_screen_size_limit);
        }
        return std::min(current_size, preview_off_screen_size_limit);
    }
    if (current_size <= 0) {
        return fit;
    }
    if (static_cast<float>(current_size) < display_size) {
        return fit;
    }
    if (display_size < (preview_shrink_ratio * static_cast<float>(current_size))) {
        return fit;
    }
    return current_size;
}

} // namespace editor

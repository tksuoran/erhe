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

// Total, so that the draw that counts does not depend on the order of the draws.
auto is_larger_draw(const Preview_draw& lhs, const Preview_draw& rhs) -> bool
{
    if (lhs.visibility != rhs.visibility) {
        return lhs.visibility == Preview_visibility::visible;
    }
    return (lhs.display_size != rhs.display_size) ? (lhs.display_size > rhs.display_size) : (lhs.canvas_size > rhs.canvas_size);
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

void Preview_draw_state::note_draw(const std::uint64_t frame_number, const Preview_draw& draw, const int max_texture_size)
{
    if (!m_is_drawn || (m_frame_number != frame_number) || is_larger_draw(draw, m_draw)) {
        m_draw = draw;
    }
    m_frame_number     = frame_number;
    m_max_texture_size = max_texture_size;
    m_is_drawn         = true;
}

void Preview_draw_state::note_hidden()
{
    m_draw.visibility = Preview_visibility::off_screen;
}

auto Preview_draw_state::choose_texture_size(const int current_size) const -> int
{
    return m_is_drawn
        ? choose_preview_texture_size(current_size, m_draw.display_size, m_draw.visibility, m_max_texture_size)
        : preview_undrawn_texture_size;
}

auto Preview_draw_state::get_draw() const -> const Preview_draw&
{
    return m_draw;
}

} // namespace editor

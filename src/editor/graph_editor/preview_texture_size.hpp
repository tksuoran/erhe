#pragma once

namespace editor {

enum class Preview_visibility : unsigned int
{
    visible,
    off_screen
};

inline constexpr int   preview_min_texture_size       {64};
inline constexpr int   preview_max_texture_size       {2048};
inline constexpr int   preview_off_screen_size_limit  {256};
inline constexpr float preview_shrink_ratio           {0.4f};
inline constexpr float preview_visibility_margin_ratio{0.25f};

// A screen rectangle in framebuffer pixels.
class Preview_screen_rect
{
public:
    float min_x{0.0f};
    float min_y{0.0f};
    float max_x{0.0f};
    float max_y{0.0f};
};

// The box is visible when it touches the clip rectangle grown on each side by 25 % of the box size.
[[nodiscard]] auto get_preview_visibility(const Preview_screen_rect& box, const Preview_screen_rect& clip) -> Preview_visibility;

// current_size 0 means no texture yet. The result is a power of two from 64 to min(2048, max_size).
[[nodiscard]] auto choose_preview_texture_size(int current_size, float display_size, Preview_visibility visibility, int max_size) -> int;

} // namespace editor

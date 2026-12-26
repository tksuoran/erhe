#include "erhe_imgui/clip_scissor.hpp"

#include "erhe_graphics/enums.hpp"

#include <algorithm>
#include <cmath>

namespace erhe::imgui {

using erhe::graphics::Surface_transform;

namespace {

// The first pixel whose center is not before the edge, as the rasterizer decides (doc/erhe/imgui.md "Clipping")
[[nodiscard]] auto get_first_pixel(const float edge, const int size) -> int
{
    return static_cast<int>(std::ceil(std::clamp(edge, 0.0f, static_cast<float>(size)) - 0.5f));
}

} // anonymous namespace

auto Scissor_rectangle::is_empty() const -> bool
{
    return (width <= 0) || (height <= 0);
}

auto get_frame_rectangle(const Layout_size layout_size, const Surface_transform transform) -> Scissor_rectangle
{
    const bool is_quarter_turn = (transform == Surface_transform::rotate_90) || (transform == Surface_transform::rotate_270);
    return Scissor_rectangle{
        .x      = 0,
        .y      = 0,
        .width  = is_quarter_turn ? layout_size.height : layout_size.width,
        .height = is_quarter_turn ? layout_size.width  : layout_size.height
    };
}

auto get_clip_rotation(const Surface_transform transform) -> std::array<float, 4>
{
    switch (transform) {
        case Surface_transform::rotate_90:  return { 0.0f, -1.0f,  1.0f,  0.0f};
        case Surface_transform::rotate_180: return {-1.0f,  0.0f,  0.0f, -1.0f};
        case Surface_transform::rotate_270: return { 0.0f,  1.0f, -1.0f,  0.0f};
        default:                            return { 1.0f,  0.0f,  0.0f,  1.0f};
    }
}

auto get_clip_scissor(
    const std::array<float, 4>& clip_rectangle,
    const Layout_size           layout_size,
    const Surface_transform     transform
) -> Scissor_rectangle
{
    const int left   = get_first_pixel(clip_rectangle[0], layout_size.width);
    const int top    = get_first_pixel(clip_rectangle[1], layout_size.height);
    const int right  = get_first_pixel(clip_rectangle[2], layout_size.width);
    const int bottom = get_first_pixel(clip_rectangle[3], layout_size.height);
    const int width  = right - left;
    const int height = bottom - top;
    if ((width <= 0) || (height <= 0)) {
        return Scissor_rectangle{};
    }
    switch (transform) {
        case Surface_transform::rotate_90:  return {.x = layout_size.height - bottom, .y = left,                        .width = height, .height = width};
        case Surface_transform::rotate_180: return {.x = layout_size.width  - right,  .y = layout_size.height - bottom, .width = width,  .height = height};
        case Surface_transform::rotate_270: return {.x = top,                         .y = layout_size.width - right,   .width = height, .height = width};
        default:                            return {.x = left,                        .y = top,                         .width = width,  .height = height};
    }
}

} // namespace erhe::imgui

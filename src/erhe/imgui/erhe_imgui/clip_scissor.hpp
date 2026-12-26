#pragma once

#include <array>

namespace erhe::graphics { enum class Surface_transform : unsigned int; }

namespace erhe::imgui {

// Pixels of the framebuffer, origin top left
class Scissor_rectangle
{
public:
    [[nodiscard]] auto is_empty() const -> bool;

    auto operator==(const Scissor_rectangle&) const -> bool = default;

    int x     {0};
    int y     {0};
    int width {0};
    int height{0};
};

// The size of what ImGui lays out, before the pre-rotation
class Layout_size
{
public:
    int width {0};
    int height{0};
};

// The whole framebuffer: a quarter turn swaps the size.
[[nodiscard]] auto get_frame_rectangle(Layout_size layout_size, erhe::graphics::Surface_transform transform) -> Scissor_rectangle;

// Column-major mat2, which the vertex shader applies to the position in clip space (y up)
[[nodiscard]] auto get_clip_rotation(erhe::graphics::Surface_transform transform) -> std::array<float, 4>;

// The pixels whose centers are in a clip rectangle (left, top, right, bottom) of the layout, turned as get_clip_rotation() turns
[[nodiscard]] auto get_clip_scissor(
    const std::array<float, 4>&       clip_rectangle,
    Layout_size                       layout_size,
    erhe::graphics::Surface_transform transform
) -> Scissor_rectangle;

} // namespace erhe::imgui

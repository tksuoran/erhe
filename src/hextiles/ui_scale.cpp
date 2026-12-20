#include "ui_scale.hpp"

#include <algorithm>
#include <cmath>

namespace hextiles {

namespace {

constexpr float design_font_size = 24.0f;

float s_scale{1.0f};

}

void set_ui_font_size(const float pixels)
{
    s_scale = pixels / design_font_size;
}

auto scaled(const float size) -> float
{
    return std::round(s_scale * size);
}

auto get_image_texel_size(const int image_scale) -> int
{
    constexpr float tolerance = 0.01f;
    return std::max(1, static_cast<int>(std::ceil((s_scale * static_cast<float>(image_scale)) - tolerance)));
}

} // namespace hextiles

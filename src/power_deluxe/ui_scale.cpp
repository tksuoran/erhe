#include "ui_scale.hpp"

#include <algorithm>
#include <cmath>

namespace power_deluxe {

namespace {

constexpr float design_font_size = 24.0f;

constexpr float touch_item_size_dp = 48.0f;

float   s_scale        {1.0f};
float   s_pixels_per_dp{1.0f};
Ui_mode s_ui_mode      {Ui_mode::desktop};

}

void set_ui_mode(const Ui_mode mode)
{
    s_ui_mode = mode;
}

auto get_ui_mode() -> Ui_mode
{
    return s_ui_mode;
}

void set_pixels_per_dp(const float pixels_per_dp)
{
    s_pixels_per_dp = pixels_per_dp;
}

auto dp(const float size) -> float
{
    return std::round(s_pixels_per_dp * size);
}

auto get_pixels_per_dp() -> float
{
    return s_pixels_per_dp;
}

auto get_touch_item_size() -> float
{
    return (s_ui_mode == Ui_mode::touch) ? dp(touch_item_size_dp) : 0.0f;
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

} // namespace power_deluxe

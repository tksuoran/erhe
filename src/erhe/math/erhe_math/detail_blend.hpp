#pragma once

#include <algorithm>
#include <cstddef>
#include <span>

namespace erhe::math {

// The detail weight of weight w and combined height h (doc/erhe/math.md
// "Detail blend"); the CPU twin of erhe_detail_blend() in
// res/shaders/erhe_detail_blend.glsl, in the same arithmetic.
[[nodiscard]] constexpr auto detail_blend(
    const float w,
    const float h,
    const float influence,
    const float width,
    const float pixel_width
) -> float
{
    const float s = std::max(std::max(width, pixel_width), 1.0e-4f);
    const float d = std::clamp(((h - 1.0f + w) / s) + w, 0.0f, 1.0f);
    return w + ((d - w) * influence);
}

inline constexpr std::size_t max_layer_height_blend_count = 8;

// The coverage of each layer relative to the layers below it, r_k = w_k / (w_0 + .. + w_k), 0 where that sum is 0
// (doc/erhe/math.md "Layer height blend"). The CPU twin of erhe_layer_coverages().
constexpr void layer_coverages(
    const std::span<const float, max_layer_height_blend_count> weights,
    const std::span<float, max_layer_height_blend_count>       out_coverages
)
{
    float below = 0.0f;
    for (std::size_t k = 0; k < max_layer_height_blend_count; ++k) {
        below += weights[k];
        out_coverages[k] = (below > 0.0f) ? (weights[k] / below) : 0.0f;
    }
}

// The upper side's height: the polarity of the order rule (a layer shows first where the height map is low).
[[nodiscard]] constexpr auto layer_upper_height(const float h) -> float
{
    return 1.0f - h;
}

// The score of the upper side minus that of the lower side, the input the pixel width is taken of.
[[nodiscard]] constexpr auto layer_height_score_difference(const float r, const float h) -> float
{
    const float w_max = std::max(r, 1.0f - r);
    return (layer_upper_height(h) + (r / w_max)) - (h + ((1.0f - r) / w_max));
}

// The mask of a layer of relative coverage r over the layers below it at the shared height h. The CPU twin of
// erhe_layer_height_mask().
[[nodiscard]] constexpr auto layer_height_mask(const float r, const float h, const float influence, const float width, const float pixel_width) -> float
{
    const float s       = std::max(std::max(width, pixel_width), 1.0e-4f);
    const float w_max   = std::max(r, 1.0f - r);
    const float x_lower = h + ((1.0f - r) / w_max);
    const float x_upper = layer_upper_height(h) + (r / w_max);
    const float m       = std::max(x_lower, x_upper);
    const float d_lower = (1.0f - r) * std::max(x_lower - m + s, 0.0f);
    const float d_upper = r * std::max(x_upper - m + s, 0.0f);
    return r + (((d_upper / (d_lower + d_upper)) - r) * influence);
}

// The blend weights of 8 layers of relative coverages r (layer_coverages()) at the shared height h: each layer's mask
// over the layers above it, W_k = m_k * prod_{j > k} (1 - m_j). The CPU twin of erhe_layer_height_blend().
constexpr void layer_height_blend(
    const std::span<const float, max_layer_height_blend_count> coverages,
    const float                                                h,
    const float                                                influence,
    const float                                                width,
    const std::span<const float, max_layer_height_blend_count> pixel_widths,
    const std::span<float, max_layer_height_blend_count>       out_blend
)
{
    float rest = 1.0f;
    for (std::size_t i = max_layer_height_blend_count; i > 0; --i) {
        const std::size_t k = i - 1;
        const float       m = layer_height_mask(coverages[k], h, influence, width, pixel_widths[k]);
        out_blend[k] = m * rest;
        rest *= (1.0f - m);
    }
}

} // namespace erhe::math

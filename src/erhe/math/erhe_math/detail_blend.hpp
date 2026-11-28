#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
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

// The score a layer's blend compares (doc/erhe/math.md "Layer height blend").
[[nodiscard]] constexpr auto layer_height_blend_score(const float w, const float h, const float w_max) -> float
{
    return h + (w / w_max);
}

// The blend weights of 8 layers of weights summing to 1 and heights in [0, 1]; bit i of height_mask is set when
// layer i has a height texture (doc/erhe/math.md "Layer height blend"). The CPU twin of erhe_layer_height_blend()
// in res/shaders/erhe_detail_blend.glsl, in the same arithmetic.
constexpr void layer_height_blend(
    const std::span<const float, max_layer_height_blend_count> weights,
    const std::span<const float, max_layer_height_blend_count> heights,
    const uint32_t                                             height_mask,
    const float                                                influence,
    const float                                                width,
    const float                                                pixel_width,
    const std::span<float, max_layer_height_blend_count>       out_blend
)
{
    constexpr std::size_t count = max_layer_height_blend_count;
    // The heights act as far as the layers that have one cover the fragment.
    float height_share = 0.0f;
    float w_max        = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        w_max = std::max(w_max, weights[i]);
        if ((weights[i] > 0.0f) && ((height_mask & (1u << i)) != 0u)) {
            height_share += weights[i];
        }
    }
    if (height_share <= 0.0f) {
        for (std::size_t i = 0; i < count; ++i) {
            out_blend[i] = weights[i];
        }
        return;
    }
    const float k = influence * height_share;
    const float s = std::max(std::max(width, pixel_width), 1.0e-4f);
    float m = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        if (weights[i] > 0.0f) {
            m = std::max(m, layer_height_blend_score(weights[i], heights[i], w_max));
        }
    }
    std::array<float, max_layer_height_blend_count> d{};
    float d_sum = 0.0f;
    for (std::size_t i = 0; i < count; ++i) {
        d[i] = weights[i] * std::max(layer_height_blend_score(weights[i], heights[i], w_max) - m + s, 0.0f);
        d_sum += d[i];
    }
    for (std::size_t i = 0; i < count; ++i) {
        out_blend[i] = weights[i] + (((d[i] / d_sum) - weights[i]) * k);
    }
}

} // namespace erhe::math

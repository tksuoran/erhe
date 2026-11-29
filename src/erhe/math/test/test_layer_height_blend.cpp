#include "erhe_math/detail_blend.hpp"

#include <gtest/gtest.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <random>

namespace {

using erhe::math::layer_coverages;
using erhe::math::layer_height_blend;
using erhe::math::layer_height_mask;
using erhe::math::layer_height_score_difference;
using erhe::math::max_layer_height_blend_count;

using Layers = std::array<float, max_layer_height_blend_count>;

constexpr std::array<float, 5> c_influences   {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
constexpr std::array<float, 6> c_widths       {0.0f, 1.0e-5f, 0.01f, 0.2f, 0.6f, 1.0f};
constexpr std::array<float, 4> c_pixel_widths {0.0f, 0.001f, 0.05f, 0.5f};

// Rounding of the coverages and the products of the composite.
constexpr float c_rounding = 1.0e-5f;

[[nodiscard]] auto blend(const Layers& weights, const float h, const float influence, const float width, const float pixel_width) -> Layers
{
    Layers coverages{};
    layer_coverages(weights, coverages);
    Layers pixel_widths{};
    pixel_widths.fill(pixel_width);
    Layers result{};
    layer_height_blend(coverages, h, influence, width, pixel_widths, result);
    return result;
}

// 1 .. 8 active layers at random entries, about a third of the entries of weight 0, summing to 1.
[[nodiscard]] auto random_weights(std::mt19937& random) -> Layers
{
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    Layers weights{};
    float  sum = 0.0f;
    for (float& w : weights) {
        w = (unit(random) < 0.35f) ? 0.0f : (0.01f + unit(random));
        sum += w;
    }
    if (sum == 0.0f) {
        weights[3] = 1.0f;
        sum = 1.0f;
    }
    for (float& w : weights) {
        w /= sum;
    }
    return weights;
}

[[nodiscard]] constexpr auto single_layer_result() -> float
{
    const Layers coverages{0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    const Layers pixel_widths{};
    Layers       result{};
    layer_height_blend(coverages, 0.3f, 1.0f, 0.2f, pixel_widths, result);
    return result[1];
}
static_assert(single_layer_result() == 1.0f);

TEST(Layer_height_blend, the_mask_is_0_at_coverage_0_1_at_coverage_1_and_the_coverage_at_influence_0)
{
    for (int i = 0; i <= 20; ++i) {
        const float h = static_cast<float>(i) / 20.0f;
        for (const float influence : c_influences) {
            for (const float width : c_widths) {
                for (const float pixel_width : c_pixel_widths) {
                    EXPECT_EQ(layer_height_mask(0.0f, h, influence, width, pixel_width), 0.0f);
                    EXPECT_EQ(layer_height_mask(1.0f, h, influence, width, pixel_width), 1.0f);
                }
            }
        }
        for (int j = 0; j <= 20; ++j) {
            const float r = static_cast<float>(j) / 20.0f;
            EXPECT_EQ(layer_height_mask(r, h, 0.0f, 0.2f, 0.0f), r);
        }
    }
}

// W_k = r_k * prod_{j > k} (1 - r_j) = (w_k / S_k) * prod_{j > k} (S_{j-1} / S_j) = w_k / S_7.
TEST(Layer_height_blend, influence_0_gives_the_weights)
{
    std::mt19937 random{1u};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    for (int trial = 0; trial < 5000; ++trial) {
        const Layers weights = random_weights(random);
        const float  h       = unit(random);
        for (const float width : c_widths) {
            const Layers result = blend(weights, h, 0.0f, width, 0.0f);
            for (std::size_t k = 0; k < max_layer_height_blend_count; ++k) {
                EXPECT_NEAR(result[k], weights[k], c_rounding) << "entry " << k;
            }
        }
    }
}

TEST(Layer_height_blend, outputs_sum_to_one_stay_in_the_unit_range_and_weight_0_gives_0)
{
    std::mt19937 random{2u};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    for (int trial = 0; trial < 2000; ++trial) {
        const Layers weights = random_weights(random);
        const float  h       = unit(random);
        for (const float influence : c_influences) {
            for (const float width : c_widths) {
                for (const float pixel_width : c_pixel_widths) {
                    const Layers result = blend(weights, h, influence, width, pixel_width);
                    float sum = 0.0f;
                    for (std::size_t k = 0; k < max_layer_height_blend_count; ++k) {
                        EXPECT_TRUE(std::isfinite(result[k]));
                        EXPECT_GE(result[k], 0.0f);
                        EXPECT_LE(result[k], 1.0f + c_rounding);
                        if (weights[k] == 0.0f) {
                            EXPECT_EQ(result[k], 0.0f);
                        }
                        sum += result[k];
                    }
                    EXPECT_NEAR(sum, 1.0f, c_rounding);
                }
            }
        }
    }
    // A single layer of weight 1 gets exactly 1, at any entry and height.
    for (std::size_t one = 0; one < max_layer_height_blend_count; ++one) {
        Layers weights{};
        weights[one] = 1.0f;
        for (const float h : {0.0f, 0.3f, 1.0f}) {
            const Layers result = blend(weights, h, 1.0f, 0.2f, 0.0f);
            for (std::size_t k = 0; k < max_layer_height_blend_count; ++k) {
                EXPECT_EQ(result[k], (k == one) ? 1.0f : 0.0f);
            }
        }
    }
}

// Two layers: the upper entry grows first where the height is low; at coverage 0.5 and a hard width the split is h = 0.5.
TEST(Layer_height_blend, two_layers_the_upper_entry_fills_the_low_parts)
{
    const auto upper = [](const float w_upper, const float h, const float width, const float pixel_width) -> float {
        const Layers weights{1.0f - w_upper, w_upper, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        return blend(weights, h, 1.0f, width, pixel_width)[1];
    };
    EXPECT_EQ(upper(0.5f, 0.45f, 0.0f, 0.0f), 1.0f);
    EXPECT_EQ(upper(0.5f, 0.55f, 0.0f, 0.0f), 0.0f);
    EXPECT_NEAR(upper(0.5f, 0.5f, 0.0f, 0.0f), 0.5f, 1.0e-6f);
    for (const float w : {0.3f, 0.5f, 0.7f}) {
        EXPECT_GT(upper(w, 0.05f, 0.2f, 0.0f), w);
        EXPECT_LT(upper(w, 0.95f, 0.2f, 0.0f), w);
    }
    // Monotone: the upper share rises with its weight and falls as the height rises.
    for (const float width : c_widths) {
        for (int i = 0; i <= 20; ++i) {
            const float h = static_cast<float>(i) / 20.0f;
            float previous = -1.0f;
            for (int j = 0; j <= 50; ++j) {
                const float value = upper(static_cast<float>(j) / 50.0f, h, width, 0.0f);
                EXPECT_GE(value, previous - c_rounding);
                previous = value;
            }
        }
        for (int j = 0; j <= 20; ++j) {
            const float w = static_cast<float>(j) / 20.0f;
            float previous = 2.0f;
            for (int i = 0; i <= 50; ++i) {
                const float value = upper(w, static_cast<float>(i) / 50.0f, width, 0.0f);
                EXPECT_LE(value, previous + c_rounding);
                previous = value;
            }
        }
    }
    // The pixel width widens the hard boundary into a ramp; a width of 1 is soft.
    const float filtered = upper(0.5f, 0.45f, 0.0f, 0.5f);
    EXPECT_GT(filtered, 0.5f);
    EXPECT_LT(filtered, 1.0f);
    const float soft = upper(0.5f, 0.45f, 1.0f, 0.0f);
    EXPECT_GT(soft, 0.5f);
    EXPECT_LT(soft, 0.6f);
}

// Swapping two entries swaps which of the two lies over the other: the materials' shares are not symmetric.
TEST(Layer_height_blend, the_order_decides_which_entry_fills_the_low_parts)
{
    for (const float h : {0.1f, 0.3f}) {
        const Layers first {0.5f, 0.5f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        const Layers result = blend(first, h, 1.0f, 0.2f, 0.0f);
        // Material A at entry 0, B at entry 1: B (upper) fills the low height. Swapped, A is upper and fills it.
        const float b_share_unswapped = result[1];
        const float b_share_swapped   = result[0];
        EXPECT_GT(b_share_unswapped, 0.5f);
        EXPECT_LT(b_share_swapped, 0.5f);
    }
    // Three layers: entry 2 lies over entries 0 and 1, entry 1 over entry 0.
    const Layers weights{0.34f, 0.33f, 0.33f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    const Layers low  = blend(weights, 0.05f, 1.0f, 0.05f, 0.0f);
    const Layers high = blend(weights, 0.95f, 1.0f, 0.05f, 0.0f);
    EXPECT_GT(low[2], 0.9f);
    EXPECT_GT(high[0], 0.9f);
}

// Each output moves by at most c_lipschitz * e / s when every weight and the height move by at most e; a weight
// reaching 0 included.
TEST(Layer_height_blend, is_continuous)
{
    constexpr float c_lipschitz = 64.0f;
    std::mt19937 random{4u};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    for (const float e : {1.0e-4f, 1.0e-5f}) {
        std::uniform_real_distribution<float> step{-e, e};
        for (int trial = 0; trial < 5000; ++trial) {
            const Layers weights = random_weights(random);
            const float  h       = unit(random);
            Layers moved = weights;
            float  sum   = 0.0f;
            for (float& w : moved) {
                w = (w > 0.0f) ? std::max(w + step(random), 0.0f) : ((unit(random) < 0.5f) ? (e * unit(random)) : 0.0f);
                sum += w;
            }
            for (float& w : moved) {
                w /= sum;
            }
            const float moved_h = std::clamp(h + step(random), 0.0f, 1.0f);
            for (const float width : {0.01f, 0.2f, 1.0f}) {
                const Layers a = blend(weights, h, 1.0f, width, 0.0f);
                const Layers b = blend(moved, moved_h, 1.0f, width, 0.0f);
                for (std::size_t k = 0; k < max_layer_height_blend_count; ++k) {
                    EXPECT_LE(std::abs(a[k] - b[k]), (c_lipschitz * e) / width) << "e " << e << " width " << width << " entry " << k;
                }
            }
        }
    }
    // A vanishing upper entry fades out, whatever the height.
    for (const float e : {1.0e-4f, 1.0e-6f}) {
        const Layers weights{0.5f - (0.5f * e), 0.5f - (0.5f * e), e, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
        const Layers result = blend(weights, 0.0f, 1.0f, 0.2f, 0.0f);
        EXPECT_LE(result[2], (4.0f * e) / 0.2f) << "e " << e;
    }
}

// The pixel width input: the score difference is continuous in the coverage and the height.
TEST(Layer_height_blend, the_score_difference_is_continuous)
{
    for (int i = 0; i <= 100; ++i) {
        const float r = static_cast<float>(i) / 100.0f;
        for (const float h : {0.0f, 0.5f, 1.0f}) {
            const float a = layer_height_score_difference(r, h);
            const float b = layer_height_score_difference(std::min(r + 1.0e-4f, 1.0f), h);
            EXPECT_LE(std::abs(a - b), 1.0e-3f);
        }
    }
    EXPECT_FLOAT_EQ(layer_height_score_difference(0.5f, 0.5f), 0.0f);
}

} // namespace

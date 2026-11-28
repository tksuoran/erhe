#include "erhe_math/detail_blend.hpp"

#include <gtest/gtest.h>

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <random>

namespace {

using erhe::math::layer_height_blend;
using erhe::math::layer_height_blend_score;
using erhe::math::max_layer_height_blend_count;

using Layers = std::array<float, max_layer_height_blend_count>;

constexpr std::array<float, 5> c_influences   {0.0f, 0.25f, 0.5f, 0.75f, 1.0f};
constexpr std::array<float, 6> c_widths       {0.0f, 1.0e-5f, 0.01f, 0.2f, 0.6f, 1.0f};
constexpr std::array<float, 4> c_pixel_widths {0.0f, 0.001f, 0.05f, 0.5f};

// Rounding of the normalization and the last mix step.
constexpr float c_rounding = 1.0e-5f;

constexpr uint32_t c_all_heights = 0xffu;

// One blend input: the layers from count on have weight 0.
class Blend_input
{
public:
    std::size_t count{0};
    Layers      weights{};
    Layers      heights{};
    uint32_t    height_mask{c_all_heights};
};

[[nodiscard]] auto blend(const Blend_input& input, const float influence, const float width, const float pixel_width) -> Layers
{
    Layers result{};
    layer_height_blend(input.weights, input.heights, input.height_mask, influence, width, pixel_width, result);
    return result;
}

// A random height mask; a layer without a height has height 0.5, as the shader reads it.
void randomize_heights(Blend_input& input, std::mt19937& random)
{
    std::uniform_int_distribution<uint32_t> mask_distribution{0u, c_all_heights};
    input.height_mask = mask_distribution(random);
    for (std::size_t i = 0; i < max_layer_height_blend_count; ++i) {
        if ((input.height_mask & (1u << i)) == 0u) {
            input.heights[i] = 0.5f;
        }
    }
}

void normalize(Blend_input& input)
{
    float sum = 0.0f;
    for (std::size_t i = 0; i < input.count; ++i) {
        sum += input.weights[i];
    }
    for (std::size_t i = 0; i < input.count; ++i) {
        input.weights[i] /= sum;
    }
}

// 2 .. 8 layers, about a third of them of weight 0 (layer 0 never), heights in [0, 1].
[[nodiscard]] auto random_input(std::mt19937& random) -> Blend_input
{
    std::uniform_int_distribution<std::size_t> count_distribution{2, max_layer_height_blend_count};
    std::uniform_real_distribution<float>       unit{0.0f, 1.0f};
    Blend_input input{};
    input.count = count_distribution(random);
    for (std::size_t i = 0; i < input.count; ++i) {
        const bool zero = (i > 0) && (unit(random) < 0.35f);
        input.weights[i] = zero ? 0.0f : (0.01f + unit(random));
        input.heights[i] = unit(random);
    }
    normalize(input);
    return input;
}

// The denominator of the blend, computed as layer_height_blend() does.
[[nodiscard]] auto d_sum(const Blend_input& input, const float width, const float pixel_width) -> float
{
    const float s     = std::max(std::max(width, pixel_width), 1.0e-4f);
    float       w_max = 0.0f;
    for (std::size_t i = 0; i < input.count; ++i) {
        w_max = std::max(w_max, input.weights[i]);
    }
    float m = 0.0f;
    for (std::size_t i = 0; i < input.count; ++i) {
        if (input.weights[i] > 0.0f) {
            m = std::max(m, layer_height_blend_score(input.weights[i], input.heights[i], w_max));
        }
    }
    float sum = 0.0f;
    for (std::size_t i = 0; i < input.count; ++i) {
        sum += input.weights[i] * std::max(layer_height_blend_score(input.weights[i], input.heights[i], w_max) - m + s, 0.0f);
    }
    return sum;
}

[[nodiscard]] constexpr auto single_layer_result() -> float
{
    const Layers weights{0.0f, 1.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f, 0.0f};
    const Layers heights{1.0f, 0.0f, 1.0f, 0.5f, 0.5f, 0.5f, 0.5f, 0.5f};
    Layers       result{};
    layer_height_blend(weights, heights, c_all_heights, 1.0f, 0.2f, 0.0f, result);
    return result[1];
}
static_assert(single_layer_result() == 1.0f);

TEST(Layer_height_blend, weight_zero_gives_zero_and_weight_one_gives_one)
{
    std::mt19937 random{1u};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    for (std::size_t count = 1; count <= max_layer_height_blend_count; ++count) {
        for (std::size_t one = 0; one < count; ++one) {
            for (int trial = 0; trial < 20; ++trial) {
                Blend_input input{};
                input.count = count;
                for (std::size_t i = 0; i < count; ++i) {
                    input.weights[i] = (i == one) ? 1.0f : 0.0f;
                    input.heights[i] = unit(random);
                }
                for (const float influence : c_influences) {
                    for (const float width : c_widths) {
                        for (const float pixel_width : c_pixel_widths) {
                            const Layers result = blend(input, influence, width, pixel_width);
                            for (std::size_t i = 0; i < count; ++i) {
                                EXPECT_EQ(result[i], (i == one) ? 1.0f : 0.0f) << "count " << count << " layer " << i;
                            }
                        }
                    }
                }
            }
        }
    }
    // A layer of weight 0 among layers of other weights gets exactly 0.
    for (int trial = 0; trial < 2000; ++trial) {
        Blend_input input = random_input(random);
        randomize_heights(input, random);
        const Layers      result = blend(input, 1.0f, 0.2f, 0.0f);
        for (std::size_t i = 0; i < input.count; ++i) {
            if (input.weights[i] == 0.0f) {
                EXPECT_EQ(result[i], 0.0f);
            }
        }
    }
}

TEST(Layer_height_blend, outputs_sum_to_one_and_stay_in_the_unit_range)
{
    std::mt19937 random{2u};
    for (int trial = 0; trial < 2000; ++trial) {
        const Blend_input input = random_input(random);
        Blend_input mixed = input;
        randomize_heights(mixed, random);
        for (const float influence : c_influences) {
            const Layers result = blend(mixed, influence, 0.2f, 0.0f);
            float sum = 0.0f;
            for (std::size_t i = 0; i < mixed.count; ++i) {
                sum += result[i];
            }
            EXPECT_NEAR(sum, 1.0f, c_rounding);
        }
        for (const float influence : c_influences) {
            for (const float width : c_widths) {
                for (const float pixel_width : c_pixel_widths) {
                    // The layer of the greatest score has d = w * s' > 0.
                    ASSERT_GT(d_sum(input, width, pixel_width), 0.0f);
                    const Layers result = blend(input, influence, width, pixel_width);
                    float sum = 0.0f;
                    for (std::size_t i = 0; i < input.count; ++i) {
                        EXPECT_TRUE(std::isfinite(result[i]));
                        EXPECT_GE(result[i], 0.0f - c_rounding);
                        EXPECT_LE(result[i], 1.0f + c_rounding);
                        sum += result[i];
                    }
                    EXPECT_NEAR(sum, 1.0f, c_rounding);
                }
            }
        }
    }
}

TEST(Layer_height_blend, without_heights_the_weights_are_kept)
{
    std::mt19937 random{6u};
    for (int trial = 0; trial < 2000; ++trial) {
        Blend_input input = random_input(random);
        input.height_mask = 0u;
        for (const float width : c_widths) {
            const Layers result = blend(input, 1.0f, width, 0.0f);
            for (std::size_t i = 0; i < max_layer_height_blend_count; ++i) {
                EXPECT_EQ(result[i], input.weights[i]);
            }
        }
        // A layer of weight 0 with a height is no height in the fragment.
        input.height_mask = 0u;
        for (std::size_t i = 0; i < max_layer_height_blend_count; ++i) {
            if (input.weights[i] == 0.0f) {
                input.height_mask |= (1u << i);
            }
        }
        const Layers result = blend(input, 1.0f, 0.2f, 0.0f);
        for (std::size_t i = 0; i < max_layer_height_blend_count; ++i) {
            EXPECT_EQ(result[i], input.weights[i]);
        }
    }
}

TEST(Layer_height_blend, zero_influence_gives_the_weights)
{
    std::mt19937 random{3u};
    for (int trial = 0; trial < 2000; ++trial) {
        Blend_input input = random_input(random);
        randomize_heights(input, random);
        for (const float width : c_widths) {
            const Layers result = blend(input, 0.0f, width, 0.0f);
            for (std::size_t i = 0; i < input.count; ++i) {
                EXPECT_EQ(result[i], input.weights[i]);
            }
        }
    }
}

// Each output moves by at most c_lipschitz * e / s' when every weight and height moves by at most e.
TEST(Layer_height_blend, is_continuous)
{
    constexpr float c_lipschitz = 64.0f;
    std::mt19937 random{4u};
    std::uniform_real_distribution<float> unit{0.0f, 1.0f};
    for (const float e : {1.0e-4f, 1.0e-5f}) {
        std::uniform_real_distribution<float> step{-e, e};
        for (int trial = 0; trial < 5000; ++trial) {
            Blend_input input = random_input(random);
            randomize_heights(input, random);
            Blend_input moved = input;
            for (std::size_t i = 0; i < input.count; ++i) {
                // A layer of weight 0 may become a layer of weight up to e.
                moved.weights[i] = (input.weights[i] > 0.0f)
                    ? std::max(input.weights[i] + step(random), 0.0f)
                    : ((unit(random) < 0.5f) ? (e * unit(random)) : 0.0f);
                if ((input.height_mask & (1u << i)) != 0u) {
                    moved.heights[i] = std::clamp(input.heights[i] + step(random), 0.0f, 1.0f);
                }
            }
            normalize(moved);
            for (const float width : {0.01f, 0.2f, 1.0f}) {
                const Layers a = blend(input, 1.0f, width, 0.0f);
                const Layers b = blend(moved, 1.0f, width, 0.0f);
                for (std::size_t i = 0; i < input.count; ++i) {
                    EXPECT_LE(std::abs(a[i] - b[i]), (c_lipschitz * e) / width) << "e " << e << " width " << width << " layer " << i;
                }
            }
        }
    }

    for (const float width : {0.01f, 0.2f}) {
        // A vanishing layer of the greatest height does not take over the fragment.
        for (const float e : {1.0e-4f, 1.0e-5f, 1.0e-6f}) {
            Blend_input input{};
            input.count   = 3;
            input.weights = {0.5f - (0.5f * e), 0.5f - (0.5f * e), e};
            input.heights = {0.0f, 0.0f, 1.0f};
            const Layers result = blend(input, 1.0f, width, 0.0f);
            EXPECT_LE(result[2], (2.0f * e) / width) << "e " << e << " width " << width;
            EXPECT_NEAR(result[0], 0.5f, (2.0f * e) / width) << "e " << e << " width " << width;
            // The only layer with a height vanishing: the blend fades to the weights.
            input.height_mask = 0x4u;
            input.heights[0]  = 0.5f;
            input.heights[1]  = 0.5f;
            const Layers faded = blend(input, 1.0f, width, 0.0f);
            for (std::size_t i = 0; i < 3; ++i) {
                EXPECT_NEAR(faded[i], input.weights[i], 2.0f * e) << "e " << e << " width " << width;
            }
        }

        // The greatest score switching between two layers: heights crossing at equal weights.
        const float e = 1.0e-5f;
        Blend_input below{};
        below.count   = 2;
        below.weights = {0.5f, 0.5f};
        below.heights = {0.5f - e, 0.5f + e};
        Blend_input above = below;
        above.heights = {0.5f + e, 0.5f - e};
        const Layers a = blend(below, 1.0f, width, 0.0f);
        const Layers b = blend(above, 1.0f, width, 0.0f);
        EXPECT_LE(std::abs(a[0] - b[0]), (4.0f * e) / width) << "width " << width;
        EXPECT_NEAR(a[0], 0.5f, (2.0f * e) / width) << "width " << width;
    }
}

// With every layer having a height: varying w_i from 0 to 1, the other weights keep their ratios (each scaled by
// (1 - w_i) / (1 - their old w_i)), b_i never falls. Varying h_i of a layer with a height from 0 to 1, the others
// fixed, b_i never falls, whichever layers have heights.
TEST(Layer_height_blend, rises_with_its_weight_and_its_height)
{
    constexpr int c_steps = 50;
    std::mt19937 random{5u};
    std::uniform_int_distribution<std::size_t> layer_distribution{0, max_layer_height_blend_count - 1};
    for (int trial = 0; trial < 2000; ++trial) {
        const Blend_input input = random_input(random);
        const std::size_t i     = layer_distribution(random) % input.count;
        const float       rest  = 1.0f - input.weights[i];
        if (rest <= 0.0f) {
            continue; // no other layer has weight to rescale
        }
        for (const float width : c_widths) {
            for (const float influence : {0.5f, 1.0f}) {
                float previous = -1.0f;
                for (int j = 0; j <= c_steps; ++j) {
                    const float w_i = static_cast<float>(j) / static_cast<float>(c_steps);
                    Blend_input varied = input;
                    for (std::size_t k = 0; k < input.count; ++k) {
                        varied.weights[k] = (k == i) ? w_i : ((input.weights[k] * (1.0f - w_i)) / rest);
                    }
                    const float value = blend(varied, influence, width, 0.0f)[i];
                    EXPECT_GE(value, previous - c_rounding) << "w_i " << w_i << " width " << width;
                    previous = value;
                }
                previous = -1.0f;
                Blend_input mixed = input;
                randomize_heights(mixed, random);
                mixed.height_mask |= (1u << i);
                for (int j = 0; j <= c_steps; ++j) {
                    Blend_input varied = mixed;
                    varied.heights[i] = static_cast<float>(j) / static_cast<float>(c_steps);
                    const float value = blend(varied, influence, width, 0.0f)[i];
                    EXPECT_GE(value, previous - c_rounding) << "h_i " << varied.heights[i] << " width " << width;
                    previous = value;
                }
            }
        }
    }
}

TEST(Layer_height_blend, at_equal_weights_the_greater_height_shows)
{
    for (std::size_t count = 2; count <= max_layer_height_blend_count; ++count) {
        Blend_input input{};
        input.count = count;
        for (std::size_t i = 0; i < count; ++i) {
            input.weights[i] = 1.0f / static_cast<float>(count);
            input.heights[i] = 0.1f * static_cast<float>(i % 4);
        }
        input.heights[count / 2] = 0.9f;
        const Layers result = blend(input, 1.0f, 0.2f, 0.0f);
        // The highest layer is more than the width above every other: it alone shows.
        for (std::size_t i = 0; i < count; ++i) {
            EXPECT_EQ(result[i], (i == (count / 2)) ? 1.0f : 0.0f) << "count " << count << " layer " << i;
        }
    }
}

// Two layers of equal height at the default width: the weight 0 .. 4/9 draws 0, 5/9 .. 1 draws 1, a ramp between.
TEST(Layer_height_blend, equal_heights_at_the_default_width)
{
    Blend_input input{};
    input.count   = 2;
    input.heights = {0.5f, 0.5f};
    const auto b0 = [&input](const float w) -> float {
        input.weights = {w, 1.0f - w};
        return blend(input, 1.0f, 0.2f, 0.0f)[0];
    };
    EXPECT_NEAR(b0(0.4f),  0.0f,       1.0e-6f);
    EXPECT_NEAR(b0(0.44f), 0.0f,       1.0e-6f);
    EXPECT_GT  (b0(0.45f), 0.0f);
    EXPECT_NEAR(b0(0.45f), 0.0692308f, 1.0e-5f);
    EXPECT_NEAR(b0(0.5f),  0.5f,       1.0e-6f);
    EXPECT_NEAR(b0(0.55f), 0.9307692f, 1.0e-5f);
    EXPECT_NEAR(b0(0.56f), 1.0f,       1.0e-6f);
}

TEST(Layer_height_blend, a_narrow_width_is_hard_and_a_wide_width_soft)
{
    Blend_input input{};
    input.count   = 2;
    input.weights = {0.5f, 0.5f};
    input.heights = {0.55f, 0.5f};
    // Width near 0: the higher layer alone shows.
    const Layers hard = blend(input, 1.0f, 0.0f, 0.0f);
    EXPECT_EQ(hard[0], 1.0f);
    EXPECT_EQ(hard[1], 0.0f);
    // Width 1: both show, the higher one more.
    const Layers soft = blend(input, 1.0f, 1.0f, 0.0f);
    EXPECT_GT(soft[0], 0.5f);
    EXPECT_LT(soft[0], 0.6f);
    EXPECT_GT(soft[1], 0.4f);
    // The pixel width widens the hard boundary into a ramp.
    const Layers filtered = blend(input, 1.0f, 0.0f, 0.1f);
    EXPECT_GT(filtered[1], 0.0f);
    EXPECT_LT(filtered[1], 0.5f);
}

} // namespace

#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include "erhe_verify/verify.hpp"

#include <glm/gtc/noise.hpp>

#include <algorithm>
#include <cmath>

namespace erhe::terrain {

namespace {

auto mix_bits(std::uint32_t value) -> std::uint32_t
{
    value ^= value >> 16u;
    value *= 0x7feb352du;
    value ^= value >> 15u;
    value *= 0x846ca68bu;
    value ^= value >> 16u;
    return value;
}

// An offset in [0, 256) noise units per seed and octave, so seeds pick different parts of the noise.
auto octave_offset(const std::uint32_t seed, const int octave) -> glm::vec2
{
    const std::uint32_t a = mix_bits(seed ^ mix_bits(static_cast<std::uint32_t>((2 * octave) + 1)));
    const std::uint32_t b = mix_bits(a ^ 0x9e3779b9u);
    const float         x = static_cast<float>(a >> 8u) / static_cast<float>(1u << 16u);
    const float         y = static_cast<float>(b >> 8u) / static_cast<float>(1u << 16u);
    return glm::vec2{x, y};
}

}

auto is_valid_noise_parameters(const Noise_parameters& noise) -> bool
{
    return
        (noise.octave_count >= min_noise_octave_count) &&
        (noise.octave_count <= max_noise_octave_count) &&
        (std::fabs(noise.amplitude) <= max_noise_amplitude) &&
        (noise.feature_size >= min_noise_feature_size) &&
        (noise.feature_size <= max_noise_feature_size);
}

auto sample_noise(const Noise_parameters& noise, const glm::vec2 position) -> float
{
    ERHE_VERIFY(is_valid_noise_parameters(noise));
    float sum        = 0.0f;
    float amplitude  = noise.amplitude;
    float wavelength = noise.feature_size;
    for (int octave = 0; octave < noise.octave_count; ++octave) {
        const glm::vec2 p     = (position / wavelength) + octave_offset(noise.seed, octave);
        const float     value = glm::simplex(p);
        const float     term  = amplitude * value;
        sum        = sum + term;
        amplitude  = 0.5f * amplitude;
        wavelength = 0.5f * wavelength;
    }
    return sum;
}

void fill_region(Terrain_data& terrain, const glm::ivec2 region_coordinate, const Region_fill& fill)
{
    Region* const region = terrain.find_region(region_coordinate);
    ERHE_VERIFY(region != nullptr);
    const int              size    = region->get_size();
    const std::span<float> heights = region->get_heights();
    ERHE_VERIFY(std::isfinite(fill.height));
    if (fill.kind == Fill_kind::flat) {
        std::fill(heights.begin(), heights.end(), fill.height);
        return;
    }
    ERHE_VERIFY(is_valid_noise_parameters(fill.noise));
    const float      spacing = terrain.get_sample_spacing();
    const glm::ivec2 first   = region_coordinate * size;
    for (int j = 0; j < size; ++j) {
        for (int i = 0; i < size; ++i) {
            const glm::vec2 position{
                static_cast<float>(first.x + i) * spacing,
                static_cast<float>(first.y + j) * spacing
            };
            const float value = sample_noise(fill.noise, position);
            heights[(static_cast<std::size_t>(j) * static_cast<std::size_t>(size)) + static_cast<std::size_t>(i)] = fill.height + value;
        }
    }
}

}

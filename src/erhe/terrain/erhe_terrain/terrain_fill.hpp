#pragma once

#include <glm/glm.hpp>

#include <cstdint>

namespace erhe::terrain {

class Terrain_data;

// Fractal noise of doc/plans/terrain_design.md D3.
class Noise_parameters
{
public:
    float         amplitude   {10.0f};  // metres, of the first octave
    float         feature_size{100.0f}; // metres, the wavelength of the first octave
    int           octave_count{6};      // each octave half the amplitude and half the wavelength
    std::uint32_t seed        {0};
};

static constexpr int   min_noise_octave_count = 1;
static constexpr int   max_noise_octave_count = 16;
static constexpr float max_noise_amplitude    = 1.0e5f; // metres, either sign
static constexpr float min_noise_feature_size = 0.01f;  // metres
static constexpr float max_noise_feature_size = 1.0e6f; // metres

// Octave count, amplitude and feature size within the limits above (NaN is not).
[[nodiscard]] auto is_valid_noise_parameters(const Noise_parameters& noise) -> bool;

enum class Fill_kind : unsigned int
{
    flat = 0,
    noise
};

class Region_fill
{
public:
    Fill_kind        kind  {Fill_kind::flat};
    float            height{0.0f}; // flat fill height; the noise is added to it
    Noise_parameters noise{};
};

// 2D simplex noise, about -1 .. 1: glm::simplex, with the same bits on every compiler.
[[nodiscard]] auto simplex_noise(glm::vec2 position) -> float;

// The noise height at local (x, z) in metres; the parameters must be valid.
[[nodiscard]] auto sample_noise(const Noise_parameters& noise, glm::vec2 position) -> float;

// Writes every sample of an allocated region; the fill height must be finite and a noise fill valid.
void fill_region(Terrain_data& terrain, glm::ivec2 region, const Region_fill& fill);

}

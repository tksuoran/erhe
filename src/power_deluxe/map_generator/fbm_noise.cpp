#ifdef _MSC_VER
#   pragma warning(push, 0)
#   pragma warning( disable : 4701 ) // glm
#endif

#include "map_generator/fbm_noise.hpp"
#include "map_generator/simplex_noise.hpp"
#include "random.hpp"

#include <glm/gtc/constants.hpp>

#include <cmath>
#include <random>

namespace power_deluxe {

namespace {

class Circle_point
{
public:
    float cosine;
    float sine;
};

// The C libraries round sine and cosine differently, and a seed makes the same map on every platform (doc/power_deluxe.md).
[[nodiscard]] auto get_circle_point(const float angle) -> Circle_point
{
    constexpr double half_pi = 1.57079632679489661923;
    const double quadrant = std::floor((static_cast<double>(angle) / half_pi) + 0.5);
    const double turned   = quadrant * half_pi;
    const double r        = static_cast<double>(angle) - turned; // in [-pi/4, pi/4]
    const double r2       = r * r;
    double cosine_term = 1.0;
    double sine_term   = r;
    double cosine      = cosine_term;
    double sine        = sine_term;
    for (int i = 1; i <= 9; ++i) { // the Taylor series
        const double n = 2.0 * static_cast<double>(i);
        cosine_term = -(cosine_term * r2) / ((n - 1.0) * n);
        sine_term   = -(sine_term   * r2) / (n * (n + 1.0));
        cosine      = cosine + cosine_term;
        sine        = sine   + sine_term;
    }
    switch (static_cast<int>(quadrant) & 3) {
        case 0:  return Circle_point{static_cast<float>( cosine), static_cast<float>( sine  )};
        case 1:  return Circle_point{static_cast<float>(-sine  ), static_cast<float>( cosine)};
        case 2:  return Circle_point{static_cast<float>(-cosine), static_cast<float>(-sine  )};
        default: return Circle_point{static_cast<float>( sine  ), static_cast<float>(-cosine)};
    }
}

} // anonymous namespace

void Fbm_noise::prepare()
{
    const float gain  = std::abs(m_gain);
    float amp         = gain;
    float amp_fractal = 1.0f;
    for (int i = 1; i < m_octaves; i++) {
        amp_fractal += amp;
        amp *= gain;
    }
    m_bounding = 1.0f / amp_fractal;
}

void Fbm_noise::randomize()
{
    std::random_device random_device;
    std::uniform_real_distribution<float> distribution{-1000.0f, 1000.0f};
    m_location[0] = distribution(random_device);
    m_location[1] = distribution(random_device);
}

void Fbm_noise::set_seed(const uint64_t seed)
{
    Random random{seed};
    for (float& location : m_location) {
        const double unit = static_cast<double>(random.next() >> 11u) / static_cast<double>(uint64_t{1} << 53u); // [0, 1)
        location = static_cast<float>((unit * 2000.0) - 1000.0); // as randomize()
    }
}

auto Fbm_noise::get_location() const -> glm::vec2
{
    return glm::vec2{m_location[0], m_location[1]};
}

auto Fbm_noise::generate(const float s, const float t, const glm::vec4 seed) -> float
{
    const Circle_point s_point = get_circle_point(s * glm::two_pi<float>());
    const Circle_point t_point = get_circle_point(t * glm::two_pi<float>());
    const float x = m_location[0] + (s_point.cosine * m_frequency);
    const float y = m_location[1] + (t_point.cosine * m_frequency);
    const float z = m_location[0] + (s_point.sine   * m_frequency);
    const float w = m_location[1] + (t_point.sine   * m_frequency);

    return generate(x, y, z, w, seed);
}

auto Fbm_noise::generate(float x, float y, float z, float w, const glm::vec4 seed) -> float
{
    float sum = 0;
    float amp = m_bounding;

    for (int i = 0; i < m_octaves; i++) {
        float noise = get_simplex_noise(seed + glm::vec4{x, y, z, w});
        sum += noise * amp;

        x *= m_lacunarity;
        y *= m_lacunarity;
        z *= m_lacunarity;
        w *= m_lacunarity;
        amp *= m_gain;
    }

    return sum;
}

} // namespace power_deluxe

#ifdef _MSC_VER
#   pragma warning(pop)
#endif

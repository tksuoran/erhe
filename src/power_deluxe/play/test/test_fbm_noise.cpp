#include "map_generator/fbm_noise.hpp"
#include "map_generator/simplex_noise.hpp"

#include <gtest/gtest.h>

#include <bit>
#include <cstdint>

namespace {

// FNV-1a over the bits of floats
class Float_hash
{
public:
    void add(const float value) { m_hash = (m_hash ^ std::bit_cast<uint32_t>(value)) * 1099511628211ull; }
    [[nodiscard]] auto get() const -> uint64_t { return m_hash; }

private:
    uint64_t m_hash{14695981039346656037ull};
};

constexpr glm::vec4 c_seed{12334.1f, 14378.0f, 12381.1f, 14386.9f};

} // anonymous namespace

// The numbers are the same with every compiler and C library: a seed makes the same map everywhere (doc/power_deluxe.md).
TEST(Fbm_noise, a_seed_gives_one_location)
{
    power_deluxe::Fbm_noise noise;
    noise.set_seed(63);
    EXPECT_EQ(std::bit_cast<uint32_t>(noise.get_location().x), 1120048531u);
    EXPECT_EQ(std::bit_cast<uint32_t>(noise.get_location().y), 3284747976u);
}

TEST(Fbm_noise, simplex_noise_has_the_same_bits_everywhere)
{
    Float_hash hash;
    for (int i = 0; i < 4000; ++i) {
        const float x = 0.125f * static_cast<float>(i);
        hash.add(power_deluxe::get_simplex_noise(c_seed + glm::vec4{x, 3.0f - x, 0.5f * x, 7.0f}));
    }
    EXPECT_EQ(hash.get(), 11672209709124662943ull);
}

TEST(Fbm_noise, the_noise_of_a_map_has_the_same_bits_everywhere)
{
    power_deluxe::Fbm_noise noise;
    noise.set_seed(63);
    noise.prepare();
    Float_hash hash;
    for (int x = 0; x < 64; ++x) {
        for (int y = 0; y < 36; ++y) {
            hash.add(noise.generate(static_cast<float>(x) / 64.0f, static_cast<float>(y) / 36.0f, c_seed));
        }
    }
    EXPECT_EQ(hash.get(), 4108670473439203605ull);
}

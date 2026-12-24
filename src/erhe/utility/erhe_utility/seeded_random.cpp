#include "erhe_utility/seeded_random.hpp"

namespace erhe::utility {

namespace {

constexpr uint64_t c_state_step = 0x9e3779b97f4a7c15ull;

} // anonymous namespace

Seeded_random::Seeded_random(const int seed)
    : Seeded_random{seed, 0}
{
}

Seeded_random::Seeded_random(const int seed, const uint64_t stream)
    : m_state{static_cast<uint64_t>(static_cast<uint32_t>(seed)) ^ 0x6a09e667f3bcc909ull ^ stream}
{
}

auto Seeded_random::next_u32() -> uint32_t
{
    m_state += c_state_step;
    uint64_t z = m_state;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z = z ^ (z >> 31);
    return static_cast<uint32_t>(z >> 32);
}

auto Seeded_random::next_unit() -> float
{
    // 24 bits scaled by a power of two: exact in float on every platform.
    return static_cast<float>(next_u32() >> 8) * (1.0f / 16777216.0f);
}

void Seeded_random::skip(const uint64_t count)
{
    m_state += count * c_state_step;
}

} // namespace erhe::utility

#include "level/kit_random.hpp"

namespace editor {

namespace {

constexpr uint64_t c_state_step = 0x9e3779b97f4a7c15ull;

} // anonymous namespace

Kit_random::Kit_random(const int seed)
    : m_state{static_cast<uint64_t>(static_cast<uint32_t>(seed)) ^ 0x6a09e667f3bcc909ull}
{
}

Kit_random::Kit_random(const int seed, const std::string_view stream_name)
    : Kit_random{seed}
{
    // FNV-1a 64 of the name.
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const char c : stream_name) {
        hash ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
        hash *= 0x100000001b3ull;
    }
    m_state ^= hash;
}

auto Kit_random::next_u32() -> uint32_t
{
    m_state += c_state_step;
    uint64_t z = m_state;
    z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27)) * 0x94d049bb133111ebull;
    z = z ^ (z >> 31);
    return static_cast<uint32_t>(z >> 32);
}

auto Kit_random::next_unit() -> float
{
    // 24 bits scaled by a power of two: exact in float on every platform.
    return static_cast<float>(next_u32() >> 8) * (1.0f / 16777216.0f);
}

auto Kit_random::next_range(const float min_value, const float max_value) -> float
{
    return min_value + ((max_value - min_value) * next_unit());
}

void Kit_random::skip(const uint64_t count)
{
    m_state += count * c_state_step;
}

} // namespace editor

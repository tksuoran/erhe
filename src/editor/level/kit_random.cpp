#include "level/kit_random.hpp"

namespace editor {

namespace {

// FNV-1a 64.
[[nodiscard]] auto hash_name(const std::string_view name) -> uint64_t
{
    uint64_t hash = 0xcbf29ce484222325ull;
    for (const char c : name) {
        hash ^= static_cast<uint64_t>(static_cast<unsigned char>(c));
        hash *= 0x100000001b3ull;
    }
    return hash;
}

} // anonymous namespace

Kit_random::Kit_random(const int seed)
    : m_random{seed}
{
}

Kit_random::Kit_random(const int seed, const std::string_view stream_name)
    : m_random{seed, hash_name(stream_name)}
{
}

auto Kit_random::next_u32() -> uint32_t
{
    return m_random.next_u32();
}

auto Kit_random::next_unit() -> float
{
    return m_random.next_unit();
}

auto Kit_random::next_range(const float min_value, const float max_value) -> float
{
    return min_value + ((max_value - min_value) * next_unit());
}

void Kit_random::skip(const uint64_t count)
{
    m_random.skip(count);
}

} // namespace editor

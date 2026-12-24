#include "level/kit_random.hpp"

namespace editor {

Kit_random::Kit_random(const int seed)
    : m_random{seed}
{
}

Kit_random::Kit_random(const int seed, const std::string_view stream_name)
    : m_random{seed, erhe::utility::Seeded_random::get_stream(stream_name)}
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

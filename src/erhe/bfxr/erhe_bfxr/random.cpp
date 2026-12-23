#include "erhe_bfxr/random.hpp"

#include "erhe_bfxr/js_math.hpp"

namespace erhe::bfxr {

Random::Random(const std::uint32_t state)
    : m_state{state}
{
}

auto Random::from_seed(const double seed) -> Random
{
    return Random{js::to_uint32(js::floor(seed * 4294967295.0))};
}

auto Random::operator()() -> double
{
    ++m_draw_count;
    m_state += 0x6D2B79F5u;
    std::uint32_t t = (m_state ^ (m_state >> 15)) * (1u | m_state);
    t = (t + ((t ^ (t >> 7)) * (61u | t))) ^ t;
    return static_cast<double>(t ^ (t >> 14)) / 4294967296.0;
}

auto Random::get_draw_count() const -> std::uint64_t
{
    return m_draw_count;
}

} // namespace erhe::bfxr

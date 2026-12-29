#include "random.hpp"

#include "definition_hash.hpp"

#include "erhe_verify/verify.hpp"

namespace power_deluxe {

Random::Random(const uint64_t seed)
    : m_state{seed}
{
}

auto Random::next() -> uint64_t
{
    m_state += 0x9e3779b97f4a7c15ull;
    uint64_t z = m_state;
    z = (z ^ (z >> 30u)) * 0xbf58476d1ce4e5b9ull;
    z = (z ^ (z >> 27u)) * 0x94d049bb133111ebull;
    return z ^ (z >> 31u);
}

auto Random::uniform(const int count) -> int
{
    ERHE_VERIFY(count > 0);

    // Values below the threshold are rejected, so that every result is equally likely
    const uint64_t range     = static_cast<uint64_t>(count);
    const uint64_t threshold = (uint64_t{1} << 32u) % range;
    for (;;) {
        const uint64_t product = (next() >> 32u) * range;
        if ((product & 0xffffffffu) >= threshold) {
            return static_cast<int>(product >> 32u);
        }
    }
}

void Random::add_to_hash(Content_hash& hash) const
{
    const auto& [state] = *this; // a new member does not compile until it is added here
    hash.add(state);
}

} // namespace power_deluxe

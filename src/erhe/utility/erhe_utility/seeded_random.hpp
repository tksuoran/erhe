#pragma once

#include <cstdint>

namespace erhe::utility {

// The random numbers of a seed: splitmix64, the same bits on every platform.
class Seeded_random
{
public:
    explicit Seeded_random(int seed);
    Seeded_random(int seed, uint64_t stream); // 0 is the stream of the seed alone

    [[nodiscard]] auto next_u32 () -> uint32_t;
    [[nodiscard]] auto next_unit() -> float; // [0, 1)
    // As count calls of next_u32(), in constant time.
    void skip(uint64_t count);

private:
    uint64_t m_state{0};
};

} // namespace erhe::utility

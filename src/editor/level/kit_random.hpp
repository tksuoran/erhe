#pragma once

#include "erhe_utility/seeded_random.hpp"

#include <cstdint>
#include <string_view>

namespace editor {

// Random stream of a seeded shape: splitmix64, integer arithmetic only, so every platform draws the same numbers (D1.4).
class Kit_random
{
public:
    explicit Kit_random(int seed);
    // A stream of its own per name: the seed mixed with a hash of the name (D1.8).
    Kit_random(int seed, std::string_view stream_name);

    [[nodiscard]] auto next_u32() -> uint32_t;
    [[nodiscard]] auto next_unit() -> float;                     // [0, 1)
    [[nodiscard]] auto next_range(float min_value, float max_value) -> float;
    // As count calls of next_u32(), in constant time.
    void skip(uint64_t count);

private:
    erhe::utility::Seeded_random m_random;
};

} // namespace editor

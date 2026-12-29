#pragma once

#include <cstdint>

namespace power_deluxe {

class Content_hash;

// SplitMix64: the same seed gives the same numbers on every platform
class Random
{
public:
    Random() = default;
    explicit Random(uint64_t seed);

    [[nodiscard]] auto next   () -> uint64_t;
    [[nodiscard]] auto uniform(int count) -> int; // in [0, count), count > 0
    void add_to_hash(Content_hash& hash) const;

    auto operator==(const Random& other) const -> bool = default;

private:
    uint64_t m_state{0};
};

} // namespace power_deluxe

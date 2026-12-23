#pragma once

#include <cstdint>

namespace erhe::bfxr {

// mulberry32 of js/audio/SoundDSP.js, a number in 0 - 1 per call
class Random
{
public:
    explicit Random(std::uint32_t state);

    // SoundDSP.rng(seed)
    [[nodiscard]] static auto from_seed(double seed) -> Random;

    auto operator()() -> double;

    [[nodiscard]] auto get_draw_count() const -> std::uint64_t;

private:
    std::uint32_t m_state;
    std::uint64_t m_draw_count{0};
};

} // namespace erhe::bfxr

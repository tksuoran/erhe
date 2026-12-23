#pragma once

#include "erhe_bfxr/akwf.hpp"

#include <cstdint>

namespace erhe::bfxr {

// js/audio/BfxrWaveforms.js: one oscillator of Bfxr's palette, with the Bfxr wave type ids
class Bfxr_waveform
{
public:
    explicit Bfxr_waveform(int type, double seed = 0.5);

    // phase in 0 - 1, step is the phase advance of one sample
    [[nodiscard]] auto operator()(double phase, double step) -> double;

private:
    [[nodiscard]] static auto blep(double phase, double step) -> double;
    [[nodiscard]] auto random() -> double;

    const Akwf_table* m_table   {nullptr};
    int               m_type    {0};
    std::uint32_t     m_state   {1};
    std::uint32_t     m_bits    {1};
    double            m_previous{1.0};
    double            m_cell    {-1.0};
    double            m_white   {0.0};
    double            m_bit     {0.5};
};

} // namespace erhe::bfxr

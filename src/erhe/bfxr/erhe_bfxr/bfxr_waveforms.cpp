#include "erhe_bfxr/bfxr_waveforms.hpp"

#include "erhe_bfxr/js_math.hpp"

namespace erhe::bfxr {

Bfxr_waveform::Bfxr_waveform(const int type, const double seed)
    : m_type{type}
{
    m_state = js::to_uint32(js::round(seed * 4294967295.0));
    if (m_state == 0) {
        m_state = 1;
    }
    m_bits = (m_state ^ 0x4a35u) & 0x7fffu;
    if (m_bits == 0) {
        m_bits = 1;
    }
    m_table =
        (type ==  5) ? &akwf_granular_0044 :
        (type == 10) ? &akwf_fmsynth_0012  :
        (type == 11) ? &akwf_hvoice_0012   : nullptr;
}

auto Bfxr_waveform::blep(const double phase, const double step) -> double
{
    if (phase < step) {
        const double t = phase / step;
        return t + t - (t * t) - 1.0;
    }
    if (phase > (1.0 - step)) {
        const double t = (phase - 1.0) / step;
        return (t * t) + t + t + 1.0;
    }
    return 0.0;
}

auto Bfxr_waveform::random() -> double
{
    m_state ^= m_state << 13;
    m_state ^= m_state >> 17;
    m_state ^= m_state << 5;
    return (static_cast<double>(m_state) / 2147483648.0) - 1.0;
}

auto Bfxr_waveform::operator()(const double phase, const double step) -> double
{
    if (phase < m_previous) {
        m_cell = -1.0;
        const std::uint32_t feed = ((m_bits >> 1) & 1u) ^ (m_bits & 1u);
        m_bits = (m_bits >> 1) | (feed << 14);
        m_bit  = static_cast<double>(~m_bits & 1u) - 0.5;
    }
    m_previous = phase;
    if (m_table != nullptr) {
        const double position = phase * 256.0;
        const double i        = js::floor(position);
        const double first    = js::read(*m_table, i);
        const double second   = js::read(*m_table, js::mod(i + 1.0, 256.0));
        return ((first + ((second - first) * (position - i))) / 32768.0) - 1.0;
    }
    switch (m_type) {
        case 0: return ((phase < 0.5) ? 1.0 : -1.0) + blep(phase, step) - blep(js::mod(phase + 0.5, 1.0), step);
        case 1: return (2.0 * phase) - 1.0 - blep(phase, step);
        case 3: {
            const double next = js::floor(phase * 32.0);
            if (next != m_cell) {
                m_cell  = next;
                m_white = random();
            }
            return m_white;
        }
        case 4: return 1.0 - (4.0 * js::abs(phase - 0.5));
        case 6: return js::max(-3.0, js::min(3.0, js::tan(js::pi * phase))) / 3.0;
        case 7: return (0.75 * js::sin(phase * 2.0 * js::pi)) + (((step * 20.0) < 0.5) ? (0.25 * js::sin(phase * 40.0 * js::pi)) : 0.0);
        case 8: return 2.0 * (js::abs(1.0 - (2.0 * phase * phase)) - 0.609475708);
        case 9: return m_bit;
        default: return js::sin(phase * 2.0 * js::pi);
    }
}

} // namespace erhe::bfxr

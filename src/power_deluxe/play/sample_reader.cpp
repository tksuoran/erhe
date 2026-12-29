#include "sample_reader.hpp"

#include "erhe_verify/verify.hpp"

namespace power_deluxe {

Sample_reader::Sample_reader(const std::span<const float> samples, const std::size_t loop_begin, const Sample_end end, const double step)
    : m_samples   {samples}
    , m_loop_begin{loop_begin}
    , m_end       {end}
    , m_step      {step}
{
    ERHE_VERIFY(loop_begin < samples.size());
    ERHE_VERIFY(step > 0.0);
}

auto Sample_reader::is_at_end() const -> bool
{
    return m_index == m_samples.size(); // a loop never stays there
}

auto Sample_reader::read(const std::span<float> out_values) -> std::size_t
{
    std::size_t count = 0;
    while ((count < out_values.size()) && !is_at_end()) {
        out_values[count++] = read_one();
    }
    return count;
}

auto Sample_reader::read_one() -> float
{
    double sum  = 0.0;
    double left = m_step;
    while ((left > 0.0) && !is_at_end()) {
        const double rest  = 1.0 - m_part;
        const double value = static_cast<double>(m_samples[m_index]);
        if (left < rest) {
            sum    += value * left;
            m_part += left;
            break;
        }
        sum   += value * rest;
        left  -= rest;
        m_part = 0.0;
        ++m_index;
        if (is_at_end() && (m_end == Sample_end::loop)) {
            m_index = m_loop_begin;
        }
    }
    return static_cast<float>(sum / m_step);
}

} // namespace power_deluxe

#pragma once

#include <cstddef>
#include <span>
#include <vector>

namespace erhe::bfxr {

class Random;

// An operand of an operator: a buffer, which has to outlive this, or pd_c() without a buffer
class Pd_signal
{
public:
    Pd_signal(const std::vector<float>& buffer) : m_buffer{buffer.data()} {}
    explicit Pd_signal(const float constant) : m_constant{constant} {}

    [[nodiscard]] auto operator[](const std::size_t i) const -> double
    {
        return static_cast<double>((m_buffer != nullptr) ? m_buffer[i] : m_constant);
    }

private:
    const float* m_buffer  {nullptr};
    float        m_constant{0.0f};
};

// js/audio/puredata.js: the signal operators. The output is as long as the first operand; no other buffer is shorter.
[[nodiscard]] auto pd_c      (double value) -> Pd_signal;
[[nodiscard]] auto pd_noise  (std::size_t length, Random& math_random) -> std::vector<float>;
[[nodiscard]] auto pd_mul    (const std::vector<float>& buffer, const Pd_signal& multiplier) -> std::vector<float>;
[[nodiscard]] auto pd_div    (const std::vector<float>& buffer, const Pd_signal& divisor) -> std::vector<float>;
[[nodiscard]] auto pd_add    (const std::vector<float>& buffer, const Pd_signal& addend) -> std::vector<float>;
[[nodiscard]] auto pd_polyadd(std::span<const std::vector<float>* const> buffers) -> std::vector<float>;
[[nodiscard]] auto pd_clip   (const std::vector<float>& buffer, const Pd_signal& min_signal, const Pd_signal& max_signal) -> std::vector<float>;
[[nodiscard]] auto pd_sqrt   (const std::vector<float>& buffer) -> std::vector<float>;
[[nodiscard]] auto pd_osc    (const std::vector<float>& frequency) -> std::vector<float>;
[[nodiscard]] auto pd_bp     (const std::vector<float>& buffer, const Pd_signal& center_frequency, const Pd_signal& q_signal) -> std::vector<float>;
[[nodiscard]] auto pd_lop    (const std::vector<float>& buffer, const Pd_signal& cutoff_frequency) -> std::vector<float>;
[[nodiscard]] auto pd_hip    (const std::vector<float>& buffer, const Pd_signal& cutoff_frequency) -> std::vector<float>;
[[nodiscard]] auto pd_vcf    (const std::vector<float>& buffer, const Pd_signal& resonant_frequency, const Pd_signal& q_signal) -> std::vector<float>;

} // namespace erhe::bfxr

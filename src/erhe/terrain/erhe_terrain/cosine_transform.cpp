#include "erhe_terrain/cosine_transform.hpp"

#include "erhe_verify/verify.hpp"

#include <cmath>
#include <numbers>

namespace erhe::terrain {

namespace {

[[nodiscard]] auto next_power_of_two(const std::size_t value) -> std::size_t
{
    std::size_t result = 1;
    while (result < value) {
        result = result * 2;
    }
    return result;
}

[[nodiscard]] auto is_power_of_two(const std::size_t value) -> bool
{
    return (value != 0) && ((value & (value - 1)) == 0);
}

}

Fourier_transform::Fourier_transform(const std::size_t length)
    : m_length{length}
{
    ERHE_VERIFY(length >= 1);
    m_padded_length = is_power_of_two(length) ? length : next_power_of_two((2 * length) - 1);
    m_twiddles.resize(m_padded_length / 2);
    for (std::size_t k = 0; k < m_twiddles.size(); ++k) {
        const double angle = -2.0 * std::numbers::pi * static_cast<double>(k) / static_cast<double>(m_padded_length);
        m_twiddles[k] = std::complex<double>{std::cos(angle), std::sin(angle)};
    }
    if (m_padded_length == m_length) {
        return;
    }
    m_chirp.resize(m_length);
    const std::size_t period = 2 * m_length;
    for (std::size_t n = 0; n < m_length; ++n) {
        // n^2 modulo 2N keeps the angle small, so the chirp stays accurate for long transforms.
        const std::size_t square = (n * n) % period;
        const double      angle  = -std::numbers::pi * static_cast<double>(square) / static_cast<double>(m_length);
        m_chirp[n] = std::complex<double>{std::cos(angle), std::sin(angle)};
    }
    m_chirp_filter.assign(m_padded_length, std::complex<double>{0.0, 0.0});
    m_chirp_filter[0] = std::conj(m_chirp[0]);
    for (std::size_t n = 1; n < m_length; ++n) {
        m_chirp_filter[n]                   = std::conj(m_chirp[n]);
        m_chirp_filter[m_padded_length - n] = std::conj(m_chirp[n]);
    }
    radix2(m_chirp_filter);
    m_work.resize(m_padded_length);
}

auto Fourier_transform::get_length() const -> std::size_t
{
    return m_length;
}

void Fourier_transform::radix2(const std::span<std::complex<double>> data) const
{
    const std::size_t n = data.size();
    for (std::size_t i = 1, j = 0; i < n; ++i) {
        std::size_t bit = n >> 1;
        for (; (j & bit) != 0; bit >>= 1) {
            j ^= bit;
        }
        j ^= bit;
        if (i < j) {
            std::swap(data[i], data[j]);
        }
    }
    // Plain doubles (an array of std::complex<double> is one of real, imaginary pairs): operator* checks for NaN
    // and, without optimization, is a call per operation.
    double* const       values   = reinterpret_cast<double*>(data.data());
    const double* const twiddles = reinterpret_cast<const double*>(m_twiddles.data());
    for (std::size_t half = 1; half < n; half *= 2) {
        const std::size_t stride = n / (2 * half);
        for (std::size_t start = 0; start < n; start += 2 * half) {
            double* const low  = values + (2 * start);
            double* const high = low    + (2 * half);
            for (std::size_t k = 0; k < half; ++k) {
                const double w_re = twiddles[2 * k * stride];
                const double w_im = twiddles[(2 * k * stride) + 1];
                const double h_re = high[2 * k];
                const double h_im = high[(2 * k) + 1];
                const double t_re = (w_re * h_re) - (w_im * h_im);
                const double t_im = (w_re * h_im) + (w_im * h_re);
                const double l_re = low[2 * k];
                const double l_im = low[(2 * k) + 1];
                high[2 * k]       = l_re - t_re;
                high[(2 * k) + 1] = l_im - t_im;
                low [2 * k]       = l_re + t_re;
                low [(2 * k) + 1] = l_im + t_im;
            }
        }
    }
}

void Fourier_transform::forward(const std::span<std::complex<double>> data)
{
    ERHE_VERIFY(data.size() == m_length);
    if (m_padded_length == m_length) {
        radix2(data);
        return;
    }
    for (std::size_t n = 0; n < m_length; ++n) {
        m_work[n] = data[n] * m_chirp[n];
    }
    for (std::size_t n = m_length; n < m_padded_length; ++n) {
        m_work[n] = std::complex<double>{0.0, 0.0};
    }
    radix2(m_work);
    // The inverse transform of the product, by conjugation around the forward one.
    for (std::size_t n = 0; n < m_padded_length; ++n) {
        m_work[n] = std::conj(m_work[n] * m_chirp_filter[n]);
    }
    radix2(m_work);
    const double scale = 1.0 / static_cast<double>(m_padded_length);
    for (std::size_t k = 0; k < m_length; ++k) {
        data[k] = (std::conj(m_work[k]) * scale) * m_chirp[k];
    }
}

Cosine_transform::Cosine_transform(const std::size_t length)
    : m_length {length}
    , m_fourier{2 * length}
{
    m_half_shift.resize(m_length);
    for (std::size_t k = 0; k < m_length; ++k) {
        const double angle = -std::numbers::pi * static_cast<double>(k) / (2.0 * static_cast<double>(m_length));
        m_half_shift[k] = std::complex<double>{std::cos(angle), std::sin(angle)};
    }
    m_work.resize(2 * m_length);
}

auto Cosine_transform::get_length() const -> std::size_t
{
    return m_length;
}

void Cosine_transform::forward(const std::span<const double> input, const std::span<double> output)
{
    ERHE_VERIFY((input.size() == m_length) && (output.size() == m_length));
    // The even extension [x, reversed x] has the cosine coefficients in its Fourier transform.
    for (std::size_t i = 0; i < m_length; ++i) {
        m_work[i]                      = std::complex<double>{input[i], 0.0};
        m_work[(2 * m_length) - 1 - i] = std::complex<double>{input[i], 0.0};
    }
    m_fourier.forward(m_work);
    for (std::size_t k = 0; k < m_length; ++k) {
        output[k] = 0.5 * (m_half_shift[k] * m_work[k]).real();
    }
}

void Cosine_transform::inverse(const std::span<const double> input, const std::span<double> output)
{
    ERHE_VERIFY((input.size() == m_length) && (output.size() == m_length));
    // Z_k = X_k exp(i pi k / 2m), Z_{2m-k} its conjugate; x_i = Re(sum_k Z_k exp(2 pi i k i / 2m)) / m.
    // The sum is the conjugate of the forward transform of the conjugate.
    m_work[0]        = std::complex<double>{input[0], 0.0};
    m_work[m_length] = std::complex<double>{0.0, 0.0};
    for (std::size_t k = 1; k < m_length; ++k) {
        const std::complex<double> z = input[k] * std::conj(m_half_shift[k]);
        m_work[k]                  = std::conj(z);
        m_work[(2 * m_length) - k] = z;
    }
    m_fourier.forward(m_work);
    const double scale = 1.0 / static_cast<double>(m_length);
    for (std::size_t i = 0; i < m_length; ++i) {
        output[i] = m_work[i].real() * scale;
    }
}

}

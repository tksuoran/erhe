#pragma once

#include <complex>
#include <span>
#include <vector>

namespace erhe::terrain {

// Complex discrete Fourier transform of any length: radix 2 for powers of two, Bluestein otherwise.
class Fourier_transform
{
public:
    explicit Fourier_transform(std::size_t length);

    // In place, unnormalized: X_k = sum x_n exp(-2 pi i k n / N).
    void forward(std::span<std::complex<double>> data);

    [[nodiscard]] auto get_length() const -> std::size_t;

private:
    void radix2(std::span<std::complex<double>> data) const;

    std::size_t                       m_length;
    std::size_t                       m_padded_length; // power of two; equal to m_length without Bluestein
    std::vector<std::complex<double>> m_twiddles;      // of the padded length
    std::vector<std::complex<double>> m_chirp;         // Bluestein: exp(-i pi n^2 / N)
    std::vector<std::complex<double>> m_chirp_filter;  // Bluestein: transform of the conjugate chirp
    std::vector<std::complex<double>> m_work;
};

// The cosine transform of the cell centred grid with even reflection at both ends (DCT-II and its inverse).
class Cosine_transform
{
public:
    explicit Cosine_transform(std::size_t length);

    // X_k = sum_i x_i cos(pi k (i + 1/2) / m).
    void forward(std::span<const double> input, std::span<double> output);
    // The inverse of forward(): x_i = (X_0 + 2 sum_{k>0} X_k cos(pi k (i + 1/2) / m)) / m.
    void inverse(std::span<const double> input, std::span<double> output);

    [[nodiscard]] auto get_length() const -> std::size_t;

private:
    std::size_t                       m_length;
    Fourier_transform                 m_fourier;      // of twice the length
    std::vector<std::complex<double>> m_half_shift;   // exp(-i pi k / (2 m))
    std::vector<std::complex<double>> m_work;
};

}

// Ported from js/audio/puredata.js of bfxr2. generate_table(), sigbp_qcos(), pd_bp(), pd_lop(), pd_hip() and pd_vcf() have code
// of Pure Data, Copyright (c) 1997-2024 Miller Puckette and others: Standard Improved BSD License (src/erhe/bfxr/LICENSE-Footsteppr).

#include "erhe_bfxr/puredata.hpp"

#include "erhe_bfxr/js_math.hpp"
#include "erhe_bfxr/random.hpp"
#include "erhe_bfxr/sound_dsp.hpp"

#include <array>
#include <cstdint>

namespace erhe::bfxr {

namespace {

constexpr double      conversion_factor  = (2.0 * js::pi) / Sound_dsp::rate;
constexpr std::size_t pd_cos_table_size  = 2048;
constexpr double      pd_cos_table_scale = static_cast<double>(pd_cos_table_size);
constexpr double      pd_unitbit32       = 1572864.0;

using Cos_table = std::array<float, pd_cos_table_size + 1>;

[[nodiscard]] auto generate_table() -> Cos_table
{
    Cos_table table{};
    for (std::size_t i = 0; i < pd_cos_table_size; ++i) {
        table[i] = js::fround(js::cos((2.0 * js::pi * static_cast<double>(i)) / pd_cos_table_scale));
    }
    table[0]                         = 1.0f;
    table[pd_cos_table_size]         = 1.0f;
    table[pd_cos_table_size / 4]     = 0.0f;
    table[3 * pd_cos_table_size / 4] = 0.0f;
    table[pd_cos_table_size / 2]     = -1.0f;
    return table;
}

[[nodiscard]] auto get_cos_table() -> const Cos_table&
{
    static const Cos_table table = generate_table();
    return table;
}

[[nodiscard]] auto sigbp_qcos(const double f) -> double
{
    if ((f >= -(0.5 * js::pi)) && (f <= (0.5 * js::pi))) {
        const double g = f * f;
        return (((g * g * g * (-1.0 / 720.0)) + (g * g * (1.0 / 24.0))) - (g * 0.5)) + 1.0;
    }
    return 0.0;
}

} // anonymous namespace

auto pd_c(const double value) -> Pd_signal
{
    return Pd_signal{js::fround(value)};
}

auto pd_noise(const std::size_t length, Random& math_random) -> std::vector<float>
{
    std::vector<float> result(length);
    for (float& sample : result) {
        sample = js::fround((math_random() * 2.0) - 1.0);
    }
    return result;
}

auto pd_mul(const std::vector<float>& buffer, const Pd_signal& multiplier) -> std::vector<float>
{
    std::vector<float> result(buffer.size());
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        result[i] = js::fround(static_cast<double>(buffer[i]) * multiplier[i]);
    }
    return result;
}

auto pd_div(const std::vector<float>& buffer, const Pd_signal& divisor) -> std::vector<float>
{
    std::vector<float> result(buffer.size());
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        result[i] = js::fround(static_cast<double>(buffer[i]) / divisor[i]);
    }
    return result;
}

auto pd_add(const std::vector<float>& buffer, const Pd_signal& addend) -> std::vector<float>
{
    std::vector<float> result(buffer.size());
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        result[i] = js::fround(static_cast<double>(buffer[i]) + addend[i]);
    }
    return result;
}

auto pd_polyadd(const std::span<const std::vector<float>* const> buffers) -> std::vector<float>
{
    std::vector<float> result = *buffers.front();
    for (const std::vector<float>* const buffer : buffers.subspan(1)) {
        for (std::size_t i = 0; i < result.size(); ++i) {
            // The sum is rounded after each buffer
            result[i] = js::fround(static_cast<double>(result[i]) + static_cast<double>((*buffer)[i]));
        }
    }
    return result;
}

auto pd_clip(const std::vector<float>& buffer, const Pd_signal& min_signal, const Pd_signal& max_signal) -> std::vector<float>
{
    std::vector<float> result(buffer.size());
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        result[i] = js::fround(js::max(min_signal[i], js::min(buffer[i], max_signal[i])));
    }
    return result;
}

auto pd_sqrt(const std::vector<float>& buffer) -> std::vector<float>
{
    std::vector<float> result(buffer.size());
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        result[i] = js::fround(js::sqrt(buffer[i]));
    }
    return result;
}

auto pd_osc(const std::vector<float>& frequency) -> std::vector<float>
{
    const Cos_table&   table = get_cos_table();
    std::vector<float> result(frequency.size());
    double             phase = 0.0;
    for (std::size_t i = 0; i < frequency.size(); ++i) {
        phase += static_cast<double>(frequency[i]) * conversion_factor;
        while (phase >= js::pi) {
            phase -= 2.0 * js::pi;
        }
        while (phase < -js::pi) {
            phase += 2.0 * js::pi;
        }

        // The index is an integer, so frac is 0 except where the index is the size of the table
        const std::int32_t index = js::to_int32(((phase + js::pi) / (2.0 * js::pi)) * pd_cos_table_scale);
        const std::size_t  idx1  = static_cast<std::size_t>(index) % pd_cos_table_size;
        const std::size_t  idx2  = (idx1 + 1) % pd_cos_table_size;
        const double       frac  = static_cast<double>(index) - static_cast<double>(idx1);
        const double       f1    = table[idx1];
        const double       f2    = table[idx2];
        result[i] = js::fround(f1 + (frac * (f2 - f1)));
    }
    return result;
}

auto pd_bp(const std::vector<float>& buffer, const Pd_signal& center_frequency, const Pd_signal& q_signal) -> std::vector<float>
{
    std::vector<float> result(buffer.size());
    double             last = js::read(buffer, 0.0);
    double             prev = last;
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        double f = center_frequency[i];
        double q = q_signal[i];
        if (f < 0.001) {
            f = 10.0;
        }
        if (q < 0.0) {
            q = 0.0;
        }
        const double omega     = (f * (2.0 * js::pi)) / Sound_dsp::rate;
        double       oneminusr = (q < 0.001) ? 1.0 : (omega / q);
        if (oneminusr > 1.0) {
            oneminusr = 1.0;
        }
        const double r      = 1.0 - oneminusr;
        const double coef1  = 2.0 * sigbp_qcos(omega) * r;
        const double coef2  = -r * r;
        const double gain   = 2.0 * oneminusr * (oneminusr + (r * omega));
        const double output = static_cast<double>(buffer[i]) + (coef1 * last) + (coef2 * prev);
        result[i] = js::fround(gain * output);
        prev = last;
        last = output;
    }
    return result;
}

auto pd_lop(const std::vector<float>& buffer, const Pd_signal& cutoff_frequency) -> std::vector<float>
{
    std::vector<float> result(buffer.size());
    double             last = js::read(buffer, 0.0);
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        double coef = cutoff_frequency[i] * conversion_factor;
        if (coef > 1.0) {
            coef = 1.0;
        }
        if (coef < 0.0) {
            coef = 0.0;
        }
        last = (coef * static_cast<double>(buffer[i])) + ((1.0 - coef) * last);
        result[i] = js::fround(last);
    }
    return result;
}

auto pd_hip(const std::vector<float>& buffer, const Pd_signal& cutoff_frequency) -> std::vector<float>
{
    std::vector<float> result(buffer.size());
    double             last = js::read(buffer, 0.0);
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        double coef = 1.0 - (cutoff_frequency[i] * conversion_factor);
        if (coef < 0.0) {
            coef = 0.0;
        } else if (coef > 1.0) {
            coef = 1.0;
        }
        if (coef < 1.0) {
            const double normal = 0.5 * (1.0 + coef);
            const double cur    = static_cast<double>(buffer[i]) + (coef * last);
            result[i] = js::fround(normal * (cur - last));
            last = cur;
        } else {
            result[i] = buffer[i];
        }
    }
    return result;
}

auto pd_vcf(const std::vector<float>& buffer, const Pd_signal& resonant_frequency, const Pd_signal& q_signal) -> std::vector<float>
{
    // The "union" of the JavaScript is none: its table index is always 0 and frac is the whole index
    const Cos_table&      table        = get_cos_table();
    constexpr std::size_t real_index   = 0;
    constexpr std::size_t imag_index   = (3 * pd_cos_table_size) / 4; // (0 - size / 4) & (size - 1)
    const double          real_f1      = table[real_index];
    const double          real_f2      = table[real_index + 1];
    const double          imag_f1      = table[imag_index];
    const double          imag_f2      = table[imag_index + 1];
    std::vector<float>    result(buffer.size());
    double                re           = 0.0;
    double                im           = 0.0;
    for (std::size_t i = 0; i < buffer.size(); ++i) {
        const double q          = q_signal[i];
        const double qinv       = (q > 0.0) ? (1.0 / q) : 0.0;
        const double ampcorrect = 2.0 - (2.0 / (q + 2.0));
        double       cf         = resonant_frequency[i] * conversion_factor;
        if (cf < 0.0) {
            cf = 0.0;
        }
        const double cfindx = cf * (pd_cos_table_scale / 6.28318);
        double       r      = (qinv > 0.0) ? (1.0 - (cf * qinv)) : 0.0;
        if (r < 0.0) {
            r = 0.0;
        }
        const double oneminusr = 1.0 - r;
        const double dphase    = cfindx + pd_unitbit32; // rounds the low bits of cfindx away
        const double frac      = dphase - pd_unitbit32;
        const double coefr     = r * (real_f1 + (frac * (real_f2 - real_f1)));
        const double coefi     = r * (imag_f1 + (frac * (imag_f2 - imag_f1)));
        const double re2       = re;
        re = ((ampcorrect * oneminusr * static_cast<double>(buffer[i])) + (coefr * re2)) - (coefi * im);
        im = (coefi * re2) + (coefr * im);
        if (js::abs(re) < 1e-10) {
            re = 0.0;
        }
        if (js::abs(im) < 1e-10) {
            im = 0.0;
        }
        result[i] = js::fround(re);
    }
    return result;
}

} // namespace erhe::bfxr

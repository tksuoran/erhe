#include "transform/amount_scale.hpp"

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

constexpr double c_least_step     = 1.0e-4; // of the end

// A value rounded to the greatest 1, 2 or 5 times a power of ten that is not above the step.
[[nodiscard]] auto round_to_step(const double value, const double step) -> float
{
    const int    exponent = static_cast<int>(std::floor(std::log10(step)));
    const double digits   = step / std::pow(10.0, exponent);
    const double lead     = (digits >= 5.0) ? 5.0 : (digits >= 2.0) ? 2.0 : 1.0;
    // A division by a whole number gives the float nearest to the decimal.
    const double count = (exponent < 0) ? std::round((value * std::pow(10.0, -exponent)) / lead) : std::round(value / (lead * std::pow(10.0, exponent)));
    return static_cast<float>((exponent < 0) ? ((count * lead) / std::pow(10.0, -exponent)) : (count * lead * std::pow(10.0, exponent)));
}

} // anonymous namespace

Amount_scale::Amount_scale(const Amount_scale_parameters& parameters)
    : m_parameters{parameters}
{
    m_low  = get_share(parameters.least);
    m_unit = parameters.length / (get_share(parameters.greatest) - m_low);
}

auto Amount_scale::get_share(const float value) const -> float
{
    const float linear = value / m_parameters.end;
    return (m_parameters.kind == Amount_scale_kind::fraction) ? linear : std::copysign(std::sqrt(std::abs(linear)), linear);
}

auto Amount_scale::get_place(const float value) const -> float
{
    const float along = (get_share(std::clamp(value, m_parameters.least, m_parameters.greatest)) - m_low) * m_unit;
    return (m_parameters.direction > 0.0f) ? along : (m_parameters.length - along);
}

auto Amount_scale::get_value(const float place) const -> float
{
    const float along = (m_parameters.direction > 0.0f) ? place : (m_parameters.length - place);
    if (along <= 0.0f) {
        return m_parameters.least;
    }
    if (along >= m_parameters.length) {
        return m_parameters.greatest;
    }
    const double end   = m_parameters.end;
    const double share = m_low + (static_cast<double>(along) / m_unit);
    const bool   even  = (m_parameters.kind == Amount_scale_kind::fraction);
    const double value = even ? (end * share) : (end * share * std::abs(share));
    const double slope = even ? (end / m_unit) : ((2.0 * end * std::abs(share)) / m_unit);
    return std::clamp(round_to_step(value, std::max(slope, c_least_step * end)), m_parameters.least, m_parameters.greatest);
}

void Amount_scale::get_ticks(std::vector<Amount_tick>& out_ticks) const
{
    out_ticks.clear();
    const double end      = m_parameters.end;
    const double greatest = static_cast<double>(m_parameters.greatest) * (1.0 + 1.0e-6);
    const double least    = static_cast<double>(m_parameters.least)    * (1.0 + 1.0e-6);
    const auto add = [&](const double value, const bool is_major) {
        if (value <= greatest) {
            out_ticks.push_back(Amount_tick{.value = static_cast<float>(value), .is_major = is_major});
        }
    };
    out_ticks.push_back(Amount_tick{.value = 0.0f, .is_major = true});
    const auto add_side = [&](const auto& add_value) {
        if (m_parameters.kind == Amount_scale_kind::fraction) {
            for (int i = 1; i <= 10; ++i) {
                add_value((end * i) / 10.0, (i % 5) == 0);
            }
            return;
        }
        const int last = static_cast<int>(std::floor(std::log10(end)));
        for (int exponent = last - 3; exponent <= last; ++exponent) {
            for (int digit = 1; digit < 10; ++digit) {
                const double value = (exponent < 0) ? (digit / std::pow(10.0, -exponent)) : (digit * std::pow(10.0, exponent));
                if (value <= (end * (1.0 + 1.0e-6))) {
                    add_value(value, (digit == 1) || (digit == 2) || (digit == 5));
                }
            }
        }
    };
    add_side(add);
    add_side([&](const double value, const bool is_major) {
        if (-value >= least) {
            out_ticks.push_back(Amount_tick{.value = static_cast<float>(-value), .is_major = is_major});
        }
    });
}

} // namespace editor

#include "transform/amount_scale.hpp"

#include <algorithm>
#include <cmath>

namespace editor {

namespace {

constexpr float  c_margin         = 24.0f;  // pixels that a scale keeps from the edge of the viewport
constexpr float  c_least_length   = 160.0f;
constexpr float  c_greatest_length = 720.0f;
constexpr float  c_length_share   = 0.4f;   // of the viewport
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

[[nodiscard]] auto get_wanted_length(const float viewport_size) -> float
{
    return std::clamp(c_length_share * viewport_size, c_least_length, c_greatest_length);
}

} // anonymous namespace

auto get_amount_scale_room(const float place, const float viewport_size) -> Amount_scale_room
{
    const float wanted = get_wanted_length(viewport_size);
    const float after  = viewport_size - c_margin - place;
    const float before = place - c_margin;
    const bool  is_forward = (after >= (0.6f * wanted)) || (after >= before);
    return Amount_scale_room{
        .direction = is_forward ? 1.0f : -1.0f,
        .length    = std::clamp(is_forward ? after : before, c_least_length, wanted)
    };
}

auto get_signed_amount_scale_room(const float place, const float viewport_size) -> Amount_scale_room
{
    const float wanted = 0.6f * get_wanted_length(viewport_size);
    const float room   = std::min(place, viewport_size - place) - c_margin;
    return Amount_scale_room{.direction = 1.0f, .length = std::clamp(room, std::min(c_least_length, wanted), wanted)};
}

Amount_scale::Amount_scale(const Amount_scale_parameters& parameters)
    : m_parameters{parameters}
    , m_is_active {true}
{
    m_zero = get_coordinate(parameters.pointer) - (parameters.direction * parameters.length * get_share(parameters.value));
}

auto Amount_scale::get_coordinate(const glm::vec2 pointer) const -> float
{
    return (m_parameters.axis == Amount_scale_axis::horizontal) ? pointer.x : pointer.y;
}

auto Amount_scale::get_share(const float value) const -> float
{
    const float linear = value / m_parameters.end;
    return (m_parameters.kind == Amount_scale_kind::fraction) ? linear : std::copysign(std::sqrt(std::abs(linear)), linear);
}

auto Amount_scale::get_place(const float value) const -> float
{
    return m_zero + (m_parameters.direction * m_parameters.length * get_share(value));
}

auto Amount_scale::get_value(const glm::vec2 pointer) const -> float
{
    const float place = get_coordinate(pointer);
    if (place == get_coordinate(m_parameters.pointer)) {
        return m_parameters.value; // to the bit: a new scale changes nothing until the pointer moves
    }
    const double end   = m_parameters.end;
    const double share = static_cast<double>((place - m_zero) * m_parameters.direction) / m_parameters.length;
    const bool   even  = (m_parameters.kind == Amount_scale_kind::fraction);
    const double value = even ? (end * share) : (end * share * std::abs(share));
    const double slope = even ? (end / m_parameters.length) : ((2.0 * end * std::abs(share)) / m_parameters.length);
    const float  rounded = round_to_step(value, std::max(slope, c_least_step * end));
    return ((m_parameters.least == 0.0f) && !(rounded > 0.0f)) ? 0.0f : rounded;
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

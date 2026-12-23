#pragma once

#include <cmath>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <numbers>
#include <span>

// The numbers and Math of JavaScript (doc/erhe/bfxr.md "Numbers")
namespace erhe::bfxr::js {

inline constexpr double pi  = std::numbers::pi;
inline constexpr double nan = std::numeric_limits<double>::quiet_NaN();

[[nodiscard]] inline auto is_nan   (const double x) -> bool   { return std::isnan(x); }
[[nodiscard]] inline auto is_finite(const double x) -> bool   { return std::isfinite(x); }
[[nodiscard]] inline auto abs      (const double x) -> double { return std::fabs(x); }
[[nodiscard]] inline auto floor    (const double x) -> double { return std::floor(x); }
[[nodiscard]] inline auto ceil     (const double x) -> double { return std::ceil(x); }
[[nodiscard]] inline auto trunc    (const double x) -> double { return std::trunc(x); }
[[nodiscard]] inline auto fround   (const double x) -> float  { return static_cast<float>(x); }

// Halves go up; floor(x + 0.5) would also round 0.49999999999999994 up
[[nodiscard]] inline auto round(const double x) -> double
{
    const double above = std::ceil(x);
    return ((above - 0.5) > x) ? (above - 1.0) : above;
}

// The % operator
[[nodiscard]] inline auto mod(const double a, const double b) -> double { return std::fmod(a, b); }

[[nodiscard]] inline auto max(const double a, const double b) -> double
{
    if (std::isnan(a) || std::isnan(b)) {
        return nan;
    }
    if (a == b) {
        return std::signbit(a) ? b : a;
    }
    return (a > b) ? a : b;
}

[[nodiscard]] inline auto min(const double a, const double b) -> double
{
    if (std::isnan(a) || std::isnan(b)) {
        return nan;
    }
    if (a == b) {
        return std::signbit(a) ? a : b;
    }
    return (a < b) ? a : b;
}

template <std::convertible_to<double>... Rest>
[[nodiscard]] auto max(const double a, const double b, const double c, const Rest... rest) -> double
{
    return max(max(a, b), c, static_cast<double>(rest)...);
}

template <std::convertible_to<double>... Rest>
[[nodiscard]] auto min(const double a, const double b, const double c, const Rest... rest) -> double
{
    return min(min(a, b), c, static_cast<double>(rest)...);
}

// Math.clamp of globals.js and SoundDSP.clamp
[[nodiscard]] inline auto clamp(const double x, const double low, const double high) -> double { return max(low, min(high, x)); }

// x >>> 0
[[nodiscard]] inline auto to_uint32(const double x) -> std::uint32_t
{
    if (!std::isfinite(x)) {
        return 0;
    }
    constexpr double modulus = 4294967296.0;
    const double     value   = std::fmod(std::trunc(x), modulus);
    return static_cast<std::uint32_t>((value < 0.0) ? (value + modulus) : value);
}

// x | 0
[[nodiscard]] inline auto to_int32(const double x) -> std::int32_t { return static_cast<std::int32_t>(to_uint32(x)); }

[[nodiscard]] inline auto imul(const std::int32_t a, const std::int32_t b) -> std::int32_t
{
    return static_cast<std::int32_t>(static_cast<std::uint32_t>(a) * static_cast<std::uint32_t>(b));
}

[[nodiscard]] inline auto sin  (const double x) -> double { return std::sin(x); }
[[nodiscard]] inline auto cos  (const double x) -> double { return std::cos(x); }
[[nodiscard]] inline auto tan  (const double x) -> double { return std::tan(x); }
[[nodiscard]] inline auto tanh (const double x) -> double { return std::tanh(x); }
[[nodiscard]] inline auto atan2(const double y, const double x) -> double { return std::atan2(y, x); }
[[nodiscard]] inline auto exp  (const double x) -> double { return std::exp(x); }
[[nodiscard]] inline auto log  (const double x) -> double { return std::log(x); }
[[nodiscard]] inline auto log2 (const double x) -> double { return std::log2(x); }
[[nodiscard]] inline auto sqrt (const double x) -> double { return std::sqrt(x); }
[[nodiscard]] inline auto hypot(const double x, const double y) -> double { return std::hypot(x, y); }

// Math.pow and the ** operator; C gives 1 in the first case, and V8 squares exactly as x * x
[[nodiscard]] inline auto pow(const double x, const double y) -> double
{
    if (y == 2.0) {
        return x * x;
    }
    if (std::isnan(y) || (std::isinf(y) && (std::fabs(x) == 1.0))) {
        return nan;
    }
    return std::pow(x, y);
}

// Whether array[index] names an element
[[nodiscard]] inline auto is_element(const std::size_t size, const double index) -> bool
{
    return (index >= 0.0) && (index < static_cast<double>(size)) && (std::floor(index) == index);
}

// array[index] where the index can be outside: NaN for undefined
template <typename Array>
[[nodiscard]] auto read(const Array& array, const double index) -> double
{
    return is_element(std::size(array), index) ? static_cast<double>(array[static_cast<std::size_t>(index)]) : nan;
}

// typed_array[index] = value where the index can be outside: no effect there
inline void write(const std::span<float> array, const double index, const double value)
{
    if (is_element(array.size(), index)) {
        array[static_cast<std::size_t>(index)] = static_cast<float>(value);
    }
}

} // namespace erhe::bfxr::js

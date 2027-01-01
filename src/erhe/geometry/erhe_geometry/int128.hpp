#pragma once

#include <cstdint>

namespace erhe::geometry {

// Signed 128 bit integer for exact products of region coordinates (doc/erhe/region_2d.md "Exact arithmetic").
class Int128
{
public:
    constexpr Int128() = default;
    constexpr explicit Int128(const int64_t value)
        : high{(value < 0) ? ~uint64_t{0} : uint64_t{0}}
        , low {static_cast<uint64_t>(value)}
    {
    }

    [[nodiscard]] static constexpr auto product(const int64_t a, const int64_t b) -> Int128
    {
        const bool     negative = (a < 0) != (b < 0);
        const uint64_t ua       = (a < 0) ? (uint64_t{0} - static_cast<uint64_t>(a)) : static_cast<uint64_t>(a);
        const uint64_t ub       = (b < 0) ? (uint64_t{0} - static_cast<uint64_t>(b)) : static_cast<uint64_t>(b);
        const uint64_t a0       = ua & 0xffffffffu;
        const uint64_t a1       = ua >> 32;
        const uint64_t b0       = ub & 0xffffffffu;
        const uint64_t b1       = ub >> 32;
        const uint64_t p00      = a0 * b0;
        const uint64_t p01      = a0 * b1;
        const uint64_t p10      = a1 * b0;
        const uint64_t middle   = (p00 >> 32) + (p01 & 0xffffffffu) + (p10 & 0xffffffffu);
        Int128 result;
        result.low  = (p00 & 0xffffffffu) | (middle << 32);
        result.high = (a1 * b1) + (p01 >> 32) + (p10 >> 32) + (middle >> 32);
        return negative ? -result : result;
    }

    [[nodiscard]] constexpr auto operator-() const -> Int128
    {
        Int128 result;
        result.low  = uint64_t{0} - low;
        result.high = ~high + ((low == 0) ? 1u : 0u);
        return result;
    }

    [[nodiscard]] constexpr auto operator+(const Int128& other) const -> Int128
    {
        Int128 result;
        result.low  = low + other.low;
        result.high = high + other.high + ((result.low < low) ? 1u : 0u);
        return result;
    }

    [[nodiscard]] constexpr auto operator-(const Int128& other) const -> Int128 { return *this + (-other); }

    constexpr auto operator+=(const Int128& other) -> Int128& { *this = *this + other; return *this; }

    [[nodiscard]] constexpr auto operator==(const Int128& other) const -> bool = default;

    [[nodiscard]] constexpr auto sign() const -> int
    {
        return ((high >> 63) != 0) ? -1 : (((high | low) != 0) ? 1 : 0);
    }

    [[nodiscard]] constexpr auto operator<(const Int128& other) const -> bool { return (*this - other).sign() < 0; }

    [[nodiscard]] constexpr auto to_double() const -> double
    {
        if (sign() < 0) {
            return -((-*this).to_double());
        }
        return (static_cast<double>(high) * 18446744073709551616.0) + static_cast<double>(low);
    }

    uint64_t high{0}; // two's complement
    uint64_t low {0};
};

} // namespace erhe::geometry

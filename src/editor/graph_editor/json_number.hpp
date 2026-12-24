#pragma once

#include <fmt/format.h>
#include <nlohmann/json.hpp>

#include <cmath>
#include <concepts>
#include <cstdint>
#include <limits>
#include <type_traits>
#include <utility>

namespace editor {

// Reads of the numbers of a file (doc/editor/geometry_nodes.md "Serialization"): get<T>() of a number that T does not
// hold is undefined for a float and another number for an integer.

// Whether value is a number that T holds. An integral T takes a fraction, which get() cuts off.
template <typename T>
    requires std::is_arithmetic_v<T> && (!std::same_as<T, bool>)
[[nodiscard]] auto is_json_number(const nlohmann::json& value) -> bool
{
    if (!value.is_number()) {
        return false;
    }
    if constexpr (std::integral<T>) {
        if (value.is_number_unsigned()) {
            return std::in_range<T>(value.get<std::uint64_t>());
        }
        if (value.is_number_integer()) {
            return std::in_range<T>(value.get<std::int64_t>());
        }
        const double whole = std::trunc(value.get<double>());
        return (whole >= static_cast<double>(std::numeric_limits<T>::min())) && (whole < std::ldexp(1.0, std::numeric_limits<T>::digits));
    } else {
        // A NaN and an infinity are of T too; no file has them, a live node's values can.
        const double number = value.get<double>();
        return !std::isfinite(number) || (std::abs(number) <= static_cast<double>(std::numeric_limits<T>::max()));
    }
}

// As value.get<T>(), whose exception for another type this has for a number out of range too.
template <typename T>
[[nodiscard]] auto get_json_number(const nlohmann::json& value) -> T
{
    if (value.is_number() && !is_json_number<T>(value)) {
        throw nlohmann::json::out_of_range::create(406, fmt::format("the number {} is out of range", value.dump()), &value);
    }
    return value.get<T>();
}

// As in.value(key, fallback), by get_json_number().
template <typename T>
[[nodiscard]] auto read_json_number(const nlohmann::json& in, const char* const key, const T fallback) -> T
{
    if (!in.is_object()) {
        return in.value(key, fallback); // throws
    }
    const nlohmann::json::const_iterator value = in.find(key);
    return (value != in.end()) ? get_json_number<T>(*value) : fallback;
}

} // namespace editor

#pragma once

// JSON text of a file and the values in it (doc/editor/coding_rules.md "Reading JSON"). Nothing here throws.

#include <nlohmann/json.hpp>

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <optional>
#include <string>
#include <string_view>

namespace editor {

// Arrays and objects inside each other. A copy, a dump and a compare of a value recurse once per level.
inline constexpr std::size_t c_max_json_file_depth = 256;

[[nodiscard]] inline auto is_json_nested_too_deep(const std::string_view text) -> bool
{
    std::size_t depth     = 0;
    bool        in_string = false;
    for (std::size_t i = 0; i < text.size(); ++i) {
        const char c = text[i];
        if (in_string) {
            if (c == '\\') {
                ++i;
            } else if (c == '"') {
                in_string = false;
            }
        } else if (c == '"') {
            in_string = true;
        } else if ((c == '[') || (c == '{')) {
            if (++depth > c_max_json_file_depth) {
                return true;
            }
        } else if (((c == ']') || (c == '}')) && (depth > 0)) {
            --depth;
        }
    }
    return false;
}

// is_discarded() for a text that is no JSON or is nested too deep.
template <typename Json = nlohmann::json>
[[nodiscard]] auto parse_json(const std::string_view text) -> Json
{
    return is_json_nested_too_deep(text) ? Json(Json::value_t::discarded) : Json::parse(text, nullptr, false);
}

// The member of an object, or nullptr when it is missing or 'object' is none.
[[nodiscard]] inline auto find_json(const nlohmann::json& object, const char* const key) -> const nlohmann::json*
{
    if (!object.is_object()) {
        return nullptr;
    }
    const nlohmann::json::const_iterator i = object.find(key);
    return (i != object.end()) ? &*i : nullptr;
}

// Some JSON writers give a whole number as 30.0. Such a number becomes an integer, at every level of 'value'.
inline void make_whole_numbers_integers(nlohmann::json& value)
{
    constexpr double exact_limit = 9007199254740992.0; // 2^53: every whole number up to it is a double
    if (value.is_structured()) {
        for (nlohmann::json& element : value) {
            make_whole_numbers_integers(element);
        }
        return;
    }
    if (!value.is_number_float()) {
        return;
    }
    const double number = value.get<double>();
    if ((std::trunc(number) != number) || (std::abs(number) > exact_limit) || ((number == 0.0) && std::signbit(number))) {
        return;
    }
    if (number < 0.0) {
        value = static_cast<std::int64_t>(number);
    } else {
        value = static_cast<std::uint64_t>(number); // as the parser gives it
    }
}

// Each gives the fallback when the member is missing, has another type or is outside the range.
[[nodiscard]] inline auto get_json_string(const nlohmann::json& object, const char* const key, const std::string& fallback = {}) -> std::string
{
    const nlohmann::json* const value = find_json(object, key);
    return ((value != nullptr) && value->is_string()) ? value->get<std::string>() : fallback;
}

[[nodiscard]] inline auto get_json_bool(const nlohmann::json& object, const char* const key, const bool fallback) -> bool
{
    const nlohmann::json* const value = find_json(object, key);
    return ((value != nullptr) && value->is_boolean()) ? value->get<bool>() : fallback;
}

[[nodiscard]] inline auto get_json_number(const nlohmann::json& object, const char* const key, const double fallback) -> double
{
    const nlohmann::json* const value  = find_json(object, key);
    const double                number = ((value != nullptr) && value->is_number()) ? value->get<double>() : fallback;
    return std::isfinite(number) ? number : fallback;
}

[[nodiscard]] inline auto to_json_integer(const nlohmann::json& value, const std::int64_t min_value, const std::int64_t max_value) -> std::optional<std::int64_t>
{
    if (!value.is_number_integer()) {
        return std::nullopt;
    }
    if (value.is_number_unsigned() && (value.get<std::uint64_t>() > static_cast<std::uint64_t>(std::numeric_limits<std::int64_t>::max()))) {
        return std::nullopt;
    }
    const std::int64_t integer = value.get<std::int64_t>();
    return ((integer >= min_value) && (integer <= max_value)) ? std::optional<std::int64_t>{integer} : std::nullopt;
}

[[nodiscard]] inline auto find_json_integer(const nlohmann::json& object, const char* const key, const std::int64_t min_value, const std::int64_t max_value) -> std::optional<std::int64_t>
{
    const nlohmann::json* const value = find_json(object, key);
    return (value != nullptr) ? to_json_integer(*value, min_value, max_value) : std::nullopt;
}

} // namespace editor

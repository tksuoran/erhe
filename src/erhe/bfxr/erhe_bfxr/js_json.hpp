#pragma once

#include "erhe_bfxr/parameter_value.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>

// JSON as JavaScript reads and writes it (doc/erhe/bfxr.md "Numbers")
namespace erhe::bfxr::js {

// String(x)
[[nodiscard]] auto number_to_string(double x) -> std::string;

// x.toFixed(digits)
[[nodiscard]] auto to_fixed(double x, int digits) -> std::string;

// Arrays and objects inside each other; the functions below recurse, so text from an asset has to stay within it
inline constexpr int max_nesting = 64;

// Keys of one object, whose time to read grows with their square; the largest real object has about 45
inline constexpr std::size_t max_object_keys = 1024;

// JSON.parse(text) for text from an asset. Text that is no JSON or exceeds a limit gives no value and a message.
// A number beyond double is infinite, and half of a surrogate pair is U+FFFD.
[[nodiscard]] auto parse(std::string_view text, std::string& out_error) -> std::optional<nlohmann::ordered_json>;

// Boolean(json)
[[nodiscard]] auto is_truthy(const nlohmann::ordered_json& json) -> bool;

// JSON.stringify(json)
[[nodiscard]] auto stringify(const nlohmann::ordered_json& json) -> std::string;
[[nodiscard]] auto stringify(const Params& params) -> std::string;

// text.slice(0, max_length) of UTF-8 text, counting UTF-16 units; never leaves half a character
[[nodiscard]] auto slice(std::string_view text, std::size_t max_length) -> std::string;

} // namespace erhe::bfxr::js

namespace erhe::bfxr {

[[nodiscard]] auto value_to_json   (const Parameter_value& value) -> nlohmann::ordered_json;
[[nodiscard]] auto value_from_json (const nlohmann::ordered_json& json) -> Parameter_value;
[[nodiscard]] auto params_to_json  (const Params& params) -> nlohmann::ordered_json;
// Empty when json is no object
[[nodiscard]] auto params_from_json(const nlohmann::ordered_json& json) -> Params;

} // namespace erhe::bfxr

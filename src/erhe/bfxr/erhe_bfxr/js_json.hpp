#pragma once

#include "erhe_bfxr/parameter_value.hpp"

#include <nlohmann/json_fwd.hpp>

#include <cstddef>
#include <string>
#include <string_view>

// JSON as JavaScript reads and writes it (doc/erhe/bfxr.md "Numbers")
namespace erhe::bfxr::js {

// String(x)
[[nodiscard]] auto number_to_string(double x) -> std::string;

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

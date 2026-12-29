#pragma once

#include <cstddef>
#include <string_view>

namespace power_deluxe {

// Refuses overlong forms, surrogates and values above U+10FFFF
[[nodiscard]] auto is_utf8(std::string_view text) -> bool;

[[nodiscard]] auto has_control_character(std::string_view text) -> bool;

// At most max_name_length bytes of UTF-8 with no control characters; empty is no name. The rules, the recordings and the views agree on it.
[[nodiscard]] auto is_valid_city_name(std::string_view name) -> bool;

[[nodiscard]] auto count_characters(std::string_view text) -> std::size_t; // of UTF-8

// Rule R20: 1 to max_message_characters characters of UTF-8, no control characters, and not only spaces
[[nodiscard]] auto is_valid_player_message(std::string_view text) -> bool;

} // namespace power_deluxe

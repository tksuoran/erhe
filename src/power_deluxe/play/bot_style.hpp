#pragma once

#include "bot_settings.hpp"

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>

namespace power_deluxe {

// How a bot leans (doc/power_deluxe.md "Bot", styles)
enum class Bot_style : unsigned int {
    balanced = 0, // Bot_settings{}
    pioneer,      // many cheap capturers that look for cities
    builder,      // a garrison for each city first, then fields: slow expansion
    raider,       // attacks early, with less
    guardian,     // garrisons once it has met an enemy, and attacks with more
    air_marshal,  // aircraft
    tank_general, // heavy land units
    bombardier,   // siege guns
    admiral       // ships, air bases and escorts
};

constexpr unsigned int bot_style_count = 9;

[[nodiscard]] auto c_str              (Bot_style style) -> const char*; // in recordings, scripts and the log
[[nodiscard]] auto get_label          (Bot_style style) -> const char*; // for people
[[nodiscard]] auto get_description    (Bot_style style) -> const char*;
[[nodiscard]] auto parse_bot_style    (std::string_view name) -> std::optional<Bot_style>; // by c_str()
[[nodiscard]] auto make_style_settings(Bot_style style) -> Bot_settings;

// The style of the bot with the seed; seeds that follow each other get different styles
[[nodiscard]] auto get_bot_style(uint64_t seed) -> Bot_style;

// The label for the name in a lobby or a recording, or the name itself when this program does not know it
[[nodiscard]] auto get_style_label(const std::string& name) -> std::string;

} // namespace power_deluxe

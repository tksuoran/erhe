#pragma once

#include "bot_settings.hpp"

#include <cstdint>
#include <optional>
#include <string_view>

namespace hextiles {

// How a bot leans (doc/hextiles.md "Bot", styles)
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

[[nodiscard]] auto c_str              (Bot_style style) -> const char*;
[[nodiscard]] auto parse_bot_style    (std::string_view name) -> std::optional<Bot_style>; // by c_str()
[[nodiscard]] auto make_style_settings(Bot_style style) -> Bot_settings;

// The style of the bot with the seed; seeds that follow each other get different styles
[[nodiscard]] auto get_bot_style(uint64_t seed) -> Bot_style;

} // namespace hextiles

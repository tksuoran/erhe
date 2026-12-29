#pragma once

#include "touch_layout.hpp"
#include "types.hpp"

#include <array>

namespace power_deluxe {

class Tiles;
struct Unit_type;

enum class Unit_command : unsigned int {
    none = 0,
    sentry,
    go_to,
    disband,
    capture,
    load,
    unload,
    fire,
    change_mode, // rule R16: Hide, Dive, Come Up
    plain,
    road,
    field,
    fortress,
    bridge,
    demolish
};

constexpr int unit_command_count = 15; // with none

using Unit_command_places = std::array<Unit_command, touch_command_count>;

[[nodiscard]] auto c_str       (Unit_command command) -> const char*;
[[nodiscard]] auto get_building(Unit_command command) -> Building; // none for a command that builds nothing

// Whether units of the type can ever do it; a city type has no commands
[[nodiscard]] auto has_command(const Tiles& tiles, const Unit_type& unit_type, Unit_command command) -> bool;

// Which command stands at which place of Touch_layout::commands (doc/power_deluxe.md "Commands of a unit").
// A command has the same place for every type; two that no type of the usual rules has together share one.
[[nodiscard]] auto get_command_places(const Tiles& tiles, const Unit_type& unit_type) -> Unit_command_places;

} // namespace power_deluxe

#include "unit_commands.hpp"

#include "building.hpp"
#include "combat.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <cstddef>

namespace hextiles {

namespace {

class Command_place
{
public:
    Unit_command command{Unit_command::none};
    std::size_t  place  {0}; // clockwise from the north; disband_place is a corner of the panel
};

// The engineers' commands are on the right, the orders on the left. Go To and Sentry are beyond the directions south west and north west.
constexpr std::array<Command_place, unit_command_count - 1> c_places{{
    {.command = Unit_command::capture,     .place =  0},
    {.command = Unit_command::fortress,    .place =  1},
    {.command = Unit_command::bridge,      .place =  2},
    {.command = Unit_command::road,        .place =  3},
    {.command = Unit_command::plain,       .place =  4},
    {.command = Unit_command::demolish,    .place =  5},
    {.command = Unit_command::fire,        .place =  6},
    {.command = Unit_command::field,       .place =  6}, // who makes fields does not fire
    {.command = Unit_command::disband,     .place = disband_place},
    {.command = Unit_command::go_to,       .place =  8},
    {.command = Unit_command::change_mode, .place =  9},
    {.command = Unit_command::load,        .place =  9}, // no carrier has a low mode
    {.command = Unit_command::sentry,      .place = 10},
    {.command = Unit_command::unload,      .place = 11}
}};

[[nodiscard]] auto can_be_carried(const Tiles& tiles, const Unit_type& unit_type) -> bool
{
    for (unit_t type = 0; type < static_cast<unit_t>(tiles.get_unit_type_count()); ++type) {
        const Unit_type& carrier_type = tiles.get_unit_type(type);
        if ((carrier_type.cargo_space > 0) && ((carrier_type.cargo_types & unit_type.move_type_bits) != 0u)) {
            return true;
        }
    }
    return false;
}

}

auto c_str(const Unit_command command) -> const char*
{
    switch (command) {
        case Unit_command::none:        return "none";
        case Unit_command::sentry:      return "sentry";
        case Unit_command::go_to:       return "go_to";
        case Unit_command::disband:     return "disband";
        case Unit_command::capture:     return "capture";
        case Unit_command::load:        return "load";
        case Unit_command::unload:      return "unload";
        case Unit_command::fire:        return "fire";
        case Unit_command::change_mode: return "change_mode";
        case Unit_command::plain:       return "plain";
        case Unit_command::road:        return "road";
        case Unit_command::field:       return "field";
        case Unit_command::fortress:    return "fortress";
        case Unit_command::bridge:      return "bridge";
        case Unit_command::demolish:    return "demolish";
        default:                        return "?";
    }
}

auto get_building(const Unit_command command) -> Building
{
    switch (command) {
        case Unit_command::plain:    return Building::plain;
        case Unit_command::road:     return Building::road;
        case Unit_command::field:    return Building::field;
        case Unit_command::fortress: return Building::fortress;
        case Unit_command::bridge:   return Building::bridge;
        case Unit_command::demolish: return Building::demolition;
        default:                     return Building::none;
    }
}

auto has_command(const Tiles& tiles, const Unit_type& unit_type, const Unit_command command) -> bool
{
    if ((unit_type.city_size > 0) || (command == Unit_command::none)) {
        return false;
    }
    switch (command) {
        case Unit_command::sentry:
        case Unit_command::go_to:
        case Unit_command::disband:     return true;
        case Unit_command::capture:     return unit_type.city_attack_modifier > 0;
        case Unit_command::load:        return unit_type.cargo_space > 0;
        case Unit_command::unload:      return can_be_carried(tiles, unit_type);
        case Unit_command::fire:        return has_ranged_attack(unit_type, Unit_mode::normal) || (has_low_mode(unit_type) && has_ranged_attack(unit_type, Unit_mode::low));
        case Unit_command::change_mode: return has_low_mode(unit_type);
        default:                        return can_build(unit_type, get_building(command));
    }
}

auto get_command_places(const Tiles& tiles, const Unit_type& unit_type) -> Unit_command_places
{
    Unit_command_places places{};
    const auto is_free = [](const Unit_command command) -> bool { return command == Unit_command::none; };
    for (const Command_place& entry : c_places) {
        if (!has_command(tiles, unit_type, entry.command)) {
            continue;
        }
        // Only a type of other rules has both commands of a shared place: the second one goes to one that is free
        std::size_t place = entry.place;
        if (!is_free(places[place])) {
            place = static_cast<std::size_t>(std::find_if(places.begin(), places.end(), is_free) - places.begin());
        }
        if (place < places.size()) {
            places[place] = entry.command;
        }
    }
    return places;
}

} // namespace hextiles

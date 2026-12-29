#include "terrain_type.hpp"

#include <algorithm>
#include <cctype>

namespace power_deluxe {

auto Terrain_flags::c_char(const uint32_t value) -> char
{
    switch (value) {
        case bit_can_place_coastal_city: return 'c';
        case bit_can_place_land_city   : return 'C';
        case bit_can_place_fortress    : return 'F';
        case bit_can_place_plain       : return 'p';
        case bit_can_place_field       : return 'f';
        case bit_can_place_road        : return 'r';
        case bit_can_place_bridge      : return 'B';
        case bit_connects_to_bridge    : return 'b';
        default                        : return '?';
    }
}

auto Terrain_flags::c_str(const uint32_t value) -> const char*
{
    switch (value) {
        case bit_can_place_coastal_city: return "Can place coastal city";
        case bit_can_place_land_city   : return "Can place land city";
        case bit_can_place_fortress    : return "Can place fortress";
        case bit_can_place_plain       : return "Can place plain";
        case bit_can_place_field       : return "Can place field";
        case bit_can_place_road        : return "Can place road";
        case bit_can_place_bridge      : return "Can place bridge";
        case bit_connects_to_bridge    : return "Connects to bridge";
        default                        : return "?";
    }
}

auto describe_terrain(const Terrain_type& terrain) -> std::string
{
    std::string       name  = terrain.name;
    const std::size_t space = name.rfind(' ');
    const bool        is_broken = name.ends_with(" %");
    if ((space != std::string::npos) && ((space + 2) == name.size()) && (std::isalpha(static_cast<unsigned char>(name.back())) == 0)) {
        name.resize(space); // a mark of the shape or the damage
    }
    std::transform(name.begin(), name.end(), name.begin(), [](const char c) -> char { return static_cast<char>(std::tolower(static_cast<unsigned char>(c))); });
    return is_broken ? ("broken " + name) : name;
}

} // namespace power_deluxe

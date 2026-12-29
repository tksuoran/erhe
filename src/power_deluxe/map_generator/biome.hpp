#pragma once

#include "types.hpp"

namespace power_deluxe {

struct Biome
{
    terrain_t base_terrain;
    terrain_t variation;
    int       priority;
    float     min_temperature;
    float     max_temperature;
    float     min_humidity;
    float     max_humidity;
};

} // namespace power_deluxe

#pragma once

#include "types.hpp"

#include <array>
#include <cstddef>
#include <optional>
#include <vector>

namespace power_deluxe {

class Tiles;
struct Terrain_type;
struct Unit_type;

enum class Terrain_class : unsigned int {
    open = 0,
    defensive,
    city,
    water
};
constexpr std::size_t terrain_class_count = 4;

// One terrain for each class
using Battle_terrains = std::array<terrain_t, terrain_class_count>;

[[nodiscard]] auto c_str(Terrain_class terrain_class) -> const char*;

// By their values, among the terrains that generated maps have; nothing when a class has none
[[nodiscard]] auto find_battle_terrains(const Tiles& tiles) -> std::optional<Battle_terrains>;

// Where a city of this size stands; nothing when there is no such terrain
[[nodiscard]] auto find_city_terrain(const Tiles& tiles, int city_size) -> std::optional<terrain_t>;

[[nodiscard]] auto can_stand(const Unit_type& unit_type, const Terrain_type& terrain_type) -> bool;

// Open land, or open water for a type that can not enter it
[[nodiscard]] auto get_open_terrain_class(const Tiles& tiles, const Battle_terrains& terrains, unit_t type) -> Terrain_class;

class Battle_types
{
public:
    std::vector<unit_t> units;  // that can be produced
    std::vector<unit_t> cities;
};

// Without the placeholders among the types
[[nodiscard]] auto collect_battle_types(const Tiles& tiles) -> Battle_types;

} // namespace power_deluxe

#include "definition_hash.hpp"

#include "tiles.hpp"

#include <bit>
#include <cstddef>

namespace power_deluxe {

namespace {

template <typename T>
void add_value(Content_hash& hash, const T& value)
{
    hash.add(value);
}

template <typename T, std::size_t count>
void add_value(Content_hash& hash, const T (&values)[count])
{
    for (const T& value : values) {
        hash.add(value);
    }
}

template <typename... T>
void add_all(Content_hash& hash, const T&... values)
{
    (add_value(hash, values), ...);
}

// The bindings name every field, so a new field does not compile until it is added here
void add_type(Content_hash& hash, const Unit_type& unit_type)
{
    const auto& [
        name, tile, tech_level, production_time, city_size, flags, hit_points, repair_per_turn, move_type_bits, move_points,
        terrain_defense, fuel, refuel_per_turn, cargo_types, cargo_space, cargo_load_count_per_turn, battle_type, attack, defense,
        city_light_ground_modifier, city_attack_modifier, stealth_version, stealth_attack, stealth_defense, vision_range,
        visible_from_range, range, ranged_attack_modifier, ranged_attack_ammo, ranged_attack_count_per_turn, audio_loop, audio_frequency
    ] = unit_type;
    add_all(
        hash,
        name, tile, tech_level, production_time, city_size, flags, hit_points, repair_per_turn, move_type_bits, move_points,
        terrain_defense, fuel, refuel_per_turn, cargo_types, cargo_space, cargo_load_count_per_turn, battle_type, attack, defense,
        city_light_ground_modifier, city_attack_modifier, stealth_version, stealth_attack, stealth_defense, vision_range,
        visible_from_range, range, ranged_attack_modifier, ranged_attack_ammo, ranged_attack_count_per_turn, audio_loop, audio_frequency
    );
}

void add_type(Content_hash& hash, const Terrain_type& terrain_type)
{
    const auto& [
        name, tile, move_type_allow_mask, move_cost, threat, damaged_version, defence_bonus, city_size, strength, move_type_level_mask,
        flags, generate_elevation, generate_priority, generate_base, generate_min_temperature, generate_max_temperature,
        generate_min_humidity, generate_max_humidity, generate_ratio, group
    ] = terrain_type;
    add_all(
        hash,
        name, tile, move_type_allow_mask, move_cost, threat, damaged_version, defence_bonus, city_size, strength, move_type_level_mask,
        flags, generate_elevation, generate_priority, generate_base, generate_min_temperature, generate_max_temperature,
        generate_min_humidity, generate_max_humidity, generate_ratio, group
    );
}

}

void Content_hash::add_byte(const uint8_t value)
{
    constexpr uint64_t prime = 0x100000001b3u;
    m_hash = (m_hash ^ value) * prime;
}

void Content_hash::add(const uint32_t value)
{
    for (uint32_t shift = 0; shift < 32u; shift += 8u) {
        add_byte(static_cast<uint8_t>((value >> shift) & 0xffu));
    }
}

void Content_hash::add(const uint64_t value)
{
    add(static_cast<uint32_t>(value & 0xffffffffu));
    add(static_cast<uint32_t>(value >> 32u));
}

void Content_hash::add(const int value)
{
    add(static_cast<uint32_t>(value));
}

void Content_hash::add(const float value)
{
    add(std::bit_cast<uint32_t>(value));
}

void Content_hash::add(const std::string& value)
{
    add(static_cast<uint32_t>(value.size()));
    for (const char c : value) {
        add_byte(static_cast<uint8_t>(c));
    }
}

auto Content_hash::get() const -> uint64_t
{
    return m_hash;
}

auto get_definition_hash(const Tiles& tiles) -> uint64_t
{
    Content_hash hash;
    hash.add(static_cast<uint32_t>(tiles.get_unit_type_count()));
    for (std::size_t i = 0; i < tiles.get_unit_type_count(); ++i) {
        add_type(hash, tiles.get_unit_type(static_cast<unit_t>(i)));
    }
    hash.add(static_cast<uint32_t>(tiles.get_terrain_type_count()));
    for (std::size_t i = 0; i < tiles.get_terrain_type_count(); ++i) {
        add_type(hash, tiles.get_terrain_type(static_cast<terrain_t>(i)));
    }
    hash.add(static_cast<uint32_t>(tiles.get_terrain_group_count()));
    for (std::size_t i = 0; i < tiles.get_terrain_group_count(); ++i) {
        hash.add(tiles.get_terrain_group(i).base_terrain_type);
    }
    return hash.get();
}

} // namespace power_deluxe

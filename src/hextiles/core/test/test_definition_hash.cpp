#include "definition_hash.hpp"

#include "game_fixture.hpp"

#include <functional>
#include <set>
#include <string>
#include <vector>

namespace hextiles::test {

namespace {

[[nodiscard]] auto make_tiles() -> Tiles
{
    return Tiles{HEXTILES_TEST_RESOURCE_DIR};
}

}

TEST(Definition_hash, has_known_values)
{
    Content_hash bytes;
    EXPECT_EQ(bytes.get(), 0xcbf29ce484222325u);
    bytes.add(uint32_t{0x64636261u}); // "abcd" in the lowest byte first
    EXPECT_EQ(bytes.get(), 0xfc179f83ee0724ddu);
    Content_hash split;
    Content_hash other_split;
    split      .add(std::string{"ab"});
    split      .add(std::string{"c"});
    other_split.add(std::string{"a"});
    other_split.add(std::string{"bc"});
    EXPECT_NE(split.get(), other_split.get());
}

TEST(Definition_hash, is_the_same_for_the_same_definitions)
{
    const Tiles tiles = make_tiles();
    EXPECT_EQ(get_definition_hash(tiles), get_definition_hash(get_tiles()));
    EXPECT_EQ(get_definition_hash(tiles), get_definition_hash(tiles));
}

TEST(Definition_hash, changes_with_every_field)
{
    Tiles          tiles    = make_tiles();
    const uint64_t original = get_definition_hash(tiles);
    std::set<uint64_t> hashes{original};
    const auto check = [&tiles, &hashes, original](auto& field, const int index) -> void {
        const auto before = field;
        field += 1;
        EXPECT_TRUE(hashes.insert(get_definition_hash(tiles)).second) << "field " << index;
        field = before;
        EXPECT_EQ(get_definition_hash(tiles), original) << "field " << index;
    };
    const auto check_all = [&check](auto&... fields) -> void {
        int index = 0;
        (check(fields, index++), ...);
    };
    Unit_type& u = tiles.get_unit_type(infantry_unit_type);
    check_all(
        u.name, u.tile, u.tech_level, u.production_time, u.city_size, u.flags, u.hit_points, u.repair_per_turn, u.move_type_bits,
        u.move_points[0], u.move_points[1], u.terrain_defense, u.fuel, u.refuel_per_turn, u.cargo_types, u.cargo_space,
        u.cargo_load_count_per_turn, u.battle_type, u.attack[0], u.attack[1], u.attack[2], u.attack[3], u.defense[0], u.defense[1],
        u.defense[2], u.defense[3], u.city_light_ground_modifier, u.city_attack_modifier, u.stealth_version, u.stealth_attack,
        u.stealth_defense, u.vision_range[0], u.vision_range[1], u.visible_from_range[0], u.visible_from_range[1], u.range[0], u.range[1],
        u.ranged_attack_modifier, u.ranged_attack_ammo, u.ranged_attack_count_per_turn, u.audio_loop, u.audio_frequency
    );
    Terrain_type& t = tiles.get_terrain_type(Terrain_default);
    check_all(
        t.name, t.tile, t.move_type_allow_mask, t.move_cost, t.threat, t.damaged_version, t.defence_bonus, t.city_size, t.strength,
        t.move_type_level_mask, t.flags, t.generate_elevation, t.generate_priority, t.generate_base, t.generate_min_temperature,
        t.generate_max_temperature, t.generate_min_humidity, t.generate_max_humidity, t.generate_ratio, t.group
    );
    check_all(tiles.get_terrain_group(0).base_terrain_type);
    tiles.add_terrain_group();
    EXPECT_NE(get_definition_hash(tiles), original);
}

} // namespace hextiles::test

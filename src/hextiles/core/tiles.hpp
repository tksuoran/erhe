#pragma once

#include "coordinate.hpp"
#include "terrain_type.hpp"
#include "unit_type.hpp"
#include "types.hpp"

#include "etl/vector.h"

#include <filesystem>
#include <string>
#include <vector>

namespace hextiles {

// A definition file as it is on disk
class Definition_text
{
public:
    std::string name;
    std::string text;
};

class Tiles
{
public:
    explicit Tiles(const std::filesystem::path& definitions_directory = "res/hextiles");

    // Public API
    auto get_terrain_from_tile             (terrain_tile_t terrain_tile) const -> terrain_t;
    auto is_terrain_tile                   (terrain_tile_t terrain_tile) const -> bool; // whether get_terrain_from_tile() takes it
    auto get_terrain_tile_from_terrain     (terrain_t terrain) const -> terrain_tile_t;
    auto get_terrain_type                  (terrain_t terrain) const -> const Terrain_type&;
    auto get_terrain_type                  (terrain_t terrain) -> Terrain_type&;
    auto get_terrain_group_tile            (int group, unsigned int neighbor_mask) const -> terrain_tile_t;
    auto get_terrain_type_count            () const -> size_t;
    auto get_terrain_group_count           () const -> size_t;
    auto get_terrain_replacement_rule_count() const -> size_t;
    auto get_unit_type_count               () const -> size_t;
    auto get_unit_type                     (unit_t unit) const -> const Unit_type&;
    auto get_unit_type                     (unit_t unit) -> Unit_type&;
    auto get_city_unit_type                (int city_size) const -> unit_t;
    auto get_terrain_group                 (size_t group) const -> const Terrain_group&;
    auto get_terrain_group                 (size_t group) -> Terrain_group&;
    auto get_terrain_replacement_rule      (size_t replacement_rule) const -> const Terrain_replacement_rule&;
    auto get_terrain_replacement_rule      (size_t replacement_rule) -> Terrain_replacement_rule&;

    // The files the definitions were read from, those that exist
    [[nodiscard]] auto get_definition_texts() const -> std::vector<Definition_text>;

    void update_terrain_groups();

    auto remove_terrain_group           (int group_id) -> bool;
    auto remove_terrain_replacement_rule(int rule_id) -> bool;
    void add_terrain_group              ();
    void add_terrain_replacement_rule   ();

    void load_terrain_defs   ();
    void save_terrain_defs   ();
    void load_unit_defs      ();
    void save_unit_defs      ();

    void load_terrain_group_defs();
    void save_terrain_group_defs();

    void load_terrain_replacement_rule_defs();
    void save_terrain_replacement_rule_defs();

    //void make_terrain_type_combo(const char* label, terrain_t& value);

private:
    auto definition_path(const char* file_name) const -> std::string;

    void load_terrain_defs_v4();
    void load_terrain_defs_v5();
    void save_terrain_defs_v5();

    void load_terrain_group_defs_v1();
    void save_terrain_group_defs_v1();

    void load_unit_defs_v1();
    void load_unit_defs_v2();
    void save_unit_defs_v2();

    void load_terrain_replacement_rule_defs_v1();
    void save_terrain_replacement_rule_defs_v1();

    std::filesystem::path                 m_definitions_directory;
    std::vector<Terrain_type>             m_terrain_types;
    std::vector<Terrain_group>            m_terrain_groups;
    std::vector<Terrain_replacement_rule> m_terrain_replacement_rules;
    std::vector<Unit_type>                m_unit_types;
};

class Map;

auto get_terrain_type_at(const Tiles& tiles, const Map& map, Tile_coordinate position) -> const Terrain_type&;

// Fits the terrain of the hex to its neighbors, as maps are made: the terrain itself can change, such as a mountain between mountains to a peak
void update_group_terrain(
    const Tiles&    tiles,
    Map&            map,
    Tile_coordinate position
);

using Placed_hexes = etl::vector<Tile_coordinate, 1 + direction_count>;

// Puts the terrain into the hex, with the shape that fits its neighbors, and fits the shapes of those neighbors that link to the old terrain
// and not to the new one, or the other way round. No neighbor becomes another terrain. Returns the hexes that changed.
auto place_terrain(const Tiles& tiles, Map& map, Tile_coordinate position, terrain_t terrain) -> Placed_hexes;

} // namespace hextiles

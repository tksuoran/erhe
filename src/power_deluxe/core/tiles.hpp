#pragma once

#include "coordinate.hpp"
#include "definitions.hpp"
#include "terrain_type.hpp"
#include "unit_type.hpp"
#include "types.hpp"

#include "etl/vector.h"

#include <filesystem>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace power_deluxe {

class Tiles
{
public:
    explicit Tiles(const std::filesystem::path& definitions_directory = "res/power_deluxe"); // throws when a file can not be read
    explicit Tiles(Definitions&& definitions); // that find_definition_error() takes, or none at all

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
    auto get_start_unit_type               () const -> unit_t; // each player begins with one in each of its cities
    auto get_terrain_group                 (size_t group) const -> const Terrain_group&;
    auto get_terrain_group                 (size_t group) -> Terrain_group&;
    auto get_terrain_replacement_rule      (size_t replacement_rule) const -> const Terrain_replacement_rule&;
    auto get_terrain_replacement_rule      (size_t replacement_rule) -> Terrain_replacement_rule&;

    // The files as they would be saved now: they always fit get_definition_hash()
    [[nodiscard]] auto get_definition_texts() const -> std::vector<Definition_text>;

    void update_terrain_groups();

    auto remove_terrain_group           (int group_id) -> bool;
    auto remove_terrain_replacement_rule(int rule_id) -> bool;
    void add_terrain_group              ();
    void add_terrain_replacement_rule   ();

    // A failed load keeps the types. A save that the next start would refuse is not written. A notice tells why.
    void load_terrain_defs   ();
    void save_terrain_defs   ();
    void load_unit_defs      ();
    void save_unit_defs      ();

    void load_terrain_group_defs();
    void save_terrain_group_defs();

    void load_terrain_replacement_rule_defs();
    void save_terrain_replacement_rule_defs();

private:
    template <typename T>
    using Reader = std::optional<std::string>(std::string_view text, std::vector<T>& out_types);

    [[nodiscard]] auto get_definitions() const -> Definitions;
    [[nodiscard]] auto set_definitions(Definitions&& definitions, std::string& out_error) -> bool;
    template <typename T>
    void reload(const char* file_name, Reader<T>* read_types, std::vector<T> Definitions::* types);
    template <typename T>
    [[nodiscard]] auto load_file(const char* file_name, Reader<T>* read_types, std::vector<T>& out_types, std::string& out_error) const -> bool;

    template <typename T>
    void save(const char* file_name, const std::string& text, Reader<T>* read_types, std::vector<T> Definitions::* types) const;
    void save_file(const char* file_name, const std::string& text) const;
    void fit_terrain_replacement_rules();

    std::filesystem::path                 m_definitions_directory;
    std::vector<Terrain_type>             m_terrain_types;
    std::vector<Terrain_group>            m_terrain_groups;
    std::vector<Terrain_replacement_rule> m_terrain_replacement_rules;
    std::vector<Unit_type>                m_unit_types;
};

// Of untrusted texts, as a recording or a host has them; nullptr when no game can be played with them, and out_error tells why
[[nodiscard]] auto make_tiles(std::span<const Definition_text> texts, std::string& out_error) -> std::shared_ptr<const Tiles>;

// The definitions of a new game: what the editors do to the tiles does not change them. nullptr as for make_tiles().
[[nodiscard]] auto copy_for_game(const Tiles& tiles, std::string& out_error) -> std::shared_ptr<const Tiles>;

class Map;

auto get_terrain_type_at(const Tiles& tiles, const Map& map, Tile_coordinate position) -> const Terrain_type&;

// Fits the terrain of the hex to its neighbors, as maps are made: the terrain itself can change, such as a mountain between mountains to a peak
void update_group_terrain(
    const Tiles&    tiles,
    Map&            map,
    Tile_coordinate position
);

// The shape of the terrain that place_terrain() puts into the hex
[[nodiscard]] auto get_placed_tile(const Tiles& tiles, const Map& map, Tile_coordinate position, terrain_t terrain) -> terrain_tile_t;

using Placed_hexes = etl::vector<Tile_coordinate, 1 + direction_count>;

// Puts the terrain into the hex, with the shape that fits its neighbors, and fits the shapes of those neighbors that link to the old terrain
// and not to the new one, or the other way round. No neighbor becomes another terrain. Returns the hexes that changed.
auto place_terrain(const Tiles& tiles, Map& map, Tile_coordinate position, terrain_t terrain) -> Placed_hexes;

} // namespace power_deluxe

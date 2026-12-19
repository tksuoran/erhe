#pragma once

#include "coordinate.hpp"
#include "travel_field.hpp"

#include <cstddef>
#include <optional>
#include <vector>

namespace hextiles {

class Enemy_memory;
class Game_state;
class Region_map;
class Tiles;

// Land that is connected for units on foot, as far as the player knows, with what the player knows to be there
class Land_region
{
public:
    std::vector<Tile_coordinate> own_cities;
    std::vector<Tile_coordinate> free_cities;  // without an owner
    std::vector<Tile_coordinate> enemy_cities;
    int                          unit_count {0};   // own land units, none that are carried
    double                       own_worth  {0.0}; // of these, in production time
    double                       enemy_worth{0.0}; // of the land units of the enemies that were seen lately
    std::vector<Tile_coordinate> enemy_places;     // of these and of their cities
    bool                         has_enemies{false}; // seen at any time and not known to be gone
    std::vector<Tile_coordinate> unexplored;         // its hexes beside unknown ones
    int                          size       {0};
};

// The islands of a map (doc/hextiles.md "Bot")
class Land_regions
{
public:
    explicit Land_regions(const Tiles& tiles);

    // The regions come from the region map, which knows the state
    void update(const Game_state& state, int player, const Enemy_memory& enemies, Region_map& regions);

    [[nodiscard]] auto get_regions() const -> const std::vector<Land_region>&;
    [[nodiscard]] auto find       (Tile_coordinate position) const -> std::optional<std::size_t>; // the index of the region
    [[nodiscard]] auto find_nearby(Tile_coordinate position) const -> std::optional<std::size_t>; // or that of a neighbor hex

    // So little of the unknown hexes between them can be land that nobody should wait for a way
    [[nodiscard]] auto is_overseas(std::size_t source, std::size_t region) const -> bool;

private:
    [[nodiscard]] auto get_index(Tile_coordinate position) const -> std::size_t;
    void               find_gaps(const Game_state& state, int player, std::size_t source, std::vector<int>& out_gaps);

    const Tiles&              m_tiles;
    const Game_state*         m_state{nullptr};
    std::vector<Land_region>  m_regions;
    std::vector<int>          m_labels;          // of each hex, -1 without a region
    double                    m_land_share{0.0}; // of the known hexes
    std::vector<std::vector<int>> m_gaps;        // for each region with own cities the fewest unknown hexes to each other one, closed without a way
    Hex_neighbors             m_neighbors;
    std::vector<int>          m_hex_gaps;        // scratch
    std::vector<std::size_t>  m_open;            // scratch
    std::vector<std::size_t>  m_next;            // scratch
};

} // namespace hextiles

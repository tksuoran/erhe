#include "generated_map.hpp"

#include "game_fixture.hpp"
#include "random.hpp"
#include "terrain_type.hpp"
#include "tiles.hpp"

#include <algorithm>
#include <vector>

namespace power_deluxe::test {

namespace {

constexpr terrain_t deep_water = 1;
constexpr terrain_t coast      = 6;
constexpr terrain_t river      = 5;
constexpr terrain_t land_patches[] = {41, 41, 45, 52, 8}; // forest twice, mountain, rough, swamp

// A different random stream for the map than for the game of the same seed
constexpr uint64_t map_salt = 0x6d61702d67656e31ull;

void set(Map& map, const Tile_coordinate position, const terrain_t terrain)
{
    map.set_terrain_tile(position, get_tiles().get_terrain_tile_from_terrain(terrain));
}

[[nodiscard]] auto is_land(const Map& map, const Tile_coordinate position) -> bool
{
    return map.get_terrain_tile(position) != get_tiles().get_terrain_tile_from_terrain(deep_water);
}

[[nodiscard]] auto random_hex(Random& random, const int width, const int height, const int margin) -> Tile_coordinate
{
    return Tile_coordinate{
        static_cast<coordinate_t>(margin + random.uniform(width - (2 * margin))),
        static_cast<coordinate_t>(margin + random.uniform(height - (2 * margin)))
    };
}

// Land along a random walk from the center, in discs of radius 1 to 3, until the mass has its hexes
void grow_mass(Map& map, Random& random, Tile_coordinate center, const int hex_count)
{
    int grown = 0;
    for (int step = 0; (grown < hex_count) && (step < (hex_count * 4)); ++step) {
        map.hex_circle(
            center, 0, 1 + random.uniform(3),
            [&map, &grown](const Tile_coordinate position) -> void {
                if (!is_land(map, position)) {
                    set(map, position, Terrain_default);
                    ++grown;
                }
            }
        );
        for (int move = 0; move < 2; ++move) {
            const Tile_coordinate next = map.neighbor(center, static_cast<direction_t>(random.uniform(6)));
            if (map.contains(next) && (next.x > 1) && (next.y > 1) && (next.x < (map.width() - 2)) && (next.y < (map.height() - 2))) {
                center = next;
            }
        }
    }
}

// A strip of land three hexes wide from one hex to the other, so that land units can go between the masses
void join(Map& map, const Tile_coordinate from, const Tile_coordinate to)
{
    Tile_coordinate position = from;
    while (position != to) {
        map.hex_circle(position, 0, 1, [&map](const Tile_coordinate hex) -> void { set(map, hex, Terrain_default); });
        Tile_coordinate best          = position;
        int             best_distance = map.distance(position, to);
        for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
            const Tile_coordinate next = map.neighbor(position, direction);
            if (map.contains(next) && (map.distance(next, to) < best_distance)) {
                best          = next;
                best_distance = map.distance(next, to);
            }
        }
        if (best == position) {
            break;
        }
        position = best;
    }
}

}

auto make_generated_map(const uint64_t seed) -> Map
{
    Random    random{seed ^ map_salt};
    const int width  = 36 + (2 * random.uniform(11));
    const int height = 28 + (2 * random.uniform(8));
    Map       map    = make_map(width, height, deep_water);

    const int mass_count = 1 + random.uniform(3);
    const int land_hexes = (width * height * (55 + random.uniform(20))) / 100;
    std::vector<Tile_coordinate> centers;
    for (int mass = 0; mass < mass_count; ++mass) {
        centers.push_back(random_hex(random, width, height, 4));
        grow_mass(map, random, centers.back(), land_hexes / mass_count);
    }
    for (std::size_t mass = 1; mass < centers.size(); ++mass) {
        join(map, centers[mass - 1], centers[mass]);
    }

    // Lakes in the land
    const int lake_count = random.uniform(4);
    for (int lake = 0; lake < lake_count; ++lake) {
        const Tile_coordinate center = random_hex(random, width, height, 3);
        if (is_land(map, center)) {
            map.hex_circle(center, 0, 1 + random.uniform(2), [&map](const Tile_coordinate position) -> void { set(map, position, deep_water); });
        }
    }

    // Terrain on the land
    const int patch_count = (width * height) / 40;
    for (int patch = 0; patch < patch_count; ++patch) {
        const Tile_coordinate center  = random_hex(random, width, height, 0);
        const terrain_t       terrain = land_patches[random.uniform(5)];
        map.hex_circle(
            center, 0, random.uniform(3),
            [&map, terrain](const Tile_coordinate position) -> void {
                if (is_land(map, position)) {
                    set(map, position, terrain);
                }
            }
        );
    }

    // Sometimes a river from the top to the bottom, with a bridge every 8 to 12 rows
    if (random.uniform(3) == 0) {
        const int column = 6 + random.uniform(width - 12);
        int       next_bridge = 4 + random.uniform(6);
        for (int row = 0; row < height; ++row) {
            const Tile_coordinate position{static_cast<coordinate_t>(column), static_cast<coordinate_t>(row)};
            if (!is_land(map, position)) {
                continue;
            }
            const bool is_bridge = row == next_bridge;
            next_bridge += is_bridge ? (8 + random.uniform(5)) : 0;
            set(map, position, is_bridge ? Terrain_bridges[direction_north_east] : river);
        }
    }

    // Coast around the land
    std::vector<Tile_coordinate> shore;
    map.for_each_tile(
        [&map, &shore](const Tile_coordinate position) -> void {
            if (is_land(map, position)) {
                return;
            }
            for (direction_t direction = direction_first; direction <= direction_last; ++direction) {
                const Tile_coordinate next = map.neighbor(position, direction);
                const terrain_tile_t  tile = map.contains(next) ? map.get_terrain_tile(next) : terrain_tile_t{};
                const terrain_t       kind = map.contains(next) ? get_tiles().get_terrain_from_tile(tile) : deep_water;
                if ((kind != deep_water) && (kind != coast) && (kind != river)) {
                    shore.push_back(position);
                    return;
                }
            }
        }
    );
    for (const Tile_coordinate position : shore) {
        set(map, position, coast);
    }
    return map;
}

auto make_generated_parameters(const uint64_t seed, const Map& map) -> Game_parameters
{
    int land_count = 0;
    map.for_each_tile(
        [&map, &land_count](const Tile_coordinate position) -> void {
            const terrain_t kind = get_tiles().get_terrain_from_tile(map.get_terrain_tile(position));
            land_count += ((kind != deep_water) && (kind != coast) && (kind != river)) ? 1 : 0;
        }
    );
    Game_parameters parameters;
    parameters.seed                  = seed;
    parameters.land_city_count       = std::clamp(land_count / 60, 8, 30);
    parameters.coastal_city_count    = std::clamp(land_count / 120, 2, 14);
    parameters.minimum_city_distance = 5;
    parameters.starting_city_count   = 3;
    return parameters;
}

} // namespace power_deluxe::test

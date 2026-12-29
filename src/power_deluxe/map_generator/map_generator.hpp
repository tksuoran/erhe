#pragma once

#include "map_generator/biome.hpp"
#include "map_generator/fbm_noise.hpp"
#include "map_generator/variations.hpp"

#include "coordinate.hpp"
#include "terrain_type.hpp"
#include "types.hpp"

#include "erhe_imgui/imgui_window.hpp"

#include "etl/vector.h"

#include <optional>

namespace erhe::imgui {
    class Imgui_renderer;
    class Imgui_windows;
}

namespace power_deluxe {

class Map;
class Map_editor;
class Tiles;

enum class Land_form : unsigned int {
    free_form = 0,   // whatever land the noise gives
    one_land_mass    // with lakes and a sea; every unit that walks can reach all of it
};

class Map_generator : public erhe::imgui::Imgui_window
{
public:
    Map_generator(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Map_editor&                  map_editor,
        Tiles&                       tiles
    );

    // Implements Imgui_window
    void imgui() override;

    // Replaces the terrain of the whole map; its size stays
    // water_share is 0..1 of the map before the terrain rules; without it the ratios of the terrain types decide
    void generate(Map& map, Land_form land_form = Land_form::free_form, std::optional<float> water_share = std::nullopt);

    // The next map is another one
    void randomize();
    void set_seed (uint64_t seed); // the same seed makes the same map

private:
    void update_elevation_terrains ();
    void generate_noise_pass       (Map& map);
    void generate_base_terrain_pass(Map& map);
    void set_water_share           (float water_share);
    void flood_islands             (Map& map);
    auto get_variation             (terrain_t base_terrain, float temperature, float humidity) const -> terrain_t;
    void generate_variation_pass   (Map& map);
    void apply_rule                (Map& map, const Terrain_replacement_rule& rule);
    void generate_apply_rules_pass (Map& map);
    void generate_group_fix_pass   (Map& map);

    Map_editor& m_map_editor;
    Tiles&      m_tiles;

    Fbm_noise   m_noise;
    Variations  m_elevation_generator  {};
    Variations  m_temperature_generator{};
    Variations  m_humidity_generator   {};
    Variations  m_variation_generator  {};

    etl::vector<Biome, max_biome_count> m_biomes;
};

} // namespace power_deluxe

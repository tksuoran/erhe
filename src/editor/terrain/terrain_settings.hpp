#pragma once

#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace erhe { class Hierarchy; }

namespace editor {

class Terrain;

// The limits every terrain input (MCP, Create window, Properties window) is checked against before the library sees it.
static constexpr int         max_create_region_count  = 64;
static constexpr std::size_t max_terrain_sample_count = std::size_t{4096} * std::size_t{4096};
static constexpr int         max_region_coordinate    = 1 << 20;
static constexpr float       max_terrain_height       = erhe::terrain::max_noise_amplitude;
static constexpr float       default_snow_height      = 120.0f;

// What a new terrain is made from; the defaults are those of MCP terrain_create.
class Terrain_create_settings
{
public:
    std::string                name          {"Terrain"};
    glm::vec3                  position      {0.0f};
    float                      sample_spacing{erhe::terrain::default_sample_spacing};
    int                        region_size   {erhe::terrain::default_region_size};
    glm::ivec2                 region_min    {0, 0};
    glm::ivec2                 region_count  {1, 1};
    erhe::terrain::Region_fill fill          {};
};

// Empty when valid; else the reason, worded for a user and an MCP reply alike.
[[nodiscard]] auto region_fill_refusal         (const erhe::terrain::Region_fill& fill) -> std::optional<std::string>;
[[nodiscard]] auto terrain_create_refusal      (const Terrain_create_settings& settings) -> std::optional<std::string>;
// A terrain is made under the scene root, and its name is unique among the root's children.
[[nodiscard]] auto terrain_name_refusal        (const erhe::Hierarchy& parent, std::string_view name) -> std::optional<std::string>;
[[nodiscard]] auto terrain_region_add_refusal   (const Terrain& terrain, glm::ivec2 region, const erhe::terrain::Region_fill& fill) -> std::optional<std::string>;
// The last region is not removed: a terrain without regions has nothing to select or sculpt.
[[nodiscard]] auto terrain_region_remove_refusal(const Terrain& terrain, glm::ivec2 region) -> std::optional<std::string>;
[[nodiscard]] auto snow_height_refusal          (float snow_height) -> std::optional<std::string>;

// A terrain item with the settings' regions filled and its world translation; the settings must be valid.
[[nodiscard]] auto make_filled_terrain(const Terrain_create_settings& settings) -> std::shared_ptr<Terrain>;

} // namespace editor

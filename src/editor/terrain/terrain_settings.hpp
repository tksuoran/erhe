#pragma once

#include "erhe_primitive/material.hpp"
#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_surface.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

namespace erhe { class Hierarchy; }

namespace editor {

class Scene_root;
class Terrain;

// The limits every terrain input (MCP, Create window, Properties window) is checked against before the library sees it.
static constexpr int         max_create_region_count  = 64;
static constexpr std::size_t max_terrain_sample_count = std::size_t{4096} * std::size_t{4096};
static constexpr int         max_region_coordinate    = 1 << 20;
static constexpr float       max_terrain_height       = erhe::terrain::max_noise_amplitude;
static constexpr float       default_snow_height      = 120.0f;
// Checker cells per region side: a power of two from 2 to the region size (one cell per sample quad).
static constexpr int         default_checker_cells    = 16;
static constexpr int         min_checker_cells        = 2;
// The chunk level of detail the collision bodies are built from: 0 (the sample grid) to 4.
static constexpr int         default_collision_level  = 0;
static constexpr int         max_collision_level      = 4;

// The brush limits of the Terrain tool and MCP terrain_stroke (doc/editor/terrain.md "Terrain tool").
static constexpr float       min_brush_radius         = 0.5f;
static constexpr float       max_brush_radius         = 200.0f;
static constexpr float       min_brush_strength       = 0.01f;
static constexpr float       max_brush_strength       = 100.0f;
static constexpr float       max_brush_time_step      = 1.0f;
// The tool's dab time step is the frame's, at most this: below 20 frames per second a stroke slows down instead of
// growing its dabs.
static constexpr float       max_tool_dab_time_step   = 0.05f;
static constexpr std::size_t max_stroke_point_count   = 4096;
static constexpr float       brush_radius_wheel_step  = 1.1f;

// One stroke's brush: what each of its dabs applies.
class Terrain_brush_settings
{
public:
    erhe::terrain::Brush_operation operation{erhe::terrain::Brush_operation::raise};
    float                          radius   {20.0f};
    float                          strength {5.0f};
    float                          falloff  {0.5f};
};

[[nodiscard]] auto c_str              (erhe::terrain::Brush_operation operation) -> const char*;
[[nodiscard]] auto find_brush_operation(std::string_view name) -> std::optional<erhe::terrain::Brush_operation>;
// The largest brush radius on the terrain: max_brush_radius, and at most get_max_dab_radius() of its spacing.
[[nodiscard]] auto get_max_brush_radius(const Terrain& terrain) -> float;
[[nodiscard]] auto terrain_brush_refusal(const Terrain& terrain, const Terrain_brush_settings& settings) -> std::optional<std::string>;
[[nodiscard]] auto brush_time_step_refusal(float time_step) -> std::optional<std::string>;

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
// A terrain is made only in a scene whose Save Scene stores terrains: not a USD-backed scene, not a prepared run.
[[nodiscard]] auto terrain_scene_refusal       (const Scene_root& scene_root) -> std::optional<std::string>;
// A terrain is made under the scene root, and its name is unique among the root's children.
[[nodiscard]] auto terrain_name_refusal        (const erhe::Hierarchy& parent, std::string_view name) -> std::optional<std::string>;
[[nodiscard]] auto terrain_region_add_refusal   (const Terrain& terrain, glm::ivec2 region, const erhe::terrain::Region_fill& fill) -> std::optional<std::string>;
// The last region is not removed: a terrain without regions has nothing to select or sculpt.
[[nodiscard]] auto terrain_region_remove_refusal(const Terrain& terrain, glm::ivec2 region) -> std::optional<std::string>;
[[nodiscard]] auto snow_height_refusal          (float snow_height) -> std::optional<std::string>;
[[nodiscard]] auto checker_cells_refusal        (int checker_cells, int region_size) -> std::optional<std::string>;
[[nodiscard]] auto collision_level_refusal      (int collision_level) -> std::optional<std::string>;

// Whether a chunk rebuild follows a change of the heights (collision follows) or of the look only.
enum class Terrain_height_change : unsigned int
{
    changed = 0,
    unchanged
};

// The surface look of a terrain, set together by Terrain_surface_operation.
class Terrain_surface
{
public:
    float snow_height    {default_snow_height};
    int   checker_cells  {default_checker_cells};
    int   collision_level{default_collision_level};
};

// What one surface change rebuilt.
class Terrain_surface_rebuild
{
public:
    std::size_t chunks{0};
    std::size_t bodies{0};
};

// The fields of a Terrain_surface one edit changes; an empty field keeps the terrain's value.
class Terrain_surface_change
{
public:
    std::optional<float> snow_height;
    std::optional<int>   checker_cells;
    std::optional<int>   collision_level;
};

// The surface materials of a terrain (doc/editor/terrain.md "Surface materials"): materials of the scene's library,
// drawn as the terrain material's layer materials; an empty palette draws the vertex color ramp.
using Terrain_palette = erhe::primitive::Layer_materials;
static_assert(std::tuple_size_v<Terrain_palette> == erhe::terrain::surface_entry_count);

[[nodiscard]] auto has_palette_entry(const Terrain_palette& palette) -> bool;
// Every set entry of the rule names a palette entry (0 .. 7).
[[nodiscard]] auto surface_rule_refusal(const erhe::terrain::Surface_rule& rule) -> std::optional<std::string>;
// A palette entry is a material of the scene's material library.
[[nodiscard]] auto palette_material_refusal(const Scene_root& scene_root, const erhe::primitive::Material& material) -> std::optional<std::string>;

// The palette entries and the rule one edit changes; an empty field keeps the terrain's value, an entry holding null
// clears it.
class Terrain_palette_change
{
public:
    std::array<std::optional<std::shared_ptr<erhe::primitive::Material>>, erhe::terrain::surface_entry_count> entries{};
    std::optional<erhe::terrain::Surface_rule> rule{};

    [[nodiscard]] auto is_empty() const -> bool;
};

// A terrain item with the settings' regions filled and its world translation; the settings must be valid.
[[nodiscard]] auto make_filled_terrain(const Terrain_create_settings& settings) -> std::shared_ptr<Terrain>;

} // namespace editor

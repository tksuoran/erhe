#pragma once

#include "erhe_primitive/material.hpp"
#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_color.hpp"
#include "erhe_terrain/terrain_curvature.hpp"
#include "erhe_terrain/terrain_data.hpp"
#include "erhe_terrain/terrain_fill.hpp"
#include "erhe_terrain/terrain_resample.hpp"
#include "erhe_terrain/terrain_surface.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <string_view>

namespace erhe { class Hierarchy; }
namespace erhe::graphics { class Texture; }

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
// The layer height blend of the palette materials (doc/editor/terrain.md "Surface materials").
static constexpr float       default_blend_width      = 0.2f;
static constexpr float       default_height_influence = 1.0f;
// The painted wetness under a palette (doc/editor/terrain.md "Color layer"): the roughness of full wetness and the
// share of the base color it removes.
static constexpr float       default_wet_roughness    = 0.15f;
static constexpr float       default_wet_darkening    = 0.4f;
// The shared height map's UV scale: texture repeats per metre of the texture source (one repeat per 10 m).
static constexpr float       default_height_map_scale = 0.1f;
static constexpr float       max_height_map_scale     = 1.0e4f;
static constexpr float       max_height_map_offset    = 1.0e6f;

// The brush limits of the Terrain tool and MCP terrain_stroke (doc/editor/terrain.md "Terrain tool").
static constexpr float       min_brush_radius         = 0.0f;
static constexpr float       max_brush_radius         = 200.0f;
static constexpr float       min_brush_strength       = 0.01f;
static constexpr float       max_brush_strength       = 100.0f;
static constexpr float       max_brush_time_step      = 1.0f;
// The tool's dab time step is the frame's, at most this: below 20 frames per second a stroke slows down instead of
// growing its dabs.
static constexpr float       max_tool_dab_time_step   = 0.05f;
static constexpr std::size_t max_stroke_point_count   = 4096;
static constexpr float       brush_radius_wheel_step  = 1.1f;
static constexpr float       brush_radius_wheel_floor = 0.01f; // the wheel steps between 0 and this in one step

// Spray strength: full blends per second (doc/editor/terrain.md "Terrain tool").
static constexpr float       min_spray_strength       = 0.01f;
static constexpr float       max_spray_strength       = 10.0f;
static constexpr float       default_spray_strength   = 1.0f;

// What a stroke does: the sculpt operations edit the heights, the surface operations the surface map, the walkability
// operations the walkability layer, tint, wet and dry the color layer.
enum class Terrain_operation : unsigned int
{
    raise = 0,
    lower,
    smooth,
    flatten,
    paint,
    spray,
    unpaint,
    smudge,
    material_smooth,
    material_smudge,
    mark_walkable,
    mark_blocked,
    clear_walkability,
    tint,
    wet,
    dry
};

// The sample layer a stroke edits.
enum class Terrain_layer : unsigned int
{
    heights = 0,
    surface,
    walkability,
    color
};

[[nodiscard]] auto c_str                 (Terrain_operation operation) -> const char*;
[[nodiscard]] auto find_terrain_operation(std::string_view name) -> std::optional<Terrain_operation>;
[[nodiscard]] auto get_layer             (Terrain_operation operation) -> Terrain_layer;
// The library operation of a sculpt or a surface operation; the operation is of that layer.
[[nodiscard]] auto to_brush_operation    (Terrain_operation operation) -> erhe::terrain::Brush_operation;
[[nodiscard]] auto to_surface_operation  (Terrain_operation operation) -> erhe::terrain::Surface_operation;
// The value a walkability operation writes; the operation is of that layer.
[[nodiscard]] auto to_walkability_value  (Terrain_operation operation) -> erhe::terrain::Walkability;
// The library operation of a color layer operation; the operation is of that layer.
[[nodiscard]] auto to_color_operation    (Terrain_operation operation) -> erhe::terrain::Color_operation;
// Paint and spray put a palette entry on the samples; unpaint, material smooth and smudge and the sculpt operations take none.
[[nodiscard]] auto uses_palette_entry    (Terrain_operation operation) -> bool;
// The surface operations but unpaint read the palette: a terrain with an empty palette takes none of them.
[[nodiscard]] auto uses_palette          (Terrain_operation operation) -> bool;
// Spray, material smooth, material smudge and the color layer operations read the spray strength; the sculpt
// operations the strength.
[[nodiscard]] auto uses_spray_strength   (Terrain_operation operation) -> bool;
// The walkability operations write their value over the whole shape: they read no falloff.
[[nodiscard]] auto uses_falloff          (Terrain_operation operation) -> bool;
// Smudge and material smudge carry a patch of samples from dab to dab.
[[nodiscard]] auto is_smudge             (Terrain_operation operation) -> bool;

// One stroke's brush: what each of its dabs applies.
class Terrain_brush_settings
{
public:
    Terrain_operation operation{Terrain_operation::raise};
    float             radius   {20.0f};
    float             strength {5.0f}; // sculpt: of the operation; spray, material smooth and smudge: per second; paint, unpaint, walkability: unused
    float             falloff  {0.5f};
    std::uint8_t      entry    {0};    // paint and spray: the palette entry
    erhe::terrain::Brush_shape shape{erhe::terrain::Brush_shape::sphere};
    erhe::terrain::Smudge_patch_anchor patch_anchor{erhe::terrain::Smudge_patch_anchor::sample_grid}; // smudge and material smudge
    glm::u8vec3                        tint_color  {255, 255, 255}; // tint: the target, unorm8 linear factors
};

// The Tint Color of the tool and MCP, linear 0 .. 1 per channel, as the unorm8 tint a dab moves toward.
[[nodiscard]] auto to_tint_bytes(glm::vec3 color) -> glm::u8vec3;

// Why a terrain takes no stroke of an operation that reads the palette (uses_palette()).
enum class Surface_paint_problem : unsigned int
{
    none = 0,
    no_palette,   // the palette is empty
    entry_empty   // the entry holds no material
};

[[nodiscard]] auto get_surface_paint_problem(const Terrain& terrain, Terrain_operation operation, std::uint8_t entry) -> Surface_paint_problem;
// The largest brush radius on the terrain: max_brush_radius, and at most get_max_dab_radius() of its spacing.
[[nodiscard]] auto get_max_brush_radius(const Terrain& terrain) -> float;
// The brush limits, the entry range, a non-empty palette for uses_palette() and, for paint and spray, a palette entry
// that holds a material.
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
// The new sample spacing and region size are valid and the terrain stays within max_terrain_sample_count. The writer
// fills `buffer` (truncated to it) and returns the reason, empty when the terrain resamples; it allocates nothing.
[[nodiscard]] auto write_terrain_resample_refusal(const Terrain& terrain, erhe::terrain::Resample_direction direction, std::span<char> buffer) -> std::string_view;
[[nodiscard]] auto terrain_resample_refusal     (const Terrain& terrain, erhe::terrain::Resample_direction direction) -> std::optional<std::string>;
// Texture coordinates (doc/editor/terrain.md "Texture coordinates"): each method's tolerance and iteration limit, the
// isotropic map's weight and curvature; a computed result applies only while the terrain has the regions it was
// computed for; a clear needs coordinates.
static constexpr double      min_texture_map_tolerance      = 0.001;
static constexpr double      max_texture_map_tolerance      = 10.0;
static constexpr double      min_isotropic_map_tolerance    = 1.0e-12;
static constexpr double      max_isotropic_map_tolerance    = 0.01;
static constexpr int         max_texture_map_iterations     = 1000;
static constexpr double      max_isotropy_weight            = 2.0;
static constexpr double      max_curvature_smoothing_radius = 100.0;
static constexpr double      min_curvature_turning_radius   = 0.1;
static constexpr double      max_curvature_turning_radius   = 10000.0;
[[nodiscard]] auto texture_map_parameters_refusal         (erhe::terrain::Texture_map_method method, double tolerance, int max_iterations_per_level) -> std::optional<std::string>;
[[nodiscard]] auto isotropic_map_parameters_refusal       (double isotropy_weight, const erhe::terrain::Curvature_parameters& curvature) -> std::optional<std::string>;
[[nodiscard]] auto terrain_texture_coordinates_apply_refusal(const Terrain& terrain, std::span<const glm::ivec2> regions) -> std::optional<std::string>;
[[nodiscard]] auto terrain_texture_coordinates_clear_refusal(const Terrain& terrain) -> std::optional<std::string>;
// A generate solves over the bounding rectangle of the regions at about 20 doubles per cell for the transport map
// (doc/erhe/terrain.md "Area transport") and 70 for the isotropic map ("Isotropic map"); a solve estimated above
// max_texture_map_solve_bytes is refused.
static constexpr std::size_t transport_map_solve_bytes_per_cell = 20 * sizeof(double);
static constexpr std::size_t isotropic_map_solve_bytes_per_cell = 70 * sizeof(double);
static constexpr std::size_t max_texture_map_solve_bytes        = std::size_t{2} << 30;
[[nodiscard]] auto get_texture_map_solve_bytes_per_cell(erhe::terrain::Texture_map_method method) -> std::size_t;
[[nodiscard]] auto get_texture_map_solve_bytes(const Terrain& terrain, erhe::terrain::Texture_map_method method) -> std::size_t;
// The memory bound of the method and one job per terrain at a time. The writer fills `buffer` (truncated to it) and
// returns the reason, empty when a generate starts; it allocates nothing.
[[nodiscard]] auto write_terrain_texture_coordinates_generate_refusal(const Terrain& terrain, erhe::terrain::Texture_map_method method, std::span<char> buffer) -> std::string_view;
[[nodiscard]] auto terrain_texture_coordinates_generate_refusal      (const Terrain& terrain, erhe::terrain::Texture_map_method method) -> std::optional<std::string>;
[[nodiscard]] auto snow_height_refusal          (float snow_height) -> std::optional<std::string>;
[[nodiscard]] auto checker_cells_refusal        (int checker_cells, int region_size) -> std::optional<std::string>;
[[nodiscard]] auto collision_level_refusal      (int collision_level) -> std::optional<std::string>;
[[nodiscard]] auto blend_width_refusal          (float blend_width) -> std::optional<std::string>;
[[nodiscard]] auto height_influence_refusal     (float height_influence) -> std::optional<std::string>;

// The wetness settings of a terrain (doc/editor/terrain.md "Color layer"): Wet Roughness and Wet Darkening, each 0 .. 1.
class Terrain_wetness
{
public:
    float roughness{default_wet_roughness};
    float darkening{default_wet_darkening};

    [[nodiscard]] auto operator==(const Terrain_wetness& other) const -> bool = default;
};

[[nodiscard]] auto wetness_refusal(const Terrain_wetness& wetness) -> std::optional<std::string>;

// The macro variation of a terrain (doc/editor/terrain.md "Macro variation"): off by default; two linear colors
// 0 .. 1, two noise scales in metres, a strength 0 .. 1.
static constexpr float min_macro_scale = 0.1f;
static constexpr float max_macro_scale = 10000.0f;
class Terrain_macro_variation
{
public:
    erhe::primitive::Macro_variation_mode mode{erhe::primitive::Macro_variation_mode::off};
    glm::vec3 color_0 {0.80f, 0.75f, 0.65f};
    glm::vec3 color_1 {0.75f, 0.85f, 0.75f};
    float     scale_0 {20.0f};
    float     scale_1 {120.0f};
    float     strength{1.0f};

    [[nodiscard]] auto operator==(const Terrain_macro_variation& other) const -> bool = default;
};

[[nodiscard]] auto macro_variation_refusal(const Terrain_macro_variation& macro_variation) -> std::optional<std::string>;

// The height map the palette materials meet by (doc/editor/terrain.md "Surface materials"): a texture of the scene's
// library, the channel read as the height, and its own UV transform over the terrain's texture source.
class Terrain_height_map
{
public:
    std::shared_ptr<erhe::graphics::Texture> texture {};
    erhe::primitive::Texture_channel         channel {erhe::primitive::Texture_channel::r};
    float                                    rotation{0.0f}; // radians
    glm::vec2                                scale   {default_height_map_scale, default_height_map_scale};
    glm::vec2                                offset  {0.0f, 0.0f};

    [[nodiscard]] auto operator==(const Terrain_height_map& other) const -> bool = default;
};

[[nodiscard]] auto height_map_refusal(const Terrain_height_map& height_map) -> std::optional<std::string>;
// "r", "g", "b", "a": the height channel as MCP and the terrain container spell it.
[[nodiscard]] auto get_height_channel_identifier(erhe::primitive::Texture_channel channel) -> const char*;
[[nodiscard]] auto parse_height_channel(std::string_view identifier) -> std::optional<erhe::primitive::Texture_channel>;

// Whether the palette materials meet by their heights or by the linear cross-fade.
enum class Terrain_height_blend : unsigned int
{
    off = 0,
    on
};

// A new terrain has it on; a stored terrain without the field opens with it off.
static constexpr Terrain_height_blend default_height_blend = Terrain_height_blend::on;

// The texture coordinate source of the palette materials (the terrain material's base color texgen mode); a new
// terrain and a stored terrain without the field have World XZ.
static constexpr erhe::primitive::Texgen_mode default_texture_source = erhe::primitive::Texgen_mode::world_xz;

// What a chunk rebuild follows: the heights (collision follows), the look, the surface map, the painted walkability
// or the color layer (the chunks holding the changed samples; no collision).
enum class Terrain_chunk_change : unsigned int
{
    heights = 0,
    look,
    surface,
    walkability,
    color
};

// The surface look of a terrain, set together by Terrain_surface_operation.
class Terrain_surface
{
public:
    float snow_height    {default_snow_height};
    int   checker_cells  {default_checker_cells};
    int   collision_level{default_collision_level};
    Terrain_height_blend height_blend    {default_height_blend};
    float                blend_width     {default_blend_width};
    float                height_influence{default_height_influence};
    erhe::primitive::Texgen_mode texture_source{default_texture_source};
    Terrain_height_map           height_map{};
    Terrain_wetness              wetness{};
    Terrain_macro_variation      macro_variation{};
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
    std::optional<Terrain_height_blend> height_blend;
    std::optional<float>                blend_width;
    std::optional<float>                height_influence;
    std::optional<erhe::primitive::Texgen_mode> texture_source;
    std::optional<Terrain_height_map>           height_map;
    std::optional<float>                        wet_roughness;
    std::optional<float>                        wet_darkening;
    std::optional<Terrain_macro_variation>      macro_variation;

    [[nodiscard]] auto is_empty() const -> bool;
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

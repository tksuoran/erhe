#pragma once

#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <vector>

namespace erhe::terrain {

static constexpr int stroke_tile_size = 32;

// The sample layers a stroke record holds: the heights, the surface map, the walkability layer or the color layer.
class Height_layer
{
public:
    using Sample = float;
    static void read (const Terrain_data& terrain, const Sample_rectangle& rectangle, std::span<Sample> out);
    static void write(Terrain_data& terrain, const Sample_rectangle& rectangle, std::span<const Sample> source);
};

class Surface_layer
{
public:
    using Sample = Surface_sample;
    static void read (const Terrain_data& terrain, const Sample_rectangle& rectangle, std::span<Sample> out);
    static void write(Terrain_data& terrain, const Sample_rectangle& rectangle, std::span<const Sample> source);
};

class Walkability_layer
{
public:
    using Sample = Walkability;
    static void read (const Terrain_data& terrain, const Sample_rectangle& rectangle, std::span<Sample> out);
    static void write(Terrain_data& terrain, const Sample_rectangle& rectangle, std::span<const Sample> source);
};

class Color_layer
{
public:
    using Sample = Color_sample;
    static void read (const Terrain_data& terrain, const Sample_rectangle& rectangle, std::span<Sample> out);
    static void write(Terrain_data& terrain, const Sample_rectangle& rectangle, std::span<const Sample> source);
};

// One layer's samples before and after one stroke, per tile of 32 x 32 samples: the undo payload of a stroke.
template <typename Layer>
class Tile_record
{
public:
    using Sample = typename Layer::Sample;

    // Copies the current samples of each allocated tile of `rectangle` the record does not hold yet.
    void capture_before(const Terrain_data& terrain, const Sample_rectangle& rectangle);
    // Copies the samples after the stroke and drops the tiles whose bits did not change.
    void finish(const Terrain_data& terrain);

    // Writes one side back; `out_rectangles` is cleared and receives one rectangle per tile.
    void apply_before(Terrain_data& terrain, std::vector<Sample_rectangle>& out_rectangles) const;
    void apply_after (Terrain_data& terrain, std::vector<Sample_rectangle>& out_rectangles) const;

    void clear();

    [[nodiscard]] auto is_finished   () const -> bool;
    // True when no tile is held; after finish(), when the stroke changed no sample.
    [[nodiscard]] auto is_empty      () const -> bool;
    [[nodiscard]] auto get_tile_count() const -> std::size_t;
    [[nodiscard]] auto get_byte_size () const -> std::size_t;
    [[nodiscard]] auto get_bounds    () const -> Sample_rectangle;
    // After finish(): the sample's value before the stroke when the record holds its tile, else null.
    [[nodiscard]] auto find_before   (glm::ivec2 sample) const -> const Sample*;

private:
    static constexpr std::size_t tile_sample_count = static_cast<std::size_t>(stroke_tile_size) * static_cast<std::size_t>(stroke_tile_size);

    class Tile
    {
    public:
        glm::ivec2                            coordinate{0, 0};
        std::array<Sample, tile_sample_count> before{};
        std::array<Sample, tile_sample_count> after{};
    };

    [[nodiscard]] static auto get_tile_rectangle(glm::ivec2 tile) -> Sample_rectangle;
    enum class Side : unsigned int { before = 0, after };
    void apply(Terrain_data& terrain, Side side, std::vector<Sample_rectangle>& out_rectangles) const;

    std::vector<std::unique_ptr<Tile>>                        m_tiles;
    std::map<glm::ivec2, std::size_t, Region_coordinate_less> m_tile_index;
    bool                                                      m_finished{false};
};

extern template class Tile_record<Height_layer>;
extern template class Tile_record<Surface_layer>;
extern template class Tile_record<Walkability_layer>;
extern template class Tile_record<Color_layer>;

// One stroke edits one layer.
using Stroke_record             = Tile_record<Height_layer>;
using Surface_stroke_record     = Tile_record<Surface_layer>;
using Walkability_stroke_record = Tile_record<Walkability_layer>;
using Color_stroke_record       = Tile_record<Color_layer>;

// The height at local (x, z) before a finished stroke, read as Terrain_data::get_height() reads it: a sample of a held
// tile reads its before value, any other its present one; empty outside every quad.
[[nodiscard]] auto get_before_height(const Stroke_record& record, const Terrain_data& terrain, glm::vec2 position) -> std::optional<float>;

enum class Brush_operation : unsigned int
{
    raise = 0,
    lower,
    smooth,
    flatten,
    smudge
};

// What a sample's brush weight is a function of: its 3D distance from the dab centre or its horizontal distance.
enum class Brush_shape : unsigned int
{
    sphere = 0,
    circle
};

// Where a smudge lays its carried patch at a dab: on the sample nearest the centre, or on the centre itself.
enum class Smudge_patch_anchor : unsigned int
{
    sample_grid = 0,
    brush_center
};

// One application of a brush at a local position (doc/plans/terrain_design.md D4).
class Brush_dab
{
public:
    Brush_operation     operation       {Brush_operation::raise};
    glm::vec2           center          {0.0f, 0.0f}; // local (x, z) in metres
    float               radius          {1.0f};       // metres
    float               strength        {1.0f};       // raise and lower: metres per second; smudge: the pickup rate per second
    float               falloff         {0.5f};       // share of the radius over which the weight falls to 0
    float               time_step       {1.0f / 60.0f};
    float               reference_height{0.0f};       // flatten: the height under the stroke's first dab
    Brush_shape         shape           {Brush_shape::sphere};
    float               center_height   {0.0f};       // sphere: the local height of the centre
    Smudge_patch_anchor patch_anchor    {Smudge_patch_anchor::sample_grid}; // smudge
};

// The share per second of a smudge's push toward its carried value, of the heights and of the surface map.
static constexpr float smudge_push_rate = 10.0f;

// 1 - exp(-rate * time_step): the share a smudge's carried cell moves toward the terrain under it.
[[nodiscard]] auto get_smudge_pickup_share(float rate, float time_step) -> float;
[[nodiscard]] auto is_valid_smudge_patch_anchor(Smudge_patch_anchor anchor) -> bool;

// The values a smudge carries from dab to dab (doc/erhe/terrain.md "Smudge"): 2 * reach + 1 cells per side, row
// major, each with a valid flag; caller-owned state of a stroke, kept with its capacity.
template <typename Value>
class Smudge_patch
{
public:
    // Empty: the next smudge dab picks the patch up and changes nothing.
    void clear()
    {
        reach = 0;
        values.clear();
        valid.clear();
    }

    int                       reach{0}; // 0 while empty
    std::vector<Value>        values;
    std::vector<std::uint8_t> valid;
};

using Height_smudge_patch = Smudge_patch<float>;

// Where a smudge dab lays its patch: cell (di, dj) stands for local position (base + fraction + (di, dj)) * spacing.
class Smudge_patch_frame
{
public:
    int              reach   {0};
    glm::ivec2       base    {0, 0};
    glm::vec2        fraction{0.0f, 0.0f}; // in [0, 1); 0 for sample_grid
    Sample_rectangle samples {};           // base - reach .. base + reach + 1, the samples the cells and the push read
};

// The frame of a dab: reach ceil(radius / spacing); base the sample nearest the centre for sample_grid, the one below
// it for brush_center. A centre far beyond the allocated samples is clamped to a frame that reads none of them.
[[nodiscard]] auto get_smudge_patch_frame(const Terrain_data& terrain, glm::vec2 center, float radius, Smudge_patch_anchor anchor) -> Smudge_patch_frame;

// One axis of a bilinear read: one tap at fraction 0, else two.
class Smudge_taps
{
public:
    std::array<int, 2>   index {0, 0};
    std::array<float, 2> weight{1.0f, 0.0f};
    int                  count {1};
};

// The terrain samples (x or z) a cell at offset `cell` reads in a pickup.
[[nodiscard]] auto get_pickup_taps(int base, float fraction, int cell) -> Smudge_taps;
// The cell offsets (x or z) the push of terrain sample `sample` reads.
[[nodiscard]] auto get_push_taps(int base, float fraction, int sample) -> Smudge_taps;

// A dab's radius is at most this many sample spacings, which bounds the scratch of apply_dab().
static constexpr int max_dab_radius_samples = 256;
[[nodiscard]] auto get_max_dab_radius(float sample_spacing) -> float;

// 1 inside radius * (1 - falloff), 0 at and beyond the radius, smoothstep between.
[[nodiscard]] auto get_brush_weight(float distance, float radius, float falloff) -> float;

// get_brush_weight() of the sample at local (x, z) `position` and `height`: by the 3D distance from (center.x,
// center_height, center.y) for a sphere, by the horizontal distance from `center` for a circle.
[[nodiscard]] auto get_shape_weight(
    Brush_shape shape,
    glm::vec2   center,
    float       center_height,
    glm::vec2   position,
    float       height,
    float       radius,
    float       falloff
) -> float;
[[nodiscard]] auto is_valid_brush_shape(Brush_shape shape) -> bool;

// The allocated samples a dab of this centre and radius can reach, clamped in float before the conversion to int;
// the shared geometry of the height and surface dabs.
[[nodiscard]] auto get_dab_sample_rectangle(const Terrain_data& terrain, glm::vec2 center, float radius) -> Sample_rectangle;
// The fields every dab has are finite and the radius is in (0, get_max_dab_radius()].
[[nodiscard]] auto is_valid_dab_shape(const Terrain_data& terrain, glm::vec2 center, float radius, float strength, float falloff, float time_step) -> bool;

// Caller-owned buffers of apply_dab(), reused from dab to dab.
class Dab_scratch
{
public:
    std::vector<float>        heights;
    std::vector<std::uint8_t> valid;
    std::vector<float>        results;
};

// Every field finite, the shape and the patch anchor values of their enums and the radius in
// (0, get_max_dab_radius()]: the precondition of apply_dab() and apply_smudge_dab().
[[nodiscard]] auto is_valid_brush_dab(const Terrain_data& terrain, const Brush_dab& dab) -> bool;

// Applies one valid dab, not a smudge, to the allocated samples and returns the rectangle of samples it changed; a
// non-positive strength * time_step changes nothing.
// With a record, the tiles the dab changes are captured before they are written.
auto apply_dab(Terrain_data& terrain, const Brush_dab& dab, Dab_scratch& scratch, Stroke_record* record) -> Sample_rectangle;

// Applies one valid smudge dab with its stroke's patch: the pickup into the patch, then the push into the terrain
// (doc/erhe/terrain.md "Smudge"). An empty patch, or one of another reach, is picked up and nothing changes.
auto apply_smudge_dab(Terrain_data& terrain, const Brush_dab& dab, Height_smudge_patch& patch, Dab_scratch& scratch, Stroke_record* record) -> Sample_rectangle;

}

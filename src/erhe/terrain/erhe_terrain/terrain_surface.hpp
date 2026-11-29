#pragma once

#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <optional>
#include <vector>

namespace erhe::terrain {

// The surface map and the rule (doc/erhe/terrain.md "Surface map").
using Surface_weights      = std::array<float, surface_entry_count>;
using Surface_weight_bytes  = std::array<std::uint8_t, surface_entry_count>;

// The two mix factors of the ramp, both in [0, 1]: slope (flat to steep) and snow.
class Ramp_factors
{
public:
    float slope{0.0f};
    float snow {0.0f};
};

// Slope by smoothstep between 25 and 45 degrees, snow by smoothstep over the 10 m below `snow_height`.
[[nodiscard]] auto get_ramp_factors(glm::vec3 normal, float height, float snow_height) -> Ramp_factors;

// The palette entries of the rule; an entry that is not set counts as entry 0.
class Surface_rule
{
public:
    std::optional<std::uint8_t> flat_entry {};
    std::optional<std::uint8_t> steep_entry{};
    std::optional<std::uint8_t> snow_entry {};
};

// Bit e set: palette entry e holds a material. A painted share naming an unset entry draws by the rule.
using Surface_entry_mask = std::uint8_t;
static constexpr Surface_entry_mask all_surface_entries = 0xffu;

// Every set entry is below surface_entry_count.
[[nodiscard]] auto is_valid_surface_rule(const Surface_rule& rule) -> bool;

// The rule's mix: flat (1 - slope)(1 - snow), steep slope (1 - snow), snow snow.
[[nodiscard]] auto get_rule_weights(const Surface_rule& rule, const Ramp_factors& ramp) -> Surface_weights;

// A painted sample's base and overlay by its blend, an unpainted one the rule's mix at its normal and height; the
// share of a base or overlay not in `set_entries` takes the rule's mix.
[[nodiscard]] auto get_surface_weights(
    Surface_sample      sample,
    const Surface_rule& rule,
    glm::vec3           normal,
    float               height,
    float               snow_height,
    Surface_entry_mask  set_entries
) -> Surface_weights;

// Scaled to bytes summing to exactly 255 by largest remainder (ties to the lower entry); all zero weights give entry 0.
[[nodiscard]] auto quantize_surface_weights(const Surface_weights& weights) -> Surface_weight_bytes;

// At local (x, z), interpolated over the quad's triangle as get_height() is; empty outside every quad.
[[nodiscard]] auto get_surface_weights_at(
    const Terrain_data& terrain,
    const Surface_rule& rule,
    float               snow_height,
    Surface_entry_mask  set_entries,
    glm::vec2           position
) -> std::optional<Surface_weights>;

// The chunks a changed surface sample rectangle dirties: those that hold one of its samples.
[[nodiscard]] auto get_surface_dirty_chunk_rectangle(const Sample_rectangle& changed_samples) -> Sample_rectangle;

enum class Surface_operation : unsigned int
{
    paint = 0,
    spray,
    unpaint,
    smooth,
    smudge
};

// One application of a surface brush; the geometry is that of Brush_dab.
class Surface_dab
{
public:
    Surface_operation  operation     {Surface_operation::paint};
    glm::vec2          center        {0.0f, 0.0f}; // local (x, z) in metres
    float              radius        {1.0f};       // metres
    float              strength      {1.0f};       // spray: full blends per second; smooth: share per second; smudge: the pickup rate per second
    float              falloff       {0.5f};
    float              time_step     {1.0f / 60.0f};
    std::uint8_t       entry         {0};          // palette entry of paint and spray
    Surface_rule       rule          {};           // spray over an unpainted sample starts from the rule
    float              snow_height   {120.0f};
    std::uint32_t      sequence      {0};          // the dab's number in its stroke, seeding the spray and encoding dither
    Surface_entry_mask set_entries   {all_surface_entries}; // smooth and smudge: the entries that hold a material
    Brush_shape        shape         {Brush_shape::sphere};
    float              center_height {0.0f};       // sphere: the local height of the centre
    Smudge_patch_anchor patch_anchor {Smudge_patch_anchor::sample_grid}; // smudge
};

// The weights a material smudge carries from dab to dab.
using Surface_smudge_patch = Smudge_patch<Surface_weights>;

// Caller-owned buffers of apply_surface_dab(), reused from dab to dab.
class Surface_dab_scratch
{
public:
    std::vector<float>           heights;
    std::vector<std::uint8_t>    valid;
    std::vector<Surface_sample>  samples;
    std::vector<Surface_sample>  results;
    std::vector<Surface_weights> weights; // smooth: the weights of the samples before the dab
};

// The dab shape is valid, the entry and the rule name palette entries, the snow height and the centre height are
// finite, and the brush shape and the patch anchor are values of their enums.
[[nodiscard]] auto is_valid_surface_dab(const Terrain_data& terrain, const Surface_dab& dab) -> bool;

// The painted sample an unpainted one starts a spray from: the two largest rule weights as base and overlay.
[[nodiscard]] auto get_spray_start_sample(const Surface_weights& rule_weights) -> Surface_sample;

// A dither in [0, 1) from the sample and the dab's sequence number; the same inputs give the same value.
[[nodiscard]] auto get_spray_dither(glm::ivec2 sample, std::uint32_t sequence) -> double;

// floor(min(units, 510) + dither): whole blend units whose mean over dabs is `units`.
[[nodiscard]] auto get_spray_units(float units, glm::ivec2 sample, std::uint32_t sequence) -> int;

// One spray step of `amount` blend units (rule of doc/erhe/terrain.md "Surface map"); an unpainted sample starts
// as `start`.
[[nodiscard]] auto spray_surface_sample(Surface_sample sample, std::uint8_t entry, int amount, Surface_sample start) -> Surface_sample;

// The two largest weights as a painted sample, blended by floor(units + dither); `previous` keeps its base's role
// (doc/erhe/terrain.md "Surface map").
[[nodiscard]] auto encode_surface_weights(const Surface_weights& weights, Surface_sample previous, double dither) -> Surface_sample;

// Applies one valid surface dab, not a smudge, and returns the rectangle of samples it changed; with a record, the
// tiles the dab changes are captured before they are written.
auto apply_surface_dab(
    Terrain_data&          terrain,
    const Surface_dab&     dab,
    Surface_dab_scratch&   scratch,
    Surface_stroke_record* record
) -> Sample_rectangle;

// Applies one valid material smudge dab with its stroke's patch of weights, as apply_smudge_dab() does the heights
// (doc/erhe/terrain.md "Smudge").
auto apply_surface_smudge_dab(
    Terrain_data&          terrain,
    const Surface_dab&     dab,
    Surface_smudge_patch&  patch,
    Surface_dab_scratch&   scratch,
    Surface_stroke_record* record
) -> Sample_rectangle;

}

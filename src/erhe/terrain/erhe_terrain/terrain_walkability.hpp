#pragma once

#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_brush.hpp"
#include "erhe_terrain/terrain_data.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <cstdint>
#include <vector>

namespace erhe::terrain {

// Writes `value` to every sample the brush shape covers (doc/erhe/terrain.md "Walkability layer").
class Walkability_dab
{
public:
    glm::vec2   center       {0.0f, 0.0f}; // local (x, z) in metres
    float       radius       {1.0f};       // metres
    Brush_shape shape        {Brush_shape::sphere};
    float       center_height{0.0f};       // sphere: the local height of the centre
    Walkability value        {Walkability::walkable};
};

// Caller-owned buffers of apply_walkability_dab(), reused from dab to dab.
class Walkability_dab_scratch
{
public:
    std::vector<float>        heights;
    std::vector<std::uint8_t> valid;
    std::vector<Walkability>  samples;
};

// Every field finite, the shape and the value of their enums, the radius in [0, get_max_dab_radius()].
[[nodiscard]] auto is_valid_walkability_dab(const Terrain_data& terrain, const Walkability_dab& dab) -> bool;

// Applies one valid dab and returns the rectangle of samples whose value changed; with a record, the tiles are
// captured before they are written.
auto apply_walkability_dab(
    Terrain_data&              terrain,
    const Walkability_dab&     dab,
    Walkability_dab_scratch&   scratch,
    Walkability_stroke_record* record
) -> Sample_rectangle;

// The smoothing radius is at most this many sample spacings, which bounds the kernel.
static constexpr int max_walkability_smoothing_samples = 64;

// The numbers the walkability score is a function of besides the terrain (doc/erhe/terrain.md "Navigation triangles").
class Walkability_parameters
{
public:
    float slope_limit     {0.785398163f}; // radians, in (0, pi / 2)
    float smoothing_radius{0.0f};         // metres; under one sample spacing the heights are not smoothed
};

[[nodiscard]] auto is_valid_walkability_parameters(const Terrain_data& terrain, const Walkability_parameters& parameters) -> bool;

// The score g of one sample: +1 painted walkable, -1 painted blocked, else (tan(limit) - slope) / tan(limit) in [-1, 1].
[[nodiscard]] auto get_walkability_score(Walkability value, float slope, float slope_limit) -> float;

// Per sample of a rectangle, row major: the slope (|gradient| of the smoothed heights) and the score.
class Walkability_field
{
public:
    // nullptr outside the rectangle or at an unallocated sample.
    [[nodiscard]] auto find_score(glm::ivec2 sample) const -> const float*;
    [[nodiscard]] auto find_slope(glm::ivec2 sample) const -> const float*;

    Sample_rectangle          samples; // get_allocated_bounds()
    std::vector<float>        slopes;  // 0 at an unallocated sample
    std::vector<float>        scores;  // 0 at an unallocated sample
    std::vector<std::uint8_t> valid;   // 1 where the sample is allocated
};

// Caller-owned buffers of compute_walkability_field() and make_navigation_triangles().
class Walkability_scratch
{
public:
    std::vector<float>         heights;
    std::vector<Walkability>   walkability;
    std::vector<double>        kernel;
    std::vector<double>        row_sums;
    std::vector<double>        row_weights;
    std::vector<double>        smoothed;
    Walkability_field          field;
    std::vector<std::uint32_t> node_vertices;  // two rows of grid point vertices
    std::vector<std::uint32_t> edge_vertices;  // two rows of x edges, a row of z edges and of diagonals
};

// How many samples beyond a sample its smoothed height reads: 0 without smoothing, else ceil(3 radius / spacing).
[[nodiscard]] auto get_walkability_reach(const Terrain_data& terrain, const Walkability_parameters& parameters) -> int;

// Fills `out` over the allocated bounds; empty without regions. The parameters are valid (ERHE_VERIFY).
void compute_walkability_field(
    const Terrain_data&           terrain,
    const Walkability_parameters& parameters,
    Walkability_scratch&          scratch,
    Walkability_field&            out
);

// Fills `out` over `samples` grown by the reach and one sample, within the allocated bounds; within `samples` its
// slopes and scores are bit for bit those of the field over the allocated bounds.
void compute_walkability_field(
    const Terrain_data&           terrain,
    const Walkability_parameters& parameters,
    const Sample_rectangle&       samples,
    Walkability_scratch&          scratch,
    Walkability_field&            out
);

// The overlay class of a sample as unorm8 x 4 (doc/erhe/terrain.md "Chunk meshes"): walkable (g > 0), steep, blocked,
// painted; one of the first three is 255.
[[nodiscard]] auto get_walkability_overlay(Walkability value, float score) -> glm::u8vec4;

// The area of a navigation triangle; the values are those of the editor's navigation input.
enum class Walkability_area : std::uint8_t
{
    blocked         = 0,
    steep           = 1,
    forced_walkable = 2,
    walkable        = 3
};

[[nodiscard]] auto c_str(Walkability_area area) -> const char*;

// An indexed triangle list in the terrain's local frame, front faces up, and one area per triangle.
class Navigation_triangles
{
public:
    std::vector<glm::vec3>        positions;
    std::vector<std::uint32_t>    indices; // three per triangle
    std::vector<Walkability_area> areas;   // one per triangle
};

// Clears `out` and writes the level 0 surface triangles, each one the line g = 0 crosses split along it
// (doc/erhe/terrain.md "Navigation triangles"). The parameters are valid (ERHE_VERIFY).
void make_navigation_triangles(
    const Terrain_data&           terrain,
    const Walkability_parameters& parameters,
    Walkability_scratch&          scratch,
    Navigation_triangles&         out
);

}

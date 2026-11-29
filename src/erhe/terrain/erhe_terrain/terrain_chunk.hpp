#pragma once

#include "erhe_terrain/sample_rectangle.hpp"
#include "erhe_terrain/terrain_surface.hpp"
#include "erhe_terrain/terrain_walkability.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <array>
#include <compare>
#include <cstddef>
#include <cstdint>
#include <vector>

namespace erhe::terrain {

// Chunk layout of doc/plans/terrain_design.md D5 (doc/erhe/terrain.md "Chunk meshes").
static constexpr int         chunk_quad_count         = 64;
static constexpr int         chunk_vertex_side        = chunk_quad_count + 1;
static constexpr std::size_t chunk_grid_vertex_count  = static_cast<std::size_t>(chunk_vertex_side) * static_cast<std::size_t>(chunk_vertex_side);
// Four skirt edges of 65 vertices, then one under sample (63, 63) for the notch of a missing corner quad.
static constexpr std::size_t chunk_skirt_vertex_count = (4 * static_cast<std::size_t>(chunk_vertex_side)) + 1;
static constexpr std::size_t chunk_vertex_count       = chunk_grid_vertex_count + chunk_skirt_vertex_count;
static constexpr std::size_t chunk_level_count        = 5;

// The drawn quads of an existing chunk (doc/erhe/terrain.md "Chunk meshes"); equal shapes have equal index lists.
class Chunk_shape
{
public:
    int  x_end         {chunk_quad_count}; // 64 with column 63, else 63
    int  z_end         {chunk_quad_count}; // 64 with row 63, else 63
    bool corner_missing{false};            // quad (63, 63) is missing; only with both ends at 64
    bool split_low_z   {false};            // the b = 0 border ends with a vertex at 63; only with x_end 64
    bool split_low_x   {false};            // the a = 0 border ends with a vertex at 63; only with z_end 64

    auto operator<=>(const Chunk_shape&) const = default;
};

// Whether a shape is one build_chunk_mesh() can report.
[[nodiscard]] auto is_valid_chunk_shape(const Chunk_shape& shape) -> bool;

// Whether build_chunk_mesh() writes the per vertex weights of the palette entries.
enum class Chunk_surface_weights : unsigned int
{
    none = 0, // the vertex color carries the ramp times the sample's tint
    emit      // two unorm8 x 4 weights per vertex, the vertex color is the sample's tint, its alpha the wetness
};

// Whether build_chunk_mesh() writes the per vertex walkability overlay class.
enum class Chunk_walkability : unsigned int
{
    none = 0,
    emit      // one unorm8 x 4 per vertex, get_walkability_overlay() of the sample
};

class Chunk_build_settings
{
public:
    float                 snow_height    {120.0f}; // metres; snow is blended in over the 10 m below it
    Chunk_surface_weights surface_weights{Chunk_surface_weights::none};
    Surface_rule          surface_rule   {};       // must pass is_valid_surface_rule()
    Surface_entry_mask    set_entries    {all_surface_entries}; // the palette entries that hold a material
    Chunk_walkability      walkability           {Chunk_walkability::none};
    Walkability_parameters walkability_parameters{}; // with emit: must pass is_valid_walkability_parameters()
};

// One level of detail: `indices` holds surface_index_count surface indices, then skirt_index_count skirt indices.
class Chunk_level
{
public:
    std::vector<std::uint32_t> indices;
    std::size_t                surface_index_count{0};
    std::size_t                skirt_index_count  {0};
    float                      error              {0.0f}; // metres; 0 for level 0, positive and increasing after it
};

// Caller-owned output and scratch of build_chunk_mesh(), cleared and refilled by each build.
class Chunk_mesh_buffers
{
public:
    glm::ivec2                                  chunk {0, 0};
    glm::vec3                                   origin{0.0f}; // local position of the chunk's first sample; positions are relative to it
    std::vector<glm::vec3>                      positions;
    std::vector<glm::vec3>                      normals;
    std::vector<glm::vec4>                      colors;
    // Region UV, (0, 0) .. (1, 1) over the chunk's region along local x and z, plus the sample's texture displacement.
    std::vector<glm::vec2>                      texcoords;
    // With Chunk_surface_weights::emit: the weights of entries 0 .. 3 and 4 .. 7, the 8 bytes summing to 255.
    std::vector<glm::u8vec4>                    surface_weights_low;
    std::vector<glm::u8vec4>                    surface_weights_high;
    // With Chunk_walkability::emit: the overlay class of the vertex's sample, zero at a placeholder vertex.
    std::vector<glm::u8vec4>                    walkability;
    std::array<Chunk_level, chunk_level_count> levels;
    Chunk_shape                                 shape;
    float                                       skirt_depth{0.0f};
    // Of the vertices the surface triangles use; placeholder and skirt vertices are left out.
    float                                       surface_min_height{0.0f};
    float                                       surface_max_height{0.0f};

    // Scratch
    std::vector<float>          heights;
    std::vector<std::uint8_t>   valid;
    std::vector<Surface_sample> surface_samples;
    std::vector<Color_sample>   color_samples;
    std::vector<glm::vec2>      texture_displacements;
    std::vector<std::uint32_t>  skirt_indices;
    Walkability_scratch         walkability_scratch;
};

// Chunk_edge::third_b of an edge with one surface triangle.
static constexpr std::uint32_t chunk_edge_no_vertex = 0xffffffffu;

// One edge of a level's surface triangles, as chunk vertex indices; read by shaders as one uvec4.
// Triangle A winds a -> b -> third_a, triangle B winds b -> a -> third_b.
class Chunk_edge
{
public:
    std::uint32_t a      {0};
    std::uint32_t b      {0};
    std::uint32_t third_a{0};
    std::uint32_t third_b{chunk_edge_no_vertex};
};
static_assert(sizeof(Chunk_edge) == 16);

class Chunk_edge_range
{
public:
    std::size_t first{0};
    std::size_t count{0};
};

// The unique surface triangle edges of each level of a chunk shape, all levels in one list.
class Chunk_edge_list
{
public:
    Chunk_shape                                     shape;
    std::vector<Chunk_edge>                         edges;
    std::array<Chunk_edge_range, chunk_level_count> levels;
};

// The chunk that holds a quad.
[[nodiscard]] auto get_chunk_of_quad          (glm::ivec2 quad) -> glm::ivec2;
// The quads of a chunk and its 65 x 65 samples.
[[nodiscard]] auto get_chunk_quad_rectangle   (glm::ivec2 chunk) -> Sample_rectangle;
[[nodiscard]] auto get_chunk_sample_rectangle (glm::ivec2 chunk) -> Sample_rectangle;
// The chunks over the quads of a region.
[[nodiscard]] auto get_region_chunk_rectangle (const Terrain_data& terrain, glm::ivec2 region) -> Sample_rectangle;
// A chunk exists while at least one of its quads exists.
[[nodiscard]] auto chunk_has_quads            (const Terrain_data& terrain, glm::ivec2 chunk) -> bool;
// The chunks a changed sample rectangle dirties: those that hold one of its samples or one of their neighbours.
[[nodiscard]] auto get_dirty_chunk_rectangle  (const Sample_rectangle& changed_samples) -> Sample_rectangle;

// The fixed color ramp: grass to rock by slope, then snow by height, mixed by get_ramp_factors().
[[nodiscard]] auto get_terrain_color(glm::vec3 normal, float height, float snow_height) -> glm::vec4;

// Fills `out` with the chunk's vertices and level index lists; false (and empty buffers) when the chunk has no quad.
auto build_chunk_mesh(const Terrain_data& terrain, glm::ivec2 chunk, const Chunk_build_settings& settings, Chunk_mesh_buffers& out) -> bool;

// Clears `out` and fills it with the edges of the surface triangles build_chunk_mesh() writes for `shape`; allocates.
void make_chunk_edge_list(const Chunk_shape& shape, Chunk_edge_list& out);

}

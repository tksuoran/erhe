#pragma once

#include "erhe_terrain/sample_rectangle.hpp"

#include "erhe_hash/content_hash.hpp"

#include <glm/glm.hpp>
#include <glm/gtc/type_precision.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
#include <string_view>
#include <type_traits>
#include <vector>

namespace erhe::terrain {

// Sample spacing and region size limits (doc/plans/terrain_design.md D2).
static constexpr float min_sample_spacing     = 0.25f;
static constexpr float max_sample_spacing     = 16.0f;
static constexpr float default_sample_spacing = 1.0f;
static constexpr int   default_region_size    = 256;

// 64, 128, 256, 512 or 1024.
[[nodiscard]] auto is_valid_region_size   (int region_size) -> bool;
[[nodiscard]] auto is_valid_sample_spacing(float sample_spacing) -> bool;

// Palette entries a surface sample names (doc/erhe/terrain.md "Surface map").
static constexpr int          surface_entry_count  = 8;
static constexpr std::uint8_t surface_flag_painted = 0x01u;
static constexpr std::uint8_t surface_flags_known  = surface_flag_painted;

// One sample of the surface map: all zero is unpainted, which the rule covers.
class Surface_sample
{
public:
    [[nodiscard]] auto is_painted() const -> bool
    {
        return (flags & surface_flag_painted) != 0;
    }
    auto operator==(const Surface_sample& other) const -> bool = default;

    std::uint8_t base   {0}; // palette entry 0 .. 7
    std::uint8_t overlay{0}; // palette entry 0 .. 7
    std::uint8_t blend  {0}; // 0 .. 255 from base to overlay
    std::uint8_t flags  {0}; // surface_flag_painted
};
static_assert(sizeof(Surface_sample) == 4);
static_assert(std::is_trivially_copyable_v<Surface_sample>);

// The only samples a surface map holds: unpainted all zero; painted with entries below 8, a blend below 255, and
// the overlay equal to the base exactly when the blend is 0.
[[nodiscard]] auto is_canonical_surface_sample(Surface_sample sample) -> bool;

// The walkability layer: a sample's painted navigation state (doc/erhe/terrain.md "Walkability layer").
enum class Walkability : std::uint8_t
{
    automatic = 0, // the slope decides
    walkable  = 1,
    blocked   = 2
};

[[nodiscard]] auto is_valid_walkability(Walkability value) -> bool;
[[nodiscard]] auto c_str(Walkability value) -> const char*;

// One sample of the color layer (doc/erhe/terrain.md "Color layer"); the default is neutral: white, dry.
class Color_sample
{
public:
    [[nodiscard]] auto is_neutral() const -> bool
    {
        return *this == Color_sample{};
    }
    auto operator==(const Color_sample& other) const -> bool = default;

    glm::u8vec3  tint   {255, 255, 255}; // unorm8 factors of the base color
    std::uint8_t wetness{0};             // unorm8
};
static_assert(sizeof(Color_sample) == 4);
static_assert(std::is_trivially_copyable_v<Color_sample>);

// Whether a region holds texture displacements (doc/erhe/terrain.md "Texture displacements").
enum class Region_displacements : unsigned int
{
    absent = 0,
    present
};

// The heights, surface map, walkability layer and color layer of one region: region size squared samples each, row
// major with j as the row; with Region_displacements::present also as many texture displacements.
class Region
{
public:
    explicit Region(int region_size, Region_displacements displacements = Region_displacements::absent);

    [[nodiscard]] auto get_size   () const -> int;
    [[nodiscard]] auto get_heights() -> std::span<float>;
    [[nodiscard]] auto get_heights() const -> std::span<const float>;
    // (i, j) relative to the region's first sample.
    [[nodiscard]] auto get_height (int i, int j) const -> float;
    void set_height(int i, int j, float height);

    [[nodiscard]] auto get_surface         () const -> std::span<const Surface_sample>;
    [[nodiscard]] auto get_surface_sample  (int i, int j) const -> Surface_sample;
    // The sample must be canonical (ERHE_VERIFY).
    void set_surface_sample(int i, int j, Surface_sample sample);
    [[nodiscard]] auto is_surface_unpainted() const -> bool;

    [[nodiscard]] auto get_walkability       () const -> std::span<const Walkability>;
    [[nodiscard]] auto get_walkability_sample(int i, int j) const -> Walkability;
    // The value must be one of Walkability (ERHE_VERIFY).
    void set_walkability_sample(int i, int j, Walkability value);
    [[nodiscard]] auto is_walkability_automatic() const -> bool;

    [[nodiscard]] auto get_color       () const -> std::span<const Color_sample>;
    [[nodiscard]] auto get_color_sample(int i, int j) const -> Color_sample;
    void set_color_sample(int i, int j, Color_sample sample);
    [[nodiscard]] auto is_color_neutral() const -> bool;

    // In region units; empty when the region holds none. Presence is fixed at construction, values are writable.
    [[nodiscard]] auto has_texture_displacements() const -> bool;
    [[nodiscard]] auto get_texture_displacements() const -> std::span<const glm::vec2>;
    [[nodiscard]] auto get_texture_displacements() -> std::span<glm::vec2>;
    [[nodiscard]] auto get_texture_displacement (int i, int j) const -> glm::vec2;
    void set_texture_displacement(int i, int j, glm::vec2 displacement);

private:
    // Terrain_data writes rows of canonical samples it has checked, and swaps the displacements of its regions.
    friend class Terrain_data;
    [[nodiscard]] auto get_surface_storage() -> std::span<Surface_sample>;
    [[nodiscard]] auto get_walkability_storage() -> std::span<Walkability>;
    [[nodiscard]] auto get_color_storage() -> std::span<Color_sample>;

    int                         m_size{0};
    std::vector<float>          m_heights;
    std::vector<Surface_sample> m_surface;
    std::vector<Walkability>    m_walkability;
    std::vector<Color_sample>   m_color;
    std::vector<glm::vec2>      m_texture_displacements;
};

// Orders region coordinates row major: by j (y), then by i (x).
class Region_coordinate_less
{
public:
    [[nodiscard]] auto operator()(const glm::ivec2 lhs, const glm::ivec2 rhs) const -> bool
    {
        return (lhs.y != rhs.y) ? (lhs.y < rhs.y) : (lhs.x < rhs.x);
    }
};

using Region_map = std::map<glm::ivec2, std::unique_ptr<Region>, Region_coordinate_less>;

// Whether generated texture coordinates still belong to the heights (doc/erhe/terrain.md "Texture displacements").
enum class Texture_map_freshness : unsigned int
{
    current = 0,
    out_of_date // the heights changed since the coordinates were generated
};

// The method that generated texture coordinates (doc/erhe/terrain.md "Texture displacements").
enum class Texture_map_method : unsigned int
{
    area_transport = 0, // solve_area_transport()
    isotropic           // solve_isotropic_map()
};

// "area_transport", "isotropic".
[[nodiscard]] auto c_str(Texture_map_method method) -> const char*;
[[nodiscard]] auto parse_texture_map_method(std::string_view identifier) -> std::optional<Texture_map_method>;

// log(s1 / s2) of the two stretches over the drawn triangles, as measure_texture_map() reports it.
class Texture_map_anisotropy
{
public:
    double max_log     {0.0};
    double rms_log     {0.0};
    double flat_max_log{0.0}; // the largest flatness * log(s1 / s2)
    double flat_rms_log{0.0}; // the root mean square weighted by the flatness

    auto operator==(const Texture_map_anisotropy& other) const -> bool = default;
};

// The area error and the anisotropy of one map.
class Texture_map_figures
{
public:
    double                 max_abs_log{0.0}; // |log(texture area share / surface area share)|
    double                 rms_log    {0.0};
    Texture_map_anisotropy anisotropy;

    auto operator==(const Texture_map_figures& other) const -> bool = default;
};

// What a terrain with texture displacements records of them.
class Texture_map_record
{
public:
    Texture_map_freshness freshness  {Texture_map_freshness::current};
    Texture_map_method    method     {Texture_map_method::area_transport};
    double                max_abs_log{0.0}; // the area error of measure_texture_map()
    double                rms_log    {0.0};
    // Empty: unknown, the record of a container written before the figures.
    std::optional<Texture_map_anisotropy> anisotropy;
    std::optional<Texture_map_figures>    planar; // the planar map's, by the same metric

    auto operator==(const Texture_map_record& other) const -> bool = default;
};

using Texture_displacement_map = std::map<glm::ivec2, std::vector<glm::vec2>, Region_coordinate_less>;

// The texture displacements of a whole terrain outside it: what Terrain_data::swap_texture_displacements() exchanges.
class Texture_displacements
{
public:
    std::optional<Texture_map_record> record; // empty: no displacements, and `regions` is empty
    // Per region, region size squared values in region units, row major with j as the row.
    Texture_displacement_map          regions;
};

// The normal of a sample from its neighbour heights; a missing neighbour (nullptr) makes the difference one sided.
[[nodiscard]] auto make_sample_normal(
    float        center,
    const float* x_minus,
    const float* x_plus,
    const float* z_minus,
    const float* z_plus,
    float        sample_spacing
) -> glm::vec3;

// The quad under a position and the barycentric weights of its corners 00, 10, 01, 11.
class Quad_location
{
public:
    glm::ivec2 quad{0, 0};
    glm::vec4  weights{0.0f};
};

// A sparse grid of regions on an unbounded sample grid (doc/erhe/terrain.md).
class Terrain_data
{
public:
    Terrain_data(float sample_spacing, int region_size);

    [[nodiscard]] auto get_sample_spacing() const -> float;
    [[nodiscard]] auto get_region_size   () const -> int;

    [[nodiscard]] auto get_region_of_sample       (glm::ivec2 sample) const -> glm::ivec2;
    [[nodiscard]] auto get_region_sample_rectangle(glm::ivec2 region) const -> Sample_rectangle;

    [[nodiscard]] auto get_regions     () const -> const Region_map&;
    [[nodiscard]] auto get_region_count() const -> std::size_t;
    [[nodiscard]] auto get_sample_count() const -> std::size_t;
    [[nodiscard]] auto find_region     (glm::ivec2 region) -> Region*;
    [[nodiscard]] auto find_region     (glm::ivec2 region) const -> const Region*;

    // A new region of zero heights (and zero displacements when the terrain has them); the region must not exist.
    auto add_region   (glm::ivec2 region) -> Region&;
    // Takes a region of this terrain's region size that holds texture displacements exactly when the terrain has
    // them (ERHE_VERIFY); the region must not exist.
    auto insert_region(glm::ivec2 region, std::unique_ptr<Region> heights) -> Region&;
    // Empty when the region does not exist.
    auto remove_region(glm::ivec2 region) -> std::unique_ptr<Region>;

    // nullptr when the sample is not allocated.
    [[nodiscard]] auto find_sample (glm::ivec2 sample) const -> const float*;
    [[nodiscard]] auto find_sample (glm::ivec2 sample) -> float*;
    [[nodiscard]] auto find_surface_sample(glm::ivec2 sample) const -> const Surface_sample*;
    // False when the sample is not allocated; the value must be canonical (ERHE_VERIFY).
    auto set_surface_sample(glm::ivec2 sample, Surface_sample value) -> bool;
    [[nodiscard]] auto find_walkability_sample(glm::ivec2 sample) const -> const Walkability*;
    // False when the sample is not allocated; the value must be one of Walkability (ERHE_VERIFY).
    auto set_walkability_sample(glm::ivec2 sample, Walkability value) -> bool;
    [[nodiscard]] auto find_color_sample(glm::ivec2 sample) const -> const Color_sample*;
    // False when the sample is not allocated.
    auto set_color_sample(glm::ivec2 sample, Color_sample value) -> bool;
    [[nodiscard]] auto is_allocated(glm::ivec2 sample) const -> bool;
    // Quad (i, j) spans samples (i, j) .. (i + 1, j + 1) and exists when all four are allocated.
    [[nodiscard]] auto has_quad    (glm::ivec2 quad) const -> bool;

    // Clears `out_regions` and lists the allocated regions that hold a sample of `samples`, in Region_map order.
    void get_overlapping_regions(const Sample_rectangle& samples, std::vector<glm::ivec2>& out_regions) const;

    // The samples of all allocated regions; empty when there are none.
    [[nodiscard]] auto get_allocated_bounds() const -> Sample_rectangle;

    // Central differences, one sided at the edge of the allocated area; the sample must be allocated.
    [[nodiscard]] auto get_sample_normal(glm::ivec2 sample) const -> glm::vec3;

    // The quad's triangle under local (x, z), as the chunk mesh draws it; empty outside every quad.
    [[nodiscard]] auto locate_quad(glm::vec2 position) const -> std::optional<Quad_location>;
    // At local (x, z) in metres, over the quad's two triangles as the chunk mesh draws them; empty outside every quad.
    [[nodiscard]] auto get_height(glm::vec2 position) const -> std::optional<float>;
    [[nodiscard]] auto get_normal(glm::vec2 position) const -> std::optional<glm::vec3>;

    // False when no region is allocated.
    auto get_height_range(float& out_min, float& out_max) const -> bool;

    // XXH3-128 over every region in Region_map order: its coordinate, then its heights as little endian floats.
    [[nodiscard]] auto hash_heights() const -> erhe::hash::Content_hash;
    // XXH3-128 over every region in Region_map order: its coordinate, then its surface samples as 4 bytes each.
    [[nodiscard]] auto hash_surface() const -> erhe::hash::Content_hash;
    // XXH3-128 over every region in Region_map order: its coordinate, then its walkability as 1 byte per sample.
    [[nodiscard]] auto hash_walkability() const -> erhe::hash::Content_hash;
    // XXH3-128 over every region in Region_map order: its coordinate, then its color samples as 4 bytes each.
    [[nodiscard]] auto hash_color() const -> erhe::hash::Content_hash;

    // Texture displacements: every region holds them exactly when the terrain has a record.
    [[nodiscard]] auto has_texture_displacements() const -> bool;
    [[nodiscard]] auto get_texture_map_record   () const -> const std::optional<Texture_map_record>&;
    // The terrain has texture displacements (ERHE_VERIFY).
    void set_texture_map_freshness(Texture_map_freshness freshness);
    // Exchanges displacements and record with `other`, which holds exactly the terrain's regions with a record and
    // none without one (ERHE_VERIFY); an empty `other` clears them.
    void swap_texture_displacements(Texture_displacements& other);
    // nullptr when the sample is not allocated or the terrain has no displacements.
    [[nodiscard]] auto find_texture_displacement(glm::ivec2 sample) const -> const glm::vec2*;
    // Fills `out` row major over `rectangle`; zero where no region is allocated or the terrain has no displacements.
    void gather_texture_displacements(const Sample_rectangle& rectangle, std::vector<glm::vec2>& out) const;
    // XXH3-128 over every region in Region_map order: its coordinate, then its displacements as little endian float
    // pairs (u, v); over the coordinates alone without displacements.
    [[nodiscard]] auto hash_texture_displacements() const -> erhe::hash::Content_hash;

    // Fills `out_heights` and `out_valid` (row major over `rectangle`) with the heights and allocation of its samples.
    void gather_heights(const Sample_rectangle& rectangle, std::vector<float>& out_heights, std::vector<std::uint8_t>& out_valid) const;
    // Copies the allocated samples of `rectangle` into `out` (row major over `rectangle`); others are left as they are.
    void read_heights  (const Sample_rectangle& rectangle, std::span<float> out) const;
    // Writes the allocated samples of `target` from `source`, laid out row major over `source_rectangle`.
    void write_heights (const Sample_rectangle& target, const Sample_rectangle& source_rectangle, std::span<const float> source);
    // The surface map counterparts of the three above; gather_surface() gives unallocated samples zero.
    void gather_surface(const Sample_rectangle& rectangle, std::vector<Surface_sample>& out_samples) const;
    void read_surface  (const Sample_rectangle& rectangle, std::span<Surface_sample> out) const;
    // The written source samples must be canonical (ERHE_VERIFY).
    void write_surface (const Sample_rectangle& target, const Sample_rectangle& source_rectangle, std::span<const Surface_sample> source);
    // The walkability counterparts; gather_walkability() gives unallocated samples automatic.
    void gather_walkability(const Sample_rectangle& rectangle, std::vector<Walkability>& out_samples) const;
    void read_walkability  (const Sample_rectangle& rectangle, std::span<Walkability> out) const;
    // The written source values must be ones of Walkability (ERHE_VERIFY).
    void write_walkability (const Sample_rectangle& target, const Sample_rectangle& source_rectangle, std::span<const Walkability> source);
    // The color layer counterparts; gather_color() gives unallocated samples the neutral sample.
    void gather_color(const Sample_rectangle& rectangle, std::vector<Color_sample>& out_samples) const;
    void read_color  (const Sample_rectangle& rectangle, std::span<Color_sample> out) const;
    void write_color (const Sample_rectangle& target, const Sample_rectangle& source_rectangle, std::span<const Color_sample> source);

private:
    template <typename Sample, typename Self, typename Get_span>
    static auto find_sample_in(Self& self, glm::ivec2 sample, Get_span get_span) -> Sample*;
    template <typename Sample, typename Get_span>
    void read_samples (const Sample_rectangle& rectangle, std::span<Sample> out, Get_span get_span) const;
    template <typename Sample, typename Get_span>
    void write_samples(const Sample_rectangle& target, const Sample_rectangle& source_rectangle, std::span<const Sample> source, Get_span get_span);

    template <typename Visit>
    void for_each_region_overlap(const Sample_rectangle& rectangle, Visit&& visit) const;

    float                             m_sample_spacing{default_sample_spacing};
    int                               m_region_size   {default_region_size};
    Region_map                        m_regions;
    std::optional<Texture_map_record> m_texture_map;
};

}

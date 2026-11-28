#pragma once

#include "erhe_terrain/sample_rectangle.hpp"

#include "erhe_hash/content_hash.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <span>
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

// The heights of one region: region size squared floats in metres, row major with j as the row.
class Region
{
public:
    explicit Region(int region_size);

    [[nodiscard]] auto get_size   () const -> int;
    [[nodiscard]] auto get_heights() -> std::span<float>;
    [[nodiscard]] auto get_heights() const -> std::span<const float>;
    // (i, j) relative to the region's first sample.
    [[nodiscard]] auto get_height (int i, int j) const -> float;
    void set_height(int i, int j, float height);

private:
    int                m_size{0};
    std::vector<float> m_heights;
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

// The normal of a sample from its neighbour heights; a missing neighbour (nullptr) makes the difference one sided.
[[nodiscard]] auto make_sample_normal(
    float        center,
    const float* x_minus,
    const float* x_plus,
    const float* z_minus,
    const float* z_plus,
    float        sample_spacing
) -> glm::vec3;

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

    // A new region of zero heights; the region must not exist.
    auto add_region   (glm::ivec2 region) -> Region&;
    // Takes a region of this terrain's region size; the region must not exist.
    auto insert_region(glm::ivec2 region, std::unique_ptr<Region> heights) -> Region&;
    // Empty when the region does not exist.
    auto remove_region(glm::ivec2 region) -> std::unique_ptr<Region>;

    // nullptr when the sample is not allocated.
    [[nodiscard]] auto find_sample (glm::ivec2 sample) const -> const float*;
    [[nodiscard]] auto find_sample (glm::ivec2 sample) -> float*;
    [[nodiscard]] auto is_allocated(glm::ivec2 sample) const -> bool;
    // Quad (i, j) spans samples (i, j) .. (i + 1, j + 1) and exists when all four are allocated.
    [[nodiscard]] auto has_quad    (glm::ivec2 quad) const -> bool;

    // Clears `out_regions` and lists the allocated regions that hold a sample of `samples`, in Region_map order.
    void get_overlapping_regions(const Sample_rectangle& samples, std::vector<glm::ivec2>& out_regions) const;

    // The samples of all allocated regions; empty when there are none.
    [[nodiscard]] auto get_allocated_bounds() const -> Sample_rectangle;

    // Central differences, one sided at the edge of the allocated area; the sample must be allocated.
    [[nodiscard]] auto get_sample_normal(glm::ivec2 sample) const -> glm::vec3;

    // At local (x, z) in metres, over the quad's two triangles as the chunk mesh draws them; empty outside every quad.
    [[nodiscard]] auto get_height(glm::vec2 position) const -> std::optional<float>;
    [[nodiscard]] auto get_normal(glm::vec2 position) const -> std::optional<glm::vec3>;

    // False when no region is allocated.
    auto get_height_range(float& out_min, float& out_max) const -> bool;

    // XXH3-128 over every region in Region_map order: its coordinate, then its heights as little endian floats.
    [[nodiscard]] auto hash_heights() const -> erhe::hash::Content_hash;

    // Fills `out_heights` and `out_valid` (row major over `rectangle`) with the heights and allocation of its samples.
    void gather_heights(const Sample_rectangle& rectangle, std::vector<float>& out_heights, std::vector<std::uint8_t>& out_valid) const;
    // Copies the allocated samples of `rectangle` into `out` (row major over `rectangle`); others are left as they are.
    void read_heights  (const Sample_rectangle& rectangle, std::span<float> out) const;
    // Writes the allocated samples of `target` from `source`, laid out row major over `source_rectangle`.
    void write_heights (const Sample_rectangle& target, const Sample_rectangle& source_rectangle, std::span<const float> source);

private:
    template <typename Height, typename Self>
    static auto find_sample_in(Self& self, glm::ivec2 sample) -> Height*;

    template <typename Visit>
    void for_each_region_overlap(const Sample_rectangle& rectangle, Visit&& visit) const;

    float      m_sample_spacing{default_sample_spacing};
    int        m_region_size   {default_region_size};
    Region_map m_regions;
};

}

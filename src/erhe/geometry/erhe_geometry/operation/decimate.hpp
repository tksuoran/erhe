#pragma once

#include <cstddef>
#include <cstdint>
#include <span>
#include <string>

namespace erhe::geometry { class Geometry; }

// A mesh of fewer triangles by meshoptimizer (doc/erhe/geometry.md "Decimate").

namespace erhe::geometry::operation {

enum class Decimate_target : unsigned int {
    ratio = 0, // the share of the triangles to keep
    error      // as few triangles as stay within the distance
};

enum class Decimate_borders : unsigned int {
    free = 0,
    locked // vertices at the boundary of the mesh stay
};

class Decimate_options
{
public:
    Decimate_target  target {Decimate_target::ratio};
    float            ratio  {0.5f};  // over 0, at most 1
    float            error  {0.01f}; // in the units of the mesh, 0 or more
    Decimate_borders borders{Decimate_borders::free};
};

class Decimate_result
{
public:
    std::string refusal;                   // why destination is empty
    std::size_t source_triangle_count{0};
    std::size_t triangle_count       {0};
    std::size_t target_triangle_count{0}; // of Decimate_target::ratio
};

// source has edges and is not changed. The facets are triangulated and collapsed; each result triangle has the
// attributes and tags of a source facet of its group. facet_groups is empty or has a number for each source facet:
// boundaries between different numbers, tags and texture coordinates stay. With corner normals in the source the
// result has them too, smooth and hard where the source's are. A closed source stays closed with the same topology,
// at more triangles than asked when it must. The same binary gives the same bits.
void decimate_by_simplification(
    const Geometry&            source,
    Geometry&                  destination,
    const Decimate_options&    options,
    std::span<const uint32_t>  facet_groups = {},
    Decimate_result*           result       = nullptr
);

} // namespace erhe::geometry::operation

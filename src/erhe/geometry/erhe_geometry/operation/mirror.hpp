#pragma once

#include <geogram/basic/geometry.h>

#include <cstddef>
#include <string>
#include <vector>

#include <geogram/basic/numeric.h>

namespace erhe::geometry { class Geometry; }

// A mesh reflected over a plane (doc/erhe/geometry.md "Mirror").

namespace erhe::geometry::operation {

enum class Mirror_original : unsigned int {
    kept = 0, // both halves, welded at the plane
    removed   // the reflection alone
};

class Mirror_options
{
public:
    GEO::vec3f      point        {0.0f, 0.0f, 0.0f}; // on the plane
    GEO::vec3f      normal       {1.0f, 0.0f, 0.0f}; // of the plane, of any length
    Mirror_original original     {Mirror_original::kept};
    float           weld_distance{0.0001f};          // vertices this near the plane are moved onto it and shared
};

class Mirror_result
{
public:
    std::string               refusal;                        // why destination is empty
    std::vector<GEO::index_t> mirrored_facets;
    std::size_t               removed_plane_facet_count{0};   // facets in the plane, which would be inner walls
    std::size_t               non_manifold_edge_count  {0};
    bool                      halves_overlap           {false}; // the source is on both sides of the plane
};

// source is not changed. Destination facets: those of the source that stay, then their reflections.
void mirror(const Geometry& source, Geometry& destination, const Mirror_options& options, Mirror_result* result = nullptr);

} // namespace erhe::geometry::operation

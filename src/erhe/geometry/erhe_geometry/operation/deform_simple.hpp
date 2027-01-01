#pragma once

#include "erhe_geometry/operation/slice.hpp"

#include <geogram/basic/numeric.h>
#include <glm/glm.hpp>

#include <cstddef>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace erhe::geometry { class Geometry; }

// Bend, twist and taper of a mesh along an axis (doc/erhe/geometry.md "Bend, twist and taper").

namespace erhe::geometry::operation {

enum class Deform_mode : unsigned int {
    bend = 0,
    twist,
    taper
};

inline constexpr int c_max_deform_cuts = 512;

class Deform_options
{
public:
    Deform_mode                              mode     {Deform_mode::bend};
    Mesh_axis                                axis     {Mesh_axis::y};   // the range lies along it
    Mesh_axis                                toward   {Mesh_axis::x};   // bend: a positive angle bends this way; not axis
    glm::dvec3                               center   {0.0};            // a point of the line that stays
    std::optional<std::pair<double, double>> limits;                    // low, high on the axis; absent: the bounds
    int                                      cuts     {0};              // slices of the range, 0 to c_max_deform_cuts
    double                                   angle    {0.0};            // bend, twist: degrees over the range
    glm::dvec2                               end_scale{1.0, 1.0};       // taper: of the two other axes, in the order x, y, z
};

class Deform_result
{
public:
    std::string               refusal;               // why destination is empty
    std::vector<GEO::index_t> source_facets;         // of each destination facet
    std::size_t               folded_vertex_count{0}; // bend: past the center of the arc, so the mesh crosses itself
};

// The options change no mesh: angle 0, or a scale of 1.
[[nodiscard]] auto is_identity(const Deform_options& options) -> bool;

// source has edges and is not changed. Facets are cut at the limits and at `cuts` planes between them, then the
// vertices move and the corner normals turn with the surface. Equal inputs give equal bits on every platform.
void deform_simple(const Geometry& source, Geometry& destination, const Deform_options& options, Deform_result* result = nullptr);

} // namespace erhe::geometry::operation

#pragma once

#include "erhe_geometry/mesh_report.hpp"

#include <geogram/basic/numeric.h>

#include <glm/glm.hpp>

#include <array>
#include <cstdint>
#include <vector>

// doc/erhe/geometry.md "Mesh clearance"

namespace erhe::geometry {

class Geometry;

using Clearance_triangle = std::array<glm::dvec3, 3>;

class Mesh_clearance
{
public:
    double     distance{0.0};
    bool       overlap {false};
    glm::dvec3 point_a {0.0}; // the closest points; with overlap a point the two have in common
    glm::dvec3 point_b {0.0};
};

// Working memory of compute_mesh_clearance(), kept by the caller for its capacity.
class Mesh_clearance_scratch
{
public:
    class Triangle
    {
    public:
        Clearance_triangle points;
        glm::dvec3         min;
        glm::dvec3         max;
        uint32_t           index; // in facet order
    };
    class Node
    {
    public:
        glm::dvec3 min;
        glm::dvec3 max;
        uint32_t   first; // triangle
        uint32_t   count; // of a leaf; 0: an inner node
        uint32_t   left;  // child nodes, of an inner node
        uint32_t   right;
    };
    class Side
    {
    public:
        std::vector<Triangle> triangles;
        std::vector<Node>     nodes; // the root is the first
        std::vector<uint32_t> vertex_parents;
        std::vector<uint32_t> component_roots; // a vertex of each connected part
    };
    class Node_pair
    {
    public:
        uint32_t a;
        uint32_t b;
        double   squared_bound;
    };

    Side                   a;
    Side                   b;
    std::vector<Node_pair> pairs;
    std::vector<uint32_t>  ray_nodes;
    Mesh_report_scratch    report_scratch;
    Mesh_report            report;
};

// The distance of two triangles, 0 when they have a point in common, and the closest point on each.
[[nodiscard]] auto compute_triangle_clearance(
    const Clearance_triangle& a,
    const Clearance_triangle& b,
    glm::dvec3&               out_point_a,
    glm::dvec3&               out_point_b
) -> double;

// False, with a default result, when a mesh has no triangle. Throws Geogram_input_error (doc/erhe/geogram.md "Input check").
[[nodiscard]] auto compute_mesh_clearance(
    const Geometry&         a,
    const Geometry&         b,
    Mesh_clearance_scratch& scratch,
    Mesh_clearance&         out_clearance
) -> bool;

} // namespace erhe::geometry

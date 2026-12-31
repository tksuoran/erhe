#pragma once

#include <geogram/basic/numeric.h>

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <optional>
#include <vector>

// doc/erhe/geometry.md "Mesh report"

namespace erhe::geometry {

class Geometry;

class Mesh_report_component
{
public:
    bool               closed      {false};
    std::size_t        facet_count {0};
    std::size_t        vertex_count{0}; // vertex fans
    std::size_t        edge_count  {0};
    std::optional<int> genus;           // of a closed component
};

class Mesh_report
{
public:
    bool                               closed                       {false};
    std::size_t                        facet_count                  {0};
    std::size_t                        boundary_edge_count          {0};
    std::size_t                        non_manifold_edge_count      {0};
    std::size_t                        inconsistent_edge_count      {0};
    std::size_t                        facet_without_area_count     {0};
    std::optional<int>                 genus;  // sum over the components, of a closed mesh
    std::optional<double>              volume; // signed, of a closed mesh
    double                             area                         {0.0};
    glm::vec3                          bounds_min                   {0.0f}; // of the facets' vertices; zero without facets
    glm::vec3                          bounds_max                   {0.0f};
    std::vector<Mesh_report_component> components; // in the order of their first facet
};

// Working memory of compute_mesh_report(), kept by the caller for its capacity.
class Mesh_report_scratch
{
public:
    class Edge_use
    {
    public:
        GEO::index_t low_vertex;
        GEO::index_t high_vertex;
        uint32_t     corner; // the edge leaves this corner
        uint32_t     next_corner;
        uint32_t     facet;
    };

    std::vector<Edge_use>     edge_uses;
    std::vector<GEO::index_t> corner_vertices;
    std::vector<uint32_t>     corner_facets;
    std::vector<uint32_t>     facet_parents;
    std::vector<uint32_t>     corner_parents;
    std::vector<uint32_t>     facet_components;
    std::vector<std::size_t>  component_last_edges;
};

void compute_mesh_report(const Geometry& geometry, Mesh_report_scratch& scratch, Mesh_report& out_report);

} // namespace erhe::geometry

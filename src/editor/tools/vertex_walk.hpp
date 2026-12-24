#pragma once

#include "erhe_geometry/geometry.hpp"

#include <geogram/mesh/mesh.h>

#include <cstddef>
#include <cstdint>
#include <vector>

namespace editor {

enum class Walk_step : unsigned int
{
    stop    = 0,
    proceed = 1
};

// Visits the vertices of a mesh ring by ring around a seed, then the parts the seed is not connected to.
// Keep the object: its buffers keep their capacity.
class Vertex_walk
{
public:
    // visit(vertex) -> Walk_step. Needs Geometry::has_connectivity(). The cost follows the visited vertices.
    template <typename F>
    void run(const erhe::geometry::Geometry& geometry, const GEO::index_t seed, F&& visit)
    {
        const GEO::Mesh&   mesh         = geometry.get_mesh();
        const GEO::index_t vertex_count = mesh.vertices.nb();
        if (m_marks.size() < vertex_count) {
            m_marks.resize(vertex_count, 0);
        }
        if (seed < vertex_count) {
            push(seed);
        }
        GEO::index_t next_part = 0;
        for (std::size_t i = 0;; ++i) {
            if (i == m_queue.size()) {
                while ((next_part < vertex_count) && (m_marks[next_part] != 0)) {
                    ++next_part;
                }
                if (next_part == vertex_count) {
                    break;
                }
                push(next_part);
            }
            const GEO::index_t vertex = m_queue[i];
            if (visit(vertex) == Walk_step::stop) {
                break;
            }
            for (const GEO::index_t corner : geometry.get_vertex_corners(vertex)) {
                for (const GEO::index_t facet_corner : mesh.facets.corners(geometry.get_corner_facet(corner))) {
                    push(mesh.facet_corners.vertex(facet_corner));
                }
            }
        }
        for (const GEO::index_t vertex : m_queue) {
            m_marks[vertex] = 0;
        }
        m_queue.clear();
    }

private:
    void push(const GEO::index_t vertex)
    {
        if (m_marks[vertex] == 0) {
            m_marks[vertex] = 1;
            m_queue.push_back(vertex);
        }
    }

    std::vector<GEO::index_t> m_queue;
    std::vector<std::uint8_t> m_marks; // by vertex, all zero between runs
};

} // namespace editor

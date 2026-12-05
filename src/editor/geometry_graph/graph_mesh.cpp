#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/geometry_graph_node.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/node.hpp"

#include <algorithm>
#include <iterator>

namespace editor {

Graph_mesh::Graph_mesh()
    : Graph_asset{"Graph Mesh"}
{
}

Graph_mesh::Graph_mesh(const std::string_view name)
    : Graph_asset{name}
{
}

Graph_mesh::~Graph_mesh() noexcept = default;

void Graph_mesh::set_baked_products(const Graph_mesh_baked_products& products)
{
    m_baked_products = products;
    ++m_baked_revision;
}

auto Graph_mesh::get_baked_products() const -> const Graph_mesh_baked_products&
{
    return m_baked_products;
}

auto Graph_mesh::get_baked_revision() const -> uint64_t
{
    return m_baked_revision;
}

void Graph_mesh::request_node_push()
{
    m_node_push_requested = true;
}

auto Graph_mesh::consume_node_push_request() -> bool
{
    const bool requested = m_node_push_requested;
    m_node_push_requested = false;
    return requested;
}

void Graph_mesh::set_sdf_raymarch_source(const std::size_t node_id, const Sdf_raymarch_source& source)
{
    const std::vector<std::size_t>::iterator i = std::find(m_sdf_raymarch_node_ids.begin(), m_sdf_raymarch_node_ids.end(), node_id);
    const std::size_t index = static_cast<std::size_t>(std::distance(m_sdf_raymarch_node_ids.begin(), i));
    if (i == m_sdf_raymarch_node_ids.end()) {
        if (!source.input) {
            return;
        }
        m_sdf_raymarch_node_ids.push_back(node_id);
        m_sdf_raymarch_sources.push_back(source);
    } else if (!source.input) {
        m_sdf_raymarch_node_ids.erase(i);
        m_sdf_raymarch_sources.erase(m_sdf_raymarch_sources.begin() + static_cast<std::ptrdiff_t>(index));
    } else if (
        (m_sdf_raymarch_sources[index].input     == source.input) &&
        (m_sdf_raymarch_sources[index].buffer    == source.buffer) &&
        (m_sdf_raymarch_sources[index].materials == source.materials)
    ) {
        return;
    } else {
        m_sdf_raymarch_sources[index] = source;
    }
    ++m_sdf_raymarch_revision;
}

auto Graph_mesh::get_sdf_raymarch_sources() const -> const std::vector<Sdf_raymarch_source>&
{
    return m_sdf_raymarch_sources;
}

auto Graph_mesh::get_sdf_raymarch_revision() const -> uint64_t
{
    return m_sdf_raymarch_revision;
}

} // namespace editor

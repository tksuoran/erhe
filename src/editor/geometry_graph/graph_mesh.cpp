#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_operations.hpp"
#include "geometry_graph/graph_mesh_bake_item.hpp"
#include "app_message_bus.hpp"

#include "erhe_graph/link.hpp"
#include "erhe_graph/node.hpp"
#include "erhe_primitive/primitive.hpp"

#include <algorithm>
#include <iterator>

namespace editor {

auto make_graph_mesh_bake_geometry(const Graph_mesh_baked_products& products) -> Graph_mesh_bake_geometry
{
    Graph_mesh_bake_geometry bake{.geometry = products.geometry, .ghost_geometry = products.ghost_geometry};
    if (products.primitive && products.primitive->render_shape) {
        bake.normal_style = products.primitive->render_shape->get_normal_style();
    }
    if (products.ghost_primitive && products.ghost_primitive->render_shape) {
        bake.ghost_normal_style = products.ghost_primitive->render_shape->get_normal_style();
    }
    return bake;
}

Graph_mesh::Graph_mesh()
    : Graph_asset{"Graph Mesh"}
{
}

Graph_mesh::Graph_mesh(const std::string_view name)
    : Graph_asset{name}
{
}

Graph_mesh::~Graph_mesh() noexcept = default;

auto Graph_mesh::get_owner_item() const -> const erhe::Item_base&
{
    return *this;
}

auto Graph_mesh::make_parameter_operation(
    const std::shared_ptr<Geometry_graph_node>& node,
    std::string&&                               before_parameters,
    std::string&&                               after_parameters
) -> std::shared_ptr<Operation>
{
    return std::make_shared<Geometry_graph_parameter_operation>(node, std::move(before_parameters), std::move(after_parameters));
}

void Graph_mesh::set_baked_products(
    const Graph_mesh_baked_products& products,
    const std::optional<erhe::asset_store::Key> input_key,
    const Mesh_bake_publication publication
)
{
    m_baked_products   = products;
    m_baked_input_key  = input_key;
    m_bake_publication = publication;
    ++m_baked_revision;
}

auto Graph_mesh::get_baked_input_key() const -> const std::optional<erhe::asset_store::Key>&
{
    return m_baked_input_key;
}

auto Graph_mesh::is_restored_from_bake() const -> bool
{
    return m_bake_publication == Mesh_bake_publication::restored;
}

void Graph_mesh::request_bake_lookup(const std::shared_ptr<const erhe::asset_store::Asset_store>& store)
{
    m_bake_lookup_store = store;
}

auto Graph_mesh::take_bake_lookup() -> std::shared_ptr<const erhe::asset_store::Asset_store>
{
    return std::move(m_bake_lookup_store);
}

auto Graph_mesh::get_baked_products() const -> const Graph_mesh_baked_products&
{
    return m_baked_products;
}

auto Graph_mesh::get_baked_revision() const -> uint64_t
{
    return m_baked_revision;
}

auto Graph_mesh::get_parameter_preview() -> IParameter_preview*
{
    return m_parameter_preview;
}

void Graph_mesh::set_parameter_preview(IParameter_preview* const parameter_preview)
{
    m_parameter_preview = parameter_preview;
}

void Graph_mesh::release_intermediates()
{
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes()) {
        node->release_intermediates();
    }
    m_restore_requested = false;
}

auto Graph_mesh::is_missing_intermediates(const Geometry_graph_previews previews) const -> bool
{
    return std::any_of(
        nodes().begin(), nodes().end(),
        [previews](const std::shared_ptr<Geometry_graph_node>& node) -> bool {
            return
                node->has_released_input () ||
                node->has_released_output() ||
                node->has_released_inner () ||
                ((previews == Geometry_graph_previews::built) && node->is_preview_missing());
        }
    );
}

void Graph_mesh::set_restore_requested(const Restore_request request)
{
    m_restore_requested = (request == Restore_request::requested);
}

auto Graph_mesh::is_restore_requested() const -> bool
{
    return m_restore_requested;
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

void Graph_mesh::set_sdf_function_output(
    App_message_bus&                                      message_bus,
    const std::size_t                                     node_id,
    const std::string_view                                name,
    const std::shared_ptr<const erhe::sdf::Sdf_function>& function
)
{
    m_sdf_function_message_bus = &message_bus;
    const std::vector<Graph_mesh_sdf_function_output>::iterator i = std::find_if(
        m_sdf_function_outputs.begin(), m_sdf_function_outputs.end(),
        [node_id](const Graph_mesh_sdf_function_output& entry) { return entry.node_id == node_id; }
    );
    if (i == m_sdf_function_outputs.end()) {
        if (!function) {
            return;
        }
    } else if ((i->function == function) && (i->name == name)) {
        return;
    }

    // A rename touches two names: the one the node published under and the new one.
    const std::string old_name = (i != m_sdf_function_outputs.end()) ? i->name : std::string{name};
    const std::shared_ptr<const erhe::sdf::Sdf_function> old_tree_of_old_name = get_sdf_function_output(old_name);
    const std::shared_ptr<const erhe::sdf::Sdf_function> old_tree_of_name     = get_sdf_function_output(name);

    if (!function) {
        m_sdf_function_outputs.erase(i);
    } else if (i == m_sdf_function_outputs.end()) {
        m_sdf_function_outputs.push_back(Graph_mesh_sdf_function_output{.node_id = node_id, .name = std::string{name}, .function = function});
    } else {
        i->name     = name;
        i->function = function;
    }

    const std::shared_ptr<Graph_mesh> self = std::static_pointer_cast<Graph_mesh>(shared_from_this());
    const auto send_if_changed = [&](const std::string_view changed_name, const std::shared_ptr<const erhe::sdf::Sdf_function>& before) {
        if (get_sdf_function_output(changed_name) == before) {
            return;
        }
        ++m_sdf_function_output_revision;
        message_bus.graph_mesh_sdf_function.queue_message(
            Graph_mesh_sdf_function_message{.graph_mesh = self, .name = std::string{changed_name}}
        );
    };
    send_if_changed(name, old_tree_of_name);
    if (old_name != name) {
        send_if_changed(old_name, old_tree_of_old_name);
    }
}

auto Graph_mesh::get_sdf_function_output(const std::string_view name) const -> std::shared_ptr<const erhe::sdf::Sdf_function>
{
    for (const Graph_mesh_sdf_function_output& entry : m_sdf_function_outputs) {
        if (entry.name == name) {
            return entry.function;
        }
    }
    return {};
}

auto Graph_mesh::get_sdf_function_outputs() const -> const std::vector<Graph_mesh_sdf_function_output>&
{
    return m_sdf_function_outputs;
}

auto Graph_mesh::get_sdf_function_output_revision() const -> uint64_t
{
    return m_sdf_function_output_revision;
}

void Graph_mesh::set_item_host(erhe::Item_host* const item_host)
{
    const bool arrives = (get_item_host() == nullptr) && (item_host != nullptr);
    Graph_asset<Graph_mesh, Geometry_graph, Geometry_graph_node>::set_item_host(item_host);
    if (arrives) {
        announce_sdf_function_outputs();
    }
}

void Graph_mesh::announce_sdf_function_outputs()
{
    // The publications are main-thread state; only a Graph Mesh that published has the bus.
    if (m_sdf_function_message_bus == nullptr) {
        return;
    }
    const std::shared_ptr<Graph_mesh> self = std::static_pointer_cast<Graph_mesh>(shared_from_this());
    for (const Graph_mesh_sdf_function_output& entry : m_sdf_function_outputs) {
        m_sdf_function_message_bus->graph_mesh_sdf_function.queue_message(
            Graph_mesh_sdf_function_message{.graph_mesh = self, .name = entry.name}
        );
    }
}

auto Graph_mesh::get_embedded_groups() const -> const Embedded_group_table&
{
    return m_embedded_groups;
}

auto Graph_mesh::get_group_definitions() const -> const std::shared_ptr<Group_definitions>&
{
    return m_group_definitions;
}

void Graph_mesh::set_group_definitions(const std::shared_ptr<Group_definitions>& definitions)
{
    m_group_definitions = definitions;
}

void Graph_mesh::set_embedded_groups(Embedded_group_table&& table)
{
    m_embedded_groups = std::move(table);
}

} // namespace editor

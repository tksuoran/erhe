#include "geometry_graph/graph_mesh_serialization.hpp"
#include "geometry_graph/geometry_embedded_group.hpp"
#include "geometry_graph/geometry_graph.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/nodes/conway_node.hpp"
#include "geometry_graph/nodes/switch_node.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/sdf_function_node.hpp"

#include "graph_editor/graph_serialization.hpp"
#include "graph_editor/json_number.hpp"

#include "erhe_asset_store/item_kind.hpp"
#include "erhe_geometry/geometry.hpp"

#include <geogram/basic/attributes.h>
#include <geogram/mesh/mesh.h>

#include <algorithm>
#include <bit>
#include <memory>

namespace editor {

namespace {

constexpr std::uint32_t graph_mesh_bake_recipe_version = 4;

[[nodiscard]] auto append_attributes(
    erhe::asset_store::Key_builder& builder,
    const GEO::AttributesManager&   attributes,
    GEO::vector<std::string>&       names
) -> bool
{
    attributes.list_attribute_names(names);
    std::sort(names.begin(), names.end());
    builder.add_uint_setting("attribute_count", names.size());
    for (const std::string& name : names) {
        const GEO::AttributeStore* store = attributes.find_attribute_store(name);
        const std::string type_id = store->element_typeid_name();
        if (
            !GEO::AttributeStore::element_typeid_name_is_known(type_id) ||
            !GEO::AttributeStore::element_by_typeid_name_is_trivially_copyable(type_id)
        ) {
            return false;
        }
        builder.add_text_setting("attribute", name);
        builder.add_text_setting("type", GEO::AttributeStore::element_type_name_by_element_typeid_name(store->user_element_typeid_name()));
        builder.add_uint_setting("dimension", store->dimension());
        builder.add_uint_setting("element_size", store->element_size());
        const std::size_t byte_count = static_cast<std::size_t>(attributes.size()) * store->dimension() * store->element_size();
        builder.add_bytes({static_cast<const std::byte*>(store->data()), byte_count});
    }
    return true;
}

[[nodiscard]] auto append_geometry(
    erhe::asset_store::Key_builder& builder,
    const erhe::geometry::Geometry& geometry
) -> bool
{
    const GEO::Mesh& mesh = geometry.get_mesh();
    if ((std::endian::native != std::endian::little) || (mesh.cells.nb() != 0)) {
        return false;
    }
    builder.add_text_setting("name", geometry.get_name());
    builder.add_uint_setting("index_size", sizeof(GEO::index_t));
    builder.add_uint_setting("vertices", mesh.vertices.nb());
    builder.add_uint_setting("dimension", mesh.vertices.dimension());
    builder.add_uint_setting("facets", mesh.facets.nb());
    builder.add_uint_setting("corners", mesh.facet_corners.nb());
    builder.add_uint_setting("edges", mesh.edges.nb());

    std::vector<GEO::index_t> indices;
    indices.reserve(mesh.facets.nb());
    for (const GEO::index_t facet : mesh.facets) {
        indices.push_back(mesh.facets.nb_vertices(facet));
    }
    builder.add_bytes(std::as_bytes(std::span{indices}));
    if (mesh.facet_corners.nb() > 0) {
        builder.add_bytes(std::as_bytes(std::span{
            mesh.facet_corners.vertex_index_ptr(0), mesh.facet_corners.nb()
        }));
    }
    if (mesh.edges.nb() > 0) {
        builder.add_bytes(std::as_bytes(std::span{
            mesh.edges.vertex_index_ptr(0), static_cast<std::size_t>(mesh.edges.nb()) * 2
        }));
    }

    GEO::vector<std::string> names;
    return
        append_attributes(builder, mesh.vertices.attributes(), names) &&
        append_attributes(builder, mesh.facets.attributes(), names) &&
        append_attributes(builder, mesh.facet_corners.attributes(), names) &&
        append_attributes(builder, mesh.edges.attributes(), names);
}

[[nodiscard]] auto write_graph_mesh_graph_json(Graph_mesh& graph_mesh, const Graph_json_scope scope) -> nlohmann::json
{
    nlohmann::json root = write_graph_asset_json(graph_mesh.nodes(), graph_mesh.graph(), scope);

    // Display / ghost designation (Houdini display / template flags), as
    // indices into the nodes array - node ids are session-local, indices
    // are the persistent node reference (links use them too). A dangling
    // designation (node deleted) simply omits the key.
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = graph_mesh.nodes();
    const auto index_of_id = [&nodes](const std::size_t id) -> int {
        if (id == 0) {
            return -1;
        }
        for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
            if (nodes[i]->get_id() == id) {
                return static_cast<int>(i);
            }
        }
        return -1;
    };
    const int display_index = index_of_id(graph_mesh.graph().get_display_node_id());
    const int ghost_index   = index_of_id(graph_mesh.graph().get_ghost_node_id());
    if (display_index >= 0) {
        root["display_node"] = display_index;
    }
    if (ghost_index >= 0) {
        root["ghost_node"] = ghost_index;
    }
    return root;
}

void collect_used_groups(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    const Entered_geometry_groups                            entered,
    std::vector<std::shared_ptr<const Embedded_group>>&      out_used
)
{
    for (const std::shared_ptr<Geometry_graph_node>& node : nodes) {
        const Group_node* const group_node = dynamic_cast<const Group_node*>(node.get());
        if (group_node == nullptr) {
            continue;
        }
        if (group_node->get_embedded_group()) {
            collect_embedded_group_closure(group_node->get_embedded_group(), out_used);
        }
        // The nodes of a group file name the entries of that file.
        if ((entered == Entered_geometry_groups::include) && group_node->is_open() && group_node->is_entry_instance()) {
            collect_used_groups(group_node->get_subgraph_nodes(), entered, out_used);
        }
    }
}

} // namespace

auto is_self_contained_graph_mesh_node(const Geometry_graph_node& node) -> bool
{
    // Each admitted node derives its outputs from its parameters and upstream payloads.
    static constexpr std::string_view types[] = {
        "mesh_box", "mesh_sphere", "mesh_torus", "mesh_cone", "mesh_disc", "mesh_boolean",
        "subdivide", "conway", "transform", "triangulate", "normalize", "smooth_normals", "reverse", "repair",
        "distribute", "instance", "repeat", "realize", "join", "passthrough", "output",
        "float", "integer", "vector", "components", "bool", "math", "expression", "compare", "random", "frame",
        "sdf_grid_sphere", "sdf_grid_capsule", "sdf_grid_boolean", "sdf_grid_offset", "sdf_grid_smooth",
        "sdf_grid_from_mesh", "sdf_grid_to_mesh", "sdf_grid_from_function", "sdf_function_from_grid"
    };
    return
        (std::ranges::find(types, node.get_factory_type_name()) != std::ranges::end(types)) ||
        (dynamic_cast<const Conway_node*>(&node) != nullptr) ||
        (dynamic_cast<const Switch_node*>(&node) != nullptr) ||
        (dynamic_cast<const Sdf_function_node*>(&node) != nullptr);
}

auto collect_geometry_groups(
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes,
    const Entered_geometry_groups                            entered,
    Embedded_group_table&                                    out_table
) -> std::string
{
    out_table = Embedded_group_table{};
    std::vector<std::shared_ptr<const Embedded_group>> used;
    collect_used_groups(nodes, entered, used);
    std::string refusal;
    for (const std::shared_ptr<const Embedded_group>& group : used) {
        if (!out_table.add(group, refusal)) {
            return refusal;
        }
    }
    return {};
}

auto make_live_geometry_groups(const Graph_mesh& graph_mesh, const Unused_geometry_groups unused, Embedded_group_table& out_table) -> std::string
{
    std::string refusal = collect_geometry_groups(graph_mesh.nodes(), Entered_geometry_groups::include, out_table);
    if (!refusal.empty() || (unused == Unused_geometry_groups::drop)) {
        return refusal;
    }
    for (const std::shared_ptr<const Embedded_group>& entry : graph_mesh.get_embedded_groups().get_entries()) {
        if (!out_table.find(entry->name)) {
            static_cast<void>(out_table.add(entry, refusal));
        }
    }
    return refusal;
}

auto write_geometry_groups_json(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, std::string& out_refusal) -> nlohmann::json
{
    Embedded_group_table table;
    out_refusal = collect_geometry_groups(nodes, Entered_geometry_groups::exclude, table);
    if (!out_refusal.empty()) {
        return nlohmann::json{};
    }
    nlohmann::json groups = nlohmann::json::array();
    for (const std::shared_ptr<const Embedded_group>& group : table.get_entries()) {
        groups.push_back(embedded_group_json(*group));
    }
    return groups;
}

auto write_graph_mesh_graph(Graph_mesh& graph_mesh, std::string& out_refusal) -> nlohmann::json
{
    nlohmann::json groups = write_geometry_groups_json(graph_mesh.nodes(), out_refusal);
    if (groups.is_null()) {
        return groups;
    }
    nlohmann::json root = write_graph_mesh_graph_json(graph_mesh, Graph_json_scope::authored);
    if (!groups.empty()) {
        root["groups"] = std::move(groups);
    }
    return root;
}

Graph_mesh_bake_inputs::Graph_mesh_bake_inputs()
    : m_builder{erhe::asset_store::Item_kind::graph_mesh_bake}
{
    m_builder.add_code_version(graph_mesh_bake_recipe_version);
}

auto Graph_mesh_bake_inputs::fields() -> erhe::asset_store::Key_builder&
{
    return m_builder;
}

void Graph_mesh_bake_inputs::add_geometry(const std::shared_ptr<const erhe::geometry::Geometry>& geometry)
{
    m_builder.add_uint_setting("geometry_slot", m_geometries.size());
    m_geometries.push_back(geometry);
}

auto Graph_mesh_bake_inputs::finish() -> std::optional<erhe::asset_store::Key>
{
    for (const std::shared_ptr<const erhe::geometry::Geometry>& geometry : m_geometries) {
        m_builder.add_uint_setting("geometry_present", geometry ? 1 : 0);
        if (geometry && !append_geometry(m_builder, *geometry)) {
            return {};
        }
    }
    return m_builder.finish();
}

auto append_node_bake_inputs(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes, Graph_mesh_bake_inputs& inputs) -> bool
{
    for (std::size_t i = 0, end = nodes.size(); i < end; ++i) {
        const Geometry_graph_node& node = *nodes[i];
        if (is_self_contained_graph_mesh_node(node)) {
            continue;
        }
        inputs.fields().add_uint_setting("external_node", i);
        if (!node.append_external_bake_inputs(inputs)) {
            return false;
        }
    }
    return true;
}

auto capture_graph_mesh_bake_inputs(Graph_mesh& graph_mesh) -> std::optional<Graph_mesh_bake_inputs>
{
    Graph_mesh_bake_inputs inputs;
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = graph_mesh.nodes();
    const std::ptrdiff_t output_count = std::count_if(
        nodes.begin(), nodes.end(), [](const std::shared_ptr<Geometry_graph_node>& node) { return node->is_scene_output(); }
    );
    if ((output_count != 1) || !append_node_bake_inputs(nodes, inputs)) {
        return {};
    }

    const nlohmann::json graph_json = write_graph_mesh_graph_json(graph_mesh, Graph_json_scope::evaluation);
    const std::vector<std::uint8_t> bytes = nlohmann::json::to_cbor(graph_json);
    inputs.fields().add_bytes(std::as_bytes(std::span{bytes}));
    return inputs;
}

auto read_graph_mesh_graph(Graph_mesh& graph_mesh, const nlohmann::json& root, App_context& context) -> bool
{
    Embedded_group_table groups;
    if (root.is_object() && root.contains("groups")) {
        if (const std::string refusal = groups.read_json(root["groups"], get_geometry_group_lookup()); !refusal.empty()) {
            log_graph_editor->warn("Graph mesh load: {}", refusal);
            return false;
        }
    }
    if (count_instantiated_nodes(node_type_names(root), groups) > embedded_group_max_instantiated_nodes) {
        log_graph_editor->warn("Graph mesh load: its groups instantiate more than {} nodes", embedded_group_max_instantiated_nodes);
        return false;
    }
    const bool ok = read_graph_asset_json<Graph_mesh, Geometry_graph, Geometry_graph_node>(
        graph_mesh, root, context, "Graph mesh",
        [&groups](App_context& node_context, const std::string& type_name, const nlohmann::json& parameters) {
            return make_saved_geometry_graph_node(node_context, groups, type_name, parameters);
        },
        [](Geometry_graph_node& node, const std::shared_ptr<Graph_mesh>& owning) {
            node.set_owner(owning);
        }
    );
    if (!ok) {
        return false;
    }
    graph_mesh.set_embedded_groups(std::move(groups));

    // Display / ghost designation: map the persisted node indices back to
    // the freshly created nodes' ids. Missing / out-of-range keys clear the
    // designation. The setters mark the scene outputs dirty, which is
    // harmless here - loaded nodes are all born dirty anyway.
    const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes = graph_mesh.nodes();
    const auto read_id = [&nodes, &root](const char* const key) -> std::size_t {
        const nlohmann::json::const_iterator value = root.find(key);
        const int index = ((value != root.end()) && is_json_number<int>(*value)) ? value->get<int>() : -1;
        if ((index < 0) || (index >= static_cast<int>(nodes.size()))) {
            return 0;
        }
        return nodes[static_cast<std::size_t>(index)]->get_id();
    };
    graph_mesh.graph().set_display_node_id(read_id("display_node"));
    graph_mesh.graph().set_ghost_node_id  (read_id("ghost_node"));
    return true;
}

} // namespace editor

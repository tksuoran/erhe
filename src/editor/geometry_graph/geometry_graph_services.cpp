#include "geometry_graph/geometry_graph_services.hpp"

#include "app_context.hpp"
#include "content_library/content_library.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_operations.hpp"
#include "geometry_graph/geometry_graph_owner.hpp"
#include "geometry_graph/geometry_graph_residency.hpp"
#include "geometry_graph/geometry_graph_window.hpp"
#include "geometry_graph/geometry_group_edit.hpp"
#include "geometry_graph/graph_mesh.hpp"
#include "geometry_graph/nodes/geometry_output_node.hpp"
#include "geometry_graph/nodes/geometry_source_nodes.hpp"
#include "geometry_graph/nodes/lattice_node.hpp"
#include "geometry_graph/nodes/material_node.hpp"
#include "geometry_graph/nodes/region_from_curve_node.hpp"
#include "geometry_graph/nodes/sdf_curve_profile_node.hpp"
#include "geometry_graph/nodes/sdf_function_output_node.hpp"
#include "geometry_graph/nodes/sdf_raymarch_node.hpp"
#include "geometry_graph/nodes/transform_from_node.hpp"
#include "operations/operation_stack.hpp"
#include "scene/scene_root.hpp"

#include "erhe_primitive/material.hpp"

#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
#   include "geometry_graph/nodes/sdf_rasterize_node.hpp"
#endif

namespace editor {

// Here and not beside the node's other members: the callers are nodes of the scene.
auto Geometry_graph_node::get_owning_scene_root() const -> std::shared_ptr<Scene_root>
{
    const std::shared_ptr<IGeometry_graph_owner> owner = get_owner();
    return owner ? get_hosting_scene_root(&owner->get_owner_item()) : std::shared_ptr<Scene_root>{};
}

Geometry_graph_services::Geometry_graph_services(App_context& context)
    : m_context{context}
{
}

auto Geometry_graph_services::make_node(const std::string_view type_name) -> std::shared_ptr<Geometry_graph_node>
{
    if (type_name == "brush")               { return std::make_shared<Brush_geometry_node>     (m_context); }
    if (type_name == "scene_mesh")          { return std::make_shared<Scene_mesh_geometry_node>(m_context); }
    if (type_name == "transform_from_node") { return std::make_shared<Transform_from_node>     (m_context); }
    if (type_name == "lattice")             { return std::make_shared<Lattice_node>            (m_context); }
    if (type_name == "material")            { return std::make_shared<Material_node>           (m_context); }
    if (type_name == "output")              { return std::make_shared<Geometry_output_node>    (m_context); }
    if (type_name == "sdf_raymarch")        { return std::make_shared<Sdf_raymarch_node>       (); }
    if (type_name == "sdf_function_output") { return std::make_shared<Sdf_function_output_node>(m_context); }
    if (type_name == "sdf2d_from_curve")    { return std::make_shared<Sdf_curve_profile_node>  (m_context); }
    if (type_name == "region_from_curve")   { return std::make_shared<Region_from_curve_node>  (m_context); }
#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
    if (type_name == "sdf_grid_from_function") { return std::make_shared<Sdf_rasterize_node>(); } // plans its box with the raymarch node's code
#endif
    return {};
}

auto Geometry_graph_services::get_materials(const Geometry_graph_node& node) -> const std::vector<std::shared_ptr<erhe::primitive::Material>>*
{
    const std::shared_ptr<Scene_root>      scene_root = node.get_owning_scene_root();
    const std::shared_ptr<Content_library> library    = scene_root ? scene_root->get_content_library() : std::shared_ptr<Content_library>{};
    return library ? &library->get_all<erhe::primitive::Material>() : nullptr;
}

auto Geometry_graph_services::is_shown(const Graph_mesh& graph_mesh) -> bool
{
    return m_context.geometry_graph_residency->is_shown(graph_mesh);
}

auto Geometry_graph_services::record_applied(const std::shared_ptr<Operation>& operation) -> Operation_outcome
{
    const Operation_outcome outcome = m_context.operation_stack->execute_now(operation);
    if (outcome == Operation_outcome::refused) {
        operation->undo(m_context);
    }
    return outcome;
}

void Geometry_graph_services::record_designation(const Geometry_graph_node& node, const std::size_t display_id, const std::size_t ghost_id)
{
    const std::shared_ptr<Graph_mesh> graph_mesh = node.get_owning_graph_mesh();
    const Geometry_graph&             graph      = graph_mesh->graph();
    static_cast<void>(m_context.operation_stack->execute_now(
        std::make_shared<Geometry_graph_display_designation_operation>(
            graph_mesh, node.get_name(), graph.get_display_node_id(), graph.get_ghost_node_id(), display_id, ghost_id
        )
    ));
}

void Geometry_graph_services::run_group_action(const std::shared_ptr<Group_node>& node, const Geometry_group_action action)
{
    m_context.geometry_graph_window->run_group_action(node, action);
}

void Geometry_graph_services::close_group(Group_node& node)
{
    close_geometry_group(m_context, node);
}

void Geometry_graph_services::note_groups_changed()
{
    note_geometry_groups_changed(m_context);
}

} // namespace editor

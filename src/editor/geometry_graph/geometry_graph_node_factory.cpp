#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/nodes/boolean_node.hpp"
#include "geometry_graph/nodes/conway_node.hpp"
#include "geometry_graph/nodes/geometry_output_node.hpp"
#include "geometry_graph/nodes/geometry_source_nodes.hpp"
#include "geometry_graph/nodes/geometry_unary_operation_node.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/instance_nodes.hpp"
#include "geometry_graph/nodes/join_geometry_node.hpp"
#include "geometry_graph/nodes/lattice_node.hpp"
#include "geometry_graph/nodes/material_node.hpp"
#include "geometry_graph/nodes/math_node.hpp"
#include "geometry_graph/nodes/mesh_box_node.hpp"
#include "geometry_graph/nodes/mesh_cone_node.hpp"
#include "geometry_graph/nodes/mesh_disc_node.hpp"
#include "geometry_graph/nodes/mesh_sphere_node.hpp"
#include "geometry_graph/nodes/mesh_torus_node.hpp"
#include "geometry_graph/nodes/passthrough_node.hpp"
#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
#   include "geometry_graph/nodes/sdf_nodes.hpp"
#   include "geometry_graph/nodes/sdf_function_from_grid_node.hpp"
#   include "geometry_graph/nodes/sdf_rasterize_node.hpp"
#endif
#include "geometry_graph/nodes/sdf_curve_profile_node.hpp"
#include "geometry_graph/nodes/sdf_function_node.hpp"
#include "geometry_graph/nodes/sdf_function_output_node.hpp"
#include "geometry_graph/nodes/sdf_raymarch_node.hpp"
#include "geometry_graph/nodes/subdivide_node.hpp"
#include "geometry_graph/nodes/transform_from_node.hpp"
#include "geometry_graph/nodes/transform_node.hpp"
#include "geometry_graph/nodes/value_nodes.hpp"

#include "erhe_geometry/operation/normalize.hpp"
#include "erhe_geometry/operation/smooth_normals.hpp"
#include "erhe_geometry/operation/repair.hpp"
#include "erhe_geometry/operation/reverse.hpp"
#include "erhe_geometry/operation/triangulate.hpp"
#include "erhe_sdf/sdf_descriptor.hpp"

#include <fmt/format.h>

namespace editor {

auto make_geometry_graph_node(App_context& context, const std::string& type_name) -> std::shared_ptr<Geometry_graph_node>
{
    std::shared_ptr<Geometry_graph_node> node{};
    if      (type_name == "mesh_box")          { node = std::make_shared<Mesh_box_node   >(); }
    else if (type_name == "mesh_sphere")       { node = std::make_shared<Mesh_sphere_node>(); }
    else if (type_name == "mesh_torus")        { node = std::make_shared<Mesh_torus_node >(); }
    else if (type_name == "mesh_cone")         { node = std::make_shared<Mesh_cone_node  >(); }
    else if (type_name == "mesh_disc")         { node = std::make_shared<Mesh_disc_node  >(); }
    else if (type_name == "brush")        { node = std::make_shared<Brush_geometry_node     >(context); }
    else if (type_name == "scene_mesh")   { node = std::make_shared<Scene_mesh_geometry_node>(context); }
    else if (type_name == "subdivide")    { node = std::make_shared<Subdivide_node  >(); }
    else if (type_name == "conway")       { node = std::make_shared<Conway_node     >(); } // legacy combo node: read_parameters adopts the saved operation
    else if (type_name == "transform")    { node = std::make_shared<Transform_node  >(); }
    else if (type_name == "transform_from_node") { node = std::make_shared<Transform_from_node>(context); }
    else if (type_name == "lattice")      { node = std::make_shared<Lattice_node    >(context); }
    else if (type_name == "triangulate")  { node = std::make_shared<Geometry_unary_operation_node>("Triangulate", &erhe::geometry::operation::triangulate); }
    else if (type_name == "normalize")    { node = std::make_shared<Geometry_unary_operation_node>("Normalize",   &erhe::geometry::operation::normalize); }
    else if (type_name == "smooth_normals") { node = std::make_shared<Geometry_unary_operation_node>("Smooth Normals", &erhe::geometry::operation::smooth_normals); }
    else if (type_name == "reverse")      { node = std::make_shared<Geometry_unary_operation_node>("Reverse",     &erhe::geometry::operation::reverse); }
    else if (type_name == "repair")       { node = std::make_shared<Geometry_unary_operation_node>("Repair",      &erhe::geometry::operation::repair); }
    else if (type_name == "distribute")   { node = std::make_shared<Distribute_points_node >(); }
    else if (type_name == "instance")     { node = std::make_shared<Instance_on_points_node>(); }
    else if (type_name == "realize")      { node = std::make_shared<Realize_instances_node >(); }
    else if (type_name == "join")         { node = std::make_shared<Join_geometry_node>(); }
    else if (type_name == "mesh_boolean")      { node = std::make_shared<Boolean_node      >(); }
    else if (type_name == "float")        { node = std::make_shared<Float_value_node  >(); }
    else if (type_name == "integer")      { node = std::make_shared<Integer_value_node>(); }
    else if (type_name == "vector")       { node = std::make_shared<Vector_value_node >(); }
    else if (type_name == "material")     { node = std::make_shared<Material_node     >(context); }
    else if (type_name == "math")         { node = std::make_shared<Math_node         >(); }
    else if (type_name == "passthrough")  { node = std::make_shared<Passthrough_node  >(); }
    else if (type_name == "output")       { node = std::make_shared<Geometry_output_node>(context); }
    else if (type_name == "group_input")  { node = std::make_shared<Group_input_node    >(context); }
    else if (type_name == "group_output") { node = std::make_shared<Group_output_node   >(); }
    else if (type_name == "group")        { node = std::make_shared<Group_node          >(context); }
    else if (type_name == "sdf_raymarch") { node = std::make_shared<Sdf_raymarch_node   >(); }
    else if (type_name == "sdf_function_output") { node = std::make_shared<Sdf_function_output_node>(context); }
    else if (type_name == "sdf2d_from_curve") { node = std::make_shared<Sdf_curve_profile_node>(context); } // binds a scene curve
#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
    else if (type_name == "sdf_grid_sphere")   { node = std::make_shared<Sdf_sphere_node       >(); }
    else if (type_name == "sdf_grid_capsule")  { node = std::make_shared<Sdf_capsule_node      >(); }
    else if (type_name == "sdf_grid_from_mesh")     { node = std::make_shared<Sdf_from_geometry_node>(); }
    else if (type_name == "sdf_grid_to_mesh")     { node = std::make_shared<Sdf_to_geometry_node  >(); }
    else if (type_name == "sdf_grid_boolean")  { node = std::make_shared<Sdf_boolean_node      >(); }
    else if (type_name == "sdf_grid_offset")   { node = std::make_shared<Sdf_offset_node       >(); }
    else if (type_name == "sdf_grid_smooth")   { node = std::make_shared<Sdf_smooth_node       >(); }
    else if (type_name == "sdf_grid_from_function") { node = std::make_shared<Sdf_rasterize_node   >(); }
    else if (type_name == "sdf_function_from_grid") { node = std::make_shared<Sdf_function_from_grid_node>(); }
#endif
    if (!node) {
        // Per-operator Conway types ("conway_ambo" ... "conway_gyro").
        for (const Conway_node::Operation_info& info : Conway_node::c_operation_infos) {
            if (type_name == info.type_name) {
                node = std::make_shared<Conway_node>(info.operation);
                break;
            }
        }
    }
    if (!node) {
        // SDF function nodes, one type per erhe::sdf descriptor (the descriptor name).
        const erhe::sdf::Sdf_function_descriptor* descriptor = erhe::sdf::find_sdf_function_descriptor(type_name);
        if (descriptor != nullptr) {
            node = std::make_shared<Sdf_function_node>(*descriptor);
        }
    }
    if (node) {
        node->set_factory_type_name(type_name); // used by graph serialization to recreate the node
    }
    return node;
}

auto make_geometry_graph_node(App_context& context, const Embedded_group_table& groups, const std::string& type_name) -> std::shared_ptr<Geometry_graph_node>
{
    // The entry comes first, as the table resolves the names its assets use.
    if (const std::shared_ptr<const Embedded_group> entry = groups.find(type_name); entry) {
        std::shared_ptr<Group_node> group = std::make_shared<Group_node>(context);
        group->set_factory_type_name(type_name);
        group->set_embedded_group(entry);
        return group;
    }
    return make_geometry_graph_node(context, type_name);
}

auto make_saved_geometry_graph_node(
    App_context&                context,
    const Embedded_group_table& groups,
    const std::string&          type_name,
    const nlohmann::json&       saved_parameters
) -> std::shared_ptr<Geometry_graph_node>
{
    const std::shared_ptr<Geometry_graph_node> node = make_geometry_graph_node(context, groups, type_name);
    if (node || !is_saved_geometry_group_entry(saved_parameters)) {
        return node;
    }
    std::shared_ptr<Group_node> group = std::make_shared<Group_node>(context);
    group->set_factory_type_name(type_name);
    group->set_missing_entry(fmt::format("the graph has no group '{}'", type_name));
    return group;
}

}

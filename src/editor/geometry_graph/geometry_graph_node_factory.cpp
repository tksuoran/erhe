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

#include <algorithm>
#include <string_view>

namespace editor {

namespace {

using Node = std::shared_ptr<Geometry_graph_node>;

template <typename T>
[[nodiscard]] auto make_node(App_context&) -> Node
{
    return std::make_shared<T>();
}

template <typename T>
[[nodiscard]] auto make_context_node(App_context& context) -> Node
{
    return std::make_shared<T>(context);
}

class Node_type
{
public:
    std::string_view name;
    Node           (*make)(App_context& context); // null: the name is taken, this build has no such node
};

#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
#   define ERHE_VOXEL_NODE(type) &make_node<type>
#else
#   define ERHE_VOXEL_NODE(type) nullptr
#endif

constexpr Node_type c_node_types[] = {
    { "mesh_box",               &make_node<Mesh_box_node> },
    { "mesh_sphere",            &make_node<Mesh_sphere_node> },
    { "mesh_torus",             &make_node<Mesh_torus_node> },
    { "mesh_cone",              &make_node<Mesh_cone_node> },
    { "mesh_disc",              &make_node<Mesh_disc_node> },
    { "brush",                  &make_context_node<Brush_geometry_node> },
    { "scene_mesh",             &make_context_node<Scene_mesh_geometry_node> },
    { "subdivide",              &make_node<Subdivide_node> },
    { "conway",                 &make_node<Conway_node> },  // legacy combo node: read_parameters adopts the saved operation
    { "transform",              &make_node<Transform_node> },
    { "transform_from_node",    &make_context_node<Transform_from_node> },
    { "lattice",                &make_context_node<Lattice_node> },
    { "triangulate",            [](App_context&) -> Node { return std::make_shared<Geometry_unary_operation_node>("Triangulate", &erhe::geometry::operation::triangulate); } },
    { "normalize",              [](App_context&) -> Node { return std::make_shared<Geometry_unary_operation_node>("Normalize",   &erhe::geometry::operation::normalize); } },
    { "smooth_normals",         [](App_context&) -> Node { return std::make_shared<Geometry_unary_operation_node>("Smooth Normals", &erhe::geometry::operation::smooth_normals); } },
    { "reverse",                [](App_context&) -> Node { return std::make_shared<Geometry_unary_operation_node>("Reverse",     &erhe::geometry::operation::reverse); } },
    { "repair",                 [](App_context&) -> Node { return std::make_shared<Geometry_unary_operation_node>("Repair",      &erhe::geometry::operation::repair); } },
    { "distribute",             &make_node<Distribute_points_node> },
    { "instance",               &make_node<Instance_on_points_node> },
    { "realize",                &make_node<Realize_instances_node> },
    { "join",                   &make_node<Join_geometry_node> },
    { "mesh_boolean",           &make_node<Boolean_node> },
    { "float",                  &make_node<Float_value_node> },
    { "integer",                &make_node<Integer_value_node> },
    { "vector",                 &make_node<Vector_value_node> },
    { "material",               &make_context_node<Material_node> },
    { "math",                   &make_node<Math_node> },
    { "passthrough",            &make_node<Passthrough_node> },
    { "output",                 &make_context_node<Geometry_output_node> },
    { "group_input",            &make_context_node<Group_input_node> },
    { "group_output",           &make_node<Group_output_node> },
    { "group",                  &make_context_node<Group_node> },
    { "sdf_raymarch",           &make_node<Sdf_raymarch_node> },
    { "sdf_function_output",    &make_context_node<Sdf_function_output_node> },
    { "sdf2d_from_curve",       &make_context_node<Sdf_curve_profile_node> },  // binds a scene curve
    { "sdf_grid_sphere",        ERHE_VOXEL_NODE(Sdf_sphere_node) },
    { "sdf_grid_capsule",       ERHE_VOXEL_NODE(Sdf_capsule_node) },
    { "sdf_grid_from_mesh",     ERHE_VOXEL_NODE(Sdf_from_geometry_node) },
    { "sdf_grid_to_mesh",       ERHE_VOXEL_NODE(Sdf_to_geometry_node) },
    { "sdf_grid_boolean",       ERHE_VOXEL_NODE(Sdf_boolean_node) },
    { "sdf_grid_offset",        ERHE_VOXEL_NODE(Sdf_offset_node) },
    { "sdf_grid_smooth",        ERHE_VOXEL_NODE(Sdf_smooth_node) },
    { "sdf_grid_from_function", ERHE_VOXEL_NODE(Sdf_rasterize_node) },
    { "sdf_function_from_grid", ERHE_VOXEL_NODE(Sdf_function_from_grid_node) },
};

#undef ERHE_VOXEL_NODE

[[nodiscard]] auto find_node_type(const std::string_view type_name) -> const Node_type*
{
    const Node_type* const i = std::ranges::find(c_node_types, type_name, &Node_type::name);
    return (i != std::ranges::end(c_node_types)) ? i : nullptr;
}

// Per-operator Conway types ("conway_ambo" ... "conway_gyro").
[[nodiscard]] auto find_conway_type(const std::string_view type_name) -> const Conway_node::Operation_info*
{
    for (const Conway_node::Operation_info& info : Conway_node::c_operation_infos) {
        if (type_name == info.type_name) {
            return &info;
        }
    }
    return nullptr;
}

} // anonymous namespace

auto is_geometry_graph_node_type(const std::string_view type_name) -> bool
{
    return
        (find_node_type(type_name) != nullptr) ||
        (find_conway_type(type_name) != nullptr) ||
        (erhe::sdf::find_sdf_function_descriptor(type_name) != nullptr);
}

auto make_geometry_graph_node(App_context& context, const std::string& type_name) -> std::shared_ptr<Geometry_graph_node>
{
    std::shared_ptr<Geometry_graph_node> node{};
    if (const Node_type* const type = find_node_type(type_name); type != nullptr) {
        if (type->make != nullptr) {
            node = type->make(context);
        }
    } else if (const Conway_node::Operation_info* const info = find_conway_type(type_name); info != nullptr) {
        node = std::make_shared<Conway_node>(info->operation);
    } else if (const erhe::sdf::Sdf_function_descriptor* const descriptor = erhe::sdf::find_sdf_function_descriptor(type_name); descriptor != nullptr) {
        node = std::make_shared<Sdf_function_node>(*descriptor); // one type per erhe::sdf descriptor, named by it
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

#include "geometry_graph/geometry_graph_node_factory.hpp"
#include "app_context.hpp"
#include "geometry_graph/geometry_graph_node.hpp"
#include "geometry_graph/geometry_graph_services.hpp"
#include "geometry_graph/nodes/modifier_nodes.hpp"
#include "geometry_graph/nodes/boolean_node.hpp"
#include "geometry_graph/nodes/compare_node.hpp"
#include "geometry_graph/nodes/conway_node.hpp"
#include "geometry_graph/nodes/expression_node.hpp"
#include "geometry_graph/nodes/extrusion_node.hpp"
#include "geometry_graph/nodes/faces_nodes.hpp"
#include "geometry_graph/nodes/for_each_index_node.hpp"
#include "geometry_graph/nodes/formula_points_node.hpp"
#include "geometry_graph/nodes/formula_profile_node.hpp"
#include "geometry_graph/nodes/formulas_node.hpp"
#include "geometry_graph/nodes/frame_node.hpp"
#include "geometry_graph/nodes/geometry_part_nodes.hpp"
#include "geometry_graph/nodes/geometry_unary_operation_node.hpp"
#include "geometry_graph/nodes/group_nodes.hpp"
#include "geometry_graph/nodes/instance_nodes.hpp"
#include "geometry_graph/nodes/join_geometry_node.hpp"
#include "geometry_graph/nodes/lathe_nodes.hpp"
#include "geometry_graph/nodes/leaf_arc_nodes.hpp"
#include "geometry_graph/nodes/loft_nodes.hpp"
#include "geometry_graph/nodes/math_node.hpp"
#include "geometry_graph/nodes/mesh_box_node.hpp"
#include "geometry_graph/nodes/mesh_cone_node.hpp"
#include "geometry_graph/nodes/mesh_disc_node.hpp"
#include "geometry_graph/nodes/mesh_measure_nodes.hpp"
#include "geometry_graph/nodes/mesh_sphere_node.hpp"
#include "geometry_graph/nodes/mesh_torus_node.hpp"
#include "geometry_graph/nodes/nature_nodes.hpp"
#include "geometry_graph/nodes/part_nodes.hpp"
#include "geometry_graph/nodes/passthrough_node.hpp"
#include "geometry_graph/nodes/point_at_node.hpp"
#include "geometry_graph/nodes/random_node.hpp"
#include "geometry_graph/nodes/region_nodes.hpp"
#include "geometry_graph/nodes/region_solid_nodes.hpp"
#if defined(ERHE_VOXEL_LIBRARY_OPENVDB)
#   include "geometry_graph/nodes/sdf_nodes.hpp"
#   include "geometry_graph/nodes/sdf_function_from_grid_node.hpp"
#endif
#include "geometry_graph/nodes/sdf_function_node.hpp"
#include "geometry_graph/nodes/selection_nodes.hpp"
#include "geometry_graph/nodes/shape_member_nodes.hpp"
#include "geometry_graph/nodes/shape_output_node.hpp"
#include "geometry_graph/nodes/shape_run_nodes.hpp"
#include "geometry_graph/nodes/subdivide_node.hpp"
#include "geometry_graph/nodes/switch_node.hpp"
#include "geometry_graph/nodes/selection_consumer_nodes.hpp"
#include "geometry_graph/nodes/tag_faces_node.hpp"
#include "geometry_graph/nodes/terrain_nodes.hpp"
#include "geometry_graph/nodes/transform_node.hpp"
#include "geometry_graph/nodes/value_nodes.hpp"
#include "schematic/schematic_handle_nodes.hpp"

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

template <erhe::geometry::operation::Deform_mode mode>
[[nodiscard]] auto make_deform_node(App_context&) -> Node
{
    return std::make_shared<Deform_node>(mode);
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
    Node           (*make)(App_context& context); // null: IGeometry_graph_services::make_node() makes it, or this build has no such node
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
    { "brush",                  nullptr },
    { "scene_mesh",             nullptr },
    { "subdivide",              &make_node<Subdivide_node> },
    { "conway",                 &make_node<Conway_node> },  // legacy combo node: read_parameters adopts the saved operation
    { "transform",              &make_node<Transform_node> },
    { "transform_from_node",    nullptr },
    { "lattice",                nullptr },
    { "triangulate",            [](App_context&) -> Node { return std::make_shared<Geometry_unary_operation_node>("Triangulate", &erhe::geometry::operation::triangulate); } },
    { "normalize",              [](App_context&) -> Node { return std::make_shared<Geometry_unary_operation_node>("Normalize",   &erhe::geometry::operation::normalize); } },
    { "smooth_normals",         [](App_context&) -> Node { return std::make_shared<Geometry_unary_operation_node>("Smooth Normals", &erhe::geometry::operation::smooth_normals); } },
    { "reverse",                [](App_context&) -> Node { return std::make_shared<Geometry_unary_operation_node>("Reverse",     &erhe::geometry::operation::reverse); } },
    { "repair",                 [](App_context&) -> Node { return std::make_shared<Geometry_unary_operation_node>("Repair",      &erhe::geometry::operation::repair); } },
    { "distribute",             &make_node<Distribute_points_node> },
    { "instance",               &make_node<Instance_on_points_node> },
    { "repeat",                 &make_node<Repeat_node> },
    { "realize",                &make_node<Realize_instances_node> },
    { "join",                   &make_node<Join_geometry_node> },
    { "mesh_boolean",           &make_node<Boolean_node> },
    { "box",                    &make_node<Box_part_node> },
    { "prism",                  &make_node<Prism_part_node> },
    { "profile",                &make_node<Profile_node> },
    { "formula_profile",        &make_node<Formula_profile_node> },
    { "formula_points",         &make_node<Formula_points_node> },
    { "lathe",                  &make_node<Lathe_part_node> },
    { "extrusion",              &make_node<Extrusion_part_node> },
    { "loft",                   &make_node<Loft_part_node> },
    { "sweep",                  &make_node<Sweep_part_node> },
    { "bored_plate",            &make_node<Bored_plate_part_node> },
    { "ring_wall",              &make_node<Ring_wall_part_node> },
    { "faces",                  &make_node<Faces_part_node> },
    { "weld",                   &make_node<Weld_part_node> },
    { "rock_piece",              &make_node<Rock_piece_node> },
    { "stone",                   &make_node<Stone_node> },
    { "rock_shaft",              &make_node<Rock_shaft_node> },
    { "rock_face",               &make_node<Rock_face_node> },
    { "grid_solid",              &make_node<Grid_solid_node> },
    { "loft_lengths",            &make_node<Loft_lengths_node> },
    { "loft_slope",              &make_node<Loft_slope_node> },
    { "hex_lattice",             &make_node<Hex_lattice_node> },
    { "limit_rise",              &make_node<Limit_rise_node> },
    { "trunk",                   &make_node<Trunk_node> },
    { "stem",                    &make_node<Stem_node> },
    { "tube",                    &make_node<Tube_node> },
    { "limb",                    &make_node<Limb_node> },
    { "foliage_clump",           &make_node<Foliage_clump_node> },
    { "foliage_tier",            &make_node<Foliage_tier_node> },
    { "leaf",                    &make_node<Leaf_node> },
    { "leaf_shell",              &make_node<Leaf_shell_node> },
    { "leaf_arc",                &make_node<Leaf_arc_node> },
    { "ribbon",                  &make_node<Ribbon_node> },
    { "frond",                   &make_node<Frond_node> },
    { "pointed_leaf",            &make_node<Pointed_leaf_node> },
    { "wind_branch",             &make_node<Wind_branch_node> },
    { "leaf_coordinate",         &make_node<Leaf_coordinate_node> },
    { "region_rectangle",       &make_node<Region_rectangle_node> },
    { "region_circle",          &make_node<Region_circle_node> },
    { "region_ellipse",         &make_node<Region_ellipse_node> },
    { "region_slot",            &make_node<Region_slot_node> },
    { "region_polygon",         &make_node<Region_polygon_node> },
    { "region_from_profile",    &make_node<Region_from_profile_node> },
    { "region_from_curve",      nullptr },  // binds a scene curve
    { "region_boolean",         &make_node<Region_boolean_node> },
    { "region_offset",          &make_node<Region_offset_node> },
    { "region_fillet",          &make_node<Region_fillet_node> },
    { "region_transform",       &make_node<Region_transform_node> },
    { "region_simplify",        &make_node<Region_simplify_node> },
    { "extrude_region",         &make_node<Extrude_region_node> },
    { "region_to_sdf2d",        &make_node<Region_to_sdf2d_node> },
    { "transform_part",         [](App_context&) -> Node { return std::make_shared<Transform_node>(Geometry_pin_key::part); } },
    { "repeat_part",            [](App_context&) -> Node { return std::make_shared<Repeat_node>(Geometry_pin_key::part); } },
    { "part_to_geometry",       &make_node<Part_to_geometry_node> },
    { "geometry_part",          &make_node<Geometry_part_node> },
    { "kit_map",                &make_node<Kit_map_node> },
    { "shape_output",           &make_node<Shape_output_node> },
    { "connector",              &make_node<Connector_node> },
    { "handle",                 &make_node<Handle_node> },
    { "supply",                 &make_node<Supply_node> },
    { "map_property",           &make_node<Map_property_node> },
    { "detail_count",           &make_node<Detail_count_node> },
    { "check",                  &make_node<Check_node> },
    { "light_frame",            &make_node<Light_frame_node> },
    { "agent",                  &make_node<Agent_node> },
    { "detail",                 &make_node<Detail_node> },
    { "float",                  &make_node<Float_value_node> },
    { "integer",                &make_node<Integer_value_node> },
    { "vector",                 &make_node<Vector_value_node> },
    { "components",             &make_node<Components_node> },
    { "bool",                   &make_node<Bool_value_node> },
    { "material",               nullptr },
    { "math",                   &make_node<Math_node> },
    { "expression",             &make_node<Expression_node> },
    { c_formulas_node_type,     &make_node<Formulas_node> },
    { c_point_at_node_type,     &make_node<Point_at_node> },
    { "compare",                &make_node<Compare_node> },
    { "tag_faces",              &make_node<Tag_faces_node> },
    { "bevel_edges",            &make_node<Bevel_edges_node> },
    { "inset_faces",            &make_node<Inset_faces_node> },
    { "delete_faces",           &make_node<Delete_faces_node> },
    { "extrude_faces",          &make_node<Extrude_faces_node> },
    { "set_material",           &make_node<Set_material_node> },
    { "set_crease",             &make_node<Set_crease_node> },
    { "shell",                  &make_node<Shell_node> },
    { "mirror",                 &make_node<Mirror_node> },
    { "bend",                   &make_deform_node<erhe::geometry::operation::Deform_mode::bend>  },
    { "twist",                  &make_deform_node<erhe::geometry::operation::Deform_mode::twist> },
    { "taper",                  &make_deform_node<erhe::geometry::operation::Deform_mode::taper> },
    { "decimate",               &make_node<Decimate_node> },
    { "select_all",             &make_node<Select_all_node> },
    { "select_tag",             &make_node<Select_tag_node> },
    { "select_normal",          &make_node<Select_normal_node> },
    { "select_slope",           &make_node<Select_slope_node> },
    { "select_sharp",           &make_node<Select_sharp_node> },
    { "select_boundary",        &make_node<Select_boundary_node> },
    { "select_between",         &make_node<Select_between_node> },
    { "select_outline",         &make_node<Select_outline_node> },
    { "select_combine",         &make_node<Select_combine_node> },
    { "mesh_measure",           &make_node<Mesh_measure_node> },
    { "mesh_clearance",         &make_node<Mesh_clearance_node> },
    { "random",                 &make_node<Random_node> },
    { "frame",                  &make_node<Frame_node> },
    { "passthrough",            &make_node<Passthrough_node> },
    { "output",                 nullptr },
    { "group_input",            &make_context_node<Group_input_node> },
    { "group_output",           &make_node<Group_output_node> },
    { c_group_node_type,        &make_context_node<Group_node> },
    { c_for_each_part_node_type,  [](App_context& context) -> Node { return std::make_shared<Group_node>(context, Group_run::for_each_index); } },
    { c_for_each_index_node_type, &make_node<For_each_index_node> },
    { c_handle_distance_type_name, &make_context_node<Handle_distance_node> },
    { c_handle_angle_type_name, &make_context_node<Handle_angle_node> },
    { c_handle_point_type_name, &make_context_node<Handle_point_node> },
    { c_schematic_piece_type_name, nullptr }, // Scene_schematic makes it
    { "sdf_raymarch",           nullptr },
    { "sdf_function_output",    nullptr },
    { "sdf2d_from_curve",       nullptr },  // binds a scene curve
    { "sdf_grid_sphere",        ERHE_VOXEL_NODE(Sdf_sphere_node) },
    { "sdf_grid_capsule",       ERHE_VOXEL_NODE(Sdf_capsule_node) },
    { "sdf_grid_from_mesh",     ERHE_VOXEL_NODE(Sdf_from_geometry_node) },
    { "sdf_grid_to_mesh",       ERHE_VOXEL_NODE(Sdf_to_geometry_node) },
    { "sdf_grid_boolean",       ERHE_VOXEL_NODE(Sdf_boolean_node) },
    { "sdf_grid_offset",        ERHE_VOXEL_NODE(Sdf_offset_node) },
    { "sdf_grid_smooth",        ERHE_VOXEL_NODE(Sdf_smooth_node) },
    { "sdf_grid_from_function", nullptr },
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

// Per-type switch types ("switch_float" ... "switch_selection").
[[nodiscard]] auto find_switch_type(const std::string_view type_name) -> const Switch_node::Type_info*
{
    for (const Switch_node::Type_info& info : Switch_node::c_type_infos) {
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
        (find_switch_type(type_name) != nullptr) ||
        (erhe::sdf::find_sdf_function_descriptor(type_name) != nullptr);
}

auto get_geometry_graph_node_types() -> std::vector<std::string_view>
{
    std::vector<std::string_view> names;
    for (const Node_type& type : c_node_types) {
        names.push_back(type.name);
    }
    for (const Switch_node::Type_info& info : Switch_node::c_type_infos) {
        names.push_back(info.type_name);
    }
    return names;
}

auto get_graph_mesh_kind() -> const Geometry_graph_kind&
{
    static constexpr Geometry_graph_kind s_kind{.name = "geometry graph", .offers = [](const std::string_view type_name) {
        return (type_name != c_schematic_piece_type_name) && !is_schematic_handle_type(type_name);
    }};
    return s_kind;
}

auto make_geometry_graph_node(App_context& context, const std::string& type_name) -> std::shared_ptr<Geometry_graph_node>
{
    std::string refusal;
    return make_geometry_graph_node(context, get_graph_mesh_kind(), type_name, refusal);
}

auto make_geometry_graph_node(
    App_context&               context,
    const Geometry_graph_kind& kind,
    const std::string&         type_name,
    std::string&               out_refusal
) -> std::shared_ptr<Geometry_graph_node>
{
    if (is_geometry_graph_node_type(type_name) && !kind.offers(type_name)) {
        out_refusal = fmt::format("a {} takes no '{}' node", kind.name, type_name);
        return {};
    }
    std::shared_ptr<Geometry_graph_node> node{};
    if (const Node_type* const type = find_node_type(type_name); type != nullptr) {
        if (type->make != nullptr) {
            node = type->make(context);
        } else if (context.geometry_graph_services != nullptr) {
            node = context.geometry_graph_services->make_node(type_name);
        }
    } else if (const Conway_node::Operation_info* const info = find_conway_type(type_name); info != nullptr) {
        node = std::make_shared<Conway_node>(info->operation);
    } else if (const Switch_node::Type_info* const switch_info = find_switch_type(type_name); switch_info != nullptr) {
        node = std::make_shared<Switch_node>(*switch_info);
    } else if (const erhe::sdf::Sdf_function_descriptor* const descriptor = erhe::sdf::find_sdf_function_descriptor(type_name); descriptor != nullptr) {
        node = std::make_shared<Sdf_function_node>(*descriptor); // one type per erhe::sdf descriptor, named by it
    }
    if (node) {
        node->set_factory_type_name(type_name); // used by graph serialization to recreate the node
    } else {
        out_refusal = fmt::format("Unknown {} node type: {}", kind.name, type_name);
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

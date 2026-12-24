#pragma once

#include <nlohmann/json_fwd.hpp>

#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class App_context;
class Embedded_group_table;
class Geometry_graph_node;

// Creates a geometry graph node from its factory type name (the names
// used by graph serialization and the MCP geometry_graph_add_node tool):
// box, sphere, torus, cone, disc, subdivide, conway_<operator> (one type
// per Conway operator, see Conway_node::c_operation_infos; plain "conway"
// is the legacy combo node kept for old graph files), transform,
// triangulate, normalize, reverse, repair, distribute, instance,
// realize, join, boolean, float, integer, vector, math, passthrough,
// output, group_input, group_output, group. When ERHE_VOXEL_LIBRARY=openvdb
// also: sdf_sphere, sdf_capsule, voxelize, sdf_mesh, sdf_boolean,
// sdf_offset, sdf_smooth, sdf_rasterize. In every configuration also one type per
// erhe::sdf function descriptor, named by the descriptor (sdf3d_sphere, ...).
//
// Shared by Geometry_graph_window (toolbar, load) and Group_node
// (loading group assets into a private subgraph). Returns nullptr for
// unknown type names; the factory type name is set on the created node.
[[nodiscard]] auto make_geometry_graph_node(App_context& context, const std::string& type_name) -> std::shared_ptr<Geometry_graph_node>;

// What one kind of graph offers of the factory's node types.
class Geometry_graph_kind
{
public:
    std::string_view name; // in a refusal: "geometry graph"
    bool           (*offers)(std::string_view type_name);
};

// The type of the piece nodes a schematic makes (Schematic_piece_node); no kind offers it.
inline constexpr std::string_view c_schematic_piece_type_name{"schematic_piece"};

// The kind of a Graph Mesh; the functions here that name no kind make its nodes.
[[nodiscard]] auto get_graph_mesh_kind() -> const Geometry_graph_kind&;

// As above for a graph of that kind. Null with out_refusal, which names the type, when the factory does not know the
// type or the kind does not offer it.
[[nodiscard]] auto make_geometry_graph_node(
    App_context&               context,
    const Geometry_graph_kind& kind,
    const std::string&         type_name,
    std::string&               out_refusal
) -> std::shared_ptr<Geometry_graph_node>;

// Whether the factory owns that type name, also for a node this build leaves out; no group entry takes it.
[[nodiscard]] auto is_geometry_graph_node_type(std::string_view type_name) -> bool;

// The type names the factory knows but those of a table elsewhere: the Conway operators and the sdf functions.
[[nodiscard]] auto get_geometry_graph_node_types() -> std::vector<std::string_view>;

// As above for a graph that owns a group table: the name of an entry makes an instance of it.
[[nodiscard]] auto make_geometry_graph_node(App_context& context, const Embedded_group_table& groups, const std::string& type_name) -> std::shared_ptr<Geometry_graph_node>;

// As above for a node a graph JSON holds: an unknown type saved with an interface makes a failed
// Group_node, which takes its saved pins and values in read_parameters().
[[nodiscard]] auto make_saved_geometry_graph_node(
    App_context&                context,
    const Embedded_group_table& groups,
    const std::string&          type_name,
    const nlohmann::json&       saved_parameters
) -> std::shared_ptr<Geometry_graph_node>;

}

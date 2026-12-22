#pragma once

#include "geometry_graph/geometry_graph_operations.hpp"
#include "graph_editor/embedded_group.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace editor {

class App_context;
class Geometry_graph_level;
class Geometry_graph_node;
class Geometry_graph_window;
class Group_node;

// Group Selected and Ungroup (doc/editor/geometry_nodes.md "Group Selected and Ungroup"). Main thread.

// "Ball" and "Ball 3" give "Ball 2", or the first number no entry of the table has.
[[nodiscard]] auto make_unique_group_label(const std::string& label, const Embedded_group_table& table) -> std::string;

// What the action does to the level once nothing refuses it.
class Geometry_node_replacement
{
public:
    std::string                                       description;
    std::vector<std::shared_ptr<Geometry_graph_node>> removed;
    std::vector<std::shared_ptr<Geometry_graph_node>> added;
    std::vector<Geometry_graph_link_record>           links;  // as Geometry_graph_replace_nodes_operation takes them
    Embedded_group_table                              groups; // of the level afterwards
    std::vector<std::shared_ptr<Geometry_graph_node>> left_out; // selected nodes that stay in the level
};

// Both change nothing and return the refusal, else empty. window tells the positions and sizes of nodes.

// A new entry of the selected nodes, and an instance of it in their place. label may be empty.
[[nodiscard]] auto plan_group_selected(
    App_context&                                             context,
    Geometry_graph_window&                                   window,
    const Geometry_graph_level&                              level,
    const std::vector<std::shared_ptr<Geometry_graph_node>>& selected,
    const std::string&                                       label,
    Geometry_node_replacement&                               out_replacement
) -> std::string;

// The nodes of the group in the place of its instance.
[[nodiscard]] auto plan_ungroup(
    App_context&                       context,
    Geometry_graph_window&             window,
    const Geometry_graph_level&        level,
    const std::shared_ptr<Group_node>& group,
    Geometry_node_replacement&         out_replacement
) -> std::string;

} // namespace editor

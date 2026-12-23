#pragma once

#include "geometry_graph/geometry_graph_operations.hpp"
#include "graph_editor/embedded_group.hpp"

#include <imgui/imgui.h>

#include <cstddef>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace editor {

class App_context;
class Geometry_graph;
class Geometry_graph_node;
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

// What the plans read of the level.
class Geometry_grouping_level
{
public:
    class Place
    {
    public:
        ImVec2 position{0.0f, 0.0f};
        float  width   {0.0f}; // 0: not drawn yet
    };

    const std::vector<std::shared_ptr<Geometry_graph_node>>&         nodes;
    Geometry_graph&                                                  graph;
    Embedded_group_table                                             groups;     // without the unused ones
    std::function<std::optional<Place>(const Geometry_graph_node&)>  find_place; // unset for a node that no canvas has placed yet
};

// Both change nothing and return the refusal, else empty.

// A new entry of the selected nodes, and an instance of it in their place. label may be empty.
[[nodiscard]] auto plan_group_selected(
    App_context&                                             context,
    const Geometry_grouping_level&                           level,
    const std::vector<std::shared_ptr<Geometry_graph_node>>& selected,
    const std::string&                                       label,
    Geometry_node_replacement&                               out_replacement
) -> std::string;

// The nodes of the group in the place of its instance.
[[nodiscard]] auto plan_ungroup(
    App_context&                       context,
    const Geometry_grouping_level&     level,
    const std::shared_ptr<Group_node>& group,
    Geometry_node_replacement&         out_replacement
) -> std::string;

} // namespace editor

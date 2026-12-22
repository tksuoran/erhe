#pragma once

#include <cstddef>
#include <functional>
#include <memory>
#include <set>
#include <string>
#include <string_view>
#include <vector>

namespace editor {

class App_context;
class Embedded_group_table;
class Geometry_graph;
class Geometry_graph_node;
class Graph_mesh;
class Group_node;
enum class Unused_geometry_groups : unsigned int;

// The graph a window shows and an edit changes: that of a Graph Mesh, or the live subgraph of a group instance in it
// (doc/editor/geometry_nodes.md "Entered groups").
class Geometry_graph_level
{
public:
    explicit Geometry_graph_level(const std::shared_ptr<Graph_mesh>& graph_mesh, const std::shared_ptr<Group_node>& group = {});
    // The level a live node is in.
    explicit Geometry_graph_level(const Geometry_graph_node& node);

    [[nodiscard]] auto graph() const -> Geometry_graph&;
    [[nodiscard]] auto nodes() const -> std::vector<std::shared_ptr<Geometry_graph_node>>&;
    [[nodiscard]] auto get_graph_mesh() const -> const std::shared_ptr<Graph_mesh>&;
    [[nodiscard]] auto get_group     () const -> const std::shared_ptr<Group_node>&; // null: the graph of the Graph Mesh

    void insert_node(const std::shared_ptr<Geometry_graph_node>& node) const;
    void erase_node (const std::shared_ptr<Geometry_graph_node>& node) const; // nothing when the level has it not

    // The group file whose content names the entries of the level; null: they are in the table of the Graph Mesh.
    [[nodiscard]] auto get_file_group() const -> std::shared_ptr<Group_node>;
    // The entries the nodes of the level may name, those of unsaved edits in entered groups included.
    [[nodiscard]] auto make_groups(Unused_geometry_groups unused, Embedded_group_table& out_table) const -> std::string;
    // Keeps entries a new node brought; a group file holds those of its nodes alone.
    void store_groups(Embedded_group_table&& table) const;

    // The entries of the level's own table that it is inside of.
    [[nodiscard]] auto get_enclosing_entry_names() const -> std::set<std::string, std::less<>>;
    // Why a node of that type does not belong in the level; empty: it does.
    [[nodiscard]] auto refuse_node_type(std::string_view type_name) const -> std::string;
    // Why the nodes, which are in no graph yet, may not enter the level; empty: they may.
    [[nodiscard]] auto refuse_nodes(const std::vector<std::shared_ptr<Geometry_graph_node>>& nodes) const -> std::string;

private:
    std::shared_ptr<Graph_mesh> m_graph_mesh;
    std::shared_ptr<Group_node> m_group;
};

} // namespace editor

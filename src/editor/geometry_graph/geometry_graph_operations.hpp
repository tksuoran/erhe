#pragma once

#include "graph_editor/graph_operations.hpp"

#include "geometry_graph/geometry_graph_level.hpp"
#include "geometry_graph/geometry_group_file.hpp"
#include "geometry_graph/graph_mesh.hpp"

#include <cstddef>
#include <string_view>
#include <utility>
#include <vector>

namespace editor {

class Geometry_graph_node;
class Geometry_graph_window;
class Group_definition;
class Group_node;

// Binds the shared graph undo / redo operations to the geometry graph. The
// operation bodies live in graph_editor/graph_operations.hpp; distinct Traits
// give distinct instantiations, so the geometry and texture graphs no longer
// need identically-shaped copies kept apart by renaming.
class Geometry_graph_op_traits
{
public:
    using Window = Geometry_graph_window;
    using Asset  = Geometry_graph_level;
    using Node   = Geometry_graph_node;
    static constexpr const char* label = "Geometry graph";
};

using Geometry_graph_link_record                  = Graph_link_record<Geometry_graph_node>;
using Geometry_graph_node_insert_remove_operation = Graph_node_insert_remove_operation<Geometry_graph_op_traits>;
using Geometry_graph_parameter_operation          = Graph_parameter_operation<Geometry_graph_op_traits>;
using Geometry_graph_link_insert_remove_operation = Graph_link_insert_remove_operation<Geometry_graph_op_traits>;

// Applies the (possibly partial) parameters to the live node as one undo entry of the node's owner. A refused change
// is applied back; out_refusal names the reason.
[[nodiscard]] auto edit_geometry_graph_node_parameters(
    App_context&                                context,
    const std::shared_ptr<Geometry_graph_node>& node,
    const nlohmann::json&                       parameters,
    std::string&                                out_refusal
) -> Operation_outcome;

// Undoable change of the graph's display / ghost node designation (Houdini
// display / template flags; see Geometry_graph::set_display_node_id). One
// operation captures both ids before / after, so moving a badge from node A
// to node B (which implicitly un-badges A) is a single undo step. The graph's
// setters mark the scene-output nodes dirty, so a background re-bake follows
// each apply automatically.
class Geometry_graph_display_designation_operation : public Operation
{
public:
    Geometry_graph_display_designation_operation(
        const std::shared_ptr<Graph_mesh>& graph_mesh,
        const std::string_view             node_name,
        const std::size_t                  before_display_id,
        const std::size_t                  before_ghost_id,
        const std::size_t                  after_display_id,
        const std::size_t                  after_ghost_id
    )
        : m_graph_mesh       {graph_mesh}
        , m_before_display_id{before_display_id}
        , m_before_ghost_id  {before_ghost_id}
        , m_after_display_id {after_display_id}
        , m_after_ghost_id   {after_ghost_id}
    {
        set_description(fmt::format("Geometry graph set display/ghost flags at '{}'", node_name));
    }

    // Implements Operation
    void execute(App_context& context) override { apply(context, m_after_display_id,  m_after_ghost_id);  }
    void undo   (App_context& context) override { apply(context, m_before_display_id, m_before_ghost_id); }

private:
    void apply(App_context& context, std::size_t display_id, std::size_t ghost_id);

    std::shared_ptr<Graph_mesh> m_graph_mesh;
    std::size_t                 m_before_display_id;
    std::size_t                 m_before_ghost_id;
    std::size_t                 m_after_display_id;
    std::size_t                 m_after_ghost_id;
};

// Undoable change of what a group node is an instance of to an entry of its own (Embed, Make Unique).
class Geometry_graph_group_definition_operation : public Operation
{
public:
    Geometry_graph_group_definition_operation(
        std::string&&                                description,
        const std::shared_ptr<Geometry_graph_level>& level,
        const std::shared_ptr<Group_node>&           node,
        const std::shared_ptr<const Embedded_group>& entry
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    [[nodiscard]] auto drop_edits(const Edit_filter& filter) -> Dropped_edits override;

private:
    void apply(const Geometry_group_definition& definition, const std::shared_ptr<Group_definition>& group_definition);

    std::shared_ptr<Geometry_graph_level> m_level; // keeps the graph the node is in
    std::shared_ptr<Group_node>           m_node;
    Geometry_group_definition             m_before; // with the content of a file, which may be saved or gone at the undo
    std::shared_ptr<Group_definition>     m_group_before;
    std::string                           m_name_before; // the entry's label replaces a default name
    Geometry_group_definition             m_after;
    std::shared_ptr<Group_definition>     m_group_after; // what the undo steps after this one are about
};

// Undoable exchange of nodes of a level for others, with the links around them (Group Selected, Ungroup).
class Geometry_graph_replace_nodes_operation : public Operation
{
public:
    // links: those of the added nodes, and every link of each staying input pin that a removed or an added node feeds, in
    // the order the pin takes them.
    Geometry_graph_replace_nodes_operation(
        std::string&&                                       description,
        Geometry_graph_window&                              window,
        const std::shared_ptr<Geometry_graph_level>&        level,
        std::vector<std::shared_ptr<Geometry_graph_node>>&& removed,
        std::vector<std::shared_ptr<Geometry_graph_node>>&& added,
        std::vector<Geometry_graph_link_record>&&           links
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;
    [[nodiscard]] auto drop_edits(const Edit_filter& filter) -> Dropped_edits override;

private:
    void exchange();

    Geometry_graph_window&                            m_window;
    std::shared_ptr<Geometry_graph_level>             m_level;
    std::vector<std::shared_ptr<Geometry_graph_node>> m_present; // in the level
    std::vector<std::shared_ptr<Geometry_graph_node>> m_absent;
    std::vector<Geometry_graph_link_record>           m_links;   // of the state with the absent nodes
};

} // namespace editor

#pragma once

#include "graph_editor/graph_operations.hpp"

#include <cstddef>
#include <memory>
#include <string>
#include <vector>

namespace editor {

class Graph_texture;
class Texture_descriptor_node;
class Texture_graph_node;
class Texture_graph_window;

// Binds the shared graph undo / redo operations to the texture graph. The
// operation bodies live in graph_editor/graph_operations.hpp; distinct Traits
// give distinct instantiations, so the geometry and texture graphs no longer
// need identically-shaped copies kept apart by renaming.
class Texture_graph_op_traits
{
public:
    using Window = Texture_graph_window;
    using Asset  = Graph_texture;
    using Node   = Texture_graph_node;
    static constexpr const char* label = "Texture graph";
    // An edit cancels the owning asset's load compression request (D3).
    static void on_parameters_edited(Texture_graph_node& node);
};

using Texture_graph_link_record                  = Graph_link_record<Texture_graph_node>;
using Texture_graph_node_insert_remove_operation = Graph_node_insert_remove_operation<Texture_graph_op_traits>;
using Texture_graph_parameter_operation          = Graph_parameter_operation<Texture_graph_op_traits>;
using Texture_graph_link_insert_remove_operation = Graph_link_insert_remove_operation<Texture_graph_op_traits>;

// Undoable change of a generic node's arity (doc/editor/texture_graph.md "Ports that grow"): the
// node's links are removed, its pins rebuilt, and each link whose pin the new arity keeps is
// connected again at that pin's new slot. Undo restores the arity, the parameters and every link.
class Texture_graph_arity_operation : public Operation
{
public:
    Texture_graph_arity_operation(
        Texture_graph_window&                           window,
        const std::shared_ptr<Graph_texture>&           asset,
        const std::shared_ptr<Texture_descriptor_node>& node,
        std::size_t                                     arity
    );

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    [[nodiscard]] auto capture_links() const -> std::vector<Texture_graph_link_record>;
    void disconnect_links(const std::vector<Texture_graph_link_record>& links);
    void connect_links   (const std::vector<Texture_graph_link_record>& links);

    Texture_graph_window&                    m_window;
    std::shared_ptr<Graph_texture>           m_asset;
    std::shared_ptr<Texture_descriptor_node> m_node;
    std::size_t                              m_before_arity{1};
    std::size_t                              m_after_arity {1};
    std::string                              m_before_parameters;
    std::vector<Texture_graph_link_record>   m_before_links;
};

} // namespace editor

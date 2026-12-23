#pragma once

#include <memory>
#include <string>

namespace erhe { class Item_base; }

namespace editor {

class Geometry_graph_node;
class Operation;

// Shows what a change of a node's parameters does beyond the graph while a gesture runs. The node has the new values already.
class IParameter_preview
{
public:
    virtual ~IParameter_preview() noexcept = default;

    virtual void step(const std::shared_ptr<Geometry_graph_node>& node) = 0;
    // The state before the gesture is back; the node's parameters stand, for the caller's undo entry or taken back by it.
    virtual void end(const std::shared_ptr<Geometry_graph_node>& node) = 0;
    // end(), and the undo entry of the change.
    virtual void commit(const std::shared_ptr<Geometry_graph_node>& node, std::string&& before_parameters, std::string&& after_parameters) = 0;
};

// What a node of a geometry graph asks of the asset that holds the graph (doc/editor/geometry_nodes.md "Graph owners").
class IGeometry_graph_owner
{
public:
    virtual ~IGeometry_graph_owner() noexcept = default;

    // The asset; its host is the host of the nodes.
    [[nodiscard]] virtual auto get_owner_item() const -> const erhe::Item_base& = 0;
    // The undo entry of a parameter change of a live node, whose new values the node has already.
    [[nodiscard]] virtual auto make_parameter_operation(
        const std::shared_ptr<Geometry_graph_node>& node,
        std::string&&                               before_parameters,
        std::string&&                               after_parameters
    ) -> std::shared_ptr<Operation> = 0;
    // A clean node became dirty: an owner that evaluates only what changed keeps it. On the thread that changed the node.
    virtual void note_dirty(Geometry_graph_node&) {}
    // Null: a parameter change shows in the graph alone until it is recorded.
    [[nodiscard]] virtual auto get_parameter_preview() -> IParameter_preview* { return nullptr; }
};

} // namespace editor

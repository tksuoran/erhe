#pragma once

#include <memory>
#include <string>

namespace erhe { class Item_base; }

namespace editor {

class Geometry_graph_node;
class Operation;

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
};

} // namespace editor

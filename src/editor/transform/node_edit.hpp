#pragma once

#include "erhe_scene/trs_transform.hpp"
#include "erhe_scene/xform_op.hpp"

#include <memory>
#include <optional>
#include <vector>

namespace erhe::property { class Dependency_property; }
namespace erhe::scene    { class Xformable; using Node = Xformable; }

namespace editor {

class App_context;
class Node_transform_operation;

// Where an edit that writes a node's transform live began (doc/editor/transform.md "Edits at a pose").
class Node_edit_start
{
public:
    std::shared_ptr<erhe::scene::Node>         node;
    erhe::scene::Trs_transform                 parent_from_node_before;   // what showed: the pose while the node has one
    erhe::scene::Trs_transform                 authored_from_node_before; // equal to the one above without a pose
    std::optional<erhe::scene::Xform_op_stack> xform_op_stack_before;     // the authored stack (M8)
    bool                                       is_posed   {false};        // the node showed a pose
    bool                                       has_adopted{false};        // the edit took the layer off; end or give-up clears this
};

class Node_edit_end
{
public:
    std::shared_ptr<Node_transform_operation>               operation;         // null for a posed node the edit did not change
    std::vector<const erhe::property::Dependency_property*> components;        // the transform properties the edit changed
    bool                                                    is_changed{false};
};

void capture_node_edit(const std::shared_ptr<erhe::scene::Node>& node, Node_edit_start& out_start);

// The node keeps what it shows and follows the writes of the edit; call again before a later step, since a seek poses the node anew.
void adopt_node_pose(App_context& context, Node_edit_start& start);

[[nodiscard]] auto is_node_edit_changed(const Node_edit_start& start) -> bool;

// The node ends with the components the edit changed; the others get their authored value and pose back.
[[nodiscard]] auto end_node_edit(App_context& context, Node_edit_start& start) -> Node_edit_end;

// The authored transform and the pose come back.
void give_up_node_edit(App_context& context, Node_edit_start& start);

// Translation, rotation and scale.
[[nodiscard]] auto get_transform_properties() -> const std::vector<const erhe::property::Dependency_property*>&;

// The ones that differ by more than the rounding of a matrix round trip; skew is no property, so a changed skew names all three.
[[nodiscard]] auto get_changed_transform_properties(
    const erhe::scene::Trs_transform& before,
    const erhe::scene::Trs_transform& after
) -> std::vector<const erhe::property::Dependency_property*>;

// `target` with the named components of `source`, and its skew when all three are named.
[[nodiscard]] auto with_transform_properties(
    const erhe::scene::Trs_transform&                              target,
    const erhe::scene::Trs_transform&                              source,
    const std::vector<const erhe::property::Dependency_property*>& properties
) -> erhe::scene::Trs_transform;

}

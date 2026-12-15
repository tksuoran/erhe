#pragma once

#include "animation/pose_adoption.hpp"
#include "operations/operation.hpp"

#include "erhe_scene/node.hpp"
#include "erhe_scene/xform_op.hpp"

#include <memory>
#include <optional>

namespace erhe        { class Hierarchy; }
namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

// What the first execute() does with the node.
enum class Node_transform_first_execute : unsigned int {
    // Writes parent_from_node_after.
    apply       = 0,
    // The simulation left the node at parent_from_node_after (a kept physics play): records without writing.
    record_only = 1
};

class Node_transform_operation : public Operation
{
public:
    class Parameters
    {
    public:
        std::shared_ptr<erhe::scene::Node> node{};
        // TRS components, not a matrix: re-decomposing a matrix picks one of
        // the two quaternions of a rotation, and a Trs_transform keeps the one
        // the edit wrote.
        erhe::scene::Trs_transform         parent_from_node_before{};
        erhe::scene::Trs_transform         parent_from_node_after{};
        // The node's authored xformOp stack as it was next to
        // parent_from_node_before (no value when the node has no stack).
        // Undo restores it verbatim, so a stack the edit collapsed comes
        // back whole.
        std::optional<erhe::scene::Xform_op_stack> xform_op_stack_before{};
        float                              time_duration{0.0f};
        Node_transform_first_execute       first_execute{Node_transform_first_execute::apply};
        // record_only: the node's stack next to parent_from_node_after, taken
        // when the play ended (no value when the node has no stack).
        std::optional<erhe::scene::Xform_op_stack> xform_op_stack_after{};
        // What an edit that wrote the node live adopted, and parent_from_node_before is then the authored transform.
        // Without a value the first execute adopts the pose the node shows (doc/editor/editor.md "Adopting a pose").
        std::optional<Pose_adoption> pose_adoption{};
    };

    explicit Node_transform_operation(const Parameters& parameters);

    // Implements Operation
    void execute(App_context& context) override;
    void undo   (App_context& context) override;

private:
    void adopt_shown_pose(App_context& context);

    Parameters m_parameters;
    // The stack the first execute() produced, recorded so that redo restores
    // it instead of running the write-back a second time.
    std::optional<erhe::scene::Xform_op_stack> m_xform_op_stack_after;
    bool                                       m_xform_op_stack_after_recorded{false};
};

}

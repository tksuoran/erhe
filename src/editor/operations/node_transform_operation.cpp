#include "operations/node_transform_operation.hpp"

#include "app_context.hpp"
#include "editor_log.hpp"
#include "app_message_bus.hpp"
#include "renderers/indirect_diffuse.hpp"
#include "time.hpp"
#include "transform/node_edit.hpp"

#include "erhe_log/log_glm.hpp"

namespace editor {

Node_transform_operation::Node_transform_operation(const Parameters& parameters)
    : m_parameters{parameters}
{
    set_description(
        fmt::format(
            "[{}] Trs_transform {} translate before = {}, translate after = {}",
            get_serial(),
            m_parameters.node->get_name(),
            m_parameters.parent_from_node_before.get_translation(),
            m_parameters.parent_from_node_after.get_translation()
        )
    );
}

void Node_transform_operation::adopt_shown_pose(App_context& context)
{
    const erhe::scene::Node& node = *m_parameters.node;
    if (m_parameters.pose_adoption.has_value() || !node.is_local_transform_animated()) {
        return;
    }
    m_parameters.parent_from_node_before = node.authored_parent_from_node_transform();
    m_parameters.xform_op_stack_before   = node.copy_xform_op_stack();
    m_parameters.pose_adoption           = find_pose_adoption(context, m_parameters.node, get_transform_properties());
}

void Node_transform_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute {}", describe());
    const erhe::scene::Trs_transform shown_before = m_parameters.parent_from_node_before;
    if (m_parameters.first_execute == Node_transform_first_execute::apply) {
        adopt_shown_pose(context);
    }
    if (m_parameters.pose_adoption.has_value()) {
        m_parameters.pose_adoption->drop(context);
    }
    if (m_parameters.time_duration == 0.0f) {
        if (m_xform_op_stack_after_recorded) {
            // Redo: restore the recorded transform and stack verbatim.
            m_parameters.node->restore_local_transform(m_parameters.parent_from_node_after, m_xform_op_stack_after);
        } else if (m_parameters.first_execute == Node_transform_first_execute::record_only) {
            m_xform_op_stack_after          = m_parameters.xform_op_stack_after;
            m_xform_op_stack_after_recorded = true;
            // The play ends here: its pose is committed.
            announce_committed_node_transform(*context.app_message_bus, *m_parameters.node);
            return;
        } else {
            m_parameters.node->set_parent_from_node(m_parameters.parent_from_node_after);
            m_xform_op_stack_after          = m_parameters.node->copy_xform_op_stack();
            m_xform_op_stack_after_recorded = true;
        }
        context.app_message_bus->node_touched.send_message(
            Node_touched_message{
                .source = Node_touch_source::operation_stack,
                .node   = m_parameters.node.get()
            }
        );
        announce_committed_node_transform(*context.app_message_bus, *m_parameters.node);
    } else {
        context.time->begin_transform_animation(
            m_parameters.node,
            shown_before,
            m_parameters.parent_from_node_after,
            m_parameters.time_duration
        );
    }
}

void Node_transform_operation::undo(App_context& context)
{
    log_operations->trace("Op Undo {}", describe());
    m_parameters.node->restore_local_transform(m_parameters.parent_from_node_before, m_parameters.xform_op_stack_before);
    if (m_parameters.pose_adoption.has_value()) {
        m_parameters.pose_adoption->show(context);
    }
    context.app_message_bus->node_touched.send_message(
        Node_touched_message{
            .source = Node_touch_source::operation_stack,
            .node   = m_parameters.node.get()
        }
    );
    announce_committed_node_transform(*context.app_message_bus, *m_parameters.node);
}

}

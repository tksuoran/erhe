#include "operations/pose_adoption_operation.hpp"

#include "app_context.hpp"
#include "app_message_bus.hpp"
#include "editor_log.hpp"

#include "erhe_item/item.hpp"
#include "erhe_scene/node.hpp"

#include <fmt/format.h>

#include <memory>
#include <utility>

namespace editor {

Pose_adoption_operation::Pose_adoption_operation(std::vector<Pose_adoption>&& adoptions)
    : m_adoptions{std::move(adoptions)}
{
    set_description(fmt::format("[{}] Adopt the pose of {} items", get_serial(), m_adoptions.size()));
}

void Pose_adoption_operation::execute(App_context& context)
{
    log_operations->trace("Op Execute {}", describe());
    for (const Pose_adoption& adoption : m_adoptions) {
        adoption.drop(context);
    }
    announce(context);
}

void Pose_adoption_operation::undo(App_context& context)
{
    log_operations->trace("Op Undo {}", describe());
    for (const Pose_adoption& adoption : m_adoptions) {
        adoption.show(context);
    }
    announce(context);
}

void Pose_adoption_operation::announce(App_context& context) const
{
    for (const Pose_adoption& adoption : m_adoptions) {
        const std::shared_ptr<erhe::scene::Node> node = std::dynamic_pointer_cast<erhe::scene::Node>(adoption.get_item());
        if (node) {
            context.app_message_bus->node_touched.send_message(
                Node_touched_message{.source = Node_touch_source::operation_stack, .node = node.get()}
            );
        }
    }
}

}

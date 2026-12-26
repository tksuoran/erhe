#include "operations/scene_content_ready_operation.hpp"

#include "app_context.hpp"
#include "app_message.hpp"
#include "app_message_bus.hpp"

#include <fmt/format.h>

namespace editor {

Scene_content_ready_operation::Scene_content_ready_operation(std::shared_ptr<Scene_root> scene_root)
    : m_scene_root{scene_root}
{
    set_description(fmt::format("[{}] Scene_content_ready", get_serial()));
}

Scene_content_ready_operation::~Scene_content_ready_operation() noexcept = default;

void Scene_content_ready_operation::execute(App_context& context)
{
    const std::shared_ptr<Scene_root> scene_root = m_scene_root.lock();
    if (scene_root) {
        context.app_message_bus->scene_content_ready.send_message(Scene_content_ready_message{scene_root});
    }
}

void Scene_content_ready_operation::undo(App_context&)
{
}

} // namespace editor

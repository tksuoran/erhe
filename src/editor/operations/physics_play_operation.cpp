#include "operations/physics_play_operation.hpp"

#include "scene/node_physics_system.hpp"
#include "scene/scene_root.hpp"

#include "erhe_scene/scene.hpp"

#include <fmt/format.h>

namespace editor {

Physics_play_operation::Physics_play_operation(const std::shared_ptr<Scene_root>& scene_root, Parameters&& parameters)
    : Compound_operation{std::move(parameters)}
    , m_scene_root      {scene_root}
{
    set_description(fmt::format("[{}] Physics play {}", get_serial(), scene_root->get_name()));
}

void Physics_play_operation::execute(App_context& context)
{
    Compound_operation::execute(context);
    if (!m_recorded) {
        m_recorded = true;
        return;
    }
    place_bodies();
}

void Physics_play_operation::undo(App_context& context)
{
    Compound_operation::undo(context);
    place_bodies();
}

void Physics_play_operation::place_bodies()
{
    const std::shared_ptr<Scene_root> scene_root = m_scene_root.lock();
    if (!scene_root) {
        return;
    }
    // Each node's own operation placed its body before the nodes above and below it were all written.
    scene_root->get_scene().update_node_transforms();
    scene_root->get_node_physics_system().place_bodies_at_rest();
}

}

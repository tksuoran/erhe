#include "renderers/indirect_light_change_tracker.hpp"

#include "app_message_bus.hpp"

#include "erhe_utility/thread_roles.hpp"

namespace editor {

// A live transform touch (a drag) changes the visibility but keeps blending the history; the committed transform
// comes as Scene_lighting_changed_message.
Indirect_light_change_tracker::Indirect_light_change_tracker(App_message_bus& app_message_bus)
{
    m_node_touched_subscription = app_message_bus.node_touched.subscribe(
        [this](Node_touched_message&) { add(Indirect_light_changes{.geometry = true}); }
    );
    m_mesh_geometry_changed_subscription = app_message_bus.mesh_geometry_changed.subscribe(
        [this](Mesh_geometry_changed_message&) { add(Indirect_light_changes{.light_transport = true, .geometry = true}); }
    );
    m_items_removed_subscription = app_message_bus.items_removed.subscribe(
        [this](Items_removed_message&) { add(Indirect_light_changes{.light_transport = true, .geometry = true}); }
    );
    m_scene_lighting_changed_subscription = app_message_bus.scene_lighting_changed.subscribe(
        [this](Scene_lighting_changed_message&) { add(Indirect_light_changes{.light_transport = true}); }
    );
}

void Indirect_light_change_tracker::add(const Indirect_light_changes& changes)
{
    erhe::utility::Thread_roles::assert_main_thread();
    m_changes.add(changes);
}

auto Indirect_light_change_tracker::take() -> Indirect_light_changes
{
    erhe::utility::Thread_roles::assert_main_thread();
    return m_changes.take();
}

} // namespace editor

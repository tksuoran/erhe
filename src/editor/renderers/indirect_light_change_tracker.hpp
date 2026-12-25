#pragma once

#include "app_message.hpp"
#include "renderers/indirect_light_changes.hpp"

#include "erhe_message_bus/message_bus.hpp"

namespace editor {

class App_message_bus;

// Collects the change messages on the main thread; Frame_packet carries them to the render phase of the frame whose
// scene copies have the changes (doc/editor/ddgi.md "History reset").
class Indirect_light_change_tracker
{
public:
    explicit Indirect_light_change_tracker(App_message_bus& app_message_bus);

    // Prepare phase, before the frame's scene copies are made: a change that comes later is the next frame's.
    [[nodiscard]] auto take() -> Indirect_light_changes;

private:
    void add(const Indirect_light_changes& changes);

    Indirect_light_changes                                          m_changes; // main thread
    erhe::message_bus::Subscription<Node_touched_message>           m_node_touched_subscription;
    erhe::message_bus::Subscription<Mesh_geometry_changed_message>  m_mesh_geometry_changed_subscription;
    erhe::message_bus::Subscription<Items_removed_message>          m_items_removed_subscription;
    erhe::message_bus::Subscription<Scene_lighting_changed_message> m_scene_lighting_changed_subscription;
};

} // namespace editor

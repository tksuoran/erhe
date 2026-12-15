#pragma once

#include "scene/animation_physics_exclusivity.hpp"

#include "erhe_profile/profile.hpp"
#include "erhe_scene/node_system.hpp"

#include <mutex>
#include <string>
#include <vector>

namespace editor {

class App_context;
class App_message_bus;
class Scene_root;

// The scene's nodes that are animated and physics-bound, which keep it from playing (doc/editor/physics.md "Conflicts in loaded data").
// The change sites mark the list stale; the next message bus update scans once for all of them.
class Scene_exclusivity : public erhe::scene::INode_system
{
public:
    Scene_exclusivity(Scene_root& scene_root, App_message_bus* app_message_bus);
    ~Scene_exclusivity() noexcept override;

    // Implements INode_system
    void on_node_registered    (erhe::scene::Node& node) override;
    void on_node_unregistered  (erhe::scene::Node& node) override;
    void on_values_changed     (erhe::scene::Node& node, const erhe::property::Dependency_property& property) override;
    void on_node_active_changed(erhe::scene::Node& node) override;

    // Any thread: an animation came, went or changed its channels, or a prim moved in the tree.
    void mark_stale();
    // Asks for the scan a stale list waits for: the scene was registered.
    void request_update();

    // Main thread, outside the scene's locks.
    void on_update_requested(App_context& context); // Scene_exclusivity_message
    void update (App_context& context); // scans a stale list
    void refresh(App_context& context); // scans whatever the list says: a play's start

    // Main thread; as of the last scan.
    [[nodiscard]] auto get_conflicts() const -> const std::vector<Node_conflict>&;
    // Why the conflicts keep the scene from playing, or nullptr; valid until the next scan.
    [[nodiscard]] auto get_play_refusal() const -> const char*;

private:
    void on_binding_may_have_changed(const erhe::scene::Node& node);
    void report(App_context& context, const std::vector<Node_conflict>& previous) const;
    void report_expression_channels(Animation_span animations);

    Scene_root&                            m_scene_root;
    App_message_bus*                       m_app_message_bus{nullptr};
    mutable ERHE_PROFILE_MUTEX(std::mutex, m_mutex); // the two flags: nodes register on load workers
    bool                                   m_stale           {false};
    bool                                   m_update_requested{false};
    std::vector<Node_conflict>             m_conflicts;
    std::string                            m_play_refusal;
    std::vector<Expression_channel>        m_expression_channels; // as of the last scan; each was named in the log
};

} // namespace editor

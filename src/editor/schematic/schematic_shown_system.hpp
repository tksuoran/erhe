#pragma once

#include "erhe_profile/profile.hpp"
#include "erhe_scene/node_system.hpp"

#include <mutex>
#include <unordered_set>

namespace editor {

// Reports a change of the computed default of Schematic.shown through the property system when what it is computed from
// changes: the node's kit record or foliage flag, its parent, or the layout values of its parent.
class Schematic_shown_system : public erhe::scene::INode_system
{
public:
    Schematic_shown_system();
    ~Schematic_shown_system() noexcept override;

    // Implements INode_system
    void on_node_registered    (erhe::scene::Node& node) override;
    void on_node_unregistered  (erhe::scene::Node& node) override;
    void on_values_changed     (erhe::scene::Node& node, const erhe::property::Dependency_property& property) override;
    void on_node_active_changed(erhe::scene::Node& node) override;

    // The node's foliage flag, or its parent within the scene, changed; Scene_root forwards both here.
    void refresh(erhe::scene::Node& node);

private:
    enum class Default_change : unsigned int {
        none = 0,
        changed
    };
    [[nodiscard]] auto store_default(const erhe::scene::Node& node, bool shown) -> Default_change;

    ERHE_PROFILE_MUTEX(std::mutex, m_mutex); // load workers register nodes
    std::unordered_set<const erhe::scene::Node*> m_shown_by_default; // the nodes of the scene whose default is true
};

} // namespace editor

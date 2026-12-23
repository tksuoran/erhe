#pragma once

#include "erhe_profile/profile.hpp"
#include "erhe_scene/node_system.hpp"

#include <cstddef>
#include <memory>
#include <mutex>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace editor {

enum class Schematic_presence : unsigned int {
    absent = 0, // not in the scene
    hidden,     // in the scene, Schematic.shown false
    shown
};

// The latest state of a node whose presence, shape or parameters changed.
class Schematic_node_change
{
public:
    std::size_t                      node_id{0};
    std::weak_ptr<erhe::scene::Node> node;
    Schematic_presence               presence{Schematic_presence::absent};
};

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

    // Clears out and gives it, by node id, every shown node at the first call and later what changed since the last one:
    // each node once, a hidden or absent one only when it is followed: given as shown before, until it is given as absent.
    void take_changes(std::vector<Schematic_node_change>& out);
    // The reader keeps a node that is hidden or was given as absent, and hears of it until unfollow().
    void follow  (std::size_t node_id);
    void unfollow(std::size_t node_id);
    // The values a node shows changed without a write of its record (a parameter preview).
    void note_values_changed(erhe::scene::Node& node);

private:
    enum class Default_change : unsigned int {
        none = 0,
        changed
    };
    [[nodiscard]] auto store_default(const erhe::scene::Node& node, bool shown) -> Default_change;

    void note(erhe::scene::Node& node, Schematic_presence presence);

    ERHE_PROFILE_MUTEX(std::mutex, m_mutex); // load workers register nodes
    std::unordered_set<const erhe::scene::Node*> m_shown_by_default; // the nodes of the scene whose default is true
    std::unordered_map<const erhe::scene::Node*, std::weak_ptr<erhe::scene::Node>> m_shown; // the nodes of the scene that show
    // The changes wait here for the main thread; none are recorded before the first take_changes().
    bool                                                   m_is_reader_known{false};
    std::unordered_map<std::size_t, Schematic_node_change> m_changes;
    std::unordered_set<std::size_t>                        m_followed;
};

} // namespace editor

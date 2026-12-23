#include "schematic/schematic_shown_system.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"
#include "schematic/schematic_properties.hpp"

#include "erhe_scene/node.hpp"

#include <algorithm>
#include <memory>
#include <vector>

namespace editor {

Schematic_shown_system::Schematic_shown_system() = default;

Schematic_shown_system::~Schematic_shown_system() noexcept = default;

auto Schematic_shown_system::store_default(const erhe::scene::Node& node, const bool shown) -> Default_change
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    const bool changed = shown ? m_shown_by_default.insert(&node).second : (m_shown_by_default.erase(&node) > 0);
    return changed ? Default_change::changed : Default_change::none;
}

void Schematic_shown_system::take_connection_changes(std::vector<Schematic_connection_change>& out)
{
    out.clear();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_is_connection_reader_known = true;
    for (const auto& [node_id, change] : m_connection_changes) {
        out.push_back(Schematic_connection_change{.node_id = node_id, .node = change.node});
    }
    m_connection_changes.clear();
    std::ranges::sort(out, {}, &Schematic_connection_change::node_id);
}

void Schematic_shown_system::note_connections_changed(erhe::scene::Node& node)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (m_is_connection_reader_known) {
        m_connection_changes.try_emplace(node.get_id(), Connection_change{.node = std::static_pointer_cast<erhe::scene::Node>(node.shared_from_this())});
    }
}

void Schematic_shown_system::note_connections_below(erhe::scene::Node& node)
{
    {
        const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
        if (!m_is_connection_reader_known) {
            return;
        }
    }
    note_connections_changed(node);
    for (const std::shared_ptr<erhe::Hierarchy>& child : node.get_children()) {
        if (erhe::scene::Node* const child_node = dynamic_cast<erhe::scene::Node*>(child.get()); child_node != nullptr) {
            note_connections_below(*child_node);
        }
    }
}

void Schematic_shown_system::refresh(erhe::scene::Node& node)
{
    note_connections_below(node); // a locked layout above it, or its support, is another one
    const bool shown = is_shown_in_schematic_by_default(node);
    if (store_default(node, shown) == Default_change::none) {
        return;
    }
    // Under any other value source the default is not the effective value, which has not changed.
    if (node.get_value_source(Schematic::shown_property) == erhe::property::Value_source::default_value) {
        node.refresh_computed_default(Schematic::shown_property.get(), !shown, erhe::property::Value_source::default_value);
    }
}

void Schematic_shown_system::note(erhe::scene::Node& node, const Schematic_presence presence)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (presence == Schematic_presence::shown) {
        m_shown.insert_or_assign(&node, std::static_pointer_cast<erhe::scene::Node>(node.shared_from_this()));
    } else {
        m_shown.erase(&node);
    }
    if (!m_is_reader_known) {
        return;
    }
    if ((presence == Schematic_presence::shown) || m_followed.contains(node.get_id())) {
        m_changes.insert_or_assign(
            node.get_id(),
            Schematic_node_change{.node_id = node.get_id(), .node = std::static_pointer_cast<erhe::scene::Node>(node.shared_from_this()), .presence = presence}
        );
    } else {
        m_changes.erase(node.get_id());
    }
}

void Schematic_shown_system::note_values_changed(erhe::scene::Node& node)
{
    note_connections_changed(node); // a shape's connectors depend on its parameters
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    const bool is_shown = m_shown.contains(&node);
    if (m_is_reader_known && (is_shown || m_followed.contains(node.get_id()))) {
        m_changes.insert_or_assign(
            node.get_id(),
            Schematic_node_change{
                .node_id  = node.get_id(),
                .node     = std::static_pointer_cast<erhe::scene::Node>(node.shared_from_this()),
                .presence = is_shown ? Schematic_presence::shown : Schematic_presence::hidden
            }
        );
    }
}

void Schematic_shown_system::follow(const std::size_t node_id)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_followed.insert(node_id);
}

void Schematic_shown_system::unfollow(const std::size_t node_id)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_followed.erase(node_id);
}

void Schematic_shown_system::set_awaits_nodes(const bool awaits_nodes)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    m_awaits_nodes = awaits_nodes;
    if (!awaits_nodes) {
        m_new_nodes.clear();
        m_gone_uids.clear();
    }
}

void Schematic_shown_system::take_awaited_nodes(std::vector<std::shared_ptr<erhe::scene::Node>>& out_new, std::vector<std::string>& out_gone_uids)
{
    out_new.clear();
    out_gone_uids.clear();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    for (const std::weak_ptr<erhe::scene::Node>& weak_node : m_new_nodes) {
        if (std::shared_ptr<erhe::scene::Node> node = weak_node.lock(); node) {
            out_new.push_back(std::move(node));
        }
    }
    m_new_nodes.clear();
    out_gone_uids.swap(m_gone_uids);
}

void Schematic_shown_system::take_changes(std::vector<Schematic_node_change>& out)
{
    out.clear();
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (!m_is_reader_known) {
        m_is_reader_known = true;
        for (const auto& [key, weak_node] : m_shown) {
            const std::shared_ptr<erhe::scene::Node> node = weak_node.lock();
            if (node) {
                out.push_back(Schematic_node_change{.node_id = node->get_id(), .node = weak_node, .presence = Schematic_presence::shown});
            }
        }
    } else {
        for (const auto& [node_id, change] : m_changes) {
            out.push_back(change);
        }
        m_changes.clear();
    }
    for (const Schematic_node_change& change : out) {
        if (change.presence == Schematic_presence::shown) {
            m_followed.insert(change.node_id);
        } else if (change.presence == Schematic_presence::absent) {
            m_followed.erase(change.node_id);
        }
    }
    std::ranges::sort(out, {}, &Schematic_node_change::node_id);
}

void Schematic_shown_system::on_node_registered(erhe::scene::Node& node)
{
    static_cast<void>(store_default(node, is_shown_in_schematic_by_default(node)));
    note(node, node.get_value(Schematic::shown_property) ? Schematic_presence::shown : Schematic_presence::hidden);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (m_awaits_nodes) {
        m_new_nodes.push_back(std::static_pointer_cast<erhe::scene::Node>(node.shared_from_this()));
    }
    if (m_is_connection_reader_known) {
        m_connection_changes.try_emplace(
            node.get_id(), Connection_change{.node = std::static_pointer_cast<erhe::scene::Node>(node.shared_from_this()), .is_new = true}
        );
    }
}

void Schematic_shown_system::on_node_unregistered(erhe::scene::Node& node)
{
    static_cast<void>(store_default(node, false));
    note(node, Schematic_presence::absent);
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_mutex};
    if (m_awaits_nodes) {
        m_gone_uids.push_back(node.get_gltf_uid());
    }
    if (!m_is_connection_reader_known) {
        return;
    }
    const auto [i, is_added] = m_connection_changes.try_emplace(
        node.get_id(), Connection_change{.node = std::static_pointer_cast<erhe::scene::Node>(node.shared_from_this())}
    );
    if (!is_added && i->second.is_new) {
        m_connection_changes.erase(i); // came and went unread: a layout that regenerates adds nothing here
    }
}

void Schematic_shown_system::on_values_changed(erhe::scene::Node& node, const erhe::property::Dependency_property& property)
{
    if (property.get_owner_type() == Kit_piece::property_owner_type()) {
        note_connections_changed(node);
    } else if (property.get_owner_type() == Kit_layout::property_owner_type()) {
        note_connections_below(node);
    }
    if (&property == &Schematic::shown_property.get()) {
        note(node, node.get_value(Schematic::shown_property) ? Schematic_presence::shown : Schematic_presence::hidden);
        return;
    }
    if (&property == &Kit_piece::parameters_property.get()) {
        note_values_changed(node);
        return;
    }
    if (&property == &Kit_piece::shape_property.get()) {
        refresh(node);
        note_values_changed(node);
        return;
    }
    if (&property != &Kit_layout::pattern_property.get()) {
        return;
    }
    const std::vector<std::shared_ptr<erhe::Hierarchy>> children = node.get_children(); // a copy: a reader of the report may change them
    for (const std::shared_ptr<erhe::Hierarchy>& child : children) {
        erhe::scene::Node* const child_node = dynamic_cast<erhe::scene::Node*>(child.get());
        if (child_node != nullptr) {
            refresh(*child_node);
        }
    }
}

void Schematic_shown_system::on_node_active_changed(erhe::scene::Node&)
{
    // An inactive node keeps its place in the schematic.
}

} // namespace editor

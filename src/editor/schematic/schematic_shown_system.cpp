#include "schematic/schematic_shown_system.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"
#include "schematic/schematic_properties.hpp"

#include "erhe_scene/node.hpp"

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

void Schematic_shown_system::refresh(erhe::scene::Node& node)
{
    const bool shown = is_shown_in_schematic_by_default(node);
    if (store_default(node, shown) == Default_change::none) {
        return;
    }
    // Under any other value source the default is not the effective value, which has not changed.
    if (node.get_value_source(Schematic::shown_property) == erhe::property::Value_source::default_value) {
        node.refresh_computed_default(Schematic::shown_property.get(), !shown, erhe::property::Value_source::default_value);
    }
}

void Schematic_shown_system::on_node_registered(erhe::scene::Node& node)
{
    static_cast<void>(store_default(node, is_shown_in_schematic_by_default(node)));
}

void Schematic_shown_system::on_node_unregistered(erhe::scene::Node& node)
{
    static_cast<void>(store_default(node, false));
}

void Schematic_shown_system::on_values_changed(erhe::scene::Node& node, const erhe::property::Dependency_property& property)
{
    if (&property == &Kit_piece::shape_property.get()) {
        refresh(node);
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

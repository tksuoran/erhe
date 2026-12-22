#include "schematic/schematic_properties.hpp"
#include "level/kit_layout.hpp"
#include "level/kit_piece.hpp"

#include "erhe_property/property_metadata.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/node_system.hpp"

#include <memory>

namespace editor {

using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;

auto Schematic::property_owner_type() -> erhe::property::Owner_type
{
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(
        erhe::property::root_owner_type, "Schematic"
    );
    return s_id;
}

const Property<bool> Schematic::shown_property = Property<bool>::register_attached(
    "shown", Schematic::property_owner_type(), erhe::scene::Node::property_owner_type(),
    Property_metadata{
        .default_value    = false,
        .property_changed = erhe::scene::node_system_property_changed,
        .inherits         = false,
        .ui               = Property_ui{
            .group        = "Schematic",
            .tooltip      = "The schematic of the scene shows this node; by default it shows the kit pieces, but no foliage and no children of a kit layout",
            .label        = "Shown",
            // Any other node takes the value through Add Property.
            .visible_when = [](const erhe::property::Dependency_object& object) -> bool {
                const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&object);
                return (node != nullptr) && ((carries_kit_piece(*node) && !is_foliage_mesh(*node)) || carries_kit_layout(*node));
            }
        },
        .compute_default  = [](const erhe::property::Dependency_object& object) -> erhe::property::Property_value {
            const erhe::scene::Node* const node = dynamic_cast<const erhe::scene::Node*>(&object); // null: a Style
            return (node != nullptr) && is_shown_in_schematic_by_default(*node);
        }
    }
);

auto is_shown_in_schematic_by_default(const erhe::scene::Node& node) -> bool
{
    if (!carries_kit_piece(node) || is_foliage_mesh(node)) {
        return false;
    }
    const std::shared_ptr<const erhe::scene::Node> parent = std::dynamic_pointer_cast<const erhe::scene::Node>(node.get_parent().lock());
    return !parent || !carries_kit_layout(*parent);
}

} // namespace editor

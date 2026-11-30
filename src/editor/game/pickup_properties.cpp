#include "game/pickup_properties.hpp"

#include "erhe_property/attached_group.hpp"
#include "erhe_property/property_metadata.hpp"
#include "erhe_scene/node.hpp"
#include "erhe_scene/node_system.hpp"

#include <algorithm>
#include <cmath>
#include <string_view>

namespace editor {

using erhe::property::Dependency_object;
using erhe::property::Dependency_property;
using erhe::property::Property;
using erhe::property::Property_metadata;
using erhe::property::Property_ui;
using erhe::property::Property_value;

namespace {

constexpr std::string_view c_group      = "Pickup";
constexpr float            c_min_radius = 0.05f;

const Pickup_data c_defaults{};

} // anonymous namespace

auto Pickup::property_owner_type() -> erhe::property::Owner_type
{
    // No Item<> allocates the id: it sits directly under the root and only qualifies the names.
    static const erhe::property::Owner_type s_id = erhe::property::allocate_owner_type(
        erhe::property::root_owner_type, "Pickup"
    );
    return s_id;
}

// The key property comes first, so the rest of the group can take attached_group_visible_when on it.
const Property<bool> Pickup::enabled_property = Property<bool>::register_attached(
    "enabled", Pickup::property_owner_type(), erhe::scene::Node::property_owner_type(),
    Property_metadata{
        .default_value    = false,
        .property_changed = erhe::scene::node_system_property_changed,
        .ui               = Property_ui{
            .group   = c_group,
            .tooltip = "This node is a pickup of the collection game: the player collects it by walking through it (doc/editor/game.md)",
            .label   = "Pickup"
        }
    }
);

const Property<float> Pickup::radius_property = Property<float>::register_attached(
    "radius", Pickup::property_owner_type(), erhe::scene::Node::property_owner_type(),
    Property_metadata{
        .default_value    = c_defaults.radius,
        .property_changed = erhe::scene::node_system_property_changed,
        .coerce           = [](const Dependency_object&, const Property_value& value) -> Property_value {
            const float v = std::get<float>(value);
            return Property_value{std::isfinite(v) ? std::max(v, c_min_radius) : c_min_radius};
        },
        .ui               = Property_ui{
            .min          = c_min_radius,
            .step         = 0.01f,
            .group        = c_group,
            .tooltip      = "Radius of the sensor sphere at the node's origin, meters; read when a round starts",
            .label        = "Pickup Radius",
            .visible_when = erhe::property::attached_group_visible_when(Pickup::enabled_property.get())
        }
    }
);

auto Pickup::all_properties() -> const std::vector<const Dependency_property*>&
{
    static const std::vector<const Dependency_property*> s_properties{
        enabled_property.get_ptr(),
        radius_property.get_ptr()
    };
    return s_properties;
}

auto carries_pickup(const erhe::scene::Node& node) -> bool
{
    return erhe::property::carries_attached_group(node, Pickup::enabled_property.get());
}

auto read_pickup(const erhe::scene::Node& node) -> std::optional<Pickup_data>
{
    if (!carries_pickup(node)) {
        return {};
    }
    return Pickup_data{
        .radius = node.get_value(Pickup::radius_property)
    };
}

} // namespace editor

#pragma once

#include "erhe_property/dependency_property.hpp"

#include <optional>
#include <vector>

namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

// The effective values of a node's Pickup group.
class Pickup_data
{
public:
    float radius{0.5f}; // of the sensor sphere at the node's origin, meters
};

// A collectable of the game as an attached value group of the node (doc/erhe/property_system.md section 4.31);
// a registration holder with static members only.
class Pickup
{
public:
    Pickup() = delete;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;

    // The KEY property, per instance: the node is a pickup exactly while it is true.
    static const erhe::property::Property<bool>  enabled_property;
    static const erhe::property::Property<float> radius_property;

    // Every Pickup.* property, registration order.
    [[nodiscard]] static auto all_properties() -> const std::vector<const erhe::property::Dependency_property*>&;
};

[[nodiscard]] auto carries_pickup(const erhe::scene::Node& node) -> bool;

// The node's effective values while it carries the group.
[[nodiscard]] auto read_pickup(const erhe::scene::Node& node) -> std::optional<Pickup_data>;

} // namespace editor

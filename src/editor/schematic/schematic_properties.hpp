#pragma once

#include "erhe_property/dependency_property.hpp"

#include <cstddef>

namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

// The most parameters a kit shape may have: a piece's schematic node has an input and an output pin for each.
inline constexpr std::size_t c_schematic_piece_pin_limit = 16;

// The schematic values of a scene node, attached (doc/erhe/property_system.md section 4.23), qualified Schematic.<name>.
class Schematic
{
public:
    Schematic() = delete;

    [[nodiscard]] static auto property_owner_type() -> erhe::property::Owner_type;

    // Whether the scene's schematic shows the node; the default is is_shown_in_schematic_by_default() of the node.
    // Schematic_shown_system reports a change of the default.
    static const erhe::property::Property<bool> shown_property;
};

// A kit piece that is no foliage item and no direct child of a kit layout node.
[[nodiscard]] auto is_shown_in_schematic_by_default(const erhe::scene::Node& node) -> bool;

} // namespace editor

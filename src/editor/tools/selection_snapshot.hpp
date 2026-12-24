#pragma once

#include "tools/mesh_component_selection.hpp"

#include <cstddef>
#include <memory>
#include <optional>
#include <vector>

namespace erhe        { class Item_base; }
namespace erhe::scene { class Curve; }

namespace editor {

// The selected points of the curve the curve tool edits (point set indices), or its selected segment.
class Curve_point_selection
{
public:
    std::weak_ptr<erhe::scene::Curve> curve  {};
    std::vector<std::size_t>          points {};
    std::optional<std::size_t>        segment{};
};

// What was selected at one moment, keeping none of it alive
// (doc/editor/selection.md "Restoring the last selection").
class Selection_snapshot
{
public:
    class Item
    {
    public:
        std::weak_ptr<erhe::Item_base> item     {};
        bool                           is_hosted{false}; // was in a scene: restorable only while it is in an open one
    };

    std::vector<Item>                 items            {};
    Item                              active_item      {};
    Mesh_component_mode               component_mode   {Mesh_component_mode::object};
    std::vector<Mesh_component_entry> component_entries{}; // the live ones that hold components
    Curve_point_selection             curve_points     {};
};

} // namespace editor

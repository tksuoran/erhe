#pragma once

#include "graph_editor/graph_operations.hpp"

#include <memory>
#include <span>
#include <vector>

namespace erhe        { class Hierarchy; }
namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

class Geometry_graph_node;
class Operation;

// A subtree and its clone, which have the same nodes in the same places.
class Hierarchy_copy
{
public:
    std::shared_ptr<erhe::Hierarchy> source;
    std::shared_ptr<erhe::Hierarchy> copy;
};

// The link a copy of a driven piece gets (doc/editor/schematic_view.md "Copies").
class Schematic_copied_link
{
public:
    std::shared_ptr<erhe::scene::Node> sink;         // the copy
    std::shared_ptr<erhe::scene::Node> source_piece; // the copy of the driving piece, when that is copied too; else null
    std::weak_ptr<Geometry_graph_node> source_node;  // else what drives the original
    Graph_pin_record                   source_pin;
    Graph_pin_record                   sink_pin;
};

// The links into the pieces of the sources, whose scene has them, for the copies; one call for all that is copied at once.
[[nodiscard]] auto find_copied_links(std::span<const Hierarchy_copy> copies) -> std::vector<Schematic_copied_link>;

// The links of clipboard contents for the clones a paste makes of them.
[[nodiscard]] auto remap_copied_links(std::span<const Schematic_copied_link> links, std::span<const Hierarchy_copy> copies) -> std::vector<Schematic_copied_link>;

// Makes the links once the copies are in a scene: goes after their inserts in the same entry. A link from a node that the
// scene's schematic has not got is left out. Null for no links.
[[nodiscard]] auto make_copied_links_operation(std::vector<Schematic_copied_link>&& links) -> std::shared_ptr<Operation>;

} // namespace editor

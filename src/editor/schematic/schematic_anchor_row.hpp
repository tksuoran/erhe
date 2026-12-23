#pragma once

#include <memory>

namespace erhe::scene { class Xformable; using Node = Xformable; }

namespace editor {

class App_context;

// The value of a node's anchor row: a field that takes a scene node dropped from the hierarchy and clears it, and a button that
// takes the selected one. True when io_node changed; none_text shows while io_node is null.
[[nodiscard]] auto schematic_anchor_row(App_context& context, const char* none_text, std::shared_ptr<erhe::scene::Node>& io_node) -> bool;

} // namespace editor

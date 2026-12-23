#include "schematic/schematic_anchor_row.hpp"

namespace editor {

// The row of the editor draws with the item reference field and the selection, which the tests are built without.
auto schematic_anchor_row(App_context&, const char*, std::shared_ptr<erhe::scene::Node>&) -> bool
{
    return false;
}

} // namespace editor

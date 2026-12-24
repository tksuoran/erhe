#pragma once

#include "erhe_geometry/corner_frame.hpp"

#include <geogram/basic/numeric.h>

#include <cstddef>
#include <memory>
#include <optional>
#include <span>
#include <string>

namespace erhe::scene { class Mesh; }

namespace editor {

class App_context;
class Operation;

// An orthonormal frame from typed vectors; empty for a zero, non-finite or parallel pair, or a handedness other than +1 / -1.
[[nodiscard]] auto make_corner_frame(const GEO::vec3f& normal, const GEO::vec3f& tangent, float handedness) -> std::optional<erhe::geometry::Corner_frame>;

// What one corner gets.
class Corner_frame_edit
{
public:
    GEO::index_t                                corner{0};
    std::optional<erhe::geometry::Corner_frame> frame;  // a whole frame, or empty:
    GEO::vec3f                                  normal; // set_normal() on the frame the corner shows when the edit runs
};

// The one undoable operation that applies the edits (doc/editor/operations.md "Corner frame edits").
// Checks the input and changes nothing. Returns null with out_error set when the mesh cannot be edited or the input is invalid.
[[nodiscard]] auto make_set_corner_frames_operation(
    App_context&                                  context,
    const std::shared_ptr<erhe::scene::Mesh>&     mesh,
    std::size_t                                   primitive_index,
    std::span<const Corner_frame_edit>            edits,
    std::string&                                  out_error
) -> std::shared_ptr<Operation>;

} // namespace editor

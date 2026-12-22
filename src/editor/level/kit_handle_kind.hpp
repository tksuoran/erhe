#pragma once

namespace editor {

enum class Kit_handle_kind : unsigned int {
    face = 0, // a rectangle on the side of the bounds the value sets
    line      // a segment from the origin plane (or a start parameter's reach) to a grip at the value's reach
};

[[nodiscard]] auto c_str(Kit_handle_kind kind) -> const char*;

} // namespace editor

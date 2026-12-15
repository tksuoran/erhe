#pragma once

#include <imgui/imgui.h>

namespace editor {

// The frame or button of a control whose state changes what edits do: an armed Autokey, a playing scene.
inline constexpr ImVec4 c_armed_accent        {0.55f, 0.15f, 0.15f, 1.0f};
inline constexpr ImVec4 c_armed_accent_hovered{0.65f, 0.20f, 0.20f, 1.0f};

} // namespace editor

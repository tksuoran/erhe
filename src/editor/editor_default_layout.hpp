#pragma once

#include "config/generated/dock_placement.hpp"

#include <string>
#include <vector>

namespace erhe::imgui { class Window_imgui_host; }

namespace editor {

class App_context;

void install_default_layout(
    erhe::imgui::Window_imgui_host& window_imgui_host,
    App_context&                    context
);

// Shows exactly the host's windows the placements name, docked as they state (the form of
// config/editor/default_layout.json), and hides its other windows; a shown viewport window no placement names
// becomes a tab beside the primary viewport. In effect from the next frame. Returns the titles that name no
// window; then nothing is changed.
[[nodiscard]] auto apply_window_layout(
    erhe::imgui::Window_imgui_host& window_imgui_host,
    App_context&                    context,
    std::vector<Dock_placement>     placements
) -> std::vector<std::string>;

}

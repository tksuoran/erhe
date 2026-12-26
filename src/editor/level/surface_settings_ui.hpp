#pragma once

struct ImFont;

namespace editor {

class Level_kits;

// The widgets of the shared surface settings (doc/editor/level_tools.md "Surface settings").
// Each writes through Level_kits at the widget's change.

// Every setting with its label, and the connection settings (the Level Kit window).
void surface_settings_checkboxes(Level_kits& level_kits);

// The groups of the viewport toolbar; text buttons without the icon font.
void surface_settings_toolbar_buttons(Level_kits& level_kits, ImFont* icon_font, float font_size);

} // namespace editor

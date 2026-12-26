#pragma once

struct ImFont;

namespace editor {

class App_context;
class Transform_tool_settings;

// The Move snap and Rotate snap groups of the viewport toolbar (doc/editor/transform.md "Snap settings").
void transform_snap_toolbar(App_context& context, Transform_tool_settings& settings, ImFont* icon_font, float font_size);

} // namespace editor

#pragma once

struct ImFont;

namespace editor {

// Shows text while the pointer is over the last item, also when the item is disabled.
void item_tooltip(const char* text);

// A toggle button of a viewport toolbar: the icon, or the text without the icon font.
// It reports name and its state to the item recorder the way a checkbox does. True when pressed.
[[nodiscard]] auto toolbar_toggle_button(
    ImFont*     icon_font,
    float       font_size,
    const char* icon_label,
    const char* text_label,
    const char* name,
    bool        value
) -> bool;

} // namespace editor

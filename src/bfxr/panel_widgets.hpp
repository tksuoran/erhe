#pragma once

#include <string_view>

namespace erhe::bfxr { class Parameter_definition; }

namespace bfxr {

class Sound_tab;

enum class Item_choice { other, chosen };

// The distances in and between the rows of parameters
void begin_row_style();
void end_row_style  ();

// For the item before it. Nothing for an empty text.
void draw_tooltip(std::string_view text);

// The name of the item before it in a script, "<name>.<part>": its text is not on the screen or not unique there
void name_item_for_script(std::string_view name, std::string_view part);

// Tells a script whether the item before it is on, as ImGui does for a check box
void report_chosen_item(Item_choice choice);

// The name of the parameter with its tooltip, which a script finds by the text
void draw_parameter_label(const erhe::bfxr::Parameter_definition& parameter, std::string_view tooltip);

// A padlock
void draw_lock_button(Sound_tab& tab, const erhe::bfxr::Parameter_definition& parameter, float width, float height);

} // namespace bfxr

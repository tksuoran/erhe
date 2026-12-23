#include "phrase_editor.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

namespace bfxr {

void Phrase_editor::draw(Sound_tab&)
{
    erhe::imgui::recorded_text("Phrase editor");
}

} // namespace bfxr

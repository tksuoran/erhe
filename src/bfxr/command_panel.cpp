#include "command_panel.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"

namespace bfxr {

Command_panel::Command_panel(Collection_model& model, File_commands& file_commands)
    : m_model        {model}
    , m_file_commands{file_commands}
{
}

void Command_panel::draw()
{
    erhe::imgui::recorded_text("Commands");
}

} // namespace bfxr

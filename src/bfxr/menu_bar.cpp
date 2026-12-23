#include "menu_bar.hpp"

#include <imgui/imgui.h>

namespace bfxr {

Menu_bar::Menu_bar(Collection_model& model, File_commands& file_commands)
    : m_model        {model}
    , m_file_commands{file_commands}
{
}

void Menu_bar::draw()
{
    if (ImGui::BeginMainMenuBar()) {
        ImGui::EndMainMenuBar();
    }
}

} // namespace bfxr

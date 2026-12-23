#pragma once

namespace bfxr {

class Collection_model;
class File_commands;

// The main menu bar, the keys of its commands and About (I25, I26)
class Menu_bar
{
public:
    Menu_bar(Collection_model& model, File_commands& file_commands);

    void draw(); // once per frame outside any window; ImGui::BeginMainMenuBar() makes room for itself

private:
    Collection_model& m_model;
    File_commands&    m_file_commands;
};

} // namespace bfxr

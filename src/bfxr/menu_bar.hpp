#pragma once

#include "about_dialog.hpp"

namespace bfxr {

class Commands;

// The main menu bar, the keys of its commands and About (I25, I26)
class Menu_bar
{
public:
    explicit Menu_bar(Commands& commands);

    void draw(); // once per frame outside any window; ImGui::BeginMainMenuBar() makes room for itself

private:
    void take_keys       ();
    void draw_file_menu  ();
    void draw_edit_menu  ();
    void draw_sound_menu ();
    void draw_help_menu  ();

    Commands&    m_commands;
    About_dialog m_about_dialog;
};

} // namespace bfxr

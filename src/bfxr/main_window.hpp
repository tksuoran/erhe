#pragma once

#include "command_panel.hpp"
#include "menu_bar.hpp"
#include "mix_editor.hpp"
#include "morph_editor.hpp"
#include "parameter_panel.hpp"
#include "phrase_editor.hpp"
#include "sound_list.hpp"
#include "tab_bar.hpp"
#include "template_panel.hpp"
#include "volume_panel.hpp"
#include "waveform_panel.hpp"

namespace bfxr {

class Collection_model;
class File_commands;
class Sound_tab;

// The one window, which fills that of the system: it gives every panel its place and name (doc/bfxr.md "The window")
class Main_window
{
public:
    Main_window(Collection_model& model, File_commands& file_commands);

    void draw(); // once per frame, in the ImGui context of the window
    void draw_status_line();

private:
    void press_keys        (Sound_tab& tab); // L, R and M
    void draw_left_column  (Sound_tab& tab, float width);
    void draw_middle_column(Sound_tab& tab, float width);
    void draw_right_column (Sound_tab& tab, float width);
    void draw_custom_editor(Sound_tab& tab);

    Collection_model& m_model;
    File_commands&    m_file_commands;
    Menu_bar          m_menu_bar;
    Tab_bar           m_tab_bar;
    Template_panel    m_template_panel;
    Sound_list        m_sound_list;
    Parameter_panel   m_parameter_panel;
    Morph_editor      m_morph_editor;
    Phrase_editor     m_phrase_editor;
    Mix_editor        m_mix_editor;
    Waveform_panel    m_waveform_panel;
    Volume_panel      m_volume_panel;
    Command_panel     m_command_panel;
};

} // namespace bfxr

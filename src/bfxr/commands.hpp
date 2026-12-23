#pragma once

#include "file_dialog.hpp"

#include <string>
#include <string_view>

namespace erhe::window { class Context_window; }

namespace bfxr {

class Audio_output;
class Collection_model;
class File_commands;

// What the buttons, the menu items and the keys do, on the active tab (desktop/renderer.js, js/Tab.js). In the ImGui
// context of the window. A command that can not be done now does nothing, and is disabled where it is shown.
class Commands
{
public:
    Commands(Collection_model& model, Audio_output& audio_output, File_commands& file_commands, erhe::window::Context_window& context_window);

    void play            ();
    void stop            (); // whatever plays, also the sound of another tab
    void mix_sound       ();
    void copy            ();
    void paste           ();
    void save_sound      (); // asks for the path of a .bfxr
    void save_collection (); // asks for the path of a .bcol
    void open_data       (); // asks for the path of either
    void duplicate       ();
    void revert          ();
    void randomize       ();
    void mutate          ();
    void toggle_all_locks();
    void exit            ();

    [[nodiscard]] auto has_selected_sound() const -> bool; // for copy(), save_sound()
    [[nodiscard]] auto is_loop      () const -> bool; // play() repeats the sound
    [[nodiscard]] auto can_stop     () const -> bool;
    [[nodiscard]] auto can_mix_sound() const -> bool;
    [[nodiscard]] auto can_revert   () const -> bool;
    [[nodiscard]] auto can_randomize() const -> bool;
    [[nodiscard]] auto can_mutate   () const -> bool;

    // Once per frame, also when nothing is drawn: goes on when the file dialog has been answered
    void take_dialog_answer();
    [[nodiscard]] auto get_file_dialog() -> File_dialog&;

private:
    [[nodiscard]] auto has_template(std::string_view generator) const -> bool;
    [[nodiscard]] auto is_dialog_free() -> bool; // tells the user when it is not

    Collection_model&             m_model;
    Audio_output&                 m_audio_output;
    File_commands&                m_file_commands;
    erhe::window::Context_window& m_context_window;
    File_dialog                   m_file_dialog;
    std::string                   m_text_to_save; // made when the command was given, as on the page
};

} // namespace bfxr

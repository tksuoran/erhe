#include "menu_bar.hpp"
#include "commands.hpp"
#include "shortcuts.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

namespace bfxr {

namespace {

// One press is one command: a key that is held does not repeat it
[[nodiscard]] auto is_pressed(const ImGuiKey key) -> bool
{
    return ImGui::IsKeyPressed(key, false);
}

}

Menu_bar::Menu_bar(Commands& commands)
    : m_commands{commands}
{
}

void Menu_bar::draw()
{
    take_keys(); // before this frame opens or closes a menu, a dialog or a text field

    if (ImGui::BeginMainMenuBar()) {
        draw_file_menu ();
        draw_edit_menu ();
        draw_sound_menu();
        draw_help_menu ();
        ImGui::EndMainMenuBar();
    }
    m_about_dialog.draw();
}

// on_key_down() of js/Tab.js and desktop/renderer.js (doc/bfxr.md "Keys")
void Menu_bar::take_keys()
{
    const ImGuiIO& io = ImGui::GetIO();
    if (io.WantTextInput || ImGui::IsPopupOpen("", ImGuiPopupFlags_AnyPopup)) {
        return;
    }
    const ImGuiKeyChord modifiers = io.KeyMods & ~ImGuiMod_Shift; // the page ignores Shift
    if (modifiers == ImGuiMod_Ctrl) { // Cmd on macOS
        if (is_pressed(ImGuiKey_C)) { m_commands.copy      (); }
        if (is_pressed(ImGuiKey_V)) { m_commands.paste     (); }
        if (is_pressed(ImGuiKey_S)) { m_commands.save_sound(); }
        if (is_pressed(ImGuiKey_O)) { m_commands.open_data (); }
        return;
    }
    if (modifiers != ImGuiMod_None) {
        return;
    }
    if (is_pressed(ImGuiKey_F1)) {
        m_about_dialog.open();
    }
    if (is_pressed(ImGuiKey_L)) { m_commands.toggle_all_locks(); }
    if (is_pressed(ImGuiKey_R)) { m_commands.randomize       (); }
    if (is_pressed(ImGuiKey_M)) { m_commands.mutate          (); }
    // With the keyboard cursor on an item these press the item (ImGui::NavUpdate() has the same condition)
    const bool is_play_pressed = is_pressed(ImGuiKey_Space) || is_pressed(ImGuiKey_Enter) || is_pressed(ImGuiKey_KeypadEnter);
    if (is_play_pressed && !io.NavVisible) {
        m_commands.play();
    }
}

void Menu_bar::draw_file_menu()
{
    if (!ImGui::BeginMenu("File")) {
        return;
    }
    if (ImGui::MenuItem("Open...", ERHE_BFXR_CTRL "O")) {
        m_commands.open_data();
    }
    if (ImGui::MenuItem("Save sound...", ERHE_BFXR_CTRL "S", false, m_commands.has_selected_sound())) {
        m_commands.save_sound();
    }
    if (ImGui::MenuItem("Save collection...")) {
        m_commands.save_collection();
    }
    ImGui::Separator();
#if defined(__APPLE__)
    constexpr const char* exit_shortcut = "Cmd+Q";
#else
    constexpr const char* exit_shortcut = "Alt+F4"; // of the window system
#endif
    if (ImGui::MenuItem("Exit", exit_shortcut)) {
        m_commands.exit();
    }
    ImGui::EndMenu();
}

void Menu_bar::draw_edit_menu()
{
    if (!ImGui::BeginMenu("Edit")) {
        return;
    }
    if (ImGui::MenuItem("Copy sound", ERHE_BFXR_CTRL "C", false, m_commands.has_selected_sound())) {
        m_commands.copy();
    }
    if (ImGui::MenuItem("Paste sound", ERHE_BFXR_CTRL "V")) {
        m_commands.paste();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Duplicate sound")) {
        m_commands.duplicate();
    }
    if (ImGui::MenuItem("Revert changes", nullptr, false, m_commands.can_revert())) {
        m_commands.revert();
    }
    ImGui::EndMenu();
}

void Menu_bar::draw_sound_menu()
{
    if (!ImGui::BeginMenu("Sound")) {
        return;
    }
    if (ImGui::MenuItem("Play", "Space")) {
        m_commands.play();
    }
    if (ImGui::MenuItem("Randomize", "R", false, m_commands.can_randomize())) {
        m_commands.randomize();
    }
    if (ImGui::MenuItem("Mutate", "M", false, m_commands.can_mutate())) {
        m_commands.mutate();
    }
    ImGui::Separator();
    if (ImGui::MenuItem("Lock / unlock parameters", "L")) {
        m_commands.toggle_all_locks();
    }
    ImGui::EndMenu();
}

void Menu_bar::draw_help_menu()
{
    if (!ImGui::BeginMenu("Help")) {
        return;
    }
    if (ImGui::MenuItem("About Bfxr / Shortcuts", "F1")) {
        m_about_dialog.open();
    }
    ImGui::EndMenu();
}

} // namespace bfxr

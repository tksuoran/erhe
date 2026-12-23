#pragma once

#include "erhe_window/window_event_handler.hpp"

#include <glm/glm.hpp>

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <string_view>
#include <vector>

struct ImGuiContext;

namespace erhe::window { class Context_window; }

namespace erhe::imgui {

// What ImGui takes for Ctrl: it exchanges Ctrl and Cmd on macOS (doc/agents/macos.md)
#if defined(__APPLE__)
constexpr erhe::window::Key_modifier_mask imgui_shortcut_modifier = erhe::window::Key_modifier_bit_super;
constexpr erhe::window::Keycode           imgui_shortcut_key      = erhe::window::Key_left_super;
#else
constexpr erhe::window::Key_modifier_mask imgui_shortcut_modifier = erhe::window::Key_modifier_bit_ctrl;
constexpr erhe::window::Keycode           imgui_shortcut_key      = erhe::window::Key_left_control;
#endif

// Injects the mouse and keyboard events of one gesture into the window, spread over frames
// (doc/agents/mcp_ui_driving.md has the reasons for the frames between them)
class Script_input
{
public:
    Script_input(erhe::window::Context_window& context_window, const ImGuiContext& imgui_context);

    void move      (glm::vec2 position);
    void click     (glm::vec2 position, erhe::window::Mouse_button button, erhe::window::Key_modifier_mask modifier_mask = 0);
    void drag      (glm::vec2 from, glm::vec2 to, erhe::window::Mouse_button button); // presses at from, moves in steps, releases at to
    void wheel     (float steps); // where the pointer is
    void press_key (erhe::window::Keycode key, erhe::window::Key_modifier_mask modifier_mask = 0);
    void hold_shift(erhe::window::Key_modifier_mask modifier_mask); // Key_modifier_bit_shift presses it and 0 releases it
    void enter_text(std::string_view utf8_text);
    void drop_files(std::vector<std::filesystem::path> paths); // all in one drop

    // Before the window polls its events, once per frame
    void update();

    [[nodiscard]] auto is_busy() const -> bool;

private:
    enum class Press_state : unsigned int {
        pressed = 0,
        released
    };

    class Timed_event
    {
    public:
        int                       frame{0};
        erhe::window::Input_event event;
    };

    void add                 (const erhe::window::Input_event& event);
    void add_key             (erhe::window::Keycode key, erhe::window::Key_modifier_mask modifier_mask, Press_state press_state);
    void add_button          (erhe::window::Mouse_button button, erhe::window::Key_modifier_mask modifier_mask, Press_state press_state);
    void begin_gesture       ();
    void end_gesture         ();

    [[nodiscard]] auto would_be_double_click(const erhe::window::Input_event& press) const -> bool;

    erhe::window::Context_window& m_context_window;
    const ImGuiContext&           m_imgui_context;
    std::vector<Timed_event>      m_events;
    std::size_t                   m_next_event  {0};
    int                           m_frame       {0};
    int                           m_end_frame   {0}; // of the gesture being recorded or played
    glm::vec2                     m_position    {0.0f, 0.0f};
    bool                          m_has_entered {false};
};

} // namespace erhe::imgui

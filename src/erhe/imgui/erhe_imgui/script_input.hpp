#pragma once

#include "erhe_window/window_event_handler.hpp"

#include <glm/glm.hpp>

#include <array>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <limits>
#include <optional>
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

// How the fingers of a gesture leave the screen
enum class Finger_release : unsigned int {
    lift = 0,
    cancel // the system takes the touch away
};

// Injects the mouse, keyboard and finger events of one gesture into the window, spread over frames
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

    // Fingers, in pixels of the window; the first one waits until no double tap can come of it and the gesture before
    void tap        (glm::vec2 position, int count, Finger_release release);
    void long_press (glm::vec2 position, Finger_release release);
    void drag_finger(glm::vec2 from, glm::vec2 by, Finger_release release);
    void pinch      (glm::vec2 center, glm::vec2 by, float scale, Finger_release release); // the center moves by this while the distance is scaled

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
        double                    finger_wait_s{0.0}; // since the last finger event, in the time of ImGui
    };

    void add                 (const erhe::window::Input_event& event);
    void add_key             (erhe::window::Keycode key, erhe::window::Key_modifier_mask modifier_mask, Press_state press_state);
    void add_button          (erhe::window::Mouse_button button, erhe::window::Key_modifier_mask modifier_mask, Press_state press_state);
    void add_finger          (std::size_t finger, erhe::window::Finger_phase phase, glm::vec2 position, double wait_s = 0.0);
    void release_finger      (std::size_t finger, Finger_release release, double wait_s = 0.0);
    void begin_finger_gesture();
    void end_finger_gesture  ();
    void begin_gesture       ();
    void add_focus           ();
    void end_gesture         ();

    [[nodiscard]] auto would_be_double_click(const erhe::window::Input_event& press) const -> bool;

    erhe::window::Context_window& m_context_window;
    const ImGuiContext&           m_imgui_context;
    std::vector<Timed_event>      m_events;
    std::size_t                   m_next_event  {0};
    int                           m_frame       {0};
    int                           m_end_frame   {0}; // of the gesture being recorded or played
    glm::vec2                     m_position    {0.0f, 0.0f};
    bool                          m_has_focus   {false};
    bool                          m_has_entered {false};
    std::array<glm::vec2, 2>      m_fingers     {};
    std::optional<int>            m_last_finger_frame; // until the next one: the time of ImGui stands still without frames
    double                        m_last_finger_time{-std::numeric_limits<double>::infinity()}; // of ImGui
};

} // namespace erhe::imgui

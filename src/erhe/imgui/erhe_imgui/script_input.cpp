#include "erhe_imgui/script_input.hpp"

#include "erhe_window/window.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <algorithm>
#include <chrono>
#include <memory>
#include <utility>

namespace erhe::imgui {

namespace {

constexpr int settle_frame_count = 3; // hover is found one frame after the pointer has moved
constexpr int tail_frame_count   = 3; // popups open one frame after the click

constexpr uint64_t script_finger_device    = 0x65726865; // unlike that of a touch screen
constexpr int      finger_tail_frame_count = 4 + tail_frame_count; // ImGui takes a tap in four frames
constexpr int      finger_step_count       = 8;
constexpr double   finger_pause_s          = 0.35; // longer than the double taps of ImGui and of erhe::window::Gesture_recognizer
constexpr double   long_press_s            = 0.6;  // longer than that of erhe::window::Gesture_recognizer

[[nodiscard]] auto make_event(const erhe::window::Input_event_type type) -> erhe::window::Input_event
{
    return erhe::window::Input_event{.type = type, .timestamp_ns = 0, .u = {.dummy = false}};
}

}

Script_input::Script_input(erhe::window::Context_window& context_window, const ImGuiContext& imgui_context)
    : m_context_window{context_window}
    , m_imgui_context {imgui_context}
{
}

void Script_input::add(const erhe::window::Input_event& event)
{
    m_events.push_back(Timed_event{.frame = m_end_frame, .event = event});
}

void Script_input::begin_gesture()
{
    if (m_has_entered) {
        return;
    }
    m_has_entered = true;
    add_focus();
    erhe::window::Input_event enter = make_event(erhe::window::Input_event_type::cursor_enter_event);
    enter.u.cursor_enter_event.entered = 1;
    add(enter);
}

void Script_input::add_focus()
{
    if (m_has_focus) {
        return;
    }
    m_has_focus = true;
    erhe::window::Input_event focus = make_event(erhe::window::Input_event_type::window_focus_event);
    focus.u.window_focus_event.focused = true;
    add(focus);
}

void Script_input::end_gesture()
{
    m_end_frame += tail_frame_count;
}

void Script_input::add_key(const erhe::window::Keycode key, const erhe::window::Key_modifier_mask modifier_mask, const Press_state press_state)
{
    erhe::window::Input_event event = make_event(erhe::window::Input_event_type::key_event);
    event.u.key_event = erhe::window::Key_event{.keycode = key, .modifier_mask = modifier_mask, .pressed = (press_state == Press_state::pressed)};
    add(event);
}

void Script_input::add_button(const erhe::window::Mouse_button button, const erhe::window::Key_modifier_mask modifier_mask, const Press_state press_state)
{
    erhe::window::Input_event event = make_event(erhe::window::Input_event_type::mouse_button_event);
    event.u.mouse_button_event = erhe::window::Mouse_button_event{.button = button, .pressed = (press_state == Press_state::pressed), .modifier_mask = modifier_mask};
    add(event);
}

void Script_input::move(const glm::vec2 position)
{
    begin_gesture();
    erhe::window::Input_event event = make_event(erhe::window::Input_event_type::mouse_move_event);
    event.u.mouse_move_event = erhe::window::Mouse_move_event{
        .x             = position.x,
        .y             = position.y,
        .dx            = position.x - m_position.x,
        .dy            = position.y - m_position.y,
        .modifier_mask = 0
    };
    add(event);
    m_position   = position;
    m_end_frame += settle_frame_count;
}

void Script_input::click(const glm::vec2 position, const erhe::window::Mouse_button button, const erhe::window::Key_modifier_mask modifier_mask)
{
    move(position);
    const bool has_shortcut = (modifier_mask & imgui_shortcut_modifier) != 0u;
    if (has_shortcut) {
        add_key(imgui_shortcut_key, modifier_mask, Press_state::pressed);
        ++m_end_frame;
    }
    add_button(button, modifier_mask, Press_state::pressed);
    ++m_end_frame;
    add_button(button, modifier_mask, Press_state::released);
    ++m_end_frame;
    if (has_shortcut) {
        add_key(imgui_shortcut_key, 0, Press_state::released);
    }
    end_gesture();
}

void Script_input::drag(const glm::vec2 from, const glm::vec2 to, const erhe::window::Mouse_button button)
{
    constexpr int step_count = 4;
    move(from);
    add_button(button, 0, Press_state::pressed);
    ++m_end_frame;
    for (int step = 1; step <= step_count; ++step) {
        move(from + ((to - from) * (static_cast<float>(step) / static_cast<float>(step_count))));
    }
    add_button(button, 0, Press_state::released);
    ++m_end_frame;
    end_gesture();
}

void Script_input::add_finger(const std::size_t finger, const erhe::window::Finger_phase phase, const glm::vec2 position, const double wait_s)
{
    const glm::vec2 delta = (phase == erhe::window::Finger_phase::down) ? glm::vec2{0.0f, 0.0f} : (position - m_fingers[finger]);
    erhe::window::Input_event event = make_event(erhe::window::Input_event_type::finger_event);
    event.u.finger_event = erhe::window::Finger_event{
        .id    = erhe::window::Finger_id{.device = script_finger_device, .finger = finger},
        .phase = phase,
        .x     = position.x,
        .y     = position.y,
        .dx    = delta.x,
        .dy    = delta.y
    };
    m_events.push_back(Timed_event{.frame = m_end_frame, .event = event, .finger_wait_s = wait_s});
    m_fingers[finger] = position;
}

void Script_input::release_finger(const std::size_t finger, const Finger_release release, const double wait_s)
{
    add_finger(finger, (release == Finger_release::lift) ? erhe::window::Finger_phase::up : erhe::window::Finger_phase::cancel, m_fingers[finger], wait_s);
}

void Script_input::begin_finger_gesture()
{
    add_focus(); // but the pointer does not enter
}

void Script_input::end_finger_gesture()
{
    m_end_frame += finger_tail_frame_count;
}

void Script_input::tap(const glm::vec2 position, const int count, const Finger_release release)
{
    begin_finger_gesture();
    for (int i = 0; i < count; ++i) {
        add_finger(0, erhe::window::Finger_phase::down, position, (i == 0) ? finger_pause_s : 0.0);
        ++m_end_frame;
        release_finger(0, release);
        ++m_end_frame;
    }
    end_finger_gesture();
}

void Script_input::long_press(const glm::vec2 position, const Finger_release release)
{
    begin_finger_gesture();
    add_finger(0, erhe::window::Finger_phase::down, position, finger_pause_s);
    ++m_end_frame;
    release_finger(0, release, long_press_s);
    end_finger_gesture();
}

void Script_input::drag_finger(const glm::vec2 from, const glm::vec2 by, const Finger_release release)
{
    begin_finger_gesture();
    add_finger(0, erhe::window::Finger_phase::down, from, finger_pause_s);
    m_end_frame += settle_frame_count; // ImGui has the press before the first motion
    for (int step = 1; step <= finger_step_count; ++step) {
        add_finger(0, erhe::window::Finger_phase::move, from + (by * (static_cast<float>(step) / static_cast<float>(finger_step_count))));
        ++m_end_frame;
    }
    release_finger(0, release);
    end_finger_gesture();
}

void Script_input::pinch(const glm::vec2 center, const glm::vec2 by, const float scale, const Finger_release release)
{
    constexpr float min_half_distance = 40.0f;
    const float     half_distance     = min_half_distance / std::min(1.0f, scale);
    begin_finger_gesture();
    for (int step = 0; step <= finger_step_count; ++step) {
        const float                      progress = static_cast<float>(step) / static_cast<float>(finger_step_count);
        const erhe::window::Finger_phase phase    = (step == 0) ? erhe::window::Finger_phase::down : erhe::window::Finger_phase::move;
        const glm::vec2                  offset{half_distance * (1.0f + (progress * (scale - 1.0f))), 0.0f};
        add_finger(0, phase, center + (by * progress) - offset, (step == 0) ? finger_pause_s : 0.0);
        add_finger(1, phase, center + (by * progress) + offset);
        ++m_end_frame;
    }
    release_finger(0, release);
    release_finger(1, release);
    end_finger_gesture();
}

void Script_input::wheel(const float steps)
{
    begin_gesture();
    erhe::window::Input_event event = make_event(erhe::window::Input_event_type::mouse_wheel_event);
    event.u.mouse_wheel_event = erhe::window::Mouse_wheel_event{.x = 0.0f, .y = steps, .modifier_mask = 0};
    add(event);
    ++m_end_frame;
    end_gesture();
}

void Script_input::press_key(const erhe::window::Keycode key, const erhe::window::Key_modifier_mask modifier_mask)
{
    begin_gesture();
    add_key(key, modifier_mask, Press_state::pressed);
    ++m_end_frame;
    add_key(key, modifier_mask, Press_state::released);
    if (modifier_mask != 0u) {
        ++m_end_frame;
        add_key(imgui_shortcut_key, 0, Press_state::released); // takes the modifiers back
    }
    end_gesture();
}

void Script_input::hold_shift(const erhe::window::Key_modifier_mask modifier_mask)
{
    begin_gesture();
    add_key(erhe::window::Key_left_shift, modifier_mask, (modifier_mask != 0u) ? Press_state::pressed : Press_state::released);
    ++m_end_frame;
    end_gesture();
}

void Script_input::enter_text(const std::string_view utf8_text)
{
    begin_gesture();
    for (std::string_view text = utf8_text; !text.empty();) {
        const std::size_t length = erhe::window::get_text_event_length(text);
        erhe::window::Input_event event = make_event(erhe::window::Input_event_type::text_event);
        event.u.text_event = erhe::window::Text_event{};
        std::copy_n(text.begin(), length, event.u.text_event.utf8_text);
        add(event);
        ++m_end_frame;
        text.remove_prefix(length);
    }
    end_gesture();
}

void Script_input::drop_files(std::vector<std::filesystem::path> paths)
{
    begin_gesture();
    erhe::window::Input_event event = make_event(erhe::window::Input_event_type::file_drop_event);
    event.file_drop_event = std::make_shared<const erhe::window::File_drop_event>(erhe::window::File_drop_event{.paths = std::move(paths)});
    add(event);
    ++m_end_frame;
    end_gesture();
}

// ImGui takes a press as a double click when it comes soon after another one at the same place
auto Script_input::would_be_double_click(const erhe::window::Input_event& press) const -> bool
{
    const ImGuiIO&              io     = m_imgui_context.IO;
    const ImGuiMouseButton      button = static_cast<ImGuiMouseButton>(press.u.mouse_button_event.button);
    const ImVec2                clicked_position = io.MouseClickedPos[button];
    const glm::vec2             delta  = m_position - glm::vec2{clicked_position.x, clicked_position.y};
    const bool                  is_same_place = glm::dot(delta, delta) < (io.MouseDoubleClickMaxDist * io.MouseDoubleClickMaxDist);
    return is_same_place && ((m_imgui_context.Time - io.MouseClickedTime[button]) < static_cast<double>(io.MouseDoubleClickTime));
}

void Script_input::update()
{
    if (m_last_finger_frame.has_value() && (m_last_finger_frame.value() != m_imgui_context.FrameCount)) {
        m_last_finger_time = m_imgui_context.Time;
        m_last_finger_frame.reset();
    }
    if (!is_busy()) {
        return;
    }
    const int64_t timestamp_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    while ((m_next_event < m_events.size()) && (m_events[m_next_event].frame == m_frame)) {
        erhe::window::Input_event event    = m_events[m_next_event].event;
        const bool                is_press = (event.type == erhe::window::Input_event_type::mouse_button_event) && event.u.mouse_button_event.pressed;
        if (is_press && would_be_double_click(event)) {
            return; // the same again in the next frame
        }
        if (event.type == erhe::window::Input_event_type::finger_event) {
            const double wait_s = m_events[m_next_event].finger_wait_s;
            if ((wait_s > 0.0) && (m_last_finger_frame.has_value() || (m_imgui_context.Time < (m_last_finger_time + wait_s)))) {
                return;
            }
            m_last_finger_frame = m_imgui_context.FrameCount;
        }
        event.timestamp_ns = timestamp_ns;
        m_context_window.inject_input_event(event);
        ++m_next_event;
    }
    ++m_frame;
    if (m_frame > m_end_frame) {
        m_events.clear();
        m_next_event = 0;
        m_frame      = 0;
        m_end_frame  = 0;
    }
}

auto Script_input::is_busy() const -> bool
{
    return !m_events.empty();
}

} // namespace erhe::imgui

#include "erhe_imgui/finger_mouse.hpp"

#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_window/gesture_recognizer.hpp"

#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cfloat>
#include <cmath>

namespace erhe::imgui {

using erhe::window::Finger_event;
using erhe::window::Finger_id;
using erhe::window::Finger_phase;

namespace {

const erhe::window::Gesture_settings gesture_settings{}; // the threshold and the time of a long press, as gestures have them
const double long_press_time_s = static_cast<double>(gesture_settings.long_press_time_ns) / 1'000'000'000.0;

// Whether the finger at position is inside the part of the window that scrolls, not on a title or scroll bar
[[nodiscard]] auto is_in_scrolled_part(const ImGuiWindow& window, const glm::vec2 position) -> bool
{
    return window.InnerRect.Contains(ImVec2{position.x, position.y});
}

[[nodiscard]] auto get_parent_to_scroll(const ImGuiWindow& window) -> ImGuiWindow*
{
    const bool is_child = ((window.Flags & ImGuiWindowFlags_ChildWindow) != 0) && ((window.Flags & ImGuiWindowFlags_Popup) == 0);
    return is_child ? window.ParentWindow : nullptr;
}

[[nodiscard]] auto can_scroll(const ImGuiWindow& window, const int axis) -> bool
{
    return ((window.Flags & ImGuiWindowFlags_NoScrollWithMouse) == 0) && (window.ScrollMax[axis] > 0.0f);
}

[[nodiscard]] auto can_scroll_any(const ImGuiWindow* window) -> bool
{
    for (; window != nullptr; window = get_parent_to_scroll(*window)) {
        if (can_scroll(*window, 0) || can_scroll(*window, 1)) {
            return true;
        }
    }
    return false;
}

// The innermost one that has room in the direction of the way of the finger, else the innermost one of the axis
[[nodiscard]] auto find_scroll_window(ImGuiWindow* window, const int axis, const float way) -> ImGuiWindow*
{
    ImGuiWindow* of_axis = nullptr;
    for (; window != nullptr; window = get_parent_to_scroll(*window)) {
        if (!can_scroll(*window, axis)) {
            continue;
        }
        const bool has_room = (way > 0.0f) ? (window->Scroll[axis] > 0.0f) : (window->Scroll[axis] < window->ScrollMax[axis]);
        if (has_room) {
            return window;
        }
        of_axis = (of_axis != nullptr) ? of_axis : window;
    }
    return of_axis;
}

}

void update_input_trickling(ImGuiContext& imgui_context)
{
    unsigned int                        changed_buttons = 0;
    ImBitArray<ImGuiKey_NamedKey_COUNT> changed_keys;
    bool                                is_repeated = false; // the queue has changes only: ImGui filters the rest
    for (const ImGuiInputEvent& event : imgui_context.InputEventsQueue) {
        if (event.Type == ImGuiInputEventType_MouseButton) {
            const unsigned int bit = 1u << event.MouseButton.Button;
            is_repeated     = is_repeated || ((changed_buttons & bit) != 0u);
            changed_buttons = changed_buttons | bit;
        } else if ((event.Type == ImGuiInputEventType_Key) && ImGui::IsNamedKey(event.Key.Key)) { // a modifier alone does nothing
            const int index = event.Key.Key - ImGuiKey_NamedKey_BEGIN;
            is_repeated = is_repeated || changed_keys.TestBit(index);
            changed_keys.SetBit(index);
        }
    }
    // Not in every frame: a wheel and a motion in each frame would then fall behind without end (doc/erhe/imgui.md "Presses within one frame").
    imgui_context.IO.ConfigInputTrickleEventQueue = is_repeated;
}

Finger_mouse::Finger_mouse(ImGuiContext& imgui_context, Imgui_item_recorder& item_recorder)
    : m_imgui_context{imgui_context}
    , m_item_recorder{item_recorder}
{
}

void Finger_mouse::set_pending_time(const double time_s)
{
    m_pending_time_s = time_s;
}

auto Finger_mouse::get_time() const -> double
{
    return m_imgui_context.Time + m_pending_time_s;
}

void Finger_mouse::on_frame_missed()
{
    if (m_steps.empty()) {
        return;
    }
    m_steps.clear();
    m_steps.push_back(Step{.type = Step_type::cancel, .position = m_drag.position});
    m_mouse_finger.reset(); // one that is still down stays ImGui's, and does nothing until it is lifted
}

auto Finger_mouse::is_busy() const -> bool
{
    return !m_fingers.empty() || !m_steps.empty();
}

auto Finger_mouse::find_window_at(const glm::vec2 position) const -> ImGuiWindow*
{
    ImGuiContext* const previous_context = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(&m_imgui_context);
    ImGuiWindow* window = nullptr;
    ImGui::FindHoveredWindowEx(ImVec2{position.x, position.y}, true, &window, nullptr);
    ImGui::SetCurrentContext(previous_context);
    return window;
}

auto Finger_mouse::choose_owner(const glm::vec2 position, const std::span<const ImGuiID> finger_window_ids) const -> Finger_owner
{
    if (!m_imgui_context.OpenPopupStack.empty()) {
        return Finger_owner::imgui; // a tap beside a popup closes it
    }
    const ImVec2       imgui_position{position.x, position.y};
    const ImGuiWindow* window = find_window_at(position);
    if (window == nullptr) {
        return Finger_owner::application;
    }
    const ImGuiWindow* const root             = window->RootWindow;
    const bool               is_finger_window = std::find(finger_window_ids.begin(), finger_window_ids.end(), root->ID) != finger_window_ids.end();
    return (is_finger_window && root->InnerRect.Contains(imgui_position)) ? Finger_owner::application : Finger_owner::imgui;
}

auto Finger_mouse::on_finger_event(const Finger_event& event, const std::span<const ImGuiID> finger_window_ids) -> Finger_owner
{
    if (event.phase == Finger_phase::down) {
        if (choose_owner(glm::vec2{event.x, event.y}, finger_window_ids) == Finger_owner::application) {
            return Finger_owner::application;
        }
        m_fingers.push_back(event.id);
        if (!m_mouse_finger.has_value()) {
            m_mouse_finger = event.id;
        }
    } else if (std::find(m_fingers.begin(), m_fingers.end(), event.id) == m_fingers.end()) {
        return Finger_owner::application;
    }

    const bool is_mouse = m_mouse_finger == event.id;
    if (is_mouse) {
        add_mouse_steps(event);
    }
    if ((event.phase == Finger_phase::up) || (event.phase == Finger_phase::cancel)) {
        std::erase(m_fingers, event.id);
        if (is_mouse) {
            m_mouse_finger.reset();
        }
    }
    return Finger_owner::imgui;
}

void Finger_mouse::add_move_step(const glm::vec2 position)
{
    if (!m_steps.empty() && (m_steps.back().type == Step_type::move) && (m_steps.back().probe == Press_probe::none)) {
        m_steps.back().position = position;
    } else {
        m_steps.push_back(Step{.type = Step_type::move, .position = position});
    }
}

void Finger_mouse::start_drag(const glm::vec2 position)
{
    const ImGuiWindow* const window = find_window_at(position);
    const bool is_undecided = (window != nullptr) && is_in_scrolled_part(*window, position) && can_scroll_any(window);
    m_drag = Drag{
        .use           = is_undecided ? Drag_use::undecided : Drag_use::item,
        .down_position = position,
        .position      = position,
        .down_time     = get_time(),
        .down_window   = (window != nullptr) ? window->ID : 0
    };
    // an item is hovered before it is pressed
    m_steps.push_back(Step{.type = Step_type::move, .position = position, .probe = Press_probe::watch});
    if (!is_undecided) {
        m_steps.push_back(Step{.type = Step_type::press, .position = position});
    }
}

void Finger_mouse::press_drag()
{
    m_drag.use = Drag_use::item;
    m_steps.push_back(Step{.type = Step_type::press, .position = m_drag.down_position});
}

void Finger_mouse::decide_drag()
{
    const glm::vec2 way  = m_drag.position - m_drag.down_position;
    const int       axis = (std::abs(way.x) >= std::abs(way.y)) ? 0 : 1;
    // Sliders, drag fields and text fields take a horizontal finger themselves
    const bool is_of_item = m_drag.is_probed && (m_item_recorder.is_hovered_item_dragging() || ((axis == 0) && m_item_recorder.is_hovered_item_inputable()));

    ImGuiContext* const previous_context = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(&m_imgui_context);
    ImGuiWindow* const down_window = ImGui::FindWindowByID(m_drag.down_window);
    ImGui::SetCurrentContext(previous_context);

    ImGuiWindow* const window = is_of_item ? nullptr : find_scroll_window(down_window, axis, way[axis]);
    if (window == nullptr) {
        press_drag();
        add_move_step(m_drag.position);
        return;
    }
    m_drag.use           = Drag_use::scroll;
    m_drag.scroll_window = window->ID;
    m_drag.anchor        = m_drag.down_position;
    m_drag.anchor_scroll = glm::vec2{window->Scroll.x, window->Scroll.y};
    m_steps.push_back(Step{.type = Step_type::clear, .position = m_drag.position}); // nothing stays hovered
    apply_scroll();
}

void Finger_mouse::apply_scroll()
{
    ImGuiContext* const previous_context = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(&m_imgui_context);
    ImGuiWindow* const window = ImGui::FindWindowByID(m_drag.scroll_window);
    if (window != nullptr) {
        for (int axis = 0; axis < 2; ++axis) {
            if (window->ScrollMax[axis] <= 0.0f) {
                continue;
            }
            const float wanted = m_drag.anchor_scroll[axis] - (m_drag.position[axis] - m_drag.anchor[axis]);
            const float scroll = std::clamp(wanted, 0.0f, window->ScrollMax[axis]);
            if (scroll != wanted) { // at an end: the way back starts at once
                m_drag.anchor       [axis] = m_drag.position[axis];
                m_drag.anchor_scroll[axis] = scroll;
            }
            if (axis == 0) {
                ImGui::SetScrollX(window, scroll);
            } else {
                ImGui::SetScrollY(window, scroll);
            }
        }
    }
    ImGui::SetCurrentContext(previous_context);
}

void Finger_mouse::end_drag(const glm::vec2 position)
{
    if (m_drag.use == Drag_use::undecided) {
        if (m_drag.has_moved) {
            decide_drag();
        } else {
            press_drag();
        }
    }
    if (m_drag.use == Drag_use::scroll) {
        apply_scroll();
        return;
    }
    const bool is_long_press = !m_drag.has_moved && ((get_time() - m_drag.down_time) >= long_press_time_s);
    if (is_long_press && m_drag.is_probed && m_item_recorder.is_hovered_item_long_pressing()) {
        m_steps.push_back(Step{.type = Step_type::cancel, .position = position}); // the item has acted on the press
        return;
    }
    m_steps.push_back(Step{.type = Step_type::release, .position = position});
    m_steps.push_back(Step{.type = Step_type::clear, .position = position});
}

void Finger_mouse::add_mouse_steps(const Finger_event& event)
{
    const glm::vec2 position{event.x, event.y};
    if (event.phase != Finger_phase::down) {
        const float threshold = gesture_settings.drag_threshold_dp * m_pixels_per_dp;
        m_drag.position  = position;
        m_drag.has_moved = m_drag.has_moved || (glm::distance(position, m_drag.down_position) > threshold);
    }
    switch (event.phase) {
        case Finger_phase::down: {
            start_drag(position);
            break;
        }
        case Finger_phase::move: {
            if (m_drag.use == Drag_use::item) {
                add_move_step(position);
            } else if (m_drag.use == Drag_use::scroll) {
                apply_scroll(); // the window takes the offset at its next Begin()
            }
            break;
        }
        case Finger_phase::up: {
            end_drag(position);
            break;
        }
        case Finger_phase::cancel: {
            while (!m_steps.empty() && ((m_steps.back().type == Step_type::move) || (m_steps.back().type == Step_type::press))) {
                m_steps.pop_back(); // of this finger: the steps of one before it end with clear or cancel
            }
            m_steps.push_back(Step{.type = Step_type::cancel, .position = position});
            break;
        }
    }
}

void Finger_mouse::update(const float pixels_per_dp)
{
    m_pixels_per_dp = pixels_per_dp;
    m_item_recorder.end_hovered_item_watch(); // of the last frame

    ImGuiIO& io = m_imgui_context.IO;
    if (io.ConfigInputTrickleEventQueue) { // a step is for one frame, which trickling could split
        return;
    }
    if (m_mouse_finger.has_value() && (m_drag.use == Drag_use::undecided) && m_drag.is_probed) {
        if (m_drag.has_moved) {
            decide_drag();
        } else if ((get_time() - m_drag.down_time) >= long_press_time_s) {
            press_drag(); // a finger that has rested is the item's
        }
    }
    if (m_steps.empty()) {
        return;
    }
    const Step step = m_steps.front();
    m_steps.erase(m_steps.begin());
    if (step.probe == Press_probe::watch) {
        m_item_recorder.watch_hovered_item();
        m_drag.is_probed = true;
    }

    io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
    switch (step.type) {
        case Step_type::move: {
            io.AddMousePosEvent(step.position.x, step.position.y);
            break;
        }
        case Step_type::press: {
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, true);
            break;
        }
        case Step_type::release: {
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            break;
        }
        case Step_type::clear: {
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            break;
        }
        case Step_type::cancel: {
            io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
            io.AddMouseButtonEvent(ImGuiMouseButton_Left, false);
            break;
        }
    }
    io.AddMouseSourceEvent(ImGuiMouseSource_Mouse); // of the mouse events that follow
}

} // namespace erhe::imgui

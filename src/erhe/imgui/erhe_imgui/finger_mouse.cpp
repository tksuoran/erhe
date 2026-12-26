#include "erhe_imgui/finger_mouse.hpp"

#include <imgui/imgui_internal.h>

#include <algorithm>
#include <cfloat>

namespace erhe::imgui {

using erhe::window::Finger_event;
using erhe::window::Finger_id;
using erhe::window::Finger_phase;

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

Finger_mouse::Finger_mouse(ImGuiContext& imgui_context)
    : m_imgui_context{imgui_context}
{
}

auto Finger_mouse::choose_owner(const glm::vec2 position, const std::span<const ImGuiID> finger_window_ids) const -> Finger_owner
{
    if (!m_imgui_context.OpenPopupStack.empty()) {
        return Finger_owner::imgui; // a tap beside a popup closes it
    }
    ImGuiContext* const previous_context = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(&m_imgui_context);
    const ImVec2 imgui_position{position.x, position.y};
    ImGuiWindow* window = nullptr;
    ImGui::FindHoveredWindowEx(imgui_position, true, &window, nullptr);
    ImGui::SetCurrentContext(previous_context);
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

void Finger_mouse::add_mouse_steps(const Finger_event& event)
{
    const glm::vec2 position{event.x, event.y};
    switch (event.phase) {
        case Finger_phase::down: {
            m_steps.push_back(Step{.type = Step_type::move, .position = position}); // an item is hovered before it is pressed
            m_steps.push_back(Step{.type = Step_type::press, .position = position});
            break;
        }
        case Finger_phase::move: {
            if (!m_steps.empty() && (m_steps.back().type == Step_type::move)) {
                m_steps.back().position = position;
            } else {
                m_steps.push_back(Step{.type = Step_type::move, .position = position});
            }
            break;
        }
        case Finger_phase::up: {
            m_steps.push_back(Step{.type = Step_type::release, .position = position});
            m_steps.push_back(Step{.type = Step_type::clear, .position = position});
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

void Finger_mouse::update()
{
    ImGuiIO& io = m_imgui_context.IO;
    if (m_steps.empty() || io.ConfigInputTrickleEventQueue) { // a step is for one frame, which trickling could split
        return;
    }
    const Step step = m_steps.front();
    m_steps.erase(m_steps.begin());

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

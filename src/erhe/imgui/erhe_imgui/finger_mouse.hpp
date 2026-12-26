#pragma once

#include "erhe_window/window_event_handler.hpp"

#include <glm/glm.hpp>
#include <imgui/imgui.h>

#include <optional>
#include <span>
#include <vector>

namespace erhe::imgui {

enum class Finger_owner : unsigned int {
    application = 0,
    imgui
};

// Lets ImGui spread its queued input over frames when one frame would lose a press; right before ImGui::NewFrame().
void update_input_trickling(ImGuiContext& imgui_context);

// The fingers that ImGui takes, and the one of them that is its mouse (doc/erhe/imgui.md "Fingers").
class Finger_mouse
{
public:
    explicit Finger_mouse(ImGuiContext& imgui_context);

    // The owner is chosen by the down event and is the same until the finger is gone. finger_window_ids: the ImGui windows whose fingers are the application's.
    auto on_finger_event(const erhe::window::Finger_event& event, std::span<const ImGuiID> finger_window_ids) -> Finger_owner;

    // Right before ImGui::NewFrame(), after update_input_trickling(): gives ImGui what one frame can take.
    void update();

private:
    enum class Step_type : unsigned int {
        move = 0,
        press,
        release,
        clear, // of the position, so that nothing stays hovered
        cancel // clear and release in one frame: no item sees a release over it, no slider a drag to nowhere
    };

    class Step
    {
    public:
        Step_type type;
        glm::vec2 position;
    };

    [[nodiscard]] auto choose_owner(glm::vec2 position, std::span<const ImGuiID> finger_window_ids) const -> Finger_owner;
    void add_mouse_steps(const erhe::window::Finger_event& event);

    ImGuiContext&                          m_imgui_context;
    std::vector<erhe::window::Finger_id>   m_fingers; // that are down and ImGui's
    std::optional<erhe::window::Finger_id> m_mouse_finger;
    std::vector<Step>                      m_steps;   // one for each coming frame
};

} // namespace erhe::imgui

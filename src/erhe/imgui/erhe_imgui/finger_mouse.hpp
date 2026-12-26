#pragma once

#include "erhe_window/window_event_handler.hpp"

#include <glm/glm.hpp>
#include <imgui/imgui.h>

#include <optional>
#include <span>
#include <vector>

struct ImGuiWindow;

namespace erhe::imgui {

class Imgui_item_recorder;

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
    // item_recorder: of this context; it tells what the item under a finger takes itself: a drag, a long press
    Finger_mouse(ImGuiContext& imgui_context, Imgui_item_recorder& item_recorder);

    // The owner is chosen by the down event and is the same until the finger is gone. finger_window_ids: the ImGui windows whose fingers are the application's.
    auto on_finger_event(const erhe::window::Finger_event& event, std::span<const ImGuiID> finger_window_ids) -> Finger_owner;

    // The time since the last frame, which ImGui gets with the next one; before on_finger_event() and update().
    void set_pending_time(double time_s);

    // A finger is down or has steps left, so ImGui needs another frame
    [[nodiscard]] auto is_busy() const -> bool;

    // An update without a frame: what waits would act later on whatever is there then, so it becomes one cancel
    void on_frame_missed();

    // Right before ImGui::NewFrame(), after update_input_trickling(): gives ImGui what one frame can take.
    void update(float pixels_per_dp);

private:
    enum class Step_type : unsigned int {
        move = 0,
        press,
        release,
        clear, // of the position, so that nothing stays hovered
        cancel // clear and release in one frame: no item sees a release over it, no slider a drag to nowhere
    };

    // Whose the mouse finger is, decided once (doc/erhe/imgui.md "Scrolling by drag")
    enum class Drag_use : unsigned int {
        undecided = 0, // not pressed yet: a window under the finger can scroll
        item,          // pressed: ImGui has the finger
        scroll         // never pressed
    };

    enum class Press_probe : unsigned int {
        none = 0,
        watch // the frame of this step tells what the item under the finger is
    };

    class Step
    {
    public:
        Step_type   type;
        glm::vec2   position;
        Press_probe probe{Press_probe::none};
    };

    class Drag
    {
    public:
        Drag_use  use          {Drag_use::item};
        glm::vec2 down_position{0.0f, 0.0f};
        glm::vec2 position     {0.0f, 0.0f};
        double    down_time    {0.0};  // of get_time()
        bool      has_moved    {false}; // further than the drag threshold, at any time
        bool      is_probed    {false}; // the frame with the pointer at down_position has been given to ImGui
        ImGuiID   down_window  {0};
        ImGuiID   scroll_window{0};
        glm::vec2 anchor       {0.0f, 0.0f}; // finger position that goes with anchor_scroll
        glm::vec2 anchor_scroll{0.0f, 0.0f};
    };

    [[nodiscard]] auto choose_owner(glm::vec2 position, std::span<const ImGuiID> finger_window_ids) const -> Finger_owner;
    [[nodiscard]] auto find_window_at(glm::vec2 position) const -> ImGuiWindow*;
    [[nodiscard]] auto get_time() const -> double;
    void add_mouse_steps(const erhe::window::Finger_event& event);
    void add_move_step  (glm::vec2 position);
    void start_drag     (glm::vec2 position);
    void press_drag     ();                   // the item has the finger
    void decide_drag    ();                   // item or scroll, for a finger that has moved
    void apply_scroll   ();
    void end_drag       (glm::vec2 position);

    ImGuiContext&                          m_imgui_context;
    Imgui_item_recorder&                   m_item_recorder;
    std::vector<erhe::window::Finger_id>   m_fingers; // that are down and ImGui's
    std::optional<erhe::window::Finger_id> m_mouse_finger;
    std::vector<Step>                      m_steps;   // one for each coming frame
    Drag                                   m_drag;    // of the mouse finger
    float                                  m_pixels_per_dp{1.0f};
    double                                 m_pending_time_s{0.0};
};

} // namespace erhe::imgui

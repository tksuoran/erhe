#pragma once

#include "erhe_imgui/script_input.hpp"

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <deque>
#include <functional>
#include <optional>
#include <string>

namespace erhe::window { class Context_window; }

namespace erhe::imgui {

class Imgui_host;
class Item_record;

// Plays a JSON list of steps through the window events; an application derives from it to add
// steps and wait conditions (doc/erhe/imgui.md "Input script")
class Input_script
{
public:
    class Context
    {
    public:
        erhe::window::Context_window&           context_window;
        Imgui_host&                             imgui_host;
        std::function<bool(const std::string&)> write_screenshot; // of the last frame
    };

    Input_script(const Context& context, const std::string& path);
    virtual ~Input_script() noexcept;

    Input_script  (const Input_script&) = delete;
    auto operator=(const Input_script&) -> Input_script& = delete;

    // Before the window polls its events, once per frame
    void update();

    [[nodiscard]] auto is_finished() const -> bool;
    [[nodiscard]] auto has_failed () const -> bool;

protected:
    enum class Step_state : unsigned int {
        running = 0,
        done,
        failed
    };

    enum class Item_filter : unsigned int {
        all = 0,
        disabled
    };

    // Items are found in a frame that was recorded on request
    enum class Item_phase : unsigned int {
        record = 0,
        look
    };

    // An override handles its own names and passes the others on
    [[nodiscard]] virtual auto run_step        (const nlohmann::json& step) -> Step_state;
    [[nodiscard]] virtual auto is_condition_met(const std::string& name, const nlohmann::json& value) -> bool;

    // Whether the step can go on now; an override that says no sets m_status
    [[nodiscard]] virtual auto is_ready() -> bool;

    void fail(const std::string& reason);

    // Where a finger goes down: an item as in find_item(), or a pixel of the window with "x" and "y"
    [[nodiscard]] virtual auto find_place(const nlohmann::json& arguments) -> std::optional<glm::vec2>;

    // The center of an item that can be clicked and has stayed at its place for a frame
    [[nodiscard]] auto find_item      (const nlohmann::json& arguments) -> std::optional<glm::vec2>;
    [[nodiscard]] auto find_record_now(const nlohmann::json& arguments) const -> const Item_record*;
    [[nodiscard]] auto list_items     (Item_filter filter) const -> nlohmann::json; // the window and the label of each item of the recorded frame, clipped ones too
    [[nodiscard]] auto list_item_rects(float pixels_per_dp) const -> nlohmann::json; // of the same items, and those without a label

    Script_input m_input;

    // Of the current step
    int         m_phase     {0};
    Item_phase  m_item_phase{Item_phase::record};
    std::string m_status; // what it waits for, for the message when the time is over

private:
    void begin_step();

    [[nodiscard]] auto load_steps(const std::string& path) -> bool; // in front of the steps that are left

    [[nodiscard]] auto run_wait          (const nlohmann::json& conditions) -> Step_state;
    [[nodiscard]] auto run_click         (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_enter         (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_drag_item     (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_paste         (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_load_clipboard(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_save_clipboard(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_wheel         (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_hold_shift    (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_key           (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_tap           (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_long_press    (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_drag_finger   (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_pinch         (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_drop_files    (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_screenshot    (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_run           (const nlohmann::json& arguments) -> Step_state;

    [[nodiscard]] auto find_item_now(const nlohmann::json& arguments) const -> std::optional<glm::vec2>;

    Imgui_host&                             m_imgui_host;
    std::function<bool(const std::string&)> m_write_screenshot;
    std::deque<nlohmann::json>              m_steps;
    int                                     m_step_number{0};
    std::chrono::steady_clock::time_point   m_deadline;
    bool                                    m_has_failed {false};
    std::optional<glm::vec2>                m_item_position; // of the current step
};

} // namespace erhe::imgui

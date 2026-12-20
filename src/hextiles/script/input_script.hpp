#pragma once

#include "coordinate.hpp"
#include "script/script_input.hpp"

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <chrono>
#include <deque>
#include <functional>
#include <optional>
#include <string>

namespace erhe::imgui  { class Imgui_host; class Item_record; }
namespace erhe::window { class Context_window; }

namespace hextiles {

class Map_window;
class Menu_window;
class Tile_renderer;

// Plays a JSON list of steps through the windows; the steps are described in doc/hextiles.md "Script"
class Input_script
{
public:
    class Context
    {
    public:
        erhe::window::Context_window&           context_window;
        erhe::imgui::Imgui_host&                imgui_host;
        Map_window&                             map_window;
        Menu_window&                            menu_window;
        Tile_renderer&                          tile_renderer;
        std::function<bool(const std::string&)> write_screenshot; // of the last frame
    };

    Input_script(const Context& context, const std::string& path);

    // Before the window polls its events, once per frame
    void update();

    [[nodiscard]] auto is_finished() const -> bool;
    [[nodiscard]] auto has_failed () const -> bool;

private:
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

    void begin_step();
    void fail      (const std::string& reason);

    [[nodiscard]] auto load_steps(const std::string& path) -> bool; // in front of the steps that are left
    [[nodiscard]] auto run_step  (const nlohmann::json& step) -> Step_state;

    [[nodiscard]] auto run_host      (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_join      (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_wait      (const nlohmann::json& conditions) -> Step_state;
    [[nodiscard]] auto run_click     (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_enter     (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_drag_item (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_paste     (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_load_clipboard(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_save_clipboard(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_click_hex (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_point_hex (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_map_view  (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_map_sprites(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_map_markers(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_tile_set   (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_point_map (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_click_map (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_drag_map  (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_wheel     (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto point_at_map  (const nlohmann::json& arguments) -> std::optional<glm::vec2>; // once the map has the pointer there
    [[nodiscard]] auto point_at_hex  (Tile_coordinate hex) -> std::optional<glm::vec2>; // the center, once the pointer is on the hex
    [[nodiscard]] auto run_hold_shift(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_key       (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_replay_to (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_open_recording(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_continue      (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_drag_timeline (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_presentation_time(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_screenshot(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_view      (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_run       (const nlohmann::json& arguments) -> Step_state;

    [[nodiscard]] auto is_condition_met(const std::string& name, const nlohmann::json& value) -> bool;

    // The center of an item that can be clicked and has stayed at its place for a frame
    [[nodiscard]] auto find_item      (const nlohmann::json& arguments) -> std::optional<glm::vec2>;
    [[nodiscard]] auto list_items     (Item_filter filter) const -> nlohmann::json; // the window and the label of each item of the recorded frame
    [[nodiscard]] auto find_item_now  (const nlohmann::json& arguments) const -> std::optional<glm::vec2>;
    [[nodiscard]] auto find_record_now(const nlohmann::json& arguments) const -> const erhe::imgui::Item_record*;

    Context                               m_context;
    Script_input                          m_input;
    std::deque<nlohmann::json>            m_steps;
    int                                   m_step_number{0};
    std::chrono::steady_clock::time_point m_deadline;
    bool                                  m_has_failed {false};

    // Of the current step
    int                      m_phase     {0};
    Item_phase               m_item_phase{Item_phase::record};
    std::optional<glm::vec2> m_item_position;
    std::string              m_status; // what it waits for, for the message when the time is over
};

} // namespace hextiles

#pragma once

#include "coordinate.hpp"

#include "erhe_imgui/input_script.hpp"

#include <glm/glm.hpp>
#include <nlohmann/json.hpp>

#include <functional>
#include <optional>
#include <string>

namespace erhe::commands { class Commands; }
namespace erhe::imgui  { class Imgui_host; }
namespace erhe::window { class Context_window; }

namespace power_deluxe {

class Frame_counts;
class Map_window;
class Menu_window;
class Program_clock;
class Tile_renderer;
class Touch_ui;

// The steps and conditions of the game (doc/power_deluxe.md "Script") on top of the shared ones
class Input_script : public erhe::imgui::Input_script
{
public:
    class Context
    {
    public:
        const erhe::commands::Commands&         commands;
        erhe::window::Context_window&           context_window;
        erhe::imgui::Imgui_host&                imgui_host;
        Map_window&                             map_window;
        Menu_window&                            menu_window;
        Tile_renderer&                          tile_renderer;
        const Touch_ui&                         touch_ui;
        const Frame_counts&                     frame_counts;
        Program_clock&                          clock;
        std::function<bool(const std::string&)> write_screenshot; // of the last frame
    };

    Input_script(const Context& context, const std::string& path);

private:
    [[nodiscard]] auto run_step        (const nlohmann::json& step) -> Step_state override;
    [[nodiscard]] auto is_condition_met(const std::string& name, const nlohmann::json& value) -> bool override;
    [[nodiscard]] auto find_place      (const nlohmann::json& arguments) -> std::optional<glm::vec2> override; // also a hex, scrolled into view
    [[nodiscard]] auto is_ready        () -> bool override; // not while the session is replaced or a command has no result

    [[nodiscard]] auto run_host      (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_host_parameters(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_join      (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_click_hex (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_point_hex (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_map_view  (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_map_sprites(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_map_markers(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_tile_set   (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_point_map (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_point_window(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_click_map (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_drag_map  (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto point_at_map  (const nlohmann::json& arguments) -> std::optional<glm::vec2>; // once the map has the pointer there
    [[nodiscard]] auto point_at_hex  (Tile_coordinate hex) -> std::optional<glm::vec2>; // the center, once the pointer is on the hex
    [[nodiscard]] auto run_replay_to (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_open_recording(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_continue      (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_drag_timeline (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_presentation_time(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_advance_time(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_background(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_view      (const nlohmann::json& arguments) -> Step_state;

    Context m_context;
};

} // namespace power_deluxe

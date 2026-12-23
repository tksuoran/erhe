#pragma once

#include "erhe_imgui/input_script.hpp"

#include <nlohmann/json.hpp>

#include <functional>
#include <string>

namespace erhe::imgui  { class Imgui_host; }
namespace erhe::window { class Context_window; }

namespace bfxr {

class Audio_output;
class Collection_model;
class File_commands;
class File_dialog;

// The steps and conditions of the program (doc/bfxr.md "Script") on top of the shared ones
class Input_script : public erhe::imgui::Input_script
{
public:
    class Context
    {
    public:
        erhe::window::Context_window&           context_window;
        erhe::imgui::Imgui_host&                imgui_host;
        Collection_model&                       model;
        File_commands&                          file_commands;
        File_dialog&                            file_dialog;
        const Audio_output&                     audio_output;
        std::function<bool(const std::string&)> write_screenshot; // of the last frame
    };

    Input_script(const Context& context, const std::string& path);

private:
    [[nodiscard]] auto run_step        (const nlohmann::json& step) -> Step_state override;
    [[nodiscard]] auto is_condition_met(const std::string& name, const nlohmann::json& value) -> bool override;

    [[nodiscard]] auto run_file_command(const nlohmann::json& arguments, bool (File_commands::*command)(const std::string&)) -> Step_state;
    [[nodiscard]] auto run_hover       (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_hold_mouse  (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_scroll_to   (const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_answer_dialog(const nlohmann::json& arguments) -> Step_state;
    [[nodiscard]] auto run_view        (const nlohmann::json& arguments) -> Step_state;

    Context m_context;
};

} // namespace bfxr

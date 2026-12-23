#include "script/input_script.hpp"

#include "audio_output.hpp"
#include "collection.hpp"
#include "file_commands.hpp"
#include "file_dialog.hpp"
#include "script/view_summary.hpp"

#include "erhe_file/file.hpp"
#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_window/window.hpp"

#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <chrono>
#include <cstdint>

namespace bfxr {

Input_script::Input_script(const Context& context, const std::string& path)
    : erhe::imgui::Input_script{
        erhe::imgui::Input_script::Context{
            .context_window   = context.context_window,
            .imgui_host       = context.imgui_host,
            .write_screenshot = context.write_screenshot
        },
        path
    }
    , m_context{context}
{
}

auto Input_script::run_step(const nlohmann::json& step) -> Step_state
{
    if (step.contains("open_path")) { return run_file_command(step.at("open_path"), &File_commands::open_path); }
    if (step.contains("save_path")) { return run_file_command(step.at("save_path"), &File_commands::save_path); }
    if (step.contains("hover"    )) { return run_hover       (step.at("hover"    )); }
    if (step.contains("scroll_to")) { return run_scroll_to   (step.at("scroll_to")); }
    if (step.contains("hold_mouse")) { return run_hold_mouse(step.at("hold_mouse")); }
    if (step.contains("answer_dialog")) { return run_answer_dialog(step.at("answer_dialog")); }
    if (step.contains("view"     )) { return run_view        (step.at("view"     )); }
    return erhe::imgui::Input_script::run_step(step);
}

auto Input_script::is_condition_met(const std::string& name, const nlohmann::json& value) -> bool
{
    const Collection_model&  model    = m_context.model;
    const Sound_tab&         tab      = model.get_active_tab();
    const Sound_entry* const selected = tab.get_selected_sound();
    if (name == "playing") {
        return m_context.audio_output.get_playback_state().is_playing == value.get<bool>();
    }
    if (name == "min_play_count") {
        return m_context.audio_output.get_play_count() >= value.get<int>();
    }
    if (name == "rendering") {
        return model.is_rendering() == value.get<bool>();
    }
    if (name == "tab") {
        return tab.get_synth().get_name() == value.get<std::string>();
    }
    if (name == "sound_count") {
        return tab.get_sounds().size() == value.get<std::size_t>();
    }
    if (name == "selected_sound") {
        return value.is_null() ? (selected == nullptr) : ((selected != nullptr) && (selected->file.name == value.get<std::string>()));
    }
    if (name == "modified") {
        return ((selected != nullptr) && selected->is_modified) == value.get<bool>();
    }
    if (name == "dialog") {
        const std::optional<File_dialog_request>& request = m_context.file_dialog.get_request();
        return value.is_null() ? !request.has_value() : (request.has_value() && (value.get<std::string>() == c_str(request->type)));
    }
    if (name == "status") {
        return m_context.file_commands.get_status().find(value.get<std::string>()) != std::string::npos;
    }
    return erhe::imgui::Input_script::is_condition_met(name, value);
}

auto Input_script::run_file_command(const nlohmann::json& arguments, bool (File_commands::*command)(const std::string&)) -> Step_state
{
    const bool        is_path    = arguments.is_string();
    const std::string path       = is_path ? arguments.get<std::string>() : arguments.at("path").get<std::string>();
    const bool        is_refused = is_path ? false : arguments.value("refused", false);
    const bool        is_ok      = (m_context.file_commands.*command)(path);
    m_status = is_ok ? "it was not refused" : m_context.file_commands.get_status();
    return (is_ok != is_refused) ? Step_state::done : Step_state::failed;
}

auto Input_script::run_answer_dialog(const nlohmann::json& arguments) -> Step_state
{
    const std::string path  = arguments.is_string() ? arguments.get<std::string>() : std::string{};
    const std::string error = arguments.is_object() ? arguments.at("error").get<std::string>() : std::string{};
    m_status = "no file dialog waits for a script";
    return m_context.file_dialog.answer_for_script(path, error) ? Step_state::done : Step_state::failed;
}

auto Input_script::run_hover(const nlohmann::json& arguments) -> Step_state
{
    m_status = "the item is not shown or disabled";
    const std::optional<glm::vec2> position = find_item(arguments);
    if (!position.has_value()) {
        return Step_state::running;
    }
    if (arguments.contains("at")) { // a part of the width and of the height, also beyond the item
        const erhe::imgui::Item_record& record = *find_record_now(arguments);
        const float x = arguments.at("at").at(0).get<float>();
        const float y = arguments.at("at").at(1).get<float>();
        m_input.move(glm::vec2{record.x0 + (x * (record.x1 - record.x0)), record.y0 + (y * (record.y1 - record.y0))});
    } else {
        m_input.move(position.value());
    }
    return Step_state::done;
}

// Presses the left button where the pointer is, or releases it
auto Input_script::run_hold_mouse(const nlohmann::json& arguments) -> Step_state
{
    constexpr int settle_frame_count = 3;
    if (m_phase == 0) {
        const int64_t timestamp_ns = std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
        m_context.context_window.inject_input_event(
            erhe::window::Input_event{
                .type         = erhe::window::Input_event_type::mouse_button_event,
                .timestamp_ns = timestamp_ns,
                .u = {
                    .mouse_button_event = {
                        .button        = erhe::window::Mouse_button_left,
                        .pressed       = arguments.get<bool>(),
                        .modifier_mask = 0
                    }
                }
            }
        );
    }
    ++m_phase;
    return (m_phase > settle_frame_count) ? Step_state::done : Step_state::running;
}

// Also finds an item that its panel clips or that is disabled, but no text: ImGui scrolls to what has an ID
auto Input_script::run_scroll_to(const nlohmann::json& arguments) -> Step_state
{
    erhe::imgui::Imgui_host&          imgui_host = m_context.imgui_host;
    erhe::imgui::Imgui_item_recorder& recorder   = imgui_host.get_item_recorder();
    if ((m_phase == 2) && recorder.take_scroll_to_item_result()) {
        return Step_state::done;
    }
    if (m_phase == 1) {
        const erhe::imgui::Item_record* const record = find_item_record(imgui_host, arguments.at("item").get<std::string>(), arguments.at("window").get<std::string>());
        m_status = (record == nullptr) ? "there is no such item" : "it is a text";
        if (record != nullptr) {
            recorder.request_scroll_to_item(record->id, ImGuiScrollFlags_AlwaysCenterY | ImGuiScrollFlags_NoScrollParent);
        }
        m_phase = (record != nullptr) ? 2 : 1;
    } else {
        m_phase = 1;
    }
    imgui_host.request_item_recording();
    return Step_state::running;
}

// The items are those of a frame that is recorded for it
auto Input_script::run_view(const nlohmann::json& arguments) -> Step_state
{
    if (m_item_phase == Item_phase::record) {
        m_context.imgui_host.request_item_recording();
        m_item_phase = Item_phase::look;
        return Step_state::running;
    }
    const nlohmann::ordered_json summary = make_view_summary(m_context.model, m_context.file_commands, m_context.file_dialog, m_context.audio_output, m_context.imgui_host);
    const std::string            text    = summary.dump(1, ' ', false, nlohmann::ordered_json::error_handler_t::replace) + "\n";
    m_status = "the file could not be written";
    return erhe::file::write_file_via_temp(erhe::file::from_string(arguments.get<std::string>()), text) ? Step_state::done : Step_state::failed;
}

} // namespace bfxr

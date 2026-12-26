#include "erhe_imgui/input_script.hpp"

#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_item_recorder.hpp"
#include "erhe_imgui/imgui_log.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <fmt/format.h>
#include <imgui/imgui.h>
#include <imgui/imgui_internal.h>

#include <array>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string_view>
#include <utility>
#include <vector>

namespace erhe::imgui {

namespace {

constexpr double default_timeout_s        = 30.0;
constexpr int    screenshot_settle_frames = 3;

// The part of an ImGui label that is shown
[[nodiscard]] auto get_shown_label(const std::string_view label) -> std::string_view
{
    const std::size_t end = label.find("##");
    return (end == std::string_view::npos) ? label : label.substr(0, end);
}

// Takes "ctrl+", "shift+" and "alt+" from the front of the name of a key
[[nodiscard]] auto take_modifiers(std::string_view& name) -> erhe::window::Key_modifier_mask
{
    class Modifier
    {
    public:
        std::string_view                prefix;
        erhe::window::Key_modifier_mask mask;
    };
    constexpr std::array<Modifier, 3> modifiers{
        Modifier{"ctrl+",  imgui_shortcut_modifier},
        Modifier{"shift+", erhe::window::Key_modifier_bit_shift},
        Modifier{"alt+",   erhe::window::Key_modifier_bit_menu}
    };
    erhe::window::Key_modifier_mask mask = 0;
    for (std::size_t i = 0; i < modifiers.size();) {
        if (name.starts_with(modifiers[i].prefix)) {
            mask |= modifiers[i].mask;
            name.remove_prefix(modifiers[i].prefix.size());
            i = 0; // in any order
        } else {
            ++i;
        }
    }
    return mask;
}

[[nodiscard]] auto get_finger_release(const nlohmann::json& arguments) -> Finger_release
{
    return (arguments.is_object() && arguments.value("cancel", false)) ? Finger_release::cancel : Finger_release::lift;
}

[[nodiscard]] auto get_way(const nlohmann::json& way) -> glm::vec2
{
    return glm::vec2{way.at(0).get<float>(), way.at(1).get<float>()};
}

[[nodiscard]] auto find_window(const ImGuiContext& context, const ImGuiID id) -> const ImGuiWindow*
{
    for (const ImGuiWindow* const window : context.Windows) {
        if (window->ID == id) {
            return window;
        }
    }
    return nullptr;
}

[[nodiscard]] auto is_in_window(const ImGuiWindow* window, const std::string_view name) -> bool
{
    for (; window != nullptr; window = window->ParentWindow) {
        if (get_shown_label(window->Name) == name) {
            return true;
        }
    }
    return false;
}

}

Input_script::Input_script(const Context& context, const std::string& path)
    : m_input           {context.context_window, *context.imgui_host.get_imgui_context()}
    , m_imgui_host      {context.imgui_host}
    , m_write_screenshot{context.write_screenshot}
{
    if (!load_steps(path)) {
        m_has_failed = true;
        return;
    }
    begin_step();
}

Input_script::~Input_script() noexcept = default;

auto Input_script::run_step(const nlohmann::json& step) -> Step_state
{
    if (step.contains("wait"          )) { return run_wait          (step.at("wait"          )); }
    if (step.contains("click"         )) { return run_click         (step.at("click"         )); }
    if (step.contains("enter"         )) { return run_enter         (step.at("enter"         )); }
    if (step.contains("drag_item"     )) { return run_drag_item     (step.at("drag_item"     )); }
    if (step.contains("paste"         )) { return run_paste         (step.at("paste"         )); }
    if (step.contains("load_clipboard")) { return run_load_clipboard(step.at("load_clipboard")); }
    if (step.contains("save_clipboard")) { return run_save_clipboard(step.at("save_clipboard")); }
    if (step.contains("wheel"         )) { return run_wheel         (step.at("wheel"         )); }
    if (step.contains("key"           )) { return run_key           (step.at("key"           )); }
    if (step.contains("hold_shift"    )) { return run_hold_shift    (step.at("hold_shift"    )); }
    if (step.contains("tap"           )) { return run_tap           (step.at("tap"           )); }
    if (step.contains("long_press"    )) { return run_long_press    (step.at("long_press"    )); }
    if (step.contains("drag_finger"   )) { return run_drag_finger   (step.at("drag_finger"   )); }
    if (step.contains("pinch"         )) { return run_pinch         (step.at("pinch"         )); }
    if (step.contains("drop_files"    )) { return run_drop_files    (step.at("drop_files"    )); }
    if (step.contains("screenshot"    )) { return run_screenshot    (step.at("screenshot"    )); }
    if (step.contains("quit"          )) { m_steps.resize(1); return Step_state::done; }
    if (step.contains("run"           )) { return run_run           (step.at("run"           )); }
    m_status = "there is no such step";
    return Step_state::failed;
}

auto Input_script::is_condition_met(const std::string& name, const nlohmann::json& value) -> bool
{
    if (name == "item") {
        return find_item(value).has_value();
    }
    fail(fmt::format("there is no condition {}", name));
    return false;
}

auto Input_script::is_ready() -> bool
{
    return true;
}

auto Input_script::is_finished() const -> bool
{
    return m_has_failed || (m_steps.empty() && !m_input.is_busy());
}

auto Input_script::has_failed() const -> bool
{
    return m_has_failed;
}

auto Input_script::load_steps(const std::string& path) -> bool
{
    std::ifstream        file{path};
    const nlohmann::json steps = nlohmann::json::parse(file, nullptr, false);
    if (!steps.is_array()) {
        log_input_script->error("{} is not a JSON list of steps", path);
        return false;
    }
    m_steps.insert(m_steps.begin(), steps.begin(), steps.end());
    return true;
}

void Input_script::begin_step()
{
    m_phase      = 0;
    m_item_phase = Item_phase::record;
    m_item_position.reset();
    m_status.clear();
    if (m_steps.empty()) {
        return;
    }
    ++m_step_number;
    const nlohmann::json& step      = m_steps.front();
    const double          timeout_s = step.is_object() ? step.value("timeout_s", default_timeout_s) : default_timeout_s;
    m_deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds{static_cast<int64_t>(timeout_s * 1000.0)};
    log_input_script->info("Step {}: {}", m_step_number, step.dump());
}

void Input_script::fail(const std::string& reason)
{
    log_input_script->error("Step {} failed: {}: {}", m_step_number, m_steps.front().dump(), reason);
    m_has_failed = true;
}

void Input_script::update()
{
    if (is_finished()) {
        return;
    }
    if (m_input.is_busy()) {
        m_input.update();
        return;
    }
    if (std::chrono::steady_clock::now() > m_deadline) {
        fail(m_status.empty() ? "out of time" : fmt::format("out of time, {}", m_status));
        return;
    }
    if (!is_ready()) {
        return;
    }
    Step_state state = Step_state::failed;
    try {
        state = run_step(m_steps.front());
    } catch (const nlohmann::json::exception& e) {
        m_status = e.what();
    }
    if (m_has_failed) {
        return;
    }
    if (state == Step_state::failed) {
        fail(m_status);
        return;
    }
    if (state == Step_state::done) {
        m_steps.pop_front();
        begin_step();
    }
    m_input.update();
}

auto Input_script::run_wait(const nlohmann::json& conditions) -> Step_state
{
    for (const auto& [name, value] : conditions.items()) {
        if (!is_condition_met(name, value)) {
            m_status = fmt::format("waiting for {}", name);
            return Step_state::running;
        }
    }
    return Step_state::done;
}

auto Input_script::find_record_now(const nlohmann::json& arguments) const -> const erhe::imgui::Item_record*
{
    const bool                              is_label_only = arguments.is_string();
    const std::string                       label         = is_label_only ? arguments.get<std::string>() : arguments.at("item").get<std::string>();
    const std::string                       window_name   = is_label_only ? std::string{} : arguments.value("window", "");
    int                                     index         = is_label_only ? 0 : arguments.value("index", 0);
    const erhe::imgui::Imgui_item_recorder& recorder      = m_imgui_host.get_item_recorder();
    const ImGuiContext&                     imgui_context = *m_imgui_host.get_imgui_context();
    for (const erhe::imgui::Item_record& record : recorder.get_records()) {
        const bool is_usable =
            ((record.status_flags & ImGuiItemStatusFlags_Visible) != 0) &&
            ((record.item_flags & ImGuiItemFlags_Disabled) == 0);
        if (!is_usable || (get_shown_label(recorder.get_label(record)) != label)) {
            continue;
        }
        if (!window_name.empty() && !is_in_window(find_window(imgui_context, record.window_id), window_name)) {
            continue;
        }
        if (index == 0) {
            return &record;
        }
        --index;
    }
    return nullptr;
}

auto Input_script::find_item_now(const nlohmann::json& arguments) const -> std::optional<glm::vec2>
{
    const erhe::imgui::Item_record* const record = find_record_now(arguments);
    if (record == nullptr) {
        return std::nullopt;
    }
    const float across = arguments.is_object() ? arguments.value("across", 0.5f) : 0.5f; // of the width; the row of a table has other items in its middle
    return glm::vec2{record->x0 + (across * (record->x1 - record->x0)), 0.5f * (record->y0 + record->y1)};
}

auto Input_script::list_items(const Item_filter filter) const -> nlohmann::json
{
    const erhe::imgui::Imgui_item_recorder& recorder = m_imgui_host.get_item_recorder();
    nlohmann::json                          items    = nlohmann::json::array();
    for (const erhe::imgui::Item_record& record : recorder.get_records()) {
        if ((filter == Item_filter::disabled) && ((record.item_flags & ImGuiItemFlags_Disabled) == 0)) {
            continue;
        }
        const ImGuiWindow* const window = find_window(*m_imgui_host.get_imgui_context(), record.window_id);
        const std::string_view   label  = get_shown_label(recorder.get_label(record));
        if ((window != nullptr) && !label.empty()) {
            items.push_back(nlohmann::json::array({get_shown_label(window->RootWindow->Name), label}));
        }
    }
    return items;
}

auto Input_script::list_item_rects(const float pixels_per_dp) const -> nlohmann::json
{
    const erhe::imgui::Imgui_item_recorder& recorder = m_imgui_host.get_item_recorder();
    nlohmann::json                          items    = nlohmann::json::array();
    for (const erhe::imgui::Item_record& record : recorder.get_records()) {
        const ImGuiWindow* window = find_window(*m_imgui_host.get_imgui_context(), record.window_id);
        // A child window belongs to the window that it is in; a docked window is one of its own
        while ((window != nullptr) && ((window->Flags & ImGuiWindowFlags_ChildWindow) != 0) && !window->DockIsActive) {
            window = window->ParentWindow;
        }
        if (window == nullptr) {
            continue;
        }
        const bool             is_popup = (window->Flags & ImGuiWindowFlags_Popup) != 0; // the list of a combo has no title
        const std::string_view name     = get_shown_label(window->Name);
        const float            width    = record.x1 - record.x0;
        const float            height   = record.y1 - record.y0;
        items.push_back(
            nlohmann::json{
                {"window",      (name.empty() && is_popup) ? std::string_view{"popup"} : name},
                {"label",       get_shown_label(recorder.get_label(record))},
                {"id",          record.id},
                {"position",    nlohmann::json::array({record.x0, record.y0})},
                {"size_dp",     nlohmann::json::array({width / pixels_per_dp, height / pixels_per_dp})},
                {"is_disabled", (record.item_flags & ImGuiItemFlags_Disabled) != 0},
                {"is_visible",  (record.status_flags & ImGuiItemStatusFlags_Visible) != 0}
            }
        );
    }
    return items;
}

auto Input_script::find_item(const nlohmann::json& arguments) -> std::optional<glm::vec2>
{
    if (m_item_phase == Item_phase::record) {
        m_imgui_host.request_item_recording();
        m_item_phase = Item_phase::look;
        return std::nullopt;
    }
    m_item_phase = Item_phase::record;
    const std::optional<glm::vec2> previous_position = m_item_position;
    m_item_position = find_item_now(arguments);
    return (m_item_position == previous_position) ? m_item_position : std::nullopt;
}

auto Input_script::run_click(const nlohmann::json& arguments) -> Step_state
{
    m_status = "the item is not shown or disabled";
    const std::optional<glm::vec2> position = find_item(arguments);
    if (!position.has_value()) {
        return Step_state::running;
    }
    m_input.click(position.value(), erhe::window::Mouse_button_left);
    return Step_state::done;
}

auto Input_script::run_drag_item(const nlohmann::json& arguments) -> Step_state
{
    m_status = "the item is not shown or disabled";
    const std::optional<glm::vec2> position = find_item(arguments);
    if (!position.has_value()) {
        return Step_state::running;
    }
    m_input.drag(position.value(), position.value() + glm::vec2{arguments.at("by").get<float>(), 0.0f}, erhe::window::Mouse_button_left);
    return Step_state::done;
}

// Replaces the value of a text or number field
auto Input_script::run_enter(const nlohmann::json& arguments) -> Step_state
{
    m_status = "the item is not shown or disabled";
    if (m_phase == 0) {
        const std::optional<glm::vec2> position = find_item(arguments);
        if (position.has_value()) {
            m_input.click(position.value(), erhe::window::Mouse_button_left, imgui_shortcut_modifier);
            m_phase = 1;
        }
        return Step_state::running;
    }
    if (m_phase == 1) {
        m_input.press_key(erhe::window::Key_a, imgui_shortcut_modifier);
        m_phase = 2;
        return Step_state::running;
    }
    if (m_phase == 2) {
        m_input.enter_text(arguments.at("text").get<std::string>());
        m_phase = 3;
        return Step_state::running;
    }
    m_input.press_key(erhe::window::Key_enter);
    return Step_state::done;
}

// Replaces the value of a text field with the clipboard; the log does not tell the text, unlike with run_enter()
auto Input_script::run_paste(const nlohmann::json& arguments) -> Step_state
{
    m_status = "the item is not shown or disabled";
    if (m_phase == 0) {
        const std::optional<glm::vec2> position = find_item(arguments);
        if (position.has_value()) {
            m_input.click(position.value(), erhe::window::Mouse_button_left);
            m_phase = 1;
        }
        return Step_state::running;
    }
    if (m_phase == 1) {
        m_input.press_key(erhe::window::Key_a, imgui_shortcut_modifier);
        m_phase = 2;
        return Step_state::running;
    }
    m_input.press_key(erhe::window::Key_v, imgui_shortcut_modifier);
    return Step_state::done;
}

auto Input_script::run_load_clipboard(const nlohmann::json& arguments) -> Step_state
{
    std::ifstream     file{arguments.get<std::string>()};
    const std::string text{std::istreambuf_iterator<char>{file}, std::istreambuf_iterator<char>{}};
    if (!file.is_open()) {
        m_status = "the file could not be read";
        return Step_state::failed;
    }
    ImGuiContext* const previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(m_imgui_host.get_imgui_context());
    ImGui::SetClipboardText(text.c_str());
    ImGui::SetCurrentContext(previous);
    return Step_state::done;
}

auto Input_script::run_save_clipboard(const nlohmann::json& arguments) -> Step_state
{
    ImGuiContext* const previous = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(m_imgui_host.get_imgui_context());
    const char* const text = ImGui::GetClipboardText();
    ImGui::SetCurrentContext(previous);
    std::ofstream file{arguments.get<std::string>()};
    file << ((text != nullptr) ? text : "");
    file.close();
    m_status = "the file could not be written";
    return file.good() ? Step_state::done : Step_state::failed;
}

auto Input_script::run_wheel(const nlohmann::json& arguments) -> Step_state
{
    m_input.wheel(arguments.get<float>());
    return Step_state::done;
}

auto Input_script::run_hold_shift(const nlohmann::json& arguments) -> Step_state
{
    m_input.hold_shift(arguments.get<bool>() ? erhe::window::Key_modifier_bit_shift : 0);
    return Step_state::done;
}

auto Input_script::run_key(const nlohmann::json& arguments) -> Step_state
{
    const std::string                     name          = arguments.get<std::string>();
    std::string_view                      key_name      = name;
    const erhe::window::Key_modifier_mask modifier_mask = take_modifiers(key_name);
    const erhe::window::Keycode           key           = erhe::window::keycode_from_string(key_name);
    if (key == erhe::window::Key_unknown) {
        m_status = "there is no such key";
        return Step_state::failed;
    }
    m_input.press_key(key, modifier_mask);
    return Step_state::done;
}

auto Input_script::find_place(const nlohmann::json& arguments) -> std::optional<glm::vec2>
{
    if (arguments.is_object() && arguments.contains("x")) {
        return glm::vec2{arguments.at("x").get<float>(), arguments.at("y").get<float>()};
    }
    m_status = "the item is not shown or disabled";
    return find_item(arguments);
}

auto Input_script::run_tap(const nlohmann::json& arguments) -> Step_state
{
    const std::optional<glm::vec2> position = find_place(arguments);
    if (!position.has_value()) {
        return Step_state::running;
    }
    m_input.tap(position.value(), arguments.is_object() ? arguments.value("count", 1) : 1, get_finger_release(arguments));
    return Step_state::done;
}

auto Input_script::run_long_press(const nlohmann::json& arguments) -> Step_state
{
    const std::optional<glm::vec2> position = find_place(arguments);
    if (!position.has_value()) {
        return Step_state::running;
    }
    m_input.long_press(position.value(), get_finger_release(arguments));
    return Step_state::done;
}

auto Input_script::run_drag_finger(const nlohmann::json& arguments) -> Step_state
{
    const glm::vec2                by       = get_way(arguments.at("by"));
    const std::optional<glm::vec2> position = find_place(arguments);
    if (!position.has_value()) {
        return Step_state::running;
    }
    m_input.drag_finger(position.value(), by, get_finger_release(arguments));
    return Step_state::done;
}

auto Input_script::run_pinch(const nlohmann::json& arguments) -> Step_state
{
    const float     scale = arguments.at("scale").get<float>();
    const glm::vec2 by    = arguments.contains("by") ? get_way(arguments.at("by")) : glm::vec2{0.0f, 0.0f};
    if (scale <= 0.0f) {
        m_status = "the scale is over 0";
        return Step_state::failed;
    }
    const std::optional<glm::vec2> center = find_place(arguments);
    if (!center.has_value()) {
        return Step_state::running;
    }
    m_input.pinch(center.value(), by, scale, get_finger_release(arguments));
    return Step_state::done;
}

auto Input_script::run_drop_files(const nlohmann::json& arguments) -> Step_state
{
    std::vector<std::filesystem::path> paths;
    for (const std::string& utf8_path : arguments.get<std::vector<std::string>>()) {
        paths.push_back(std::filesystem::absolute(std::filesystem::path{std::u8string{utf8_path.begin(), utf8_path.end()}})); // as the window system gives them
    }
    if (paths.empty()) {
        m_status = "there is no file to drop";
        return Step_state::failed;
    }
    m_input.drop_files(std::move(paths));
    return Step_state::done;
}

auto Input_script::run_screenshot(const nlohmann::json& arguments) -> Step_state
{
    if (m_phase < screenshot_settle_frames) {
        ++m_phase;
        return Step_state::running;
    }
    m_status = "the screenshot could not be written";
    return m_write_screenshot(arguments.get<std::string>()) ? Step_state::done : Step_state::failed;
}

auto Input_script::run_run(const nlohmann::json& arguments) -> Step_state
{
    const std::string path = arguments.get<std::string>();
    // Windows refuses to open a file that is still being renamed to this path
    if (!std::ifstream{path}.is_open()) {
        m_status = "waiting for the file";
        return Step_state::running;
    }
    const nlohmann::json step = std::move(m_steps.front());
    m_steps.pop_front();
    const bool is_loaded = load_steps(path);
    m_steps.push_front(step); // removed when this step is done
    return is_loaded ? Step_state::done : Step_state::failed;
}

} // namespace erhe::imgui

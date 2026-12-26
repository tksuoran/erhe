// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_imgui/imgui_windows.hpp"

#include "erhe_imgui/imgui_log.hpp"

#include "erhe_imgui/generated/windows_visibility_config.hpp"
#include "erhe_imgui/generated/windows_visibility_config_serialization.hpp"
#include "erhe_codegen/config_io.hpp"
#include "erhe_codegen/config_persistence.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_window.hpp"
#include "erhe_imgui/scoped_imgui_context.hpp"
#include "erhe_imgui/window_imgui_host.hpp"
#include "erhe_rendergraph/rendergraph.hpp"
#include "erhe_profile/profile.hpp"
#include "erhe_utility/thread_roles.hpp"
#include "erhe_verify/verify.hpp"
#include "erhe_window/window.hpp"

#include <imgui/imgui_internal.h>

namespace erhe::imgui {

Imgui_windows::Imgui_windows(
    Imgui_renderer&                 imgui_renderer,
    erhe::graphics::Device&         graphics_device,
    erhe::rendergraph::Rendergraph& rendergraph,
    erhe::window::Context_window*   context_window,
    std::string_view                config_path,
    const Window_state_source       window_state_source
)
    : m_imgui_renderer     {imgui_renderer}
    , m_context_window     {context_window}
    , m_rendergraph        {rendergraph}
    , m_config_path        {config_path}
    , m_window_state_source{window_state_source}
{
    ERHE_PROFILE_FUNCTION();

    if (context_window != nullptr) {
        m_window_imgui_host = erhe::rendergraph::make_rendergraph_node<erhe::imgui::Window_imgui_host>(
            imgui_renderer,
            graphics_device,
            rendergraph,
            *context_window,
            erhe::utility::Debug_label{m_config_path + "window_imgui_host"}
        );
        m_default_host = m_window_imgui_host.get();
        if (m_window_state_source == Window_state_source::none) {
            m_window_imgui_host->set_imgui_ini_path({}); // before the first frame, which loads it
        }
    }
}

Imgui_windows::~Imgui_windows() = default;

auto Imgui_windows::get_window_imgui_host() -> std::shared_ptr<Window_imgui_host>
{
    return m_window_imgui_host;
}

void Imgui_windows::queue(std::function<void()>&& operation)
{
    const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_queued_operations_mutex};
    m_queued_operations.push_back(std::move(operation));
}

auto Imgui_windows::is_iterating() const -> bool
{
    return m_iterating;
}

void Imgui_windows::flush_queue()
{
    // An operation runs outside the lock: it may queue another one, which this flush then runs too.
    for (;;) {
        std::function<void()> operation;
        {
            const std::lock_guard<ERHE_PROFILE_LOCKABLE_BASE(std::mutex)> lock{m_queued_operations_mutex};
            if (m_queued_operations.empty()) {
                return;
            }
            operation = std::move(m_queued_operations.back());
            m_queued_operations.pop_back();
        }
        operation();
    }
}

void Imgui_windows::lock_mutex()
{
    m_mutex.lock();
}

void Imgui_windows::unlock_mutex()
{
    m_mutex.unlock();
}

void Imgui_windows::register_imgui_window(Imgui_window* window)
{
    ERHE_VERIFY(!m_iterating);
    const std::lock_guard<std::recursive_mutex> lock{m_mutex};

#ifndef NDEBUG
    const auto i = std::find(m_imgui_windows.begin(), m_imgui_windows.end(), window);
    if (i != m_imgui_windows.end()) {
        log_windows->error("Window {} already registered as ImGui Window", window->get_title());
    } else
#endif
    {
        m_imgui_windows.emplace_back(window);
        std::sort(
            m_imgui_windows.begin(),
            m_imgui_windows.end(),
            [](const Imgui_window* lhs, const Imgui_window* rhs) {
                return lhs->get_title() < rhs->get_title();
            }
        );
    }

    window->set_imgui_host(m_default_host);
}

void Imgui_windows::set_default_host(Imgui_host* imgui_host)
{
    ERHE_VERIFY(!m_iterating);
    const std::lock_guard<std::recursive_mutex> lock{m_mutex};

    Imgui_host* old_default_host = m_default_host;
    m_default_host = imgui_host;
    if (old_default_host == imgui_host) {
        return;
    }
    for (Imgui_window* window : m_imgui_windows) {
        if (window->get_imgui_host() == old_default_host) {
            window->set_imgui_host(imgui_host);
        }
    }
}

void Imgui_windows::unregister_imgui_window(Imgui_window* window)
{
    ERHE_VERIFY(!m_iterating);
    const std::lock_guard<std::recursive_mutex> lock{m_mutex};

    const auto i = std::remove(m_imgui_windows.begin(), m_imgui_windows.end(), window);
    if (i == m_imgui_windows.end()) {
        log_windows->error("Imgui_window 'title = {}, ini_label = {}' is not registered in Imgui_windows", window->get_title(), window->get_ini_label());
    } else {
        m_imgui_windows.erase(i, m_imgui_windows.end());
    }
}

auto Imgui_windows::get_persistent_window_open(std::string_view ini_label) const -> bool
{
    if (m_window_state_source == Window_state_source::none) {
        return false;
    }
    if (m_config_path.empty()) {
        return true;
    }
    const Windows_visibility_config& config = get_windows_config();
    const auto it = config.windows.find(std::string{ini_label});
    if (it != config.windows.end()) {
        return it->second;
    }
    return true;
}

auto Imgui_windows::has_persistent_window_state(std::string_view ini_label) const -> bool
{
    if (m_config_path.empty() || (m_window_state_source == Window_state_source::none)) {
        return false;
    }
    return get_windows_config().windows.contains(std::string{ini_label});
}

auto Imgui_windows::get_persistent_open_window_labels() const -> std::vector<std::string>
{
    std::vector<std::string> labels;
    if (m_config_path.empty() || (m_window_state_source == Window_state_source::none)) {
        return labels;
    }
    const Windows_visibility_config& config = get_windows_config();
    for (const auto& entry : config.windows) {
        if (entry.second) {
            labels.push_back(entry.first);
        }
    }
    return labels;
}

auto Imgui_windows::get_windows_config() const -> const Windows_visibility_config&
{
    if (!m_windows_config) {
        m_windows_config = std::make_unique<Windows_visibility_config>(
            (m_window_state_source == Window_state_source::defaults)
                ? erhe::codegen::load_config<Windows_visibility_config>(get_windows_config_path()) // never written
                : erhe::codegen::load_and_repair_config<Windows_visibility_config>(get_windows_config_path())
        );
    }
    return *m_windows_config;
}

auto Imgui_windows::get_windows_config_path() const -> std::string
{
    return m_config_path + ((m_window_state_source == Window_state_source::defaults) ? "default_windows.json" : "windows.json");
}

void Imgui_windows::save_window_state()
{
    if (m_window_state_source != Window_state_source::persistent) {
        return;
    }
    // A read_only persistence policy (an AI-driven run) writes no configuration by design.
    if (m_config_path.empty() || (erhe::codegen::get_config_persistence() == erhe::codegen::Config_persistence::read_only)) {
        return;
    }
    Windows_visibility_config config;
    for (auto& imgui_window : m_imgui_windows) {
        std::string label = imgui_window->get_ini_label();
        if (label.empty()) {
            continue;
        }
        config.windows.emplace(std::move(label), imgui_window->is_window_visible());
    }
    const std::string path    = get_windows_config_path();
    const bool        save_ok = erhe::codegen::save_config(config, path);
    if (!save_ok) {
        log_imgui->warn("Imgui_windows::save_window_state() failed to write {}", path);
    }
}

void Imgui_windows::save_imgui_ini(const std::string& path)
{
    if (m_window_imgui_host) {
        m_window_imgui_host->save_imgui_ini(path);
    }
}

void Imgui_windows::load_imgui_ini(const std::string& path)
{
    if (m_window_imgui_host) {
        m_window_imgui_host->load_imgui_ini(path);
    }
}

void Imgui_windows::process_events(const float dt_s, const int64_t time_ns)
{
    ERHE_VERIFY(!m_iterating);
    m_iterating = true;
    const auto& imgui_hosts = m_imgui_renderer.get_imgui_hosts();
    for (const auto& imgui_host : imgui_hosts) {
        Scoped_imgui_context imgui_context{*imgui_host};
        imgui_host->process_events(dt_s, time_ns);
    }
    m_iterating = false;
}

void Imgui_windows::begin_frame(const uint64_t frame_index)
{
    ERHE_PROFILE_FUNCTION();
    erhe::utility::Thread_roles::assert_main_thread_in_phase(erhe::utility::Frame_phase::m2_prepare, erhe::utility::Frame_phase::m3_imgui);

    ERHE_VERIFY(!m_iterating);
    m_imgui_renderer.begin_frame(frame_index);

    m_iterating = true;
    const auto& imgui_hosts = m_imgui_renderer.get_imgui_hosts();
    for (const auto& imgui_host : imgui_hosts) {
        Scoped_imgui_context imgui_context{*imgui_host};
        imgui_host->begin_imgui_frame();
    }
    m_iterating = false;
}

void Imgui_windows::end_frame()
{
    ERHE_PROFILE_FUNCTION();

    ERHE_VERIFY(!m_iterating);

    m_iterating = true;
    const auto& imgui_hosts = m_imgui_renderer.get_imgui_hosts();
    for (const auto& imgui_host : imgui_hosts) {
        Scoped_imgui_context imgui_context{*imgui_host};

        if (imgui_host->is_visible()) {
            imgui_host->end_imgui_frame();
        }
        // The render thread draws this copy, not the live draw data, which
        // the next frame's NewFrame() may rewrite while this frame renders
        // (doc/erhe/imgui.md "Threading").
        imgui_host->copy_draw_data();
    }
    m_iterating = false;
}

void Imgui_windows::set_window_contents_disabled(const bool disabled)
{
    m_window_contents_disabled = disabled;
}

void Imgui_windows::draw_imgui_windows()
{
    ERHE_PROFILE_FUNCTION();

    ERHE_VERIFY(!m_iterating);

    m_iterating = true;
    int window_id = 0;
    const auto& imgui_hosts = m_imgui_renderer.get_imgui_hosts();
    for (const auto& imgui_host : imgui_hosts) {
        Scoped_imgui_context imgui_context{*imgui_host};

        if (imgui_host->is_visible()) {
            bool window_wants_keyboard{false};
            bool window_wants_mouse   {false};
            imgui_host->clear_finger_windows();

            for (auto& imgui_window : m_imgui_windows) {
                if (imgui_window->get_imgui_host() != imgui_host) {
                    continue;
                }
                bool hidden = true;
                if (imgui_window->is_window_visible() && imgui_window->is_available()) {
                    ERHE_PROFILE_SCOPE("Imgui_window");
                    ERHE_PROFILE_DATA("Imgui_window", imgui_window->get_title().data(), imgui_window->get_title().size());
                    ImGui::PushID(++window_id);
                    const bool is_window_visible = imgui_window->begin();
                    if (is_window_visible) {
                        if (m_window_contents_disabled) {
                            ImGui::BeginDisabled();
                        }
                        imgui_window->imgui();
                        if (m_window_contents_disabled) {
                            ImGui::EndDisabled();
                        }
                        hidden = false;
                        if (imgui_window->want_finger_events()) {
                            imgui_host->add_finger_window(ImGui::GetCurrentWindow()->RootWindow->ID);
                        }
                    }
                    if (imgui_window->want_cursor_relative_hold()) {
                        imgui_host->request_cursor_relative_hold();
                    }
                    imgui_window->end();
                    // An ImGui interaction another window owns keeps the input
                    // until it ends, even while this window wants it.
                    if (!imgui_window->is_input_owned_elsewhere()) {
                        window_wants_keyboard = window_wants_keyboard || imgui_window->want_keyboard_events();
                        window_wants_mouse    = window_wants_mouse    || imgui_window->want_mouse_events();
                    }
                    ImGui::PopID();
                }
                if (hidden) {
                    imgui_window->hidden();
                }
            }

            imgui_host->update_input_request(window_wants_keyboard, window_wants_mouse);
        }
    }
    m_iterating = false;
}

void Imgui_windows::debug_imgui()
{
    const auto& imgui_hosts = m_imgui_renderer.get_imgui_hosts();
    for (const auto& imgui_host : imgui_hosts) {
        if (ImGui::TreeNodeEx(imgui_host->name().c_str(), ImGuiTreeNodeFlags_DefaultOpen)) {
            ImGui::Text("Want capture mouse: %s",      imgui_host->want_capture_mouse()    ? "Yes" : "No");
            ImGui::Text("Want capture keyboard: %s",   imgui_host->want_capture_keyboard() ? "Yes" : "No");
            ImGui::Text("Window request mouse: %s",    imgui_host->get_window_request_mouse()    ? "Yes" : "No");
            ImGui::Text("Window request keyboard: %s", imgui_host->get_window_request_keyboard() ? "Yes" : "No");
            for (auto& imgui_window : m_imgui_windows) {
                if (imgui_window->get_imgui_host() != imgui_host) {
                    continue;
                }
                if (ImGui::TreeNodeEx(imgui_window->get_title().c_str())) {
                    ImGui::Text("Visible: %s",       imgui_window->is_window_visible()    ? "Yes" : "No");
                    ImGui::Text("Show in menu: %s",  imgui_window->show_in_menu()         ? "Yes" : "No");
                    ImGui::Text("Want mouse: %s",    imgui_window->want_mouse_events()    ? "Yes" : "No");
                    ImGui::Text("Want keyboard: %s", imgui_window->want_keyboard_events() ? "Yes" : "No");
                    ImGui::Text("Scale: %f",         imgui_window->get_scale_value());
                    ImGui::TreePop();
                }
            }
            ImGui::TreePop();
        }
    }
}

void Imgui_windows::window_menu_entries(Imgui_host& imgui_host, bool developer)
{
    bool was_iterating = m_iterating;
    m_iterating = true;

    for (const auto& window : m_imgui_windows) {
        if (!window->show_in_menu()) {
            continue;
        }
        if (window->show_in_developer_menu() != developer) {
            continue;
        }
        bool enabled = window->is_window_visible();
        if (ImGui::MenuItem(window->get_title().data(), "", &enabled)) {
            if (enabled) {
                window->show_window();
                window->set_imgui_host(&imgui_host);
            } else {
                window->hide_window();
            }
        }
    }

    m_iterating = was_iterating;
}

auto Imgui_windows::get_windows() -> std::vector<Imgui_window*>&
{
    return m_imgui_windows;
}

auto Imgui_windows::want_capture_keyboard() const -> bool
{
    return m_window_imgui_host ? m_window_imgui_host->want_capture_keyboard() : false;
}

auto Imgui_windows::want_capture_mouse() const -> bool
{
    return m_window_imgui_host ? m_window_imgui_host->want_capture_mouse() : false;
}

auto Imgui_windows::on_window_focus_event(const erhe::window::Input_event& input_event) -> bool
{
    SPDLOG_LOGGER_TRACE(log_input_events, "Imgui_host::on_window_focus_event({})", input_event.u.window_focus_event.focused);
    if (!m_window_imgui_host) {
        SPDLOG_LOGGER_TRACE(log_input_events, "  m_window_imgui_host");
        return false;
    }

    m_window_imgui_host->on_window_focus_event(input_event);

    return false; // does not consume
}

auto Imgui_windows::on_cursor_enter_event(const erhe::window::Input_event& input_event) -> bool
{
    if (!m_window_imgui_host) {
        return false;
    }

    m_window_imgui_host->on_cursor_enter_event(input_event);
    return false; // does not consume
}

auto Imgui_windows::on_mouse_move_event(const erhe::window::Input_event& input_event) -> bool
{
    if (!m_window_imgui_host) {
        return false;
    }

    m_window_imgui_host->on_mouse_move_event(input_event);

    // If ImGui wants to capture mouse, the mouse event is marked as handled
    return want_capture_mouse();
}

auto Imgui_windows::on_mouse_button_event(const erhe::window::Input_event& input_event) -> bool
{
    const auto& imgui_hosts = m_imgui_renderer.get_imgui_hosts();
    for (const auto& host : imgui_hosts) {
        host->on_mouse_button_event(input_event);
    }

    // If ImGui wants to capture mouse, the mouse event is marked as handled
    return want_capture_mouse();
}

auto Imgui_windows::on_mouse_wheel_event(const erhe::window::Input_event& input_event) -> bool
{
    const auto& imgui_hosts = m_imgui_renderer.get_imgui_hosts();
    for (const auto& host : imgui_hosts) {
        host->on_mouse_wheel_event(input_event);
    }

    // If ImGui wants to capture mouse, the mouse event is marked as handled
    return want_capture_mouse();
}

auto Imgui_windows::on_key_event(const erhe::window::Input_event& input_event) -> bool
{
    const auto& imgui_hosts = m_imgui_renderer.get_imgui_hosts();
    bool is_popup_escape = false; // WantCaptureKeyboard is not set by an open popup
    for (const auto& host : imgui_hosts) {
        host->on_key_event(input_event);
        is_popup_escape = is_popup_escape || host->is_popup_escape(input_event);
    }

    return want_capture_keyboard() || is_popup_escape;
}

auto Imgui_windows::on_char_event(const erhe::window::Input_event& input_event) -> bool
{
    const auto& imgui_hosts = m_imgui_renderer.get_imgui_hosts();
    for (const auto& host : imgui_hosts) {
        host->on_char_event(input_event);
    }

    return want_capture_keyboard();
}

}  // namespace erhe::imgui

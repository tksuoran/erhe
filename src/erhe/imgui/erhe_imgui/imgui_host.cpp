// #define SPDLOG_ACTIVE_LEVEL SPDLOG_LEVEL_TRACE

#include "erhe_imgui/imgui_host.hpp"
#include "erhe_imgui/imgui_renderer.hpp"
#include "erhe_imgui/imgui_log.hpp"
#include "erhe_imgui/scoped_imgui_context.hpp"
#include "erhe_codegen/config_io.hpp"
#include "erhe_file/file.hpp"
#include "erhe_file/program_directories.hpp"
#include "erhe_verify/verify.hpp"

#include <imgui/imgui_internal.h>

namespace erhe::imgui {

namespace {

auto from_erhe(const erhe::window::Keycode keycode) -> ImGuiKey
{
    switch (keycode) {
        case erhe::window::Key_tab          : return ImGuiKey_Tab           ;
        case erhe::window::Key_left         : return ImGuiKey_LeftArrow     ;
        case erhe::window::Key_right        : return ImGuiKey_RightArrow    ;
        case erhe::window::Key_up           : return ImGuiKey_UpArrow       ;
        case erhe::window::Key_down         : return ImGuiKey_DownArrow     ;
        case erhe::window::Key_page_up      : return ImGuiKey_PageUp        ;
        case erhe::window::Key_page_down    : return ImGuiKey_PageDown      ;
        case erhe::window::Key_home         : return ImGuiKey_Home          ;
        case erhe::window::Key_end          : return ImGuiKey_End           ;
        case erhe::window::Key_insert       : return ImGuiKey_Insert        ;
        case erhe::window::Key_delete       : return ImGuiKey_Delete        ;
        case erhe::window::Key_backspace    : return ImGuiKey_Backspace     ;
        case erhe::window::Key_space        : return ImGuiKey_Space         ;
        case erhe::window::Key_enter        : return ImGuiKey_Enter         ;
        case erhe::window::Key_escape       : return ImGuiKey_Escape        ;
        case erhe::window::Key_left_control : return ImGuiKey_LeftCtrl      ;
        case erhe::window::Key_left_shift   : return ImGuiKey_LeftShift     ;
        case erhe::window::Key_left_alt     : return ImGuiKey_LeftAlt       ;
        case erhe::window::Key_left_super   : return ImGuiKey_LeftSuper     ;
        case erhe::window::Key_right_control: return ImGuiKey_RightCtrl     ;
        case erhe::window::Key_right_shift  : return ImGuiKey_RightShift    ;
        case erhe::window::Key_right_alt    : return ImGuiKey_RightAlt      ;
        case erhe::window::Key_right_super  : return ImGuiKey_RightSuper    ;
        case erhe::window::Key_menu         : return ImGuiKey_Menu          ;
        case erhe::window::Key_back         : return ImGuiKey_AppBack       ;
        case erhe::window::Key_0            : return ImGuiKey_0             ;
        case erhe::window::Key_1            : return ImGuiKey_1             ;
        case erhe::window::Key_2            : return ImGuiKey_2             ;
        case erhe::window::Key_3            : return ImGuiKey_3             ;
        case erhe::window::Key_4            : return ImGuiKey_4             ;
        case erhe::window::Key_5            : return ImGuiKey_5             ;
        case erhe::window::Key_6            : return ImGuiKey_6             ;
        case erhe::window::Key_7            : return ImGuiKey_7             ;
        case erhe::window::Key_8            : return ImGuiKey_8             ;
        case erhe::window::Key_9            : return ImGuiKey_9             ;
        case erhe::window::Key_a            : return ImGuiKey_A             ;
        case erhe::window::Key_b            : return ImGuiKey_B             ;
        case erhe::window::Key_c            : return ImGuiKey_C             ;
        case erhe::window::Key_d            : return ImGuiKey_D             ;
        case erhe::window::Key_e            : return ImGuiKey_E             ;
        case erhe::window::Key_f            : return ImGuiKey_F             ;
        case erhe::window::Key_g            : return ImGuiKey_G             ;
        case erhe::window::Key_h            : return ImGuiKey_H             ;
        case erhe::window::Key_i            : return ImGuiKey_I             ;
        case erhe::window::Key_j            : return ImGuiKey_J             ;
        case erhe::window::Key_k            : return ImGuiKey_K             ;
        case erhe::window::Key_l            : return ImGuiKey_L             ;
        case erhe::window::Key_m            : return ImGuiKey_M             ;
        case erhe::window::Key_n            : return ImGuiKey_N             ;
        case erhe::window::Key_o            : return ImGuiKey_O             ;
        case erhe::window::Key_p            : return ImGuiKey_P             ;
        case erhe::window::Key_q            : return ImGuiKey_Q             ;
        case erhe::window::Key_r            : return ImGuiKey_R             ;
        case erhe::window::Key_s            : return ImGuiKey_S             ;
        case erhe::window::Key_t            : return ImGuiKey_T             ;
        case erhe::window::Key_u            : return ImGuiKey_U             ;
        case erhe::window::Key_v            : return ImGuiKey_V             ;
        case erhe::window::Key_w            : return ImGuiKey_W             ;
        case erhe::window::Key_x            : return ImGuiKey_X             ;
        case erhe::window::Key_y            : return ImGuiKey_Y             ;
        case erhe::window::Key_z            : return ImGuiKey_Z             ;
        case erhe::window::Key_f1           : return ImGuiKey_F1            ;
        case erhe::window::Key_f2           : return ImGuiKey_F2            ;
        case erhe::window::Key_f3           : return ImGuiKey_F3            ;
        case erhe::window::Key_f4           : return ImGuiKey_F4            ;
        case erhe::window::Key_f5           : return ImGuiKey_F5            ;
        case erhe::window::Key_f6           : return ImGuiKey_F6            ;
        case erhe::window::Key_f7           : return ImGuiKey_F7            ;
        case erhe::window::Key_f8           : return ImGuiKey_F8            ;
        case erhe::window::Key_f9           : return ImGuiKey_F9            ;
        case erhe::window::Key_f10          : return ImGuiKey_F10           ;
        case erhe::window::Key_f11          : return ImGuiKey_F11           ;
        case erhe::window::Key_f12          : return ImGuiKey_F12           ;
        case erhe::window::Key_apostrophe   : return ImGuiKey_Apostrophe    ;
        case erhe::window::Key_comma        : return ImGuiKey_Comma         ;
        case erhe::window::Key_minus        : return ImGuiKey_Minus         ; // -
        case erhe::window::Key_period       : return ImGuiKey_Period        ; // .
        case erhe::window::Key_slash        : return ImGuiKey_Slash         ; // /
        case erhe::window::Key_semicolon    : return ImGuiKey_Semicolon     ; // ;
        case erhe::window::Key_equal        : return ImGuiKey_Equal         ; // =
        case erhe::window::Key_left_bracket : return ImGuiKey_LeftBracket   ; // [
        case erhe::window::Key_backslash    : return ImGuiKey_Backslash     ; // \ (this text inhibit multiline comment caused by backslash)
        case erhe::window::Key_right_bracket: return ImGuiKey_RightBracket  ; // ]
        case erhe::window::Key_grave_accent : return ImGuiKey_GraveAccent   ; // `
        case erhe::window::Key_caps_lock    : return ImGuiKey_CapsLock      ;
        case erhe::window::Key_scroll_lock  : return ImGuiKey_ScrollLock    ;
        case erhe::window::Key_num_lock     : return ImGuiKey_NumLock       ;
        case erhe::window::Key_print_screen : return ImGuiKey_PrintScreen   ;
        case erhe::window::Key_pause        : return ImGuiKey_Pause         ;
        case erhe::window::Key_kp_0         : return ImGuiKey_Keypad0       ;
        case erhe::window::Key_kp_1         : return ImGuiKey_Keypad1       ;
        case erhe::window::Key_kp_2         : return ImGuiKey_Keypad2       ;
        case erhe::window::Key_kp_3         : return ImGuiKey_Keypad3       ;
        case erhe::window::Key_kp_4         : return ImGuiKey_Keypad4       ;
        case erhe::window::Key_kp_5         : return ImGuiKey_Keypad5       ;
        case erhe::window::Key_kp_6         : return ImGuiKey_Keypad6       ;
        case erhe::window::Key_kp_7         : return ImGuiKey_Keypad7       ;
        case erhe::window::Key_kp_8         : return ImGuiKey_Keypad8       ;
        case erhe::window::Key_kp_9         : return ImGuiKey_Keypad9       ;
        case erhe::window::Key_kp_decimal   : return ImGuiKey_KeypadDecimal ;
        case erhe::window::Key_kp_divide    : return ImGuiKey_KeypadDivide  ;
        case erhe::window::Key_kp_multiply  : return ImGuiKey_KeypadMultiply;
        case erhe::window::Key_kp_subtract  : return ImGuiKey_KeypadSubtract;
        case erhe::window::Key_kp_add       : return ImGuiKey_KeypadAdd     ;
        case erhe::window::Key_kp_enter     : return ImGuiKey_KeypadEnter   ;
        case erhe::window::Key_kp_equal     : return ImGuiKey_KeypadEqual   ;
        default                             : return ImGuiKey_None          ;
    }
}

auto from_erhe(const erhe::window::Mouse_button button) -> int
{
    switch (button) {
        case erhe::window::Mouse_button_left:   return ImGuiMouseButton_Left;
        case erhe::window::Mouse_button_right:  return ImGuiMouseButton_Right;
        case erhe::window::Mouse_button_middle: return ImGuiMouseButton_Middle;
        case erhe::window::Mouse_button_x1:     return 3;
        case erhe::window::Mouse_button_x2:     return 4;
        default: return -1;
    }
}

void update_key_modifiers(ImGuiIO& io, const uint32_t modifier_mask)
{
    io.AddKeyEvent(ImGuiMod_Ctrl,  (modifier_mask & erhe::window::Key_modifier_bit_ctrl ) != 0);
    io.AddKeyEvent(ImGuiMod_Shift, (modifier_mask & erhe::window::Key_modifier_bit_shift) != 0);
    io.AddKeyEvent(ImGuiMod_Alt,   (modifier_mask & erhe::window::Key_modifier_bit_menu ) != 0);
    io.AddKeyEvent(ImGuiMod_Super, (modifier_mask & erhe::window::Key_modifier_bit_super) != 0);
}

}

auto to_erhe_keycode(const ImGuiKey key) -> erhe::window::Keycode
{
    if (key == ImGuiKey_None) {
        return erhe::window::Key_unknown;
    }
    for (erhe::window::Keycode code = 0; code <= erhe::window::Key_last; ++code) {
        if (from_erhe(code) == key) {
            return code;
        }
    }
    return erhe::window::Key_unknown;
}

auto to_erhe_mouse_button(const int imgui_mouse_button) -> erhe::window::Mouse_button
{
    for (erhe::window::Mouse_button button = 0; button < erhe::window::Mouse_button_count; ++button) {
        if (from_erhe(button) == imgui_mouse_button) {
            return button;
        }
    }
    return erhe::window::Mouse_button_none;
}

Imgui_host::Imgui_host(
    erhe::rendergraph::Rendergraph& rendergraph,
    Imgui_renderer&                 imgui_renderer,
    erhe::utility::Debug_label      debug_label,
    const bool                      imgui_ini,
    ImFontAtlas*                    font_atlas
)
    : Rendergraph_node{rendergraph, debug_label}
    , m_imgui_ini_path{imgui_ini ? fmt::format("{}_imgui.ini", debug_label.string_view()) : ""}
    , m_imgui_renderer{imgui_renderer}
{
    IMGUI_CHECKVERSION();
    m_imgui_context = ImGui::CreateContext(font_atlas);

    m_imgui_context->IO.IniFilename = nullptr; // the host reads and writes the ini, ImGui would truncate it first
    m_imgui_ini_load_pending = !m_imgui_ini_path.empty();

    m_item_recorder.set_context(m_imgui_context);

    m_draw_data_frames.resize(imgui_renderer.get_number_of_frames_in_flight());

    imgui_renderer.register_imgui_host(this);
    m_registered_with_renderer = true;
}

void Imgui_host::unregister_from_renderer()
{
    if (!m_registered_with_renderer) {
        return;
    }
    m_imgui_renderer.unregister_imgui_host(this);
    m_registered_with_renderer = false;
}

void Imgui_host::on_released()
{
    unregister_from_renderer();
}

void Imgui_host::copy_draw_data()
{
    const uint64_t        frame_index = m_imgui_renderer.get_imgui_frame_index();
    Imgui_draw_data_copy& copy        = m_draw_data_frames[frame_index % m_draw_data_frames.size()];
    m_imgui_renderer.copy_draw_data(copy);
}

auto Imgui_host::get_draw_data() const -> const Imgui_draw_data_copy&
{
    const uint64_t              frame_index = m_imgui_renderer.get_render_frame_index();
    const Imgui_draw_data_copy& copy        = m_draw_data_frames[frame_index % m_draw_data_frames.size()];
    ERHE_VERIFY(copy.is_frame_stamped && (copy.frame_index == frame_index));
    return copy;
}

Imgui_host::~Imgui_host() noexcept
{
    m_item_recorder.set_context(nullptr);
    unregister_from_renderer();

    Scoped_imgui_context imgui_context{*this}; // Needed for DestroyPlatformWindows()

    ImGuiIO& io = m_imgui_context->IO;
    ImGuiPlatformIO& platform_io = m_imgui_context->PlatformIO;

    io.BackendPlatformName = nullptr;
    io.BackendPlatformUserData = nullptr;
    io.BackendFlags &= ~(ImGuiBackendFlags_HasMouseCursors);
    platform_io.ClearPlatformHandlers();

    io.BackendRendererName = nullptr;
    io.BackendRendererUserData = nullptr;
    io.BackendFlags &= ~(ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures);
    platform_io.ClearRendererHandlers();
    platform_io.Platform_SetImeDataFn = nullptr;

    ImGui::DestroyPlatformWindows();

    if (m_imgui_context->SettingsLoaded) { // there was a frame
        save_imgui_ini(m_imgui_ini_path);
    }

    ImGui::DestroyContext(m_imgui_context);
    m_imgui_context = nullptr;
}

auto Imgui_host::get_imgui_renderer() -> Imgui_renderer&
{
    return m_imgui_renderer;
}

auto Imgui_host::get_imgui_context() -> ImGuiContext*
{
    return m_imgui_context;
}

auto Imgui_host::name() const -> const std::string&
{
    return m_name;
}

void Imgui_host::save_imgui_ini(const std::string& path)
{
    if (path.empty()) {
        return;
    }
    Scoped_imgui_context imgui_context{*this};
    std::size_t       size = 0;
    const char* const data = ImGui::SaveIniSettingsToMemory(&size);
    // Reports a failure; writes nothing under a read_only policy
    static_cast<void>(erhe::codegen::save_config_text(path, std::string_view{data, size}));
}

void Imgui_host::load_imgui_ini(const std::string& path)
{
    if (path.empty()) {
        return;
    }
    Scoped_imgui_context imgui_context{*this};
    const std::filesystem::path configuration_path = erhe::file::get_configuration_path(erhe::file::from_string(path));
    ImGui::LoadIniSettingsFromDisk(erhe::file::to_string(configuration_path).c_str());
}

auto Imgui_host::get_imgui_ini_path() const -> const std::string&
{
    return m_imgui_ini_path;
}

void Imgui_host::set_imgui_ini_path(const std::string& path)
{
    m_imgui_ini_path         = path;
    m_imgui_ini_load_pending = !path.empty();
}

void Imgui_host::update_imgui_ini()
{
    if (m_imgui_ini_load_pending) {
        m_imgui_ini_load_pending = false;
        load_imgui_ini(m_imgui_ini_path); // nothing when there is no such file
    }
    ImGuiIO& io = m_imgui_context->IO;
    if (io.WantSaveIniSettings) {
        io.WantSaveIniSettings = false;
        save_imgui_ini(m_imgui_ini_path);
    }
}

void Imgui_host::request_item_recording()
{
    m_item_recording_requested = true;
}

auto Imgui_host::is_item_recording_requested() const -> bool
{
    return m_item_recording_requested;
}

auto Imgui_host::get_item_recorder() -> Imgui_item_recorder&
{
    return m_item_recorder;
}

auto Imgui_host::get_item_recorder() const -> const Imgui_item_recorder&
{
    return m_item_recorder;
}

void Imgui_host::begin_item_recording()
{
    if (!m_item_recording_requested) {
        return;
    }
    m_item_recording_requested        = false;
    m_item_recording_active           = true;
    m_imgui_context->TestEngineHookItems = true;
    // Submit clipped items in full for the recorded frame, the way a log
    // capture does: a widget outside its window's clip rectangle then still
    // reports its label and rectangle (without ImGuiItemStatusFlags_Visible),
    // so an item scrolled out of view can be found and scrolled to. Drawing
    // stays clipped, so the frame looks the same.
    m_item_unclip_saved                  = m_imgui_context->ItemUnclipByLog;
    m_imgui_context->ItemUnclipByLog     = true;
    m_item_recorder.begin_frame();
}

void Imgui_host::end_item_recording()
{
    if (!m_item_recording_active) {
        return;
    }
    m_item_recording_active              = false;
    m_imgui_context->TestEngineHookItems = false;
    m_imgui_context->ItemUnclipByLog     = m_item_unclip_saved;
    m_item_recorder.end_frame();
}

auto Imgui_host::want_capture_keyboard() const -> bool
{
    ImGuiIO& io = m_imgui_context->IO;
    return io.WantCaptureKeyboard && !m_request_keyboard;
}

auto Imgui_host::is_popup_escape(const erhe::window::Input_event& input_event) const -> bool
{
    return
        input_event.u.key_event.pressed &&
        (input_event.u.key_event.keycode == erhe::window::Key_escape) &&
        !m_imgui_context->OpenPopupStack.empty();
}

auto Imgui_host::want_capture_mouse() const -> bool
{
    ImGuiIO& io = m_imgui_context->IO;
    return io.WantCaptureMouse && !m_request_mouse;
}

auto Imgui_host::get_window_request_keyboard() const -> bool
{
    return m_request_keyboard;
}
auto Imgui_host::get_window_request_mouse() const -> bool
{
    return m_request_mouse;
}

auto Imgui_host::has_cursor() const -> bool
{
    return m_has_cursor;
}

auto Imgui_host::imgui_context() const -> ImGuiContext*
{
    return m_imgui_context;
}

auto Imgui_host::get_root_dock_id() const -> ImGuiID
{
    return m_root_dock_id;
}

void Imgui_host::set_begin_callback(const std::function<void(Imgui_host& viewport)>& callback)
{
    m_begin_callback = callback;
}

void Imgui_host::on_ui_font_size_changed(float, float, Layout_scaling)
{
}

void Imgui_host::begin_layout_scaling()
{
}

void Imgui_host::end_layout_scaling()
{
}

auto Imgui_host::get_ui_scale() const -> float
{
    return m_ui_scale;
}

auto Imgui_host::get_scale_value() const -> float
{
    return 1.0f;
}

void Imgui_host::update_input_request(const bool request_keyboard, const bool request_mouse)
{
    m_request_keyboard = request_keyboard;
    m_request_mouse    = request_mouse;
}

void Imgui_host::request_cursor_relative_hold()
{
    m_request_cursor_relative_hold = true;
}

void Imgui_host::clear_finger_windows()
{
    m_finger_window_ids.clear();
}

void Imgui_host::add_finger_window(const ImGuiID root_window_id)
{
    m_finger_window_ids.push_back(root_window_id);
}

auto Imgui_host::get_mouse_position() const -> glm::vec2
{
    ImGuiIO& io = m_imgui_context->IO;
    return glm::vec2{io.MousePos.x, io.MousePos.y};
}

#pragma region Events

// Note: All handlers here return false, in order to
//       let other, later event handlers to process
//       these events as well.
auto Imgui_host::on_cursor_enter_event(const erhe::window::Input_event& input_event) -> bool
{
    const erhe::window::Cursor_enter_event& cursor_enter_event = input_event.u.cursor_enter_event;
    SPDLOG_LOGGER_TRACE(log_input_events, "on_cursor_enter_event({}) {}", cursor_enter_event.entered, get_name());
    m_has_cursor = cursor_enter_event.entered != 0;
    ImGuiIO& io = m_imgui_context->IO;
    if (!m_has_cursor) {
        io.AddMousePosEvent(-FLT_MAX, -FLT_MAX);
    }
    return true;
}

auto Imgui_host::on_window_focus_event(const erhe::window::Input_event& input_event) -> bool
{
    SPDLOG_LOGGER_TRACE(log_input_events, "Imgui_host::on_window_focus_event({}) {}", input_event.u.window_focus_event.focused, get_name());
    ImGuiIO& io = m_imgui_context->IO;
    io.AddFocusEvent(input_event.u.window_focus_event.focused);
    return true;
}

auto Imgui_host::on_mouse_move_event(const erhe::window::Input_event& input_event) -> bool
{
    SPDLOG_LOGGER_TRACE(log_input_events, "Imgui_host::on_mouse_move_event(x = {}, y = {}) {}", input_event.u.mouse_move_event.x, input_event.u.mouse_move_event.y, get_name());
    ImGuiIO& io = m_imgui_context->IO;
    io.AddMousePosEvent(input_event.u.mouse_move_event.x, input_event.u.mouse_move_event.y);
    return want_capture_mouse();
}

auto Imgui_host::on_mouse_button_event(const erhe::window::Input_event& input_event) -> bool
{
    int imgui_mouse_button = from_erhe(input_event.u.mouse_button_event.button);
    if (imgui_mouse_button < 0) {
        return false;
    }

    ImGuiIO& io = m_imgui_context->IO;
    io.AddMouseButtonEvent(imgui_mouse_button, input_event.u.mouse_button_event.pressed);
    return want_capture_mouse();
}

auto Imgui_host::on_mouse_wheel_event(const erhe::window::Input_event& input_event) -> bool
{
    ImGuiIO& io = m_imgui_context->IO;
    io.AddMouseWheelEvent(input_event.u.mouse_wheel_event.x, input_event.u.mouse_wheel_event.y);
    return want_capture_mouse();
}

auto Imgui_host::on_key_event(const erhe::window::Input_event& input_event) -> bool
{
    using erhe::window::Keycode;

    ImGuiIO& io = m_imgui_context->IO;
    update_key_modifiers(io, input_event.u.key_event.modifier_mask);
    io.AddKeyEvent(from_erhe(input_event.u.key_event.keycode), input_event.u.key_event.pressed);
    return want_capture_keyboard() || is_popup_escape(input_event);
}

auto Imgui_host::on_text_event(const erhe::window::Input_event& input_event) -> bool
{
    ImGuiIO& io = m_imgui_context->IO;
    io.AddInputCharactersUTF8(input_event.u.text_event.utf8_text);
    return want_capture_keyboard();
}

auto Imgui_host::on_char_event(const erhe::window::Input_event& input_event) -> bool
{
    ImGuiIO& io = m_imgui_context->IO;
    io.AddInputCharacter(input_event.u.char_event.codepoint);
    return want_capture_keyboard();
}

#pragma endregion Events

} // namespace erhe::imgui

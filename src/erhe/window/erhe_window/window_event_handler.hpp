#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>
#include <string_view>
#include <vector>

namespace erhe::xr {
    class Xr_action;
    class Xr_action_boolean;
    class Xr_action_float;
    class Xr_action_vector2f;
}

namespace erhe::window {

class Context_window;

#pragma region Keycode
using Keycode = signed int;
constexpr Keycode Key_unknown       =  -1;
constexpr Keycode Key_space         =  32;
constexpr Keycode Key_apostrophe    =  39;
constexpr Keycode Key_comma         =  44;
constexpr Keycode Key_minus         =  45;
constexpr Keycode Key_period        =  46;
constexpr Keycode Key_slash         =  47;
constexpr Keycode Key_0             =  48;
constexpr Keycode Key_1             =  49;
constexpr Keycode Key_2             =  50;
constexpr Keycode Key_3             =  51;
constexpr Keycode Key_4             =  52;
constexpr Keycode Key_5             =  53;
constexpr Keycode Key_6             =  54;
constexpr Keycode Key_7             =  55;
constexpr Keycode Key_8             =  56;
constexpr Keycode Key_9             =  57;
constexpr Keycode Key_semicolon     =  59;
constexpr Keycode Key_equal         =  61;
constexpr Keycode Key_a             =  65;
constexpr Keycode Key_b             =  66;
constexpr Keycode Key_c             =  67;
constexpr Keycode Key_d             =  68;
constexpr Keycode Key_e             =  69;
constexpr Keycode Key_f             =  70;
constexpr Keycode Key_g             =  71;
constexpr Keycode Key_h             =  72;
constexpr Keycode Key_i             =  73;
constexpr Keycode Key_j             =  74;
constexpr Keycode Key_k             =  75;
constexpr Keycode Key_l             =  76;
constexpr Keycode Key_m             =  77;
constexpr Keycode Key_n             =  78;
constexpr Keycode Key_o             =  79;
constexpr Keycode Key_p             =  80;
constexpr Keycode Key_q             =  81;
constexpr Keycode Key_r             =  82;
constexpr Keycode Key_s             =  83;
constexpr Keycode Key_t             =  84;
constexpr Keycode Key_u             =  85;
constexpr Keycode Key_v             =  86;
constexpr Keycode Key_w             =  87;
constexpr Keycode Key_x             =  88;
constexpr Keycode Key_y             =  89;
constexpr Keycode Key_z             =  90;
constexpr Keycode Key_left_bracket  =  91;
constexpr Keycode Key_backslash     =  92;
constexpr Keycode Key_right_bracket =  93;
constexpr Keycode Key_grave_accent  =  96;
constexpr Keycode Key_world_1       = 161;
constexpr Keycode Key_world_2       = 162;
constexpr Keycode Key_escape        = 256;
constexpr Keycode Key_enter         = 257;
constexpr Keycode Key_tab           = 258;
constexpr Keycode Key_backspace     = 259;
constexpr Keycode Key_insert        = 260;
constexpr Keycode Key_delete        = 261;
constexpr Keycode Key_right         = 262;
constexpr Keycode Key_left          = 263;
constexpr Keycode Key_down          = 264;
constexpr Keycode Key_up            = 265;
constexpr Keycode Key_page_up       = 266;
constexpr Keycode Key_page_down     = 267;
constexpr Keycode Key_home          = 268;
constexpr Keycode Key_end           = 269;
constexpr Keycode Key_caps_lock     = 280;
constexpr Keycode Key_scroll_lock   = 281;
constexpr Keycode Key_num_lock      = 282;
constexpr Keycode Key_print_screen  = 283;
constexpr Keycode Key_pause         = 284;
constexpr Keycode Key_f1            = 290;
constexpr Keycode Key_f2            = 291;
constexpr Keycode Key_f3            = 292;
constexpr Keycode Key_f4            = 293;
constexpr Keycode Key_f5            = 294;
constexpr Keycode Key_f6            = 295;
constexpr Keycode Key_f7            = 296;
constexpr Keycode Key_f8            = 297;
constexpr Keycode Key_f9            = 298;
constexpr Keycode Key_f10           = 299;
constexpr Keycode Key_f11           = 300;
constexpr Keycode Key_f12           = 301;
constexpr Keycode Key_f13           = 302;
constexpr Keycode Key_f14           = 303;
constexpr Keycode Key_f15           = 304;
constexpr Keycode Key_f16           = 305;
constexpr Keycode Key_f17           = 306;
constexpr Keycode Key_f18           = 307;
constexpr Keycode Key_f19           = 308;
constexpr Keycode Key_f20           = 309;
constexpr Keycode Key_f21           = 310;
constexpr Keycode Key_f22           = 311;
constexpr Keycode Key_f23           = 312;
constexpr Keycode Key_f24           = 313;
constexpr Keycode Key_f25           = 314;
constexpr Keycode Key_kp_0          = 320;
constexpr Keycode Key_kp_1          = 321;
constexpr Keycode Key_kp_2          = 322;
constexpr Keycode Key_kp_3          = 323;
constexpr Keycode Key_kp_4          = 324;
constexpr Keycode Key_kp_5          = 325;
constexpr Keycode Key_kp_6          = 326;
constexpr Keycode Key_kp_7          = 327;
constexpr Keycode Key_kp_8          = 328;
constexpr Keycode Key_kp_9          = 329;
constexpr Keycode Key_kp_decimal    = 330;
constexpr Keycode Key_kp_divide     = 331;
constexpr Keycode Key_kp_multiply   = 332;
constexpr Keycode Key_kp_subtract   = 333;
constexpr Keycode Key_kp_add        = 334;
constexpr Keycode Key_kp_enter      = 335;
constexpr Keycode Key_kp_equal      = 336;
constexpr Keycode Key_left_shift    = 340;
constexpr Keycode Key_left_control  = 341;
constexpr Keycode Key_left_alt      = 342;
constexpr Keycode Key_left_super    = 343;
constexpr Keycode Key_right_shift   = 344;
constexpr Keycode Key_right_control = 345;
constexpr Keycode Key_right_alt     = 346;
constexpr Keycode Key_right_super   = 347;
constexpr Keycode Key_menu          = 348;
constexpr Keycode Key_back          = 349; // of Android, also its back gesture (doc/erhe/window.md "Back button")
constexpr Keycode Key_last          = Key_back;

extern auto c_str(Keycode code) -> const char*;

// Inverse of c_str(Keycode): Key_unknown when the name matches no key.
[[nodiscard]] extern auto keycode_from_string(std::string_view name) -> Keycode;

using Key_modifier_mask = uint32_t;
constexpr Key_modifier_mask Key_modifier_bit_ctrl  = 0x0001u;
constexpr Key_modifier_mask Key_modifier_bit_shift = 0x0002u;
constexpr Key_modifier_mask Key_modifier_bit_super = 0x0004u;
constexpr Key_modifier_mask Key_modifier_bit_menu  = 0x0008u;

using Mouse_button = uint32_t;
constexpr Mouse_button Mouse_button_left   = 0;
constexpr Mouse_button Mouse_button_right  = 1;
constexpr Mouse_button Mouse_button_middle = 2;
constexpr Mouse_button Mouse_button_wheel  = 3;
constexpr Mouse_button Mouse_button_x1     = 4;
constexpr Mouse_button Mouse_button_x2     = 5;
constexpr Mouse_button Mouse_button_count  = 6;
constexpr Mouse_button Mouse_button_none   = 0xffffffff;

extern auto c_str(Mouse_button button) -> const char*;

// Inverse of c_str(Mouse_button): Mouse_button_none when the name matches no
// button.
[[nodiscard]] extern auto mouse_button_from_string(std::string_view name) -> Mouse_button;
#pragma endregion Keycode

// How a device wheel step reaches the input events (doc/erhe/window.md "Mouse wheel direction").
enum class Mouse_wheel_direction : unsigned int {
    normal = 0,
    inverted
};

enum class Input_event_type : unsigned int {
    no_event                =  0,
    key_event               =  1,
    text_event              =  2,
    char_event              =  3,
    window_focus_event      =  4,
    cursor_enter_event      =  5,
    mouse_move_event        =  6,
    mouse_button_event      =  7,
    mouse_wheel_event       =  8,
    controller_axis_event   =  9,
    controller_button_event = 10,
    window_resize_event     = 11,
    window_refresh_event    = 12,
    window_close_event      = 13,
    xr_boolean_event        = 14,
    xr_float_event          = 15,
    xr_vector2f_event       = 16,
    window_scale_event      = 17,
    file_drop_event         = 18,
    finger_event            = 19
};

class Key_event
{
public:
    signed int keycode;
    uint32_t   modifier_mask;
    bool       pressed;

    [[nodiscard]] auto describe() const -> std::string;
};

// Longer text arrives as several events in a row, each with whole characters.
class Text_event
{
public:
    char utf8_text[32];

    [[nodiscard]] auto describe() const -> std::string;
};

class Char_event
{
public:
    unsigned int codepoint;

    [[nodiscard]] auto describe() const -> std::string;
};

// The bytes of the first Text_event for utf8_text: as many whole characters as fit.
[[nodiscard]] extern auto get_text_event_length(std::string_view utf8_text) -> std::size_t;

class Cursor_enter_event
{
public:
    int entered;

    [[nodiscard]] auto describe() const -> std::string;
};

class Mouse_move_event
{
public:
    float    x;
    float    y;
    float    dx;
    float    dy;
    uint32_t modifier_mask;

    [[nodiscard]] auto describe() const -> std::string;
};

class Mouse_button_event
{
public:
    uint32_t button;
    bool     pressed;
    uint32_t modifier_mask;

    [[nodiscard]] auto describe() const -> std::string;
};

class Mouse_wheel_event
{
public:
    float    x;
    float    y;
    uint32_t modifier_mask;

    [[nodiscard]] auto describe() const -> std::string;
};

// A finger from its down event to its up or cancel event (doc/erhe/window.md "Fingers").
class Finger_id
{
public:
    uint64_t device;
    uint64_t finger; // unique for the device

    [[nodiscard]] auto operator==(const Finger_id&) const -> bool = default;
};

enum class Finger_phase : unsigned int {
    down = 0,
    move,
    up,
    cancel // the system took the touch away: what the finger began ends without acting
};

[[nodiscard]] extern auto c_str(Finger_phase phase) -> const char*;

class Finger_event
{
public:
    Finger_id    id;
    Finger_phase phase;
    float        x; // pixels, as those of Mouse_move_event
    float        y;
    float        dx;
    float        dy;

    [[nodiscard]] auto describe() const -> std::string;
};

class Controller_axis_event
{
public:
    int      controller;
    int      axis;
    float    value;
    uint32_t modifier_mask;

    [[nodiscard]] auto describe() const -> std::string;
};

class Controller_button_event
{
public:
    int      controller;
    int      button;
    bool     value;
    uint32_t modifier_mask;

    [[nodiscard]] auto describe() const -> std::string;
};

class Window_resize_event
{
public:
    int width;
    int height;

    [[nodiscard]] auto describe() const -> std::string;
};

enum class Close_source : unsigned int {
    window = 0, // the user closes the window
    quit        // the system or the user ends the program: a signal, Cmd+Q
};

class Window_close_event
{
public:
    [[nodiscard]] auto describe() const -> std::string;

    Close_source source;
};

class Window_refresh_event
{
public:
    [[nodiscard]] auto describe() const -> std::string;
};

class Window_focus_event
{
public:
    bool focused;

    [[nodiscard]] auto describe() const -> std::string;
};

class Window_scale_event
{
public:
    float scale;

    [[nodiscard]] auto describe() const -> std::string;
};

class Xr_boolean_event
{
public:
    erhe::xr::Xr_action_boolean* action;
    bool                         value;

    [[nodiscard]] auto describe() const -> std::string;
};

class Xr_float_event
{
public:
    erhe::xr::Xr_action_float* action;
    float value;

    [[nodiscard]] auto describe() const -> std::string;
};

class Xr_vector2f_event
{
public:
    erhe::xr::Xr_action_vector2f* action;
    float x;
    float y;

    [[nodiscard]] auto describe() const -> std::string;
};

// The files and folders of one drop on the window (doc/erhe/window.md "File drop")
class File_drop_event
{
public:
    std::vector<std::filesystem::path> paths;

    [[nodiscard]] auto describe() const -> std::string;
};

class Input_event
{
public:
    Input_event_type type;
    int64_t timestamp_ns;
    bool handled{false};
    union Imgui_event_union {
        Key_event               key_event;
        Text_event              text_event;
        Char_event              char_event;
        Window_focus_event      window_focus_event;
        Cursor_enter_event      cursor_enter_event;
        Mouse_move_event        mouse_move_event;
        Mouse_button_event      mouse_button_event;
        Mouse_wheel_event       mouse_wheel_event;
        Finger_event            finger_event;
        Controller_axis_event   controller_axis_event;
        Controller_button_event controller_button_event;
        Window_resize_event     window_resize_event;
        Window_close_event      window_close_event;
        Window_refresh_event    window_refresh_event;
        Window_scale_event      window_scale_event;
        Xr_boolean_event        xr_boolean_event;
        Xr_float_event          xr_float_event;
        Xr_vector2f_event       xr_vector2f_event;
        bool                    dummy;
    } u;
    std::shared_ptr<const File_drop_event> file_drop_event{}; // set for that type only; not in the union, which holds trivial types

    // A key, mouse button, finger, controller button or XR boolean action going down.
    [[nodiscard]] auto is_press() const -> bool;
    [[nodiscard]] auto describe() const -> std::string;
};

class Input_event_handler
{
public:
    virtual ~Input_event_handler() noexcept;
    
    virtual auto dispatch_input_event      (Input_event& input_event) -> bool;
    virtual auto on_key_event              (const Input_event&) -> bool { return false; }
    virtual auto on_text_event             (const Input_event&) -> bool { return false; }
    virtual auto on_char_event             (const Input_event&) -> bool { return false; }
    virtual auto on_window_focus_event     (const Input_event&) -> bool { return false; }
    virtual auto on_cursor_enter_event     (const Input_event&) -> bool { return false; }
    virtual auto on_mouse_move_event       (const Input_event&) -> bool { return false; }
    virtual auto on_mouse_button_event     (const Input_event&) -> bool { return false; }
    virtual auto on_mouse_wheel_event      (const Input_event&) -> bool { return false; }
    virtual auto on_finger_event           (const Input_event&) -> bool { return false; }
    virtual auto on_controller_axis_event  (const Input_event&) -> bool { return false; }
    virtual auto on_controller_button_event(const Input_event&) -> bool { return false; }
    virtual auto on_window_resize_event    (const Input_event&) -> bool { return false; }
    virtual auto on_window_close_event     (const Input_event&) -> bool { return false; }
    virtual auto on_window_refresh_event   (const Input_event&) -> bool { return false; }
    virtual auto on_window_scale_event     (const Input_event&) -> bool { return false; }
    virtual auto on_file_drop_event        (const Input_event&) -> bool { return false; }
    virtual auto on_xr_boolean_event       (const Input_event&) -> bool { return false; }
    virtual auto on_xr_float_event         (const Input_event&) -> bool { return false; }
    virtual auto on_xr_vector2f_event      (const Input_event&) -> bool { return false; }
};

} // namespace erhe::window

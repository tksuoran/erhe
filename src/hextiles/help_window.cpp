#include "help_window.hpp"

#include "manual.hpp"
#include "tile_renderer.hpp"

#include "erhe_commands/commands.hpp"
#include "erhe_commands/key_binding.hpp"
#include "erhe_imgui/imgui_windows.hpp"
#include "erhe_window/window_event_handler.hpp"

#include <imgui/imgui.h>

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <numbers>
#include <span>
#include <string_view>

namespace hextiles {

namespace {

using erhe::window::Keycode;

// All lengths are in key pitches, the distance from one key to the next
constexpr float  canvas_width     = 22.25f;
constexpr float  canvas_height    = 11.93f;
constexpr float  keyboard_width   = 18.25f;
constexpr float  keyboard_height  =  6.5f;
constexpr ImVec2 keyboard_origin  {0.27f, 0.27f};
constexpr float  smallest_pitch   = 32.0f; // pixels; a smaller window scrolls
constexpr float  small_text       = 0.25f;
constexpr float  large_text       = 0.28125f;
constexpr float  line_height_of_em = 1.257f; // Source Sans; ImGui measures a font by its line height
constexpr int    infantry_place   = 2;       // in the unit tiles

constexpr ImU32 plate_fill    = IM_COL32( 36,  36,  36, 255);
constexpr ImU32 plate_border  = IM_COL32( 52,  52,  52, 255);
constexpr ImU32 quiet_fill    = IM_COL32( 44,  44,  44, 255);
constexpr ImU32 quiet_border  = IM_COL32( 69,  69,  69, 255);
constexpr ImU32 quiet_text    = IM_COL32(149, 149, 149, 255);
constexpr ImU32 name_text     = IM_COL32(240, 240, 240, 255);
constexpr ImU32 meaning_text  = IM_COL32(230, 230, 230, 255);
constexpr ImU32 panel_fill    = IM_COL32( 42,  42,  42, 255);
constexpr ImU32 panel_border  = IM_COL32( 56,  56,  56, 255);
constexpr ImU32 chip_fill     = IM_COL32( 56,  56,  56, 255);
constexpr ImU32 chip_border   = IM_COL32(106, 106, 106, 255);
constexpr ImU32 unit_fill     = IM_COL32( 58,  58,  58, 255);
constexpr ImU32 unit_border   = IM_COL32(200, 200, 200, 255);

enum class Key_group : unsigned int {
    move = 0,
    choose,
    orders,
    engineers,
    map,
    help,
    mouse
};

class Group_style
{
public:
    const char* name;
    ImU32       color;
    ImU32       fill; // 15 % of the color over quiet_fill
};

// By Key_group. The colors stay apart for red-green blindness; each group also has a mark of its own.
constexpr std::array<Group_style, 7> c_groups{{
    {"Move the unit",   IM_COL32(255, 220,  79, 255), IM_COL32(76, 70, 49, 255)},
    {"Choose the unit", IM_COL32(105, 225, 173, 255), IM_COL32(53, 71, 63, 255)},
    {"Unit orders",     IM_COL32( 88, 175, 254, 255), IM_COL32(51, 64, 76, 255)},
    {"Engineers",       IM_COL32(255, 146,  94, 255), IM_COL32(76, 59, 52, 255)},
    {"Map",             IM_COL32(247, 193, 239, 255), IM_COL32(74, 66, 73, 255)},
    {"Help",            IM_COL32(230, 230, 230, 255), unit_fill},
    {"Mouse",           IM_COL32(230, 230, 230, 255), unit_fill}
}};

[[nodiscard]] auto get_style(const Key_group group) -> const Group_style&
{
    return c_groups[static_cast<std::size_t>(group)];
}

enum class Symbol : unsigned int {
    none = 0,
    arrow,
    plus,
    minus
};

// What a key says that is bound to the command
class Command_label
{
public:
    std::string_view command;
    Key_group        group;
    const char*      word;
    Symbol           symbol{Symbol::none};
    float            angle {0.0f}; // of the arrow in degrees, counterclockwise from the right
};

constexpr std::array<Command_label, 27> c_command_labels{{
    {"Game.move_unit_n",          Key_group::move,      "",         Symbol::arrow,  90.0f},
    {"Game.move_unit_ne",         Key_group::move,      "",         Symbol::arrow,  30.0f},
    {"Game.move_unit_se",         Key_group::move,      "",         Symbol::arrow, 330.0f},
    {"Game.move_unit_s",          Key_group::move,      "",         Symbol::arrow, 270.0f},
    {"Game.move_unit_sw",         Key_group::move,      "",         Symbol::arrow, 210.0f},
    {"Game.move_unit_nw",         Key_group::move,      "",         Symbol::arrow, 150.0f},
    {"Game.select_previous_unit", Key_group::choose,    "Prev"},
    {"Game.select_next_unit",     Key_group::choose,    "Next"},
    {"Game.skip_unit",            Key_group::choose,    "Skip this unit for this turn"},
    {"Game.sentry",               Key_group::orders,    "Sentry"},
    {"Game.toggle_mode",          Key_group::orders,    "Hide"},
    {"Game.cancel_orders",        Key_group::orders,    "Cancel"},
    {"Game.build_road",           Key_group::engineers, "Road"},
    {"Game.build_fortress",       Key_group::engineers, "Fortress"},
    {"Game.build_bridge",         Key_group::engineers, "Bridge"},
    {"Game.build_field",          Key_group::engineers, "Field"},
    {"Game.build_plain",          Key_group::engineers, "Plain"},
    {"Game.demolish",             Key_group::engineers, "Demolish"},
    {"Game.cancel_demolition",    Key_group::engineers, "Cancel"},
    {"Map.scroll_up",             Key_group::map,       "Map",      Symbol::arrow,  90.0f},
    {"Map.scroll_left",           Key_group::map,       "Map",      Symbol::arrow, 180.0f},
    {"Map.scroll_down",           Key_group::map,       "Map",      Symbol::arrow, 270.0f},
    {"Map.scroll_right",          Key_group::map,       "Map",      Symbol::arrow,   0.0f},
    {"Map.zoom_in",               Key_group::map,       "Zoom",     Symbol::plus},
    {"Map.zoom_out",              Key_group::map,       "Zoom",     Symbol::minus},
    {"Map.grid_cycle",            Key_group::map,       "Grid"},
    {"Help.toggle",               Key_group::help,      "Help"}
}};

class Key_cell
{
public:
    Keycode     key;
    const char* name;
    float       x;
    float       y;
    float       width{1.0f};
};

// The US keyboard without its keypad
constexpr std::array<Key_cell, 87> c_key_cells{{
    {erhe::window::Key_escape,        "Esc",        0.0f,  0.0f},
    {erhe::window::Key_f1,            "F1",         2.0f,  0.0f},
    {erhe::window::Key_f2,            "F2",         3.0f,  0.0f},
    {erhe::window::Key_f3,            "F3",         4.0f,  0.0f},
    {erhe::window::Key_f4,            "F4",         5.0f,  0.0f},
    {erhe::window::Key_f5,            "F5",         6.5f,  0.0f},
    {erhe::window::Key_f6,            "F6",         7.5f,  0.0f},
    {erhe::window::Key_f7,            "F7",         8.5f,  0.0f},
    {erhe::window::Key_f8,            "F8",         9.5f,  0.0f},
    {erhe::window::Key_f9,            "F9",        11.0f,  0.0f},
    {erhe::window::Key_f10,           "F10",       12.0f,  0.0f},
    {erhe::window::Key_f11,           "F11",       13.0f,  0.0f},
    {erhe::window::Key_f12,           "F12",       14.0f,  0.0f},
    {erhe::window::Key_print_screen,  "PrtSc",     15.25f, 0.0f},
    {erhe::window::Key_scroll_lock,   "ScrLk",     16.25f, 0.0f},
    {erhe::window::Key_pause,         "Pause",     17.25f, 0.0f},

    {erhe::window::Key_grave_accent,  "`",          0.0f,  1.5f},
    {erhe::window::Key_1,             "1",          1.0f,  1.5f},
    {erhe::window::Key_2,             "2",          2.0f,  1.5f},
    {erhe::window::Key_3,             "3",          3.0f,  1.5f},
    {erhe::window::Key_4,             "4",          4.0f,  1.5f},
    {erhe::window::Key_5,             "5",          5.0f,  1.5f},
    {erhe::window::Key_6,             "6",          6.0f,  1.5f},
    {erhe::window::Key_7,             "7",          7.0f,  1.5f},
    {erhe::window::Key_8,             "8",          8.0f,  1.5f},
    {erhe::window::Key_9,             "9",          9.0f,  1.5f},
    {erhe::window::Key_0,             "0",         10.0f,  1.5f},
    {erhe::window::Key_minus,         "-",         11.0f,  1.5f},
    {erhe::window::Key_equal,         "=",         12.0f,  1.5f},
    {erhe::window::Key_backspace,     "Backspace", 13.0f,  1.5f, 2.0f},
    {erhe::window::Key_insert,        "Ins",       15.25f, 1.5f},
    {erhe::window::Key_home,          "Home",      16.25f, 1.5f},
    {erhe::window::Key_page_up,       "PgUp",      17.25f, 1.5f},

    {erhe::window::Key_tab,           "Tab",        0.0f,  2.5f, 1.5f},
    {erhe::window::Key_q,             "Q",          1.5f,  2.5f},
    {erhe::window::Key_w,             "W",          2.5f,  2.5f},
    {erhe::window::Key_e,             "E",          3.5f,  2.5f},
    {erhe::window::Key_r,             "R",          4.5f,  2.5f},
    {erhe::window::Key_t,             "T",          5.5f,  2.5f},
    {erhe::window::Key_y,             "Y",          6.5f,  2.5f},
    {erhe::window::Key_u,             "U",          7.5f,  2.5f},
    {erhe::window::Key_i,             "I",          8.5f,  2.5f},
    {erhe::window::Key_o,             "O",          9.5f,  2.5f},
    {erhe::window::Key_p,             "P",         10.5f,  2.5f},
    {erhe::window::Key_left_bracket,  "[",         11.5f,  2.5f},
    {erhe::window::Key_right_bracket, "]",         12.5f,  2.5f},
    {erhe::window::Key_backslash,     "\\",        13.5f,  2.5f, 1.5f},
    {erhe::window::Key_delete,        "Del",       15.25f, 2.5f},
    {erhe::window::Key_end,           "End",       16.25f, 2.5f},
    {erhe::window::Key_page_down,     "PgDn",      17.25f, 2.5f},

    {erhe::window::Key_caps_lock,     "Caps Lock",  0.0f,  3.5f, 1.75f},
    {erhe::window::Key_a,             "A",          1.75f, 3.5f},
    {erhe::window::Key_s,             "S",          2.75f, 3.5f},
    {erhe::window::Key_d,             "D",          3.75f, 3.5f},
    {erhe::window::Key_f,             "F",          4.75f, 3.5f},
    {erhe::window::Key_g,             "G",          5.75f, 3.5f},
    {erhe::window::Key_h,             "H",          6.75f, 3.5f},
    {erhe::window::Key_j,             "J",          7.75f, 3.5f},
    {erhe::window::Key_k,             "K",          8.75f, 3.5f},
    {erhe::window::Key_l,             "L",          9.75f, 3.5f},
    {erhe::window::Key_semicolon,     ";",         10.75f, 3.5f},
    {erhe::window::Key_apostrophe,    "'",         11.75f, 3.5f},
    {erhe::window::Key_enter,         "Enter",     12.75f, 3.5f, 2.25f},

    {erhe::window::Key_left_shift,    "Shift",      0.0f,  4.5f, 2.25f},
    {erhe::window::Key_z,             "Z",          2.25f, 4.5f},
    {erhe::window::Key_x,             "X",          3.25f, 4.5f},
    {erhe::window::Key_c,             "C",          4.25f, 4.5f},
    {erhe::window::Key_v,             "V",          5.25f, 4.5f},
    {erhe::window::Key_b,             "B",          6.25f, 4.5f},
    {erhe::window::Key_n,             "N",          7.25f, 4.5f},
    {erhe::window::Key_m,             "M",          8.25f, 4.5f},
    {erhe::window::Key_comma,         ",",          9.25f, 4.5f},
    {erhe::window::Key_period,        ".",         10.25f, 4.5f},
    {erhe::window::Key_slash,         "/",         11.25f, 4.5f},
    {erhe::window::Key_right_shift,   "Shift",     12.25f, 4.5f, 2.75f},
    {erhe::window::Key_up,            "",          16.25f, 4.5f},

    {erhe::window::Key_left_control,  "Ctrl",       0.0f,  5.5f, 1.25f},
    {erhe::window::Key_left_super,    "Win",        1.25f, 5.5f, 1.25f},
    {erhe::window::Key_left_alt,      "Alt",        2.5f,  5.5f, 1.25f},
    {erhe::window::Key_space,         "Space",      3.75f, 5.5f, 6.25f},
    {erhe::window::Key_right_alt,     "Alt",       10.0f,  5.5f, 1.25f},
    {erhe::window::Key_right_super,   "Win",       11.25f, 5.5f, 1.25f},
    {erhe::window::Key_menu,          "Menu",      12.5f,  5.5f, 1.25f},
    {erhe::window::Key_right_control, "Ctrl",      13.75f, 5.5f, 1.25f},
    {erhe::window::Key_left,          "",          15.25f, 5.5f},
    {erhe::window::Key_down,          "",          16.25f, 5.5f},
    {erhe::window::Key_right,         "",          17.25f, 5.5f}
}};

// The cursor keys have an arrow for a name
[[nodiscard]] auto is_cursor_key(const Keycode key) -> bool
{
    return (key == erhe::window::Key_left) || (key == erhe::window::Key_right) || (key == erhe::window::Key_up) || (key == erhe::window::Key_down);
}

[[nodiscard]] auto get_cursor_key_angle(const Keycode key) -> float
{
    return (key == erhe::window::Key_right) ? 0.0f : (key == erhe::window::Key_up) ? 90.0f : (key == erhe::window::Key_left) ? 180.0f : 270.0f;
}

// One line below the keyboard: the keys of the commands, or a text in the place of a key, and what they do
class Legend_line
{
public:
    std::array<std::string_view, 5> commands{};
    const char*                     chip    {nullptr};
    const char*                     meaning {nullptr};
};

constexpr std::array<Legend_line, 1> c_move_lines{{
    {{}, "Keypad", "7 8 9 and 4 5 6 (or 1 2 3) move the unit too"}
}};
constexpr std::array<Legend_line, 1> c_choose_lines{{
    {{"Game.select_previous_unit", "Game.select_next_unit"}, nullptr, "Previous and next unit that can still act"}
}};
constexpr std::array<Legend_line, 3> c_orders_lines{{
    {{"Game.sentry"},        nullptr, "Again: wake the unit up"},
    {{"Game.toggle_mode"},   nullptr, "Hide or dive. Again: come up"},
    {{"Game.cancel_orders"}, nullptr, "Cancel orders: forget where it was going"}
}};
constexpr std::array<Legend_line, 4> c_engineers_lines{{
    {{"Game.build_road", "Game.build_fortress", "Game.build_bridge", "Game.build_field", "Game.build_plain"}, nullptr, "Build in the unit's own hex"},
    {{"Game.demolish"},          nullptr, "Demolish: then click the hex"},
    {{},                         nullptr, "Again: demolish the unit's own hex"},
    {{"Game.cancel_demolition"}, nullptr, "Cancel the demolition"}
}};
constexpr std::array<Legend_line, 3> c_map_lines{{
    {{"Map.scroll_up", "Map.scroll_left", "Map.scroll_down", "Map.scroll_right"}, nullptr, "Scroll"},
    {{"Map.zoom_out", "Map.zoom_in"}, nullptr, "Zoom out, zoom in"},
    {{"Map.grid_cycle"},              nullptr, "Grid: off, or one of two kinds"}
}};
constexpr std::array<Legend_line, 6> c_mouse_lines{{
    {{}, "Left click",          "Select a hex. Again: the next unit in it"},
    {{}, "Right click",         "Go there, attack, fire or unload"},
    {{}, "Shift + right click", "Fire at any hex in range"},
    {{}, nullptr,               "Engineers: demolish the hex instead"},
    {{}, "Right drag",          "Move the map"},
    {{}, "Wheel",               "Zoom"}
}};

[[nodiscard]] auto find_command_label(const std::string_view command) -> const Command_label*
{
    const auto i = std::find_if(c_command_labels.begin(), c_command_labels.end(), [command](const Command_label& label) -> bool { return label.command == command; });
    return (i != c_command_labels.end()) ? &*i : nullptr;
}

[[nodiscard]] auto find_cell(const Keycode key) -> const Key_cell*
{
    const auto i = std::find_if(c_key_cells.begin(), c_key_cells.end(), [key](const Key_cell& cell) -> bool { return cell.key == key; });
    return (i != c_key_cells.end()) ? &*i : nullptr;
}

// Draws in key pitches from the top left corner of the picture
class Painter
{
public:
    Painter(const erhe::commands::Commands& commands, Tile_renderer& tile_renderer, const ImVec2 origin, const float pitch)
        : m_commands     {commands}
        , m_tile_renderer{tile_renderer}
        , m_draw_list    {*ImGui::GetWindowDrawList()}
        , m_font         {ImGui::GetFont()}
        , m_origin       {origin}
        , m_pitch        {pitch}
    {
    }

    void paint()
    {
        keyboard();
        ring();
        legend();
    }

private:
    [[nodiscard]] auto to_screen(const float x, const float y) const -> ImVec2
    {
        return ImVec2{m_origin.x + (x * m_pitch), m_origin.y + (y * m_pitch)};
    }

    [[nodiscard]] auto get_line_width(const float width) const -> float
    {
        return std::max(1.0f, width * m_pitch);
    }

    [[nodiscard]] auto get_text_width(const char* const text, const float size) const -> float
    {
        return m_font->CalcTextSizeA(size * line_height_of_em * m_pitch, FLT_MAX, 0.0f, text).x / m_pitch;
    }

    void text(const float x, const float baseline, const char* const text, const float size, const ImU32 color)
    {
        const float  font_size = size * line_height_of_em * m_pitch;
        const ImVec2 position  = to_screen(x, baseline);
        m_draw_list.AddText(m_font, font_size, ImVec2{position.x, position.y - m_font->GetFontBaked(font_size)->Ascent}, color, text);
    }

    void centered_text(const float x, const float baseline, const char* const string, const float size, const ImU32 color)
    {
        text(x - (0.5f * get_text_width(string, size)), baseline, string, size, color);
    }

    void line(const float x0, const float y0, const float x1, const float y1, const float width, const ImU32 color)
    {
        m_draw_list.AddLine(to_screen(x0, y0), to_screen(x1, y1), color, get_line_width(width));
    }

    void box(const float x, const float y, const float width, const float height, const float radius, const ImU32 fill, const ImU32 border, const float border_width)
    {
        const ImVec2 min = to_screen(x, y);
        const ImVec2 max = to_screen(x + width, y + height);
        m_draw_list.AddRectFilled(min, max, fill, radius * m_pitch);
        m_draw_list.AddRect(min, max, border, radius * m_pitch, get_line_width(border_width));
    }

    void arrow(const float x, const float y, const float length, const float width, const float head, const float angle, const ImU32 color)
    {
        const float radians = angle * std::numbers::pi_v<float> / 180.0f;
        const float dx      =  std::cos(radians);
        const float dy      = -std::sin(radians);
        const float tip_x   = x + (0.5f * length * dx);
        const float tip_y   = y + (0.5f * length * dy);
        const float neck_x  = tip_x - (head * dx);
        const float neck_y  = tip_y - (head * dy);
        const float side    = 0.62f * head;
        line(x - (0.5f * length * dx), y - (0.5f * length * dy), neck_x, neck_y, width, color);
        m_draw_list.AddTriangleFilled(
            to_screen(tip_x, tip_y), to_screen(neck_x - (side * dy), neck_y + (side * dx)), to_screen(neck_x + (side * dy), neck_y - (side * dx)), color
        );
    }

    // Corners on a circle; the first one is to the right for an angle of 0
    template <std::size_t N>
    [[nodiscard]] auto get_corners(const float x, const float y, const float radius, const float angle) const -> std::array<ImVec2, N>
    {
        std::array<ImVec2, N> corners{};
        for (std::size_t i = 0; i < N; ++i) {
            const float radians = (angle + (360.0f * static_cast<float>(i) / static_cast<float>(N))) * std::numbers::pi_v<float> / 180.0f;
            corners[i] = to_screen(x + (radius * std::cos(radians)), y + (radius * std::sin(radians)));
        }
        return corners;
    }

    void hexagon(const float x, const float y, const float radius, const ImU32 fill, const ImU32 border, const float border_width)
    {
        const std::array<ImVec2, 6> corners = get_corners<6>(x, y, radius, 0.0f);
        m_draw_list.AddConvexPolyFilled(corners.data(), 6, fill);
        m_draw_list.AddPolyline(corners.data(), 6, border, get_line_width(border_width), ImDrawFlags_Closed);
    }

    void mark(const float x, const float y, const float radius, const Key_group group)
    {
        const ImU32 color = get_style(group).color;
        switch (group) {
            case Key_group::move: {
                const std::array<ImVec2, 6> corners = get_corners<6>(x, y, 1.1f * radius, 0.0f);
                m_draw_list.AddConvexPolyFilled(corners.data(), 6, color);
                break;
            }
            case Key_group::choose: {
                const std::array<ImVec2, 3> corners = get_corners<3>(x, y, 1.15f * radius, 0.0f);
                m_draw_list.AddConvexPolyFilled(corners.data(), 3, color);
                break;
            }
            case Key_group::orders: {
                m_draw_list.AddCircleFilled(to_screen(x, y), radius * m_pitch, color);
                break;
            }
            case Key_group::engineers: {
                m_draw_list.AddRectFilled(to_screen(x - (0.9f * radius), y - (0.9f * radius)), to_screen(x + (0.9f * radius), y + (0.9f * radius)), color);
                break;
            }
            case Key_group::map: {
                const std::array<ImVec2, 4> corners = get_corners<4>(x, y, 1.2f * radius, 0.0f);
                m_draw_list.AddConvexPolyFilled(corners.data(), 4, color);
                break;
            }
            case Key_group::help:
            case Key_group::mouse: {
                m_draw_list.AddCircle(to_screen(x, y), 0.9f * radius * m_pitch, color, 0, get_line_width(0.03f));
                break;
            }
        }
    }

    // Of the command that the key is bound to; a key of the developer windows only has none
    [[nodiscard]] auto find_label(const Keycode key) const -> const Command_label*
    {
        for (const erhe::commands::Key_binding& binding : m_commands.get_key_bindings()) {
            const Command_label* const label = (binding.get_keycode() == key) ? find_command_label(binding.get_command()->get_name()) : nullptr;
            if (label != nullptr) {
                return label;
            }
        }
        return nullptr;
    }

    // The keys of the command that this keyboard has, in the order of their bindings
    [[nodiscard]] auto find_key(const std::string_view command, std::size_t index = 0) const -> const Key_cell*
    {
        for (const erhe::commands::Key_binding& binding : m_commands.get_key_bindings()) {
            if (command == binding.get_command()->get_name()) {
                const Key_cell* const cell = find_cell(binding.get_keycode());
                if ((cell != nullptr) && (index-- == 0)) {
                    return cell;
                }
            }
        }
        return nullptr;
    }

    // A word with its arrow or sign, centered; smaller when the key is too narrow for it
    void word(const Command_label& label, const float x, const float baseline, const float available_width)
    {
        const ImU32 color        = get_style(label.group).color;
        const float gap          = (label.symbol == Symbol::arrow) ? 0.07f : 0.09f;
        const float symbol_width = (label.symbol == Symbol::none) ? 0.0f : (label.symbol == Symbol::arrow) ? (gap + 0.26f) : (gap + 0.13f);
        const float full_width   = get_text_width(label.word, small_text);
        const float size         = small_text * std::min(1.0f, (available_width - symbol_width) / full_width);
        const float text_width   = get_text_width(label.word, size);
        const float left         = x - (0.5f * (text_width + symbol_width));
        const float middle       = baseline - 0.085f;
        text(left, baseline, label.word, size, color);
        if (label.symbol == Symbol::arrow) {
            arrow(left + text_width + gap + 0.13f, middle, 0.26f, 0.035f, 0.10f, label.angle, color);
        } else if (label.symbol != Symbol::none) {
            const float sign_x = left + text_width + gap;
            line(sign_x, middle, sign_x + 0.13f, middle, 0.035f, color);
            if (label.symbol == Symbol::plus) {
                line(sign_x + 0.065f, middle - 0.065f, sign_x + 0.065f, middle + 0.065f, 0.035f, color);
            }
        }
    }

    void key(const Key_cell& cell)
    {
        constexpr float inset  = 0.03f;
        const float     x      = keyboard_origin.x + cell.x + inset;
        const float     y      = keyboard_origin.y + cell.y + inset;
        const float     width  = cell.width - (2.0f * inset);
        const float     height = 1.0f - (2.0f * inset);
        const float     middle = x + (0.5f * width);
        const Command_label* const label = find_label(cell.key);
        if (label == nullptr) {
            box(x, y, width, height, 0.10f, quiet_fill, quiet_border, 0.0f);
            if (is_cursor_key(cell.key)) {
                arrow(middle, y + (0.5f * height), 0.30f, 0.035f, 0.13f, get_cursor_key_angle(cell.key), quiet_text);
            } else {
                text(x + 0.10f, y + 0.30f, cell.name, small_text, quiet_text);
            }
            return;
        }
        const Group_style& style = get_style(label->group);
        box(x, y, width, height, 0.10f, style.fill, (label->group == Key_group::help) ? unit_border : style.color, 0.025f);
        if (is_cursor_key(cell.key)) {
            arrow(x + 0.27f, y + 0.22f, 0.32f, 0.035f, 0.12f, get_cursor_key_angle(cell.key), name_text);
        } else {
            text(x + 0.10f, y + 0.33f, cell.name, large_text, name_text);
        }
        if (label->group == Key_group::move) {
            arrow(middle, y + 0.63f, 0.38f, 0.055f, 0.16f, label->angle, style.color);
            return;
        }
        if (label->group != Key_group::help) {
            mark(x + width - 0.19f, y + 0.21f, 0.07f, label->group);
        }
        word(*label, middle, y + height - 0.17f, width - 0.10f);
    }

    void keyboard()
    {
        constexpr float margin = 0.14f;
        box(
            keyboard_origin.x - margin, keyboard_origin.y - margin, keyboard_width + (2.0f * margin), keyboard_height + (2.0f * margin),
            0.12f, plate_fill, plate_border, 0.0f
        );
        for (const Key_cell& cell : c_key_cells) {
            key(cell);
        }
    }

    // The keys that move the unit once more, as the hexes around it
    void ring()
    {
        constexpr float center_x = 20.595f;
        constexpr float center_y =  2.77f;
        constexpr float equal_x  = 18.94f;
        constexpr float radius   =  0.55f;
        constexpr float inset    =  0.035f;
        const float        distance = std::numbers::sqrt3_v<float> * radius;
        const Group_style& style    = get_style(Key_group::move);
        m_draw_list.AddRect(
            to_screen(keyboard_origin.x + 15.18f, keyboard_origin.y + 1.43f), to_screen(keyboard_origin.x + 18.32f, keyboard_origin.y + 3.57f),
            style.color, 0.15f * m_pitch, get_line_width(0.03f)
        );
        // U I O and J K L, along the gaps between the keys: the lower row is a quarter of a key to the right
        std::array<ImVec2, 8> outline{{{7.5f, 2.5f}, {10.5f, 2.5f}, {10.5f, 3.5f}, {10.75f, 3.5f}, {10.75f, 4.5f}, {7.75f, 4.5f}, {7.75f, 3.5f}, {7.5f, 3.5f}}};
        for (ImVec2& point : outline) {
            point = to_screen(keyboard_origin.x + point.x, keyboard_origin.y + point.y);
        }
        m_draw_list.AddPolyline(outline.data(), static_cast<int>(outline.size()), style.color, get_line_width(0.03f), ImDrawFlags_Closed);
        for (const float y : {center_y - 0.08f, center_y + 0.08f}) {
            line(equal_x - 0.13f, y, equal_x + 0.13f, y, 0.055f, style.color);
        }
        centered_text(center_x, 1.14f, "Hexes around the unit", small_text, style.color);
        hexagon(center_x, center_y, radius - inset, unit_fill, unit_border, 0.03f);
        const ImVec2 icon_center = to_screen(center_x, center_y);
        m_tile_renderer.draw_unit_image(infantry_place, glm::vec2{icon_center.x, icon_center.y}, 0.8f * m_pitch);
        for (const Command_label& label : c_command_labels) {
            const Key_cell* const cell = (label.group == Key_group::move) ? find_key(label.command) : nullptr;
            if (cell == nullptr) {
                continue;
            }
            const float radians = label.angle * std::numbers::pi_v<float> / 180.0f;
            const float x       = center_x + (distance * std::cos(radians));
            const float y       = center_y - (distance * std::sin(radians));
            hexagon(x, y, radius - inset, style.fill, style.color, 0.025f);
            const Key_cell* const other_cell = find_key(label.command, 1);
            if (other_cell == nullptr) {
                centered_text(x, y + 0.095f, cell->name, large_text, name_text);
                continue;
            }
            centered_text(x, y - 0.02f, cell->name,       large_text, name_text);
            centered_text(x, y + 0.26f, other_cell->name, small_text, style.color);
        }
    }

    // Returns the x after it
    auto chip(const float x, const float y, const char* const name) -> float
    {
        const float text_width = get_text_width(name, small_text);
        const float width      = std::max(0.36f, text_width + 0.20f);
        box(x, y - 0.17f, width, 0.34f, 0.06f, chip_fill, chip_border, 0.0f);
        text(x + (0.5f * (width - text_width)), y + 0.085f, name, small_text, name_text);
        return x + width + 0.06f;
    }

    auto chip(const float x, const float y, const Key_cell& cell) -> float
    {
        if (!is_cursor_key(cell.key)) {
            return chip(x, y, cell.name);
        }
        constexpr float width = 0.42f;
        box(x, y - 0.17f, width, 0.34f, 0.06f, chip_fill, chip_border, 0.0f);
        arrow(x + (0.5f * width), y, 0.26f, 0.035f, 0.10f, get_cursor_key_angle(cell.key), name_text);
        return x + width + 0.06f;
    }

    // Returns the y below it. The last panel of a column reaches the bottom.
    enum class Panel_place : unsigned int { above_another = 0, last };
    auto panel(const float x, const float y, const float meaning_x, const Key_group group, const std::span<const Legend_line> lines, const Panel_place place) -> float
    {
        constexpr float width       = 7.223f;
        constexpr float line_height = 0.41f;
        constexpr float bottom      = 11.80f;
        const float     height      = (place == Panel_place::last) ? (bottom - y) : (0.80f + (line_height * static_cast<float>(lines.size())));
        const Group_style& style    = get_style(group);
        box(x, y, width, height, 0.10f, panel_fill, panel_border, 0.0f);
        mark(x + 0.30f, y + 0.36f, 0.085f, group);
        text(x + 0.52f, y + 0.46f, style.name, large_text, style.color);
        float line_y = y + 0.63f + (0.5f * line_height);
        for (const Legend_line& legend_line : lines) {
            float chip_x = x + 0.20f;
            if (legend_line.chip != nullptr) {
                chip(chip_x, line_y, legend_line.chip);
            }
            for (const std::string_view command : legend_line.commands) {
                const Key_cell* const cell = command.empty() ? nullptr : find_key(command);
                if (cell != nullptr) {
                    chip_x = chip(chip_x, line_y, *cell);
                }
            }
            text(x + meaning_x, line_y + 0.085f, legend_line.meaning, small_text, meaning_text);
            line_y += line_height;
        }
        return y + height + 0.12f;
    }

    void legend()
    {
        constexpr float top = 7.11f;
        float y = top;
        y = panel(0.13f, y, 1.45f, Key_group::move,   c_move_lines,   Panel_place::above_another);
        y = panel(0.13f, y, 1.45f, Key_group::choose, c_choose_lines, Panel_place::above_another);
        panel    (0.13f, y, 1.45f, Key_group::orders, c_orders_lines, Panel_place::last);
        y = panel(7.513f, top, 2.55f, Key_group::engineers, c_engineers_lines, Panel_place::above_another);
        panel    (7.513f, y,   2.55f, Key_group::map,       c_map_lines,       Panel_place::last);
        panel    (14.896f, top, 2.60f, Key_group::mouse, c_mouse_lines, Panel_place::last);
    }

    const erhe::commands::Commands& m_commands;
    Tile_renderer&                  m_tile_renderer;
    ImDrawList&                     m_draw_list;
    ImFont*                         m_font;
    ImVec2                          m_origin;
    float                           m_pitch;
};

} // anonymous namespace

Help_window::Help_window(
    erhe::commands::Commands&    commands,
    erhe::imgui::Imgui_renderer& imgui_renderer,
    erhe::imgui::Imgui_windows&  imgui_windows,
    Manual&                      manual,
    Tile_renderer&               tile_renderer
)
    : Imgui_window    {imgui_renderer, imgui_windows, "Help", "help"}
    , m_commands      {commands}
    , m_manual        {manual}
    , m_tile_renderer {tile_renderer}
    , m_toggle_command{commands, "Help.toggle", [this]() -> bool { toggle(); return true; }}
{
    commands.register_command(&m_toggle_command);
    commands.bind_command_to_key(&m_toggle_command, erhe::window::Key_f1, erhe::commands::Button_trigger::Button_pressed);
    set_initial_placement("", 0.76f, 0.78f);
    hide_window();
}

void Help_window::toggle()
{
    if (is_window_visible()) {
        hide_window();
    } else {
        request_window_focus(); // shows it too
    }
}

void Help_window::imgui()
{
    ImGui::BeginDisabled(!m_manual.is_there());
    if (ImGui::Button("Manual")) {
        m_manual.open();
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextUnformatted(m_manual.get_tooltip());

    const ImVec2 available = ImGui::GetContentRegionAvail();
    const float  pitch     = std::max(smallest_pitch, std::floor(std::min(available.x / canvas_width, available.y / canvas_height)));
    const ImVec2 origin    = ImGui::GetCursorScreenPos();
    Painter painter{m_commands, m_tile_renderer, origin, pitch};
    painter.paint();
    ImGui::SetCursorScreenPos(origin);
    ImGui::Dummy(ImVec2{canvas_width * pitch, canvas_height * pitch});
}

} // namespace hextiles

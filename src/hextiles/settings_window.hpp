#pragma once

#include "page_parts.hpp"
#include "page_window.hpp"
#include "view_settings_store.hpp"

#include <array>
#include <string>

namespace erhe::imgui { class Imgui_windows; }

namespace hextiles {

class Game;
enum class Device_vibration : int;
class Hextiles_settings;
class Map_window;
class Tile_renderer;

// The labels of the View and Options menus of the desktop, which the Settings page shows as switches
class Mark_option
{
public:
    const char*  label;
    const char*  tooltip;
    Mark_display View_settings::* display;
};

inline constexpr std::array<Mark_option, 6> c_mark_options{{
    {"Move Point Marks", "A light blue dot on own units that can still move in this turn",                               &View_settings::move_marks},
    {"Health Bars",      "The hit points that units have left; those of enemies when the game shows them",            &View_settings::health_bars},
    {"City Production",  "What a city makes, and how much of it is done",                                             &View_settings::production},
    {"City Names",       "The names of the known cities; not at the smallest zoom",                                     &View_settings::city_names},
    {"Use SVG Icons",    "Smooth images of the units, drawn for each zoom, in place of the pixels",                   &View_settings::svg_icons},
    {"Fuel Range",       "Orange: as far as the fuel of the selected unit goes. Blue: from where it also comes back", &View_settings::fuel_range}
}};

inline constexpr const char* c_animation_label      = "Animate Moves and Battles";
inline constexpr const char* c_pulse_label          = "Pulse Selected Unit";
inline constexpr const char* c_pulse_tooltip        = "Off: the selected unit blinks";
inline constexpr const char* c_recap_label          = "Play Recap When My Turn Starts";
inline constexpr const char* c_recap_tooltip        = "What you saw of the others since your last turn; the Reports window has the controls and the speed";
inline constexpr const char* c_fuel_warning_label   = "Warn Before Fuel Runs Out";
inline constexpr const char* c_fuel_warning_tooltip = "Asks before a move takes a unit with a fuel tank where its fuel no longer brings it back to an own city or carrier";
inline constexpr const char* c_mute_label           = "Mute Sound";
inline constexpr const char* c_vibration_label      = "Vibrate on Press";

// What the user sets for the whole program
class Settings_window : public Page_window
{
public:
    Settings_window(
        erhe::imgui::Imgui_renderer& imgui_renderer,
        erhe::imgui::Imgui_windows&  imgui_windows,
        Game&                        game,
        Hextiles_settings&           settings,
        Tile_renderer&               tile_renderer,
        Map_window&                  map_window
    );

    // Implements Page_window
    void content_imgui() override;
    void on_page_opened() override;
    void update_device_vibration(); // the user can have changed the settings of the device
    [[nodiscard]] auto get_page_body(const Touch_layout& layout) const -> const Dp_rectangle& override;

    void set_tile_set(const std::string& name); // stores it and requests the switch, as the widget does

private:
    void set_font_size(float font_size);
    void tile_set_combo();
    void page_imgui    (); // the page of the touch interface
    void display_imgui ();
    void map_imgui     ();
    void play_imgui    ();
    void sound_imgui   ();
    void vibration_imgui();
    void store         (const View_settings& settings); // takes effect at once and stays

    Game&              m_game;
    Hextiles_settings& m_settings;
    Tile_renderer&     m_tile_renderer;
    Map_window&        m_map_window;
    Number_entry       m_entry;
    Device_vibration    m_device_vibration{}; // possible
};

} // namespace hextiles

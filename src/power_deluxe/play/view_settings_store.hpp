#pragma once

#include "settings_reader.hpp"

#include <filesystem>
#include <string>

namespace power_deluxe {

enum class Animation_mode : unsigned int {
    off = 0, // the map shows each view at once
    on
};

enum class Selection_style : unsigned int {
    blink = 0,
    pulse
};

enum class Sound_mode : unsigned int {
    off = 0,
    on
};

// Of what is drawn on the map besides the units
enum class Mark_display : unsigned int {
    off = 0,
    on
};

// Whether a move that could leave a unit without fuel waits for the player's answer
enum class Fuel_warning : unsigned int {
    off = 0,
    on
};

enum class Move_gestures : unsigned int { // of the touch interface
    off = 0,
    on
};

// What happens with the recap when the own turn starts
enum class Recap_start : unsigned int {
    by_hand = 0,
    at_once
};

// Of a button of the touch interface that is pressed
enum class Press_vibration : unsigned int {
    off = 0,
    on
};

// The lines between the hexes of the map, of one of two kinds
enum class Grid_display : unsigned int {
    off = 0,
    first,
    second
};

enum class Recap_speed : unsigned int {
    quarter = 0,
    half,
    normal,
    twice,
    four_times
};

constexpr int   recap_speed_count     = 5;
constexpr int   least_vibration_strength   = 10;
constexpr int   default_vibration_strength = 40;
constexpr float smallest_ui_font_size = 6.0f;
constexpr float largest_ui_font_size  = 100.0f;
constexpr float default_ui_font_size  = 16.0f;

inline const std::string default_tile_set{"classic"}; // the terrain set that is always there

[[nodiscard]] auto c_str   (Recap_speed speed) -> const char*;
[[nodiscard]] auto get_rate(Recap_speed speed) -> double;

// How this user wants to see and hear the program
class View_settings
{
public:
    Animation_mode  animation{Animation_mode::on};
    Selection_style selection{Selection_style::pulse};
    Sound_mode      sound    {Sound_mode::on};
    int             volume   {70}; // in percent
    Press_vibration press_vibration{Press_vibration::on};
    int             vibration_strength{default_vibration_strength}; // in percent
    Mark_display    move_marks {Mark_display::on}; // on units that can still move
    Mark_display    health_bars{Mark_display::on};
    Mark_display    fuel_range {Mark_display::on}; // of the selected unit
    Mark_display    production {Mark_display::on}; // of cities
    Mark_display    city_names {Mark_display::on};
    Grid_display    grid{Grid_display::off};
    Mark_display    svg_icons  {Mark_display::on};  // for the units, in place of the images of the tileset
    Fuel_warning    fuel_warning{Fuel_warning::on};
    Move_gestures   move_gestures{Move_gestures::on};
    Recap_start     recap_start{Recap_start::at_once};
    Recap_speed     recap_speed{Recap_speed::normal};
    float           ui_font_size{default_ui_font_size}; // of all windows, before the scale of the display
    std::string     tile_set{default_tile_set}; // the directory name of the terrain set (doc/power_deluxe.md "Drawing the map")

    auto operator==(const View_settings& other) const -> bool = default;
};

// Keeps them in one file after the program ends; what can not be read is the default
class View_settings_store
{
public:
    explicit View_settings_store(const std::filesystem::path& path, Settings_repair repair = Settings_repair::write_anew);

    void set (const View_settings& settings);
    void save(); // writes the file when they have changed since

    [[nodiscard]] auto get() const -> const View_settings&;

private:
    void write();

    std::filesystem::path m_path;
    View_settings         m_settings;
    View_settings         m_saved_settings;
    Settings_repair       m_repair{Settings_repair::none}; // what the file needs
};

} // namespace power_deluxe
